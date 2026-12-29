// Engine, track and mixer control updates, transitions, table source, analysis entry points, applyEvent (split from fnaEngine.cpp 2026-10-28, refactor 5; every function moved verbatim).
#include "fnaEngineInternal.h"

namespace fna
{
    using namespace engineDetail;
    uint32_t Engine::smoothingFrames() const
    {
        return static_cast<uint32_t>(std::max(1.0, std::ceil(m_sampleRate * .005)));
    }

    // The block route (live mode): a track that has been given parameters runs the recovered 32-frame chain. Controls go to
    // the clock, never through ramps. A trigger (snap) does not touch the words.
    void Engine::updateMdTrack(size_t track, bool snap)
    {
        const bool routed = m_liveMode && trackConfigured(track);
        const bool routeSwitched = routed != m_liveBlockTrack[track];
        m_liveBlockTrack[track] = routed;
        awakeSync(track);
        if(routed)
        {
            if(routeSwitched) initLiveTrack(track);
            else if(!snap) { syncLiveWords(track); syncLiveLfo(track, false); }
            return;
        }
        if(m_liveMode && routeSwitched) syncLiveLfo(track, false);   // left the route: its LFO goes inert
        if(m_liveMachineMask[track]) { restoreLiveMachine(track, m_liveMachineMask[track]); m_liveMachineMask[track] = 0; }
    }

    void Engine::updateMdMixer(size_t track, bool snap)
    {
        if(!m_liveMode) return;
        MixerCandidate::Controls controls{};
        bool inverted=false;
        if(trackConfigured(track))
        {
            const auto& p=m_runtimeTracks[track].mdMixer;
            const bool sequenced = m_mdAccent[track] != 0;
            if(!(sequenced ? MixerCandidate::controlsFromAccentKnobs(p.volume,p.level,p.pan,p.delaySend,p.reverbSend,
                                                                      m_mdAccent[track],controls,inverted)
                           : MixerCandidate::controlsFromKnobs(p.volume,p.level,p.pan,p.delaySend,p.reverbSend,
                                                               levelVelocity(m_voices[track]),controls))) return;
            if(!sequenced) inverted = false;
            if(!liveMixerControls(track, controls, inverted)) return;
        }
        // Trigger snapping is an FNA sample-offset event policy. Ordinary edits
        // keep their five millisecond transition even after source silence.
        const bool switched = trackConfigured(track) != m_mdMixerActive[track];
        m_mdMixerActive[track] = trackConfigured(track);
        // A mixer word on the writer path (an LFO, a slide or a knob edit) steps when the writer delivers it: the CPU smoother is the original's only
        // smoothing, the product adds no ramp there (docs/DSP-MD.md (MD unmodulated knob edits: mixer and machine words (review record))). The other edits keep the FNA 5 ms ramp.
        const bool writerMixer = m_liveMode && ((m_liveModMask[track] >> 17) & 0xfu) != 0;
        const auto transition = snap || switched || !m_frame || writerMixer ? 0 : smoothingFrames();
        const bool wavePan = trackConfigured(track) && m_runtimeTracks[track].mdMixer.generatedWavePan;
        if(m_liveDefer && m_liveMixerCount < m_liveMixer.size())
        {
            // Block route: the mixer runs after the track block, so a control change that
            // lands at frame f is replayed in front of mixer frame f.
            m_liveMixer[m_liveMixerCount++] = {m_liveFrame, uint8_t(track), wavePan, controls, transition, inverted};
            return;
        }
        m_mdInverted[track] = inverted;
        applyMixerControls(track, controls, wavePan, transition);
    }

    // The recovered gain law gives the six integer gain words; the float graph holds them as factors and ramps to them.
    void Engine::applyMixerControls(const size_t track, const MixerCandidate::Controls& _controls, const bool wave, const uint32_t transition)
    {
        // K4: with the sends bypassed the delay and reverb words are zero: no send gain, so the send leaves the signal path (level and pan stay).
        MixerCandidate::Controls controls = _controls;
        if(m_tracks[track].stageBypass & StageBypass::Sends) controls.delay = controls.reverb = 0;
        MixGraph::Words words{}, pre{};
        if(!MixerCandidate::gainWords(controls, wave ? &m_generatedWave : nullptr, words)) return;   // an invalid request keeps the old gains
        // The pre-fader gains of a pre send: the same pan and send law with the fader at unity (section 2).
        auto unity = controls;
        unity.level = unityLevelWord;
        if(!MixerCandidate::gainWords(unity, wave ? &m_generatedWave : nullptr, pre)) pre = words;
        m_mixGraph.configureTrack(track, words, transition, &pre);
    }

