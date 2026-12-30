#pragma once

#include "fnaEngine.h"
#include "fnaHeapArray.h"
#include "fnaPlayer.h"

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>

namespace fna
{
	constexpr size_t maximumPatternSteps = 64;
	constexpr int32_t maximumMicroTimingFrames = 2400;

	// Trig conditions (docs/SEQUENCER.md (Sequencer features on top of the exact Machinedrum sequencer)). None is the plain trig; every other kind decides whether the trig plays.
	// Cycle is A:B (plays on the A-th of every B loops of the track's pattern), the Not forms are the inverse. Pre and Nei look
	// at the last condition result of the same track and of the track before it. Fill is the sequencer's fill flag.
	enum class TrigCondition : uint8_t { None = 0, Fill, NotFill, Pre, NotPre, Nei, NotNei, First, NotFirst, Cycle, NotCycle };
	constexpr uint8_t trigConditionCount = 11;
	constexpr uint8_t maximumCycleLength = 8;
	constexpr uint8_t maximumRatchetCount = 8;
	constexpr uint8_t maximumRatchetRate = 32;
	constexpr int32_t maximumRatchetCurve = 100;
	// CAP9 grace hits (flam 1, drag 2, ruff 3): up to three soft hits before the step's own, each `graceGap` frames apart, the last one `graceGap` frames before the main hit.
	constexpr uint8_t maximumGraceCount = 3;
	constexpr int32_t maximumGraceGapFrames = 800;      // 3 x 800 = the micro-timing reach, so the look-ahead of the scheduler covers every grace hit
	// CAP8 per-track speed: 0 = 1X (the pattern's step rate), 1 = 3/4X, 2 = 3/2X, 3 = 2X.
	constexpr uint8_t maximumTrackSpeed = 3;
	// Length of a track's step in sixths of a tick, for a pattern step of _stepTicks ticks: 1X = the pattern step, 3/4X = 4/3 of it, 3/2X = 2/3, 2X = 1/2 (exact for every pattern multiplier: 3, 4, 6, 8, 12, 24, 48 ticks).
	constexpr uint32_t trackStepSixths(const uint32_t _stepTicks, const uint32_t _speed)
	{
		return _speed == 1 ? _stepTicks * 8 : _speed == 2 ? _stepTicks * 4 : _speed == 3 ? _stepTicks * 3 : _stepTicks * 6;
	}
	// Velocity multiplier of hit _index of _count under a ratchet curve in percent: 1 at the first hit, 1 + curve / 100 at the last.
	inline float ratchetScale(const int32_t _curve, const uint32_t _index, const uint32_t _count)
	{
		if(_count < 2 || _curve == 0) return 1.0f;
		const float scale = 1.0f + float(_curve) * 0.01f * float(_index) / float(_count - 1);
		return scale < 0.0f ? 0.0f : scale;
	}

	// The Monomachine arpeggiator of one track (docs/MACHINES.md (Monomachine arpeggiator and transposes); the pattern's arp block): mode 0 OFF (1 KEY, 2 SID, 3 ADD play alike from a sequencer, but SID needs two notes), play 0 TRUE (the entry order of the chord),
	// 1 UP, 2 DOWN, 3 CYCLE, 4 RND; range 0..8 octaves above; ojmp 0..15 (the last notes of each octave pass jump one octave up); speed 0..95 (a note every speed + 1 ticks); trigs bit 0 AMP,
	// 1 FLT, 2 LFO (the envelopes an arp note fires again); length 1..16 steps of the rhythm and offset strip, steps[i] 0x40 + the offset in semitones (-24..24), 0xff muted.
	struct MmArp
	{
		uint8_t mode = 0, play = 0, range = 0, ojmp = 0, speed = 0, trigs = 7, length = 16;
		std::array<uint8_t, 16> steps{0x40, 0x40, 0x40, 0x40, 0x40, 0x40, 0x40, 0x40, 0x40, 0x40, 0x40, 0x40, 0x40, 0x40, 0x40, 0x40};
		// Whether a trig of so many notes runs it: SID leaves one note alone (demo pattern 26 on OS 1.32b).
		[[nodiscard]] bool runs(const size_t _notes) const { return mode != 0 && (mode != 2 || _notes > 1); }
		bool operator==(const MmArp& _o) const { return mode == _o.mode && play == _o.play && range == _o.range && ojmp == _o.ojmp && speed == _o.speed && trigs == _o.trigs && length == _o.length && steps == _o.steps; }
	};
	constexpr uint8_t mmScaleOff = 0, mmScaleFix = 1, mmScaleMajor = 2, mmScaleMinor = 3;
	// A note through the Monomachine's transposes (pattern + track semitones, then the scale: notes outside MAJ / MIN of the key snap down to the scale); -1 when the result leaves 0..127.
	inline int mmTransposedNote(const int _note, const int _semitones, const uint8_t _scale, const uint8_t _key)
	{
		int note = _note + _semitones;
		if(note < 0 || note > 127) return -1;
		if(_scale == mmScaleMajor || _scale == mmScaleMinor)
		{
			static constexpr bool major[12] = {true, false, true, false, true, true, false, true, false, true, false, true};
			static constexpr bool minor[12] = {true, false, true, true, false, true, false, true, true, false, true, false};
			const bool* const degrees = _scale == mmScaleMajor ? major : minor;
			for(int guard = 0; guard < 12 && !degrees[((note - int(_key) % 12) % 12 + 12) % 12]; ++guard) --note;
			if(note < 0) return -1;
		}
		return note;
	}

