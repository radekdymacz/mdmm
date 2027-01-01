#pragma once
#include <atomic>

#include <cstddef>
#include <limits>

#include "fnaEngine.h"
#include "fnaStream.h"
#include "fnaAnalogOut.h"
#include "fnaSequencer.h"
#include "fnaTrigFeed.h"
#include "fnaMeterBank.h"
#include "fnaSnapshot.h"
#include "fnaScope.h"
#include "fnaLoudness.h"
#include "fnaPocket.h"
#include "fnaReturnsMasterCandidate.h"
#include "fnaLiveMaster.h"
#include "fnaMixMasterFront.h"
#include "fnaMixMonitor.h"
#include "fnaMixerReturnsSeam.h"
#include "fnaLiveReturnsMap.h"
#include "fnaReverbModulationCandidate.h"
#include "fnaHostResampler.h"
#include "fnaPrint.h"
#include <functional>
#include "fnaHostInputResampler.h"
#include "fnaHostFrameClock.h"
#include "fnaExtraFx.h"
#include "fnaPerf.h"
#include <memory>

#include <array>

namespace fna
{
	// Host-neutral audio session. Browser and JUCE hosts use this object rather than
	// owning separate queues or transport implementations.
	class Session
	{
	public:
        enum class DynamixStartup { ControlledSeed, Original };
        // The plan for the Editor's default Echo/Gate/EQ/Dynamix panel at 120 BPM, with the observed reverb topology
        // (LiveReturnsMap). The returns panel (setLiveReturnsKnob) edits it from there.
        static ReturnsMasterCandidate::Plan defaultLiveReturnsPlan(TableSource source = defaultTableSource());
        // The research fixture plan of raw words (not a UI mapping), used by the returns tests.
        static ReturnsMasterCandidate::Plan defaultLivePlan();
		// The one prepare. Fixed 44,100 Hz internal clock: sources -> block-routed track chain (MdTrackBlockCandidate) ->
		// generated-wave mixer -> recovered returns/master -> HostResampler -> host rate (44100/48000/96000; any other host
		// rate is refused and the previous session kept). Event frames and currentFrame() are in HOST frames (converted once
		// with HostFrameClock, rounded up); the sequencer runs in the internal domain. Control edits made between renders land
		// at the host horizon. The control clock is a deterministic model of measured cadences: this is NOT an MD-exact mode.
		// prepare allocates; render/reset/setters do not. Any host render size is accepted and the output does not depend on
		// how the stream is split.
		// plan: the returns/master plan (the Editor's default panel at 120 BPM by default, see defaultLiveReturnsPlan).
		// tracks: 8, 16, 32 or 64 (docs/HOSTING.md (Track editions)); 0 keeps the session's current track count.
		bool prepare(double hostRate, const ReturnsMasterCandidate::Plan& plan = defaultLiveReturnsPlan(),
		             DynamixStartup startup = DynamixStartup::Original, uint32_t detectorSeed = 0, size_t tracks = 0)
		{ return prepare(hostRate, Engine::internalRate, plan, startup, detectorSeed, tracks); }
		// The project rate (docs/HOSTING.md (Project rate: the any-rate mixer (R0-R6))): the rate of the mix graph, buses, inserts and our master tools; the voices, recovered chains,
		// returns and master stay at 44.1 behind converters. R2: only 44,100 is accepted (every converter passes through and the output is the
		// bits of before); R3 enables 48,000 / 88,200 / 96,000. Web and phone always prepare 44,100.
		bool prepare(double hostRate, double projectRate, const ReturnsMasterCandidate::Plan& plan,
		             DynamixStartup startup = DynamixStartup::Original, uint32_t detectorSeed = 0, size_t tracks = 0);
		[[nodiscard]] double projectRate() const { return m_projectRate; }
		// The default plan for an explicit edition (8, 16, 32 or 64; anything else is refused).
		bool prepare(double hostRate, size_t tracks)
		{ return validTrackCount(tracks) && prepare(hostRate, defaultLiveReturnsPlan(), DynamixStartup::Original, 0, tracks); }
		[[nodiscard]] size_t trackCount() const { return m_engine.trackCount(); }
		bool setTrackParameters(size_t _track, const TrackParameters& _parameters);
		// Layers track (docs/MULTI.md): the record of layer 2..4 (_layer 1..3); the track's own TrackParameters::layers holds the count, mode and fields.
		bool setLayerParameters(size_t _track, size_t _layer, const TrackParameters& _parameters) { syncLiveEditFrame(); return m_engine.setLayerParameters(_track, _layer, _parameters); }
        // Narrow mixer entry points (review H2, M0b). False = nothing changed (unconfigured track, non-finite value): use setTrackParameters.
        bool setTrackMixer(size_t _track, float _volume, float _level, float _pan, float _delaySend, float _reverbSend);
        bool setTrackChain(size_t _track, const std::array<float, 9>& _knobs);
        bool setTrackMuteSolo(size_t _track, bool _muted, bool _solo);
        // Mixer buses (Engine::addBus ... setBusParam, docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 9): control rate, route changes fade.
        bool addBus(size_t _bus) { return m_engine.addBus(_bus); }
        bool removeBus(size_t _bus) { return m_engine.removeBus(_bus); }
        int mixerRoute(bool _sourceIsBus, size_t _source, int32_t _dest) { return m_engine.mixerRoute(_sourceIsBus, _source, _dest); }
        bool setBusParam(size_t _bus, uint32_t _param, float _value)
        {
            if(!m_engine.setBusParam(_bus, _param, _value)) return false;
            perfNoteEdit(2, _bus, _param, _value);
            return true;
        }
        // Returns and sends (M3): return r is node returnNode(r) of the graph; send slot s of a track / bus / return feeds return s.
        bool addReturn(size_t _return, uint16_t _kind);   // an added Delay or Reverb starts on the default panel plan
        // M47: a control thread builds the processor a coming mixer command needs, so the audio thread only takes it (MixStash). Staging is
        // best effort: a kind that was not staged is built where the command runs. collectRetired frees what the audio thread gave back.
        bool stageMixerInsert(uint16_t _kind) { return m_engine.mixGraph().stageInsert(_kind); }
        bool stageMixerReturn(uint16_t _kind) { return m_engine.mixGraph().stageReturn(_kind); }
        void collectMixerRetired() { m_engine.mixGraph().collectRetired(); }
        void discardMixerStaged() { m_engine.mixGraph().discardStaged(); }
        [[nodiscard]] const MixStash& mixerStash() const { return m_engine.mixGraph().stash(); }