    void Engine::beginTrackTransition(size_t track)
    {
        updateMdTrack(track);
        updateMdMixer(track);
        if(!m_voices[track].active)
        {
            m_smoothedTracks[track] = m_runtimeTracks[track];
            m_transitionTargets[track] = m_runtimeTracks[track];
            m_trackTransitionRemaining[track] = 0;
        }
        else
        {
            const auto& old = m_transitionTargets[track];
            const auto& target = m_runtimeTracks[track];
            const bool unchanged =
                old.mdGndSinCandidate.baseFrequencyHz == target.mdGndSinCandidate.baseFrequencyHz &&
                old.mdGndSinCandidate.pitchRampHz == target.mdGndSinCandidate.pitchRampHz &&
                old.mdGndSinCandidate.amplitudeDecaySeconds == target.mdGndSinCandidate.amplitudeDecaySeconds &&
                old.mdGndSinCandidate.pitchRampDecaySeconds == target.mdGndSinCandidate.pitchRampDecaySeconds;
            // Even discrete state updates reach the renderer, without restarting unrelated ramps.
            if(!unchanged) m_trackTransitionRemaining[track] = smoothingFrames();
            m_transitionTargets[track] = target;
            if(!m_trackTransitionRemaining[track]) m_smoothedTracks[track] = target;
        }
    }

    void Engine::advanceTrackTransition(size_t track)
    {
        auto& remaining = m_trackTransitionRemaining[track];
        if(!remaining) return;
        auto& current = m_smoothedTracks[track];
        const auto& target = m_runtimeTracks[track];
        auto next = target;
        approach(current.mdGndSinCandidate.baseFrequencyHz, target.mdGndSinCandidate.baseFrequencyHz, remaining); next.mdGndSinCandidate.baseFrequencyHz = current.mdGndSinCandidate.baseFrequencyHz;
        approach(current.mdGndSinCandidate.pitchRampHz, target.mdGndSinCandidate.pitchRampHz, remaining); next.mdGndSinCandidate.pitchRampHz = current.mdGndSinCandidate.pitchRampHz;
        approach(current.mdGndSinCandidate.amplitudeDecaySeconds, target.mdGndSinCandidate.amplitudeDecaySeconds, remaining); next.mdGndSinCandidate.amplitudeDecaySeconds = current.mdGndSinCandidate.amplitudeDecaySeconds;
        approach(current.mdGndSinCandidate.pitchRampDecaySeconds, target.mdGndSinCandidate.pitchRampDecaySeconds, remaining); next.mdGndSinCandidate.pitchRampDecaySeconds = current.mdGndSinCandidate.pitchRampDecaySeconds;
        current = next;
        --remaining;
    }

    void Engine::updateMixerGates()
    {
        const bool solo = std::any_of(m_runtimeTracks.begin(), m_runtimeTracks.end(),
            [](const TrackParameters& p) { return p.solo; });
        for(size_t track = 0; track < m_trackCount; ++track)
        {
            auto& gate = m_mixerGates[track];
            const auto& p = m_runtimeTracks[track];
            m_mixGraph.setTrackSolo(track, p.solo, smoothingFrames());
            const bool silenced = p.muted || (solo && !p.solo);
            // what an FX machine hears of a track: its LEVEL counts, as in the original's own output gain (Y(B+$1f) squared); a muted one feeds none
            const float level = p.mdMixer.level >= 127.0f ? 1.0f : float(p.mdMixer.level) / 128.0f;
            m_mmBusTarget[track] = silenced ? 0.0f : level * level;
            const float target = silenced || mmConsumed(track) ? 0 : 1;   // an insert FX replaces the tracks before it on the bus (docs/MACHINES.md (Monomachine FX machines and the bus model (review record)))
            if(target == gate.target) continue;
            gate.target = target;
            gate.remaining = (m_voices[track].active || (trackConfigured(track) && m_frame)) ? smoothingFrames() : 0;
            if(!gate.remaining) gate.value = target;
        }
    }


