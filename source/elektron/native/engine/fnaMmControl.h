#pragma once

// The Monomachine's CPU side of the track chain: how a knob, a note or the tempo becomes the words the DSP program reads from the track block
// Y(B+n) / X(B+n) (docs/MACHINES.md (MM CPU side of the track chain (review record)), docs/MACHINES.md (Monomachine track chain and effects (OS 1.32b)) section 3). Independent code written from recorded behaviour of the original
// (OS 1.32b, CPU emulated, one value at a time; no firmware code or table is in this repository).
//
// What is here:
//  * the knob law of every page word (AMP, FLT, EFX, the SYN page, the track level): word = knob << 16, nothing else;
//  * the control clock: a smoothing tick every 256 frames, `s = (3 s + target) >> 2` on every smoothed word, publication to the DSP about
//    32 frames after the tick (two 16-frame chain blocks);
//  * the tempo words (T = 24 * BPM clamped to 720..7200 in Y(B+$2a), the hold unit floor(2^23 / T) in Y(B+$23)) and the note law
//    (pitch word = floor(note * 2048 / 12) in Y(B+$29)).
// The three LFOs of a track (fnaMmLfo.h) are run by MmTrackControl: they ramp a modulation amount that is added to their destination word.
// Mod 4 of the one slot model (docs/MIXER.md (Modulators) "One slot model", FNA, not Monomachine-exact): one typed modulator slot (fnaMod.h: the
// LFO model of the extra LFOs or the XY Animator) with up to four targets among the track's own smoothed words, ticked every 384 frames as the MD's
// slots are, added after the three LFOs with the MD overlay law scaled to the 24-bit word.
// The perfect generator (2026-11-08): Mod 2 and Mod 3 host a free type too (three typed slots, index 0 = Mod 2 .. 2 = Mod 4; the projection holds the hardware LFO 2 / 3
// of a slot that names a free type off). A target may name a layer word (layer 1..3 = layer 2..4 of a Layers track): it does not move the track's words; the engine reads
// layerOverlay() for that layer's lane (the MD overlay law and depth, as an MD-chain slot's layer target).
//
// Time is counted in 16-frame chain blocks (blockFrames), the unit the DSP program runs in; every period below is a multiple of it.

#include "fnaMmEnvelope.h"
#include "fnaMmLfo.h"
#include "fnaMod.h"
#include "fnaNodeMod.h"

#include <array>
#include <cstdint>

namespace fna
{
    namespace mmcpu
    {
        constexpr int blockFrames = 16;
        constexpr int tickFrames = 256;                      // smoother period (observed 255..257 frames per tick, mean 256.0)
        constexpr int tickBlocks = tickFrames / blockFrames; // 16
        constexpr int publishBlocks = 2;                     // tick to DSP: observed 30..32 frames, modelled as two chain blocks
        constexpr int minTempo = 720, maxTempo = 7200;       // T = 24 * BPM, 30..300 BPM

        // Smoothed words of a track, in the order of their position in the CPU block (the SYN page and the level are the words around the
        // page words; the index is `Word`, the DSP address is Y(B + yAddress(i))).
        constexpr int pageWords = 24;      // AMP 0..7, FLT 8..15, EFX 16..23 = Y(B+0 .. B+$17)
        constexpr int synWords = 8;        // Y(B+$2c .. B+$33)
        constexpr int smoothedWords = pageWords + synWords + 2;   // + the pitch-modulation centre Y(B+$1e) and the track level Y(B+$1f)
        constexpr int wordPitchMod = pageWords + synWords;        // Y(B+$1e): the tune/pitch modulation centre (knob 64)
        constexpr int wordLevel = pageWords + synWords + 1;       // Y(B+$1f): the track (kit) level, CC 7

        // The DSP address (offset from the track block) of smoothed word `i`.
        constexpr int yAddress(const int i)
        {
            return i < pageWords ? i : i < pageWords + synWords ? 0x2c + (i - pageWords) : i == wordPitchMod ? 0x1e : 0x1f;
        }

