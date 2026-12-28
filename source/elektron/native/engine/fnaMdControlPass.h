#pragma once

#include "fnaExtraLfo.h"
#include "fnaMdLfo.h"
#include "fnaMod.h"
#include "fnaNodeMod.h"
#include "fnaTrackMask.h"

#include <array>
#include <cstdint>

namespace fna
{
    // Pass-level driver for the 16 per-track LFOs and the 24-word per-track control banks.
    // Independent realisation of docs/DSP-MD.md (MD per-track LFO (candidate; wired into the live recovered mode)); deterministic, fixed-size, allocation-free.
    // It owns the pass structure only; MdControlClock decides when a pass runs (a regular pass
    // every 384 internal frames with the LFO clock, a trigger pass on the 96-frame lattice while
    // a trigger is pending) and carries the effective bank to the 96-frame publication that the
    // live recovered mode reads in 32-frame blocks (docs/DSP-MD.md (MD control clock (candidate; wired into the live recovered mode))).
    //
    // Banks (per track, 24 kit parameters; LFOS 21, LFOD 22, LFOM 23 belong to the track's own LFO):
    //   target    - raw word 128 * knob or lock value, written by the owner
    //   smoothed  - floor((3 * smoothed + target) / 4) once per pass, overlay never enters it
    //   effective - smoothed plus the LFO overlays; what is published
    // MdControlClock owns one of these and publishes words from the effective bank.
    class MdControlPass
    {
    public:
        static constexpr unsigned trackCount = 16;            // tracks of one group (and of the original 16-track kit)
        static constexpr unsigned maxTrackCount = unsigned(fna::maxTrackCount);   // storage (the engine maximum, fnaTrackMask.h); the running count is count()
        static constexpr unsigned wordCount = 24;
        static constexpr unsigned lfosParam = 21, lfodParam = 22, lfomParam = 23;
        static constexpr uint32_t knobScale = 128;

        // FNA extension (docs/MIXER.md (Extra LFOs (FNA extension, not Machinedrum-exact))): extraLfoCount extra LFOs per track, each with its own speed, depth
        // and mix word. They extend the track's bank to totalWordCount parameters: 0..23 the kit words, then
        // 24 + 3 * e + {0 speed, 1 depth, 2 mix} for extra e. The kit bank, the published planes and the original
        // 16 LFOs are unaffected; projects that arm no extra are bit-identical to before.
        static constexpr unsigned extraLfoCount = 3;
        static constexpr unsigned extraWordCount = 3 * extraLfoCount;
        static constexpr unsigned totalWordCount = wordCount + extraWordCount;
        // Two destinations of an extra slot that are not words (docs/MIXER.md (Modulators) section 0, "Sample and Slice", Radek 2026-10-31): the sample
        // a sample player plays (sampleParam) and its slice (sliceParam). They have no bank word: the slot's value at each trig service is kept per
        // track as a signed overlay-law delta (travel(), the amount a word target would have moved), and the sample player reads it when a voice starts.
        // They always act on the slot's own track (the destination track is ignored); the official LFO cannot address them.
        static constexpr unsigned sampleParam = totalWordCount, sliceParam = totalWordCount + 1, virtualEnd = totalWordCount + 2;
        // The free nodes of the modular chain (docs/MODULAR-CHAIN.md section 5, C4; fnaNodeMod.h): destinations 40 + 8 * slot + knob, 48 words per track in their own bank.
        // They are not smoothed here (the node's processor smooths): the smoothed and the target word are the same, so a slot overlays them like any word. 35..39 are unused.
        static constexpr unsigned nodeBase = nodemod::firstParam, nodeWordCount = nodemod::wordCount, destParamCount = nodemod::destParamCount;
        static constexpr bool isNodeParam(unsigned param) { return nodemod::isNodeParam(param); }
        static constexpr bool validDest(unsigned param) { return param < virtualEnd || isNodeParam(param); }   // 0..34 and the node words; 35..39 and 88+ name nothing
        static constexpr bool isVirtualParam(unsigned param) { return param >= totalWordCount && param < virtualEnd; }

