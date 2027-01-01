// Engine, triggers, notes, INP input, the source voice (init, machine words, parameter locks, slides, the idle freeze) and the per-frame source render (split from fnaEngine.cpp 2026-10-28, refactor 5; every function moved verbatim).
#include "fnaEngineInternal.h"

namespace fna
{
    using namespace engineDetail;
    // TRIG POS of the Monomachine (docs/MACHINES.md (Monomachine note sequencer), recorded on OS 1.32b): a track that forwards its notes plays them, and its NOTE OFFs, on its target as well, and the
    // forwarding is transitive (track 3 to 1 to 0 plays all three). The target is the track's trigger target; the Machinedrum tracks keep their single hop.
    void Engine::trigger(const size_t _track, const float _velocity, const int16_t _note, const float _semitones,
                         const int16_t _mdVelocity, const uint8_t _flags)
    {
        triggerOne(_track, _velocity, _note, _semitones, _mdVelocity, _flags, !isMmMachine(m_runtimeTracks[_track].machine));
        if(!isMmMachine(m_runtimeTracks[_track].machine) || (_flags & Event::noForward)) return;
        size_t at = _track;
        for(int hop = 0; hop < 6; ++hop)
        {
            const auto next = m_runtimeTracks[at].triggerTarget;
            if(next < 0 || int(next) >= int(m_trackCount) || size_t(next) == _track || !isMmMachine(m_runtimeTracks[size_t(next)].machine)) break;
            at = size_t(next);
            triggerOne(at, _velocity, _note, _semitones, _mdVelocity, _flags, false);
        }
    }

    void Engine::triggerOne(const size_t _track, const float _velocity, const int16_t _note, const float _semitones,
                            const int16_t _mdVelocity, const uint8_t _flags, const bool _forward)
    {
        // A chord note of the Monomachine sequencer plays only on a polyphonic track (the original plays chords in POLY mode only); elsewhere the step plays its base note.
        if((_flags & Event::chordNote) && m_polyVoices[_track] <= 1) return;
        // The trig's velocity (0..127) for an Envelope modulator's peak; a played note without a sequencer word is full.
        if(m_liveMode)
        {
            const unsigned velocity127 = unsigned(std::lround(std::clamp(_velocity, 0.0f, 1.0f) * 127.0f));
            m_liveClock.setVelocity(unsigned(_track), velocity127);
            const auto forwardTarget = _forward ? m_runtimeTracks[_track].triggerTarget : int8_t(-1);
            if(forwardTarget >= 0 && int(forwardTarget) < int(m_trackCount)) m_liveClock.setVelocity(unsigned(forwardTarget), velocity127);
        }
        // A sequencer trig on a polyphonic Monomachine track follows the firmware's voice allocation; a played note (no sequencer velocity word) is a plain pool voice.
        if(m_polyVoices[_track] > 1 && _mdVelocity != 0 && isMmMachine(m_runtimeTracks[_track].machine) && !m_tracks[_track].layers.layered())
        {
            if(m_liveCapture) { m_fxTrigBits[m_liveFrame].set(_track); m_fxTrigVel[m_liveFrame][_track] = _velocity; }
            const bool first = !polySounding(_track);   // the first-note rule: a modulator retriggers only when no voice of the track sounds
            mmPolyNote(_track, _velocity, _note, _semitones, (_flags & Event::chordNote) == 0);
            if(m_liveMode && first) m_liveClock.noteTrigger(m_frame, unsigned(_track));
            return;
        }
		const auto triggerTarget = _forward ? m_runtimeTracks[_track].triggerTarget : int8_t(-1);
		const bool hasTarget = triggerTarget >= 0 && int(triggerTarget) < int(m_trackCount) && size_t(triggerTarget) != _track;
        // A note of the block route is read by the DSP2 at its next block pass (the command word travels with the service pass): the service request is
        // made now, the voice starts at the block boundary that pass belongs to (docs/DSP-MD.md (Note latch: which DSP block a trig lands in)).
        const bool latch = m_liveMode && m_liveBlockTrack[_track] && !isMmMachine(m_runtimeTracks[_track].machine) &&
                           m_pendingNoteCount + 2 <= m_pendingNotes.size() && !m_liveApplyingNotes;
        if(latch)
        {
            const uint32_t leadMain = _mdVelocity != 0 ? MdControlClock::sequencerServiceLead : MdControlClock::noteServiceLead, leadTarget = leadMain;
            if(!polySounding(_track)) m_liveClock.noteTrigger(m_frame, unsigned(_track), _mdVelocity != 0 ? MdControlClock::sequencerServiceLead : 0u);
            cancelSlides(_track);   // the trig service reloads the words now; the slide the sequencer starts after it must survive the voice's latch
            m_pendingNotes[m_pendingNoteCount++] = {_track, _velocity, _note, _semitones, _mdVelocity, noteLatchFrame(_track, leadMain), false};
            if(hasTarget)
            {
                const auto target = static_cast<size_t>(triggerTarget);
                if(!polySounding(target)) m_liveClock.noteTrigger(m_frame, unsigned(triggerTarget), _mdVelocity != 0 ? MdControlClock::sequencerServiceLead : MdControlClock::noteServiceLead);
                cancelSlides(target);
                m_pendingNotes[m_pendingNoteCount++] = {target, _velocity, _note, _semitones, _mdVelocity, noteLatchFrame(target, leadTarget), true};
            }
            return;
        }
		applyChoke(_track);
        serviceKnobEdits(_track);
        const bool firstNote = !polySounding(_track);   // before the voice starts (the first-note rule of a polyphonic track)
		startTrackNote(_track, _velocity, _note, _semitones, _mdVelocity);
        if(m_liveMode && firstNote) m_liveClock.noteTrigger(m_frame, unsigned(_track));
		if(hasTarget)
		{
			const auto target = static_cast<size_t>(triggerTarget);
			applyChoke(target);
            serviceKnobEdits(target);
            const bool firstTarget = !polySounding(target);
			startTrackNote(target, _velocity, _note, _semitones, _mdVelocity);
            if(m_liveMode && firstTarget) m_liveClock.noteTrigger(m_frame, unsigned(triggerTarget), _mdVelocity != 0 ? 0u : MdControlClock::noteServiceLead);
		}
	}

