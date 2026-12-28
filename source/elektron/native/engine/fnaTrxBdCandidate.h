#pragma once

#include <cstddef>

#include "fnaGndControlCandidate.h"
#include "fnaTrxBdTransient.h"

#include <array>
#include <cmath>
#include <cstdint>

namespace fna
{
    // Independent TRX-BD (analogue-model bass drum) source, written from the arithmetic specified
    // in docs/DSP-MD.md (TRX-BD (analogue-model bass drum) machine review): integer words of 24 bits, 56-bit accumulators in int64, a limiter after
    // every accumulate. The voice has three phases after a trigger: block 0 fades the previous tail,
    // blocks 1..9 play two 288-word transient windows plus a noise burst, then a two-sine voice with
    // an exponential pitch sweep, a slewing clipper, a per-sample envelope and a soft knee runs
    // forever (also while silent: noise, gains and phases keep advancing).
    //
    // The transient windows and the 32768-word sine table are supplied through Tables, so the same
    // arithmetic runs with FNA's own windows (the product) and with other windows (research replay).
    // No allocation, no locks, no tables of its own.
    class TrxBdCandidate
    {
    public:
        static constexpr size_t blockLength = 32;
        static constexpr size_t windowLength = TrxBdFnaTransient::length;
        static constexpr size_t sineLength = 32768;
        static constexpr size_t parameterCount = 8;       // PTCH DEC RAMP RDEC STRT NOIS HARM CLIP
        using Block = std::array<float, blockLength>;
        using WordBlock = std::array<int32_t, blockLength>;
        using EffectiveWords = std::array<uint32_t, parameterCount>;

        // sine: 32768 signed 24-bit words; t1/t2: windowLength signed 24-bit words each. Borrowed.
        struct Tables
        {
            const int32_t* sine = nullptr;
            const int32_t* t1 = nullptr;
            const int32_t* t2 = nullptr;
            [[nodiscard]] bool valid() const { return sine && t1 && t2; }
        };

        // The 13 control words the CPU writes into the voice record, signed 24-bit.
        struct Raw
        {
            int32_t dec = 0;        // per-sample amplitude factor
            int32_t strt = 0;       // level of window T2 (applied x4)
            int32_t pitch = 0;      // oscillator increment word
            int32_t rampK = 0;      // sweep depth
            int32_t rampD = 0;      // sweep decay factor per block
            int32_t thrHi = 0x7fffff, thrLo = -0x800000;   // slew threshold start (latched at trigger)
            int32_t kneeHi = 0, kneeLo = 0, kneeGain = 0;  // soft knee
            int32_t nzLevel = 0;    // noise start level (latched at trigger)
            int32_t nzDecay = 0;    // noise decay per block
            int32_t harm = 0;       // oscillator-2 start level (latched at trigger)
        };

        // The whole per-voice DSP state, signed 24-bit words except the counters.
        struct State
        {
            int32_t levelDecay2 = 0;   // y0e: osc-2 level decay per block (0x7fdbb4 after a trigger)
            int32_t gainT1 = 0;        // y0f: gain of window T1 (0x7ffcb9 after a trigger)
            int32_t clipStep = 0;      // y10: slew step (0x32 after a trigger)
            int32_t env = 0;           // y11 amplitude state
            int32_t counter = 0;       // y12 blocks left of the start phase, 10..0
            int32_t ramp = 0;          // y13 sweep state
            int32_t clipHi = 0, clipLo = 0;           // y14, y15 clip ramp states
            int32_t phase1Hi = 0, phase1Lo = 0;       // y16:y17 osc-1 phase
            int32_t last = 0;          // y18 last output sample of the main path
            int32_t window = 0;        // y19 window offset 0, 32 .. 256
            int32_t thrHi = 0, thrLo = 0;             // y1a, y1b slewing thresholds
            int32_t noiseU = 0, noiseV = 1;           // y1c, y1d noise pair
            int32_t noiseGain = 0;     // y1e
            int32_t phase2Hi = 0, phase2Lo = 0;       // y1f:y20 osc-2 phase
            int32_t harmLevel = 0;     // y21
            bool operator==(const State& o) const
            {
                return levelDecay2 == o.levelDecay2 && gainT1 == o.gainT1 && clipStep == o.clipStep && env == o.env &&
                       counter == o.counter && ramp == o.ramp && clipHi == o.clipHi && clipLo == o.clipLo &&
                       phase1Hi == o.phase1Hi && phase1Lo == o.phase1Lo && last == o.last && window == o.window &&
                       thrHi == o.thrHi && thrLo == o.thrLo && noiseU == o.noiseU && noiseV == o.noiseV &&
                       noiseGain == o.noiseGain && phase2Hi == o.phase2Hi && phase2Lo == o.phase2Lo &&
                       harmLevel == o.harmLevel;
            }
        };