        // Modulator slots (docs/MIXER.md (Modulators (spec, 2026-10-29)), fnaMod.h): slot 0 of a track is the official LFO (speed / depth / mix
        // = kit words 21..23, destinations within the 24 kit words), slots 1..3 are the extras (words 24 + 3 * e,
        // destinations over all 33 words). Each slot's speed, depth and mix words are consecutive from slotWordBase.
        static constexpr unsigned slotCount = 1 + extraLfoCount;
        // Layers track (docs/MULTI.md): a target names a layer (mod::Target::layer 1..3 = layers 2..4) and one of its words: 0..7 the machine knobs, 8..16 the
        // layer chain (AMD AMF EQF EQG FLTF FLTW FLTQ SRR DIST), 17 the layer level, 18 the layer pan.
        static constexpr unsigned layerCount = 4, layerWordEnd = 19;
        static constexpr unsigned slotWordBase(unsigned slot) { return slot == 0 ? lfosParam : wordCount + 3 * (slot - 1); }

        MdControlPass() { reset(); }

        // Number of tracks the passes run over (8, 16, 32 or 64; default 16). Storage always holds
        // maxTrackCount, so this never allocates. An LFO of track i addresses destination tracks
        // 0..15 inside its own group of 16 (absolute track = 16 * (i / 16) + destTrack), so the MD
        // group and the MM group of a 32-track edition modulate independently and 16-track
        // behaviour is unchanged. Call before reset(); words beyond the count are never touched.
        bool setTrackCount(unsigned n) { if(n < 1 || n > maxTrackCount) return false; m_count = n; return true; }
        unsigned count() const { return m_count; }

        void reset(uint32_t tempoScalar = 120u * 24u)
        {
            m_tempo = tempoScalar;
            for(unsigned t = 0; t < maxTrackCount; ++t)
            {
                for(unsigned i = 0; i < slotCount; ++i)
                {
                    mod::Slot& slot = m_slot[t][i];
                    slot = mod::Slot{};
                    slot.type = mod::Type::Lfo;
                    slot.seed = i;
                    // Boot routing as the models had it: the official LFO at (0, 0), an extra at none.
                    if(i == 0) slot.targets[0] = {0, 0, 0, 0};
                    mod::reset(slot);
                }
                for(unsigned p = 0; p < wordCount; ++p) m_target[t][p] = m_smooth[t][p] = m_effective[t][p] = 0;
                for(unsigned p = 0; p < extraWordCount; ++p) m_xTarget[t][p] = m_xSmooth[t][p] = m_xEffective[t][p] = 0;
                m_travel[t] = {0, 0};
                m_nWord[t].fill(0); m_nEffective[t].fill(0); m_nodeMask[t] = 0;
            }
        }

        // Tempo scalar T = BPM * 24 (internal clock; external sync is an open gate).
        void setTempoScalar(uint32_t t) { m_tempo = t; }
        void setBpm(uint32_t bpm) { m_tempo = bpm * 24u; }
        uint32_t tempoScalar() const { return m_tempo; }

        // Knob or lock value 0..127 becomes the raw target word 128 * value (a lock is a target
        // written before its trigger is serviced; the restore is another write afterwards).
        // The parameter index also addresses the extra-LFO words (24..32).
        bool setTarget(unsigned track, unsigned param, unsigned value)
        {
            if(track >= m_count || param >= totalWordCount || value > 127) return false;
            (param < wordCount ? m_target[track][param] : m_xTarget[track][param - wordCount]) = uint16_t(value * knobScale);
            return true;
        }
        bool setTargetWord(unsigned track, unsigned param, unsigned word)
        {
            if(track >= m_count || param >= totalWordCount || word > MdLfo::wordMax) return false;
            (param < wordCount ? m_target[track][param] : m_xTarget[track][param - wordCount]) = uint16_t(word);
            return true;
        }
        // Restore all three banks of one word (project load, private replay start).
        bool loadWord(unsigned track, unsigned param, unsigned target, unsigned smoothed, unsigned effective)
        {
            if(track >= m_count || param >= totalWordCount) return false;
            if(param < wordCount)
            {
                m_target[track][param] = uint16_t(target);
                m_smooth[track][param] = uint16_t(smoothed);
                m_effective[track][param] = uint16_t(effective);
            }
            else
            {
                const unsigned x = param - wordCount;
                m_xTarget[track][x] = uint16_t(target);
                m_xSmooth[track][x] = uint16_t(smoothed);
                m_xEffective[track][x] = uint16_t(effective);
            }
            return true;
        }

