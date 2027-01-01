// Engine, live state: transport, kit load, knob edits, LFOs, slides, perf writes, live mixer words (split from fnaEngine.cpp 2026-10-28, refactor 5; every function moved verbatim).
#include "fnaEngineInternal.h"

namespace fna
{
    using namespace engineDetail;
    void Engine::resetLiveState()
    {
        m_liveClock.setTrackCount(unsigned(m_trackCount));
        m_liveClock.reset();
        m_pendingNoteCount = 0;
        m_liveTempoScalar = 120u * 24u;
        m_liveClock.setTempoScalar(m_liveTempoScalar);
        refreshE12TempoControls();
        reinit(m_liveTempoPending);
        reinit(m_liveStartPending);
        reinit(m_liveBlockTrack);
        reinit(m_liveWords);
        reinit(m_liveIntent);
        reinit(m_liveLfoIntent);
        reinit(m_liveLfoApplied);
        m_liveLfoEditCount = 0;
        reinit(m_liveModMask);
        for(size_t t = 0; t < m_trackCount; ++t)
            if(m_liveMachineMask[t]) restoreLiveMachine(t, m_liveMachineMask[t]);
        reinit(m_liveMachineMask);
        reinit(m_liveMachineWords);
        reinit(m_liveRawValid);
        reinit(m_liveRaw);
        reinit(m_liveMixerWords);
        reinit(m_liveInverted);
        reinit(m_liveSlideMask);
        reinit(m_liveEditMask);
        m_liveEqKey.fill(-1);
        m_liveDriveKey.fill(-1);
        reinit(m_liveIn);
        reinit(m_liveOut);
        reinit(m_liveGate);
        reinit(m_liveRecovered);
        m_liveEditCount = m_liveMixerCount = 0;
        m_liveCapture = m_liveDefer = m_liveInEvent = false;
        m_liveEditFrame = 0;
    }

    bool Engine::setLiveBlockMode(const bool enabled)
    {
        if(!m_prepared) return false;
        m_liveMode = enabled;
        resetLiveState();
        reinit(m_analysisMdTrackBlock);
        m_drop.fill({}); m_trackRest.fill(0); m_restQuiet.fill(0); m_restZeroRun.fill(0); m_chainQuiet.fill(0); m_chainRest.fill(0); m_restCount = 0;
        for(size_t track = 0; track < m_trackCount; ++track) { updateMdTrack(track, true); updateMdMixer(track, true); }
        return true;
    }

    void Engine::setLiveTempo(const double bpm)
    {
        if(!m_liveMode || !std::isfinite(bpm) || bpm <= 0) return;
        const auto scalar = uint32_t(std::clamp(std::llround(bpm * 24.0), 1ll, 100000ll));
        m_liveTempoPending = {true, std::max(m_liveEditFrame, m_frame), scalar};
    }

    void Engine::liveTransportStart()
    {
        if(m_liveMode) m_liveStartPending = {true, std::max(m_liveEditFrame, m_frame)};
        controlStart(std::max(m_liveEditFrame, m_frame));
    }

    namespace
    {
        // The 24 kit parameters of a track as 0..127 knobs. 0..3 are the raw GND knobs (when they came
        // from knobs), 4..7 have no destination, 8..16 the published words, 17..20 the mixer, 21..23 the LFO.
        std::array<uint8_t, MdControlPass::totalWordCount> liveKnobs(const TrackParameters& p)
        {
            const auto knob = [](float v) { return uint8_t(std::clamp(int(std::lround(v)), 0, 127)); };
            const auto& md = p.mdTrack;
            std::array<uint8_t, MdControlPass::totalWordCount> k{};
            size_t machineWords = 0;   // the machine knobs this record has (the others have no word to move)
            if(p.machine == MachineType::MdGndSinCandidate)
            {
                if(p.mdGndSinCandidate.rawSource && p.mdGndSinCandidate.rawKnobsValid)
                    for(size_t i = 0; i < 4; ++i) { k[i] = p.mdGndSinCandidate.rawKnobs[i]; machineWords = 4; }
            }
            else if(p.machine == MachineType::MdSamplePlayerCandidate)
                for(size_t i = 0; i < 8; ++i) { k[i] = p.mdGndFamily.mdSample.knobs[i]; machineWords = 8; }
            else if(p.machine == MachineType::MdRamRecorderCandidate)
                for(size_t i = 0; i < 8; ++i) { k[i] = p.mdGndFamily.mdSample.recorderKnobs[i]; machineWords = 8; }
            else if(p.mdMachineKnobs.valid)
                for(size_t i = 0; i < 8; ++i) { k[i] = p.mdMachineKnobs.values[i]; machineWords = 8; }
            const std::array<uint8_t, 9> w{knob(md.amplitudeModDepth), knob(md.amplitudeModRate), knob(p.eqFrequency),
                knob(p.eqGain), knob(md.filterFrequency), knob(md.filterWidth), knob(md.filterResonance),
                knob(md.rateReduction), knob(md.drive)};
            for(size_t i = 0; i < w.size(); ++i) k[8 + i] = w[i];
            k[17] = knob(p.mdMixer.volume); k[18] = knob(p.mdMixer.pan);
            k[19] = knob(p.mdMixer.delaySend); k[20] = knob(p.mdMixer.reverbSend);
            k[21] = knob(p.mdLfo.speed); k[22] = knob(p.mdLfo.depth); k[23] = knob(p.mdLfo.mix);
            for(size_t e = 0; e < extraLfoCount; ++e)
            {
                const auto& x = p.mdExtraLfo[e];
                k[24 + 3 * e] = knob(x.speed); k[25 + 3 * e] = knob(x.depth); k[26 + 3 * e] = knob(x.mix);
            }
            if(p.layers.layered())   // Layers track (docs/MULTI.md): the macros move layer 1's machine knobs and chain words (its level and pan are the layer fields', see updateLayerLanes)
                for(size_t w = 0; w < 17; ++w)
                {
                    if(w < 8 && w >= machineWords) continue;
                    if(const int off = p.layers.macroOffset(0, w)) k[w] = uint8_t(std::clamp(int(k[w]) + off, 0, 127));
                }
            return k;
        }
    }

    // Activation: every stage of every word takes the track's current knobs at once, the block
    // processor starts from zero history (like a fresh legacy processor), then reads them.
    void Engine::initLiveTrack(const size_t track)
    {
        const auto knobs = liveKnobs(m_runtimeTracks[track]);
        const bool hadEdits = m_liveEditMask[track] != 0;
        m_liveEditMask[track] = 0;
        if(hadEdits) refreshLiveModulation();
        for(unsigned w = 0; w < MdControlPass::totalWordCount; ++w)
        {
            m_liveClock.forceRawParam(unsigned(track), w, uint16_t(knobs[w] * MdControlClock::knobScale));
            m_liveIntent[track][w] = knobs[w];
        }
        auto& block = m_analysisMdTrackBlock[track];
        reinit(block);
        wakeTrack(track);
        block.configure({0, 0, 64, 63, 0, 127, 0, 0, 0});
        block.enableGeneratedAm();
        m_liveWords[track].fill(0xffff);
        m_liveEqKey[track] = m_liveDriveKey[track] = -1;
        m_liveMixerWords[track] = {};
        m_liveRawValid[track] = false;
        syncLiveLfo(track, true);
        readLiveWords(track);
    }

    // A trig hands the words a knob edit had on the writer path back to the nominal path at the trig frame (FNA: like the lock path). The clock's own reload of all
    // 24 words follows at the service slot (docs/DSP-MD.md (MD trigger service: reload of all words, service lattice, note lead (review record))), where the writer words reach the same value.
    void Engine::serviceKnobEdits(const size_t track)
    {
        if(!m_liveMode || track >= m_trackCount || !m_liveEditMask[track]) return;
        const uint32_t words = m_liveEditMask[track];
        m_liveEditMask[track] = 0;
        refreshLiveModulation();
        // a word an LFO or a slide still moves stays as delivered: the voice that starts now latches it (a sample's END)
        const uint8_t machineBits = uint8_t(words & m_liveMachineMask[track] & ~m_liveModMask[track]);
        if(machineBits)
        {
            restoreLiveMachine(track, machineBits);
            m_liveMachineMask[track] = uint8_t(m_liveMachineMask[track] & ~machineBits);
        }
        if(trackConfigured(track) && !m_liveInEvent) updateMdMixer(track, false);
    }