	// Transport and step scheduling are part of the portable audio core. Hosts feed it
	// declarative pattern and transport commands, then render the resulting sample-frame events.
	//
	// Two schedulers share the pattern store. The established one (default) plays a swung step grid in sample frames.
	// The Machinedrum mode (setMdMode, enabled by Session::prepareLive; docs/SEQUENCER.md (Machinedrum sequencer in the live engine)) plays the original's
	// sequencer: an integer tick clock, ticks per step by tempo multiplier, swing as a fraction of a step, accent as
	// the mixer velocity word, parameter slide, trigs serviced on a 96-frame lattice, queued pattern with its cutoff,
	// linked-kit load, mute and unmute timing.
	class Sequencer
	{
	public:
		// ---- Machinedrum timing constants (44,100 Hz internal clock; docs/SEQUENCER.md (Machinedrum sequencer in the live engine)) ----
		static constexpr uint32_t tickNumerator = 2646000;     // tick = tickNumerator / tempoWord frames
		static constexpr uint32_t serviceLattice = 96;          // trigs are serviced on multiples of 96 frames
		// Monomachine tracks (docs/MACHINES.md (Monomachine sequencer timing (review record, audit gap 4)), docs/MACHINES.md (Monomachine CPU pass structure and the 0/16/32-frame service jitter (review record))): the CPU sets a track's pending trig some frames after the tick (step ticks: mmStepService + per track), the next control pass
		// that visits the track hands the record to the DSP at a send slot of the track's own 16-frame lattice (phase mmServicePhase[track]; the six tracks are sent in different interrupts of a
		// ring of six). Expected values over the original's unpredictable 0/16/32-frame jitter; tenths of a frame. The event is at the slot.
		static constexpr uint32_t mmServiceLattice = 16;
		static constexpr uint32_t mmServicePhase[6] = {5, 11, 0, 1, 5, 11};
		static constexpr uint32_t mmServiceOffset10[6] = {98, 160, 363, 208, 170, 158};   // visit + send offset after the pending set
		static constexpr uint32_t mmStepService10 = 208;       // tick -> pending of the first trigging track of a step
		static constexpr uint32_t mmStepServiceTrack10 = 15;   // per further trigging track (up to five)
		static constexpr uint32_t mmStepServiceRank10 = 34;    // per trigging track before this one
		static constexpr uint32_t mmArpService10 = 120;        // an arp note's tick (fitted together with the offsets)
		static constexpr uint64_t mmServiceSlot(size_t _track, uint64_t _frame, uint32_t _delay10)
		{
			const uint32_t t = uint32_t(_track % 6);
			const int64_t x = int64_t(_frame) * 10 + int64_t(_delay10) + int64_t(mmServiceOffset10[t]) - int64_t(mmServicePhase[t]) * 10;
			const int64_t k = x <= 0 ? 0 : (x + 159) / 160;
			return uint64_t(int64_t(mmServicePhase[t]) + 16 * k);
		}
		static constexpr uint32_t serviceWaitBase = 13;         // a pass that starts less than 14 frames after a tick services its trigs one point later (one track)
		// The control pass only services the trigs of a tick once the sequencer has finished the tick's work: about 14 frames, and 1.5 more for every further
		// track that trigs in it. A pass that starts earlier services them one lattice point later (docs/DSP-MD.md (Several tracks at once on the MD control path (review record))).
		static constexpr uint32_t minimumTempoWord = 720;       // 30 BPM
		static constexpr uint32_t maximumTempoWord = 7200;      // 300 BPM
		static constexpr uint32_t swingScale = 16384;           // swing amount is a 14-bit fraction of a step
		static constexpr uint32_t maximumAccentAmount = 127;
		// Ticks per step for the pattern's tempo-multiplier field 0..6 (x1, x2, x3/4, x3/2, x1/2, x1/4, x1/8; fna.project/19). Bounded: 3..48.
		static constexpr uint32_t maxMultiplier = 6;
		static constexpr uint32_t ticksPerStep(uint32_t _multiplier) { return _multiplier == 1 ? 3 : _multiplier == 2 ? 8 : _multiplier == 3 ? 4 : _multiplier == 4 ? 12 : _multiplier == 5 ? 24 : _multiplier == 6 ? 48 : 6; }
		// The tempo word T = BPM * 24 (rounded, clamped to the original's range).
		static uint32_t tempoWordForBpm(float _bpm);
		// The velocity word V of the original mixer writer: -128 plain, 128 + 2 * amount accented.
		static constexpr int32_t velocityWord(bool _accent, uint32_t _amount) { return _accent ? 128 + 2 * int32_t(_amount > 127 ? 127 : _amount) : -128; }