        // Knob law: one 0..127 knob is the DSP word `knob << 16` once it has settled (the smoother approaches it from below, see below).
        constexpr int32_t knobWord(const int knob) { return int32_t(knob) << 16; }
        // The smoother's step: floor((3 s + target) / 4), exactly (rising knobs settle 3 below the target, falling ones on it).
        constexpr int32_t smoothStep(const int32_t s, const int32_t target) { return int32_t((3 * int64_t(s) + target) >> 2); }

        // Tempo words. `tempo` = round(24 BPM) clamped to 720..7200 is Y(B+$2a) (the delay's tempo sync and the pitch glide's rate gain), the
        // hold unit Y(B+$23) is floor(2^23 / T): a hold of `h` knob steps lasts a multiple of it.
        constexpr int32_t tempoWord(const double bpm)
        {
            const double t = bpm * 24.0 + 0.5;
            const int32_t i = t < double(minTempo) ? minTempo : t > double(maxTempo) ? maxTempo : int32_t(t);
            return i < minTempo ? minTempo : i > maxTempo ? maxTempo : i;
        }
        constexpr int32_t clampTempo(const int32_t t) { return t < minTempo ? minTempo : t > maxTempo ? maxTempo : t; }
        constexpr int32_t holdUnit(const int32_t tempo) { return (1 << 23) / clampTempo(tempo); }

        // Note law: the pitch word (2048 steps per octave, 170.67 per semitone) of a MIDI note 0..127 is floor(note * 2048 / 12).
        constexpr int32_t notePitch(const int note) { return int32_t(note) * 2048 / 12; }
    }

    // One track's CPU words and their clock. Fixed size, no allocation, deterministic. Call `beginBlock()` once before each 16-frame chain block, then
    // read `word(i)` (the value the DSP sees during that block).
    //
    // The CPU runs a "pass" every 32 frames (two chain blocks; `pass` below). Pass i (counted from reset) does, in this order:
    //   A  the effective words = smoothed words + the LFO amounts (clamped); these are what the DSP reads until the next pass;
    //   B  even i: the LFO interlace gates and ramps (M += D);
    //   C  i % 8 == 0: the LFO clock (phase, wave, new ramp step), servicing a pending trigger;
    //   D  i % 8 == 1: the smoother step (3/4 old + 1/4 target) of every word that no LFO modulates.
    // A word that an LFO targets (page and destination set, whatever its depth) is not smoothed: it follows its knob at once. A note on sets every
    // word to its knob (no smoothing) and restarts the trigger-mode LFOs at the next clock.
    class MmTrackControl
    {
    public:
        MmTrackControl() { reset(); }

        // The LFOs run on: the original's belong to the track, no machine or kit change touches their phases or random generators (mdmm, demo patterns 50, 57
        // and 59 against OS 1.32b: tracks with one sound and a random pitch per trig played in unison when the generators started afresh together).
        void reset()
        {
            for(int i = 0; i < mmcpu::smoothedWords; ++i) m_target[size_t(i)] = m_smoothed[size_t(i)] = m_published[size_t(i)] = 0;
            m_target[size_t(mmcpu::wordPitchMod)] = m_smoothed[size_t(mmcpu::wordPitchMod)] = m_published[size_t(mmcpu::wordPitchMod)] = mmcpu::knobWord(64);
            m_block = 0;
            m_pending = false;
            for(auto& l : m_lfo) l.p = mmlfo::Params{};
            m_lfoKnobs.fill(mmlfo::Params{});
            for(size_t k = 0; k < modSlots; ++k)
            {
                m_modCfg[k] = ModConfig{};
                m_mod[k] = mod::Slot{};
                m_mod[k].type = mod::Type::Lfo; m_mod[k].seed = modSeed - uint32_t(modSlots - 1 - k);
                mod::reset(m_mod[k]);
                m_modLive[k] = false;
                m_trigVelocity[k] = 127;
            }
            m_assign.fill(Assign{});
            m_source.fill(0);
        }