        bool removeReturn(size_t _return) { return m_engine.removeReturn(_return); }
        // Tests only, control side (never while rendering): another processor in place of return r's own (MixGraph::replaceReturnProcessor).
        bool replaceReturnProcessor(size_t _return, std::shared_ptr<MixProcessor> _p) { return m_engine.mixGraph().replaceReturnProcessor(_return, std::move(_p)); }
        bool setReturnParam(size_t _return, uint16_t _param, float _value)
        {
            if(!m_engine.setReturnParam(_return, _param, _value)) return false;
            perfNoteParam(4, _return, _param, 0, _value);
            return true;
        }
        // One value of a bus insert slot (M16; Engine::setBusInsert: id 0 kind, 1 on, 2 Mix, 16 + n parameter n).
        bool setBusInsert(size_t _bus, size_t _slot, uint32_t _id, float _value) { return setNodeInsert(false, _bus, _slot, _id, _value); }
        // The same for a track's insert slot (M22; slots 0..1, after the channel strip).
        bool setNodeInsert(bool _track, size_t _index, size_t _slot, uint32_t _id, float _value)
        {
            if(!m_engine.setNodeInsert(_track, _index, _slot, _id, _value)) return false;
            if(!_track && _id >= 16) perfNoteParam(3, _index, _id - 16, _slot, _value);
            return true;
        }
        // The effect nodes of layer 2..4 (`_layer` 1..3) of a Layers track (docs/MODULAR-CHAIN.md 11b): the same ids as a track's insert slot.
        bool setLayerInsert(size_t _track, size_t _layer, size_t _slot, uint32_t _id, float _value) { return m_engine.setLayerInsert(_track, _layer, _slot, _id, _value); }
        // The channel strip of a track (M15; ids are mix::StripId): trim, HPF, EQ3, comp. A flat strip costs nothing.
        bool setStrip(size_t _track, uint32_t _id, float _value)
        {
            if(!m_engine.setStrip(_track, _id, _value)) return false;
            perfNoteEdit(1, _track, _id, _value);
            return true;
        }
        // Analog summing (M5, Console7 encode / decode); Drive -12..+6 dB. The hosts turn it on; the engine default is off.
        void setSumming(bool _on, float _driveDb) { m_engine.setSumming(_on, _driveDb); }
        [[nodiscard]] uint32_t summingClips() const { return m_engine.mixGraph().summingClips(); }
        // The master front (M7): Volume, Foundation and the Tone slot between the summing decode and the recovered master front. `id` is a
        // mix::MasterId (slot switches, Tone model 0 md-eq / 1 tone, knobs in dB). False for an unknown id or a bad value.
        bool setMaster(uint32_t _id, float _value)
        {
            if(!setMasterRaw(_id, _value)) return false;
            perfNoteEdit(0, 0, _id, _value);
            return true;
        }
        int mixerSend(bool _sourceIsBus, size_t _source, size_t _slot, float _level, bool _pre) { return m_engine.mixerSend(_sourceIsBus, _source, _slot, _level, _pre); }
        // Refactor 4: the eight positional knobs of the track's current machine, dispatched to the machine's own setter through the machine table (fnaMachineKnobs.cpp).
        bool setMachineKnobs(size_t track, const std::array<double, 8>& knobs);
        bool setGndRawKnobs(size_t track, const std::array<double,4>& knobs);
        // TRX-SD: the eight positional knobs PTCH DEC BUMP BENV SNAP TONE TUNE CLIP (integers 0..127).
        bool setTrxSdKnobs(size_t track, const std::array<double,8>& knobs);
        // TRX-XT: the seven positional knobs PTCH DEC RAMP RDEC DAMP DIST DTYP (integers 0..127).
        bool setTrxXtKnobs(size_t track, const std::array<double,7>& knobs);
        // TRX-XC: the same seven positional knobs (integers 0..127).
        bool setTrxXcKnobs(size_t track, const std::array<double,7>& knobs);
        // TRX-RS: the three positional knobs PTCH DEC DIST (integers 0..127).
        bool setTrxRsKnobs(size_t track, const std::array<double,3>& knobs);
        // TRX-B2: the eight positional knobs PTCH DEC RAMP HOLD TICK NOIS DIRT DIST (integers 0..127).
        bool setTrxB2Knobs(size_t track, const std::array<double,8>& knobs);
        // EFM machines: the eight positional knobs of the track's machine (integers 0..127; CB and CY use seven).
        bool setEfmKnobs(size_t track, const std::array<double,8>& knobs);
        // TRX-CH: the 5 positional knobs GAP DEC HPF LPF MTAL (integers 0..127).
        bool setTrxChKnobs(size_t track, const std::array<double,5>& knobs);
        // TRX-OH: the 5 positional knobs GAP DEC HPF LPF MTAL (integers 0..127).
        bool setTrxOhKnobs(size_t track, const std::array<double,5>& knobs);
        // TRX-CP: the 8 positional knobs CLPY TONE HARD RICH RATE ROOM RSIZ RTUN (integers 0..127).
        bool setTrxCpKnobs(size_t track, const std::array<double,8>& knobs);
        // TRX-CB: the 6 positional knobs PTCH DEC ENH DAMP TONE BUMP (integers 0..127).
        bool setTrxCbKnobs(size_t track, const std::array<double,6>& knobs);
        // P-I-MA: the five positional knobs GRNS DEC GLEN SIZE HARD (integers 0..127).
        bool setPiMaKnobs(size_t track, const std::array<double,5>& knobs);
        // TRX-CY: the 6 positional knobs RICH DEC TOP TTUN SIZE PEAK (integers 0..127).
        bool setTrxCyKnobs(size_t track, const std::array<double,6>& knobs);
        // TRX-MA: the 8 positional knobs ATT SUS REV DAMP RATL RTYP TONE HARD (integers 0..127).
        bool setTrxMaKnobs(size_t track, const std::array<double,8>& knobs);
        // TRX-CL: the 6 positional knobs PTCH DEC DUAL ENH TUNE CLIC (integers 0..127).
        bool setTrxClKnobs(size_t track, const std::array<double,6>& knobs);
        bool setMiVaKnobs(size_t track, const std::array<double,8>& knobs);
        bool setMiSynthKnobs(size_t track, const std::array<double,8>& knobs);
        bool setMiPercKnobs(size_t track, const std::array<double,8>& knobs);   // MI-NOIS .. MI-HH (141..147)
        bool setPhysKnobs(size_t track, const std::array<double,8>& knobs);
        bool setFaustKnobs(size_t track, const std::array<double,8>& knobs);   // every Faust machine, by the track machine (fnaFaustTable.h)
        bool setCircuitKnobs(size_t track, const std::array<double,8>& knobs);   // CIRCUIT (113): BORD PTCH DAMP DRIV EXC CUT BITE LVL
        bool setVa2Knobs(size_t track, const std::array<double,8>& knobs);   // VA-2 (192): PTCH WAVE DETN CUT RES ENV DEC DRIV
        bool setChaosKnobs(size_t track, const std::array<double,8>& knobs);   // CHAOS (127): SYS PTCH CHAR AXIS DRFT SUB NOIS LVL
        bool setPartialsKnobs(size_t track, const std::array<double,8>& knobs);   // PARTIALS (114): PTCH SHAP STR CUT RES FORM COMB DCY
        bool setMultiKnobs(size_t track, const std::array<double,8>& knobs);
        bool adoptGranular(size_t track, MultiPlan* plan, const std::array<double, 8>& knobs);   // the audio-thread half of an instrument load onto a granular track (the track stays granular)
        bool setGranularKnobs(size_t track, const std::array<double,8>& knobs);   // GR-SMP / GR-WAVE (machines 160, 161): POSN SIZE DENS PTCH SPRD TEXT DEC LVL
        bool setWaveKnobs(size_t track, const std::array<double,8>& knobs);   // WAVE (machine 109): PTCH DEC SCAN SENV ATK VEL FINE LVL
        // Instrument packs (docs/CONTENT.md (Instrument packs: load ready instruments, not just samples (design, 2026-10-25)) 3.1). Message thread, between renders; nothing here runs in the callback.
        //   poolPut     copies mono (or interleaved stereo, mixed down) 16-bit PCM into the sample pool under a 64-bit key (the first 16 hex digits of the sample hash)
        //   poolDrop    forgets a key; plans that already read the buffer keep it alive until they retire
        //   loadInstrument  words = the plan of fnaMulti.h: builds the zone table (loops get a baked-crossfade copy), makes the track a MULTI track with the
        //               instrument's decay, level and release, and hands the plan to the engine; the previous plan is retired and deleted a second of rendering later.
        //               Returns the number of zones that played no part because their buffer was missing, or -1 when the plan was refused.
        bool poolPut(uint64_t key, uint32_t rate, uint32_t frames, const int16_t* pcm, uint32_t channels = 1);
        bool poolDrop(uint64_t key);
        bool poolBegin(uint64_t key, uint32_t rate, uint32_t frames, uint32_t channels = 1) { return m_pool.beginPut(key, rate, frames, channels); }   // a sample in slices (SamplePool::beginPut)
        bool poolAppend(const int16_t* pcm, uint32_t count) { return m_pool.appendPut(pcm, count); }
        bool poolEnd() { return m_pool.endPut(); }
        void poolAbort() { m_pool.abortPut(); }
        [[nodiscard]] const SamplePool& samplePool() const { return m_pool; }
        // Sample disk streaming (docs/STREAMING.md section 5). The streaming core belongs to the session and outlives prepare; configure it once at boot (message thread, between renders).
        //   streamConfigure  allocates the rings (their memory is counted by streamMemoryBytes, for the host's budget); false = invalid or no memory
        //   streamOpenSample registers a streamed MULTI sample in the pool (no PCM) and opens its stream; returns the stream id or -1
        //   streamOpenWords  opens the stream of a packed-word MD sample (frames = half-words); mdSampleStream then points a slot at it
        [[nodiscard]] stream::Streams& streams() { return m_streams; }
        [[nodiscard]] const stream::Streams& streams() const { return m_streams; }
        bool streamConfigure(const stream::Config& config) { m_engine.setStreams(&m_streams); return m_streams.configure(config); }
        // The host's streaming threshold in bytes of engine copy (data like the pool budget, section 2.1); 0 = never stream. Not stored in the project.
        void setStreamThreshold(const size_t bytes) { m_streamThreshold = bytes; }
        [[nodiscard]] size_t streamThreshold() const { return m_streamThreshold; }
        [[nodiscard]] size_t streamMemoryBytes() const { return m_streams.memoryBytes(); }
        int32_t streamOpenSample(uint64_t key, uint32_t rate, uint32_t frames, uint32_t loopStart, uint32_t loopEnd, int16_t edgeFirst, int16_t edgeLoopPre)
        {
            const int32_t id = m_streams.open(frames, loopStart, loopEnd);
            if(id < 0) return -1;
            if(!m_pool.putStreamed(key, rate, uint32_t(id), frames, loopStart, loopEnd, edgeFirst, edgeLoopPre)) { m_streams.close(uint32_t(id)); m_streams.collect(); return -1; }
            return id;
        }
        int32_t streamOpenWords(uint32_t words) { return words ? m_streams.open(words * 2) : -1; }   // a packed-word sample: 2 stream frames per word
        // Points MD slot `slot` at stream `id` (opened by streamOpenWords): no memory in the bank, the words come through the streaming core.
        bool mdSampleStream(uint32_t slot, uint32_t id, int64_t length, int64_t loop, int32_t rate)
        {
            return m_engine.mdSample().bank().setStream(slot, int32_t(id), int64_t(m_streams.frames(id) / 2), length, loop, rate) == MdSampleStatus::Ok;
        }
        // The offline gate (section 3.4): true when every streaming voice holds `minAhead` frames beyond its last read (pass 2 x (ceil(increment x 32) + 4) frames of the unit).
        [[nodiscard]] bool streamReady(uint32_t minAhead) const { return m_streams.ready(minAhead); }
        // An offline render (export, Level tracks, CLI) installs a wait the streamed sample player calls while a run is not resident; live audio never does.
        void setStreamOfflineWait(void (*wait)(void*), void* context) { m_streamWait = wait; m_streamWaitContext = context; m_engine.setStreamOfflineWait(wait, context); }
        // The pool's byte budget, per host and as data (docs/PERFORMANCE.md "Sample memory"); kept across prepares. Default 256 MiB.
        void setSampleBudget(const size_t bytes) { m_pool.setBudget(bytes); }
        [[nodiscard]] size_t sampleBudget() const { return m_pool.budget(); }
        int loadInstrument(size_t track, const int32_t* words, size_t count);
        // A track on WAVE, MULTI, GR-WAVE or GR-SMP with no source of the right kind gets the built-in one (fnaDefaultSource.h) when its parameters are set, so the machine
        // sounds the moment it is picked; a loaded instrument replaces it. After prepare it only points the track at the shared plan built there (no allocation, safe on the
        // render thread); before prepare it builds one. False when the track needs none or it could not be made.
        bool ensureDefaultSource(size_t track);
        // A host whose render thread must not free memory (JUCE) hands the plans the sweep retires to `disposer`, which takes ownership of the raw
        // pointer (it frees it on another thread) or returns false (its queue is full: the plan stays retired and a later sweep offers it again).
        // Without one, a retired plan is deleted where the sweep runs (the browser worklet). Set before rendering; context is passed back.
        using PlanDisposer = bool (*)(void* context, MultiPlan* plan);
        void setPlanDisposer(PlanDisposer disposer, void* context) { m_planDisposer = disposer; m_planDisposerContext = context; }
        // The audio-thread half of loadInstrument for a host that builds and owns the plan itself (JUCE: on the message thread, kept until a second after it is replaced):
        // makes the track a MULTI track with `knobs` (multiPlanKnobs) and hands the plan to the engine. No allocation. False for a bad track or a refused word.
        bool adoptInstrument(size_t track, MultiPlan* plan, const std::array<double, 8>& knobs);
        // The same for a wavetable plan (plan->isWave()): the track becomes a WAVE track (machine 109) with `knobs` (wavePlanKnobs).
        bool adoptWavetable(size_t track, MultiPlan* plan, const std::array<double, 8>& knobs);
        // Only the plan pointer (a host re-adopts its plans after it rebuilt the session; the machine and knobs come from the host model).
        void setInstrumentPlan(size_t track, MultiPlan* plan) { m_engine.setMultiPlan(track, plan); }
        [[nodiscard]] size_t instrumentZones(size_t track) const { const auto* p = m_engine.multiPlan(track); return p ? (p->isWave() ? p->wave->frames : p->zones.size()) : 0; }   // a wavetable counts its frames
        bool setMmKnobs(size_t track, const std::array<double,8>& knobs);
        bool setMmPage(size_t track, size_t group, const std::array<double,8>& knobs);
        bool setMmLfo(size_t track, size_t lfo, const std::array<double,8>& values);
        bool setMmMulti(size_t track, const std::array<double,4>& knobs);
        void setMmDproWave(uint32_t wave, const int32_t* words);
        void setVelocityToLevel(const bool on) { m_engine.setVelocityToLevel(on); }   // see Engine
        bool setMmJoystick(size_t track, const std::array<uint8_t, 4>& position);
        bool setMmPortMode(size_t track, int mode);
        bool setMmRouting(size_t track, int outputs, int input);
        // Sample player and RAM recorder (docs/DSP-MD.md (MD sample player (ROM-nn, RAM-Pn) and RAM recorder (RAM-Rn): review record)): knobs, source, buffer, fine positions (Engine).
        bool setMdSampleKnobs(size_t track, const std::array<double,8>& knobs);
        bool setMdRecorderKnobs(size_t track, const std::array<double,8>& knobs);
        bool setMdSampleSource(size_t track, uint32_t source);
        bool setMdRecordBuffer(size_t track, uint32_t buffer, int64_t capacityCodes);
        bool setMdSampleFine(size_t track, int64_t startFrame, int64_t endFrame);
        bool setMdRecordFrames(size_t track, int64_t frames);
        MdSampleSystem& mdSample() { return m_engine.mdSample(); }
        // TRX-S2: the 8 positional knobs PTCH DEC NOIS NDEC POWR TUNE NTUN NTYP (integers 0..127).
        bool setTrxS2Knobs(size_t track, const std::array<double,8>& knobs);
        // E12-BD: the 8 positional knobs PTCH DEC SNAP SPLN STRT RTRG RTIM BEND (integers 0..127).
        bool setE12BdKnobs(size_t track, const std::array<double,8>& knobs);
        // The single-sample E12 machines (HT LT CP ...): PTCH DEC HP HPQ STRT RTRG RTIM BEND (integers 0..127); refused when the track runs another machine.
        bool setE12SingleKnobs(size_t track, E12Kind kind, const std::array<double,8>& knobs);
        // The pair E12 machines (SD RS RC ...): PTCH DEC HP (RING | RATL | BELL) STRT RTRG RTIM BEND (integers 0..127); refused when the track runs another machine.
        bool setE12PairKnobs(size_t track, E12Kind kind, const std::array<double,8>& knobs);
        // P-I-BD: the six positional knobs PTCH DEC HARD HAMR TENS DAMP (integers 0..127).
        bool setPiBdKnobs(size_t track, const std::array<double,6>& knobs);
        // P-I-MT .. P-I-RS: the positional knobs of the track's machine (integers 0..127; ML reads the first 4).
        bool setPiKnobs(size_t track, const std::array<double,8>& knobs);
        // INP machines: the positional knobs of the track's routine (G five, F and E eight; integers 0..127).
        bool setInpKnobs(size_t track, const std::array<double,8>& knobs);
        // Original ROM tables or FNA's replacements for the TRX-SD data (Engine::setTrxSdTableSource).
        void setTrxSdTableSource(TrxSdTables::Source source) { m_engine.setTrxSdTableSource(source); }
        // Leaves (false) or re-enters (true, only with raw knobs already set) the raw GND source. The
        // raw controls are kept while it is off. Enabling needs a GND machine and a 44.1 kHz engine.
        bool setGndRawMode(size_t track, bool enabled);
		[[nodiscard]] const TrackParameters& trackParameters(size_t _track) const;
		// Restores the exact state of a freshly prepared session with the default project:
		// tracks, steps, locks, mixer/FX/master, sequencer and random state, voices, delay and
		// reverb tails, sample slots and the frame clock (back to 0). No allocation, locks, files
		// or JSON, so a host may apply it on the audio thread at a block boundary. Pending events
		// are dropped. Returns false, changing nothing, when unprepared.
		bool resetProject();
        // An export starts from one defined state (2026-11-02): the transport stops, the clock goes back to frame 0 and the engine, the returns and master chain, the host resamplers and the output
        // stages (limiter, DA + ANALOG) are cleared as at prepare(); the project (tracks, patterns, the mixer graph with its buses, returns, sends, inserts and strips, master settings, samples) is kept. Control thread, between blocks.
        void beginExport();
        // Print to slot (docs/ENGINE.md "Reverse and print"): renders `spec` offline on this one engine and writes it into its sample slot. Message / control
        // thread only (it allocates the capture and converts the sample), never in the audio callback: the transport stops, the engine starts from the export state
        // (beginExport), the hit fires on the first frame (or the pattern plays from its first step), `spec.bars` at `bpm` (<= 0: the session's tempo) are captured
        // at the source, then the engine is cleared again (no print tail leaks into what plays next) and a transport that was playing restarts. The capture is
        // mixed to mono, faded at both edges, optionally normalised, written backwards with PrintSpec::Reverse (the exact mirror), converted into the slot, and
        // the slot gets one slice over the whole sample, so a ROM machine on that slot plays it whole from its trig. The same project and spec give the same slot (result.hash), whatever the host block size.
        // `restore` is the host's reset to its project (the Applier: resetProject, then its mirror replayed), run before and after the render so the print
        // starts from one defined state and its tail never reaches what plays next. Without one (a bare session) the export state (beginExport) is used: it
        // keeps the mixer graph and clears its tails.
        PrintResult printNow(const PrintSpec& spec, double bpm = 0.0, const std::function<void()>& restore = {});
        // After a reset: the processors of the returns that are no longer in the graph go, so a return added again is prepared fresh (a print's defined state).
        void dropIdleReturnProcessors() { m_engine.mixGraph().dropIdleProcessors(); }
		void setPatternLength(size_t _track, size_t _length);
		void setPatternStep(size_t _track, size_t _step, bool _enabled);
		void setStepProbability(size_t _track, size_t _step, float _probability);
		// Monomachine arpeggiator and transposes of the pattern being edited (docs/MACHINES.md (Monomachine arpeggiator and transposes)).
		void setMmArp(size_t _track, const MmArp& _arp);
		void setMmTranspose(size_t _track, int _semitones, uint8_t _scale, uint8_t _key);
		void setMmPatternTranspose(int _semitones);
		void setStepVelocity(size_t _track, size_t _step, float _velocity);
		void setStepMicroTiming(size_t _track, size_t _step, int32_t _offsetFrames);
		void setStepRetriggerCount(size_t _track, size_t _step, uint32_t _count);
		// Sequencer extensions (docs/SEQUENCER.md (Sequencer features on top of the exact Machinedrum sequencer)). Ratchet: count 1..8, rate 0..32 hits per step (0 = spread over the step),
		// curve -100..100 percent. Condition: a TrigCondition value; A:B needs a in 1..b, b in 2..8. Fill is the flag the
		// FILL / !FILL conditions read. clearStepTrigs returns the track's steps to plain trigs.
		void setStepRatchet(size_t _track, size_t _step, uint32_t _count, uint32_t _rate, int32_t _curve);
		void setStepRatchetShape(size_t _track, size_t _step, uint32_t _rate, int32_t _curve);
		// CAP9: 0..3 grace hits before the step's main hit, _gapFrames 1..800 apart, at _velocityPercent 5..100 of its velocity (flam 1, drag 2, ruff 3).
		void setStepGrace(size_t _track, size_t _step, uint32_t _count, int32_t _gapFrames, uint32_t _velocityPercent);
		// CAP8: the track's speed against the pattern's step rate: 0 1X, 1 3/4X, 2 3/2X, 3 2X (track 0 is the pattern clock and ignores it).
		void setTrackSpeed(size_t _track, uint32_t _speed);
		// Players (docs/PLAYERS.md, Core C4s): Player slot 0..15 (a value, no allocation) and the control layer's live density offset of a slot.
		void setPlayer(size_t _slot, const Player& _player) { m_sequencer.setPlayer(_slot, _player); }
		void setPlayerDensityOffset(size_t _slot, int _offset) { m_sequencer.setPlayerDensityOffset(_slot, _offset); }
		void setNoteTuning(size_t _note, float _cents) { m_sequencer.setNoteTuning(_note, _cents); }   // CAP3: cents above 12-TET, per MIDI note
		[[nodiscard]] float noteSemitones(int _note) const { return m_sequencer.noteSemitones(_note); }
		bool setStepCondition(size_t _track, size_t _step, uint32_t _kind, uint32_t _a, uint32_t _b);
		void clearStepTrigs(size_t _track);
		void setFill(bool _on);
		[[nodiscard]] bool fill() const;
		bool setStepLock(size_t _track, size_t _step, LockParameter _parameter, float _value, bool _active, uint8_t _layer = 0);   // _layer 1..3: layer 2..4 of a Layers track
		void clearStepLocks(size_t _track);
		// MIDI locks (docs/SEQUENCER.md (MIDI locks: six per-step lanes every engine understands)): the track's bend range in semitones (0..48, default 2), the live bend -8192..8191 (channel state, smoothed) and the
		// Mod (source 0) / Pressure (source 1) routes: target lock id (Engine::modRouteDefaultTarget = the machine family's default) and depth -127..127.
		void setBendRange(size_t _track, float _semitones) { m_engine.setBendRange(_track, _semitones); }
		// Per-track MIDI out: the engine reports the track's note on / off (pattern and played notes) on this channel (0..15; -1 = off, zero cost).
		void setTrackMidiOut(size_t _track, int _channel) { m_engine.setTrackMidiOut(_track, _channel); }
		// Monomachine multi-trig (docs/MACHINES.md (MM envelopes (review record)) S0): the tracks that join (any machine) and a multi-trig note, sample-accurate through the event queue. A note on / off at host frame
		// _frame plays the note on every joined track, transposed by it, and starts / releases the multi envelope of the joined Monomachine tracks. The channel filter is the host's.
		void setTrackMultiTrig(size_t _track, bool _joined) { if(_track < m_multiJoin.size()) m_multiJoin[_track] = _joined; }
		[[nodiscard]] bool trackMultiTrig(size_t _track) const { return _track < m_multiJoin.size() && m_multiJoin[_track]; }
		bool multiTrigNote(uint64_t _frame, int _note, float _velocity, bool _on);
		// A played note (keyboard, MIDI, the note-on / note-off commands) on one track, the same on every host: a monophonic track runs it through its note stack
		// (docs/SEQUENCER.md (Mono note stack)), a polyphonic one through its pool. _semitones NaN = the tuned pitch of _note.
		bool playNote(uint64_t _frame, size_t _track, int _note, float _velocity, bool _on, float _semitones = std::numeric_limits<float>::quiet_NaN());
		void setPitchBend(size_t _track, int _value) { m_engine.setPitchBend(_track, _value); }
		bool setModRoute(size_t _track, size_t _source, uint8_t _target, int _depth) { return m_engine.setModRoute(_track, _source, _target, _depth); }
		void setSwing(float _percent);
		// Machinedrum sequencer fields (docs/SEQUENCER.md (Machinedrum sequencer in the live engine)): played by the live engine, stored by every mode.
		void setTempoMultiplier(uint32_t _multiplier);   // 0..6 = x1, x2, x3/4, x3/2, x1/2, x1/4, x1/8
		void setSwingAmount(uint32_t _amount);           // 14 bit fraction of a step; setSwing(percent) sets it as (percent - 50) / 50
		void setAccentAmount(uint32_t _amount);          // 0..127
		void setTrackSwingAmount(size_t _track, int32_t _amount);   // 14 bit, or -1: follows the pattern's amount
		void setTrackSwingOwn(size_t _track, bool _own);            // the track plays its own swing steps instead of the pattern's
		void setAccentEditAll(bool _all);
		void setSlideEditAll(bool _all);
		void setStepAccent(size_t _track, size_t _step, bool _on);
		void setStepTrigMask(size_t _track, size_t _step, uint8_t _mask);	// the envelopes a Monomachine step fires: 1 AMP, 2 FLT, 4 LFO
		void setStepSlide(size_t _track, size_t _step, bool _on);
		void setStepSwing(size_t _track, size_t _step, bool _on);
		void setPatternAccent(size_t _step, bool _on);
		void setPatternSlide(size_t _step, bool _on);
		void setPatternSwing(size_t _step, bool _on);
		// Pattern queue: stagePattern, then the pattern setters write the staged pattern, then queuePattern(kit) hands it over to
		// the pattern end (cutoff rule in docs/SEQUENCER.md (Machinedrum sequencer in the live engine)). kit >= 0 links a kit (KitLoad one tick before the pattern).
		void stagePattern(bool _copyPlaying);
		void queuePattern(int32_t _kit);
		void cancelStagedPattern();
		void setCurrentKit(int32_t _kit);
		// Resumes a stopped sequence where it stopped (Start is setTransport(true, ...)).
		void continueTransport(float _tempo);
		[[nodiscard]] const Sequencer& sequencer() const { return m_sequencer; }
		// The song position at the host horizon (docs/SEQUENCER.md (Clock and pocket) 1.1), for a MIDI clock out: quarters of the sequencer's own steps, the tempo of the
		// running tick clock in BPM, and how many host frames after the horizon what is at that position is heard (audio path latency + pocket pre-delay).
		struct SongPosition { bool valid = false; bool playing = false; double quarters = 0.0; double bpm = 120.0; uint32_t latencyHostFrames = 0; };
		[[nodiscard]] SongPosition songPosition() const;
		// The pocket layer (docs/SEQUENCER.md (Clock and pocket) part 2): an optional frame-offset layer after the exact sequencer, off by default (then the sequencer's events
		// pass untouched). Values are made finite and clamped. While enabled every sequenced event of a track is delayed by Pocket::preDelayFrames plus its
		// offset; pocketLatencyHostFrames() is that delay in host frames (0 while off), which the MIDI clock out adds to stay with the audio.
		void setPocket(const Pocket::Settings& _settings);
		[[nodiscard]] const Pocket::Settings& pocket() const { return m_pocketSettings; }
		[[nodiscard]] uint32_t pocketLatencyHostFrames() const;
		[[nodiscard]] size_t playheadStep(size_t _track = 0) const { return m_sequencer.playheadStep(_track); }
		// Trig feed (E1): the sequencer's trigs for the UI. popTrigs drains up to _max entries (one consumer thread; the producer is render).
		// A slow consumer loses the newest trigs, counted by trigsDropped(). Bounded, lock-free, allocation-free.
		size_t popTrigs(TrigEvent* _out, size_t _max) { return m_trigFeed.pop(_out, _max); }
		[[nodiscard]] uint32_t trigsDropped() const { return m_trigFeed.dropped(); }
		// Engine meters (E2): peak and RMS per track (post level and pan), master L/R (after the limiter, what the host receives) and the
		// host input L/R, linear (1.0 = full scale), as the running max since the last call. _out takes MeterBank::wordCount floats (layout in
		// fnaMeterBank.h). One consumer thread; the render never waits on it. Allocation-free.
		void takeMeters(float* _out)
		{
			m_meters.take(_out);
			const auto l = m_loudness.poll();   // M14: the reader half of the loudness meter, on the thread that takes the meters
			_out[MeterBank::loudMomentary] = l.momentary; _out[MeterBank::loudShort] = l.shortTerm; _out[MeterBank::loudIntegrated] = l.integrated;
			_out[MeterBank::loudRange] = l.range; _out[MeterBank::truePeak] = l.truePeakDb; _out[MeterBank::dynamicRange] = l.dr;
		}
		// A track given up to save its load (Engine::dropTrack), between two render calls on their thread.
		void dropTrack(const size_t _track) { m_engine.dropTrack(_track); }
		// Only the peaks of the first _count tracks, for a reader that needs no more (mdmm's Mix pages).
		void takeTrackPeaks(float* _out, size_t _count)
		{
			std::array<float, MeterBank::wordCount> all;
			m_meters.take(all.data());
			std::copy_n(all.begin(), std::min(_count, MeterBank::trackCount), _out);
		}
		// The snapshot (docs/UI.md (UI core: one value, one queue, one frame) 3.3, fnaSnapshot.h): one fixed-layout record for the UI, written by the render and read on another thread.
		// Off by default (then the meters keep the older publish / take hand-over); a host turns it on after prepare(). While on, the render drains the meter
		// bank into a record about snapshotRate times a second and at once when a track playhead moves (at most every ~4 ms), so a step change is stamped with
		// the block it happened in. takeSnapshot copies the newest record (one reader at a time) and fills the loudness fields, which run on the reader.
		void enableSnapshot(bool _on, double _perSecond = 60.0);
		[[nodiscard]] bool snapshotEnabled() const { return m_snapOn; }
		bool takeSnapshot(SnapshotWords& _out);
		// What only the host knows, written into the next record: the command batch it applied last (any thread), the clock stamp of the block it is about
		// to render, in seconds of the host clock (audio thread, before render), the callback's CPU load (audio thread, after render), and the app's
		// processes, the reported latency and a fault the host knows about (any thread).
		void setAppliedSeq(uint32_t _seq) { m_appliedSeq.store(_seq, std::memory_order_release); m_snapForce.store(true, std::memory_order_release); }   // an applied batch is acknowledged by the very next record
		void setBlockStamp(double _seconds) { m_blockStamp = _seconds; }
		void reportCpu(float _mean, float _peak, float _overruns) { m_cpuMean = _mean; m_cpuPeak = _peak; m_cpuOverruns = _overruns; }
		void setHostApp(float _percent) { m_hostApp.store(_percent, std::memory_order_relaxed); }
		void setHostLatency(uint32_t _samples) { m_hostLatency.store(_samples, std::memory_order_relaxed); }
		void setHostFaulted(bool _on) { m_hostFaulted.store(_on, std::memory_order_relaxed); }
		// The scope ring (fnaScope.h): the frames the host receives, written by the render, read by ScopeAnalyzer on another thread. hostRate() is their sample rate.
		[[nodiscard]] const ScopeRing& scopeRing() const { return m_scope; }
		[[nodiscard]] double scopeRate() const { return m_hostRate > 0 ? m_hostRate : 48000.0; }
		// Which meters run (M14): bit 0 BS.1770 loudness (M / S / I / LRA), bit 1 true peak and DR. 0 costs nothing. Any thread.
		// The pre-limiter meter (fna.snapshot/5 preLoudness) follows the same subscription: it measures what reaches the output limiter.
		void setMeterSubscription(uint32_t _mask) { m_loudness.setMask(_mask); m_preLoudness.setMask(_mask); }
		[[nodiscard]] uint32_t meterSubscription() const { return m_loudness.mask(); }
		// Forget the integrated loudness and the range (the reset button). Any thread.
		void resetLoudness() { m_loudness.reset(); m_preLoudness.reset(); }
		// Offline hosts (the CLI's song render) that take no meters or snapshot: the reader halves of the loudness meters after and before the output limiter.
		// Same rule as takeMeters: one reader thread, polled at least every few seconds of audio (the ring holds 6.4 s).
		LoudnessMeter::Readout pollLoudness() { return m_loudness.poll(); }
		LoudnessMeter::Readout pollPreLoudness() { return m_preLoudness.poll(); }
		// Quantised (Prep) mutes (E1): _mask bit n = track n muted. Playing in Machinedrum mode: held and applied sample-accurately at the next
		// bar line (every Sequencer::barSteps steps); stopped or otherwise: applied at once. takeAppliedMutes returns, once, the mask a bar
		// line applied (the owner mirrors it into its own mute state). Safe on the audio thread.
		void stageMutes(const TrackMask& _mask, bool _withPattern = false);
		void cancelStagedMutes() { m_sequencer.cancelStagedMutes(); }
		[[nodiscard]] bool mutesStaged() const { return m_sequencer.mutesStaged(); }
		bool takeAppliedMutes(TrackMask& _mask)
		{
			if(!m_appliedMutesPending.exchange(false, std::memory_order_acq_rel)) return false;
			for(size_t i = 0; i < TrackMask::words; ++i) _mask.setWord(i, m_appliedMutesMask[i].load(std::memory_order_relaxed));
			return true;
		}
		// Chain end (fna.events.v2): _on arms a halt at the next end of the playing pattern (the sequencer stops by itself, sample-accurately, and
		// the notes of the last step play out). patternPasses() counts the passes that ended since Start; takeChainEnded() returns true once after a
		// halt. All three are safe on any thread (atomics written by the render). The page still sends its own stop afterwards (idempotent).
		void stopAtPatternEnd(bool _on) { m_sequencer.stopAtPatternEnd(_on); }
		[[nodiscard]] uint32_t patternPasses() const { return m_passes.load(std::memory_order_relaxed); }
		bool takeChainEnded() { return m_chainEnded.exchange(false, std::memory_order_acq_rel); }
		void setTransport(bool _playing, float _tempo);
		// Starts or seeks playback at a sixteenth-note step position (host PPQ * 4), see
		// Sequencer::setTransportAt. Deterministic, allocation-free, safe on the audio thread.
		void setTransportAt(float _tempo, double _positionSteps);
		// Stops source voices at the next render frame. Global returns continue
		// rendering, so audible delay/reverb tails are not cut off.
		bool allNotesOff();
		bool allNotesOff(uint64_t _frame);
		bool submit(Event _event);
		// Frame clock of the render domain: host frames rendered so far (events, transport and edits are in host frames).
		[[nodiscard]] uint64_t currentFrame() const { return m_liveHostFrames; }

