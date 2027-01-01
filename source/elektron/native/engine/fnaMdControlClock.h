#pragma once

#include "fnaMdControlPass.h"

#include <array>
#include <cstdint>

namespace fna
{
    // Deterministic, allocation-free model of how a raw per-track control word travels from a
    // knob or a lock to the word the track block route reads, at the 44.1 kHz internal clock.
    // Independent realisation of the behavioural spec in docs/DSP-MD.md (MD control clock (candidate; wired into the live recovered mode)); no original
    // code, table or constant beyond the arithmetic relations and cadences stated there.
    //
    // The arithmetic of every pass (smoother, LFO clock, overlays, trigger service) is
    // MdControlPass (24 kit parameters per track, 16 LFOs); this class owns only the timeline:
    //   pass (every 96 frames: regular every 4th with the LFO clock, otherwise a trigger pass
    //   while a trigger is pending) -> effective copy (+6 frames) -> published words (every
    //   96 frames on a lattice locked to the passes) -> block read.
    // The clock is forward only: every mutator and query names a frame and first advances the
    // timeline to it. A change landing at frame f is visible to a block starting at frame >= f.
    // With the trigger service off (the default, `setServiceEnabled(false)`) no trigger pass ever
    // runs and no LFO has an effect, so the nine published words behave exactly as the
    // smoother-only model they replaced. Callers own frame arithmetic (HostFrameClock converts).
    class MdControlClock
    {
    public:
        MdControlClock() { reset(); }
        static constexpr unsigned trackCount = MdControlPass::trackCount;           // one group
        static constexpr unsigned maxTrackCount = MdControlPass::maxTrackCount;   // storage
        // Tracks the clock runs over (default 16); see MdControlPass::setTrackCount. Call before reset().
        bool setTrackCount(unsigned n) { return m_pass.setTrackCount(n); }
        unsigned count() const { return m_pass.count(); }
        static constexpr unsigned paramCount = MdControlPass::wordCount;   // 24 kit parameters
        static constexpr unsigned totalParamCount = MdControlPass::totalWordCount;   // + FNA extra-LFO words 24..32
        static constexpr unsigned firstWordParam = 8;                      // Amd is kit parameter 8
        // Published kit parameters 8..16, in the order they are published (the word API below).
        enum Word : unsigned { Amd, Amf, Eqf, Eqg, Fltf, Fltw, Fltq, Srr, Dist, wordCount };

        static constexpr uint32_t smootherPeriod = 384;     // measured gaps 383/384/385, mean 383.98
        static constexpr uint32_t effectiveDelay = 6;       // measured exactly 6
        static constexpr uint32_t publicationPeriod = 96;   // measured gaps 93..100, mean 96.0
        static constexpr uint32_t publicationLatency = 28;  // after the effective copy; measured 26..30
        static constexpr uint32_t writerLatency = 33;       // smoother write (this class's pass) to the mixer/machine words: the CPU writer record is written 11 frames
                                                            // before the smoother write and the DSP word follows it by 43..46 (docs/DSP-MD.md (MD unmodulated knob edits: mixer and machine words (review record))); measured 32..35
        static constexpr uint32_t lockLatency = 45;         // lock/trig write to published; measured 43..46
        // The CPU hands the words of all tracks to the DSP in one burst, track 0 first, one frame later for every six tracks
        // (16 tracks span 2 frames), for locks and for the 96-frame publication alike (docs/DSP-MD.md (Several tracks at once on the MD control path (review record)),
        // temp/md-multitrack-gate: 15 bursts over 16 tracks, jitter +-1). Frames added to track `t`'s publication after track 0's.
        // Track editions beyond 16 repeat the rule per group of 16 (each group is its own domain).
        static constexpr uint32_t landingOffset(const unsigned track) { return (track & 15u) / 6u; }
        static constexpr uint32_t blockFrames = 32;
        // The DSP block grid of the engine (blocks start at multiples of 32) against the control lattice, recovered from the firmware (docs/DSP-MD.md (Note latch: which DSP block a trig lands in)):
        // a pass delivers its words (and a note's command word) writerLatency frames later, and the DSP2 consumes them in its pass of the track, which comes
        // 6 frames after the delivery of track 0 in the recorded boot (delivery at phase 22, pass at phase 28). Placing the lattice so that every pass
        // starts 39 frames before a block boundary reproduces that relation: pass + 33 delivers, the boundary follows at pass + 39.
        static constexpr uint32_t dspGridPhase = 25;
        // The DSP2 pass of track t within one block cycle, in frames after the pass of track 0 (firmware record: track 0 at phase 28, tracks 1..15 at
        // phases 6..26 of the next cycle, i.e. 10..30 frames later).
        static constexpr uint8_t dsp2PassOffset[16] = {0, 10, 11, 12, 14, 15, 16, 18, 19, 20, 22, 23, 24, 26, 28, 30};
        // Frame of the next lattice pass (strictly after the frame the clock was last advanced to).
        uint64_t nextPassFrame() const { return m_nextPass; }
        static constexpr uint32_t knobScale = 128;          // raw word = 128 * knob (14 bit)
        static constexpr uint32_t passesPerRegular = smootherPeriod / publicationPeriod;