        void setTempo(const int32_t tempoWord) { m_tempo = mmcpu::clampTempo(tempoWord); }
        [[nodiscard]] int32_t tempo() const { return m_tempo; }

        // A knob moves (0..127): the target is the knob word; the word follows it on the next ticks (at once when an LFO targets it).
        void setKnob(const int index, const int knob)
        {
            const size_t k = size_t(index);
            m_target[k] = mmcpu::knobWord(knob < 0 ? 0 : knob > 127 ? 127 : knob);
            if(modulated(index)) m_smoothed[k] = m_target[k];
        }
        // Settles a word at the knob at once (a loaded kit, tests).
        void settleKnob(const int index, const int knob)
        {
            const int32_t w = mmcpu::knobWord(knob < 0 ? 0 : knob > 127 ? 127 : knob);
            m_target[size_t(index)] = m_smoothed[size_t(index)] = m_published[size_t(index)] = w;
        }

        void setLfo(const int lfo, const mmlfo::Params& params) { m_lfo[size_t(lfo)].p = m_lfoKnobs[size_t(lfo)] = params; }
        [[nodiscard]] const MmLfo& lfo(const int i) const { return m_lfo[size_t(i)]; }
        MmLfo& lfoState(const int i) { return m_lfo[size_t(i)]; }