        // The node words (C4): the base of a free node's knob as a 14-bit word (128 * grid value), set by the engine when the project sets the knob.
        // The effective word and the mask of words a live target moves at the last pass are what the engine plays on the node's processor.
        bool setNodeWord(unsigned track, unsigned index, unsigned word)
        {
            if(track >= m_count || index >= nodeWordCount || word > MdLfo::wordMax) return false;
            m_nWord[track][index] = m_nEffective[track][index] = uint16_t(word);
            return true;
        }
        uint16_t nodeWord(unsigned track, unsigned index) const { return m_nWord[track][index]; }
        uint16_t nodeEffective(unsigned track, unsigned index) const { return m_nEffective[track][index]; }
        uint64_t nodeMask(unsigned track) const { return m_nodeMask[track]; }

        // A note or sequencer step sets the track's pending flag (one flag per track, every slot).
        bool trigger(unsigned track)
        {
            if(track >= m_count) return false;
            for(unsigned i = 0; i < slotCount; ++i) mod::trigger(m_slot[track][i], mod::Trig::NoteOn);
            return true;
        }
        // The sequencer's pattern starts: every slot of every track hears mod::Trig::PatternStart (taken at the slot's next tick, not through the trig service).
        void patternStart()
        {
            for(unsigned t = 0; t < m_count; ++t)
                for(unsigned i = 1; i < slotCount; ++i) mod::trigger(m_slot[t][i], mod::Trig::PatternStart);
        }
        // The velocity (0..127) of the newest trig of a track, for the Envelope type's peak (set by the owner before the trig; 127 = none known).
        void setVelocity(unsigned track, unsigned velocity) { if(track < maxTrackCount) m_velocity[track] = uint8_t(velocity > 127 ? 127 : velocity); }
        bool pending(unsigned track) const { return track < m_count && mod::pending(m_slot[track][0]); }
        bool anyPending() const
        {
            for(unsigned t = 0; t < m_count; ++t) if(mod::pending(m_slot[t][0])) return true;
            return false;
        }

        // Routing of a slot's primary target (index 0): destination (track within the owner's group of 16, parameter);
        // 255 = none. Its depth is the slot's depth word (smoothed, lockable); its sign is setPrimaryInvert.
        bool setDestination(unsigned track, unsigned slot, unsigned destTrack, unsigned destParam, unsigned destLayer = 0)
        {
            if(track >= maxTrackCount || slot >= slotCount || destLayer >= layerCount) return false;
            m_slot[track][slot].targets[0].track = uint8_t(destTrack);
            m_slot[track][slot].targets[0].param = uint8_t(destParam);
            m_slot[track][slot].targets[0].layer = uint8_t(destLayer);
            return true;
        }
        const mod::Target& destination(unsigned track, unsigned slot) const { return m_slot[track][slot].targets[0]; }
        // The output the primary target follows (0 = X, 1 = Y; the Lfo type ignores it).
        bool setDestinationOutput(unsigned track, unsigned slot, unsigned output)
        {
            if(track >= maxTrackCount || slot >= slotCount || output > 1) return false;
            m_slot[track][slot].targets[0].output = uint8_t(output);
            return true;
        }
        // The sign of the primary target (M6): inverted = the slot's outputs are negated before the overlay. The
        // magnitude stays the depth word; targets[0].depth holds -1 / 0 / +1 only.
        bool setPrimaryInvert(unsigned track, unsigned slot, bool invert)
        {
            if(track >= maxTrackCount || slot >= slotCount) return false;
            m_slot[track][slot].targets[0].depth = int8_t(invert ? -1 : 1);
            return true;
        }
        // Further targets 1..3 of an extra slot (docs/MIXER.md (Modulators (spec, 2026-10-29)) M6): each has its own destination, signed depth
        // (-127..127 in knob steps; 0 = off, the sign inverts) and output pick. Slot 0 (the official LFO) keeps one target.
        bool setSlotTarget(unsigned track, unsigned slot, unsigned index, const mod::Target& target)
        {
            if(track >= maxTrackCount || slot == 0 || slot >= slotCount || index == 0 || index >= mod::targetCount ||
               target.output > 1 || target.depth < -127) return false;
            m_slot[track][slot].targets[index] = target;
            return true;
        }
        const mod::Target& slotTarget(unsigned track, unsigned slot, unsigned index) const { return m_slot[track][slot].targets[index]; }
        // Type of a slot (slots 1..3 only: slot 0 stays the official LFO). A changed type boots the new state
        // (mod::reset); the same type again changes nothing. Routing and the slot's words are kept.
        bool setType(unsigned track, unsigned slot, mod::Type type)
        {
            if(track >= maxTrackCount || slot == 0 || slot >= slotCount) return false;
            mod::Slot& s = m_slot[track][slot];
            if(s.type == type) return true;
            s.type = type;
            s.retrig = s.sync = 0; s.unipolar = false;
            s.p.fill(0);
            s.s = mod::Slot::State{};   // the union held the old type's state
            mod::reset(s);
            return true;
        }