        static constexpr uint64_t maximumRecoveredFrame = Sequencer::maximumCheckedFrame;
        // Prepared = the one session exists (prepare succeeded).
        [[nodiscard]] bool prepared() const { return bool(m_live); }
        bool liveFaulted() const;
        // The recovery action of the faulted state: clears the latch and restarts the live stream (control side, not the audio callback).
        bool recoverLive();
        // Counters readable from any thread (review C2, M2): non-finite samples replaced by silence in the engine (per track, after the
        // mixer, in AUX), non-finite bus values, and returns/master resets that kept the session running.
        [[nodiscard]] uint32_t nonFiniteBusCount() const { return m_busNonFinite.load(std::memory_order_relaxed); }
        [[nodiscard]] uint32_t returnsRecoveries() const { return m_returnsRecoveries.load(std::memory_order_relaxed); }
        // Samples the returns adapter had to soft-clip (a mix above 0.9 FS on the main or a send bus); the float graph itself never clips.
        [[nodiscard]] uint32_t returnsSoftClips() const { return m_returnsSoftClips.load(std::memory_order_relaxed); }
        // inLeft / inRight: the host audio input for these host frames (same count, host rate; null = silence, a null right channel
        // repeats the left one). It goes through HostInputResampler to the 44,100 Hz clock and feeds the INP machines.
        bool render(float* left, float* right, size_t hostFrames, const float* inLeft = nullptr, const float* inRight = nullptr);
        // ---- Separate track outputs and stems (docs/HOSTING.md (DAW integration)) ----
        // Up to maxTapBuses extra stereo outputs. A track routed to bus n (1..count) is delivered there, dry (after its chain, level and
        // pan; before the delay/reverb returns, the master chain and the finish stage), delayed to line up with the main output, and,
        // unless alsoInMain, removed from the main mix and its sends the way Overbridge does. alsoInMain keeps it in the main mix too (a stem).
        // configureTapBuses allocates: call it from prepare time, not from the audio thread. Count 0 turns the whole path off.
        static constexpr size_t maxTapBuses = 16;
        struct TapPair { float* left = nullptr; float* right = nullptr; };
        bool configureTapBuses(size_t count);
        [[nodiscard]] size_t tapBusCount() const;
        // Extra output pairs have their own DA + ANALOG stage and their own -1 dBTP limiter (gain staging), run only while the pair is used. Blocks the
        // converter has run (0 = never used), and the pair limiter's lowest gain in the last render (1 = no reduction).
        [[nodiscard]] uint32_t tapDaBlocks(size_t index) const { return m_taps && index < m_taps->buses.size() ? m_taps->buses[index].daBlocks : 0; }
        [[nodiscard]] float tapLimiterGain(size_t index) const { return m_taps && index < m_taps->buses.size() ? m_taps->buses[index].limiter.lastMinGain() : 1.0f; }
        // bus 0 = main only. Applies to the next block; no allocation, safe on the audio thread. False for a bad track or bus.
        bool setTrackRoute(size_t track, size_t bus, bool alsoInMain = false);
        [[nodiscard]] size_t trackRouteBus(size_t track) const { return track < m_tapBusOfTrack.size() ? m_tapBusOfTrack[track] : 0; }
        // render, with the tap buses: taps points to tapBusCount() pairs of host-rate buffers (hostFrames each; every pair non-null).
        // Without configured buses it is exactly render.
        bool render(float* left, float* right, size_t hostFrames, const float* inLeft, const float* inRight, const TapPair* taps, size_t tapCount);
        // M33 follow-up: Listen changes only what the speakers get. A host that records the main out gives two buffers (at least as long as the next
        // render, owned by the host); while Listen is on or fading, render copies the mix from before Listen into them and unlistenedFilled() says so.
        // M45 Delta listen: the speakers hear what ONE slot adds (its output minus its latency-aligned input) instead of the mix; monitor only, never in the
        // take recorder or a bounce (they get the mix through the unlistened capture above, which a Delta also fills). kind 0 off; 1 bus insert (index bus,
        // slot 0..2); 2 track insert (index track, slot 0..1); 3 return (index return); 4 master slot (index 0 Volume, 1 Foundation, 2 Tone, 3 Resonance,
        // 4 THD / Tape, 5 Stereo, 6 De-esser, 7 Comp, 8 Summing: the Console7 sum minus a plain linear sum of the same signals). One at a time: a new target replaces the old one. False for a target that does not exist.
        bool setDelta(uint32_t kind, size_t index, size_t slot);
        bool setMeterProbe(size_t k, uint32_t kind, size_t index, size_t slot);
        [[nodiscard]] bool deltaActive() const { return m_deltaWanted || m_deltaWet > 0.0f; }
        void setUnlistenedCapture(float* left, float* right) { m_unlistenLeft = left; m_unlistenRight = right; }
        [[nodiscard]] bool unlistenedFilled() const { return m_unlistenFilled; }
        // ---- MID and CTR machines (docs/DSP-MD.md (MID and CTR machines (review record))) ----
        // Makes the track a MID-nn machine (role Midi, the channel is the machine's number 0..15) or a CTR machine, or an ordinary track again
        // (None). The sequencer then treats its trigs as control trigs. Give the track the silent GND-EMPTY machine too.
        bool setControlMachine(size_t track, Engine::ControlRole role, unsigned midiChannel = 0);
        void setControlParam(size_t track, unsigned parameter, unsigned value);   // quiet: the knob at rest
        void editControlParam(size_t track, unsigned parameter, unsigned value);  // live: a MID machine sends it, a CTR machine writes its targets
        // The MIDI the MID machines sent, in host frames (render-domain frames of the host call that produced the audio of the same moment: the
        // MIDI is delayed by the audio latency so both line up). Takes the messages due before the end of the last render, in order.
        struct HostMidi { uint64_t hostFrame = 0; uint8_t status = 0, data1 = 0, data2 = 0, size = 3; uint8_t track = 255; };   // track 255 = a MID machine's message
        size_t takeMidiOut(HostMidi* out, size_t capacity);
        // Messages not yet taken (research and tests).
        [[nodiscard]] size_t midiOutPending() const { return m_engine.midiOut().size(); }
        // Raw plan edit; applies to the next internal block rendered.
        bool setLivePlan(const ReturnsMasterCandidate::Plan& plan);
        // Global returns/master panel (LiveReturnsMap::Knob order, 0..127). The new value is converted
        // to a raw plan right here (bounded arithmetic, no allocation), stamped with the host horizon
        // and swapped in at the first 32-frame block that starts at or after it, so the output does not
        // depend on how the host splits the stream. Refused (false, nothing changes) when not live or
        // for an out-of-range index/value. A plan the Echo candidate cannot accept yet is retried at
        // each later block; liveReturnsRetries() counts those.
        bool setLiveReturnsKnob(size_t index, uint32_t value);
        bool setLiveReturnsKnobs(const LiveReturnsMap::Knobs& knobs);
        [[nodiscard]] LiveReturnsMap::Knobs liveReturnsKnobs() const;
        [[nodiscard]] uint32_t liveReturnsRetries() const;
        // ---- FNA extension effects (docs/MIXER.md (Extra effects for 1.0); live recovered mode only) ----
        // Features the edition may use (fx::Feature bits). Default: all. Applies to the engine and to the finish stage.
        void setFxMask(uint32_t mask);
        [[nodiscard]] uint32_t fxMask() const { return m_fxMask; }
        // The shared AUX modulation bus.
        void setAuxParams(const fx::AuxParams& params) { m_engine.setAuxParams(params); }
        [[nodiscard]] const fx::AuxParams& auxParams() const { return m_engine.auxParams(); }
        // Master finish: Width (internal 44.1 kHz grid, after the returns/master) and Limiter (host rate, after the
        // resampler). Both are an exact bypass while off. Takes effect at the next block.
        void setFinishParams(const fx::FinishParams& params);
        [[nodiscard]] const fx::FinishParams& finishParams() const { return m_finish; }
        // Output gain (docs/MIXER.md (OUTPUT and ANALOG)): half-dB steps, 0 = -12 dB, 24 = 0 dB (exact bypass), 72 = +24 dB. Persists across
        // resetProject (a device setting); takes effect with a 20 ms glide. Engine default is 0 dB; the product default
        // (fx::outputGainDefaultStep) is applied by the project and the hosts.
        void setOutputGainStep(int step);
        [[nodiscard]] int outputGainStep() const { return m_outputGain.step(); }
        // Analog output model (docs/MIXER.md (Analog output and input model)): internal 44.1 kHz grid, after OUTPUT gain, before the host
        // resampler and the limiter. Engine default OFF (bit-exact words); the product adapters switch it ON.
        // Adds AnalogOut::latencyWhenOn internal frames to the reported latency while on.
        void setAnalogOut(bool on, const AnalogOutParams& params, const AnalogInParams& input = AnalogInParams{});
        // Product switch: keep the prepared circuit parameters and state when unrelated effects change.
        void setAnalogEnabled(bool on) { m_analog.setEnabled(on); m_analogIn.setEnabled(on); syncTapAnalog(); }
        // Gain staging: the DA make-up of the converter stage in dB, applied always (0 = raw engine). With the analogue model off the stage adds the model's own +5.8 dB too,
        // so ANALOG on or off is the same level and only the colour changes. Control rate; the gain glides.
        void setDaMakeupDb(double db)
        { m_daMakeupDb = db; m_daSnap = true; m_daOnGain = float(std::pow(10.0, db / 20.0)); m_daOffGain = float(std::pow(10.0, (db + AnalogOut::modelOffCompensationDb) / 20.0)); applyLimiter(); }   // the converter's lift needs the output limiter (applyLimiter)
        [[nodiscard]] double daMakeupDb() const { return m_daMakeupDb; }
        [[nodiscard]] bool analogOutOn() const { return m_analog.enabled(); }
        [[nodiscard]] const AnalogOutParams& analogOutParams() const { return m_analog.params(); }
        // Limiter gain reduction of the last host call (1 = none), for a meter.
        [[nodiscard]] float limiterGain() const { return m_limiter.lastMinGain(); }
        // Samples the limiter's last-resort clamp touched since the stream started (the one counted clip point, M13).
        [[nodiscard]] uint32_t limiterClips() const { return m_limiterClips.load(std::memory_order_relaxed); }
        // Host frames to report as plug-in latency: ceil((48 pipeline + 40 resampler) * R / 44100). The 48 includes the Comp's 16-frame look-ahead (the same for both models, so the
        // number does not move when slots toggle) and the master slots' own look-ahead (none today); the Limiter's 64 host frames are added while it is on (M13).
        uint32_t liveLatencyHostFrames() const;
        // Host frames from an input sample to the output of an INP track: input converter + the 48-frame input window + the returns
        // adapter and Dynamix (48) + output converter, summed in internal frames and rounded once. 0 when not live.
        uint32_t liveInputLatencyHostFrames() const;
        // Blocks that found fewer than 32 converted input frames waiting (a defect counter; 0 by construction).
        uint32_t liveInputUnderruns() const;
        // Internal frames rendered so far (always a multiple of 32).
        uint64_t liveInternalFrame() const { return m_currentFrame; }
        // Read-only view for tests and diagnostics (live clock, LFO state).
        [[nodiscard]] const Engine& engine() const { return m_engine; }
        void setCostUnits(const bool _units) { m_engine.cost().setUnits(_units); }   // what takes the load: count work units instead of reading a clock (the WebAssembly way; the benchmark compares the two)
        // The voice budget (Engine::setVoiceBudget; docs/POLYPHONY-AUDIT-2026-10-31.md section 8): control thread, allocates nothing.
        void setVoiceBudget(const VoiceBudget& _budget) { m_engine.setVoiceBudget(_budget); }
        // Level tracks listening (Engine::listenStart, fnaTrackListen.h): the live session measures every track at its dry tap for `seconds`, then listenState() is Done.
        void listenStart(const double seconds) { m_engine.listenStart(seconds); }
        void listenStop() { m_engine.listenStop(); }
        [[nodiscard]] TrackListen::State listenState() const { return m_engine.listenState(); }
        const float* listenResults() { return m_engine.listenResults(); }
        // Rest below hearing (Radek, 2026-10-31), see Engine::setRestHoldFrames: a track whose output stays under Engine::restFloor (-120 dBFS) for this many
        // internal frames stops rendering until its next event. The product default is one second; 0 = never rest (the reference of fnaIdleFreezeTest).
        // The setting survives a prepare.
        static constexpr uint32_t restHoldFramesDefault = uint32_t(Engine::internalRate);
        void setRestHoldFrames(uint32_t _frames) { m_restHoldFrames = _frames; m_engine.setRestHoldFrames(_frames); }
        [[nodiscard]] uint32_t restHoldFrames() const { return m_restHoldFrames; }
        // Original machine tables (default) or FNA approximations for the TRX-BD windows and the EQ/drive
        // knob stages (docs/ROM-TABLES.md). Survives prepare and resetProject; takes effect at the next block.
        // In the live mode the returns panel is planned again from its knobs with the new lookups.
        void setTableSource(TableSource source);
        [[nodiscard]] TableSource tableSource() const { return m_engine.tableSource(); }