        // Mod 4 (the typed slot). type 0 = the LFO model of the extra LFOs (shapes, mode, sync, slew, mix of its two shapes), 1 = the XY Animator
        // (shape, size, rotation, play, sync); speed, depth and mix are knobs 0..127. Target 0's depth is `depth` with the sign `invert`; targets
        // 1..3 carry their own signed depth (-127..127, 0 = off). A target names a smoothed word 0..32 (AMP, FLT, EFX page words, the SYN words, the
        // pitch-modulation centre), 255 = none; `output` picks X or Y of the Animator. A target is live with a word and a depth other than 0.
        struct ModTarget
        {
            uint8_t word = 255; int8_t depth = 0; uint8_t output = 0; uint8_t layer = 0;   // layer 1..3: word is a layer word 0..18 (the lane's, not the track's)
            bool operator==(const ModTarget& o) const { return word == o.word && depth == o.depth && output == o.output && layer == o.layer; }
        };
        struct ModConfig
        {
            uint8_t type = 0, shape1 = 0, shape2 = 1, mode = 1, sync = 0, slew = 0, shape = 3, size = 100, play = 0;
            uint16_t rotation = 0;
            uint8_t speed = 64, depth = 0, mix = 30;
            bool invert = false;
            mod::envelope::Fields env{};   // type 2, the Envelope (play = its restart mode)
            mod::mseg::Fields mseg{};      // type 3, the MSEG (play = its restart mode, sync != 0 = beat time)
            mod::chaos::Fields chaos{};    // type 4, the Chaos (play = its restart mode)
            std::array<ModTarget, mod::targetCount> targets{};
            bool operator==(const ModConfig& o) const
            {
                return type == o.type && shape1 == o.shape1 && shape2 == o.shape2 && mode == o.mode && sync == o.sync && slew == o.slew && shape == o.shape &&
                       size == o.size && play == o.play && rotation == o.rotation && speed == o.speed && depth == o.depth && mix == o.mix && invert == o.invert &&
                       env == o.env && mseg == o.mseg && chaos == o.chaos && targets == o.targets;
            }
            bool operator!=(const ModConfig& o) const { return !(*this == o); }
        };
        static constexpr uint32_t modSeed = 3;             // the extra LFO 2's own random words (ExtraLfo::reset(2)): Mod 4 is the track's extra slot 2 (Mod 2 and 3 take 1 and 2)
        static constexpr size_t modSlots = 3;              // Mod 2, Mod 3, Mod 4
        static constexpr int layerWordEnd = 19;            // a layer target's words 0..18 (docs/MULTI.md)
        static constexpr uint32_t modTickPasses = 12;      // 12 passes of 32 frames = the MD regular pass (384 frames), the clock the slot types are written for
        static constexpr int modWordCount = mmcpu::wordPitchMod + 1;   // 0..32 are addressable (the track level is the mixer's)
        // Settings of the slot; a changed type boots the new state, the same settings change nothing. Allocation-free.
        void setMod(const ModConfig& c) { setMod(modSlots - 1, c); }
        void setMod(const size_t slot, const ModConfig& c)
        {
            if(slot >= modSlots || c == m_modCfg[slot]) return;
            m_modCfg[slot] = c;
            mod::Slot& m_mod = this->m_mod[slot];
            const mod::Type type = c.type == 4 ? mod::Type::Chaos : c.type == 3 ? mod::Type::Mseg : c.type == 2 ? mod::Type::Envelope : c.type == 1 ? mod::Type::Animator : mod::Type::Lfo;
            if(m_mod.type != type)
            {
                m_mod = mod::Slot{};
                m_mod.type = type; m_mod.seed = modSeed - uint32_t(modSlots - 1 - slot);
                mod::reset(m_mod);
            }
            mod::setNoteGated(m_mod, true);   // an MM track has a note off: the gate of the Envelope and the MSEG lasts to it (MmMachine::noteOff, releaseTrig)
            if(type == mod::Type::Chaos)
            {
                m_mod.retrig = c.play;
                mod::chaos::apply(m_mod.p.data(), c.chaos);
                mod::service(m_mod);   // places the system and publishes the point as it is
            }
            else if(type == mod::Type::Mseg)
            {
                m_mod.retrig = c.play; m_mod.sync = c.sync;
                mod::mseg::apply(m_mod.p.data(), c.mseg);
                mod::service(m_mod);   // publish the level as it is
            }
            else if(type == mod::Type::Envelope)
            {
                m_mod.retrig = c.play;
                mod::envelope::apply(m_mod.p.data(), c.env);
                mod::service(m_mod);   // publish the level as it is
            }
            else if(type == mod::Type::Animator)
            {
                m_mod.retrig = c.play; m_mod.sync = c.sync;
                m_mod.p[mod::animator::shape] = c.shape; m_mod.p[mod::animator::size] = c.size; m_mod.p[mod::animator::rotation] = c.rotation;
                mod::service(m_mod);   // the new shape at the current phase
            }
            else
            {
                ExtraLfo& x = m_mod.s.lfo;
                x.setShape(0, c.shape1); x.setShape(1, c.shape2); x.setMode(c.mode); x.setSync(c.sync); x.setSlew(c.slew);
            }
            m_modLive[slot] = false;
            for(unsigned k = 0; k < mod::targetCount; ++k) if(modTargetLive(slot, k) || layerTargetLive(slot, k)) m_modLive[slot] = true;
        }
        [[nodiscard]] const ModConfig& modConfig() const { return m_modCfg[modSlots - 1]; }
        [[nodiscard]] const ModConfig& modConfig(const size_t slot) const { return m_modCfg[slot]; }
        // The free nodes of the modular chain (docs/MODULAR-CHAIN.md section 5, C4; fnaNodeMod.h): Mod 4 may name a node knob (word 40 + 8 * slot + knob). What it adds to
        // that knob's 14-bit grid word (128 * grid value) at the last pass, and the mask of the knobs a live target moves; the engine adds it to the node's base word.
        [[nodiscard]] int32_t nodeDelta(const unsigned n) const { return n < nodemod::wordCount ? m_nodeDelta[n] : 0; }
        [[nodiscard]] uint64_t nodeMask() const { return m_nodeMask; }
        [[nodiscard]] const mod::Slot& modSlot() const { return m_mod[modSlots - 1]; }
        [[nodiscard]] const mod::Slot& modSlot(const size_t slot) const { return m_mod[slot]; }
        // A layer target (layer 1..3) of slot `slot`, target `k`: live, and the lane word `source` (0..16383, 128 x knob) moved by it with the MD overlay law and depth.
        [[nodiscard]] bool layerTargetLive(const size_t slot, const unsigned k) const
        {
            const ModTarget& t = m_modCfg[slot].targets[k];
            return t.layer > 0 && t.layer < 4 && t.word < layerWordEnd && (k == 0 ? m_modCfg[slot].depth > 0 : t.depth != 0);
        }
        [[nodiscard]] uint16_t layerOverlay(const size_t slot, const unsigned k, const uint16_t source) const
        {
            const ModConfig& c = m_modCfg[slot];
            const ModTarget& t = c.targets[k];
            const int32_t D = (k == 0 ? int32_t(c.depth) : int32_t(t.depth < 0 ? -t.depth : t.depth)) * 128;
            const int32_t sign = (k == 0 ? c.invert : t.depth < 0) ? -1 : 1;
            const mod::Slot& s = m_mod[slot];
            if(mod::typed(s)) return mod::overlay(source, D, sign * mod::out(s, t.output));
            return MdLfo::overlay(source, D, int32_t(c.mix) * 128, sign * mod::out(s, 0), sign * mod::out(s, 1));
        }