		void prepare(double _sampleRate, size_t _trackCount = trackGroupSize);
		[[nodiscard]] size_t trackCount() const { return m_trackCount; }
		void setPatternLength(size_t _track, size_t _length);
		void setStep(size_t _track, size_t _step, bool _enabled);
		void setStepProbability(size_t _track, size_t _step, float _probability);
		void setStepVelocity(size_t _track, size_t _step, float _velocity);
		void setStepMicroTiming(size_t _track, size_t _step, int32_t _offsetFrames);
		void setStepRetriggerCount(size_t _track, size_t _step, uint32_t _count);
		// Ratchet shape. Rate 0 spreads the retrigger count over the step (the default); 1..32 is the number of hits per step the
		// spacing is taken from, so count 4 at rate 8 plays four hits an eighth of a step apart. Curve -100..100 percent ramps
		// the velocity from the first hit to the last (0 = flat, -100 fades to silence, 100 doubles). Out of range values are clamped.
		void setStepRatchet(size_t _track, size_t _step, uint32_t _count, uint32_t _rate, int32_t _curve);
		// The same without touching the retrigger count.
		void setStepRatchetShape(size_t _track, size_t _step, uint32_t _rate, int32_t _curve);
		// CAP9 grace hits of a step: _count 0..3 soft hits before the main hit, _gapFrames 1..800 apart (the last _gapFrames before the main hit), each at _velocityPercent 5..100 of the main hit's
		// velocity. The main hit stays on the grid; the grace hits are scheduled ahead of it like a negative micro-timing. Out of range values are clamped.
		void setStepGrace(size_t _track, size_t _step, uint32_t _count, int32_t _gapFrames, uint32_t _velocityPercent);
		// CAP8: this track's speed against the pattern's step rate (0 1X, 1 3/4X, 2 3/2X, 3 2X) of the pattern being edited. Track 0 is the pattern clock and ignores it.
		void setTrackSpeed(size_t _track, uint32_t _speed);
		// CAP3 project tuning: the pitch of MIDI note `_note` in cents above its 12-TET value (docs/SEQUENCER.md (Project tuning (CAP3))); 0 everywhere is 12-TET. Message thread only,
		// between renders; the sequencer reads the 128-entry table when it writes a note event, so the audio callback does only a table read.
		void setNoteTuning(size_t _note, float _cents);
		void clearNoteTuning() { m_noteCents.fill(0.0f); }
		// The pitch of a note in semitones from C4 (MIDI 60) through the project tuning; the engine turns it into the voice's pitch word.
		[[nodiscard]] float noteSemitones(const int _note) const { return float(_note - 60) + (_note >= 0 && _note < 128 ? m_noteCents[size_t(_note)] / 100.0f : 0.0f); }
		// Trig condition of a step. For Cycle and NotCycle _a is 1.._b and _b 2..8; other kinds ignore both. False for an
		// unknown kind or an invalid cycle.
		bool setStepCondition(size_t _track, size_t _step, TrigCondition _kind, uint32_t _a, uint32_t _b);
		// Resets probability, velocity, micro-timing, ratchet and condition of every step of a track to the plain trig
		// (locks and flags stay). Used before a pattern is written again so no stale setting survives.
		void clearStepTrigs(size_t _track);
		// The fill flag the FILL / !FILL conditions read. The page and the host keep it as a momentary or a latched key.
		void setFill(bool _on) { m_fill = _on; }
		[[nodiscard]] bool fill() const { return m_fill; }
		// False means invalid ID/value/index or no free slot for an active lock.
		bool setStepLock(size_t _track, size_t _step, LockParameter _parameter, float _value, bool _active, uint8_t _layer = 0);   // _layer 1..3: a lock of layer 2..4 of a Layers track (docs/MULTI.md)
		void clearStepLocks(size_t _track);
		void setSwing(float _percent);
		// Monomachine arpeggiator and transposes of a track of the pattern being edited (docs/MACHINES.md (Monomachine arpeggiator and transposes)); the pattern transpose is shared by the pattern's tracks.
		void setMmArp(size_t _track, const MmArp& _arp);
		// TRIG POS of the kit: the Monomachine track that a trig of this one trigs too (-1 none).
		void setMmTrigTarget(size_t _track, int8_t _target) { if(_track < m_mmTrigTarget.size()) m_mmTrigTarget[_track] = _target; }
		void setMmTranspose(size_t _track, int _semitones, uint8_t _scale, uint8_t _key);
		void setMmPatternTranspose(int _semitones);
		void setMmTrack(size_t _track, bool _mm) { if(_track < m_trackCount) { editPat(_track).mm = _mm; } }
		[[nodiscard]] MmArp mmArp(size_t _track) const { return _track < m_trackCount ? m_sets[m_editing].patterns[_track].arp : MmArp{}; }
		[[nodiscard]] int mmTrackTranspose(size_t _track) const { return _track < m_trackCount ? m_sets[m_editing].patterns[_track].transpose : 0; }
		// The step the next scheduled event of _track will come from (0 = the pattern start). While playing it is the
		// number of steps already handed to the renderer modulo the track's pattern length, so a host that sees it return to 0
		// knows the last step of the pattern has just been scheduled. Read-only; the web page uses it as its transport clock.
		[[nodiscard]] size_t playheadStep(size_t _track) const { return _track < m_trackCount ? m_sets[m_active].patterns[_track].position : 0; }
		void setTransport(bool _playing, float _tempo, uint64_t _currentFrame);
		// Starts (or re-starts, i.e. seeks) playback so that _currentFrame corresponds to
		// _positionSteps sixteenth-note steps from the start of the pattern (host PPQ * 4). The
		// whole part selects the step and swing phase, the fraction the offset into that step: the
		// next step is scheduled (1 - fraction) of its swung duration after _currentFrame, and
		// each track's pattern position follows its own length. A step that began before the
		// position is not played. Position 0 equals setTransport(true, ...). Non-finite or negative
		// positions count as 0. Probabilistic steps draw from the random state as usual, so
		// equality with a run from 0 holds for steps with probability 1. No allocation or locking.
		void setTransportAt(float _tempo, uint64_t _currentFrame, double _positionSteps);