        // ---- pass stages (public so the exact intermediate states can be tested) ----

        // Trigger service of one track: reload all 24 words to the raw target in the smoothed and
        // effective banks, dispatch the track's LFO, then apply that LFO alone to its destination
        // effective word. Other LFOs on that destination drop out until the next overlay stage.
        void serviceTrigger(unsigned track)
        {
            for(unsigned p = 0; p < wordCount; ++p) m_smooth[track][p] = m_effective[track][p] = m_target[track][p];
            for(unsigned p = 0; p < extraWordCount; ++p) m_xSmooth[track][p] = m_xEffective[track][p] = m_xTarget[track][p];
            m_nEffective[track] = m_nWord[track];
            m_travel[track] = {0, 0};   // the virtual destinations are sampled afresh at every trig service
            // Slot 0 (the official LFO): S is the destination's smoothed word, written to the effective bank, so
            // other LFOs on that word drop out until the next overlay stage. Slots 1..3 (the extras, FNA): applied
            // after it, each onto the current effective word (service approximation; the overlay stage restores
            // the canonical order).
            for(unsigned i = 0; i < slotCount; ++i)
            {
                mod::Slot& slot = m_slot[track][i];
                if(slot.type == mod::Type::Envelope) slot.p[mod::envelope::velocity] = m_velocity[track];
                mod::service(slot);
                for(unsigned k = 0; k < mod::targetCount; ++k)
                {
                    if(!validTarget(track, i, k)) continue;
                    const mod::Target& d = slot.targets[k];
                    if(isVirtualParam(d.param)) { m_travel[track][d.param - sampleParam] += virtualDelta(track, i, k); continue; }
                    uint16_t& w = effectiveRef(destTrackOf(track, d), d.param);
                    const uint16_t source = i == 0 ? smoothRef(destTrackOf(track, d), d.param) : w;
                    w = slotOverlay(track, i, k, source);
                }
            }
        }

        // Per-track trigger loop in track order.
        void serviceTriggers()
        {
            for(unsigned t = 0; t < m_count; ++t) if(mod::pending(m_slot[t][0])) serviceTrigger(t);
        }

        // LFO clock: every slot ticks once, speed from the effective speed word of its own track; the official
        // LFOs of all tracks first, then the extras in (track, extra) order (ticks are independent of each other).
        // A typed slot with no live target (the owner's "depth 0 or no target") only advances its time (mod::advance): same
        // phase as a full tick, no shape evaluation; the Lfo type always ticks fully (recovered model, cheap).
        void lfoClock()
        {
            const mod::Clock clock{m_tempo, 384};
            for(unsigned i = 0; i < slotCount; ++i)
                for(unsigned t = 0; t < m_count; ++t)
                {
                    mod::Slot& slot = m_slot[t][i];
                    slot.p[mod::lfo::speedWord] = effectiveRef(t, slotWordBase(i));
                    if(mod::typed(slot) && !anyTarget(t, i)) mod::advance(slot, clock);
                    else mod::tick(slot, clock, 0);
                }
        }