        // A note on: the trigger-mode LFOs restart at the next clock. (The words do NOT jump to their knobs: that only happens on the first note after a kit
        // load in the original, see settleAll().)
        // The Envelope's peak takes the velocity of the trig that raised the pending flag: a second trig before the service merges into it and keeps that
        // first velocity (review D3, 2026-11-01: a chord or flam used to give the first hit the second's velocity).
        void trigger()
        {
            for(size_t k = 0; k < modSlots; ++k) { if(!mod::pending(m_mod[k])) m_trigVelocity[k] = m_source[4]; mod::trigger(m_mod[k], mod::Trig::NoteOn); }
            m_pending = true;
        }
        // The sequencer's pattern started (MSEG restart mode Pattern), and the note off (the gate of the Envelope and the MSEG ends).
        void patternStart() { for(auto& m : m_mod) mod::trigger(m, mod::Trig::PatternStart); }
        void noteOff() { for(auto& m : m_mod) mod::release(m); }
        // Every word (but the pitch-modulation centre) at its knob at once: a loaded kit and the first note after it, a voice that starts with the track's words.
        void settleAll()
        {
            for(int i = 0; i < mmcpu::smoothedWords; ++i)
                if(i != mmcpu::wordPitchMod) m_smoothed[size_t(i)] = m_target[size_t(i)];
        }
        // Test access: a word's smoothed value as the firmware shows it after a rising edit.
        void settleWord(const int index, const int32_t word) { m_target[size_t(index)] = m_smoothed[size_t(index)] = m_published[size_t(index)] = word; }

        // The assign slots (kit ASSIGN, six sources x two rows; docs/MACHINES.md (MM CPU side of the track chain (review record))): the amount a source adds to a page word is `value * add * 1024`
        // (PTCH: `value * add * range * 2`), applied in the slot order 0..11 before the LFOs, clamped like them. Sources 0..3 are the joystick (right,
        // left, up, down: 0..127), 4 the note's velocity, 5 its key (the note number); the value of a source stays until it changes.
        struct Assign
        {
            uint8_t page = 0, dest = 0;
            int8_t add = 0;
            bool operator==(const Assign& o) const { return page == o.page && dest == o.dest && add == o.add; }
        };
        void setAssign(const int slot, const Assign& a) { m_assign[size_t(slot)] = a; }
        void setSource(const int source, const int value) { m_source[size_t(source)] = value < 0 ? 0 : value > 127 ? 127 : value; }
        [[nodiscard]] static constexpr int assignSlots() { return 12; }