        // Index laws applied by the block route to a published raw word.
        static constexpr unsigned eqGainIndex(uint16_t w) { return w / 128u; }   // 0..127
        static constexpr unsigned eqFrequencyIndex(uint16_t w) { return w / 8u; } // 0..2047
        static constexpr unsigned driveBucket(uint16_t w) { return w / 64u; }     // 0..255

        // Start every stage of every word at the exact raw words and place the lattice: regular
        // passes at phase + 384n, trigger-pass slots every 96 frames between them, publications at
        // phase + 34 + 96m (phase < 384). The LFOs return to their defaults; the tempo is kept.
        void reset(uint32_t smootherPhase = 0, uint16_t initialWord = 0)
        {
            m_now = 0;
            m_phase = smootherPhase % smootherPeriod;
            m_pass.reset(m_pass.tempoScalar());
            for(unsigned t = 0; t < maxTrackCount; ++t)
                for(unsigned w = paramCount; w < totalParamCount; ++w) m_pass.loadWord(t, w, initialWord, initialWord, initialWord);
            for(unsigned t = 0; t < maxTrackCount; ++t)
                for(unsigned w = 0; w < paramCount; ++w)
                {
                    m_pass.loadWord(t, w, initialWord, initialWord, initialWord);
                    m_snapshot[t][w] = m_effective[t][w] = m_published[t][w] = initialWord;
                    m_writerPending[t][w] = m_writer[t][w] = initialWord;
                    m_lockDue[t][w] = none;
                }
            m_held.fill(0);
            m_heldCount = 0;
            m_latticeDue.fill(none);
            m_lockCount.fill(0);
            m_latticePending = m_lockTotal = m_pendCount = 0;
            m_trigSeen = m_machineLivePending = m_machineLive = {};
            m_pendDue.fill(none);
            m_lastService.fill(0);
            m_extraPass = false;
            m_nextWriter = none;
            m_service = false;
            m_passIndex = 0;
            m_nextPass = m_phase;
            m_nextEffective = none;
            m_nextPublication = m_phase + effectiveDelay + publicationLatency;
        }