	// The block boundary a note raised now starts at: the DSP2 pass that reads the command word belongs to the service pass (next lattice pass at least
	// `lead` frames away), delivered writerLatency frames later (plus the CPU's burst offset of the track) and consumed at the track's DSP2 pass.
	uint64_t Engine::noteLatchFrame(const size_t track, const uint32_t lead) const { return noteLatchFrameAt(m_frame, track, lead); }

	uint64_t Engine::noteLatchFrameAt(const uint64_t frame, const size_t track, const uint32_t lead) const
	{
		// The clock's lattice is pinned against the sequencer; the DSP block grid sits dspGridPhase frames later than its passes.
		const uint64_t period = MdControlClock::publicationPeriod, wanted = frame + lead;
		const uint64_t residue = (m_liveClock.nextPassFrame() + MdControlClock::dspGridPhase) % period;
		const uint64_t pass = wanted <= residue ? residue : residue + period * ((wanted - residue + period - 1) / period);
		const uint64_t delivered = pass + MdControlClock::writerLatency + MdControlClock::landingOffset(unsigned(track));
		const uint64_t reads = delivered > MdControlClock::dsp2PassOffset[track & 15] ? delivered - MdControlClock::dsp2PassOffset[track & 15] : 0;
		return (reads + liveBlock - 1) / liveBlock * liveBlock;
	}

	void Engine::startNoteNow(const PendingNote& n)
	{
		applyChoke(n.track);
		serviceKnobEdits(n.track);
		startTrackNote(n.track, n.velocity, n.note, n.semitones, n.mdVelocity);
	}

	// Block start: the notes whose DSP block begins here start their voices (frame 0 of the block), before the block's own events.
	void Engine::applyDueNotes(const uint64_t blockStart)
	{
		if(!m_pendingNoteCount) return;
		m_liveApplyingNotes = true; m_liveInEvent = true; m_liveFrame = 0;
		size_t kept = 0;
		for(size_t i = 0; i < m_pendingNoteCount; ++i)
		{
			const auto note = m_pendingNotes[i];
			if(note.frame <= blockStart) startNoteNow(note);
			else m_pendingNotes[kept++] = note;
		}
		m_pendingNoteCount = kept;
		m_liveInEvent = false; m_liveApplyingNotes = false;
	}

	// A step's note (NOTE lane, docs/MACHINES.md (Monomachine note sequencer)) moves the voice of every machine whose row says so (MachineHooks::notePitches: the
	// pooled-voice transposition of the raw machines; the sample player, the recorder, the noise / impulse sources, Pi-MA and the audio inputs ignore it).
	static bool notePitchesMachine(const MachineType machine) { return Engine::machineHooks(machine).notePitches; }

	void Engine::startTrackNote(const size_t _track, const float _velocity, const int16_t _note, const float _semitones,
	                            const int16_t _mdVelocity)
	{
		if(m_drop[_track].phase != Drop::None) m_drop[_track].phase = Drop::Returns;   // a track being given up is wanted again
		wakeTrack(_track);   // rest below hearing: a note started on a resting track (its own trigger, or another track's Monomachine POLY) wakes it first
		if(m_liveCapture)
		{
			m_fxTrigBits[m_liveFrame].set(_track);
			m_fxTrigVel[m_liveFrame][_track] = _velocity;
		}
		// A trig service reloads the track's words: slides of the track end here (the new trig starts its own after the service).
		if(m_liveMode && !m_liveApplyingNotes) cancelSlides(_track);   // a latched note cancelled them at its trig service (triggerOne)
		// Slice pads (docs/SEQUENCER.md (Sample slicer)): a played note on a sample player whose source holds an active slice table plays slice
		// (note - 36) unpitched; a note with no slice under it is silent. Sequencer trigs carry no note and use the SLICE knob.
		float semitones = _semitones;
		bool sliceSaved = false;
		uint8_t savedKnob = 0, savedMask = 0;
		if(_note >= 0 && m_runtimeTracks[_track].machine == MachineType::MdSamplePlayerCandidate)
		{
			auto& sample = m_runtimeTracks[_track].mdGndFamily.mdSample;
			if(const auto* map = m_mdSample.bank().slices(sample.source); map && map->active && map->count > 0)
			{
				const int pad = int(_note) - int(MdSampleSystem::slicePadBase);
				if(pad < 0 || pad >= int(map->count)) return;
				// A polyphonic track's voice owns its slice knob: the track word is restored once the voice has taken its snapshot.
				if(m_polyVoices[_track] > 1) { sliceSaved = true; savedKnob = sample.knobs[4]; savedMask = sample.wordMask; }
				sample.knobs[4] = uint8_t(MdSampleSystem::sliceKnobFor(size_t(pad), map->count));
				sample.wordMask = uint8_t(sample.wordMask & ~(1u << 4));
				semitones = 0.0f;
			}
		}
		if(isInpMachine(m_runtimeTracks[_track].machine)) { m_mdAccent[_track] = 0; triggerInp(_track); }
		else if(m_polyVoices[_track] > 1)
		{
			m_mdAccent[_track] = 0;
			{ if(m_tracks[_track].layers.layered()) startLayerNotes(_track, _velocity, _note, semitones);   /* Layers track: one pool voice per selected layer (docs/MULTI.md) */
              else startPoolVoice(_track, _velocity, _note, semitones); }
			if(sliceSaved)
			{
				auto& sample = m_runtimeTracks[_track].mdGndFamily.mdSample;
				sample.knobs[4] = savedKnob;
				sample.wordMask = savedMask;
			}
		}
		else startVoice(_track, _velocity, _mdVelocity, notePitchesMachine(m_runtimeTracks[_track].machine) ? semitones : 0.0f);
	}