        // The smoothed word index an LFO destination (page, dest) names, or -1.
        static int destinationWord(const mmlfo::Params& p)
        {
            switch(p.page)
            {
            case mmlfo::Ptch: return mmcpu::wordPitchMod;
            case mmlfo::Syn: return mmcpu::pageWords + (p.dest & 7);
            case mmlfo::Amp: case mmlfo::Flt: case mmlfo::Efx: return (p.page - mmlfo::Amp) * 8 + (p.dest & 7);
            default: return -1;
            }
        }
        [[nodiscard]] bool modulated(const int index) const
        {
            for(const auto& l : m_lfo) if(destinationWord(l.p) == index) return true;
            return false;
        }

        // Whether the words move with time while the voice is silent: an LFO with a destination and a depth, or a live Mod 4 target (TASKS 17). Only then
        // does the silent voice's control keep its clock (MmMachineCandidate::idleControl); an unmodulated track's control stands still as before.
        [[nodiscard]] bool runsWhileSilent() const
        {
            for(const bool live : m_modLive) if(live) return true;
            for(const auto& l : m_lfo) if((destinationWord(l.p) >= 0 || (l.p.page >= mmlfo::Lfo1 && l.p.page <= mmlfo::Lfo3)) && l.p.depth != 0) return true;
            return false;
        }

        void beginBlock()
        {
            if((m_block & 1u) == 0) pass(m_block >> 1);
            ++m_block;
        }

        // The word the DSP program reads (Y(B + mmcpu::yAddress(index))).
        [[nodiscard]] int32_t word(const int index) const { return m_published[size_t(index)]; }
        [[nodiscard]] int32_t smoothed(const int index) const { return m_smoothed[size_t(index)]; }
        [[nodiscard]] int32_t target(const int index) const { return m_target[size_t(index)]; }
        [[nodiscard]] uint32_t block() const { return m_block; }