        // Smoother step on the whole bank, all tracks, all words.
        void smootherStep()
        {
            for(unsigned t = 0; t < m_count; ++t)
                for(unsigned p = 0; p < wordCount; ++p)
                    m_smooth[t][p] = uint16_t((3u * m_smooth[t][p] + m_target[t][p]) >> 2);
            for(unsigned t = 0; t < m_count; ++t)
                for(unsigned p = 0; p < extraWordCount; ++p)
                    m_xSmooth[t][p] = uint16_t((3u * m_xSmooth[t][p] + m_xTarget[t][p]) >> 2);
        }

        // Overlay stage: LFOs 0..15 in order write their result into the smoothed bank (D, M, S read
        // from the bank as already modified by earlier LFOs, so two LFOs on one word add with a clamp
        // after each and a lower index modulates a higher LFO's depth within the pass); the whole
        // bank is copied to the effective bank; the smoothed words are restored in reverse order.
        //
        // FNA extras (docs/MIXER.md (Extra LFOs (FNA extension, not Machinedrum-exact))) run before the originals, in index order (track, then extra), with the
        // same chaining and clamp; the originals then read S, D and M as the extras left them, so an extra can
        // modulate any kit word, an original LFO's speed/depth/mix, or another extra's. The restore runs the
        // originals first (reverse) and the extras last (reverse). With no extra armed both loops are no-ops.
        // M6: a slot with several targets writes them in index order (target 0 first), each a chained overlay with its own
        // depth and sign; the restore runs the targets backwards too. A target at depth 0 or without a destination is skipped
        // (no write), so a project with single targets renders exactly as before.
        void overlayAndPublish()
        {
            // Application order: the extras of every track (track, then slot 1..3), then the official LFOs (slot 0)
            // in track order; the restore runs the same list backwards.
            Saved saved{};
            m_nodeMaskNext.fill(0);
            for(unsigned t = 0; t < m_count; ++t)
                for(unsigned i = 1; i < slotCount; ++i) applyOverlay(t, i, saved);
            for(unsigned t = 0; t < m_count; ++t) applyOverlay(t, 0, saved);
            m_effective = m_smooth;
            m_xEffective = m_xSmooth;
            m_nEffective = m_nWord;
            m_nodeMask = m_nodeMaskNext;
            for(unsigned t = m_count; t-- > 0;) restoreOverlay(t, 0, saved);
            for(unsigned t = m_count; t-- > 0;)
                for(unsigned i = slotCount; i-- > 1;) restoreOverlay(t, i, saved);
        }

        // One control pass. withLfoClock = regular pass (every 384 frames); false = trigger pass
        // (the 96-frame lattice while a trigger is pending): same stages without the LFO clock.
        void runPass(bool withLfoClock)
        {
            serviceTriggers();
            if(withLfoClock) lfoClock();
            smootherStep();
            overlayAndPublish();
        }
        void regularPass() { runPass(true); }
        void triggerPass() { runPass(false); }

        using Bank = std::array<std::array<uint16_t, wordCount>, maxTrackCount>;
        const Bank& effectiveBank() const { return m_effective; }
        // The slots, and the two oscillator views into them (slot 0 = the official MdLfo core, slot 1 + e = extra e).
        mod::Slot& slot(unsigned track, unsigned i) { return m_slot[track][i]; }
        const mod::Slot& slot(unsigned track, unsigned i) const { return m_slot[track][i]; }
        // Layers track: the layer target `index` of slot `slot` of `owner` applied to a layer word `source` (the same overlay law and depth a word target gets),
        // or `source` unchanged if the target is not a live layer target of `layer`/`param`. The engine chains it over a lane's words, extras first, then slot 0.
        bool layerTargetLive(unsigned owner, unsigned slot, unsigned index) const { return owner < maxTrackCount && validLayerTarget(owner, slot, index); }
        uint16_t layerOverlay(unsigned owner, unsigned slot, unsigned index, uint16_t source) const { return slotOverlay(owner, slot, index, source); }
        MdLfo& lfo(unsigned i) { return m_slot[i][0].s.lfo.core(); }
        const MdLfo& lfo(unsigned i) const { return m_slot[i][0].s.lfo.core(); }
        ExtraLfo& extra(unsigned track, unsigned e) { return m_slot[track][1 + e].s.lfo; }
        const ExtraLfo& extra(unsigned track, unsigned e) const { return m_slot[track][1 + e].s.lfo; }
        // The virtual destinations of a track (sampleParam, sliceParam): the sum, over the track's slots, of the overlay-law delta each target had at the last
        // trig service (+-16256 at full depth and a full output, the same number a word target is moved by); 0 when nothing targets them.
        int32_t travel(unsigned track, unsigned param) const { return track < maxTrackCount && isVirtualParam(param) ? m_travel[track][param - sampleParam] : 0; }
        // p may address the extra words (24..32).
        uint16_t target(unsigned t, unsigned p) const { return p < wordCount ? m_target[t][p] : m_xTarget[t][p - wordCount]; }
        uint16_t smoothed(unsigned t, unsigned p) const { return p < wordCount ? m_smooth[t][p] : m_xSmooth[t][p - wordCount]; }
        uint16_t effective(unsigned t, unsigned p) const { return p < wordCount ? m_effective[t][p] : m_xEffective[t][p - wordCount]; }