    void Engine::monoMove(const size_t track, const MonoEntry& entry)
    {
        const auto offset = std::isfinite(entry.semitones) ? std::clamp(entry.semitones, -96.0f, 96.0f) : 0.0f;
        size_t at = track;
        for(int hop = 0; hop < 7; ++hop)
        {
            auto& voice = m_voices[at];
            const auto machine = m_runtimeTracks[at].machine;
            if(voice.active && (isMmMachine(machine) || notePitchesMachine(machine)))
            {
                voice.noteRatio = offset == 0.0f ? 1.0 : std::exp2(double(offset) / 12.0);
                voice.pitchRatio = m_bendRatio[at] == 1.0 ? voice.noteRatio : voice.noteRatio * m_bendRatio[at];
                if(isMmMachine(machine) && voice.holdsMm())
                {
                    voice.mdMm().setControls(m_runtimeTracks[at].mdGndFamily.mm, voice.pitchRatio);
                    voice.mdMm().trigger(int(std::lround(std::clamp(entry.velocity, 0.0f, 1.0f) * 127.0f)), true, 0);   // pitch only: no envelope, no modulator
                }
            }
            const auto next = m_runtimeTracks[at].triggerTarget;
            if(!isMmMachine(machine) || next < 0 || int(next) >= int(m_trackCount) || size_t(next) == track || !isMmMachine(m_runtimeTracks[size_t(next)].machine)) break;
            at = size_t(next);
        }
    }


	void Engine::applyChoke(const size_t _track)
	{
		const auto endTrack = [this](const size_t track)
		{
			m_voices[track].active = false;
			if(m_polyVoices[track] > 1) endTrackVoices(track, true);
		};
		const auto chokeTarget = m_runtimeTracks[_track].chokeTarget;
		if(chokeTarget >= 0 && int(chokeTarget) < int(m_trackCount) && size_t(chokeTarget) != _track)
			endTrack(static_cast<size_t>(chokeTarget));
		const auto chokeGroup = m_runtimeTracks[_track].chokeGroup;
		if(chokeGroup != 0)
		{
			for(size_t track = 0; track < m_trackCount; ++track)
			{
				if(track != _track && m_runtimeTracks[track].chokeGroup == chokeGroup)
					endTrack(track);
			}
		}
	}

    // INP machines (docs/DSP-MD.md (INP external-input machines (INP-GA, GB, FA, FB, EA, EB) machine review)). The machine runs on every block from its assignment, whether or not a note was played; a
    // machine change runs the assignment (the original's machine init). A note never restarts the track chain of an INP track
    // (the machine is an effect on live audio, not a sound that starts), and the velocity of a note does not scale it.
    void Engine::syncInpVoice(const size_t _track)
    {
        const auto machine = m_tracks[_track].machine;
        if(!isInpMachine(machine) || m_sampleRate != 44100.0) return;
        auto& voice = m_voices[_track];
        if(!voice.mdInp.prepared()) voice.mdInp.prepare(m_sampleRate);
        if(voice.gndKind != uint8_t(machine))
        {
            voice.mdInp.assign(inpVariantOf(machine));
            voice.gndKind = uint8_t(machine);
            voice.mdRawCursor = voice.mdRawBlock.size();
            if(int(_track) == m_voiceLogTrack) m_voiceLogAssign = true;
        }
        voice.velocity = 1.0f;
        voice.active = true;
    }

    void Engine::triggerInp(const size_t _track)
    {
        syncInpVoice(_track);
        if(int(_track) == m_voiceLogTrack) logVoice(m_runtimeTracks[_track], 1, true, false);
        if(m_voices[_track].mdInp.prepared()) m_voices[_track].mdInp.trigger();
    }

    // One 32-frame block of an INP voice: the input window is the 32 frames that end 17 frames before the block's first
    // frame (48 frames behind it), one channel of the host input (A machines left, B machines right).
    bool Engine::processInpBlock(SourceVoice& _voice, const TrackParameters& _parameters)
    {
        const auto machine = _parameters.machine;
        if(!_voice.mdInp.prepared()) _voice.mdInp.prepare(m_sampleRate);
        if(_voice.gndKind != uint8_t(machine))
        {
            _voice.mdInp.assign(inpVariantOf(machine));
            _voice.gndKind = uint8_t(machine);
        }
        const auto& words = InpCandidate::rightChannel(inpVariantOf(machine)) ? m_inputWordsRight : m_inputWordsLeft;
        InpCandidate::Window window;
        const uint64_t first = m_frame + words.size() - InpCandidate::inputLagFrames;
        for(size_t k = 0; k < InpCandidate::blockLength; ++k) window[k] = words[(first + k) & (words.size() - 1)];
        if(m_voiceLogTrack >= 0) { m_voiceLogWindow = window; m_voiceLogWindowSet = true; }
        const auto kind = inpKindOf(machine);
        return _voice.mdInp.setControls(_parameters.mdGndFamily.inp[size_t(kind)].raw) &&
               _voice.mdInp.processBlock(window, inpTables(), _voice.mdRawBlock);
    }

    void Engine::setInput(const float* const _left, const float* const _right, const size_t _frames)
    {
        m_inputLeft = _left;
        m_inputRight = _right ? _right : _left;
        m_inputRemaining = _left ? _frames : 0;
    }

    namespace
    {
        // A host sample as a 24-bit word (round to nearest, saturated; NaN is silence).
        int32_t inputWord(const float x)
        {
            if(!(x == x)) return 0;
            const double v = double(x) * 8388608.0;
            if(v >= 8388607.0) return 8388607;
            if(v <= -8388608.0) return -8388608;
            return int32_t(std::lround(v));
        }
    }

    // Called at the start of every engine frame: the supplied input frame (or silence) enters the ring at the frame's index.
    void Engine::pushInputFrame()
    {
        int32_t left = 0, right = 0;
        if(m_inputRemaining)
        {
            left = inputWord(*m_inputLeft++);
            right = inputWord(*m_inputRight++);
            --m_inputRemaining;
        }
        m_inputWordsLeft[m_frame & (m_inputWordsLeft.size() - 1)] = left;
        m_inputWordsRight[m_frame & (m_inputWordsRight.size() - 1)] = right;
    }