    private:
        // A positive amount clamps at $7effff, a negative one at 0, zero leaves the word (the original's order of tests).
        static void addClamped(int32_t& v, const int32_t amount)
        {
            if(amount > 0) v = int32_t(int64_t(v) + amount > mmlfo::maxWord ? mmlfo::maxWord : v + amount);
            else if(amount < 0) v = int32_t(int64_t(v) + amount < 0 ? 0 : v + amount);
        }
        // An LFO whose PAGE is LFO 1..3 moves a value of that LFO: what it adds to a knob it adds here, an enumeration moves over its whole range at full
        // depth. FNA's own reading of the page: the original's was not recorded. LFOs that name no such page run as before, bit for bit.
        void modulateLfos()
        {
            const auto names = [](const mmlfo::Params& p) { return p.page >= mmlfo::Lfo1 && p.page <= mmlfo::Lfo3 && p.depth != 0; };
            bool any = false;
            for(const auto& p : m_lfoKnobs) any = any || names(p);
            if(!any) return;
            constexpr std::array<int, 8> count{9, 8, 5, 11, 7, 128, 128, 128};
            std::array<std::array<int, 8>, 3> add{};
            for(size_t k = 0; k < m_lfo.size(); ++k)
            {
                const auto& p = m_lfoKnobs[k];
                if(!names(p)) continue;
                if(m_pending) m_lfo[k].pending();
                add[size_t(p.page - mmlfo::Lfo1)][p.dest & 7] += m_lfo[k].amount() >> 16;
            }
            for(size_t k = 0; k < m_lfo.size(); ++k)
            {
                const auto moved = [&](const uint8_t knob, const size_t i)
                { return uint8_t(std::clamp(int(knob) + (count[i] == 128 ? add[k][i] : add[k][i] * count[i] / 128), 0, count[i] - 1)); };
                const auto& from = m_lfoKnobs[k];
                m_lfo[k].p = {moved(from.page, 0), moved(from.dest, 1), moved(from.trig, 2), moved(from.wave, 3), moved(from.mult, 4), moved(from.speed, 5),
                              moved(from.interlace, 6), moved(from.depth, 7)};
            }
        }
        void pass(const uint32_t i)
        {
            modulateLfos();
            // A: effective words
            m_published = m_smoothed;
            for(int slot = 0; slot < assignSlots(); ++slot)
            {
                const Assign& a = m_assign[size_t(slot)];
                if(a.add == 0 || a.page > mmlfo::Efx) continue;
                mmlfo::Params probe; probe.page = a.page; probe.dest = a.dest;
                const int w = destinationWord(probe);
                const int32_t value = m_source[size_t(slot / 2)];
                const int32_t amount = a.page == mmlfo::Ptch ? value * a.add * mmlfo::ptchRange[a.dest & 7] * 2 : value * a.add * 1024;
                addClamped(m_published[size_t(w)], amount);
            }
            for(auto& l : m_lfo)
            {
                const int w = destinationWord(l.p);
                if(w < 0) continue;
                if(m_pending) l.pending();
                addClamped(m_published[size_t(w)], l.amount());
            }
            m_nodeDelta.fill(0); m_nodeMask = 0;
            // Mod 2..4: a pending trig is serviced on the next pass; the live targets add after the LFOs (slot order, then index order, a clamp after each).
            for(size_t s = 0; s < modSlots; ++s)
            {
                mod::Slot& m = m_mod[s];
                if(mod::pending(m)) { if(m.type == mod::Type::Envelope) m.p[mod::envelope::velocity] = m_trigVelocity[s]; mod::service(m); }
                if(m_modLive[s])
                    for(unsigned k = 0; k < mod::targetCount; ++k)
                        if(modTargetLive(s, k))
                        {
                            const uint8_t w = m_modCfg[s].targets[k].word;
                            if(nodemod::isNodeParam(w)) { const unsigned n = w - nodemod::firstParam; m_nodeDelta[n] += modAmount(s, k) >> 9; m_nodeMask |= uint64_t(1) << n; }
                            else addClamped(m_published[size_t(w)], modAmount(s, k));
                        }
            }
            // B, C
            if((i & 1u) == 0) for(auto& l : m_lfo) l.evenPass(m_tempo);
            if((i & 7u) == 0)
            {
                for(auto& l : m_lfo) l.clock(m_tempo, mmcpu::tickBlocks, m_pending);
                m_pending = false;
            }
            // Mod 4's clock: every 384 frames (time moves when nobody listens too, so a target added later meets the phase of a slot that ran all along)
            if(i % modTickPasses == 0)
                for(size_t s = 0; s < modSlots; ++s)
                {
                    mod::Slot& m = m_mod[s];
                    m.p[mod::lfo::speedWord] = int32_t(m_modCfg[s].speed) * 128;
                    const mod::Clock clock{uint32_t(m_tempo), modTickPasses * 2 * mmcpu::blockFrames};
                    if(mod::typed(m) && !m_modLive[s]) mod::advance(m, clock);
                    else mod::tick(m, clock, 0);
                }
            // D
            if((i & 7u) == 1)
                for(int w = 0; w < mmcpu::smoothedWords; ++w)
                {
                    if(!modulated(w)) m_smoothed[size_t(w)] = mmcpu::smoothStep(m_smoothed[size_t(w)], m_target[size_t(w)]);
                    else m_smoothed[size_t(w)] = m_target[size_t(w)];
                }
        }