    // Knob edits (between blocks) are queued for the control clock at the host horizon;
    // lock/restore events (inside a block) bypass the smoother at the event frame.
    void Engine::syncLiveWords(const size_t track)
    {
        const auto knobs = liveKnobs(m_runtimeTracks[track]);
        bool maskChanged = false;
        for(unsigned w = 0; w < MdControlPass::totalWordCount; ++w)
        {
            if(knobs[w] == m_liveIntent[track][w]) continue;
            m_liveIntent[track][w] = knobs[w];
            // A newer intent supersedes any queued edit of the same word.
            size_t kept = 0;
            for(size_t i = 0; i < m_liveEditCount; ++i)
                if(!(m_liveEdits[i].track == track && m_liveEdits[i].word == w)) m_liveEdits[kept++] = m_liveEdits[i];
            m_liveEditCount = kept;
            // The words the CPU writers deliver (machine 0..7, mixer 17..20): a knob edit opens the writer path (smoother, then the writer plane),
            // a lock or restore snaps the word (the trigger service) and closes it again.
            const bool writerWord = (w < 8 || (w >= 17 && w <= 20)) && !isMmMachine(m_runtimeTracks[track].machine);
            if(m_liveInEvent)
            {
                m_liveClock.triggerParam(m_frame, unsigned(track), w, knobs[w]);
                if(writerWord && ((m_liveEditMask[track] >> w) & 1u)) { m_liveEditMask[track] &= ~(uint32_t(1) << w); maskChanged = true; }
            }
            else
            {
                if(m_liveEditCount < m_liveEdits.size())
                    m_liveEdits[m_liveEditCount++] = {std::max(m_liveEditFrame, m_frame), uint8_t(track), uint8_t(w), knobs[w]};
                if(writerWord && !((m_liveEditMask[track] >> w) & 1u)) { m_liveEditMask[track] |= uint32_t(1) << w; maskChanged = true; }
            }
        }
        if(maskChanged) refreshLiveModulation();
    }

    // A UI fader edit (setTrackMixer: the narrow mixer path of the web, the Applier and the host) is not a hardware knob edit: it keeps the mixer words
    // 17..20 off the MD control smoother and off the writer path. The new words become the track's live intent and the control clock takes them at
    // once (forceRawParam), so the mixer ramps with the FNA smoothingFrames (5 ms) and a later broad edit finds nothing to re-apply (before TASKS 16 it
    // saw the stale intent and slid the old fader value back in through the writer path). A word an armed LFO or a slide holds keeps its writer path:
    // the edit reaches the clock as the base value, as a queued edit. A word an earlier knob edit had opened on the writer path is closed again.
    void Engine::syncLiveMixerUi(const size_t track)
    {
        if(!m_liveMode || track >= m_trackCount) return;
        const auto knobs = liveKnobs(m_runtimeTracks[track]);
        std::array<bool, 4> changed{};
        bool maskChanged = false;
        for(unsigned w = 17; w <= 20; ++w)
        {
            if(knobs[w] == m_liveIntent[track][w]) continue;
            changed[w - 17] = true;
            m_liveIntent[track][w] = knobs[w];
            size_t kept = 0;
            for(size_t i = 0; i < m_liveEditCount; ++i)
                if(!(m_liveEdits[i].track == track && m_liveEdits[i].word == w)) m_liveEdits[kept++] = m_liveEdits[i];
            m_liveEditCount = kept;
            if((m_liveEditMask[track] >> w) & 1u) { m_liveEditMask[track] &= ~(uint32_t(1) << w); maskChanged = true; }
        }
        if(maskChanged) refreshLiveModulation();   // a closed word gets the five millisecond ramp (updateMdMixer, no writer word left)
        for(unsigned w = 17; w <= 20; ++w)
        {
            if(!changed[w - 17]) continue;
            if(((m_liveModMask[track] >> w) & 1u) && m_liveEditCount < m_liveEdits.size())
                m_liveEdits[m_liveEditCount++] = {std::max(m_liveEditFrame, m_frame), uint8_t(track), uint8_t(w), knobs[w]};
            else
                m_liveClock.forceRawParam(unsigned(track), w, uint16_t(knobs[w] * MdControlClock::knobScale));
        }
    }

    // LFO configuration of a track: armed, on a routed track, and the discrete fields. Changes are
    // stamped like knob edits and applied at the first block start at or after the stamp.
    void Engine::syncLiveLfo(const size_t track, const bool immediate)
    {
        LiveLfoConfig config;
        const auto& l = m_runtimeTracks[track].mdLfo;
        if(m_liveBlockTrack[track])
        {
            config.enabled = l.enabled; config.destTrack = l.destTrack; config.destParam = l.destParam;
            config.shape1 = l.shape1; config.shape2 = l.shape2; config.mode = l.mode;
            config.destLayer = l.destLayer;
            // One slot model: an MM-chain track's extra slots are not MdControlPass slots (its Mod 4 runs in the Monomachine control, syncMmMod).
            if(!hasMmChain(m_runtimeTracks[track].machine))
                for(size_t e = 0; e < extraLfoCount; ++e)
                {
                    const auto& x = m_runtimeTracks[track].mdExtraLfo[e];
                    config.extra[e] = {x.primary(), x.destTrack, x.destParam, x.shape1, x.shape2, x.mode, x.sync, x.slew,
                                       x.type, x.shape, x.size, x.play, x.output, x.destLayer, x.rotation, x.invert, x.more, x.env, x.mseg, x.chaos};
                }
        }
        if(config == m_liveLfoIntent[track]) return;
        m_liveLfoIntent[track] = config;
        size_t kept = 0;
        for(size_t i = 0; i < m_liveLfoEditCount; ++i)
            if(m_liveLfoEdits[i].track != track) m_liveLfoEdits[kept++] = m_liveLfoEdits[i];
        m_liveLfoEditCount = kept;
        if(immediate) applyLiveLfoConfig(track, config);
        else if(m_liveLfoEditCount < m_liveLfoEdits.size())
            m_liveLfoEdits[m_liveLfoEditCount++] = {std::max(m_liveEditFrame, m_frame), uint8_t(track), config};
        else applyLiveLfoConfig(track, config);
    }

    void Engine::applyLiveLfoConfig(const size_t track, const LiveLfoConfig& config)
    {
        auto& lfo = m_liveClock.lfo(unsigned(track));
        lfo.setShape(0, config.shape1);
        lfo.setShape(1, config.shape2);
        lfo.setMode(config.mode);
        // A disabled LFO has no valid destination, so its overlay is inert.
        if(config.enabled) m_liveClock.setDestination(unsigned(track), 0, config.destTrack, config.destParam, config.destLayer);
        else m_liveClock.setDestination(unsigned(track), 0, 255, 255);
        for(unsigned e = 0; e < extraLfoCount; ++e)
        {
            const auto& c = config.extra[e];
            // The slot's type first (a changed type boots the new state); then the type's own fields. The oscillator
            // views (extraLfo) are only valid for the Lfo type: the slot state is a union.
            m_liveClock.setType(unsigned(track), 1 + e, c.type == uint8_t(ModType::Chaos) ? mod::Type::Chaos : c.type == uint8_t(ModType::Mseg) ? mod::Type::Mseg : c.type == uint8_t(ModType::Envelope) ? mod::Type::Envelope : c.type == uint8_t(ModType::Animator) ? mod::Type::Animator : mod::Type::Lfo);
            if(c.type == uint8_t(ModType::Mseg))
            {
                mod::Slot& s = m_liveClock.slot(unsigned(track), 1 + e);
                s.retrig = c.play; s.sync = c.sync;
                mod::mseg::apply(s.p.data(), c.mseg);
                mod::service(s);   // publish the level as it is (no pending trig: no restart)
            }
            else if(c.type == uint8_t(ModType::Chaos))
            {
                mod::Slot& s = m_liveClock.slot(unsigned(track), 1 + e);
                s.retrig = c.play;
                mod::chaos::apply(s.p.data(), c.chaos);
                mod::service(s);   // places the system and publishes the point as it is (no pending trig: no restart)
            }
            else if(c.type == uint8_t(ModType::Envelope))
            {
                mod::Slot& s = m_liveClock.slot(unsigned(track), 1 + e);
                s.retrig = c.play;
                mod::envelope::apply(s.p.data(), c.env);
                mod::service(s);   // publish the level as it is (no pending trig: no restart)
            }
            else if(c.type == uint8_t(ModType::Animator))
            {
                mod::Slot& s = m_liveClock.slot(unsigned(track), 1 + e);
                s.retrig = c.play; s.sync = c.sync;
                s.p[mod::animator::shape] = c.shape; s.p[mod::animator::size] = c.size; s.p[mod::animator::rotation] = c.rotation;
                mod::service(s);   // evaluate the new shape at the current phase (no pending trig: no restart)
            }
            else
            {
                auto& x = m_liveClock.extraLfo(unsigned(track), e);
                x.setShape(0, c.shape1);
                x.setShape(1, c.shape2);
                x.setMode(c.mode);
                x.setSync(c.sync);
                x.setSlew(c.slew);
            }
            m_liveClock.setDestinationOutput(unsigned(track), 1 + e, c.output);
            m_liveClock.setPrimaryInvert(unsigned(track), 1 + e, c.invert);
            // An extra at depth 0 (or without a target) is routed to none: no overlay, no service write, and the pass
            // advances only its phase. Its outputs were just evaluated at the current phase (mod::service above for the
            // Animator; the Lfo type ticks fully anyway), so a slot that becomes active continues where it would have been.
            if(c.active) m_liveClock.setDestination(unsigned(track), 1 + e, c.destTrack, c.destParam, c.destLayer);
            else m_liveClock.setDestination(unsigned(track), 1 + e, 255, 255);
            // M6: the further targets, each routed only while it is live (depth other than 0 and a destination).
            for(unsigned k = 0; k < modMoreTargetCount; ++k)
            {
                const auto& t = c.more[k];
                m_liveClock.setSlotTarget(unsigned(track), 1 + e, 1 + k,
                    t.live() ? mod::Target{t.destTrack, t.destParam, t.depth, t.output, t.destLayer} : mod::Target{});
            }
        }
        m_liveLfoApplied[track] = config;
        refreshLiveModulation();
    }