        bool advanceTo(uint64_t frame)
        {
            if(frame < m_now) return false;
            if(m_heldCount) releaseHeld(frame);
            for(;;)
            {
                uint64_t next = m_nextPass;
                if(m_nextWriter < next) next = m_nextWriter;
                if(m_nextEffective < next) next = m_nextEffective;
                if(m_nextPublication < next) next = m_nextPublication;
                uint64_t lock = lockDueMin();
                if(lock < next) next = lock;
                if(m_latticePending)   // the per-track scans below run only while something is pending (they were 128-track loops at every step, 2026-11-01)
                    for(unsigned t = 0; t < m_pass.count(); ++t)
                        if(m_latticeDue[t] < next) next = m_latticeDue[t];
                if(next > frame) break;
                m_now = next;
                // Order within one frame: pass, effective copy, lock publish, lattice publish.
                if(m_nextPass == next)
                {
                    const bool regular = m_passIndex % passesPerRegular == 0;
                    bool ran = true;
                    // A played note's flag is read by the first slot at least noteServiceLead frames after it rose (recorded, docs/DSP-MD.md (MD trigger service: reload of all words, service lattice, note lead (review record))).
                    if(m_pendCount)
                        for(unsigned t = 0; t < m_pass.count(); ++t)
                            if(m_pendDue[t] != none && m_pendDue[t] <= next) { if(!m_pass.pending(t)) m_pass.setVelocity(t, m_pendVelocity[t]); m_pass.trigger(t); m_pendDue[t] = none; --m_pendCount; installHeld(t); }
                    if(regular || (m_service && m_pass.anyPending()) || m_extraPass)
                    {
                        // Pass stages in the recovered order; the writers (mixer words, machine
                        // words) read the effective bank after the trigger service and before the
                        // LFO clock, i.e. the previous pass's overlay; the DSP words arrive
                        // writerLatency frames after the pass frame (smoother write).
                        for(unsigned t = 0; t < m_pass.count(); ++t) if(m_pass.pending(t)) m_lastService[t] = next;
                        m_pass.serviceTriggers();
                        m_writerPending = m_pass.effectiveBank();
                        m_machineLivePending = m_trigSeen;
                        m_nextWriter = next + writerLatency;
                        if(regular) m_pass.lfoClock();
                        m_pass.smootherStep();
                        m_pass.overlayAndPublish();
                        m_extraPass = false;
                    }
                    else ran = false;
                    if(ran)
                    {
                        m_snapshot = m_pass.effectiveBank();
                        m_nextEffective = next + effectiveDelay;
                    }
                    ++m_passIndex;
                    m_nextPass = next + publicationPeriod;
                }
                if(m_nextWriter == next)
                {
                    m_writer = m_writerPending;
                    m_machineLive = m_machineLivePending;
                    m_nextWriter = none;
                }
                if(m_nextEffective == next)
                {
                    m_effective = m_snapshot;
                    m_nextEffective = none;
                }
                if(m_lockTotal)
                for(unsigned t = 0; t < m_pass.count(); ++t)
                    if(m_lockCount[t])   // only a track with a lock publication pending (128 tracks x paramCount compares at every step otherwise)
                        for(unsigned w = 0; w < paramCount; ++w)
                            if(m_lockDue[t][w] == next) { m_published[t][w] = m_effective[t][w]; m_lockDue[t][w] = none; --m_lockCount[t]; --m_lockTotal; }
                // The words of a track that lands later in the burst are read from the effective bank at its own frame.
                if(m_latticePending)
                    for(unsigned t = 0; t < m_pass.count(); ++t)
                        if(m_latticeDue[t] == next) { m_published[t] = m_effective[t]; m_latticeDue[t] = none; --m_latticePending; }
                if(m_nextPublication == next)
                {
                    // unconditional, all tracks, changed or not; track t lands landingOffset(t) frames after track 0
                    for(unsigned t = 0; t < m_pass.count(); ++t)
                    {
                        if(landingOffset(t) == 0) m_published[t] = m_effective[t];
                        else { if(m_latticeDue[t] == none) ++m_latticePending; m_latticeDue[t] = next + landingOffset(t); }
                    }
                    m_nextPublication = next + publicationPeriod;
                }
            }
            m_now = frame;
            return true;
        }

        // ---- kit-parameter API (0..23) ----

        // Live knob edit (0..127): target only; the smoother and publication carry it.
        bool setKnobParam(uint64_t frame, unsigned track, unsigned param, unsigned knob)
        {
            if(track >= m_pass.count() || param >= totalParamCount || knob > 127 || !advanceTo(frame)) return false;
            return m_pass.setTarget(track, param, knob);
        }