        bool modTargetLive(const size_t s, const unsigned k) const
        {
            const ModTarget& t = m_modCfg[s].targets[k];
            return t.layer == 0 && (t.word < modWordCount || nodemod::isNodeParam(t.word)) && (k == 0 ? m_modCfg[s].depth > 0 : t.depth != 0);
        }
        // The amount target k adds: the MD overlay law (x * D) >> 14 on the 14-bit scale (D = 128 * depth), then scaled to the 24-bit word (<< 9:
        // full depth and a full output move the word by 127 << 16, the whole knob range). The LFO model mixes its two shapes with the mix knob as
        // MdLfo::overlay does; the Animator gives the output the target picks. A negative depth (target 0: invert) negates the output.
        int32_t modAmount(const size_t s, const unsigned k) const
        {
            const ModConfig& c = m_modCfg[s];
            const mod::Slot& m = m_mod[s];
            const ModTarget& t = c.targets[k];
            const int32_t depth = k == 0 ? int32_t(c.depth) : int32_t(t.depth < 0 ? -t.depth : t.depth);
            const bool negative = k == 0 ? c.invert : t.depth < 0;
            int32_t x;
            if(mod::typed(m)) x = mod::out(m, t.output);
            else
            {
                const int32_t M = int32_t(c.mix) * 128;
                x = ((MdLfo::mixFull - M) * mod::out(m, 0) - M * mod::out(m, 1)) >> 14;
            }
            if(negative) x = -x;
            return ((x * (depth * 128)) >> 14) * 512;
        }

        std::array<int32_t, nodemod::wordCount> m_nodeDelta{};
        uint64_t m_nodeMask = 0;
        std::array<int32_t, mmcpu::smoothedWords> m_target{}, m_smoothed{}, m_published{};
        std::array<MmLfo, 3> m_lfo{};
        std::array<mmlfo::Params, 3> m_lfoKnobs{};   // as they are set; m_lfo[].p is what plays (modulateLfos)
        std::array<ModConfig, modSlots> m_modCfg{};
        std::array<mod::Slot, modSlots> m_mod{};
        std::array<bool, modSlots> m_modLive{};
        std::array<Assign, 12> m_assign{};
        std::array<int32_t, 6> m_source{};
        int32_t m_tempo = 2880;
        uint32_t m_block = 0;
        bool m_pending = false;
        std::array<int32_t, modSlots> m_trigVelocity{127, 127, 127};   // the source-4 velocity latched by the trig that raised each modulator's pending flag (D3)
    };

    // The CPU side of the multi envelope (docs/MACHINES.md (MM CPU side of the track chain (review record))): NRPN `$40..$43` set ATK, DEC, SUS and REL as `knob << 16` at once (no smoother), a note on the
    // multi-trig channel writes mailbox 1 and its note off mailbox 2; the DSP steps the envelope once per 16-frame block (MmMultiEnvelope) and its level scales the
    // track. The kit default (ATK 0, DEC 0, SUS 127, REL 127) leaves the level at `$7fffff` until a multi-trig note arrives, which is why normal play never hears it.
    class MmMultiControl
    {
    public:
        static constexpr std::array<uint8_t, 4> defaults = {0, 0, 127, 127};
        void setKnob(const int index, const int knob) { m_word[size_t(index)] = int32_t(knob < 0 ? 0 : knob > 127 ? 127 : knob) << 16; }
        void note(const bool on) { m_env.mailbox = on ? 1 : 2; }
        // Back to fully open (level $7fffff) with the knobs kept: a released envelope (a multi-trig note ended) opens again at the track's next ordinary trig.
        void open() { m_env = MmMultiEnvelope{}; }
        // Steps one chain block and returns the level the chain multiplies with.
        int32_t step() { m_env.step(m_word[0], m_word[1], m_word[2], m_word[3]); return m_env.level; }
        [[nodiscard]] const MmMultiEnvelope& envelope() const { return m_env; }
        [[nodiscard]] int32_t word(const int index) const { return m_word[size_t(index)]; }
        void reset() { *this = MmMultiControl{}; }
    private:
        std::array<int32_t, 4> m_word = {0, 0, 127 << 16, 127 << 16};
        MmMultiEnvelope m_env;
    };
}