		// Appends events in frame order for [_startFrame, _endFrame). No allocation or locking occurs here.
		[[nodiscard]] size_t appendEvents(uint64_t _startFrame, uint64_t _endFrame, Event* _events,
		                                  size_t _capacity);

		// The same, and for each event written the absolute step it belongs to (steps since Start; 0 for events that belong to no step: Tick, KitLoad, the established
		// scheduler's). The events themselves are exactly what appendEvents writes (the pocket layer, docs/SEQUENCER.md (Clock and pocket) 2.4, reads the side array).
		[[nodiscard]] size_t appendEvents(uint64_t _startFrame, uint64_t _endFrame, Event* _events, size_t _capacity, uint32_t* _eventSteps);
		// The tracks that trigged in an absolute step, bit n = track n (MD mode; 0 once the step has left a 256-step window). Pocket FLAM uses it.
		[[nodiscard]] TrackMask stepTrigMask(uint64_t _step) const { const auto& slot = m_stepMasks[_step & 255]; return slot.step == _step ? slot.mask : TrackMask{}; }

        // Checked research scheduling on caller-owned trial state. Failure may
        // mutate this Sequencer; callers must discard the trial on rejection.
        // Detects dropped deferred events or due events left behind at capacity.
        static constexpr uint64_t maximumCheckedFrame = uint64_t{1} << 48;
        bool appendEventsChecked(uint64_t start, uint64_t end, Event* events,
                                 size_t capacity, size_t& count);

