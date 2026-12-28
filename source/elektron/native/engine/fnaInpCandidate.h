#pragma once

#include "fnaTrxArith.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // Independent implementation of the six external-input machines INP-GA, INP-GB, INP-FA, INP-FB, INP-EA and INP-EB
    // (original ids 80..85), written from the arithmetic specified in docs/DSP-MD.md (INP external-input machines (INP-GA, GB, FA, FB, EA, EB) machine review): words of 24 bits, accumulators of 56
    // bits held in an int64 (wrapping like the original), a data limiter wherever an accumulator becomes a word.
    //
    // Three routines, each in an "A" and a "B" form that differ only in the input channel (left or right):
    //   G  input gate: gain, peak follower, hysteresis gate with attack ramp, hold counter and a half-rate exponential release;
    //      the output is the input times the gate level.
    //   F  gate-steered filter: the same gate logic steers the cutoff index of a resonant four-pole low-pass cascade;
    //      there is no amplitude gate.
    //   E  triggered envelope filter: the same filter with the cutoff index from a note-triggered hold and linear fall, and
    //      an amplitude envelope (ramp, hold, half-rate exponential decay) multiplying the filtered input.
    //
    // The machine reads one 32-frame block of the host input per call (the window the host path delivers, see
    // docs/DSP-MD.md (INP external-input machines (INP-GA, GB, FA, FB, EA, EB) machine review) "Input timing"), one channel of it. All state lives in a record of 24-bit words whose indices are the
    // original's word offsets, so that a machine change leaves the same stale words the original leaves. The CPU's control
    // words y1..y8 are kept apart (`Raw`) because the track owns them.
    //
    // Quirks kept on purpose (docs/DSP-MD.md (INP external-input machines (INP-GA, GB, FA, FB, EA, EB) machine review), "Quirks"): the filter's window selector is never written (the rising window is
    // always used by reachable states); F reads the resonance offset tables with the previous block's resonance word; the
    // exponential recursions of G (release) and E (decay) feed back with a one-sample delay, so their factor acts once per
    // two samples; the cascade is software-pipelined (two outputs of a block come from the other half of the cascade); the
    // filter coefficients fade in over the first block after a machine change; a note re-arms E's envelopes only.
    //
    // No allocation, no locks. The tables are borrowed (fnaInpTables.h).
    class InpCandidate
    {
    public:
        static constexpr size_t blockLength = 32;
        static constexpr size_t recordWords = 0x22;          // word offsets 0x00..0x21 of the original record
        static constexpr size_t effectiveWordCount = 8;
        // The original reads the codec input from a 256-word DMA ring: the 32 frames of a block end 17 frames before the block
        // starts, i.e. the window of the block starting at frame T is [T - 48, T - 17] (docs/DSP-MD.md (INP external-input machines (INP-GA, GB, FA, FB, EA, EB) machine review), "Input timing").
        static constexpr size_t inputLagFrames = 48;

        enum class Kind : uint8_t { Gate, Filter, Envelope };
        enum class Variant : uint8_t { Ga, Gb, Fa, Fb, Ea, Eb };
        static constexpr size_t variantCount = 6, kindCount = 3;
        static constexpr Kind kindOf(const Variant v) { return Kind(uint8_t(v) >> 1); }
        static constexpr bool rightChannel(const Variant v) { return (uint8_t(v) & 1) != 0; }
        // Positional parameters of a kind: G VOL GATE ATCK HLD DEC; F ALEV GATE FATK FHLD FDEC FDPH FFRQ FQ;
        // E ALEV AHLD ADEC FQ FDPH FHLD FDEC FFRQ.
        static constexpr size_t knobCount(const Kind k) { return k == Kind::Gate ? 5 : 8; }

        using Window = std::array<int32_t, blockLength>;     // the 32 input words of the block, 24-bit signed
        using WordBlock = std::array<int32_t, blockLength>;
        using Block = std::array<float, blockLength>;
        using Words = std::array<uint16_t, effectiveWordCount>;   // effective 14-bit words w0..w7, 128 * knob
        using Raw = std::array<int32_t, effectiveWordCount>;      // the CPU words y1..y8
        using Record = std::array<int32_t, recordWords>;

        // Table index ranges the machine can reach: the coefficient families A and B by (cutoff index + offset), the offset
        // families by resonance word, and the three decay families of the CPU writers.
        static constexpr size_t offsetCount = 128;
        static constexpr size_t decayCount = 512, filterAttackCount = 256, filterDecayCount = 256;
        static constexpr size_t filterAttackFirst = 1064, filterDecayFirst = 1164;   // DT index of entry 0
        static constexpr int coefAFirst = -482, coefALast = 2044, coefBFirst = -577, coefBLast = 2041;
        static constexpr size_t coefACount = size_t(coefALast - coefAFirst + 1), coefBCount = size_t(coefBLast - coefBFirst + 1);

        struct Tables
        {
            const int32_t* decay = nullptr;          // DT[0..511] (G DEC by w4 >> 5, E ADEC at 140 + (w2 >> 6))
            const int32_t* filterAttack = nullptr;   // DT[1064..1319]: F FATK by w2 >> 6
            const int32_t* filterDecay = nullptr;    // DT[1164..1419]: F and E FDEC by w >> 6
            const int32_t* offsetA = nullptr;        // 128 words: index offset of family A by resonance word
            const int32_t* offsetB = nullptr;        // 128 words: index offset of family B
            const int32_t* coefA = nullptr;          // coefAFirst..coefALast
            const int32_t* coefB = nullptr;          // coefBFirst..coefBLast
            [[nodiscard]] bool valid() const
            {
                return decay && filterAttack && filterDecay && offsetA && offsetB && coefA && coefB;
            }
        };

        // Record word offsets (the original's Y words).
        static constexpr size_t wGain = 1, wFollower = 0x11, wGate = 0x12, wHold = 0x13, wChannel = 0x10;
        // Per-kind layout of the filter state inside the record.
        //   F: cutoff 0x14, resonance 0x15 (used one block late), previous peak 0x20; filter 0x16..0x1b, selector 0x1c,
        //      coefficient history 0x1d..0x1f.
        //   E: amplitude hold 0x12, filter envelope 0x13, filter hold 0x14, cutoff 0x15, resonance 0x16; filter 0x17..0x1c,
        //      selector 0x1d, history 0x1e..0x20, amplitude gain 0x21.

        // What a track stores: the effective words and the CPU words derived from them with the table source that was
        // current when they were set.
        struct Controls
        {
            Words words{};
            Raw raw{};
        };

        static constexpr int32_t minimumWord = trxArith::minimumWord, maximumWord = trxArith::maximumWord;
        static bool validWord(const int64_t w) { return trxArith::validWord(w); }
        static bool validRaw(const Raw& r) { for(const auto w : r) if(!validWord(w)) return false; return true; }
        static bool validControls(const Controls& c)
        {
            for(const auto w : c.words) if(w > 16383) return false;
            return validRaw(c.raw);
        }

        // ---- control laws (the CPU writers, eight effective 14-bit words) -------------------------------------------------
        // "square" = ((w * w) >> 16) + 2, the hold-block counts.
        //   G: y1 = (w0^2) >> 5; y2 = (w1^2) >> 9; y3 = ((0x3fff - w2)^2 + 0x4000) >> 6; y4 = square(w3); y5 = DT[w4 >> 5]
        //   F: y1 = (w0^2) >> 5; y2 = (w1^2) >> 9; y3 = DTa[w2 >> 6]; y4 = square(w3); y5 = DTd[w4 >> 6];
        //      y6 = (w6 << 9) & 0x1fffe00; y7 = (w5 << 10) - 0x800000; y8 = w7
        //   E: y1 = (w0^2) >> 5; y2 = square(w1); y3 = DT[140 + (w2 >> 6)]; y4 = (w7 << 9) & 0x1fffe00; y5 = square(w5);
        //      y6 = DTd[w6 >> 6]; y7 = (w4 << 10) - 0x800000; y8 = w3
        static bool fromEffectiveWords(const Kind kind, const Words& w, const Tables& t, Raw& out)
        {
            if(!t.valid()) return false;
            for(const auto word : w) if(word > 16383) return false;
            const auto sq = [](const uint32_t x) { return int32_t((x * x) >> 16) + 2; };
            const auto gain = [](const uint32_t x) { return int32_t((x * x) >> 5); };
            Raw r{};
            switch(kind)
            {
            case Kind::Gate:
                r[0] = gain(w[0]);
                r[1] = int32_t((uint32_t(w[1]) * w[1]) >> 9);
                r[2] = int32_t(((0x3fffu - w[2]) * (0x3fffu - w[2]) + 0x4000u) >> 6);
                r[3] = sq(w[3]);
                r[4] = t.decay[w[4] >> 5];
                break;
            case Kind::Filter:
                r[0] = gain(w[0]);
                r[1] = int32_t((uint32_t(w[1]) * w[1]) >> 9);
                r[2] = t.filterAttack[w[2] >> 6];
                r[3] = sq(w[3]);
                r[4] = t.filterDecay[w[4] >> 6];
                r[5] = int32_t((uint32_t(w[6]) << 9) & 0x1fffe00u);
                r[6] = int32_t(uint32_t(w[5]) << 10) - 0x800000;
                r[7] = int32_t(w[7]);
                break;
            case Kind::Envelope:
                r[0] = gain(w[0]);
                r[1] = sq(w[1]);
                r[2] = t.decay[140 + (w[2] >> 6)];
                r[3] = int32_t((uint32_t(w[7]) << 9) & 0x1fffe00u);
                r[4] = sq(w[5]);
                r[5] = t.filterDecay[w[6] >> 6];
                r[6] = int32_t(uint32_t(w[4]) << 10) - 0x800000;
                r[7] = int32_t(w[3]);
                break;
            }
            // The writers' words are signed 24-bit; a 14-bit input never leaves that range (y6/y4 mask only clears low bits).
            for(size_t i = 0; i < r.size(); ++i) r[i] = trxArith::wrap24(r[i]);
            out = r;
            return true;
        }
        // The positional knobs fill w0..w7 in order; the unused tail of the 5-knob kind is zero.
        static Words wordsFromKnobWords(const Kind kind, const std::array<uint16_t, effectiveWordCount>& knobWords)
        {
            Words w{};
            for(size_t i = 0; i < knobCount(kind); ++i) w[i] = knobWords[i];
            return w;
        }
        static bool fromKnobWords(const Kind kind, const Words& words, const Tables& t, Controls& out)
        {
            Controls next;
            next.words = wordsFromKnobWords(kind, words);
            if(!fromEffectiveWords(kind, next.words, t, next.raw)) return false;
            out = next;
            return true;
        }
        // One knob moved (index 0..knobCount-1); the others are kept and the CPU words recomputed.
        static bool setWord(const Kind kind, Controls& c, const size_t index, const uint32_t word, const Tables& t)
        {
            if(index >= knobCount(kind) || word > 16383) return false;
            Words next = c.words;
            next[index] = uint16_t(word);
            return fromKnobWords(kind, next, t, c);
        }
        static bool validKnob(const double knob) { return knob >= 0 && knob <= 127 && knob == double(uint32_t(knob)); }
        static bool fromKnobs(const Kind kind, const std::array<double, effectiveWordCount>& knobs, const Tables& t, Controls& out)
        {
            Words words{};
            for(size_t i = 0; i < knobCount(kind); ++i)
            {
                if(!validKnob(knobs[i])) return false;
                words[i] = uint16_t(uint32_t(knobs[i]) * 128);
            }
            return fromKnobWords(kind, words, t, out);
        }
        // FNA's defaults (not recovered).
        static std::array<double, effectiveWordCount> defaultKnobs(const Kind kind)
        {
            switch(kind)
            {
            case Kind::Gate:     return {32, 20, 8, 24, 64, 0, 0, 0};
            case Kind::Filter:   return {32, 20, 40, 24, 64, 100, 40, 64};
            default:             return {32, 24, 64, 64, 100, 24, 64, 40};
            }
        }

        // ---- lifecycle -----------------------------------------------------------------------------------------------------
        bool prepare(const double sampleRate)
        {
            if(sampleRate != 44100.0) return false;
            m_y = {};
            m_raw = {};
            m_variant = Variant::Ga;
            m_prepared = true;
            return true;
        }
        [[nodiscard]] bool prepared() const { return m_prepared; }
        [[nodiscard]] Variant variant() const { return m_variant; }
        bool setControls(const Raw& raw)
        {
            if(!m_prepared || !validRaw(raw)) return false;
            m_raw = raw;
            return true;
        }
        [[nodiscard]] const Raw& controls() const { return m_raw; }

        // The machine's own init routine: selects the variant (the input channel word), clears the gate level, the filter state
        // words 0x17..0x1c and the amplitude gain 0x21. Every other word is left as it was: the follower, the hold counters,
        // the cutoff and resonance words keep what an earlier machine left there.
        bool init(const Variant variant)
        {
            if(!m_prepared) return false;
            m_variant = variant;
            m_y[wChannel] = rightChannel(variant) ? -95 : -96;
            m_y[wGate] = 0;
            for(size_t i = 0x17; i <= 0x1c; ++i) m_y[i] = 0;
            m_y[0x21] = 0;
            return true;
        }
        // What a machine change does as a whole: the generic assignment code first clears the coefficient history words
        // 0x1d..0x20 (so the filter fades in over the first block), then the machine's init routine runs.
        bool assign(const Variant variant)
        {
            if(!m_prepared) return false;
            for(size_t i = 0x1d; i <= 0x20; ++i) m_y[i] = 0;
            return init(variant);
        }
        // A note. Only E acts: the amplitude hold, the filter envelope and its hold counter restart; the amplitude gain, the
        // filter state and the coefficient history are untouched, so a retrigger ramps from the current gain.
        bool trigger()
        {
            if(!m_prepared) return false;
            if(kindOf(m_variant) == Kind::Envelope) m_y[0x12] = m_y[0x13] = m_y[0x14] = 0;
            return true;
        }
        [[nodiscard]] const Record& record() const { return m_y; }
        // Testing/continuation seam: any record of 24-bit words (controls y1..y8 are the track's and are ignored here).
        bool setRecord(const Record& record, const Variant variant)
        {
            if(!m_prepared) return false;
            for(const auto w : record) if(!validWord(w)) return false;
            m_y = record;
            m_variant = variant;
            return true;
        }

        // Renders the next block from its input window. Returns false (state and output untouched) when unprepared.
        bool processWords(const Window& input, const Tables& tables, WordBlock& output)
        {
            if(!m_prepared || !tables.valid()) return false;
            switch(kindOf(m_variant))
            {
            case Kind::Gate:     gateBlock(input, output); break;
            case Kind::Filter:   filterGateBlock(input, tables, output); break;
            case Kind::Envelope: envelopeBlock(input, tables, output); break;
            }
            return true;
        }
        // Float output: word / 2^23.
        bool processBlock(const Window& input, const Tables& tables, Block& output)
        {
            WordBlock words{};
            if(!processWords(input, tables, words)) return false;
            for(size_t i = 0; i < blockLength; ++i) output[i] = float(words[i]) / 8388608.0f;
            return true;
        }

    private:
        static int32_t lim(const int64_t acc) { return trxArith::lim(acc); }
        static int64_t up(const int64_t w) { return trxArith::up24(w); }
        static int64_t product(const int64_t a, const int64_t b) { return trxArith::mpy(a, b); }
        // Wrap to a 56-bit accumulator.
        static int64_t wrap56(const int64_t v) { return int64_t(uint64_t(v) << 8) >> 8; }
        // The high word of an accumulator without the limiter, and its low word.
        static int32_t high(const int64_t acc) { return trxArith::wrap24(acc >> 24); }
        static int32_t low(const int64_t acc) { return trxArith::wrap24(acc & 0xffffff); }

        // Input scaling (gain in y1): xs = lim((2 * y1 * s) << 4).
        void scale(const Window& input, Window& scaled) const
        {
            for(size_t k = 0; k < blockLength; ++k) scaled[k] = lim(product(m_raw[0], input[k]) * 16);
        }

        // Peak follower of G and F. Returns the block maximum (by magnitude, a 56-bit accumulator value).
        int64_t follow(const Window& scaled)
        {
            int64_t a = up(m_y[wFollower]), peak = 0;
            for(size_t k = 0; k < blockLength; ++k)
            {
                const int32_t previous = lim(a);
                const int32_t rectified = lim(std::abs(up(scaled[k])));
                a = product(previous, 0x7f5c29) + product(rectified, 0xa3d7);
                if(std::abs(a) > std::abs(peak)) peak = a;
            }
            m_y[wFollower] = lim(a);
            return peak;
        }

        // Hold counter step shared by G, F and E: counts blocks up to `limit`, then sits at 0x7ffffe.
        static int32_t advanceHold(const int32_t counter, const int32_t limit)
        {
            const int64_t next = int64_t(counter) + 1;
            return next < limit ? int32_t(next) : 0x7ffffe;
        }

        void gateBlock(const Window& input, WordBlock& output)
        {
            Window scaled{};
            scale(input, scaled);
            const int64_t peak = follow(scaled);
            const int32_t threshold = m_raw[1], holdBlocks = m_raw[3];
            const int32_t doubled = lim(up(threshold) * 2);                 // the closing threshold is the opening one halved
            const bool open = m_y[wGate] >= 0x7fffff;
            bool attack = open ? !(peak <= up(threshold)) : !(peak <= up(doubled));
            if(!attack) attack = int64_t(m_y[wHold]) + 1 < holdBlocks;      // hold: stay in the attack branch until the counter runs out
            Window gain{};
            if(attack)
            {
                if(m_y[wGate] != 0x7fffff) m_y[wHold] = 0;
                int64_t a = up(m_y[wGate]);
                for(size_t k = 0; k < blockLength; ++k) { gain[k] = lim(a); a += up(m_raw[2]); }
                m_y[wGate] = lim(a);
            }
            else
            {
                int32_t carried = m_y[wGate];
                int64_t a = up(carried);
                for(size_t k = 0; k < blockLength; ++k)
                {
                    const int64_t next = product(m_raw[4], carried);        // acts on the value from one sample earlier
                    gain[k] = lim(a);
                    carried = lim(a);
                    a = next;
                }
                m_y[wGate] = lim(a);
            }
            m_y[wHold] = advanceHold(m_y[wHold], holdBlocks);
            for(size_t k = 0; k < blockLength; ++k) output[k] = lim(product(gain[k], scaled[k]));
        }

        void filterGateBlock(const Window& input, const Tables& tables, WordBlock& output)
        {
            Window scaled{};
            scale(input, scaled);
            const int64_t peak = follow(scaled);
            const int32_t threshold = m_raw[1], holdBlocks = m_raw[3];
            const int32_t doubled = lim(up(threshold) * 2);
            const int32_t previousPeak = m_y[0x20];
            m_y[0x20] = lim(peak);
            bool release = false;
            if(m_y[wGate] < 0x7fffff)
            {
                if(peak <= up(doubled)) release = true;
                else if(!(peak - up(previousPeak) < up(doubled))) { m_y[wHold] = 0; }   // a transient re-arms the hold counter
            }
            else if(peak <= up(threshold)) release = true;
            if(!release)
            {
                if(int64_t(m_y[wHold]) + 1 >= holdBlocks) release = true;
                else m_y[wGate] = lim(up(m_y[wGate]) + up(m_raw[2]));                       // attack step per block
            }
            if(release) m_y[wGate] = lim(std::max<int64_t>(0, up(m_y[wGate]) - up(m_raw[4])));   // linear fall per block
            if(m_y[wGate] >= 0x7fffff) m_y[wHold] = advanceHold(m_y[wHold], holdBlocks);
            m_y[0x14] = cutoffIndex(m_raw[5], m_y[wGate], m_raw[6]);
            const int32_t resonance = m_y[0x15];                                           // the previous block's word
            m_y[0x15] = lim(up(m_raw[7]) >> 7);
            filter(scaled, tables, m_y[0x14], resonance, m_y[0x1c], 0x16, 0x1d, output);
        }

        void envelopeBlock(const Window& input, const Tables& tables, WordBlock& output)
        {
            Window scaled{};
            scale(input, scaled);
            if(int64_t(m_y[0x14]) + 1 < m_raw[4]) m_y[0x13] = 0x7fffff;                    // filter envelope: hold, then fall
            else m_y[0x13] = lim(std::max<int64_t>(0, up(m_y[0x13]) - up(m_raw[5])));
            m_y[0x14] = advanceHold(m_y[0x14], m_raw[4]);
            m_y[0x15] = cutoffIndex(m_raw[3], m_y[0x13], m_raw[6]);
            m_y[0x16] = lim(up(m_raw[7]) >> 7);
            WordBlock filtered{};
            filter(scaled, tables, m_y[0x15], m_y[0x16], m_y[0x1d], 0x17, 0x1e, filtered);
            Window gain{};
            if(int64_t(m_y[0x12]) + 1 < m_raw[1])                                         // amplitude: ramp in during the hold blocks
            {
                int64_t a = up(m_y[0x21]);
                for(size_t k = 0; k < blockLength; ++k) { gain[k] = lim(a); a += up(0x040000); }
                m_y[0x21] = lim(a);
            }
            else                                                                           // then decay, acting once per two samples
            {
                int32_t carried = m_y[0x21];
                int64_t a = up(carried);
                for(size_t k = 0; k < blockLength; ++k)
                {
                    const int64_t next = product(carried, m_raw[2]);
                    gain[k] = lim(a);
                    carried = lim(a);
                    a = next;
                }
                m_y[0x21] = lim(a);
            }
            m_y[0x12] = advanceHold(m_y[0x12], m_raw[1]);
            for(size_t k = 0; k < blockLength; ++k) output[k] = lim(product(gain[k], filtered[k]));
        }

        // Cutoff index 0..2047 = max(0, lim(base + 2 * level * depth) >> 12).
        static int32_t cutoffIndex(const int32_t base, const int32_t level, const int32_t depth)
        {
            const int32_t word = lim(up(base) + product(level, depth));
            return lim(std::max<int64_t>(0, up(word) >> 12));
        }

        // The resonant cascade shared by F and E. `in` are the scaled input words; `index` the cutoff index, `resonance` the
        // word that selects the offset families, `selector` the window selector; `state` is the record offset of the filter
        // state (six words) and `history` that of the coefficient history (three words).
        void filter(const Window& in, const Tables& tables, const int32_t index, const int32_t resonance, const int32_t selector,
                    const size_t state, const size_t history, WordBlock& output)
        {
            // Y has one spare word past the c trajectory (0xc0..0xdf): the pipelined loop's last fetch reads Y[0xe0] into the operand of the two
            // trailing MACs on `a`, whose result is discarded (a is reloaded from X/Y after the loop), so the word is a don't-care (review B4, 2026-11-01).
            int32_t X[0x60] = {}, Y[0xe1] = {};
            for(size_t k = 0; k < blockLength; ++k) X[0xa + k] = in[k];

            // Coefficient words c1, c2 from the two families at (index + offset(resonance)).
            const size_t q = size_t(std::clamp(resonance, 0, int32_t(offsetCount) - 1));
            const int32_t indexA = index + tables.offsetA[q], indexB = index + tables.offsetB[q];
            const int32_t c1 = tables.coefA[std::clamp(indexA, coefAFirst, coefALast) - coefAFirst];
            const int32_t c2 = tables.coefB[std::clamp(indexB, coefBFirst, coefBLast) - coefBFirst];

            // Resonator form: R' = 4 c1 c2 - 0.5, P2 = -4 c2^2, Qh = (0.5 - 4 c1 c2 + 2 c2^2) / 2 (the TRX resonator's Q/2).
            int64_t a = product(c2, c1) * 2 + up(-0x400000);
            int64_t b = -product(c2, c2);
            const int32_t r = lim(a);
            a += b;
            b *= 2;
            a = -a >> 1;
            const int32_t oldA = m_y[history + 1], oldB = m_y[history + 2], oldC = m_y[history];
            const int32_t p2 = lim(b);
            const int32_t deltaA = lim(b - up(oldA)), qh = lim(a), deltaB = lim(a - up(oldB));
            m_y[history + 1] = p2;
            m_y[history + 2] = qh;
            const int32_t deltaC = lim(up(r) - up(oldC));
            m_y[history] = r;

            // Coefficient trajectories: linear interpolation old -> new over the block with a 32-word window.
            const bool rising = index >= selector;
            const auto window = [rising](const size_t k) -> int32_t
            {
                return rising ? int32_t(0x2000 + 0x4000 * k) : (k == 0 ? 0 : int32_t(0x7e000 - 0x4000 * (k - 1)));
            };
            int64_t ta = up(oldA), tb = up(oldB), tc = up(oldC);
            for(size_t k = 0; k < blockLength; ++k)
            {
                const int32_t w = window(k);
                Y[0x80 + k] = lim(ta); ta += product(deltaA, w);
                Y[0xa0 + k] = lim(tb); tb += product(w, deltaB);
            }
            for(size_t k = 0; k < blockLength; ++k) { Y[0xc0 + k] = lim(tc); tc += product(deltaC, window(k)); }

            // Software-pipelined cascade, 10 multiply-accumulates per sample, 48-bit states.
            size_t r0 = 6, r1 = 8, r4 = 0x80, r5 = 0xa0, r7 = 0xc0, r2 = 8, r3 = 0xa;
            X[6] = m_y[state];
            X[7] = m_y[state + 1];
            a = up(m_y[state + 1]) + (int64_t(m_y[state + 2]) & 0xffffff);
            X[8] = m_y[state + 3];
            X[9] = m_y[state + 4];
            b = up(m_y[state + 4]) + (int64_t(m_y[state + 5]) & 0xffffff);
            int32_t x0 = 0, y0 = 0;
            const auto mac = [&](int64_t& acc) { acc = wrap56(acc + product(y0, x0)); };
            const auto storeLong = [&](const int64_t acc, size_t& pointer)
            {
                int32_t hi = high(acc), lo = low(acc);
                if(acc > (int64_t(1) << 47) - 1) { hi = 0x7fffff; lo = 0xffffff; }
                else if(acc < -(int64_t(1) << 47)) { hi = -0x800000; lo = 0; }
                X[pointer] = hi; Y[pointer] = lo; ++pointer;
            };
            x0 = X[r0++]; y0 = Y[r4];
            mac(a); x0 = X[r0++]; y0 = Y[r7];
            mac(a);
            for(size_t k = 0; k < blockLength; ++k)
            {
                mac(a); x0 = X[r0--]; y0 = Y[r5];
                mac(a);
                mac(a); x0 = X[r1++]; y0 = Y[r4++];
                mac(b); x0 = X[r1++]; y0 = Y[r7++];
                mac(b); storeLong(a, r2);
                mac(b); x0 = X[r1--]; y0 = Y[r5++];
                mac(b);
                mac(b); x0 = X[r0++]; y0 = Y[r4];
                mac(a); x0 = X[r0++]; y0 = Y[r7];
                mac(a); storeLong(b, r3);
            }
            const auto loadLong = [&](const size_t at) { return up(X[at]) + (int64_t(Y[at]) & 0xffffff); };
            --r3; a = loadLong(r3); --r3;
            m_y[state + 3] = X[r3]; m_y[state + 4] = high(a); m_y[state + 5] = low(a);
            --r2; a = loadLong(r2); --r2;
            m_y[state] = X[r2]; m_y[state + 1] = high(a); m_y[state + 2] = low(a);
            for(size_t k = 0; k < blockLength; ++k) output[k] = X[8 + k];
        }

        Record m_y{};
        Raw m_raw{};
        Variant m_variant = Variant::Ga;
        bool m_prepared = false;
    };
}