    // Everything one note needs for its raw source: shared by the monophonic voice and a pool voice.
    // `_machine` is the (runtime) track parameters the note starts with. Does not set `active`.
    void Engine::initSourceVoice(SourceVoice& voice, const TrackParameters& machine, const size_t _track,
                                 const float _velocity, const double _pitchRatio,
                                 const GndNsRawSourceCandidate::State* const nsSeed)
    {
        if(int(_track) == m_voiceLogTrack && &voice == &m_voices[_track]) logVoice(machine, 1, true, voice.gndKind != uint8_t(machine.machine), m_liveRawValid[_track] ? &m_liveRaw[_track] : nullptr);
        voice.phase = 0.0f;
        voice.mdReferencePhase = 0;
        voice.mdReferenceAmplitude = voice.mdReferenceRamp = 0x7ffff8 / 8388608.0;
        voice.mdReferenceIncrement = 0;
        voice.mdReferenceFrames = 0;
        voice.mdRawCursor = voice.mdRawBlock.size();
        // The note's own ratio, times the track's bend while one is on (docs/SEQUENCER.md (MIDI locks: six per-step lanes every engine understands); the multiply runs only then, so an unbent project is bit-exact).
        voice.noteRatio = _pitchRatio;
        const double bend = _track < m_trackCount ? m_bendRatio[_track] : 1.0;
        const double pitchRatio = bend == 1.0 ? _pitchRatio : _pitchRatio * bend;
        voice.pitchRatio = pitchRatio;
        if(machine.mdGndSinCandidate.rawSource)
        {
            voice.mdRawSource.prepare(m_sampleRate);
            voice.mdRawSource.trigger();
        }
        // The machine's part of the start (fnaMachineAdapters.cpp: the former if-ladder, one hook per machine; INP, GND-SIN and GND-EMPTY have none).
        const auto& hooks = machineHooks(machine.machine);
        ensureCell(voice, hooks);
        if(const auto init = hooks.init) (this->*init)(voice, machine, _track, _velocity, pitchRatio, nsSeed);
        if(const auto hold = hooks.hold) if(_track < m_trackCount && m_ampNoted[_track]) (this->*hold)(voice);   // P12b: a played note (a NoteOff will come)
        voice.gndKind = isGndFamilyMachine(machine.machine) ? uint8_t(machine.machine) : uint8_t(0);
        voice.ampEnvelope = 1.0f;
        voice.pitchEnvelope = 1.0f;
        voice.mdPitchRampFrames = 0;
        voice.velocity = clamp(_velocity, 0.0f, 1.5f);
    }

    // The cell of a voice holds the object of the machine's state type. A machine of another state type takes the voice: the P-I handover words are read,
    // the previous object leaves the cell and the new machine's is built fresh (unprepared: the init hook prepares it, and gndKind differs so it runs its
    // machine-change init). A stateless machine or one of the same type leaves the object where it is (step b, see SourceVoice).
    void Engine::ensureCell(SourceVoice& voice, const MachineHooks& hooks)
    {
        if(!hooks.construct || hooks.construct == voice.cellType) return;
        readPiCarry(voice);
        voice.resetState();
        hooks.construct(voice);
        voice.cellType = hooks.construct;
        voice.cellDestroy = hooks.destroy;
    }

    void Engine::logVoice(const TrackParameters& p, const uint8_t kind, const bool active, const bool init, const GndControlCandidate::Raw* const rawOverride)
    {
        if(m_voiceLogCount >= m_voiceLog.size()) return;
        auto& e = m_voiceLog[m_voiceLogCount++];
        e = {};
        e.frame = uint8_t(m_frame % liveBlock); e.kind = kind; e.active = active; e.init = init;
        if(m_voiceLogWindowSet) { e.window = m_voiceLogWindow; m_voiceLogWindowSet = false; }
        if(const auto log = machineHooks(p.machine).logWords) log(p, rawOverride, e.words.data());   // the machine's raw controls (fnaMachineAdapters.cpp)
    }

	void Engine::startVoice(const size_t _track, const float _velocity, const int16_t _mdVelocity, const float _semitones)
	{
        m_mmLegatoHint = _mdVelocity == 0;   // a played note can be legato, a sequencer trig never is
        auto& voice = m_voices[_track];
        if(_track < m_away.size()) m_away[_track].valid = false;   // a note names the machine: the cached one is replaced (its init runs when it differs)
        m_mdAccent[_track] = _mdVelocity;
        m_smoothedTracks[_track] = m_runtimeTracks[_track];
        m_transitionTargets[_track] = m_runtimeTracks[_track];
        m_trackTransitionRemaining[_track] = 0;
        // A Monomachine note carries its pitch (the sequencer's note - 60); every other machine starts at its own pitch.
        const auto offset = std::isfinite(_semitones) ? std::clamp(_semitones, -96.0f, 96.0f) : 0.0f;
        initSourceVoice(voice, m_runtimeTracks[_track], _track, _velocity, offset == 0.0f ? 1.0 : std::exp2(double(offset) / 12.0), nullptr);
        updateMdTrack(_track, true);
        updateMdMixer(_track, true);
		voice.active = true;
    }


    // A lock's or a control machine's effective word into the machine's raw controls: the machine row's word hook (fnaMachineAdapters.cpp; the sample player
    // and the recorder keep the word in their mask, GND-SIN and GND-EMPTY take none).
    bool Engine::applyMachineWord(TrackParameters& parameters, const size_t index, const uint32_t word)
    {
        if(index >= 8 || word > 16383) return false;
        const auto set = machineHooks(parameters.machine).setWord;
        return set != nullptr && (this->*set)(parameters, index, word);
    }

    void Engine::reapplyLiveMachine(const size_t track)
    {
        const uint8_t mask = m_liveMachineMask[track];
        if(!mask) return;
        for(size_t i = 0; i < 8; ++i)
            if((mask >> i) & 1u)
            {
                applyMachineWord(m_runtimeTracks[track], i, m_liveMachineWords[track][i]);
                applyMachineWord(m_smoothedTracks[track], i, m_liveMachineWords[track][i]);
            }
    }

    void Engine::restoreLiveMachine(const size_t track, const uint8_t mask)
    {
        for(auto* parameters : {&m_runtimeTracks[track], &m_smoothedTracks[track]})
        {
            const bool sample = isMdSampleMachine(parameters->machine);
            for(size_t i = 0; i < 8; ++i)
            {
                if(!((mask >> i) & 1u)) continue;
                if(sample) { parameters->mdGndFamily.mdSample.wordMask &= uint8_t(~(1u << i)); parameters->mdGndFamily.mdSample.recorderWordMask &= uint8_t(~(1u << i)); }
                else applyMachineWord(*parameters, i, uint32_t(m_runtimeTracks[track].mdMachineKnobs.values[i]) * 128u);
            }
        }
    }

