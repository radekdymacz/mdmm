#pragma once

#include "fnaTrxArith.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // Independent TRX-RS (rim shot) source, written from the arithmetic specified in docs/DSP-MD.md (TRX-RS (analogue-model rim shot) machine review): integer
    // words of 24 bits, 56-bit accumulators in int64, a limiter after every accumulate. Per 32-sample block it
    // renders, forever and without a start sequence:
    //   a sine oscillator, a threshold clipper whose slew term grows while the sine is clipped (DIST),
    //   a pre-gain, a 768-word ROM burst added in the first 24 blocks after a trigger, a per-sample exponential
    //   envelope, and a fixed second-order resonant high-pass whose output is delayed by two samples.
    //
    // The resonator is the original's software-pipelined 48-bit recurrence, kept as a literal register-level
    // transcription (two accumulators, four data registers, four address registers and the scratch memories it
    // really uses), because the exact output depends on its pipeline order, on the 48-bit long stores of its states and on
    // the two-sample delay; see "Resonator" in the docs. The two coefficient words that the trigger constants select
    // from the original pitch-indexed tables are supplied through Tables.
    //
    // The sine table (32768 words), the burst (768 words) and the two coefficients are supplied through Tables, so
    // the same arithmetic runs with the original data (engine/romTables/, owner decision 2026-10-16) and with FNA's
    // own (fnaTrxRsTables.h). No allocation, no locks, no tables of its own.
    class TrxRsCandidate
    {
    public:
        static constexpr size_t blockLength = 32;
        static constexpr size_t sineLength = 32768;
        static constexpr size_t windowLength = 768;       // 24 blocks of 32
        static constexpr size_t parameterCount = 3;       // PTCH DEC DIST
        using Block = std::array<float, blockLength>;
        using WordBlock = std::array<int32_t, blockLength>;
        using EffectiveWords = std::array<uint32_t, parameterCount>;

        // Borrowed. sine: 32768 signed 24-bit words; window: 768 words; resonator: c1 and c2, the two words of the
        // original pitch-indexed tables at the trigger constants.
        struct Tables
        {
            const int32_t* sine = nullptr;
            const int32_t* window = nullptr;
            const int32_t* resonator = nullptr;
            [[nodiscard]] bool valid() const { return sine && window && resonator; }
        };

        // The four control words the CPU writes into the voice record, signed 24-bit (y1..y4).
        struct Raw
        {
            int32_t dec = 0;          // y1 envelope factor per sample
            int32_t pitch = 0;        // y2 oscillator increment word (increment = pitch << 19)
            int32_t thr = 0x7fffff;   // y3 clip threshold (1 - DIST)
            int32_t step = 0;         // y4 slew step per clipped sample
        };

        // The per-voice DSP state, signed 24-bit words. The pre-gain, the table base and the table offset (record words
        // y5..y7) are constants set by the trigger and are not part of the state.
        struct State
        {
            int32_t windowCounter = 0x300;   // y8 burst offset 0, 32 .. 0x2e0; at 0x300 and above the burst is finished
            int32_t env = 0;                 // y9 envelope level
            int32_t slew = 0;                // ya clipper slew accumulator
            int32_t phaseHi = 0x2000, phaseLo = 0;   // yb:yc oscillator phase
            int32_t resA = 0, resB = 0, resC = 0, resD = 0, resE = 0, resF = 0, resG = 0;   // yd, ye, yf, y10, y11, y12, y13 (see below)
            int32_t resLow = 0;              // y14 low word of the first resonator state
            bool operator==(const State& o) const
            {
                return windowCounter == o.windowCounter && env == o.env && slew == o.slew && phaseHi == o.phaseHi && phaseLo == o.phaseLo &&
                       resA == o.resA && resB == o.resB && resC == o.resC && resD == o.resD && resE == o.resE && resF == o.resF &&
                       resG == o.resG && resLow == o.resLow;
            }
        };
        // yd = resA (state A high word), ye = resB, yf = resC (state B high word), y10 = resD, y11 = resE, y12 = resF,
        // y13 = resG (state B low word), y14 = resLow (state A low word).
        static constexpr size_t stateWordCount = 13;

        static constexpr int32_t minimumWord = trxArith::minimumWord, maximumWord = trxArith::maximumWord;
        static bool validWord(int64_t w) { return trxArith::validWord(w); }
        static bool validControls(const Raw& r) { return validWord(r.dec) && validWord(r.pitch) && validWord(r.thr) && validWord(r.step); }

        // ---- control laws (CPU writer, three effective 14-bit words; nominal word = 128 * knob) ----
        static bool setWord(Raw& raw, size_t index, uint32_t w)
        {
            if(index >= parameterCount || w > 16383) return false;
            const int64_t v = w;
            switch(index)
            {
            case 0: raw.pitch = int32_t(0x1000 + (v >> 2)); break;                                                                  // PTCH
            case 1: raw.dec = int32_t(trxArith::decayCoefficient(uint32_t(((v * 0x28) >> 12) + 220))); break;                       // DEC
            default: raw.thr = int32_t(0x7fffff - (v << 5)); raw.step = int32_t(v << 4); break;                                    // DIST
            }
            return true;
        }
        static bool fromEffectiveWords(const EffectiveWords& words, Raw& out)
        {
            for(auto word : words) if(word > 16383) return false;
            Raw next;
            for(size_t i = 0; i < parameterCount; ++i) setWord(next, i, words[i]);
            out = next;
            return true;
        }
        static bool validKnob(double knob) { return knob >= 0 && knob <= 127 && knob == double(uint32_t(knob)); }
        static bool fromKnobs(const std::array<double, parameterCount>& knobs, Raw& out)
        {
            EffectiveWords words{};
            for(size_t i = 0; i < parameterCount; ++i)
            {
                if(!validKnob(knobs[i])) return false;
                words[i] = uint32_t(knobs[i]) * 128;
            }
            return fromEffectiveWords(words, out);
        }
        // FNA's defaults (not recovered): PTCH 64 (258 Hz), DEC 64, DIST 32.
        static constexpr std::array<double, parameterCount> defaultKnobs() { return {64, 64, 32}; }
        static Raw defaultControls()
        {
            Raw raw;
            fromKnobs(defaultKnobs(), raw);
            return raw;
        }

        // ---- lifecycle ----
        bool prepare(double sampleRate)
        {
            if(sampleRate != 44100.0) return false;
            m_state = {};
            m_controls = defaultControls();
            m_prepared = true;
            return true;
        }
        [[nodiscard]] bool prepared() const { return m_prepared; }
        bool setControls(const Raw& raw)
        {
            if(!m_prepared || !validControls(raw)) return false;
            m_controls = raw;
            return true;
        }
        [[nodiscard]] const Raw& controls() const { return m_controls; }
        // Machine-change initialisation: the envelope is cleared and the oscillator starts a quarter turn in.
        bool initSeeds()
        {
            if(!m_prepared) return false;
            m_state.env = 0;
            m_state.phaseHi = 0x2000; m_state.phaseLo = 0;
            return true;
        }
        // Trigger: the level is ADDED to what is left (saturating), the burst, the clipper slew and the resonator input
        // history restart; the phase and the last two resonator words are not touched.
        bool trigger()
        {
            if(!m_prepared) return false;
            auto& s = m_state;
            s.env = trxArith::lim(trxArith::up24(int64_t(0x50c335) + s.env));
            s.windowCounter = 0; s.slew = 0;
            s.resA = s.resB = s.resC = s.resD = s.resE = s.resF = 0;
            return true;
        }
        [[nodiscard]] const State& state() const { return m_state; }
        // Testing/continuation seam. Rejects words outside 24 bits and a burst offset the burst cannot be read at
        // (a negative one, or one that is not finished and has fewer than 32 words left).
        bool setState(const State& s)
        {
            if(!m_prepared) return false;
            for(const int32_t w : {s.windowCounter, s.env, s.slew, s.phaseHi, s.phaseLo, s.resA, s.resB, s.resC, s.resD, s.resE, s.resF, s.resG, s.resLow})
                if(!validWord(w)) return false;
            if(s.windowCounter < 0 || (s.windowCounter < 0x300 && s.windowCounter + int32_t(blockLength) > int32_t(windowLength))) return false;
            m_state = s;
            return true;
        }

        // Renders the next 32 output words. Returns false (state and output untouched) when unprepared or when the tables
        // are incomplete. The block has two halves, also available separately: renderInput runs the oscillator, clipper,
        // burst and envelope and returns the resonator's input; filter runs the resonator on it.
        bool processWords(const Tables& tables, WordBlock& output)
        {
            WordBlock input{};
            if(!renderInput(tables, input)) return false;
            filter(tables, input, output);
            return true;
        }

        // Stages 1 to 4 of a block: advances the oscillator phase, the clipper slew, the burst offset and the envelope.
        bool renderInput(const Tables& tables, WordBlock& in)
        {
            using namespace trxArith;
            if(!m_prepared || !tables.valid()) return false;
            auto& s = m_state;
            const Raw& c = m_controls;
            std::array<int32_t, blockLength> x{};

            // 1. oscillator: 48-bit phase, the integer part masked to 15 bits at every lookup
            {
                constexpr uint64_t mask48 = (uint64_t(1) << 48) - 1;
                const uint64_t increment = uint64_t(int64_t(c.pitch) << 19) & mask48;
                uint64_t phase = (uint64_t(uint32_t(s.phaseHi) & 0xffffff) << 24) | (uint32_t(s.phaseLo) & 0xffffff);
                for(size_t i = 0; i < blockLength; ++i)
                {
                    phase &= ~(uint64_t(0xff8000) << 24);
                    x[i] = tables.sine[(phase >> 24) & 0x7fff];
                    phase = (phase + increment) & mask48;
                }
                s.phaseHi = wrap24(int64_t(phase >> 24));
                s.phaseLo = wrap24(int64_t(phase & 0xffffff));
            }

            // 2. clipper: beyond the threshold the output is a level minus the growing slew term; inside it the term restarts
            {
                int64_t b = s.slew;
                for(size_t i = 0; i < blockLength; ++i)
                {
                    const int64_t v = x[i];
                    if(!(v < c.thr)) { x[i] = lim(up24(int64_t(0x7eb852) - b)); b += c.step; }
                    else if(-v < c.thr) b = 0;
                    else { x[i] = lim(up24(int64_t(-0x7eb852) + b)); b += c.step; }
                }
                s.slew = lim(up24(b));
            }

            // 3. pre-gain 0.5 (the record's gain word is the constant 0x400000)
            for(auto& v : x) v = lim(mpy(v, 0x400000));

            // 4. burst while the offset is inside it, then the per-sample envelope
            {
                const bool burst = s.windowCounter < 0x300;
                const int32_t offset = s.windowCounter;
                if(burst) s.windowCounter = lim(up24(int64_t(s.windowCounter) + 0x20));
                int32_t e = s.env;
                for(size_t i = 0; i < blockLength; ++i)
                {
                    const int32_t sum = lim(up24(int64_t(x[i]) + (burst ? tables.window[size_t(offset) + i] : 0)));
                    in[i] = lim(mpy(e, sum));
                    e = lim(mpy(e, c.dec));
                }
                s.env = e;
            }
            return true;
        }

        // Stage 5 of a block: the resonant high-pass on the 32 input words; the result is the filter output delayed by two
        // samples. Advances the resonator state only.
        void filter(const Tables& tables, const WordBlock& in, WordBlock& output) { resonator(tables, in, output); }

        // Float output: word / 2^23. Same as processWords.
        bool processBlock(const Tables& tables, Block& output)
        {
            WordBlock words{};
            if(!processWords(tables, words)) return false;
            for(size_t i = 0; i < blockLength; ++i) output[i] = float(words[i]) / 8388608.0f;
            return true;
        }

    private:
        static int32_t high(int64_t v) { return trxArith::wrap24(v >> 24); }   // raw upper word of an accumulator, no limiter
        // A 48-bit long store of an accumulator (upper word to X, lower to Y), saturated like the data limiter.
        static void longStore(int64_t acc, int32_t& upper, int32_t& lower)
        {
            if(acc > (int64_t(1) << 47) - 1) { upper = 0x7fffff; lower = -1; }
            else if(acc < -(int64_t(1) << 47)) { upper = -0x800000; lower = 0; }
            else { upper = trxArith::wrap24(acc >> 24); lower = trxArith::wrap24(acc & 0xffffff); }   // the lower word as a signed 24-bit pattern
        }

        // The second-order resonant high-pass, as a register-level transcription of the original pipeline. xm and ym are
        // the X and Y scratch memories (256 words each, write before read). The filter input is xm[0x60 + n]; the result
        // is read back from xm[0x20 + n], doubled with saturation: the filter output delayed by two samples.
        void resonator(const Tables& tables, const std::array<int32_t, blockLength>& input, WordBlock& output)
        {
            using namespace trxArith;
            auto& s = m_state;
            int32_t xm[0x100] = {}, ym[0x100] = {};
            for(size_t i = 0; i < blockLength; ++i) xm[0x60 + i] = input[i];

            // coefficients from the two table words c1 (x1) and c2 (y1)
            int32_t x0, x1, y0, y1;
            int64_t A, B;
            x1 = tables.resonator[0]; y1 = tables.resonator[1];
            A = mpy(y1, x1); x0 = y1;
            B = -mpy(x0, y1);
            B *= 2; A *= 2;
            A += up24(-0x400000);
            x1 = 0x400000; x0 = lim(A);                      // x0 = R, x1 = 0.5
            ym[0] = lim(B); ym[1] = 0x400000; ym[2] = -0x800000; ym[3] = 0x400000;   // P, then the taps 0.5, -1.0, 0.5
            unsigned r4 = 0;                                  // modulo-4 pointer into the Y taps
            y1 = ym[r4]; r4 = (r4 + 1) & 3;

            // load the states
            xm[0x42] = s.resB; xm[0x43] = s.resA; unsigned r1 = 0x42;      // modulo-2 ring
            A = (int64_t(s.resA) << 24) | (s.resLow & 0xffffff);
            xm[0x20] = s.resD; xm[0x21] = s.resC; unsigned r3 = 0x21;
            B = (int64_t(s.resC) << 24) | (s.resG & 0xffffff);
            xm[0x5e] = s.resF; xm[0x5f] = s.resE; unsigned r0 = 0x5e;
            const auto ring = [](unsigned r) { return 0x42u + (((r - 0x42u) + 1u) & 1u); };

            // pipeline prologue
            x1 = xm[r1]; r1 = ring(r1);
            A += mpy(y1, x1); x1 = xm[r1];
            A += mpy(x1, x0);
            { const int32_t nx = xm[r0], ny = ym[r4]; A += mpy(x1, x0); x1 = nx; y0 = ny; ++r0; r4 = (r4 + 1) & 3; }

            // 32 iterations
            for(size_t n = 0; n < blockLength; ++n)
            {
                { const int32_t nx = xm[r0], ny = ym[r4]; A += mpy(x1, y0); x1 = nx; y0 = ny; ++r0; r4 = (r4 + 1) & 3; }
                { const int32_t nx = xm[r0], ny = ym[r4]; A += mpy(x1, y0); x1 = nx; y0 = ny; --r0; r4 = (r4 + 1) & 3; }
                { const int32_t ny = ym[r3]; A += mpy(x1, y0); y0 = ny; --r3; }
                { const int32_t nx = xm[r3], ny = ym[r4]; x1 = nx; y1 = ny; ++r3; r4 = (r4 + 1) & 3; }
                { const int32_t ny = xm[r3]; B += mpy(y1, x1); y1 = ny; ++r3; }
                { B += mpy(x0, y1); x1 = high(A); }
                { const int32_t ny = ym[r4]; B += mpy(x0, y1); y0 = ny; r4 = (r4 + 1) & 3; }
                { const int32_t nx = xm[r1], ny = ym[r4]; B += mpy(x1, y0); x1 = nx; y0 = ny; r1 = ring(r1); r4 = (r4 + 1) & 3; }
                { const int32_t nx = xm[r1], ny = ym[r4]; B += mpy(x1, y0); x1 = nx; y0 = ny; r4 = (r4 + 1) & 3; }
                { B += mpy(x1, y0); longStore(A, xm[r1], ym[r1]); r1 = ring(r1); }
                { const int32_t nx = xm[r1], ny = ym[r4]; x1 = nx; y1 = ny; r1 = ring(r1); r4 = (r4 + 1) & 3; }
                { const int32_t ny = xm[r1]; A += mpy(y1, x1); y0 = ny; }
                { A += mpy(y0, x0); longStore(B, xm[r3], ym[r3]); }
                { const int32_t nx = xm[r0], ny = ym[r4]; A += mpy(y0, x0); x1 = nx; y0 = ny; ++r0; r4 = (r4 + 1) & 3; }
            }

            // save the states
            { const int32_t h = xm[r1], l = ym[r1]; r1 = ring(r1); const int32_t next = xm[r1]; s.resA = h; s.resLow = l; s.resB = next; }
            { const int32_t h = xm[r3], l = ym[r3]; --r3; const int32_t next = xm[r3]; s.resC = h; s.resG = l; s.resD = next; }
            s.resE = xm[r0]; --r0; s.resF = xm[r0];

            for(size_t i = 0; i < blockLength; ++i) output[i] = lim(int64_t(xm[0x20 + i]) * 33554432);   // << 25
        }

        Raw m_controls{};
        State m_state{};
        bool m_prepared = false;
    };
}