    bool Engine::configureMdTrackBlockForAnalysis(const size_t track,
        const MdTrackBlockCandidate::Controls& controls)
    {
        if(track >= m_trackCount || (!m_analysisMdTrackBlockPrepared || m_liveMode)) return false;
        return m_analysisMdTrackBlock[track].configure(controls, m_tableSource);
    }

    namespace
    {
        // Marks a binary that contains original-machine tables (scripts/fna-provenance-check.sh looks for it).
        // Plain text, kept by the linker through Engine::romTablesNotice().
        // The independent build variant (FNA_ROM_TABLES=0) compiles no original data and carries no such marker.
        const char romTablesNoticeText[] =
#if FNA_ROM_TABLES
            "FNA-ROM-TABLES: original-machine lookup tables present (engine/romTables): NOT RELEASABLE until replaced or licensed";
#else
            "";
#endif
    }

    const char* Engine::romTablesNotice() { return romTablesNoticeText; }

    void Engine::setTableSource(const TableSource requested)
    {
        const TableSource source = effectiveTableSource(requested);   // the independent build variant only has Fna
        m_trxSdSource = source == TableSource::Fna ? TrxSdTables::Source::Fna : TrxSdTables::Source::Original;
        m_mdSample.setTableSource(source);
        if(source == m_tableSource) return;
        m_tableSource = source;
        m_mmTables.setSource(source);   // the Monomachine tables (envelopes, delay and filter ROM, SWAVE, noise taps) follow the source too
        refreshE12PairControls();   // E12-RS's level law (its ratio table) follows the table source from the next block
        for(auto& track : m_tracks)   // the P-I-MA control words follow the table source from the next block
        {
            auto& controls = track.mdGndFamily.piMa;
            PiMaCandidate::fromKnobWords(controls.words, piMaTables(), controls);
        }
        for(auto& track : m_tracks)   // the INP control words follow the table source from the next block
            for(size_t kind = 0; kind < InpCandidate::kindCount; ++kind)
            {
                auto& controls = track.mdGndFamily.inp[kind];
                InpCandidate::fromKnobWords(InpCandidate::Kind(kind), controls.words, inpTables(), controls);
            }
        m_liveEqKey.fill(-1);       // recomputed from the published words at the next block
        m_liveDriveKey.fill(-1);
        for(auto& applied : m_liveWords) applied.fill(0xffff);   // filter plans are prepared again from the published words
    }

    bool Engine::eqCoefficientsFromKnobs(const int eqf, const int eqg, TrackEqAudioCandidate::Coefficients& out) const
    {
        return m_tableSource == TableSource::Original ? TrackEqOriginalScalars::coefficients(eqf, eqg, out)
                                                       : TrackEqOffsetLaw::coefficients(eqf, eqg, out);
    }

    bool Engine::eqCoefficientsFromIndices(const int frequencyIndex, const int gain, TrackEqAudioCandidate::Coefficients& out) const
    {
        return m_tableSource == TableSource::Original ? TrackEqOriginalScalars::coefficientsFromIndices(frequencyIndex, gain, out)
                                                       : TrackEqOffsetLaw::coefficientsFromIndices(frequencyIndex, gain, out);
    }

    bool Engine::driveFromBucket(const int bucket, TrackDriveAudioCandidate::Plan& out) const
    {
        return m_tableSource == TableSource::Original ? TrackDriveOriginalGains::plan(bucket, out)
                                                       : TrackDriveKnobLaw::plan(bucket, out);
    }

    bool Engine::configureMdTrackRawEqForAnalysis(const size_t track,
        const TrackEqAudioCandidate::Coefficients& coefficients)
    {
        if(track >= m_trackCount || (!m_analysisMdTrackBlockPrepared || m_liveMode)) return false;
        return m_analysisMdTrackBlock[track].configureRawEq(coefficients);
    }

    bool Engine::configureMdTrackRawEqFromScalarsForAnalysis(const size_t track,
        const TrackEqControlCandidate::Scalars& scalars)
    {
        TrackEqAudioCandidate::Coefficients coefficients;
        if(track >= m_trackCount || (!m_analysisMdTrackBlockPrepared || m_liveMode) ||
           !TrackEqControlCandidate::generate(scalars, coefficients)) return false;
        return m_analysisMdTrackBlock[track].configureRawEq(coefficients);
    }