    // Trigger service runs while any LFO is armed; a kit word is "modulated" when an armed LFO targets it.
    void Engine::refreshLiveModulation()
    {
        const auto previous = m_liveModMask;
        m_liveModMask = m_liveSlideMask;   // a word that slides takes the writer path like a modulated one
        for(size_t t = 0; t < m_trackCount; ++t) m_liveModMask[t] |= m_liveEditMask[t];   // and so does a word a knob edit moved (until a lock)
        bool any = false;
        for(size_t i = 0; i < m_trackCount; ++i)
        {
            const auto& c = m_liveLfoApplied[i];
            // The destination track is group-local (0..15 inside the owner's group of 16, MdControlPass).
            const auto mark = [&](const uint8_t track, const uint8_t param, const uint8_t layer)
            {
                if(layer != 0) return;   // a Layers track's layer word is played on the layer's own lane (updateLayerLanes), not on the owner's bank
                const size_t destTrack = (i / trackGroupSize) * trackGroupSize + track;
                if(track < trackGroupSize && destTrack < m_trackCount && param < MdControlPass::wordCount)
                    m_liveModMask[destTrack] |= uint32_t(1) << param;
            };
            if(c.enabled) { any = true; mark(c.destTrack, c.destParam, c.destLayer); }
            for(const auto& x : c.extra)
            {
                if(x.active) { any = true; mark(x.destTrack, x.destParam, x.destLayer); }
                for(const auto& t : x.more) if(t.live()) { any = true; mark(t.destTrack, t.destParam, t.destLayer); }
            }
        }
        (void)any;
        m_liveClock.setServiceEnabled(true);   // the original services every trig (reloads all 24 words of the track), LFO or not (docs/DSP-MD.md (MD trigger service: reload of all words, service lattice, note lead (review record)))
        constexpr uint32_t mixerBits = 0xfu << 17;
        for(size_t t = 0; t < m_trackCount; ++t)
            if((previous[t] ^ m_liveModMask[t]) & mixerBits)
            {
                m_liveMixerWords[t] = {};
                if(trackConfigured(t) && !m_liveInEvent) updateMdMixer(t, false);
            }
    }

    // ---- Machinedrum sequencer: slide, kit load (docs/SEQUENCER.md (Machinedrum sequencer in the live engine)) ----

    void Engine::cancelSlides(const size_t track)
    {
        if(track >= m_trackCount) return;
        for(unsigned word = 0; word < MdControlPass::totalWordCount; ++word)
        {
            auto& slide = m_slides[track][word];
            slide.active = false;
            if(!slide.moved) continue;
            // The word stands where the slide left it, cut off when the sequencer stopped: a trig has the kit's value or its lock's again.
            slide.moved = false;
            m_liveClock.triggerParam(std::max(m_frame, m_liveClock.now()), unsigned(track), word, m_liveIntent[track][word]);
        }
    }

    // A slide starts after the trig service installed the locks: s is the lock value, e the next trig's lock value or, without
    // one, the kit value of the word read now. From then on every sequencer tick moves the word's target by one step of
    // inc = trunc((e - s) * 128 / N) in 1/128 knob units, for N ticks (the first tick strictly after `frame` is tick 1).
    void Engine::startSlide(const size_t track, const LockParameter parameter, const float start, const float end,
                            const uint32_t ticks, const uint64_t frame)
    {
        const int word = mdKitParameter(parameter);
        if(word < 0 || track >= m_trackCount || !m_liveBlockTrack[track] || ticks == 0 || !std::isfinite(start)) return;
        const auto knob = [](const float v) { return int32_t(std::clamp(int(std::lround(v)), 0, 127)); };
        const int32_t s = knob(start);
        const int32_t e = end >= 0.0f ? knob(end) : int32_t(liveKnobs(m_tracks[track])[size_t(word)]);
        auto& slide = m_slides[track][size_t(word)];
        slide = {true, slide.moved, uint16_t(ticks), 0, s, int32_t((int64_t(e - s) * 128) / int64_t(ticks)), frame};
        if(word < int(MdControlPass::wordCount) && !((m_liveSlideMask[track] >> word) & 1u))
        {
            m_liveSlideMask[track] |= uint32_t(1) << word;
            refreshLiveModulation();
        }
    }

    void Engine::tickSlides(const uint64_t frame)
    {
        for(size_t track = 0; track < m_trackCount; ++track)
            for(unsigned word = 0; word < MdControlPass::totalWordCount; ++word)
            {
                auto& slide = m_slides[track][word];
                if(!slide.active || frame <= slide.from) continue;
                ++slide.count;
                slide.moved = true;
                const int32_t value = (slide.start * 128 + int32_t(slide.count) * slide.increment) >> 7;
                m_liveClock.setKnobParam(std::max(m_frame, m_liveClock.now()), unsigned(track), word, unsigned(std::clamp(value, 0, 127)));
                if(slide.count >= slide.ticks) slide.active = false;   // the word then holds
            }
    }

    // Linked kit load one tick before a pattern: every modulator slot returns to its boot state (phase 0, same routing as configured).
    void Engine::liveKitLoad()
    {
        for(size_t track = 0; track < m_trackCount; ++track)
        {
            for(unsigned i = 0; i < MdControlPass::slotCount; ++i) mod::reset(m_liveClock.slot(unsigned(track), i));
            applyLiveLfoConfig(track, m_liveLfoApplied[track]);
        }
    }

    // ---- Modulation targets of the free nodes (C4, fnaNodeMod.h) ----

    void Engine::nodeKindSet(const size_t track, const size_t slot, const uint16_t kind)
    {
        if(track >= m_trackCount || slot >= nodemod::slotCount) return;
        m_nodeOwned[track] &= ~(uint64_t(0xff) << (slot * nodemod::paramsPerSlot));
        m_nodeLocked[track] &= ~(uint64_t(0xff) << (slot * nodemod::paramsPerSlot));   // 11d: a lock belongs to the kind it was set on
        for(unsigned k = 0; k < nodemod::paramsPerSlot; ++k)
        {
            const unsigned w = nodemod::wordOf(unsigned(slot), k);
            const auto* row = nodemod::knobRow(kind, k);
            m_nodeBase[track][w] = row != nullptr ? float(mix::kinds::real(row->law, row->def)) : 0.0f;
            m_liveClock.setNodeWord(unsigned(track), w, row != nullptr ? unsigned(row->def) * 128u : 0u);
        }
    }

    void Engine::nodeParamSet(const size_t track, const size_t slot, const uint16_t id, const float value)
    {
        if(track >= m_trackCount || slot >= nodemod::slotCount) return;
        const uint16_t kind = m_mixGraph.trackInsertKind(track, slot);
        const int k = nodemod::knobOfId(kind, id);
        if(k < 0) return;
        const unsigned w = nodemod::wordOf(unsigned(slot), unsigned(k));
        const auto* row = nodemod::knobRow(kind, unsigned(k));
        m_nodeBase[track][w] = value;
        if(((m_nodeLocked[track] >> w) & 1u) != 0 || m_nodeMacro[track][0][w] != 0) { nodePush(track, w); return; }   // 11d: the trig's lock and the macros stay on the processor
        m_liveClock.setNodeWord(unsigned(track), w, unsigned(std::lround(nodemod::gridOf(row->law, value) * nodemod::gridScale)));
    }

    // ---- Node-knob locks and the layer lanes' node knobs (docs/MODULAR-CHAIN.md 11d) ----
    // A lock of node word w holds the knob at its grid value for the trig being played: the processor gets the locked value, a modulation target moves around it
    // (the control pass's base word is the locked one), and the next trig (ResetTrackParameters) puts the project's value back. Control side, no allocation.

    float Engine::nodeBaseEff(const size_t track, const unsigned w) const
    {
        const bool locked = ((m_nodeLocked[track] >> w) & 1u) != 0;
        const int off = m_nodeMacro[track][0][w];
        if(!locked && off == 0) return m_nodeBase[track][w];
        const auto* row = nodemod::knobRow(m_mixGraph.trackInsertKind(track, w / nodemod::paramsPerSlot), w % nodemod::paramsPerSlot);
        if(row == nullptr) return m_nodeBase[track][w];
        const double g = locked ? double(m_nodeLockGrid[track][w]) : nodemod::gridOf(row->law, m_nodeBase[track][w]);
        return float(mix::kinds::real(row->law, std::clamp(std::round(g) + off, 0.0, 127.0)));   // a lock replaces the knob, the macros move it (11d)
    }

    void Engine::nodePush(const size_t track, const unsigned w)
    {
        const unsigned slot = w / nodemod::paramsPerSlot;
        const auto* row = nodemod::knobRow(m_mixGraph.trackInsertKind(track, slot), w % nodemod::paramsPerSlot);
        if(row == nullptr) return;
        const float v = nodeBaseEff(track, w);
        m_liveClock.setNodeWord(unsigned(track), w, unsigned(std::lround(nodemod::gridOf(row->law, v) * nodemod::gridScale)));
        if(((m_nodeOwned[track] >> w) & 1u) == 0) m_mixGraph.setTrackInsertParam(track, slot, row->id, v);   // a modulated knob: the pass plays around the new base
    }