        static constexpr int32_t minimumWord = -0x800000, maximumWord = 0x7fffff;
        static bool validWord(int64_t w) { return w >= minimumWord && w <= maximumWord; }
        static bool validControls(const Raw& r)
        {
            return validWord(r.dec) && validWord(r.strt) && validWord(r.pitch) && validWord(r.rampK) && validWord(r.rampD) &&
                   validWord(r.thrHi) && validWord(r.thrLo) && validWord(r.kneeHi) && validWord(r.kneeLo) &&
                   validWord(r.kneeGain) && validWord(r.nzLevel) && validWord(r.nzDecay) && validWord(r.harm);
        }

        // ---- control laws (CPU writer, eight effective 14-bit words; nominal word = 128 * knob) ----
        // Applies one effective word to the control words it owns. Each of the eight parameters owns
        // a disjoint group of control words, so a single parameter can change on its own.
        static bool setWord(Raw& raw, size_t index, uint32_t w)
        {
            if(index >= parameterCount || w > 16383) return false;
            const int64_t v = w;
            switch(index)
            {
            case 0: // PTCH
            {
                const int64_t q = (v >> 6) + 64;
                raw.pitch = int32_t((int64_t(pitchCoefficient(uint32_t(q & 127))) << (q >> 7)) >> 1);
                break;
            }
            case 1: raw.dec = int32_t(decayCoefficient(uint32_t(((v * 80) >> 12) + 120))); break;          // DEC
            case 2: raw.rampK = int32_t((((v * v) >> 18) * v >> 14) + 3); break;                          // RAMP
            case 3: raw.rampD = int32_t(decayCoefficient(uint32_t((v * 70) >> 12))); break;               // RDEC
            case 4: raw.strt = int32_t((v << 9) & 0x01fffe00); break;                                       // STRT
            case 5: // NOIS
                if(w <= 0x1fff) { raw.nzLevel = int32_t(v << 8); raw.nzDecay = int32_t(decayCoefficient(0)); }
                else { raw.nzLevel = 0x200000; raw.nzDecay = int32_t(decayCoefficient(uint32_t((v * 40 - 0x50000) >> 12))); }
                break;
            case 6: raw.harm = int32_t((v << 9) & 0x01fffe00); break;                                       // HARM
            default: // CLIP
            {
                const int64_t d0 = 125 * v, t = (v * v) >> 14;
                raw.kneeHi = int32_t(0x1fffff - d0);
                raw.kneeLo = int32_t(d0 - 0x200000);
                raw.kneeGain = int32_t((t << 9) - t);
                if(w <= 0x1fff) { raw.thrHi = 0x7fffff; raw.thrLo = -0x800000; }
                else { const int64_t a = 100 * v; raw.thrHi = int32_t(0x1c7fff - a); raw.thrLo = int32_t(a - 0x1c8000); }
                break;
            }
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
        static constexpr std::array<double, parameterCount> defaultKnobs() { return {48, 72, 56, 40, 32, 32, 32, 0}; }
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
        // Machine-change initialisation: the noise seeds only.
        bool initSeeds()
        {
            if(!m_prepared) return false;
            m_state.noiseU = 0; m_state.noiseV = 1;
            return true;
        }
        // Trigger: the level is added to what is left (saturating), the start phase restarts, the
        // latched controls are copied. The last output sample (fade source) is not touched.
        bool trigger()
        {
            if(!m_prepared) return false;
            auto& s = m_state;
            s.env = lim(up24(int64_t(0x50c335) + s.env));
            s.counter = 10; s.ramp = 0x7ffcb9; s.window = 0;
            s.phase1Hi = s.phase1Lo = s.phase2Hi = s.phase2Lo = 0;
            s.thrHi = s.clipHi = m_controls.thrHi;
            s.thrLo = s.clipLo = m_controls.thrLo;
            s.noiseGain = m_controls.nzLevel;
            s.harmLevel = m_controls.harm;
            s.gainT1 = 0x7ffcb9; s.clipStep = 0x32; s.levelDecay2 = 0x7fdbb4;
            return true;
        }
        [[nodiscard]] const State& state() const { return m_state; }
        // Testing/continuation seam. Rejects words outside 24 bits, a start counter above 10 and a
        // window offset that is not a multiple of 32 within the window.
        bool setState(const State& s)
        {
            if(!m_prepared) return false;
            for(const int32_t w : {s.levelDecay2, s.gainT1, s.clipStep, s.env, s.ramp, s.clipHi, s.clipLo, s.phase1Hi, s.phase1Lo,
                                   s.last, s.thrHi, s.thrLo, s.noiseU, s.noiseV, s.noiseGain, s.phase2Hi, s.phase2Lo, s.harmLevel})
                if(!validWord(w)) return false;
            if(s.counter < 0 || s.counter > 10 || s.window < 0 || s.window % 32 != 0 || s.window > int32_t(windowLength) ||
               (s.counter != 0 && s.window + 32 > int32_t(windowLength))) return false;
            m_state = s;
            return true;
        }

        // Renders the next 32 output words. Returns false (state and output untouched) when
        // unprepared or when the tables are incomplete.
        bool processWords(const Tables& tables, WordBlock& output)
        {
            if(!m_prepared || !tables.valid()) return false;
            auto& s = m_state;
            const Raw& c = m_controls;

            // 1. noise: Fibonacci modulo 2^24, ten values held three samples, one held two
            std::array<int32_t, blockLength> noise{};
            {
                int32_t previous = s.noiseU, current = s.noiseV;
                size_t index = 0;
                for(int group = 0; group < 10; ++group)
                {
                    const int32_t next = wrap24(int64_t(previous) + current);
                    previous = current; current = next;
                    for(int k = 0; k < 3; ++k) noise[index++] = next;
                }
                const int32_t next = wrap24(int64_t(previous) + current);
                noise[index++] = next; noise[index++] = next;
                s.noiseU = current; s.noiseV = next;
            }
            // 2. level: the gain before the update is used
            for(auto& n : noise) n = lim(mpy(n, s.noiseGain));
            s.noiseGain = lim(mpy(c.nzDecay, s.noiseGain));

            // 3. start phase
            if(s.counter != 0)
            {
                --s.counter;
                if(s.counter == 9)
                {
                    int32_t x = s.last;
                    for(auto& out : output) { x = lim(mpy(x, 0x733333)); out = x; }
                    return true;
                }
                const size_t offset = size_t(s.window);
                s.window += 32;
                for(size_t i = 0; i < blockLength; ++i)
                {
                    const int64_t acc = 4 * mpy(tables.t2[offset + i], c.strt) + mpy(tables.t1[offset + i], s.gainT1) + up24(noise[i]);
                    output[i] = lim(acc);
                }
                return true;
            }

            // 4. main path
            std::array<int32_t, blockLength> x4{}, osc2{};
            const int64_t increment1 = int64_t(c.pitch) * (int64_t(1) << 18) + int64_t(s.ramp) * c.rampK;
            const int64_t increment2 = int64_t(c.pitch) * (int64_t(1) << 17) + int64_t(s.ramp) * c.rampK;
            oscillator(tables.sine, increment1, s.phase1Hi, s.phase1Lo, [&](size_t i, int32_t sine) { x4[i] = sine >> 2; });
            oscillator(tables.sine, increment2, s.phase2Hi, s.phase2Lo, [&](size_t i, int32_t sine) { osc2[i] = lim(up24(int64_t(sine) * 2)); });
            s.ramp = lim(mpy(s.ramp, c.rampD));
            for(size_t i = 0; i < blockLength; ++i) x4[i] = lim(up24(x4[i]) + (mpy(osc2[i], s.harmLevel) >> 4));
            s.harmLevel = lim(mpy(s.harmLevel, s.levelDecay2));

            // slewing clipper: thresholds from before this block's update
            const int32_t oldHi = s.thrHi, oldLo = s.thrLo;
            s.thrHi = lim(up24(int64_t(s.clipStep) + oldHi));
            s.thrLo = lim(up24(int64_t(oldLo) - s.clipStep));
            {
                int32_t rampHi = s.clipHi, rampLo = s.clipLo;
                for(size_t i = 0; i < blockLength; ++i)
                {
                    const int64_t b = -up24(x4[i]) >> 1;
                    int64_t o;
                    if(b > up24(oldHi))
                    {
                        const int64_t n = up24(int64_t(rampHi) - s.clipStep);
                        rampLo = oldLo; rampHi = lim(n); o = n * 2;
                    }
                    else if(b < up24(oldLo))
                    {
                        const int64_t n = up24(int64_t(rampLo) + s.clipStep);
                        rampHi = oldHi; rampLo = lim(n); o = n * 2;
                    }
                    else o = b * 2;
                    x4[i] = lim(o);
                }
                s.clipHi = rampHi; s.clipLo = rampLo;
            }

            // amplitude envelope with the noise burst
            {
                int32_t e = s.env;
                for(size_t i = 0; i < blockLength; ++i)
                {
                    const int64_t acc = mpy(e, x4[i]) + mpy(noise[i], e);
                    const int64_t next = mpy(e, c.dec);
                    x4[i] = lim(acc);
                    e = lim(next);
                }
                s.env = e;
            }

            // soft knee and gain, then the final sum
            for(size_t i = 0; i < blockLength; ++i)
            {
                int64_t a = up24(x4[i]);
                if(a >= up24(c.kneeHi)) a = mpy(lim(a - up24(c.kneeHi)), c.kneeHi) + up24(c.kneeHi);
                else if(a <= up24(c.kneeLo)) a = mpy(lim(a - up24(c.kneeLo)), c.kneeHi) + up24(c.kneeLo);
                const int32_t g = lim(a);
                const int32_t shaped = lim(a + mpy(c.kneeGain, g));
                output[i] = lim(up24((int64_t(shaped) + x4[i]) * 2));
            }
            s.last = output[blockLength - 1];
            return true;
        }

        // Float output: word / 2^23. Same as processWords.
        bool processBlock(const Tables& tables, Block& output)
        {
            WordBlock words{};
            if(!processWords(tables, words)) return false;
            for(size_t i = 0; i < blockLength; ++i) output[i] = float(words[i]) / 8388608.0f;
            return true;
        }

    private:
        static int64_t up24(int64_t v) { return v * 16777216; }
        static int64_t mpy(int64_t a, int64_t b) { return 2 * a * b; }
        // Data limiter of an accumulator moved to a word: floor(acc / 2^24), saturated to 24 bits.
        static int32_t lim(int64_t acc)
        {
            const int64_t w = acc >> 24;
            return w > maximumWord ? maximumWord : w < minimumWord ? minimumWord : int32_t(w);
        }
        static int32_t wrap24(int64_t v) { return int32_t(((v + 0x800000) & 0xffffff) - 0x800000); }
        static uint32_t pitchCoefficient(uint32_t index) { return uint32_t(std::round(2048.0 * std::exp2(index / 127.5))); }
        // The shared decay lookup of the machines, by table index 0..511.
        static uint32_t decayCoefficient(uint32_t index) { return GndControlCandidate::decayCoefficientForWord(index * 32); }

        // 48-bit phase accumulator: the integer part is masked to 15 bits before each lookup; the
        // stored phase is the unmasked sum after the last sample.
        template<class Sink>
        static void oscillator(const int32_t* sine, int64_t increment, int32_t& hi, int32_t& lo, Sink&& sink)
        {
            constexpr uint64_t mask48 = (uint64_t(1) << 48) - 1;
            const uint64_t step = uint64_t(increment) & mask48;
            uint64_t phase = (uint64_t(uint32_t(hi) & 0xffffff) << 24) | (uint32_t(lo) & 0xffffff);
            for(size_t i = 0; i < blockLength; ++i)
            {
                phase &= ~(uint64_t(0xff8000) << 24);
                sink(i, sine[(phase >> 24) & 0x7fff]);
                phase = (phase + step) & mask48;
            }
            hi = wrap24(int64_t(phase >> 24));
            lo = wrap24(int64_t(phase & 0xffffff));
        }

        Raw m_controls{};
        State m_state{};
        bool m_prepared = false;
    };
}