        // Trig or parameter lock: target, smoothed and effective take 128*value at once (both
        // directions, no residue) and publish lockLatency frames later.
        bool triggerParam(uint64_t frame, unsigned track, unsigned param, unsigned value)
        {
            if(track >= m_pass.count() || param >= totalParamCount || value > 127 || !advanceTo(frame)) return false;
            const uint16_t raw = uint16_t(value * knobScale);
            if(m_service && param >= firstWordParam && param < firstWordParam + wordCount)
            {
                hold(frame, track, param, raw);
                return true;
            }
            return loadNow(frame, track, param, raw);
        }
        // A step's words for the DSP (8..16) and its note go out with the same service pass: until that pass the sound before keeps its own. So a filter that
        // a lock had moved comes back while the new note sounds already, which is heard (a thump of up to 20 dB, GND-SIN with FLTF locked to 100).
        // Without a note at the same frame there is no pass to wait for.
        void hold(const uint64_t frame, const unsigned track, const unsigned param, const uint16_t raw)
        {
            if(!m_held[track]) { ++m_heldCount; m_heldFrame[track] = frame; }
            m_held[track] |= uint16_t(1u << (param - firstWordParam));
            m_heldRaw[track][param - firstWordParam] = raw;
        }
        void installHeld(const unsigned track)
        {
            if(!m_held[track]) return;
            for(unsigned w = 0; w < wordCount; ++w)
                if((m_held[track] >> w) & 1u) m_pass.loadWord(track, firstWordParam + w, m_heldRaw[track][w], m_heldRaw[track][w], m_heldRaw[track][w]);
            m_held[track] = 0;
            --m_heldCount;
        }
        void releaseHeld(const uint64_t frame)
        {
            for(unsigned t = 0; t < m_pass.count(); ++t)
                if(m_held[t] && m_heldFrame[t] < frame && m_pendDue[t] == none)
                {
                    const auto words = m_held[t];
                    m_held[t] = 0;
                    --m_heldCount;
                    for(unsigned w = 0; w < wordCount; ++w)
                        if((words >> w) & 1u) loadNow(m_heldFrame[t], t, firstWordParam + w, m_heldRaw[t][w]);
                }
        }
        bool loadNow(const uint64_t frame, const unsigned track, const unsigned param, const uint16_t raw)
        {
            m_pass.loadWord(track, param, raw, raw, raw);
            if(param >= paramCount) return true;   // extra-LFO words are read by the pass only, never published
            m_snapshot[track][param] = m_effective[track][param] = raw;
            if(m_lockDue[track][param] == none) { m_lockDue[track][param] = frame + lockLatency + landingOffset(track); ++m_lockCount[track]; ++m_lockTotal; }
            return true;
        }

        // Live-mode activation/reset: put every stage of one word at the raw word at once and
        // publish it immediately (no latency, no smoothing). Not a model of any hardware event.
        bool forceRawParam(unsigned track, unsigned param, uint16_t raw)
        {
            if(track >= m_pass.count() || param >= totalParamCount) return false;
            if(m_held[track] && param >= firstWordParam && param < firstWordParam + wordCount)
                if(!(m_held[track] &= uint16_t(~(1u << (param - firstWordParam))))) --m_heldCount;
            m_pass.loadWord(track, param, raw, raw, raw);
            if(param >= paramCount) return true;
            m_snapshot[track][param] = m_effective[track][param] = m_published[track][param] =
                m_writerPending[track][param] = m_writer[track][param] = raw;
            if(m_lockDue[track][param] != none) { m_lockDue[track][param] = none; --m_lockCount[track]; --m_lockTotal; }
            return true;
        }

        // A note or sequencer step: sets the track's LFO pending flag so that the next pass slot
        // services the trigger (reloads the track's 24 words to their targets, dispatches its LFO).
        // Only when the trigger service is enabled; otherwise nothing happens.
        // `lead` frames: a played MIDI note is serviced by the first slot at least `noteServiceLead` frames after its flag rose; a sequencer trig by the next slot (lead 0).
        bool noteTrigger(uint64_t frame, unsigned track, uint32_t lead = 0)
        {
            if(track >= m_pass.count() || !advanceTo(frame)) return false;
            m_trigSeen[track] = true;
            if(!m_service) return true;
            // The velocity goes with the trig that raises the flag; a trig merged into a pending one keeps the first velocity (review D3, 2026-11-01).
            if(lead == 0) { if(!m_pass.pending(track) && m_pendDue[track] == none) m_pass.setVelocity(track, m_incomingVelocity[track]); m_pass.trigger(track); }
            else if(m_pendDue[track] == none && !m_pass.pending(track)) { m_pendDue[track] = frame + lead; m_pendVelocity[track] = m_incomingVelocity[track]; ++m_pendCount; }
            return true;
        }
        // A sequencer trig is serviced by the first slot whose service stage (10 frames before the pass frame) is at least about 20 frames after the flag rose,
        // i.e. a pass at least 30 frames away (209 trigs: a slot nearer than 20 frames is skipped, one 24 or more away is used; docs/DSP-MD.md (Note latch: which DSP block a trig lands in)).
        static constexpr uint32_t sequencerServiceLead = 30;
        static constexpr uint32_t noteServiceLead = 60;   // flag of a MIDI note to the first pass that services it: 50 frames to the slot's service stage (50 serviced, 49 skipped; 24 notes x 2 runs) + 10 to this class's pass frame

