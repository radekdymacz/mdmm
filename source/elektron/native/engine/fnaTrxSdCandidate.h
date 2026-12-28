#pragma once

#include <cstddef>

#include "fnaTrxFloat.h"
#include "fnaGndControlCandidate.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace fna
{
    // Independent TRX-SD (analogue-model snare drum) source, written from the arithmetic specified in
    // docs/DSP-MD.md (TRX-SD (analogue-model snare drum) machine review): integer words of 24 bits, 56-bit accumulators in int64, a limiter after every
    // accumulate. Per 32-sample block it renders
    //   two sine oscillators (B a tuned multiple of A) with a pitch "bump" that ramps up for eleven blocks
    //   and then decays, summed through a drive stage whose gain decays per block (heavy saturation = the
    //   snare "snap"), a per-sample exponential amplitude envelope, a Fibonacci noise source through two
    //   identical pitch-tracked all-pole resonator stages with its own envelope, and a 4096-word sample
    //   window added to the output while the block counter is within it.
    //
    // The sine table (32768 words) and the three pitch/window tables are supplied through Tables, so the
    // same arithmetic runs with the original tables (engine/romTables/, owner decision 2026-10-16) and with
    // FNA's own alternatives (fnaTrxSdTables.h). No allocation, no locks, no tables of its own.
    //
    // Oscillator phases follow DSP56300 interpreter semantics; the MD/MM Editor's JIT renders the
    // oscillator phases differently (docs/DSP-MD.md (TRX-SD (analogue-model snare drum) machine review), "Reference engine").
    class TrxSdCandidate
    {
    public:
        static constexpr size_t blockLength = 32;
        static constexpr size_t sineLength = 32768;
        static constexpr size_t pitchSteps = 512;          // resonator coefficient entries, index = pidx - 0x400
        static constexpr size_t windowLength = 4096;
        static constexpr size_t clipCurveLength = 198;
        static constexpr int32_t pidxMinimum = 0x400, pidxMaximum = 0x5ff;
        static constexpr size_t parameterCount = 8;        // PTCH DEC BUMP BENV SNAP TONE TUNE CLIP
        using Block = std::array<float, blockLength>;
        using WordBlock = std::array<int32_t, blockLength>;
        using EffectiveWords = std::array<uint32_t, parameterCount>;

        // Borrowed. sine: 32768 signed 24-bit words; pitchCos/pitchDecay: 512 words (c1, c2 per pitch index);
        // window: 4096 words. clipCurve (198 words) is used by the CLIP control law only.
        struct Tables
        {
            const int32_t* sine = nullptr;
            const int32_t* pitchCos = nullptr;
            const int32_t* pitchDecay = nullptr;
            const int32_t* window = nullptr;
            const int32_t* clipCurve = nullptr;
            [[nodiscard]] bool valid() const { return sine && pitchCos && pitchDecay && window; }
        };

        // The 12 control words the CPU writes into the voice record, signed 24-bit (y1..yc), plus the
        // effective TUNE word (the CPU writer derives osc B from PTCH and TUNE together).
        struct Raw
        {
            int32_t dec = 0;          // y1 tone envelope factor per sample
            int32_t noiseDecay = 0;   // y2 noise envelope factor per sample
            int32_t ampA = 0;         // y3 oscillator A amplitude
            int32_t ampB = 0;         // y4 oscillator B amplitude
            int32_t snap = 0;         // y5 window level
            int32_t noiseLevel = 0;   // y6 filtered-noise level
            int32_t pitchA = 0;       // y7 oscillator A increment word
            int32_t pitchB = 0;       // y8 oscillator B increment word
            int32_t clipDecay = 0;    // y9 per-block factor of the drive gain
            int32_t bump = 0;         // ya bump depth (adds 2*ya per growing block)
            int32_t pidx = pidxMinimum;   // yb resonator table index, 0x400..0x5ff
            int32_t bumpDecay = 0;    // yc bump decay per block
            uint32_t tuneWord = 0;    // effective TUNE word 0..16383 (not a DSP word)
        };

        // The whole per-voice DSP state, signed 24-bit words.
        struct State
        {
            int32_t threshold = 0;    // yd bump switch point (0x140 after a trigger)
            int32_t env = 0;          // ye tone envelope
            int32_t noiseEnv = 0;     // yf noise envelope
            int32_t offset = 0;       // y10 bump offset
            int32_t counter = 0;      // y11 window counter, +32 per block
            int32_t phaseAHi = 0, phaseALo = 0;   // y12:y13
            int32_t phaseBHi = 0, phaseBLo = 0;   // y14:y15
            int32_t last = 0;         // y16 last output sample
            int32_t noiseU = 0x29a, noiseV = 1;   // y17, y18 Fibonacci pair
            int32_t filterA2 = 0, filterA1 = 0, filterO2 = 0, filterO1 = 0;   // y19..y1c resonator states
            int32_t clipEnv = 0;      // y1d drive gain (0x7eb852 after a trigger)
            bool operator==(const State& o) const
            {
                return threshold == o.threshold && env == o.env && noiseEnv == o.noiseEnv && offset == o.offset &&
                       counter == o.counter && phaseAHi == o.phaseAHi && phaseALo == o.phaseALo && phaseBHi == o.phaseBHi &&
                       phaseBLo == o.phaseBLo && last == o.last && noiseU == o.noiseU && noiseV == o.noiseV &&
                       filterA2 == o.filterA2 && filterA1 == o.filterA1 && filterO2 == o.filterO2 && filterO1 == o.filterO1 &&
                       clipEnv == o.clipEnv;
            }
        };
        static constexpr size_t stateWordCount = 17;

        static constexpr int32_t minimumWord = -0x800000, maximumWord = 0x7fffff;
        static bool validWord(int64_t w) { return w >= minimumWord && w <= maximumWord; }
        static bool validControls(const Raw& r)
        {
            return validWord(r.dec) && validWord(r.noiseDecay) && validWord(r.ampA) && validWord(r.ampB) && validWord(r.snap) &&
                   validWord(r.noiseLevel) && validWord(r.pitchA) && validWord(r.pitchB) && validWord(r.clipDecay) &&
                   validWord(r.bump) && validWord(r.bumpDecay) && r.pidx >= pidxMinimum && r.pidx <= pidxMaximum &&
                   r.tuneWord <= 16383;
        }

        // ---- control laws (CPU writer, eight effective 14-bit words; nominal word = 128 * knob) ----
        // The CLIP curve (198 words) is the original table or FNA's closed form (fnaTrxSdTables.h).
        // PTCH and TUNE together own the oscillator-B increment, so each recomputes it from the other's last word.
        static bool setWord(Raw& raw, size_t index, uint32_t w, const int32_t* clipCurve)
        {
            if(index >= parameterCount || w > 16383) return false;
            const int64_t v = w;
            switch(index)
            {
            case 0: // PTCH
                raw.pitchA = int32_t(0x1000 + (v >> 2));
                raw.pidx = int32_t((v >> 5) + 0x400);
                raw.pitchB = oscillatorBWord(raw.pitchA, raw.tuneWord);
                break;
            case 1: // DEC
                raw.dec = int32_t(decayCoefficient(uint32_t((v >> 7) + 0xdc)));
                raw.noiseDecay = int32_t(decayCoefficient(uint32_t(((v >> 7) >> 1) + 0xe8)));
                break;
            case 2: raw.bump = int32_t((v * v) >> 18); break;                                         // BUMP
            case 3: raw.bumpDecay = int32_t(decayCoefficient(uint32_t(((v * 5) >> 10) + 0xf))); break;    // BENV
            case 4: // SNAP
                raw.snap = int32_t(v << 9);
                raw.noiseLevel = w <= 0x1fff ? 0 : int32_t((((v - 0x2000) * (v - 0x2000)) >> 4) & ~int64_t(0x3ff));
                break;
            case 5: raw.ampB = int32_t(v << 8); raw.ampA = int32_t(0x7fffff - raw.ampB); break;       // TONE
            case 6: raw.tuneWord = w; raw.pitchB = oscillatorBWord(raw.pitchA, w); break;             // TUNE
            default: raw.clipDecay = clipCurve[(v * 0x62b3) >> 21]; break;                              // CLIP
            }
            return true;
        }
        static bool fromEffectiveWords(const EffectiveWords& words, Raw& out, const int32_t* clipCurve)
        {
            for(auto word : words) if(word > 16383) return false;
            Raw next;
            next.tuneWord = words[6];   // PTCH (index 0) derives osc B from the TUNE word, so it must be known first
            for(size_t i = 0; i < parameterCount; ++i) setWord(next, i, words[i], clipCurve);
            out = next;
            return true;
        }
        static bool validKnob(double knob) { return knob >= 0 && knob <= 127 && knob == double(uint32_t(knob)); }
        static bool fromKnobs(const std::array<double, parameterCount>& knobs, Raw& out, const int32_t* clipCurve)
        {
            EffectiveWords words{};
            for(size_t i = 0; i < parameterCount; ++i)
            {
                if(!validKnob(knobs[i])) return false;
                words[i] = uint32_t(knobs[i]) * 128;
            }
            return fromEffectiveWords(words, out, clipCurve);
        }
        // FNA's defaults (not recovered): PTCH 64 (A 258 Hz), DEC 64, BUMP 32, BENV 64, SNAP 64, TONE 64, TUNE 64 (B 405 Hz), CLIP 0.
        static constexpr std::array<double, parameterCount> defaultKnobs() { return {64, 64, 32, 64, 64, 64, 64, 0}; }

        // ---- lifecycle ----
        bool prepare(double sampleRate)
        {
            if(sampleRate != 44100.0) return false;
            m_state = {};
            m_float = {};
            m_controls = {};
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
        // Machine-change initialisation: the noise pair and the resonator states (the original leaves the rest alone).
        bool initSeeds()
        {
            if(!m_prepared) return false;
            m_state.noiseU = 0x29a; m_state.noiseV = 1;
            m_state.filterA2 = m_state.filterA1 = m_state.filterO2 = m_state.filterO1 = 0;
            m_float.a.clear(); m_float.b.clear();
            return true;
        }
        // Trigger: the tone level is added to what is left (saturating), the noise level restarts from
        // |last output|, bump and window restart, phases restart. The Fibonacci pair and the filters are kept.
        bool trigger()
        {
            if(!m_prepared) return false;
            auto& s = m_state;
            s.env = lim(up24(int64_t(0x50c335) + s.env));
            s.threshold = 0x140;
            s.clipEnv = 0x7eb852;
            const int64_t magnitude = s.last < 0 ? -int64_t(s.last) : int64_t(s.last);
            s.noiseEnv = lim(up24(int64_t(0x4ccccd) + (magnitude << 4)));
            s.offset = 0; s.counter = 0;
            s.phaseAHi = s.phaseALo = s.phaseBHi = s.phaseBLo = 0;
            return true;
        }
        [[nodiscard]] const State& state() const { return m_state; }
        // Testing/continuation seam. Rejects words outside 24 bits, a negative counter and phase integer
        // parts outside the 15-bit table range.
        bool setState(const State& s)
        {
            if(!m_prepared) return false;
            for(const int32_t w : {s.threshold, s.env, s.noiseEnv, s.offset, s.counter, s.phaseALo, s.phaseBLo, s.last, s.noiseU, s.noiseV,
                                   s.filterA2, s.filterA1, s.filterO2, s.filterO1, s.clipEnv})
                if(!validWord(w)) return false;
            if(s.counter < 0 || s.phaseAHi < 0 || s.phaseAHi > 0x7fff || s.phaseBHi < 0 || s.phaseBHi > 0x7fff) return false;
            m_state = s;
            return true;
        }

        // Renders the next 32 output words. Returns false (state and output untouched) when unprepared or
        // when the tables are incomplete.
        bool processWords(const Tables& tables, WordBlock& output)
        {
            if(!m_prepared || !tables.valid()) return false;
            auto& s = m_state;
            const Raw& c = m_controls;
            std::array<int32_t, blockLength> xa{}, xb{}, noise{};

            // oscillators: the bump offset from before this block's update drives both increments
            const int64_t incrementA = ((int64_t(c.pitchA) * (int64_t(1) << 23)) + int64_t(s.offset) * 16777216) >> 4;
            const int64_t incrementB = ((int64_t(c.pitchB) * (int64_t(1) << 23)) + int64_t(s.offset) * 16777216) >> 4;
            oscillator(tables.sine, incrementA, c.ampA, s.phaseAHi, s.phaseALo, xa);
            if(s.counter > s.threshold) s.offset = lim(mpy(c.bumpDecay, s.offset));
            else s.offset = lim(up24(int64_t(2) * c.bump + s.offset));
            oscillator(tables.sine, incrementB, c.ampB, s.phaseBHi, s.phaseBLo, xb);

            // drive: the gain before the update is used
            const int32_t gain = s.clipEnv;
            s.clipEnv = lim(mpy(c.clipDecay, s.clipEnv));
            for(size_t i = 0; i < blockLength; ++i)
            {
                const int64_t sum = int64_t(xa[i]) + xb[i];
                const int64_t shaped = (mpy(xa[i], gain) + mpy(gain, xb[i])) * 64;
                xa[i] = lim(up24(sum) + shaped);
            }

            // per-sample tone envelope
            {
                int32_t e = s.env;
                for(size_t i = 0; i < blockLength; ++i)
                {
                    const int64_t value = mpy(e, xa[i]);
                    const int64_t next = mpy(e, c.dec);
                    xa[i] = lim(value);
                    e = lim(next);
                }
                s.env = e;
            }

            // noise: Fibonacci modulo 2^24, 32 distinct values
            {
                int32_t previous = s.noiseU, current = s.noiseV;
                for(size_t i = 0; i < blockLength - 1; ++i)
                {
                    const int32_t next = wrap24(int64_t(previous) + current);
                    noise[i] = next;
                    previous = current; current = next;
                }
                const int32_t last = wrap24(int64_t(previous) + current);
                s.noiseU = current; s.noiseV = last; noise[blockLength - 1] = last;
            }

            // two identical all-pole stages tracking the pitch
            {
                const size_t index = size_t(c.pidx - pidxMinimum);
                const int32_t c1 = tables.pitchCos[index], c2 = tables.pitchDecay[index];
                const int32_t p = lim(-mpy(c2, c2));
                const int64_t aPre = 2 * mpy(c2, c1);
                const int32_t r = lim(aPre);
                const int32_t q = lim(up24(0x400000) - (aPre + up24(p)));
                int32_t a2 = s.filterA2, a1 = s.filterA1, o2 = s.filterO2, o1 = s.filterO1;
                for(size_t n = 0; n < blockLength; ++n)
                {
                    const int32_t an = lim(2 * (mpy(p, a2) + mpy(r, a1) + mpy(q, noise[n])));
                    const int32_t on = lim(2 * (mpy(p, o2) + mpy(r, o1) + mpy(q, an)));
                    a2 = a1; a1 = an; o2 = o1; o1 = on;
                    noise[n] = on;
                }
                s.filterA2 = a2; s.filterA1 = a1; s.filterO2 = o2; s.filterO1 = o1;
            }

            // noise envelope, then the noise joins the tone
            {
                int32_t e = s.noiseEnv;
                for(size_t i = 0; i < blockLength; ++i)
                {
                    const int64_t value = mpy(e, noise[i]);
                    const int64_t next = mpy(e, c.noiseDecay);
                    noise[i] = lim(value);
                    e = lim(next);
                }
                s.noiseEnv = e;
            }
            for(size_t i = 0; i < blockLength; ++i) xa[i] = lim(up24(xa[i]) + mpy(noise[i], c.noiseLevel));

            // sample window while the counter is within it; the counter saturates like the limited word it is
            if(s.counter <= 0xfe0)
                for(size_t i = 0; i < blockLength; ++i) output[i] = lim(up24(xa[i]) + mpy(tables.window[size_t(s.counter) + i], c.snap));
            else
                output = xa;
            s.counter = std::min<int32_t>(s.counter + 0x20, maximumWord);
            s.last = output[blockLength - 1];
            return true;
        }

        // The product path (mdvoice::VoicePath::Float, the default): the control path (oscillator phases and increments, bump, counters, coefficient words,
        // noise generator) as processWords; the drive, the envelopes, the all-pole pair and the mix in float (fnaTrxFloat.h). Exact renders processWords.
        void setVoicePath(const mdvoice::VoicePath path) { m_path = path; }
        [[nodiscard]] mdvoice::VoicePath voicePath() const { return m_path; }

        // Float output: word / 2^23 on the oracle path.
        bool processBlock(const Tables& tables, Block& output)
        {
            if(m_path == mdvoice::VoicePath::Float) return processFloat(tables, output);
            WordBlock words{};
            if(!processWords(tables, words)) return false;
            for(size_t i = 0; i < blockLength; ++i) output[i] = float(words[i]) / 8388608.0f;
            return true;
        }

        // One block in float. Output level: kOutputLevel x the original's word scale.
        static constexpr float kOutputLevel = 1.0f;
        bool processFloat(const Tables& tables, Block& output)
        {
            using namespace trxfloat;
            using mdvoice::wordD;
            if(!m_prepared || !tables.valid()) return false;
            auto& s = m_state;
            const Raw& c = m_controls;
            std::array<int32_t, blockLength> xa{}, xb{}, noise{};

            // oscillators: the bump offset from before this block's update drives both increments
            const int64_t incrementA = ((int64_t(c.pitchA) * (int64_t(1) << 23)) + int64_t(s.offset) * 16777216) >> 4;
            const int64_t incrementB = ((int64_t(c.pitchB) * (int64_t(1) << 23)) + int64_t(s.offset) * 16777216) >> 4;
            oscillator(tables.sine, incrementA, c.ampA, s.phaseAHi, s.phaseALo, xa);
            if(s.counter > s.threshold) s.offset = lim(mpy(c.bumpDecay, s.offset));
            else s.offset = lim(up24(int64_t(2) * c.bump + s.offset));
            oscillator(tables.sine, incrementB, c.ampB, s.phaseBHi, s.phaseBLo, xb);

            // drive: the gain before the update is used (x (1 + 64 gain), limited)
            const double driveGain = 1.0 + 64.0 * wordD(s.clipEnv);
            s.clipEnv = lim(mpy(c.clipDecay, s.clipEnv));

            // noise: Fibonacci modulo 2^24, 32 distinct values
            {
                int32_t previous = s.noiseU, current = s.noiseV;
                for(size_t i = 0; i < blockLength - 1; ++i)
                {
                    const int32_t next = wrap24(int64_t(previous) + current);
                    noise[i] = next;
                    previous = current; current = next;
                }
                const int32_t last = wrap24(int64_t(previous) + current);
                s.noiseU = current; s.noiseV = last; noise[blockLength - 1] = last;
            }
            // two identical all-pole stages tracking the pitch
            const size_t index = size_t(c.pidx - pidxMinimum);
            const int32_t c1 = tables.pitchCos[index], c2 = tables.pitchDecay[index];
            trxArith::Coefficients k;
            k.p = lim(-mpy(c2, c2));
            const int64_t aPre = 2 * mpy(c2, c1);
            k.r = lim(aPre);
            k.q = lim(up24(0x400000) - (aPre + up24(k.p)));
            const Cf f(k);

            const double tone0 = wordD(s.env), toneDecay = wordD(c.dec), noise0 = wordD(s.noiseEnv), noiseDecay = wordD(c.noiseDecay), noiseLevel = wordD(c.noiseLevel);
            const bool windowed = s.counter <= 0xfe0;
            const double snap = wordD(c.snap) * mdvoice::wordScaleD;
            const int32_t* window = windowed ? tables.window + s.counter : nullptr;
            Vec out{};
            struct Work { FloatState f; } work{m_float};
            trxfloat::limitedOrNot(work, m_hot, [&](auto limit, Peak& pk) {
                constexpr bool L = decltype(limit)::value;
                FloatState& st = work.f;
                double e = tone0, en = noise0;
                for(size_t i = 0; i < blockLength; ++i)
                {
                    const double shaped = mdvoice::satD((wordD(xa[i]) + wordD(xb[i])) * driveGain);
                    const double tone = e * shaped;
                    e *= toneDecay;
                    const double filtered = st.b.step<L>(f, st.a.step<L>(f, wordD(noise[i]), pk), pk);
                    const double joined = mdvoice::satD(tone + en * filtered * noiseLevel);
                    en *= noiseDecay;
                    out[i] = windowed ? mdvoice::satD(joined + double(window[i]) * snap) : joined;
                }
                work.f.flush();
                st.e = e; st.en = en;
            });
            m_float = work.f;
            s.env = mdvoice::toWord(float(m_float.e));
            s.noiseEnv = mdvoice::toWord(float(m_float.en));
            for(size_t i = 0; i < blockLength; ++i) output[i] = float(mdvoice::satD(out[i])) * kOutputLevel;
            s.counter = std::min<int32_t>(s.counter + 0x20, maximumWord);
            s.last = mdvoice::toWord(output[blockLength - 1]);
            return true;
        }

    private:
        struct FloatState
        {
            trxfloat::Ap a, b;
            double e = 0, en = 0;      // the block's closing envelope levels (the words in the state are the truth between blocks)
            void flush() { a.flush(); b.flush(); }
        };
        static int64_t up24(int64_t v) { return v * 16777216; }
        static int64_t mpy(int64_t a, int64_t b) { return 2 * a * b; }
        // Data limiter of an accumulator moved to a word: floor(acc / 2^24), saturated to 24 bits.
        static int32_t lim(int64_t acc)
        {
            const int64_t w = acc >> 24;
            return w > maximumWord ? maximumWord : w < minimumWord ? minimumWord : int32_t(w);
        }
        static int32_t wrap24(int64_t v) { return int32_t(((v + 0x800000) & 0xffffff) - 0x800000); }
        // The shared decay lookup of the machines, by table index 0..511.
        static uint32_t decayCoefficient(uint32_t index) { return GndControlCandidate::decayCoefficientForWord(index * 32); }
        static int32_t oscillatorBWord(int32_t pitchA, uint32_t tuneWord)
        {
            return int32_t(((int64_t(pitchA) >> 6) * ((int64_t(tuneWord) >> 9) + 0xb9)) >> 1);
        }

        // One sine oscillator: 48-bit phase (hi:lo), 32 additions per block, the first sample uses the stored
        // phase, the integer part is masked to 15 bits after every addition. Output = limited 2*sine*amp.
        static void oscillator(const int32_t* sine, int64_t increment, int32_t amp, int32_t& hi, int32_t& lo, std::array<int32_t, blockLength>& destination)
        {
            constexpr uint64_t mask48 = (uint64_t(1) << 48) - 1;
            constexpr uint64_t keep = ~(uint64_t(0xff8000) << 24);
            const uint64_t step = uint64_t(increment) & mask48;
            uint64_t phase = (uint64_t(uint32_t(hi) & 0xffffff) << 24) | (uint32_t(lo) & 0xffffff);
            for(size_t i = 0; i < blockLength; ++i)
            {
                destination[i] = lim(mpy(sine[(phase >> 24) & 0x7fff], amp));
                phase = ((phase + step) & mask48) & keep;
            }
            hi = wrap24(int64_t(phase >> 24));
            lo = wrap24(int64_t(phase & 0xffffff));
        }

        Raw m_controls{};
        State m_state{};
        FloatState m_float{};
        bool m_hot = false;     // the last block reached full scale (fnaTrxFloat.h limitedOrNot)
        mdvoice::VoicePath m_path = mdvoice::defaultPath();
        bool m_prepared = false;
    };
}