    private:
        // A destination is group-local: absolute track = 16 * (owner / 16) + target track. Ranges outside the bank
        // are inert (untested in the original; FNA choice): the official LFO (slot 0) reaches the 24 kit words of
        // its group, an extra the kit words and the extra words. Target 0 is live with a destination (its depth is the
        // slot's word); a further target needs a depth other than 0 as well.
        static unsigned destTrackOf(unsigned owner, const mod::Target& d) { return (owner / trackCount) * trackCount + d.track; }
        bool validTarget(unsigned owner, unsigned slot, unsigned index) const
        {
            const mod::Target& d = m_slot[owner][slot].targets[index];
            return d.layer == 0 && (index == 0 || d.depth != 0) && d.track < trackCount && destTrackOf(owner, d) < m_count &&
                   (slot == 0 ? d.param < wordCount : d.param < virtualEnd || isNodeParam(d.param));
        }
        // Layers track (docs/MULTI.md): a target on a layer's word. The bank is untouched (the engine plays it on the layer's own lane through layerOverlay); the slot still runs.
        bool validLayerTarget(unsigned owner, unsigned slot, unsigned index) const
        {
            const mod::Target& d = m_slot[owner][slot].targets[index];
            return d.layer != 0 && d.layer < layerCount && owner < m_count && (index == 0 || d.depth != 0) && d.param < layerWordEnd;
        }
        bool anyTarget(unsigned owner, unsigned slot) const
        {
            for(unsigned k = 0; k < mod::targetCount; ++k) if(validTarget(owner, slot, k) || validLayerTarget(owner, slot, k)) return true;
            return false;
        }
        // The 14-bit depth of a target: target 0 the slot's smoothed depth word, a further target its own |depth| in knob
        // steps (not smoothed, not lockable); the sign of either is inverted() (target 0: setPrimaryInvert).
        int32_t depthOf(unsigned track, unsigned slot, unsigned index) const
        {
            if(index == 0) return depthWord(track, slot);
            const int8_t d = m_slot[track][slot].targets[index].depth;
            return int32_t(d < 0 ? -d : d) * int32_t(knobScale);
        }
        bool inverted(unsigned track, unsigned slot, unsigned index) const { return m_slot[track][slot].targets[index].depth < 0; }
        uint16_t depthWord(unsigned track, unsigned slot) const { return smoothedRef(track, slotWordBase(slot) + 1); }
        uint16_t mixWord(unsigned track, unsigned slot) const { return smoothedRef(track, slotWordBase(slot) + 2); }
        uint16_t smoothedRef(unsigned track, unsigned param) const
        { return isNodeParam(param) ? m_nWord[track][param - nodeBase] : param < wordCount ? m_smooth[track][param] : m_xSmooth[track][param - wordCount]; }
        uint16_t& smoothRef(unsigned track, unsigned param)
        { return isNodeParam(param) ? m_nWord[track][param - nodeBase] : param < wordCount ? m_smooth[track][param] : m_xSmooth[track][param - wordCount]; }
        uint16_t& effectiveRef(unsigned track, unsigned param)
        { return isNodeParam(param) ? m_nEffective[track][param - nodeBase] : param < wordCount ? m_effective[track][param] : m_xEffective[track][param - wordCount]; }