		// ---- Machinedrum mode (docs/SEQUENCER.md (Machinedrum sequencer in the live engine)). Setters are stored in every mode; only the mode plays them. ----
		void setMdMode(bool _enabled) { m_mdMode = _enabled; }
		[[nodiscard]] bool mdMode() const { return m_mdMode; }
		// Pattern fields (of the pattern being edited, see stagePattern).
		void setTempoMultiplier(uint32_t _multiplier);            // 0..6
		void setSwingAmount(uint32_t _amount);                    // 14 bit; 16384 and more is masked to 14 bit
		void setAccentAmount(uint32_t _amount);                   // 0..127
		// Per-track swing override: the amount (14 bit, or -1 = follow the pattern) and whether the track plays its own swing steps
		// (setStepSwing) instead of the pattern's (setPatternSwing). Both default to following the pattern.
		void setTrackSwingAmount(size_t _track, int32_t _amount);
		void setTrackSwingOwn(size_t _track, bool _own);
		void setAccentEditAll(bool _all);
		void setSlideEditAll(bool _all);
		// Per-track step flags (used when the matching EditAll is false) and pattern-wide step flags (EditAll true).
		void setStepAccent(size_t _track, size_t _step, bool _on);
		void setStepTrigMask(size_t _track, size_t _step, uint8_t _mask);
		void setStepSlide(size_t _track, size_t _step, bool _on);
		void setStepSwing(size_t _track, size_t _step, bool _on);
		void setPatternAccent(size_t _step, bool _on);
		void setPatternSlide(size_t _step, bool _on);
		void setPatternSwing(size_t _step, bool _on);
		// Track mute for the trigs (docs/SEQUENCER.md (Machinedrum sequencer in the live engine) "Mute"): a mute takes effect for every step whose tick is at or after
		// _frame; an unmute from the first step that starts at or after it. (The original plays an unmuted track one step later still, so an unmute just
		// before the one loses it; here it is heard.) Safe at any time; the frame is an internal frame.
		void setTrackMuted(size_t _track, bool _muted, uint64_t _frame);
		// Quantised (Prep) mutes, E1: stageMutes holds a mask of muted tracks (bit n = track n) that is applied, track by track through setTrackMuted
		// with the frame of the tick, at the first step start that begins a bar (absolute step a multiple of barSteps). Sample-accurate and
		// allocation-free. A later stageMutes replaces the held one; cancelStagedMutes drops it. takeAppliedMutes returns (once) the mask that
		// was applied, so the owner can mirror it into its own state.
		static constexpr uint64_t barSteps = 16;
		// _withPattern: at the switch to the queued pattern instead of a bar line (a song row's mutes).
		void stageMutes(const TrackMask& _mask, bool _withPattern = false) { m_stagedMutes = _mask; m_mutesStaged = true; m_mutesWithPattern = _withPattern; }
		void cancelStagedMutes() { m_mutesStaged = false; }
		[[nodiscard]] bool mutesStaged() const { return m_mutesStaged; }
		[[nodiscard]] const TrackMask& stagedMutes() const { return m_stagedMutes; }
		bool takeAppliedMutes(TrackMask& _mask) { if(!m_mutesApplied) return false; _mask = m_appliedMutes; m_mutesApplied = false; return true; }
		// Chain end (fna.events.v2): passes() counts the passes of the playing pattern that have ended (the position returned to step 0 at a step
		// start). stopAtPatternEnd(true) arms a halt: at the next pass end the sequencer starts no further step (Machinedrum mode; the notes of the last
		// step play out) and reports it once through takeChainEnded(). A halted sequence is a stopped one: setTransport / continueTransport resume it.
		// Allocation-free, safe on the audio thread. Stopped, arming does nothing until Start.
		void stopAtPatternEnd(bool _on) { m_stopAtEnd = _on; }
		[[nodiscard]] bool stopArmed() const { return m_stopAtEnd; }
		[[nodiscard]] uint32_t passes() const { return m_passes; }
		bool takeChainEnded() { if(!m_chainEnded) return false; m_chainEnded = false; return true; }
		// Resumes a stopped sequence where it stopped (tick within the step preserved); Start is setTransport(true, ...).
		void continueTransport(float _tempo, uint64_t _currentFrame);
		// Pattern queue. stagePattern starts editing a second pattern (blank, or a copy of the playing one); every pattern
		// setter then writes it. queueStaged ends the staging: the staged pattern replaces the playing one at the pattern end
		// when it was queued (at _frame) before the last tick of the pattern, otherwise one loop later. (The original Machinedrum
		// closes one step earlier, the Monomachine as here: with one rule both change together.)
		// _kit >= 0 links a kit: a KitLoad event is emitted one tick before the new pattern when the kit differs from the
		// current one. Stopped: the switch happens at once. cancelStaged drops the staged pattern and the queue.
		void stagePattern(bool _copyPlaying);
		void queueStaged(int32_t _kit, uint64_t _frame);
		void cancelStaged();
		[[nodiscard]] bool stagingPattern() const { return m_editing != m_active; }
		[[nodiscard]] bool patternQueued() const { return m_queued; }
		// It was queued in time for the end of this pass.
		[[nodiscard]] bool switchesAtEnd() const { return m_queued && (!m_cutoffSeen || m_queuedFrame < m_cutoffFrame); }
		// The kit number of the playing pattern (-1 none). Set by a switch with a linked kit or by setCurrentKit.
		void setCurrentKit(int32_t _kit) { m_currentKit = _kit; }
		[[nodiscard]] int32_t currentKit() const { return m_currentKit; }
		// MID and CTR machines (docs/DSP-MD.md (MID and CTR machines (review record))). A control track's trig is not serviced on the 96-frame lattice: a MID trig is handed to the
		// engine at the step's own frame (the machine sends its MIDI a few frames after the tick), a CTR trig one tick before it (the control
		// machines write their targets ahead of the trig). Its locks are the kit words 160 + p. No retriggers.
		enum class ControlKind : uint8_t { None, Midi, Ctr };
		void setControlTrack(size_t _track, ControlKind _kind);
		// Players (docs/PLAYERS.md, Core C4s): slot 0..15. A Player of a driving type decides the trigs of the tracks its outputs name (the first
		// output that names a track wins, by slot then output order); every other track plays its own steps. Project-wide, not part of a pattern.
		// Copies a fixed-size value: no allocation, so the audio thread may call it (the Applier does).
		void setPlayer(size_t _slot, const Player& _player);
		// The control layer's live density offset of a Player (added to its density, clamped 0..127).
		void setPlayerDensityOffset(size_t _slot, int _offset);
		void clearPlayers();
		[[nodiscard]] const Player& player(size_t _slot) const { return m_players[_slot < maximumPlayers ? _slot : 0]; }
		[[nodiscard]] int playerDriving(size_t _track) const { return _track < maxTrackCount ? m_drive[_track].player : -1; }
		// Bit p = a lock on kit word p of the control track somewhere in the playing pattern (a CTR machine writes these at the start).
		[[nodiscard]] uint32_t controlLockRows(size_t _track) const;
		// Read-only state for tests and hosts.
		[[nodiscard]] uint32_t tempoWord() const { return m_tempoWord; }
		[[nodiscard]] bool playing() const { return m_playing; }
		[[nodiscard]] uint64_t stepCounter() const { return m_stepAbs; }
		// The running step in internal frames at the running tempo (the pocket scales its offsets by the beat it makes).
		[[nodiscard]] double stepFrames() const { return double(m_stepTicks) * double(tickNumerator) / double(m_tempoWord); }
		// The song position (docs/SEQUENCER.md (Clock and pocket) 1.1): quarters (steps / 4) at an internal frame (fractional: a host frame is not a whole internal frame), read from the MD tick clock as it is now, and the quarters
		// one internal frame lasts at the running tempo. Between ticks the position is interpolated at the tick's length. MD mode only (valid is false in the
		// established mode and before a first Start). A stopped sequencer with a sequence to continue reports where it would continue (playing false).
		struct SongPosition { bool valid = false; bool playing = false; double quarters = 0.0; double quartersPerFrame = 0.0; };
		[[nodiscard]] SongPosition songPosition(double _frame) const;