    bool Engine::configureMdTrackEqFromKnobsForAnalysis(const size_t track, const int eqf, const int eqg)
    {
        TrackEqAudioCandidate::Coefficients coefficients;
        if(track >= m_trackCount || (!m_analysisMdTrackBlockPrepared || m_liveMode) ||
           !eqCoefficientsFromKnobs(eqf, eqg, coefficients)) return false;
        return m_analysisMdTrackBlock[track].configureRawEq(coefficients);
    }

    bool Engine::configureMdTrackDriveFromKnobForAnalysis(const size_t track, const int dist)
    {
        TrackDriveAudioCandidate::Plan plan;
        if(track >= m_trackCount || (!m_analysisMdTrackBlockPrepared || m_liveMode) ||
           dist < 0 || dist > 127 || !driveFromBucket(2 * dist, plan)) return false;
        return m_analysisMdTrackBlock[track].configureRawDrive(plan);
    }

    bool Engine::configureMdTrackRawDriveForAnalysis(const size_t track,
        const TrackDriveAudioCandidate::Plan& plan)
    {
        if(track >= m_trackCount || (!m_analysisMdTrackBlockPrepared || m_liveMode)) return false;
        return m_analysisMdTrackBlock[track].configureRawDrive(plan);
    }

    bool Engine::enableMdTrackGeneratedAmForAnalysis(const size_t track)
    {
        if(track >= m_trackCount || (!m_analysisMdTrackBlockPrepared || m_liveMode)) return false;
        return m_analysisMdTrackBlock[track].enableGeneratedAm();
    }

    bool Engine::processMdTrackBlockForAnalysis(const size_t track, const float* const inputLeft,
        const float* const inputRight, float* const outputLeft, float* const outputRight)
    {
        if(track >= m_trackCount || (!m_analysisMdTrackBlockPrepared || m_liveMode)) return false;
        return m_analysisMdTrackBlock[track].processBlock(inputLeft, inputRight, outputLeft, outputRight, &m_generatedWave);
    }

    void Engine::applyEvent(const Event& event)
    {
        if(event.type == Event::Type::AllNotesOff)
        {
            if(m_moAny) for(size_t t = 0; t < m_trackCount; ++t) midiOutRelease(t, event.frame);
            endAllVoices();
            return;
        }
        if(event.type == Event::Type::Tick)
        {
            controlTick(event.frame, (event.flags & 1u) != 0);
            if(event.flags & 2u) patternStart(event.frame);
            else if(event.flags & 1u) m_patternWindow = false;
        }
        if(event.track >= m_trackCount) return;
        if(m_moAny && m_liveMode && m_moChan[event.track] >= 0 && m_controlRole[event.track] == ControlRole::None) midiOutEvent(event);
        if(m_controlRole[event.track] != ControlRole::None &&
           (event.type == Event::Type::ResetTrackParameters || event.type == Event::Type::SetParameterLock || event.type == Event::Type::Trigger))
        {
            controlEvent(event);
            return;
        }
        switch(event.type)
        {
        case Event::Type::ResetTrackParameters: resetRuntimeTrackParameters(event.track); break;
        case Event::Type::SetParameterLock:
            if(event.layer != 0) setLayerLock(event.track, event.layer, event.parameter, event.value);   // Layers track: a lock of layer 2..4
            else setRuntimeParameterLock(event.track, event.parameter, event.value);
            break;
        case Event::Type::Trigger:
            // 11c: an Amp envelope holds its gate to the note off of a played note or a Monomachine track; an MD trig's gate is computed
            m_ampNoted[event.track] = uint8_t((event.flags & Event::liveNote) != 0 || isMmMachine(m_runtimeTracks[event.track].machine));
            if((event.flags & Event::liveNote) && event.note >= 0 && m_polyVoices[event.track] <= 1 && !isInpMachine(m_runtimeTracks[event.track].machine) && monoNote(event)) break;
            if((event.flags & Event::quietTrig) && !m_voices[event.track].active) break;
            m_mmTrigMask = (event.flags & Event::partialTrig) ? uint8_t(event.ticks & 7) : uint8_t(7); trigger(event.track, event.velocity, event.note, event.semitones, event.mdVelocity, event.flags); m_mmTrigMask = 7; if(event.flags & Event::multiTrig) multiEnvelopeNote(event.track, true); break;
        case Event::Type::Tick: if(m_liveMode) tickSlides(event.frame); break;
        case Event::Type::SlideStart: if(m_liveMode) startSlide(event.track, event.parameter, event.value, event.endValue, event.ticks, event.frame); break;
        case Event::Type::KitLoad: ++m_kitLoadCount; m_lastKitLoad = int32_t(event.value); if(m_liveMode) liveKitLoad(); break;
        case Event::Type::Mute:
            monoClear(event.track);
            m_voices[event.track].active = false;
            if(m_polyVoices[event.track] > 1) endTrackVoices(event.track, true);
            break;
        case Event::Type::NoteOff:
            if(m_liveCapture && m_liveFrame < liveBlock) m_fxOffBits[m_liveFrame].set(event.track);   // 11c: an Amp envelope node releases on this frame
            if((event.flags & Event::liveNote) && event.note >= 0 && m_polyVoices[event.track] <= 1 && !isInpMachine(m_runtimeTracks[event.track].machine) && monoNote(event)) break;
            if(isMmMachine(m_runtimeTracks[event.track].machine) && !m_tracks[event.track].layers.layered())   // a Layers track releases by pool voice (every layer, whatever its machine)
            {
                size_t at = event.track;
                for(int hop = 0; hop < 7; ++hop)
                {
                    noteOffMm(at, event);
                    const auto next = m_runtimeTracks[at].triggerTarget;
                    if(next < 0 || int(next) >= int(m_trackCount) || size_t(next) == event.track || !isMmMachine(m_runtimeTracks[size_t(next)].machine)) break;
                    at = size_t(next);
                }
            }
            else if(m_polyVoices[event.track] > 1) releasePoolNote(event.track, event.note);
            else if(const auto off = machineHooks(m_runtimeTracks[event.track].machine).noteOff)   // P12b: the monophonic voice of a machine that releases itself
            {
                auto& voice = m_voices[event.track];
                if(voice.active && voice.holds(m_runtimeTracks[event.track].machine)) (this->*off)(voice);
            }
            if(event.flags & Event::multiTrig) multiEnvelopeNote(event.track, false);
            break;
        case Event::Type::AllNotesOff: break;
        }
    }