    void Engine::nodeLock(const size_t track, const unsigned w, const float grid)
    {
        if(track >= m_trackCount || w >= nodemod::wordCount || !std::isfinite(grid)) return;
        if(nodemod::knobRow(m_mixGraph.trackInsertKind(track, w / nodemod::paramsPerSlot), w % nodemod::paramsPerSlot) == nullptr) return;   // no knob there: inert
        m_nodeLockGrid[track][w] = std::clamp(std::round(grid), 0.0f, 127.0f);
        m_nodeLocked[track] |= uint64_t(1) << w;
        nodePush(track, w);
    }

    void Engine::nodeUnlockAll(const size_t track)
    {
        uint64_t bits = m_nodeLocked[track];
        m_nodeLocked[track] = 0;
        while(bits != 0) { const unsigned w = unsigned(fna::lowestBit64(bits)); bits &= bits - 1; nodePush(track, w); }
        laneNodeUnlockAll(track);
    }

    void Engine::laneNodeKindSet(const size_t track, const size_t layer, const size_t slot, const uint16_t kind)
    {
        if(track >= m_trackCount || layer < 1 || layer >= maxLayers || slot >= nodemod::slotCount) return;
        m_laneNodeLocked[track][layer - 1] &= ~(uint64_t(0xff) << (slot * nodemod::paramsPerSlot));
        for(unsigned k = 0; k < nodemod::paramsPerSlot; ++k)
        {
            const auto* row = nodemod::knobRow(kind, k);
            m_laneNodeBase[track][layer - 1][nodemod::wordOf(unsigned(slot), k)] = row != nullptr ? float(mix::kinds::real(row->law, row->def)) : 0.0f;
        }
    }

    void Engine::laneNodeParamSet(const size_t track, const size_t layer, const size_t slot, const uint16_t id, const float value)
    {
        if(track >= m_trackCount || layer < 1 || layer >= maxLayers || slot >= nodemod::slotCount) return;
        const uint16_t kind = m_mixGraph.trackInsertKind(m_mixGraph.laneIndex(track, layer), slot);
        const int k = nodemod::knobOfId(kind, id);
        if(k < 0) return;
        const unsigned w = nodemod::wordOf(unsigned(slot), unsigned(k));
        m_laneNodeBase[track][layer - 1][w] = value;
        if(((m_laneNodeLocked[track][layer - 1] >> w) & 1u) != 0 || m_nodeMacro[track][layer][w] != 0) laneNodePush(track, layer, w);   // the trig's lock and the macros stay on the processor
    }

    void Engine::laneNodeLock(const size_t track, const size_t layer, const unsigned w, const float grid)
    {
        if(track >= m_trackCount || layer < 1 || layer >= maxLayers || w >= nodemod::wordCount || !std::isfinite(grid)) return;
        const unsigned slot = w / nodemod::paramsPerSlot;
        const auto* row = nodemod::knobRow(m_mixGraph.trackInsertKind(m_mixGraph.laneIndex(track, layer), slot), w % nodemod::paramsPerSlot);
        if(row == nullptr) return;
        m_laneNodeLocked[track][layer - 1] |= uint64_t(1) << w;
        m_laneNodeLockGrid[track][layer - 1][w] = std::clamp(std::round(grid), 0.0f, 127.0f);
        laneNodePush(track, layer, w);
    }

    // The value a layer lane's node knob plays: the project's, or the trig's lock, moved by the macros.
    void Engine::laneNodePush(const size_t track, const size_t layer, const unsigned w)
    {
        const unsigned slot = w / nodemod::paramsPerSlot;
        const auto* row = nodemod::knobRow(m_mixGraph.trackInsertKind(m_mixGraph.laneIndex(track, layer), slot), w % nodemod::paramsPerSlot);
        if(row == nullptr) return;
        const bool locked = ((m_laneNodeLocked[track][layer - 1] >> w) & 1u) != 0;
        const int off = m_nodeMacro[track][layer][w];
        const float base = m_laneNodeBase[track][layer - 1][w];
        const float v = !locked && off == 0 ? base
            : float(mix::kinds::real(row->law, std::clamp(std::round(locked ? double(m_laneNodeLockGrid[track][layer - 1][w]) : nodemod::gridOf(row->law, base)) + off, 0.0, 127.0)));
        m_mixGraph.setLaneInsertParam(track, layer, slot, row->id, v);
    }

    // Once a block: what the Layers macros add to the node knobs (19 + node word, per layer). A track with no macro on a node knob costs one flag test; a change
    // pushes only the knobs whose offset moved.
    void Engine::nodeMacroBlock()
    {
        for(size_t t = 0; t < m_trackCount; ++t)
        {
            const auto& layers = m_tracks[t].layers;
            bool maps = false;
            if(layers.layered())
                for(const auto& m : layers.macros) for(size_t k = 0; k < m.count && k < maxMacroMaps; ++k) maps = maps || m.maps[k].word >= macroNodeWord;
            if(!maps && m_nodeMacroAny[t] == 0) continue;
            std::array<std::array<int16_t, nodemod::wordCount>, maxLayers> off{};
            if(maps)
                for(size_t m = 0; m < macroCount; ++m)
                {
                    const auto& macro = layers.macros[m];
                    const int v = m == morphMacro ? int(layers.morph) : int(macro.value);
                    if(v == 0) continue;
                    for(size_t k = 0; k < macro.count && k < maxMacroMaps; ++k)
                    {
                        const auto& map = macro.maps[k];
                        if(map.word < macroNodeWord || map.word >= macroWordCount || map.layer >= maxLayers) continue;
                        auto& o = off[map.layer][map.word - macroNodeWord];
                        o = int16_t(std::clamp(int(o) + (int(map.depth) * v + (map.depth >= 0 ? 63 : -63)) / 127, -127, 127));
                    }
                }
            bool any = false;
            for(size_t l = 0; l < maxLayers; ++l)
                for(unsigned w = 0; w < nodemod::wordCount; ++w)
                {
                    any = any || off[l][w] != 0;
                    if(off[l][w] == m_nodeMacro[t][l][w]) continue;
                    m_nodeMacro[t][l][w] = off[l][w];
                    if(l == 0) nodePush(t, w); else laneNodePush(t, l, w);
                }
            m_nodeMacroAny[t] = uint8_t(any);
        }
    }

    void Engine::laneNodeUnlockAll(const size_t track)
    {
        for(size_t l = 1; l < maxLayers; ++l)
        {
            uint64_t bits = m_laneNodeLocked[track][l - 1];
            m_laneNodeLocked[track][l - 1] = 0;
            while(bits != 0)
            {
                const unsigned w = unsigned(fna::lowestBit64(bits)); bits &= bits - 1;
                laneNodePush(track, l, w);
            }
        }
    }

    uint32_t Engine::modPhaseWord(const size_t track, const unsigned k) const
    {
        if(track >= m_trackCount || k > 2 || !m_liveMode) return 0;
        const mod::Slot* slot = nullptr;
        if(isMmMachine(m_runtimeTracks[track].machine))
        {
            if(m_voices[track].holdsMm()) slot = &m_voices[track].mdMm().control().modSlot(k);
        }
        else slot = &m_liveClock.slot(unsigned(track), 1 + k);
        if(slot == nullptr || slot->type != mod::Type::Mseg || slot->s.seg.stage != mod::mseg::Running) return 0;
        const uint32_t end = slot->s.seg.end;   // cached by begin() / advance(): no timeline is built per snapshot
        if(end == 0) return 0x10000u;
        const uint32_t pos = slot->s.seg.pos < end ? slot->s.seg.pos : end;
        return 0x10000u | uint32_t((uint64_t(pos) * 65535u) / end);
    }

    Engine::ChaosView Engine::chaosView() const
    {
        ChaosView v;
        if(!m_liveMode) return v;
        const auto take = [&v](const mod::Slot& slot)
        {
            if(slot.type != mod::Type::Chaos || slot.s.chaos.sys < 0) return false;
            bool routed = false;
            for(const auto& t : slot.targets) routed = routed || t.valid();
            if(!routed) return false;
            const auto& st = slot.s.chaos;
            v.on = true; v.system = st.sys; mod::chaos::position(st, v.xyz);
            v.speed = st.rateKnob < 0 ? 0.0 : double(st.rateKnob) / 127.0;
            for(int i = 0; i < 3; ++i) v.params[i] = st.c[i];
            return true;
        };
        for(size_t t = 0; t < m_trackCount; ++t)
        {
            if(isMmMachine(m_runtimeTracks[t].machine))
            {
                if(m_voices[t].holdsMm())
                    for(size_t k = 0; k < MmTrackControl::modSlots; ++k)
                        if(take(m_voices[t].mdMm().control().modSlot(k))) return v;
            }
            else
                for(unsigned k = 0; k < 3; ++k)
                    if(take(m_liveClock.slot(unsigned(t), 1 + k))) return v;
        }
        return v;
    }