	private:
        size_t appendEventsInternal(uint64_t start, uint64_t end, Event* events,
                                    size_t capacity, bool* overflow);
		static constexpr size_t maximumDeferredEvents = 512;
		struct Pattern
		{
			static constexpr size_t maximumLocksPerStep = 32;   // on one trig of one track; a pattern has no lock count (2026-11-01)
			struct Lock
			{
				LockParameter parameter = LockParameter::Frequency;
				bool active = false;
				uint8_t layer = 0;   // Layers track: 0 = the track (layer 1), 1..3 = layer 2..4
				float value = 0.0f;
			};
			struct Step
			{
				bool enabled = false;
				float probability = 1.0f;
				float velocity = 1.0f;
				int32_t microTimingFrames = 0;
				uint8_t retriggerCount = 1;
				uint8_t ratchetRate = 0;
				int8_t ratchetCurve = 0;
				uint8_t graceCount = 0, graceVelocity = 60;
				int16_t graceGap = 0;
				TrigCondition condition = TrigCondition::None;
				uint8_t conditionA = 1, conditionB = 2;
				uint8_t trigMask = 7;	// Monomachine: the envelopes the step fires (bit 0 AMP, 1 FLT, 2 LFO)
				std::array<Lock, maximumLocksPerStep> locks{};
			};
			std::array<Step, maximumPatternSteps> steps{};
			size_t length = 16;
			size_t position = 0;
			uint8_t speed = 0;          // CAP8: 0 1X, 1 3/4X, 2 3/2X, 3 2X against the pattern's step rate (track 0 ignores it: it is the pattern clock)
			uint32_t cycle = 0;         // loops of this track's pattern since the start or the last pattern switch
			// Machinedrum flags, bit n = step n: accent, slide and swing of this track (used when the pattern's EditAll is off).
			uint64_t accent = 0, slide = 0, swing = 0;
			// Swing override of this track (Radek, 2026-10-26): the pattern's swing amount and swing steps apply unless the track has its
			// own. swing (above) is the track's own swing steps, played while ownSwingSteps; ownSwingAmount < 0 follows the pattern.
			bool ownSwingSteps = false;
			int32_t ownSwingAmount = -1;     // 14 bit, or -1: follows the pattern's amount
			MmArp arp;                       // Monomachine arpeggiator (docs/MACHINES.md (Monomachine arpeggiator and transposes))
			int8_t transpose = 0;            // the track's own transpose, semitones
			uint8_t scale = 0, key = 0;      // scale lock and its key
			bool mm = false;                 // a Monomachine track: the transposes and the arpeggiator apply (set with them; Session marks the Monomachine tracks for the pattern transpose)
		};
		// A pattern as the original holds it: one pattern per slot, fields shared by all tracks.
		struct PatternSet
		{
			HeapArray<Pattern, maxTrackCount> patterns;   // 14 KB per track: on the heap (fnaHeapArray.h), built with the set
			uint8_t multiplier = 0;             // tempo multiplier 0..6
			uint16_t swingAmount = 0;           // 14 bit
			uint8_t accentAmount = 0;           // 0..127
			bool accentAll = false, slideAll = false;   // accent and slide: each track's own (swing: the pattern's steps unless the track has its own, Pattern::ownSwingSteps)
			int8_t patternTranspose = 0;        // Monomachine: added to every track's transpose
			uint64_t globalAccent = 0, globalSlide = 0;
			uint64_t globalSwing = 0xaaaaaaaaaaaaaaaaull;   // odd steps: the established swing grid
			uint32_t negativeSteps = 0;         // steps with a negative micro-timing: the scheduler looks ahead while any exists
			// In place: a PatternSet is about 0.9 MB, more than the WebAssembly stack, so it is never built as a temporary.
			void reset()
			{
				for(auto& pattern : patterns) { pattern = Pattern{}; pattern.length = 16; }
				multiplier = 0; swingAmount = 0; accentAmount = 0; patternTranspose = 0;
				accentAll = false; slideAll = false;
				globalAccent = globalSlide = 0;
				globalSwing = 0xaaaaaaaaaaaaaaaaull;
				negativeSteps = 0;
			}
		};

		[[nodiscard]] double framesPerStep() const;
		[[nodiscard]] double currentStepDuration() const;
		[[nodiscard]] float nextRandomUnit();
		void insertDeferredEvent(const Event& _event, bool* overflow = nullptr);
		[[nodiscard]] Pattern& pat(size_t _track) { return m_sets[m_active].patterns[_track]; }
		[[nodiscard]] Pattern& editPat(size_t _track) { return m_sets[m_editing].patterns[_track]; }
		[[nodiscard]] PatternSet& editSet() { return m_sets[m_editing]; }
		[[nodiscard]] PatternSet& activeSet() { return m_sets[m_active]; }