	void Engine::resetRuntimeTrackParameters(const size_t _track)
	{
		if(_track < m_trackCount)
        {
            m_runtimeTracks[_track] = m_tracks[_track];
            m_layerState[_track].lockCount.fill(0);   // the locks of layers 2..4 belong to their trig
            m_perfCrossLock[_track] = -1;
            m_runtimeLockMasks[_track].reset();
            if(m_nodeLocked[_track] != 0 || m_laneNodeLocked[_track][0] != 0 || m_laneNodeLocked[_track][1] != 0 || m_laneNodeLocked[_track][2] != 0) nodeUnlockAll(_track);   // 11d: node-knob locks belong to their trig
            if(m_stripLocked[_track] != 0) stripUnlockAll(_track);   // a strip Distance / Height lock belongs to its trig
            if(m_bendLock[_track] != 0) { m_bendLock[_track] = 0; retargetBend(_track, true); }   // a Bend lock belongs to its trig (docs/SEQUENCER.md (MIDI locks: six per-step lanes every engine understands))
            m_mmRestoreWords[_track] |= m_mmLockedWords[_track]; m_mmLockedWords[_track] = 0;   // the next voice start writes the kit's values back at once
            reapplyLiveMachine(_track);
            beginTrackTransition(_track);
        }
	}

	// The parameter a lock (or a control machine's write) acts on, applied to `parameters`: the switch of setRuntimeParameterLock on any copy of the track's parameters.
	void Engine::applyParameterLockTo(TrackParameters& parameters, const LockParameter _parameter, const float _value)
	{
		switch(_parameter)
		{
		case LockParameter::Frequency:
			if(parameters.machine == MachineType::MdGndSinCandidate)
				parameters.mdGndSinCandidate.baseFrequencyHz = std::max(1.0f, _value);
			break;
		case LockParameter::PitchRamp:
			if(parameters.machine == MachineType::MdGndSinCandidate)
				parameters.mdGndSinCandidate.pitchRampHz = std::max(0.0f, _value);
			break;
		case LockParameter::Decay:
			if(parameters.machine == MachineType::MdGndSinCandidate)
				parameters.mdGndSinCandidate.amplitudeDecaySeconds = std::max(0.001f, _value);
			break;
		case LockParameter::PitchRampDecay:
			if(parameters.machine == MachineType::MdGndSinCandidate)
				parameters.mdGndSinCandidate.pitchRampDecaySeconds = std::max(0.001f, _value);
			break;
		case LockParameter::EqFrequency:
            parameters.eqFrequency = std::round(clamp(_value, 0.0f, 127.0f));
            break;
        case LockParameter::EqGain:
            parameters.eqGain = std::round(clamp(_value, 0.0f, 127.0f));
            break;
		case LockParameter::MdAmplitudeModDepth: parameters.mdTrack.amplitudeModDepth=std::round(clamp(_value,0,127)); break;
        case LockParameter::MdAmplitudeModRate: parameters.mdTrack.amplitudeModRate=std::round(clamp(_value,0,127)); break;
        case LockParameter::MdFilterFrequency: parameters.mdTrack.filterFrequency=std::round(clamp(_value,0,127)); break;
        case LockParameter::MdFilterWidth: parameters.mdTrack.filterWidth=std::round(clamp(_value,0,127)); break;
        case LockParameter::MdFilterResonance: parameters.mdTrack.filterResonance=std::round(clamp(_value,0,127)); break;
        case LockParameter::MdRateReduction: parameters.mdTrack.rateReduction=std::round(clamp(_value,0,127)); break;
        case LockParameter::MdDrive: parameters.mdTrack.drive=std::round(clamp(_value,0,127)); break;
        case LockParameter::MdVolume: parameters.mdMixer.volume=std::round(clamp(_value,0,127)); break;
        case LockParameter::MdPan: parameters.mdMixer.pan=std::round(clamp(_value,0,127)); break;
        case LockParameter::MdDelaySend: parameters.mdMixer.delaySend=std::round(clamp(_value,0,127)); break;
        case LockParameter::MdReverbSend: parameters.mdMixer.reverbSend=std::round(clamp(_value,0,127)); break;
        case LockParameter::MdSampleStartFine:
            if(parameters.machine == MachineType::MdSamplePlayerCandidate && std::isfinite(_value))
                parameters.mdGndFamily.mdSample.startFrame = _value < 0.0f ? -1 : int64_t(_value);
            break;
        case LockParameter::MdSampleSlot:
            if(parameters.machine == MachineType::MdSamplePlayerCandidate && std::isfinite(_value) && _value >= 1.0f && _value <= 65000.0f &&
               m_mdSample.bank().slotBytes(uint32_t(_value)) > 0)
                parameters.mdGndFamily.mdSample.source = uint32_t(_value);
            break;
        case LockParameter::MdSampleEndFine:
            if(parameters.machine == MachineType::MdSamplePlayerCandidate && std::isfinite(_value))
                parameters.mdGndFamily.mdSample.endFrame = _value < 0.0f ? -1 : int64_t(_value);
            break;
        case LockParameter::MdGndPitch:
        case LockParameter::MdGndDecay:
        case LockParameter::MdGndRamp:
        case LockParameter::MdGndRampDecay:
        case LockParameter::MdMachineSlot4:
        case LockParameter::MdMachineSlot5:
        case LockParameter::MdMachineSlot6:
        case LockParameter::MdMachineSlot7:
        {
            std::array<double, 4> knobs{};
            const auto index = static_cast<size_t>(rawGndLockSlotIndex(_parameter));
            if(parameters.machine == MachineType::MdSamplePlayerCandidate)
            {
                if(validRawGndKnobValue(_value) && index < 8) parameters.mdGndFamily.mdSample.knobs[index] = uint8_t(_value);
                break;
            }
            if(parameters.machine == MachineType::MdRamRecorderCandidate)
            {
                if(validRawGndKnobValue(_value) && index < 8) parameters.mdGndFamily.mdSample.recorderKnobs[index] = uint8_t(_value);
                break;
            }
            // Every other positional machine: each parameter owns its control words (the CPU writer's law for 128 * knob).
            if(isWordMachine(parameters.machine))
            {
                if(validRawGndKnobValue(_value) && applyMachineWord(parameters, index, uint32_t(_value) * 128) && index < 8)
                {
                    parameters.mdMachineKnobs.valid = true;
                    parameters.mdMachineKnobs.values[index] = uint8_t(_value);
                }
                break;
            }
            if(index >= 4) break;

            knobs[index] = _value;
            if(parameters.machine == MachineType::MdGndNsCandidate || parameters.machine == MachineType::MdGndImCandidate)
            {
                parameters.mdMachineKnobs.valid = true;
                parameters.mdMachineKnobs.values[index] = uint8_t(_value);
            }
            if(parameters.machine == MachineType::MdGndNsCandidate)
            {
                GndNsRawSourceCandidate::fromKnob(_value, parameters.mdGndFamily.ns);
                break;
            }
            if(parameters.machine == MachineType::MdGndImCandidate)
            {
                // Each position maps independently through its own law.
                GndImRawSourceCandidate::Raw mapped;
                if(!GndImRawSourceCandidate::fromKnobs(knobs, mapped)) break;
                auto& raw = parameters.mdGndFamily.im;
                switch(index)
                {
                case 0: raw.up = mapped.up; break;
                case 1: raw.upValue = mapped.upValue; break;
                case 2: raw.down = mapped.down; break;
                default: raw.downValue = mapped.downValue; break;
                }
                break;
            }
            GndControlCandidate::Mapping mapped;
            // Each knob maps independently. Preserve the other three effective
            // raw words, including values supplied directly by the host.
            if(!GndControlCandidate::fromKnobs(knobs, mapped)) break;
            auto& raw = parameters.mdGndSinCandidate.rawControls;
            switch(_parameter)
            {
            case LockParameter::MdGndPitch: raw.pitch = mapped.raw.pitch; break;
            case LockParameter::MdGndDecay: raw.decay = mapped.raw.decay; break;
            case LockParameter::MdGndRamp: raw.ramp = mapped.raw.ramp; break;
            case LockParameter::MdGndRampDecay: raw.rampDecay = mapped.raw.rampDecay; break;
            default: break;
            }
            parameters.mdGndSinCandidate.rawKnobs[index] = uint8_t(_value);
            break;
        }
        case LockParameter::MdLfoSpeed: parameters.mdLfo.speed=std::round(clamp(_value,0,127)); break;
        case LockParameter::MdLfoDepth: parameters.mdLfo.depth=std::round(clamp(_value,0,127)); break;
        case LockParameter::MdLfoMix: parameters.mdLfo.mix=std::round(clamp(_value,0,127)); break;
        case LockParameter::PunchAttack: case LockParameter::PunchSustain: case LockParameter::PunchSpeed:
        case LockParameter::PunchClip: case LockParameter::PunchMix:
            parameters.fx.insert[size_t(_parameter) - size_t(LockParameter::PunchAttack)] = fx::knob(_value); break;
        case LockParameter::AuxSend: parameters.fx.auxSend = fx::knob(_value); break;
        case LockParameter::MdExtraLfo1Speed: case LockParameter::MdExtraLfo1Depth: case LockParameter::MdExtraLfo1Mix:
        case LockParameter::MdExtraLfo2Speed: case LockParameter::MdExtraLfo2Depth: case LockParameter::MdExtraLfo2Mix:
        case LockParameter::MdExtraLfo3Speed: case LockParameter::MdExtraLfo3Depth: case LockParameter::MdExtraLfo3Mix:
        {
            const size_t index = size_t(_parameter) - size_t(LockParameter::MdExtraLfo1Speed);
            auto& x = parameters.mdExtraLfo[index / 3];
            const float v = std::round(clamp(_value,0,127));
            (index % 3 == 0 ? x.speed : index % 3 == 1 ? x.depth : x.mix) = v;
            syncMmMod(parameters);   // Mod 2..4 of an MM-chain track: its locked speed / depth / mix reach the Monomachine control
            break;
        }
		default: break;
		}
	}