    Engine::CircuitView Engine::circuitView() const
    {
        CircuitView v;
        if(!m_liveMode) return v;
        for(size_t t = 0; t < m_trackCount; ++t)
        {
            if(!isCircuitMachine(m_runtimeTracks[t].machine)) continue;
            const auto plan = CircuitCandidate::decode(m_runtimeTracks[t].mdGndFamily.circuit, m_voices[t].pitchRatio, m_sampleRate);
            v.on = true; v.board = plan.board; v.exc = plan.exc; v.note = CircuitCandidate::noteOf(plan); v.row = plan.row;
            if(m_voices[t].holds(MachineType::MdCircuitCandidate) && m_voices[t].mdCircuit().prepared() && plan.netlist) { v.misses = m_voices[t].mdCircuit().librarySolver().misses(); v.resets = m_voices[t].mdCircuit().librarySolver().resets(); }
            if(m_voices[t].holds(MachineType::MdCircuitCandidate) && m_voices[t].mdCircuit().prepared() && m_voices[t].mdCircuit().sounding()) v.nodes = m_voices[t].mdCircuit().trace().data();
            return v;
        }
        return v;
    }

    void Engine::applyNodeModulation()
    {
        const auto& pass = m_liveClock.pass();
        for(size_t t = 0; t < m_trackCount; ++t)
        {
            // an MM-chain track's Mod 4 lives in its Monomachine control (fnaMmControl.h); every other track's slots in the pass
            const MmTrackControl* mmc = isMmMachine(m_runtimeTracks[t].machine) && m_voices[t].holdsMm() ? &m_voices[t].mdMm().control() : nullptr;
            const uint64_t mask = mmc != nullptr ? mmc->nodeMask() : pass.nodeMask(unsigned(t));
            uint64_t both = mask | m_nodeOwned[t];
            if(both == 0 || m_chainDip[t].phase == 1) continue;   // nothing to play; or a kind edit waits for the bottom of the dip
            while(both != 0)
            {
                const unsigned w = unsigned(fna::lowestBit64(both));
                const uint64_t bit = uint64_t(1) << w;
                both &= both - 1;
                const unsigned slot = w / nodemod::paramsPerSlot;
                const auto* row = nodemod::knobRow(m_mixGraph.trackInsertKind(t, slot), w % nodemod::paramsPerSlot);
                if(row == nullptr) { m_nodeOwned[t] &= ~bit; continue; }
                if((mask & bit) != 0)
                {
                    uint16_t eff;
                    if(mmc != nullptr) eff = uint16_t(std::clamp<int32_t>(int32_t(std::lround(nodemod::gridOf(row->law, nodeBaseEff(t, w)) * nodemod::gridScale)) + mmc->nodeDelta(w), 0, MdLfo::wordMax));
                    else eff = pass.nodeEffective(unsigned(t), w);
                    if((m_nodeOwned[t] & bit) != 0 && eff == m_nodeLast[t][w]) continue;
                    m_mixGraph.setTrackInsertParam(t, slot, row->id, float(nodemod::realOf(row->law, double(eff) / nodemod::gridScale)));
                    m_nodeLast[t][w] = eff;
                    m_nodeOwned[t] |= bit;
                }
                else
                {
                    m_mixGraph.setTrackInsertParam(t, slot, row->id, nodeBaseEff(t, w));   // the target is gone: the project's value again (or the trig's lock)
                    m_nodeOwned[t] &= ~bit;
                }
            }
        }
    }

    void Engine::applyLiveEdits(const uint64_t blockStart)
    {
        controlStartDue(blockStart);
        size_t kept = 0;
        for(size_t i = 0; i < m_liveEditCount; ++i)
        {
            const auto edit = m_liveEdits[i];
            if(edit.frame <= blockStart)
            {
                m_liveClock.setKnobParam(std::max(edit.frame, m_liveClock.now()), edit.track, edit.word, edit.knob);
                wakeTrack(edit.track);   // rest below hearing: a knob edit wakes a resting track (it rests again after a quiet second)
            }
            else m_liveEdits[kept++] = edit;
        }
        m_liveEditCount = kept;
        kept = 0;
        for(size_t i = 0; i < m_liveLfoEditCount; ++i)
        {
            const auto edit = m_liveLfoEdits[i];
            if(edit.frame <= blockStart)
            {
                m_liveClock.advanceTo(std::max(edit.frame, m_liveClock.now()));
                applyLiveLfoConfig(edit.track, edit.config);
                wakeTrack(edit.track);
            }
            else m_liveLfoEdits[kept++] = edit;
        }
        m_liveLfoEditCount = kept;
        if(m_liveTempoPending.valid && m_liveTempoPending.frame <= blockStart)
        {
            m_liveClock.advanceTo(std::max(m_liveTempoPending.frame, m_liveClock.now()));
            m_liveTempoScalar = m_liveTempoPending.scalar;
            m_liveClock.setTempoScalar(m_liveTempoScalar);
            refreshE12TempoControls();
            m_liveTempoPending.valid = false;
        }
        if(m_liveStartPending.valid && m_liveStartPending.frame <= blockStart)
        {
            m_liveClock.advanceTo(std::max(m_liveStartPending.frame, m_liveClock.now()));
            m_liveClock.requestExtraPass();
            m_liveStartPending.valid = false;
        }
        applyPerfWrites();
    }

    // ---- Performance scenes and macros (docs/MIXER.md (Performance: scenes + crossfader, macros, beat repeat)) ----

    float Engine::perfBase(const perf::Kind kind, const size_t track, const size_t id) const
    {
        if(track >= m_trackCount) return 0.0f;
        if(kind == perf::Kind::Word) return id < MdControlPass::totalWordCount ? float(liveKnobs(m_tracks[track])[id]) : 0.0f;
        if(kind == perf::Kind::MmPage)
        {
            if(!isMmMachine(m_tracks[track].machine) || !perf::mmPageMorphable(id)) return 0.0f;
            const auto& mm = m_tracks[track].mdGndFamily.mm;
            if(id < 24) return float(mm.page[id]);
            const auto& l = mm.lfo[(id - 24) / 8];
            return float((id - 24) % 8 == 5 ? l.speed : (id - 24) % 8 == 6 ? l.interlace : l.depth);
        }
        if(kind == perf::Kind::TrackFx)
        {
            const auto& f = m_tracks[track].fx;
            if(id >= size_t(LockParameter::PunchAttack) && id <= size_t(LockParameter::PunchMix)) return f.insert[id - size_t(LockParameter::PunchAttack)];
            if(id == size_t(LockParameter::AuxSend)) return f.auxSend;
        }
        return 0.0f;
    }

    void Engine::perfApply(const perf::Write* writes, const size_t count)
    {
        m_perfWriteCount = 0;
        for(size_t i = 0; i < count && m_perfWriteCount < m_perfWrites.size(); ++i)
            if(writes[i].kind == perf::Kind::Word || writes[i].kind == perf::Kind::TrackFx || writes[i].kind == perf::Kind::MmPage) m_perfWrites[m_perfWriteCount++] = writes[i];
    }

    // At the block start, after the host's queued edits: a word is only set when its target is not already the performance value
    // (the control clock then smooths it like any other knob move); an fx knob is written into the runtime record the block reads.
    void Engine::applyPerfWrites()
    {
        for(size_t i = 0; i < m_perfWriteCount; ++i)
        {
            const auto& w = m_perfWrites[i];
            const size_t track = w.track;
            if(track >= m_trackCount) continue;
            const float value = std::round(std::clamp(w.value, 0.0f, 127.0f));
            if(w.kind == perf::Kind::Word)
            {
                if(!m_liveBlockTrack[track] || w.id >= MdControlPass::totalWordCount) continue;
                const unsigned knob = unsigned(value);
                if(m_liveClock.targetParam(unsigned(track), w.id) != uint16_t(knob * MdControlClock::knobScale))
                    m_liveClock.setKnobParam(std::max(m_frame, m_liveClock.now()), unsigned(track), w.id, knob);
                // A mixer word (17..20) only reaches the mixer through the writer path, which a slide or an LFO opens: a performance write opens it
                // the same way, once, the first time the word is written (nothing assigned never gets here, so the render stays bit for bit).
                if(w.id < MdControlPass::wordCount && !((m_liveSlideMask[track] >> w.id) & 1u))
                {
                    m_liveSlideMask[track] |= uint32_t(1) << w.id;
                    refreshLiveModulation();
                }
            }
            else if(w.kind == perf::Kind::MmPage)
            {   // the page word of the sounding voice: the renderer reads the smoothed copy, whose control smooths the knob itself (no lock-style jump)
                if(!isMmMachine(m_runtimeTracks[track].machine) || !perf::mmPageMorphable(w.id)) continue;
                const uint8_t v = uint8_t(value);
                const auto field = [&](TrackParameters& t) -> uint8_t&
                {
                    auto& mm = t.mdGndFamily.mm;
                    if(w.id < 24) return mm.page[w.id];
                    auto& l = mm.lfo[(w.id - 24) / 8];
                    const size_t f = (w.id - 24) % 8;
                    return f == 5 ? l.speed : f == 6 ? l.interlace : l.depth;
                };
                uint8_t& live = field(m_runtimeTracks[track]);
                if(live != v)
                {
                    live = v; field(m_smoothedTracks[track]) = v; field(m_transitionTargets[track]) = v;
                    reapplyLiveMachine(track);
                }
            }
            else
            {
                auto& f = m_runtimeTracks[track].fx;
                if(w.id >= size_t(LockParameter::PunchAttack) && w.id <= size_t(LockParameter::PunchMix)) f.insert[w.id - size_t(LockParameter::PunchAttack)] = value;
                else if(w.id == size_t(LockParameter::AuxSend)) f.auxSend = value;
            }
        }
        m_perfWriteCount = 0;
    }