        // Overlay stage of one slot onto the smoothed bank (saving each written word for the restore), and its undo.
        using Saved = std::array<uint16_t, maxTrackCount * slotCount * mod::targetCount>;
        static size_t savedIndex(unsigned track, unsigned slot, unsigned index) { return (track * slotCount + slot) * mod::targetCount + index; }
        void applyOverlay(unsigned track, unsigned slot, Saved& saved)
        {
            const mod::Slot& s = m_slot[track][slot];
            for(unsigned k = 0; k < mod::targetCount; ++k)
            {
                if(!validTarget(track, slot, k) || isVirtualParam(s.targets[k].param)) continue;
                const unsigned dt = destTrackOf(track, s.targets[k]);
                if(isNodeParam(s.targets[k].param)) m_nodeMaskNext[dt] |= uint64_t(1) << (s.targets[k].param - nodeBase);
                uint16_t& w = smoothRef(dt, s.targets[k].param);
                saved[savedIndex(track, slot, k)] = w;
                w = slotOverlay(track, slot, k, w);
            }
        }
        // The overlay of one slot's target onto a source word: the Lfo type mixes its two shapes with the MIX word (the
        // recovered law); a typed slot (M2+) applies the output the target picks (X or Y). The depth is the target's
        // (depthOf); an inverted target negates the outputs first.
        uint16_t slotOverlay(unsigned track, unsigned slot, unsigned index, uint16_t source) const
        {
            const mod::Slot& s = m_slot[track][slot];
            const int32_t sign = inverted(track, slot, index) ? -1 : 1;
            const int32_t D = depthOf(track, slot, index);
            if(mod::typed(s)) return mod::overlay(source, D, sign * mod::out(s, s.targets[index].output));
            return MdLfo::overlay(source, D, mixWord(track, slot), sign * mod::out(s, 0), sign * mod::out(s, 1));
        }
        // The overlay-law delta of one target at this moment, without a source word: what slotOverlay would add to it before the clamp.
        int32_t virtualDelta(unsigned track, unsigned slot, unsigned index) const
        {
            const mod::Slot& s = m_slot[track][slot];
            const int32_t sign = inverted(track, slot, index) ? -1 : 1, D = depthOf(track, slot, index);
            if(mod::typed(s)) return (sign * mod::out(s, s.targets[index].output) * D) >> 14;
            const int32_t M = mixWord(track, slot), x = ((MdLfo::mixFull - M) * sign * mod::out(s, 0) - M * sign * mod::out(s, 1)) >> 14;
            return (x * D) >> 14;
        }
        void restoreOverlay(unsigned track, unsigned slot, const Saved& saved)
        {
            for(unsigned k = mod::targetCount; k-- > 0;)
            {
                if(!validTarget(track, slot, k) || isVirtualParam(m_slot[track][slot].targets[k].param)) continue;
                const mod::Target& d = m_slot[track][slot].targets[k];
                smoothRef(destTrackOf(track, d), d.param) = saved[savedIndex(track, slot, k)];
            }
        }

        std::array<std::array<mod::Slot, slotCount>, maxTrackCount> m_slot{};
        std::array<uint8_t, maxTrackCount> m_velocity = [] { std::array<uint8_t, maxTrackCount> a{}; a.fill(127); return a; }();
        using ExtraBank = std::array<std::array<uint16_t, extraWordCount>, maxTrackCount>;
        ExtraBank m_xTarget{}, m_xSmooth{}, m_xEffective{};
        unsigned m_count = trackCount;
        Bank m_target{}, m_smooth{}, m_effective{};
        std::array<std::array<uint16_t, nodeWordCount>, maxTrackCount> m_nWord{}, m_nEffective{};   // the node bank: base word (also the overlay target), effective word
        std::array<uint64_t, maxTrackCount> m_nodeMask{}, m_nodeMaskNext{};
        std::array<std::array<int32_t, 2>, maxTrackCount> m_travel{};
        uint32_t m_tempo = 120u * 24u;
    };
}