    bool Engine::processGndSourceForAnalysis(size_t track, float* output, size_t frames,
                                            const Event* events, size_t eventCount)
    {
        if(track >= m_trackCount || (frames && !output) || (eventCount && !events) ||
           !isGndFamilyMachine(m_runtimeTracks[track].machine)) return false;
        for(size_t i=0;i<eventCount;++i)
            if((events[i].type != Event::Type::AllNotesOff && events[i].track != track) ||
               (i && events[i].frame < events[i-1].frame)) return false;
        size_t nextEvent=0;
        // A polyphonic track (an own poly machine is one by default) plays through the pool: its frames are the pool's per-frame sum and, for Para / Poly, the
        // track chain the end of each 32-frame block runs over it (renderPolyChains), read back from the block route's input.
        const bool pooled = m_polyVoices[track] > 1;
        size_t blockStart = 0;
        const auto flushBlock = [&](const size_t end) {
            renderPolyChains();
            for(size_t k = blockStart; k < end; ++k) output[k] = m_liveIn[track][0][k - blockStart];
            blockStart = end;
        };
        for(size_t i=0;i<frames;++i,++m_frame)
        {
            while(nextEvent<eventCount && events[nextEvent].frame<=m_frame) applyEvent(events[nextEvent++]);
            if(m_mmPolyPending) servicePolyStarts();
            pushInputFrame();
            if(pooled)
            {
                m_liveFrame = uint8_t(i - blockStart);
                renderVoice(track);
                if(m_liveFrame + 1 == liveBlock) flushBlock(i + 1);
                continue;
            }
            advanceTrackTransition(track);
            if(!m_voices[track].active && !isInpMachine(m_smoothedTracks[track].machine)) { idleMdGndNoise(m_voices[track], m_smoothedTracks[track], track); output[i] = 0; }
            else output[i] = m_smoothedTracks[track].machine == MachineType::MdGndSinCandidate
                ? renderMdGndSinCandidate(m_voices[track],m_smoothedTracks[track])
                : renderMdGndPlainSource(m_voices[track],m_smoothedTracks[track],track);
        }
        if(pooled && blockStart < frames) flushBlock(frames);
        m_inputRemaining = 0;
        return true;
    }

    // ---- Live recovered block route -------------------------------------------------------

}