        // ---- Performance: scenes with a crossfader, macros, beat repeat (docs/MIXER.md (Performance: scenes + crossfader, macros, beat repeat); live recovered mode) ----
        // The working set of the loaded kit. A slot points at one parameter (perf::Kind); scenes and macro destinations point at slots.
        // Nothing assigned = nothing read or written (the render is unchanged). Controls glide on the 32-frame control clock.
        bool setPerfSlot(size_t slot, perf::Kind kind, size_t track, size_t id);
        bool setPerfSceneValue(size_t scene, size_t slot, int value);                // value < 0 removes
        bool setPerfMacroDest(size_t macro, size_t dest, int slot, int depth);       // slot < 0 empties
        bool setPerfScenes(int sceneA, int sceneB);                                  // -1 = none
        // E3: the XY pad blends four scenes (A top-left, B top-right, C bottom-left, D bottom-right; -1 = the base values). x is the
        // crossfader and y = 0 is the A/B crossfade exactly; y blends toward the C/D edge. Both gestures glide on the control clock.
        bool setPerfCorners(int sceneA, int sceneB, int sceneC, int sceneD);
        void setPerfXY(unsigned x, unsigned y);                                      // 0..127 each
        void setPerfCrossfader(unsigned value);                                      // 0..127, 0 = scene A, 127 = scene B
        bool setPerfMacro(size_t macro, unsigned value);                             // 0..127
        void clearPerf();
        [[nodiscard]] const perf::Scenes& perfScenes() const { return m_perf; }
        // Momentary beat repeat on the master: division 0..3 = 1/4, 1/8, 1/16, 1/32 while held, -1 releases. stutter gates each repeat
        // (gate 0..127). It starts on the sequencer's next step that falls on the slice grid (at once when stopped).
        void setBeatRepeat(int division, unsigned gate, bool stutter);
        [[nodiscard]] bool beatRepeatActive() const { return m_live && m_live->repeat.active(); }