		// ---- Machinedrum scheduler ----
		// The pending-record ring. The look-ahead of appendEventsMd (a negative micro-timing, a CTR machine) reserves a whole tick's worst case for every
		// track (ratchets + the trig + grace notes) before it schedules the tick: the ring has to hold that for the largest edition plus the pending trigs,
		// or the look-ahead never runs and a 128-track session with one early step goes silent (found 2026-10-28 at 128 prepared tracks in the browser).
		static constexpr size_t maximumRecords = 2048;
		static_assert(maximumRecords >= maxTrackCount * (size_t(maximumRatchetCount) + 1 + size_t(maximumGraceCount)) + 2 + 256, "the look-ahead reservation of every track leaves room for pending trigs");
		enum class RecordKind : uint8_t { Trig, Retrig, Slide, Tick, KitLoad, NoteOff, ArpNote };
		struct Record
		{
			struct Entry { LockParameter parameter; uint8_t layer; float value; float end; };
			uint64_t frame = 0;      // frame the events are emitted at (trig: the service slot - 1; slide: the slot)
			uint64_t slot = 0;       // service slot: the first multiple of the lattice after the trig
			RecordKind kind = RecordKind::Trig;
			uint8_t track = 0;
			uint8_t count = 0;
			int16_t mdVelocity = 0;
			uint16_t ticks = 0;     // Slide: tick count. Tick: 1 when the tick starts a step.
			uint32_t step = 0;      // the absolute step the record belongs to (side information for the pocket layer; not part of any event)
			float velocity = 1.0f;
			// Monomachine note sequencer (docs/MACHINES.md (Monomachine note sequencer)): the step's pitch (-1 = none, the track's own), its chord notes, and for Retrig the same pitch again.
			int16_t note = -1;
			bool releaseOnly = false;
			bool silent = false;        // an arpeggiator's first step is muted: the trig's locks apply, no note
			bool ownTarget = false;     // the trigs of the tracks behind TRIG POS are records of their own: the engine forwards none
			uint8_t trigMask = 7;       // ArpNote: the envelopes the note fires (bit 0 AMP, 1 FLT, 2 LFO)   // a trig on a NOTE OFF step: the pitch, the filter envelope reset and the release, no attack (docs/MACHINES.md (Monomachine note sequencer))
			uint8_t chordCount = 0;
			std::array<uint8_t, 5> chord{};
			std::array<Entry, Pattern::maximumLocksPerStep> entries{};
		};
		// Monomachine arpeggiator run of a track: started by a trig, one note every period ticks from the trig's tick (docs/MACHINES.md (Monomachine arpeggiator and transposes)).
		struct ArpRun
		{
			bool active = false;
			uint64_t startTick = 0;
			uint32_t period = 1;
			uint8_t count = 0, index = 0, strip = 0;              // notes in the cycle, the next one, the next strip step
			std::array<uint8_t, 128> cycle{};                      // the notes of one pass (0xff = out of range)
			std::array<uint64_t, 4> offTicks{};                    // NOTE OFFs waiting for the next arp step (absolute ticks)
			uint8_t offCount = 0;
			int16_t mdVelocity = 0; float velocity = 1.0f;
			bool forwarded = false;                                // the notes come from another track's trig, transposed by that one
		};
		std::array<ArpRun, maxTrackCount> m_arp{};
		std::array<int8_t, maxTrackCount> m_mmTrigTarget = [] { std::array<int8_t, maxTrackCount> a{}; a.fill(-1); return a; }();
		[[nodiscard]] std::bitset<maxTrackCount> arpTargets(size_t _track) const;
		void forwardTrig(size_t _target, const Record& _trig, const std::array<uint8_t, 6>& _notes, uint8_t _noteCount, uint64_t _offTick);
		void startArp(size_t _track, uint8_t _noteCount, const std::array<uint8_t, 6>& _notes, int16_t _mdVelocity, float _velocity);
		void stepArps(uint64_t _tickFrame);
		[[nodiscard]] int arpNote(size_t _track, int _note) const;   // transposes of the track applied (-1 out of range)
		size_t appendEventsMd(uint64_t _start, uint64_t _end, Event* _events, size_t _capacity, bool* _overflow);
		bool processTick(uint64_t _frame, Event* _events, size_t& _count, bool _deferred);
		[[nodiscard]] bool conditionPasses(size_t _track, const Pattern::Step& _step);
		void advancePosition(Pattern& _pattern);
		void stepStart(uint64_t _tickFrame);
		void createHits(size_t _track, uint64_t _tickFrame, uint32_t _stepSixths, uint32_t _subSixth = 0);
		void stepFreeTracks(uint64_t _tickFrame);
		void addRecord(const Record& _record);
		// Players: whether the track's current step trigs (its own step, or the Player that drives it), and the driving Player's hit.
		[[nodiscard]] bool trigOn(size_t _track);
		[[nodiscard]] player::Hit playerHit(size_t _track);
		void rebuildDrives();
		static size_t recordEventCount(const Record& _record);
		void expandRecord(const Record& _record, Event* _events, size_t& _count) const;
		[[nodiscard]] uint64_t tickFrame() const;
		[[nodiscard]] bool isMmTrack(size_t _track) const { return _track < m_trackCount && m_sets[m_active].patterns[_track].mm; }
		[[nodiscard]] uint64_t slotFor(size_t _track, uint64_t _frame, uint64_t _wait = serviceWaitBase) const { return isMmTrack(_track) ? mmServiceSlot(_track, _frame, mmArpService10) : ((_frame + _wait) / serviceLattice + 1) * serviceLattice; }
		[[nodiscard]] uint64_t eventFrameOfSlot(size_t _track, uint64_t _slot) const { return isMmTrack(_track) ? _slot : _slot - 1; }
		[[nodiscard]] bool recordMuted(const Record& _record) const;
		void advanceClock();
		void startClock(uint64_t _frame);
		[[nodiscard]] uint64_t nextStepStartFrame() const;
		[[nodiscard]] bool flagOn(const Pattern& _pattern, size_t _step, uint64_t Pattern::*_bits, uint64_t PatternSet::*_global,
		                          bool PatternSet::*_all) const;
		[[nodiscard]] bool swingOn(const Pattern& _pattern, size_t _step) const;
		[[nodiscard]] uint32_t swingAmountOf(const Pattern& _pattern) const;
		void applyQueuedSwitch();
		void prepareMd();
		void transportMd(bool _playing, float _tempo, uint64_t _frame);
		void transportAtMd(float _tempo, uint64_t _frame, double _positionSteps);