        // The sequencer's pattern starts (transport start, every pass): every modulator slot of every track hears mod::Trig::PatternStart (the MSEG with the restart mode Pattern restarts at its next tick).
        // It only raises the slots' flags and moves no time: the clock is not advanced here (an earlier-stamped edit would meet a later clock).
        void patternStart() { m_pass.patternStart(); }
        // Pattern load / transport start: one extra no-clock pass at the next 96-frame slot (recovered).
        void requestExtraPass() { if(m_service) m_extraPass = true; }

        // Words of the mixer (17..20) and machine (0..7) writers: the effective bank of the previous
        // pass, delivered writerLatency frames after the pass start. The machine words only count
        // after the track's first trigger.
        uint16_t writerParam(unsigned track, unsigned param) const { return m_writer[track][param]; }
        // Pass frame at which the track's last trigger service ran (0 = never).
        uint64_t lastService(unsigned track) const { return m_lastService[track]; }
        bool machineWriterLive(unsigned track) const { return m_machineLive[track]; }

        // Trigger service on/off. Off: no trigger ever becomes pending (the smoother-only model).
        void setServiceEnabled(bool enabled) { m_service = enabled; }
        bool serviceEnabled() const { return m_service; }

        // Tempo scalar T = BPM * 24 for the LFO speed law (internal clock only).
        void setTempoScalar(uint32_t t) { m_pass.setTempoScalar(t); }
        uint32_t tempoScalar() const { return m_pass.tempoScalar(); }

        // Modulator slots (fnaMod.h): slot 0 = the official LFO, 1..3 = the extras; the two oscillator views into them.
        mod::Slot& slot(unsigned track, unsigned i) { return m_pass.slot(track, i); }
        const mod::Slot& slot(unsigned track, unsigned i) const { return m_pass.slot(track, i); }
        bool setDestination(unsigned track, unsigned slot, unsigned destTrack, unsigned destParam, unsigned destLayer = 0)
        { return m_pass.setDestination(track, slot, destTrack, destParam, destLayer); }
        bool setDestinationOutput(unsigned track, unsigned slot, unsigned output) { return m_pass.setDestinationOutput(track, slot, output); }
        bool setPrimaryInvert(unsigned track, unsigned slot, bool invert) { return m_pass.setPrimaryInvert(track, slot, invert); }
        bool setSlotTarget(unsigned track, unsigned slot, unsigned index, const mod::Target& target) { return m_pass.setSlotTarget(track, slot, index, target); }
        bool setType(unsigned track, unsigned slot, mod::Type type) { return m_pass.setType(track, slot, type); }
        // The free nodes of the modular chain (MdControlPass node bank): base word of a node knob (128 * grid value); read the effective word and the mask of live words.
        bool setNodeWord(unsigned track, unsigned index, unsigned word) { return m_pass.setNodeWord(track, index, word); }
        // The velocity (0..127) of the trig about to be raised on a track (noteTrigger follows); it reaches the Envelope only if that trig raises the flag.
        void setVelocity(unsigned track, unsigned velocity) { if(track < maxTrackCount) m_incomingVelocity[track] = uint8_t(velocity > 127 ? 127 : velocity); }
        // The Sample / Slice destinations (MdControlPass::sampleParam, sliceParam): the track's slot values at its last trig service (an overlay-law delta).
        int32_t travel(unsigned track, unsigned param) const { return m_pass.travel(track, param); }
        ExtraLfo& extraLfo(unsigned track, unsigned e) { return m_pass.extra(track, e); }
        const ExtraLfo& extraLfo(unsigned track, unsigned e) const { return m_pass.extra(track, e); }
        MdLfo& lfo(unsigned i) { return m_pass.lfo(i); }
        const MdLfo& lfo(unsigned i) const { return m_pass.lfo(i); }
        const MdControlPass& pass() const { return m_pass; }