	private:
		static constexpr size_t maximumPendingEvents = 256;
		static constexpr size_t maximumRenderedEvents = 512;

		bool insertEvent(const Event& _event);
        bool validResearchEvent(const Event& event);
        void collectEvents(Event* sequenceScratch, Event* merged, size_t capacity, size_t frames,
                           size_t& pendingCount, size_t& renderCount);
        void consumeEvents(size_t pendingCount, size_t frames);
        bool renderLiveBlock();
        void applyControlFxWrites();
        void refreshControlLockRows();
        void settleReturnsStartup();
        static constexpr size_t settleBlocks = 512;   // 16,384 frames, 0.37 s
        void syncSequencerMutes();
        void applyMuteMask(const TrackMask& _mask);
        void publishAppliedMutes(const TrackMask& _mask) { for(size_t i = 0; i < TrackMask::words; ++i) m_appliedMutesMask[i].store(_mask.word(i), std::memory_order_relaxed); m_appliedMutesPending.store(true, std::memory_order_release); }
        void feedTrigs(const Event* _events, const uint32_t* _steps, size_t _count);
        float clockBpm(float tempo) const;
        void resetLiveStream();
        void pushLiveOutput(cost::Lap* spent = nullptr);   // spent: what takes the load (the stereo image to the master, the DA + ANALOG to the converters)
        void meterBlock(const float* left, const float* right, uint32_t frames, size_t peakSlot, size_t rmsSlot);
        uint64_t liveHorizon() const;
        uint64_t transportFrame() const { return liveHorizon(); }
        void syncLiveEditFrame() { if(m_live) m_engine.setLiveEditFrame(liveHorizon()); }
        void queueLiveReturnsPlan(const ReturnsMasterCandidate::Plan& plan) { queueLiveReturnsPlanAt(liveHorizon(), plan); }
        void queueLiveReturnsPlanAt(uint64_t frame, const ReturnsMasterCandidate::Plan& plan);
        void applyLiveReturnsEdits();
        void replanLiveReturns();
        struct LiveState
        {
            static constexpr size_t maximumHostChunk = 1024;
            static constexpr size_t fifoCapacity = 1280;
            LiveReturns returns;       // Delay + Reverb return nodes of the graph, and the recovered EQ + Dynamix master front (fnaLiveMaster.h)
            float echoFeedSent = -1.0f;
            ReverbModulationCandidate modulationSource;
            HostResampler resampler;
            HostInputResampler hostInput;
            // R2 handover: one mono converter per prepared track, internal 44.1 -> project rate, between Engine::renderTracks and Engine::mixBlock
            // (pass-through at 44.1: the mix reads trackSignal(t) directly). Sized by prepare, never on the audio thread.
            std::vector<RateConverter> trackConverters;
            std::array<const float*, maxTrackCount> mixInputs{};
            std::array<std::array<float, 32>, maxTrackCount> converted{};
            // The right channel of a Layers track's handover pair (Engine::trackSignalRight): a second converter of the same kind per track (pass-through at 44.1, so it holds
            // no table there), its converted block, and the pointers mixBlock takes (null = a mono track).
            std::vector<RateConverter> trackConvertersR;
            std::array<const float*, maxTrackCount> mixInputsR{};
            std::array<std::array<float, 32>, maxTrackCount> convertedR{};
            uint32_t inputUnderruns = 0;
            HostFrameClock clock;
            ReturnsMasterCandidate::Plan plan;
            DynamixStartup startup = DynamixStartup::Original;
            uint32_t seed = 0;
            std::array<Event, maximumRenderedEvents> sequenced{};
            std::array<Event, maximumRenderedEvents> pocketRaw{};          // the sequencer's events before the pocket layer
            std::array<uint32_t, maximumRenderedEvents> pocketSteps{};     // the absolute step of each
            std::array<Event, maximumRenderedEvents + maximumPendingEvents> merged{};
            std::array<std::array<float, 32>, 6> buses{};
            std::array<float, fifoCapacity> fifoLeft{}, fifoRight{};
            size_t fifoCount = 0;
            // M45 Delta listen: the tap's block per internal block, resampled to the host rate on its own converter, only while a Delta is on.
            HostResampler deltaResampler;
            std::array<float, fifoCapacity> deltaLeft{}, deltaRight{};
            size_t deltaCount = 0;
            std::array<float, maximumHostChunk> deltaOutLeft{}, deltaOutRight{};
            bool faulted = false;
            // Returns panel. Edits are stamped with an internal frame and applied at block starts.
            static constexpr size_t maximumReturnsEdits = 8;
            struct ReturnsEdit { uint64_t frame = 0; ReturnsMasterCandidate::Plan plan; };
            std::array<ReturnsEdit, maximumReturnsEdits> returnsEdits{};
            size_t returnsEditCount = 0;
            LiveReturnsMap::Knobs knobs = LiveReturnsMap::defaultKnobs();
            // The panel travels through the CPU's smoother and section writers (docs/DSP-MD.md (Returns / master control clock (live recovered mode))):
            // knobs are targets, the plan changes section by section when a writer publishes changed words.
            MdReturnsControlClock rclock;
            ReturnsMasterCandidate::Plan wanted;
            std::array<LiveReturnsMap::Words, MdReturnsControlClock::sectionCount> published{};
            uint32_t publishedTempo = LiveReturnsMap::tempoWord(120.0);
            perf::BeatRepeat repeat;
            uint32_t tempoWord = LiveReturnsMap::tempoWord(120.0);
            uint32_t returnsRetries = 0;
            static constexpr uint32_t maximumReturnsAttempts = 256;
            uint32_t headAttempts = 0;
        };
        std::unique_ptr<LiveState> m_live;
        // Track taps. Storage is allocated by configureTapBuses; the stream restarts with the live stream.
        struct TapState
        {
            static constexpr size_t fifoCapacity = LiveState::fifoCapacity + 64;
            static constexpr size_t primeFrames = 32 + 16;   // the returns adapter block and the Dynamix lookahead of the main path
            struct Bus
            {
                HostResampler resampler;
                std::array<float, fifoCapacity> left{}, right{};
                size_t count = 0;
                // The pair's own DA + ANALOG converter (the same AnalogOut and make-up as the main out), prepared with the bus and run only
                // while the pair is used: a pair with nothing routed costs nothing. daHold keeps it running a few blocks after the last
                // signal so its filters ring out; the next use starts from a reset stage.
                AnalogOut analog{};
                float daGain = 1.0f;
                bool daSnap = true, daRunning = false;
                uint32_t daHold = 0;
                uint32_t daBlocks = 0;   // blocks the converter has run since the tap buses were configured (test and diagnostics)
                // The pair's own output limiter: the same -1 dBTP ceiling as the main out (CLAUDE.md "the output limiter is always on"), configured
                // with the main one (applyLimiter) and, like the converter, run only while the pair is used; its look-ahead is the same latency as the
                // main path's limiter, so the pair stays lined up with the main out. limHold counts the host frames it keeps running after the
                // converter stopped, so a tail passes through before it is skipped; the next use starts from a reset window.
                fx::Limiter limiter{};
                uint32_t limHold = 0;
                bool limRunning = false;
            };
            static constexpr uint32_t daHoldBlocks = 16;   // 16 x 32 internal frames, about 12 ms
            static constexpr double limHoldSeconds = 0.25;
            std::vector<Bus> buses;
            std::array<std::array<std::array<float, 32>, 2>, maxTapBuses> block{};
        };
        std::unique_ptr<TapState> m_taps;
        std::array<uint8_t, maxTrackCount> m_tapBusOfTrack{};
        std::array<bool, maxTrackCount> m_tapKeep{};
        void syncTapMasks();
        void syncTapAnalog(bool withParams = false);
        static void applyDaGain(float& gain, float target, float* left, float* right);
        void primeTaps();
        void pushTapBlock();
        uint64_t m_liveHostFrames = 0;
        static constexpr uint32_t maximumReturnsFaultRun = 16;   // consecutive failed returns blocks before the session latches
        uint32_t m_returnsFaultRun = 0;
        std::atomic<uint32_t> m_busNonFinite{0}, m_returnsRecoveries{0}, m_returnsSoftClips{0};
        bool applyReturnsPlan(const ReturnsMasterCandidate::Plan& plan);   // LiveReturns::setPlan plus the Delay -> Reverb feed on the graph