	void Engine::setRuntimeParameterLock(const size_t _track, const LockParameter _parameter, const float _value, const bool _refresh)
	{
		if(_track >= m_trackCount || !isLockParameter(_parameter) || !std::isfinite(_value) || isMmNoteLockParameter(_parameter) || isMdControlLockParameter(_parameter))
			return;
		if(isMidiLockParameter(_parameter)) { applyMidiLock(_track, _parameter, _value, _refresh); return; }
		if(isNodeLockParameter(_parameter)) { nodeLock(_track, nodeLockWord(_parameter), _value); return; }
		if(isStripLockParameter(_parameter)) { stripLock(_track, _parameter == LockParameter::StripHeightLock ? 1u : 0u, _value); return; }   // the strip's spatial depth, never the mask   // 11d: a knob of an effect node, never the mask   // docs/SEQUENCER.md (MIDI locks: six per-step lanes every engine understands): track state or a routed lock, never the mask
		if(_parameter == LockParameter::PerfCrossfader)
        {   // global: no track parameter changes; the session reads the position at the next block start
            if(_value >= 0.0f && _value <= 127.0f && _value == std::floor(_value)) m_perfCrossLock[_track] = int16_t(_value);
            return;
        }
		if(isRawGndLockParameter(_parameter))
        {
            const auto& track = m_runtimeTracks[_track];
            if(!acceptsRawGndLocks(track) || !validRawGndKnobValue(_value)) return;
            // GND-NS has a single parameter (slot 0).
            if(track.machine == MachineType::MdGndNsCandidate && _parameter != LockParameter::MdGndPitch) return;
            if(rawGndLockSlotIndex(_parameter) >= int(rawGndLockSlots(track))) return;
        }
		if(isMmPageLockParameter(_parameter))
        {
            // The Monomachine page: integer 0..127 on a Monomachine track; the LFO enumerations must be in range (an invalid lock is dropped).
            const auto& track = m_runtimeTracks[_track];
            if(!isMmMachine(track.machine) || !validRawGndKnobValue(_value)) return;
            const size_t index = mmPageLockIndex(_parameter);
            if(index >= 24)
            {
                mmlfo::Params candidate = track.mdGndFamily.mm.lfo[(index - 24) / 8];
                const uint8_t v = uint8_t(_value);
                switch((index - 24) % 8)
                {
                case 0: candidate.page = v; break; case 1: candidate.dest = v; break; case 2: candidate.trig = v; break; case 3: candidate.wave = v; break;
                case 4: candidate.mult = v; break; case 5: candidate.speed = v; break; case 6: candidate.interlace = v; break; default: candidate.depth = v; break;
                }
                if(!MmMachineCandidate::validLfo(candidate)) return;
            }
        }
		m_runtimeLockMasks[_track].set(static_cast<size_t>(_parameter));
        m_runtimeLockValues[_track][static_cast<size_t>(_parameter)] = _value;
        auto& parameters = m_runtimeTracks[_track];
        if(isMmPageLockParameter(_parameter))
        {
            const size_t index = mmPageLockIndex(_parameter);
            const uint8_t v = uint8_t(_value);
            auto& mm = parameters.mdGndFamily.mm;
            if(index < 24) { mm.page[index] = v; m_mmLockedWords[_track] |= 1u << index; }
            else
            {
                auto& l = mm.lfo[(index - 24) / 8];
                switch((index - 24) % 8)
                {
                case 0: l.page = v; break; case 1: l.dest = v; break; case 2: l.trig = v; break; case 3: l.wave = v; break;
                case 4: l.mult = v; break; case 5: l.speed = v; break; case 6: l.interlace = v; break; default: l.depth = v; break;
                }
            }
            reapplyLiveMachine(_track);
            if(_refresh) beginTrackTransition(_track);
            return;
        }
        applyParameterLockTo(parameters, _parameter, _value);
        if(isMmMachine(parameters.machine) && isRawGndLockParameter(_parameter)) m_mmLockedWords[_track] |= 1u << (24 + size_t(rawGndLockSlotIndex(_parameter)));
        reapplyLiveMachine(_track);
        if(_refresh) beginTrackTransition(_track);
	}