		double m_sampleRate = 44100.0;
		double m_nextStepFrame = 0.0;
		float m_tempo = 120.0f;
		float m_swingPercent = 50.0f;
		std::array<float, 128> m_noteCents{};   // CAP3
		bool m_playing = false;
		bool m_swingOffbeat = false;
		uint32_t m_randomState = 0x7f4a7c15u;
		std::array<PatternSet, 2> m_sets{};
		size_t m_active = 0, m_editing = 0;
		size_t m_trackCount = trackGroupSize;
		struct Active { Pattern* first; Pattern* last; Pattern* begin() const { return first; } Pattern* end() const { return last; } };
		[[nodiscard]] Active active() { return {m_sets[m_active].patterns.data(), m_sets[m_active].patterns.data() + m_trackCount}; }
		std::array<Event, maximumDeferredEvents> m_deferredEvents{};
		size_t m_deferredEventCount = 0;

		// Machinedrum mode state.
		bool m_mdMode = false;
		bool m_fill = false;
		uint64_t m_blockStart = 0;            // first frame of the block being scheduled (look-ahead trigs never precede it)
		std::array<bool, maxTrackCount> m_condResult{};   // result of each track's last conditional trig (PRE, NEI)
		std::array<ControlKind, maxTrackCount> m_control{};
		uint32_t m_controlCtrCount = 0;       // CTR tracks: the scheduler looks a tick ahead while any exists
		bool m_swingFromPercent = true;       // the swing amount follows setSwing(percent) until a host sets it directly
		uint32_t m_tempoWord = 2880;          // T of the running tick clock
		uint32_t m_pendingTempoWord = 0;      // posted tempo, applied at the next step start (0 = none)
		uint64_t m_clockFrame = 0;            // the next tick is at m_clockFrame + m_clockRem / m_tempoWord frames
		uint32_t m_clockRem = 0;
		uint32_t m_tickInStep = 0;            // index of the next tick within its step
		uint32_t m_stepTicks = 6;             // ticks per step of the running step
		// CAP8: a track with a speed other than 1X keeps its own step clock in sixths of a tick since Start (m_clockSix = the running tick's start).
		uint64_t m_clockSix = 0;
		std::array<uint64_t, maxTrackCount> m_freeNext6{};   // start of the track's next step, sixths of a tick since Start
		std::array<bool, maxTrackCount> m_freeActive{};      // the track runs on its own clock
		uint64_t m_hitStep = 0;               // the master step the hits being created belong to (step masks, mute lines)
		uint64_t m_tickAbs = 0;               // absolute number of the next tick since Start
		uint64_t m_stepAbs = 0;               // absolute number of the step of the next tick (steps started since Start)
		uint32_t m_recordStep = 0;            // the step of the tick being processed (copied into every record added during it)
		uint32_t* m_eventSteps = nullptr;     // side array of appendEvents(..., _eventSteps), set only during that call
		struct StepMask { uint64_t step = ~uint64_t{0}; TrackMask mask; };
		std::array<StepMask, 256> m_stepMasks{};
		std::array<uint32_t, 16> m_mmStepDelay10{};   // per track: tick -> pending of the step being started (Monomachine tracks), tenths of a frame
		uint32_t m_stepTrigExtra = 0;         // tracks with a trig in the step being started, minus one
		size_t m_currentStep = 0;             // position (track 0) of the step that is running
		bool m_stopped = false;               // stopped with a sequence to continue
		std::array<Record, maximumRecords> m_records{};
		size_t m_recordFirst = 0, m_recordEnd = 0;   // pending records m_records[first, end), sorted by frame
		// Mute: muted tracks suppress the trigs of steps at or after m_muteFrom; an unmute allows steps from m_allowFromStep.
		std::array<bool, maxTrackCount> m_muted{};
		uint32_t m_passes = 0;
		bool m_stopAtEnd = false, m_chainEnded = false;
		TrackMask m_stagedMutes, m_appliedMutes;
		bool m_mutesStaged = false, m_mutesApplied = false, m_mutesWithPattern = false;
		void applyStagedMutes(uint64_t _tickFrame);
		std::array<uint64_t, maxTrackCount> m_muteFrom{}, m_allowFromStep{};
		// Queue.
		bool m_queued = false, m_cutoffSeen = false;
		uint64_t m_queuedFrame = 0, m_cutoffFrame = 0;
		int32_t m_queuedKit = -1, m_currentKit = -1;
		// Players (Core C4s): the slots, the control offsets, which Player lane drives each track, and each Markov Player's cursor (a cache of
		// player::markovStateAt: the state at `step`; any other step is walked again from its loop start, so a seek needs no state).
		std::array<Player, maximumPlayers> m_players{};
		std::array<int16_t, maximumPlayers> m_playerOffset{};
		struct Drive { int8_t player = -1; uint8_t lane = 0; uint8_t velocityScale = 100; };
		std::array<Drive, maxTrackCount> m_drive{};
		struct MarkovCursor { uint64_t step = ~uint64_t{0}; uint32_t state = 0; };
		std::array<MarkovCursor, maximumPlayers> m_markov{};
	};
}