        uint32_t m_fxMask = fx::FeatureAll;
        fx::FinishParams m_finish{};
        mix::MasterFront m_front;
        fx::Limiter m_limiter{};
        fx::OutputGain m_outputGain{};
        fx::OutputTrim m_trim{};
        float* m_unlistenLeft = nullptr; float* m_unlistenRight = nullptr; bool m_unlistenFilled = false;
        mix::DeltaTap m_deltaTap{};   // M45
        bool m_deltaWanted = false;
        float m_deltaWet = 0.0f;      // 0 the mix, 1 the Delta; glides over ~5 ms
        mix::Monitor m_monitor{};   // M33 Listen mode: the last stage of the live output, after the meters
        std::atomic<uint32_t> m_limiterClips{0};
        bool m_outputLimiterOn = false, m_outputSnap = false;
        AnalogOut m_analog{};
        double m_daMakeupDb = 0.0;
        uint32_t m_restHoldFrames = restHoldFramesDefault;
        float m_daGain = 1.0f, m_daOnGain = 1.0f, m_daOffGain = 1.0f;
        bool m_daSnap = true;
        AnalogIn m_analogIn{};
        double m_hostRate = 0;
        double m_projectRate = Engine::internalRate;
        void applyFinish();
        void applyLimiter();
        void servicePerf();
        void resetPerf();
        // Mixer targets of the performance slots (perf::Kind::Mixer): the value the performer's edit would restore, kept while a slot overrides it.
        bool setMasterRaw(uint32_t id, float value);
        void perfNoteEdit(uint32_t domain, size_t track, uint32_t param, float value);
        // The same for the performance FX (domains 3 and 4): `paramId` is the registry id of the parameter; it is matched against the target's id.
        void perfNoteParam(uint32_t domain, size_t track, uint32_t paramId, size_t slot, float value);
        // The registry row range of the parameter a domain 3 / 4 target points at, now; false when the slot / return is empty or the kind has no such parameter.
        struct PerfFxParam { uint16_t id = 0; size_t index = 0; float lo = 0, hi = 0, def = 0; };
        [[nodiscard]] bool perfFxParam(const perf::MixerTarget& target, size_t track, PerfFxParam& out) const;
        [[nodiscard]] float perfMixerCurrent(const perf::MixerTarget& target, size_t track) const;
        bool perfMixerApply(const perf::MixerTarget& target, size_t track, float real);
        float perfMixerBaseKnob(size_t track, size_t id) const;
        [[nodiscard]] float perfMixerKnob(const perf::MixerTarget& target, size_t track, float real) const;
        [[nodiscard]] float perfMixerReal(const perf::MixerTarget& target, size_t track, float knob) const;
        void perfMixerWrite(const perf::Write& write);
        struct PerfHold { bool active = false; uint8_t track = 0, id = 0; float base = 0.0f; };
        std::array<PerfHold, perf::slotCount> m_perfHold{};
        // Performance gestures (crossfader, macros, scene choice, beat repeat) are stamped with the host horizon like every edit and
        // applied at the first 32-frame block at or after it, so the render does not depend on how the host splits the stream.
        struct PerfEdit { uint64_t frame = 0; uint8_t op = 0; int32_t a = 0, b = 0, c = 0; };
        void queuePerfEdit(PerfEdit edit);
        void applyPerfEdit(const PerfEdit& edit);
        static constexpr size_t maximumPerfEdits = 256;
        std::array<PerfEdit, maximumPerfEdits> m_perfEdits{};
        size_t m_perfEditCount = 0;