    // The mixer words (17..20) with the writer words in place of the nominal ones where an armed LFO
    // targets them (docs/DSP-MD.md (MD per-track LFO (candidate; wired into the live recovered mode)): recovered mixer writer, one pass behind, 44 frames delivery).
    std::array<uint32_t, 4> Engine::liveMixerModWords(const size_t track) const
    {
        const auto& p = m_runtimeTracks[track].mdMixer;
        const std::array<double, 4> knobs{p.volume, p.pan, p.delaySend, p.reverbSend};
        std::array<uint32_t, 4> words{};
        for(unsigned i = 0; i < 4; ++i)
            words[i] = ((m_liveModMask[track] >> (17 + i)) & 1u) ? uint32_t(msegRamped(track, 17 + i, uint16_t(m_liveClock.writerParam(unsigned(track), 17 + i))))
                                                                : uint32_t(knobs[i]) * 128u;
        return words;
    }

    bool Engine::liveMixerControls(const size_t track, MixerCandidate::Controls& out, bool& inverted) const
    {
        if(!m_liveMode || !m_liveBlockTrack[track] || !((m_liveModMask[track] >> 17) & 0xfu)) return true;
        const auto w = liveMixerModWords(track);
        const auto& p = m_runtimeTracks[track].mdMixer;
        if(m_mdAccent[track] != 0)
            return MixerCandidate::controlsFromAccentWords(w[0], uint32_t(p.level) * 128u, w[1], w[2], w[3], m_mdAccent[track], out, inverted);
        inverted = false;
        return MixerCandidate::controlsFromWords(w[0], uint32_t(p.level) * 128u, w[1], w[2], w[3], levelVelocity(m_voices[track]), out);
    }

    // Block start for a track with an LFO on a mixer word: when the delivered writer words changed,
    // replay the controls at the block's first mixer frame with an FNA one-block ramp.
    void Engine::liveMixerFromWriter(const size_t track)
    {
        if(!m_liveBlockTrack[track] || !trackConfigured(track) || !((m_liveModMask[track] >> 17) & 0xfu)) return;
        const auto w = liveMixerModWords(track);
        const std::array<uint16_t, 4> key{uint16_t(w[0]), uint16_t(w[1]), uint16_t(w[2]), uint16_t(w[3])};
        if(key == m_liveMixerWords[track]) return;
        MixerCandidate::Controls controls;
        bool inverted = false;
        const auto& p = m_runtimeTracks[track].mdMixer;
        const bool ok = m_mdAccent[track] != 0
            ? MixerCandidate::controlsFromAccentWords(w[0], uint32_t(p.level) * 128u, w[1], w[2], w[3], m_mdAccent[track], controls, inverted)
            : MixerCandidate::controlsFromWords(w[0], uint32_t(p.level) * 128u, w[1], w[2], w[3], levelVelocity(m_voices[track]), controls);
        if(!ok || m_liveMixerCount >= m_liveMixer.size()) return;
        m_liveMixerWords[track] = key;
        m_liveMixer[m_liveMixerCount++] = {0, uint8_t(track), p.generatedWavePan, controls, 0u, inverted};   // a step, as the original's mixer holds its words per block
    }

    // Block start, before the words are read: the MSEG word ramps (see MsegRamp in fnaEngine.h). The mask is rebuilt from the slots (a type test per extra
    // slot, the targets only for an MSEG); each ramped word takes its raw value (published chain word or delivered mixer word) and steps its ramp once.
    void Engine::msegRampBlock()
    {
        const auto& pass = m_liveClock.pass();
        bool any = false;
        for(size_t t = 0; t < m_trackCount; ++t) { any = any || m_msegMask[t] != 0 || m_msegRamp[t].on != 0; m_msegMask[t] = 0; }
        for(size_t owner = 0; owner < m_trackCount; ++owner)
        {
            if(!m_liveBlockTrack[owner] || hasMmChain(m_runtimeTracks[owner].machine)) continue;
            for(unsigned i = 1; i < MdControlPass::slotCount; ++i)
            {
                const mod::Slot& slot = pass.slot(unsigned(owner), i);
                if(slot.type != mod::Type::Mseg) continue;
                for(unsigned k = 0; k < mod::targetCount; ++k)
                {
                    const mod::Target& d = slot.targets[k];
                    if(d.layer != 0 || (k != 0 && d.depth == 0) || d.track >= MdControlPass::trackCount || d.param < msegRampFirst || d.param >= msegRampFirst + msegRampWords) continue;
                    const size_t dest = (owner / MdControlPass::trackCount) * MdControlPass::trackCount + d.track;
                    if(dest < m_trackCount) { m_msegMask[dest] = uint16_t(m_msegMask[dest] | (1u << (d.param - msegRampFirst))); any = true; }
                }
            }
        }
        if(!any) return;
        for(size_t t = 0; t < m_trackCount; ++t)
        {
            auto& r = m_msegRamp[t];
            const uint16_t mask = m_liveBlockTrack[t] ? m_msegMask[t] : uint16_t(0);
            if(mask == 0 && r.on == 0) continue;
            const uint64_t service = m_liveClock.lastService(unsigned(t));
            bool jump = false;
            for(unsigned i = 0; i < msegRampWords; ++i)
            {
                if(!((mask >> i) & 1u)) continue;
                const unsigned param = msegRampFirst + i;
                const uint16_t raw = param < MdControlClock::firstWordParam + MdControlClock::wordCount ? m_liveClock.publishedParam(unsigned(t), param)
                                                                                                        : uint16_t(m_liveClock.writerParam(unsigned(t), param));
                if(!((r.on >> i) & 1u)) { r.cur[i] = r.from[i] = raw; r.to[i] = raw; r.step[i] = msegRampBlocks; continue; }   // newly ramped: starts where it is
                if(raw != r.to[i])
                {
                    if(service > r.service) { r.cur[i] = r.from[i] = raw; r.to[i] = raw; r.step[i] = msegRampBlocks; jump = true; continue; }   // a trig restarts: the word jumps
                    r.from[i] = r.cur[i]; r.to[i] = raw; r.step[i] = 0;
                }
                if(r.step[i] < msegRampBlocks)
                {
                    ++r.step[i];
                    r.cur[i] = r.from[i] + (int32_t(r.to[i]) - r.from[i]) * int32_t(r.step[i]) / int32_t(msegRampBlocks);
                }
            }
            // A trig service is taken as a jump by the first word change it brings, or let go once its publication has surely landed (6 blocks).
            if(jump || (service > r.service && m_frame >= service + 6 * liveBlock)) r.service = service;
            r.on = mask;
        }
    }