	// GND-NS / GND-IM / GND-EMPTY raw sources. One source word per frame from a 32-frame block
	// that starts at the trigger frame (FNA sub-block policy; the original latches at block
	// boundaries). Controls apply at block boundaries.
	float Engine::renderMdGndPlainSource(SourceVoice& _voice, const TrackParameters& _parameters, const size_t _track)
	{
		if(_parameters.machine == MachineType::MdGndEmptyCandidate) return 0;
		const auto velocity = sourceVelocity(_voice, _parameters);
		if(_voice.mdRawCursor == _voice.mdRawBlock.size())
		{
			// one block of the machine (fnaMachineAdapters.cpp: the former if-ladder, one hook per machine); false = the voice ends
			const auto& hooks = machineHooks(_parameters.machine);
			// A machine change under a sounding note (the track's machine is not the one in the cell) ends the voice, as the previous machine's unprepared object did
			// when it refused its controls; the next note builds the new machine (initSourceVoice).
			if(!hooks.render || !_voice.holds(_parameters.machine) || !(this->*hooks.render)(_voice, _parameters, _track)) { _voice.active = false; return 0; }
			_voice.mdRawCursor = 0;
		}
		const size_t cursor = _voice.mdRawCursor++;
		if(isMmMachine(_parameters.machine) && _track < m_trackCount)
		{
			// the track's stereo output of this frame (the bus contribution; the voices of a polyphonic track add up)
			auto& sum = m_mmStereoSum[_track];
			sum[0] += _voice.mdStereoBlock[0][cursor] * velocity;
			sum[1] += _voice.mdStereoBlock[1][cursor] * velocity;
		}
		return _voice.mdRawBlock[cursor] * velocity;
	}

	// The noise generator runs every block while NS is the track's machine, also when silent.
	void Engine::idleMdGndNoise(SourceVoice& _voice, const TrackParameters& _parameters, const size_t _track)
	{
		// The cached machine renders every block while silent where the recovered DSP does (MachineHooks::idleRenders: the TRX, EFM, P-I, E12 and sample
		// machines keep their noise, phases, envelopes, filters and delay lines moving; GND-NS runs its generator), through the machine's own render hook,
		// only while it is the voice's cached machine and its object is prepared. The others (GND-SIN, GND-IM, INP, MM, MI-VA, MULTI, WAVE) do nothing.
		const auto& hooks = machineHooks(_parameters.machine);
		if(!hooks.idleRenders || _voice.gndKind != uint8_t(_parameters.machine) || !_voice.holds(_parameters.machine) || !(this->*hooks.prepared)(_voice)) return;
		if(_voice.mdRawCursor == _voice.mdRawBlock.size())
		{
			if(!(this->*hooks.render)(_voice, _parameters, _track)) return;
			_voice.mdRawCursor = 0;
		}
		++_voice.mdRawCursor;
	}