        perf::Scenes m_perf;
        // Returns knobs held by a scene or macro (-1 = the host's value).
        std::array<int16_t, perf::returnsKnobCount> m_perfReturns{};
        double m_mixBeat = 0.0;         // song position in beats at the first frame of the block (grid-synced inserts)
        double m_tempoFactor = 1.0;     // sequencer tempo multiplier x1, x2, x3/4, x3/2

		void keepPlan(size_t track, std::unique_ptr<MultiPlan> plan);   // the plan the engine reads from `track` on; the one it replaces is retired
		Engine m_engine;
        stream::Streams m_streams;
        void (*m_streamWait)(void*) = nullptr; void* m_streamWaitContext = nullptr; size_t m_streamThreshold = 0;
        SamplePool m_pool;
        std::array<std::unique_ptr<MultiPlan>, maxTrackCount> m_plans;   // the plans the engine reads (one per track)
        struct RetiredPlan { std::unique_ptr<MultiPlan> plan; uint64_t atFrame = 0; };
        // Replaced plans, deleted once a second of rendering has passed. Fixed capacity, never grows: keepPlan / resetProject run on the worklet thread.
        static constexpr size_t retiredCapacity = 2 * maxTrackCount + 8;
        std::array<RetiredPlan, retiredCapacity> m_retiredPlans;
        size_t m_retiredCount = 0;
        bool makeRetiredRoom(size_t needed);                              // sweeps (age and not in use, then just not in use); false = no room for `needed` more
        // The built-in sources (fnaDefaultSource.h), built once by prepare and shared read-only by every WAVE / MULTI track that has no instrument, so a machine
        // select on the render thread neither builds nor frees a plan (review #1, 2026-11-01). Index 0 = sample, 1 = wave.
        std::array<std::unique_ptr<MultiPlan>, 2> m_defaultPlans;
        bool buildDefaultPlans();
        [[nodiscard]] bool isDefaultPlan(const MultiPlan* plan) const { return plan != nullptr && (plan == m_defaultPlans[0].get() || plan == m_defaultPlans[1].get()); }
        PlanDisposer m_planDisposer = nullptr;
        void* m_planDisposerContext = nullptr;
		Sequencer m_sequencer;
		TrigFeed m_trigFeed;
		// The trig log of the snapshot (snapshot.layout.json trigInfo / trigStep / trigFrame): the last trigs fed, a ring written by feedTrigs and copied into the
		// record by writeSnapshot, both on the render thread (no lock, no allocation). info = track | flags << 8 | velocity << 16 | pitch << 24.
		struct TrigLogEntry { uint64_t frame = 0; uint32_t step = 0; uint32_t info = 0; };
		std::array<TrigLogEntry, snapshot::trigInfo.len> m_trigLog{};
		uint32_t m_trigLogTotal = 0;
		MeterBank m_meters;
		// Snapshot (see enableSnapshot). Writer state is touched by the render thread only.
		SnapshotBuffer m_snapshot;
		bool m_snapOn = false;
		double m_snapRate = 60.0;
		uint32_t m_snapSeq = 0;
		uint64_t m_snapInterval = 0, m_snapMinGap = 0, m_snapSince = 0;
		std::array<int16_t, MeterBank::trackCount> m_snapHeads{};
		double m_blockStamp = 0.0;
		float m_snapClipsSeen = 0.0f;
		float m_cpuMean = 0.0f, m_cpuPeak = 0.0f, m_cpuOverruns = 0.0f;
		std::atomic<uint32_t> m_appliedSeq{0};
		std::atomic<bool> m_snapForce{false};
		std::atomic<float> m_hostApp{-1.0f};
		std::atomic<uint32_t> m_hostLatency{0};
		std::atomic<bool> m_hostFaulted{false};
		void writeSnapshot(bool _faulted);
		ScopeRing m_scope;
		LoudnessMeter m_loudness;
		LoudnessMeter m_preLoudness;   // the same meter before the output limiter (gain fix 3, 2026-10-29): Auto loudness steers OUTPUT by it
		std::atomic<uint32_t> m_passes{0};
		std::atomic<bool> m_chainEnded{false};
		std::atomic<bool> m_appliedMutesPending{false};
		std::array<std::atomic<uint64_t>, TrackMask::words> m_appliedMutesMask{};
		Pocket m_pocket;
		Pocket::Settings m_pocketSettings;
		std::array<Event, maximumPendingEvents> m_pendingEvents{};
		size_t m_pendingEventCount = 0;
		uint64_t m_currentFrame = 0;
        float m_tempoBpm = 120.0f;
        std::array<bool, maxTrackCount> m_multiJoin{};   // the tracks that join the multi-trig channel

	};
}