    // Block start: read the published words and refresh the stages whose input changed.
    void Engine::readLiveWords(const size_t track)
    {
        std::array<uint16_t, 9> words{};
        for(unsigned w = 0; w < 9; ++w) words[w] = msegRamped(track, MdControlClock::firstWordParam + w, m_liveClock.publishedParam(unsigned(track), MdControlClock::firstWordParam + w));
        m_liveBlockWords[track] = words;
        auto& block = m_analysisMdTrackBlock[track];
        auto& applied = m_liveWords[track];
        bool stages = false;
        for(const unsigned w : {0u, 1u, 4u, 5u, 6u, 7u}) stages = stages || words[w] != applied[w];
        if(stages && block.configureWords(words, m_tableSource))
        {
            for(const unsigned w : {0u, 1u, 4u, 5u, 6u, 7u}) applied[w] = words[w];
        }
        const int32_t eqKey = int32_t(words[2] / 8u) * 128 + int32_t(words[3] / 128u);
        if(eqKey != m_liveEqKey[track])
        {
            TrackEqAudioCandidate::Coefficients coefficients;
            if(eqCoefficientsFromIndices(int(words[2] / 8u), int(words[3] / 128u), coefficients) &&
               block.configureRawEq(coefficients)) { m_liveEqKey[track] = eqKey; }
        }
        const int32_t driveKey = int32_t(words[8] / 64u);
        if(driveKey != m_liveDriveKey[track])
        {
            TrackDriveAudioCandidate::Plan plan;
            if(driveFromBucket(driveKey, plan) && block.configureRawDrive(plan)) { m_liveDriveKey[track] = driveKey; }
        }
        // Machine parameters 0..7 (recovered machine writer): only the modulated ones come from the writer words; the others stay at
        // their nominal knobs.
        const auto& source = m_runtimeTracks[track];
        const uint32_t machineMask = m_liveModMask[track] & 0xffu;
        if(source.machine == MachineType::MdGndSinCandidate)
        {
            // GND-SIN (analytic candidates, 847/847): the raw override of the source voice.
            m_liveRawValid[track] = false;
            if(machineMask && source.mdGndSinCandidate.rawSource &&
               source.mdGndSinCandidate.rawKnobsValid && m_liveClock.machineWriterLive(unsigned(track)))
            {
                GndControlCandidate::EffectiveWords effective{};
                for(unsigned i = 0; i < 4; ++i)
                    effective[i] = ((machineMask >> i) & 1u)
                        ? std::min<uint32_t>(m_liveClock.writerParam(unsigned(track), i), GndControlCandidate::maximumEffectiveWord)
                        : uint32_t(source.mdGndSinCandidate.rawKnobs[i]) * 128u;
                GndControlCandidate::Mapping mapped;
                if(GndControlCandidate::fromEffectiveWords(effective, mapped)) { m_liveRaw[track] = mapped.raw; m_liveRawValid[track] = true; }
            }
            return;
        }
        // Every other machine: its own CPU writer law applied to the modulated parameters of its control record (a parameter past
        // the machine's own count is inert, as in the original). The record is rewritten only where the word changed.
        uint8_t want = 0;
        // The INP machines run on every block without a note (docs/DSP-MD.md (INP external-input machines (INP-GA, GB, FA, FB, EA, EB) machine review)), so their writer counts from the assignment on (the
        // cadence of an INP writer was not measured; the other machines count from the track's first trigger, forever).
        const bool writerLive = isInpMachine(source.machine) || m_liveClock.machineWriterLive(unsigned(track));
        if(machineMask && (isMdSampleMachine(source.machine) || source.mdMachineKnobs.valid) && writerLive)
            want = uint8_t(machineMask & ((1u << std::min<uint32_t>(rawGndLockSlots(source), 8u)) - 1u));
        const uint8_t previous = m_liveMachineMask[track];
        if(previous & ~want) restoreLiveMachine(track, uint8_t(previous & ~want));
        m_liveMachineMask[track] = want;
        for(unsigned i = 0; i < 8; ++i)
            if((want >> i) & 1u) m_liveMachineWords[track][i] = uint16_t(std::min<uint32_t>(m_liveClock.writerParam(unsigned(track), i), 16383u));
        reapplyLiveMachine(track);
    }

    // Layers track (docs/MULTI.md), block start: the control lane of each layer 2..4. The lane's words come from the layer's record (the chain's nine knobs) and its
    // fields (level, pan) as targets (128 * knob), one smoother step per block (the clock's (3 * s + t) / 4), then the track's shared Mod 1..4 that name this layer
    // are chained over them (extras first, then the official LFO, the clock's overlay order and law, MdControlPass::layerOverlay). The chain words go to the lane's own
    // chain exactly as readLiveWords does for the track's; the machine words 0..7 a mod moves are kept for the notes that start (as a mod on a normal track's machine
    // words reaches the notes after it); level and pan go to the layer gain targets. A lane starts dormant and becomes live the first block its layer exists.
    void Engine::updateLayerLanes(const size_t track)
    {
        auto& st = m_layerState[track];
        const auto& layers = m_tracks[track].layers;
        const size_t count = std::min<size_t>(layers.count, maxLayers);
        const auto& pass = m_liveClock.pass();
        bool gainsChanged = false;
        if(layers.mode == LayerMode::Chaos)   // the attractor moves one block; the notes that start pick by x, the levels blend by y
        {
            std::array<int32_t, 6> params{};
            mod::chaos::apply(params.data(), layers.chaos);
            mod::chaos::advance(st.chaos, mod::chaos::Free, params.data(), uint32_t(liveBlock));
            if(st.chaos.sys >= 0)
            {
                double position[3];
                mod::chaos::position(st.chaos, position);
                const auto& spec = mod::chaos::spec(st.chaos.sys);
                st.chaosX = float(mod::chaos::clampUnit((position[0] - spec.centre[0]) / spec.scale[0]));
                st.chaosY = float(mod::chaos::clampUnit((position[1] - spec.centre[1]) / spec.scale[1]));
            }
            gainsChanged = true;
        }
        {   // layer 1: the macros move its level and pan (the layer fields', not the strip's)
            const int lo = layers.macroOffset(0, 17), po = layers.macroOffset(0, 18);
            const float level = lo != 0 ? float(std::clamp(int(layers.fields[0].level) + lo, 0, 127)) : -1.0f;
            const float pan = po != 0 ? float(std::clamp(int(layers.fields[0].pan) + po, 0, 127)) : -1.0f;
            if(level != st.levelMod[0] || pan != st.panMod[0]) { st.levelMod[0] = level; st.panMod[0] = pan; gainsChanged = true; }
        }
        for(size_t l = 1; l < maxLayers; ++l)
        {
            auto& lane = m_layerLanes[track][l - 1];
            if(l >= count)
            {
                if(lane.live) { reinit(lane); gainsChanged = gainsChanged || st.levelMod[l] >= 0.0f || st.panMod[l] >= 0.0f; st.levelMod[l] = st.panMod[l] = -1.0f; }
                continue;
            }
            const auto& record = m_layerParams[track][l - 1];
            const bool fresh = !lane.live;
            if(fresh)
            {
                reinit(lane);
                lane.chain.configure({0, 0, 64, 63, 0, 127, 0, 0, 0});
                lane.chain.enableGeneratedAm();
                lane.applied.fill(0xffff);
                lane.live = true;
            }
            const TrackParameters* source = &record;
            if(st.lockCount[l - 1])   // the trig's locks on this layer reach its chain too (as a lock on a normal track's words does)
            {
                m_layerScratch = record;
                for(size_t i = 0; i < st.lockCount[l - 1]; ++i) applyParameterLockTo(m_layerScratch, st.locks[l - 1][i].parameter, st.locks[l - 1][i].value);
                source = &m_layerScratch;
            }
            const auto knobs = liveKnobs(*source);
            const auto macroKnob = [&](const int base, const size_t word) { return std::clamp(base + layers.macroOffset(l, word), 0, 127); };   // the macros' share of a word of this layer
            for(size_t w = 0; w < 9; ++w) lane.target[w] = uint16_t(macroKnob(knobs[8 + w], 8 + w) * MdControlClock::knobScale);
            lane.target[9] = uint16_t(macroKnob(layers.fields[l].level, 17) * MdControlClock::knobScale);
            lane.target[10] = uint16_t(macroKnob(layers.fields[l].pan, 18) * MdControlClock::knobScale);
            const bool macroLevel = layers.macroOffset(l, 17) != 0, macroPan = layers.macroOffset(l, 18) != 0;
            for(size_t w = 0; w < LayerLane::words; ++w)
                lane.smooth[w] = fresh ? lane.target[w] : uint16_t((3u * lane.smooth[w] + lane.target[w]) >> 2);
            lane.effective = lane.smooth;
            std::array<uint16_t, 8> machine{};
            const auto base = [&] { std::array<uint16_t, 8> b{}; for(size_t i = 0; i < 8; ++i) b[i] = uint16_t(knobs[i] * MdControlClock::knobScale); return b; }();
            for(size_t i = 0; i < 8; ++i) machine[i] = uint16_t(macroKnob(knobs[i], i) * MdControlClock::knobScale);   // a macro on a machine word moves it for the notes that start (as a mod does)
            uint8_t machineMask = 0, modMask = 0;
            for(size_t i = 0; i < 8; ++i) if(machine[i] != base[i]) machineMask = uint8_t(machineMask | (1u << i));   // a macro moved the word
            for(unsigned pair = 0; pair < MdControlPass::slotCount; ++pair)
            {
                const unsigned slot = pair + 1 < MdControlPass::slotCount ? pair + 1 : 0;   // the extras first, then the official LFO
                for(unsigned k = 0; k < mod::targetCount; ++k)
                {
                    if(!pass.layerTargetLive(unsigned(track), slot, k)) continue;
                    const auto& target = pass.slot(unsigned(track), slot).targets[k];
                    if(target.layer != l) continue;
                    if(target.param < 8) { machine[target.param] = pass.layerOverlay(unsigned(track), slot, k, machine[target.param]); machineMask = uint8_t(machineMask | (1u << target.param)); }
                    else
                    {
                        const size_t w = target.param - 8u;
                        lane.effective[w] = pass.layerOverlay(unsigned(track), slot, k, lane.effective[w]);
                        if(w == 9 || w == 10) modMask = uint8_t(modMask | (1u << (w - 9)));
                    }
                }
            }
            // the perfect generator (2026-11-08): a Monomachine-chain track's Mod 2..4 run in its Monomachine control; their layer targets move this lane the same way
            if(hasMmChain(m_runtimeTracks[track].machine) && m_voices[track].holdsMm())
            {
                const MmTrackControl& mmc = m_voices[track].mdMm().control();
                for(size_t s = 0; s < MmTrackControl::modSlots; ++s)
                    for(unsigned k = 0; k < mod::targetCount; ++k)
                    {
                        if(!mmc.layerTargetLive(s, k)) continue;
                        const auto& target = mmc.modConfig(s).targets[k];
                        if(target.layer != l) continue;
                        if(target.word < 8) { machine[target.word] = mmc.layerOverlay(s, k, machine[target.word]); machineMask = uint8_t(machineMask | (1u << target.word)); }
                        else
                        {
                            const size_t w = target.word - 8u;
                            lane.effective[w] = mmc.layerOverlay(s, k, lane.effective[w]);
                            if(w == 9 || w == 10) modMask = uint8_t(modMask | (1u << (w - 9)));
                        }
                    }
            }
            // The machine words a mod really moved (a word back at its base is not one), only where the machine takes them (the writer rule of readLiveWords).
            uint8_t movable = 0;
            if(isMdSampleMachine(record.machine) || record.mdMachineKnobs.valid) movable = uint8_t((1u << std::min<uint32_t>(rawGndLockSlots(record), 8u)) - 1u);
            lane.machineMask = 0;
            for(size_t i = 0; i < 8; ++i)
                if(((machineMask & movable) >> i) & 1u && machine[i] != base[i]) { lane.machineMask = uint8_t(lane.machineMask | (1u << i)); lane.machineWord[i] = machine[i]; }
            // Level and pan: the fields rule unless a mod moves them (then the effective word is the layer's 0..127 value).
            const float levelMod = ((modMask & 1u) || macroLevel) ? float(lane.effective[9]) / float(MdControlClock::knobScale) : -1.0f;
            const float panMod = ((modMask & 2u) || macroPan) ? float(lane.effective[10]) / float(MdControlClock::knobScale) : -1.0f;
            if(levelMod != st.levelMod[l] || panMod != st.panMod[l]) { st.levelMod[l] = levelMod; st.panMod[l] = panMod; gainsChanged = true; }
            lane.modMask = modMask;
            // The chain words, as readLiveWords does for the track's chain.
            std::array<uint16_t, 9> words{};
            for(size_t w = 0; w < 9; ++w) words[w] = lane.effective[w];
            bool stages = false;
            for(const unsigned w : {0u, 1u, 4u, 5u, 6u, 7u}) stages = stages || words[w] != lane.applied[w];
            if(stages && lane.chain.configureWords(words, m_tableSource))
                for(const unsigned w : {0u, 1u, 4u, 5u, 6u, 7u}) lane.applied[w] = words[w];
            const int32_t eqKey = int32_t(words[2] / 8u) * 128 + int32_t(words[3] / 128u);
            if(eqKey != lane.eqKey)
            {
                TrackEqAudioCandidate::Coefficients coefficients;
                if(eqCoefficientsFromIndices(int(words[2] / 8u), int(words[3] / 128u), coefficients) && lane.chain.configureRawEq(coefficients)) lane.eqKey = eqKey;
            }
            const int32_t driveKey = int32_t(words[8] / 64u);
            if(driveKey != lane.driveKey)
            {
                TrackDriveAudioCandidate::Plan plan;
                if(driveFromBucket(driveKey, plan) && lane.chain.configureRawDrive(plan)) lane.driveKey = driveKey;
            }
        }
        if(gainsChanged) refreshLayerTargets(track, false);
    }