        // ---- nine-word API (kit parameters 8..16) ----
        bool setKnob(uint64_t frame, unsigned track, unsigned word, unsigned knob)
        { return word < wordCount && setKnobParam(frame, track, firstWordParam + word, knob); }
        bool trigger(uint64_t frame, unsigned track, unsigned word, unsigned value)
        { return word < wordCount && triggerParam(frame, track, firstWordParam + word, value); }
        bool forceRaw(unsigned track, unsigned word, uint16_t raw)
        { return word < wordCount && forceRawParam(track, firstWordParam + word, raw); }

        // The block route's view: advance to the block start, then read the published words.
        bool beginBlock(uint64_t blockStartFrame) { return advanceTo(blockStartFrame); }
        uint16_t published(unsigned track, unsigned word) const { return m_published[track][firstWordParam + word]; }
        uint16_t smoothed(unsigned track, unsigned word) const { return m_pass.smoothed(track, firstWordParam + word); }
        uint16_t effective(unsigned track, unsigned word) const { return m_effective[track][firstWordParam + word]; }
        uint16_t target(unsigned track, unsigned word) const { return m_pass.target(track, firstWordParam + word); }
        uint16_t publishedParam(unsigned track, unsigned param) const { return m_published[track][param]; }
        uint16_t smoothedParam(unsigned track, unsigned param) const { return m_pass.smoothed(track, param); }
        uint16_t effectiveParam(unsigned track, unsigned param) const { return m_effective[track][param]; }
        uint16_t targetParam(unsigned track, unsigned param) const { return m_pass.target(track, param); }
        uint64_t now() const { return m_now; }

    private:
        static constexpr uint64_t none = ~uint64_t(0);
        using Plane = MdControlPass::Bank;

        uint64_t lockDueMin() const
        {
            uint64_t m = none;
            if(m_lockTotal == 0) return m;
            for(unsigned t = 0; t < m_pass.count(); ++t)
                if(m_lockCount[t])
                    for(unsigned w = 0; w < paramCount; ++w)
                        if(m_lockDue[t][w] < m) m = m_lockDue[t][w];
            return m;
        }

        MdControlPass m_pass;
        // snapshot: the pass's effective bank at the pass frame; effective: the copy 6 frames later;
        // published: what the lattice or a lock publication carries to the block route.
        Plane m_snapshot{}, m_effective{}, m_published{}, m_writerPending{}, m_writer{};
        std::array<bool, maxTrackCount> m_trigSeen{}, m_machineLivePending{}, m_machineLive{};
        std::array<uint64_t, maxTrackCount> m_pendDue{}, m_lastService{};
        std::array<uint8_t, maxTrackCount> m_incomingVelocity = [] { std::array<uint8_t, maxTrackCount> a{}; a.fill(127); return a; }(), m_pendVelocity = m_incomingVelocity;
        uint64_t m_nextWriter = none;
        bool m_extraPass = false;
        std::array<std::array<uint64_t, paramCount>, maxTrackCount> m_lockDue{};
        std::array<std::array<uint16_t, wordCount>, maxTrackCount> m_heldRaw{};   // a step's words on their way to the service pass of its note (hold())
        std::array<uint64_t, maxTrackCount> m_heldFrame{};
        std::array<uint16_t, maxTrackCount> m_held{};
        uint32_t m_heldCount = 0;
        std::array<uint16_t, maxTrackCount> m_lockCount{};   // per track, how many of m_lockDue are pending (not none)
        std::array<uint64_t, maxTrackCount> m_latticeDue{};
        uint32_t m_latticePending = 0, m_lockTotal = 0, m_pendCount = 0;   // how many of m_latticeDue, m_lockDue and m_pendDue are pending (not none): the scans skip at 0   // a track's share of the 96-frame publication, due landingOffset(t) frames late
        uint64_t m_now = 0, m_nextPass = 0, m_nextEffective = none, m_nextPublication = 0;
        uint64_t m_passIndex = 0;
        uint32_t m_phase = 0;
        bool m_service = false;
    };
}