	float Engine::renderMdGndSinCandidate(SourceVoice& _voice, const TrackParameters& _parameters,
                                          const GndControlCandidate::Raw* _rawOverride)
	{
		const auto& sine = _parameters.mdGndSinCandidate;
        // Recovered velocity controls the mixer, after the nonlinear shared chain.
        const auto velocity = sourceVelocity(_voice, _parameters);
        if(sine.rawSource)
        {
            if(_voice.mdRawCursor == _voice.mdRawBlock.size())
            {
                // A host edit is latched at the next source-block boundary.
                // Original CPU publication timing is a separate research gate.
                auto controls = _rawOverride ? *_rawOverride : sine.rawControls;
                if(_voice.pitchRatio != 1.0)
                {
                    // Pooled voice transposition: the raw pitch word is exponential, so scaling it (and the
                    // ramp word with it, keeping the sweep's shape) is exact in the raw domain.
                    const auto scale = [&](uint32_t word) {
                        return uint32_t(std::min(double(GndRawSourceCandidate::maximumControl),
                                                 std::floor(double(word) * _voice.pitchRatio + 0.5)));
                    };
                    controls.pitch = scale(controls.pitch);
                    controls.ramp = scale(controls.ramp);
                }
                if(!_voice.mdRawSource.setControls(controls) ||
                   !_voice.mdRawSource.processBlock(m_generatedWave, _voice.mdRawBlock))
                {
                    _voice.active = false;
                    return 0;
                }
                _voice.mdRawCursor = 0;
            }
            return _voice.mdRawBlock[_voice.mdRawCursor++] * velocity;
        }
        if(sine.referenceSource || sine.generatedWaveSource)
        {
            // Derived from the independent source gate: current-phase sample at
            // quarter gain; old ramp determines all32 increments of the block.
            // Hz/tau remain FNA physical controls, not original CPU knob maps.
            if(_voice.mdReferenceFrames == 0)
            {
                const auto finiteOr = [](float value, double fallback) {
                    return std::isfinite(value) ? double(value) : fallback;
                };
                const auto base = std::max(1.0, finiteOr(sine.baseFrequencyHz, 110));
                const auto ramp = std::max(0.0, finiteOr(sine.pitchRampHz, 0));
                const auto ampSeconds = std::max(.0001, finiteOr(sine.amplitudeDecaySeconds, .28));
                const auto rampSeconds = std::max(.0001, finiteOr(sine.pitchRampDecaySeconds, .045));
                _voice.mdReferenceIncrement = (base + ramp * _voice.mdReferenceRamp) * _voice.pitchRatio / m_sampleRate;
                _voice.mdReferenceDecay = portable::exp(-1.0/(ampSeconds*m_sampleRate));   // portable: the same bits on every platform
                _voice.mdReferenceRamp *= portable::exp(-32.0/(rampSeconds*m_sampleRate));
                if(_voice.mdReferenceRamp < 1e-20) _voice.mdReferenceRamp = 0;
            }
            double signal = 0;
            if(sine.generatedWaveSource)
            {
                int32_t word = 0;
                const auto index = static_cast<uint32_t>(_voice.mdReferencePhase * GeneratedMdWave::cycleIndices);
                m_generatedWave.wordAt(index, word);
                // Original source discards fractional phase (no interpolation)
                // and floors the quarter-scaled wave before the amp multiplier.
                const auto quarter = std::floor(double(word) / 4.0);
                signal = std::floor(quarter * _voice.mdReferenceAmplitude) / 8388608.0 * velocity;
            }
            else signal = _voice.mdReferenceAmplitude == 0 ? 0.0 :
                .25*portable::sinTurns(_voice.mdReferencePhase)*_voice.mdReferenceAmplitude*velocity;
            _voice.mdReferencePhase += _voice.mdReferenceIncrement;
            _voice.mdReferencePhase -= std::floor(_voice.mdReferencePhase);
            _voice.mdReferenceAmplitude *= _voice.mdReferenceDecay;
            if(_voice.mdReferenceAmplitude < 1e-20) _voice.mdReferenceAmplitude = 0;
            _voice.mdReferenceFrames = (_voice.mdReferenceFrames+1)%32;
            return static_cast<float>(signal);
        }
		const auto frequency = std::max(1.0f, (sine.baseFrequencyHz + sine.pitchRampHz * _voice.pitchEnvelope) * static_cast<float>(_voice.pitchRatio));
		_voice.phase += frequency / static_cast<float>(m_sampleRate);
		_voice.phase -= std::floor(_voice.phase);

		const auto signal = float(portable::sinTurns(double(_voice.phase))) * _voice.ampEnvelope * velocity;   // portable sine: no libm on the audio path
		_voice.ampEnvelope *= decayCoefficient(sine.amplitudeDecaySeconds, m_sampleRate);
		// The recovered voice holds its pitch-ramp state over a 32-sample
		// synthesis block, while amplitude updates at sample rate. This FNA
		// candidate keeps that timing with an independently defined float decay.
		if(++_voice.mdPitchRampFrames == 32)
		{
			_voice.pitchEnvelope *= decayCoefficient(sine.pitchRampDecaySeconds / 32.0f, m_sampleRate);
			_voice.mdPitchRampFrames = 0;
		}
		if(_voice.ampEnvelope < 0.00005f)
			_voice.active = false;
		return signal;
	}

	StereoFrame Engine::renderSourceFrame(SourceVoice& voice, const TrackParameters& parameters, const size_t _track,
		const GndControlCandidate::Raw* const rawOverride)
	{
		const auto source = parameters.machine == MachineType::MdGndSinCandidate
			? renderMdGndSinCandidate(voice, parameters, rawOverride)
			: renderMdGndPlainSource(voice, parameters, _track);
		// P12c: a stereo CIRCUIT voice hands the chain its right channel (the chain runs both lanes already); every other voice is the same frame twice
		if(parameters.machine == MachineType::MdCircuitCandidate && voice.active && voice.holds(parameters.machine) && voice.mdCircuit().stereo() && voice.mdRawCursor > 0)
			return {source, voice.mdStereoBlock[1][voice.mdRawCursor - 1] * sourceVelocity(voice, parameters)};
		// A Monomachine voice's chain ends in stereo (pan, SWAVE-ENS, the delay, the FX machines)
		if(isMmMachine(parameters.machine) && voice.active && voice.mdRawCursor > 0)
		{
			const auto velocity = sourceVelocity(voice, parameters);
			return {voice.mdStereoBlock[0][voice.mdRawCursor - 1] * velocity, voice.mdStereoBlock[1][voice.mdRawCursor - 1] * velocity};
		}
		return {source, source};
	}

	void Engine::captureTrackFrame(const size_t track, const StereoFrame source)
	{
		m_liveIn[track][0][m_liveFrame] = source.left;
		m_liveIn[track][1][m_liveFrame] = source.right;
	}

	// One frame of a track's source into the block route's input (the chain runs over the 32 frames at the end of the block). A resting track never
	// gets here (Engine::restable, m_trackRest).
	void Engine::renderVoice(const size_t _track)
	{
        if(m_polyVoices[_track] > 1) { renderPolyTrack(_track); return; }
		auto& voice = m_voices[_track];
		advanceTrackTransition(_track);
		const auto& parameters = (!voice.active && _track < m_away.size() && m_away[_track].valid) ? m_away[_track].params : m_smoothedTracks[_track];   // an idle voice keeps playing its cached machine
        const bool logging = int(_track) == m_voiceLogTrack;
        const bool wasEmpty = voice.mdRawCursor == voice.mdRawBlock.size(), wasActive = voice.active;
        if(!voice.active && !isInpMachine(parameters.machine))
        {
            idleMdGndNoise(voice, parameters, _track);
            if(logging && wasEmpty && voice.mdRawCursor == 1) logVoice(parameters, 0, false, false, m_liveRawValid[_track] ? &m_liveRaw[_track] : nullptr);
            captureTrackFrame(_track, {});
            return;
        }
		const auto frame = renderSourceFrame(voice, parameters, _track, m_liveRawValid[_track] ? &m_liveRaw[_track] : nullptr);
		captureTrackFrame(_track, frame);
        if(logging && wasEmpty && wasActive && voice.mdRawCursor == 1) logVoice(parameters, 0, true, false, m_liveRawValid[_track] ? &m_liveRaw[_track] : nullptr);
    }

    // ---- Polyphonic voice pool (docs/SEQUENCER.md (Polyphonic voice pool)) --------------------------------------------

}