    // Block route: one deferred mixer control update, applied in front of its frame.
    void Engine::applyLiveMixerUpdate(const LiveMixerUpdate& u)
    {
        m_liveInverted[u.track] = u.inverted;
        applyMixerControls(u.track, u.controls, u.wave, u.transition);
    }

    // ---- MIDI locks (docs/SEQUENCER.md (MIDI locks: six per-step lanes every engine understands)) ----------------------------------------------------

    LockParameter Engine::defaultModTarget(const MachineType _machine, const size_t _source)
    {
        // Data: MM voices take the Monomachine page words (FLT WDTH = index 9, AMP VOL = index 5), every machine on the MD chain its FLTF / VOL knob.
        if(isMmMachine(_machine)) return LockParameter(unsigned(LockParameter::MmPageLockFirst) + (_source ? 5u : 9u));
        return _source ? LockParameter::MdVolume : LockParameter::MdFilterFrequency;
    }

    bool Engine::validModTarget(const LockParameter _target)
    {
        return mdKitParameter(_target) >= 0 || (isMmPageLockParameter(_target) && mmPageLockIndex(_target) < 24);
    }

    bool Engine::setModRoute(const size_t _track, const size_t _source, const uint8_t _target, const int _depth)
    {
        if(_track >= m_trackCount || _source >= 2 || _depth < -127 || _depth > 127) return false;
        if(_target != modRouteDefaultTarget && !validModTarget(LockParameter(_target))) return false;
        m_modRoutes[_track][_source] = {_target, int8_t(_depth)};
        return true;
    }

    // The target's current 0..127 knob of the track's runtime parameters (the kit value after the trig's reset, or an earlier lock of the step); -1 unknown.
    int Engine::modRouteBase(const size_t _track, const LockParameter _target) const
    {
        const auto& p = m_runtimeTracks[_track];
        if(isMmPageLockParameter(_target))
        {
            const size_t index = mmPageLockIndex(_target);
            return isMmMachine(p.machine) && index < 24 ? int(p.mdGndFamily.mm.page[index]) : -1;
        }
        const int word = mdKitParameter(_target);
        if(word < 0 || word >= int(MdControlPass::totalWordCount)) return -1;
        return int(liveKnobs(p)[size_t(word)]);
    }

    void Engine::applyMidiLock(const size_t _track, const LockParameter _parameter, const float _value, const bool _refresh)
    {
        switch(_parameter)
        {
        case LockParameter::MidiBend:
            m_bendLock[_track] = int16_t(std::clamp(int(std::lround(_value)), -8192, 8191));
            retargetBend(_track, true);   // a lock snaps: the note starts at the bent pitch
            return;
        case LockParameter::MidiMod:
        case LockParameter::MidiPressure:
        {
            const size_t source = _parameter == LockParameter::MidiPressure ? 1 : 0;
            const auto& route = m_modRoutes[_track][source];
            if(route.depth == 0) return;
            const LockParameter target = route.target == modRouteDefaultTarget ? defaultModTarget(m_runtimeTracks[_track].machine, source) : LockParameter(route.target);
            if(!validModTarget(target)) return;
            const int base = modRouteBase(_track, target);
            if(base < 0) return;
            const float value = std::clamp(_value, 0.0f, 127.0f);
            const int knob = std::clamp(base + int(std::lround(float(route.depth) * value / 127.0f)), 0, 127);
            setRuntimeParameterLock(_track, target, float(knob), _refresh);
            return;
        }
        default: return;   // Velocity is the sequencer's; a stray one does nothing
        }
    }

    void Engine::setBendRange(const size_t _track, const float _semitones)
    {
        if(_track >= m_trackCount || !std::isfinite(_semitones)) return;
        m_bendRange[_track] = std::clamp(_semitones, 0.0f, 48.0f);
        retargetBend(_track, false);
    }

    void Engine::setPitchBend(const size_t _track, const int _value)
    {
        if(_track >= m_trackCount) return;
        m_bendLive[_track] = int16_t(std::clamp(_value, -8192, 8191));
        retargetBend(_track, false);   // the wheel glides (advanceBend)
    }

    void Engine::retargetBend(const size_t _track, const bool _snap)
    {
        const float range = m_bendRange[_track];
        const int total = std::clamp(int(m_bendLock[_track]) + int(m_bendLive[_track]), -8192, 8191);
        const float target = total == 0 ? 0.0f : std::clamp(float(total) / 8192.0f * range, -range, range);
        m_bendTarget[_track] = target;
        if(_snap && m_bendCurrent[_track] != target)
        {
            m_bendCurrent[_track] = target;
            const double ratio = target == 0.0f ? 1.0 : std::exp2(double(target) / 12.0);
            if(ratio != m_bendRatio[_track]) { m_bendRatio[_track] = ratio; applyBendRatio(_track); }
        }
        if(target != 0.0f || m_bendCurrent[_track] != 0.0f) m_bendAny = true;
    }

    // The voices of a track read the new ratio at their next block: the mono voice and, on a polyphonic track, every pool voice of the track.
    void Engine::applyBendRatio(const size_t _track)
    {
        const double ratio = m_bendRatio[_track];
        auto& voice = m_voices[_track];
        voice.pitchRatio = ratio == 1.0 ? voice.noteRatio : voice.noteRatio * ratio;
        if(m_polyVoices[_track] > 1)
            for(auto& pooled : m_pool)
                if(pooled.source.active && pooled.track == _track) pooled.source.pitchRatio = ratio == 1.0 ? pooled.source.noteRatio : pooled.source.noteRatio * ratio;
    }

    // Once per 32-frame block while any track bends: the current bend moves 35 % of the way to its target (snaps inside 0.002 semitones), the ratio follows.
    void Engine::advanceBend()
    {
        bool any = false;
        for(size_t track = 0; track < m_trackCount; ++track)
        {
            float& current = m_bendCurrent[track];
            const float target = m_bendTarget[track];
            if(current != target)
            {
                const float distance = target - current;
                current = std::fabs(distance) < 0.002f ? target : current + distance * 0.35f;
            }
            if(current != 0.0f || target != 0.0f) any = true;
            const double ratio = current == 0.0f ? 1.0 : std::exp2(double(current) / 12.0);
            if(ratio != m_bendRatio[track]) { m_bendRatio[track] = ratio; applyBendRatio(track); }
        }
        m_bendAny = any;
    }
}
