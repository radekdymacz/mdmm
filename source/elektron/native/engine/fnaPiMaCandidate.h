#pragma once

#include "fnaMdVoiceFloat.h"
#include "fnaTrxArith.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // Independent P-I-MA (granular noise-grain resonator, original id 68) source, written from the arithmetic specified in
    // docs/DSP-MD.md (P-I-MA (granular noise-grain resonator, maracas) machine review): words of 24 bits, accumulators of 56 bits held in an int64, a limiter after every accumulate. Per
    // 32-sample block, forever and without a start sequence, it renders
    //   a 24-bit additive Fibonacci noise generator (full scale),
    //   a leaky integrator ("grain envelope") that receives a pulse of height `level` whenever |noise| <= threshold,
    //   the noise multiplied by that envelope and by the gain,
    //   a two-pole all-pole resonator (angle and radius from the CPU), and
    //   a one-sample-delayed first difference of the resonator output,
    // while the pulse height decays by a constant factor per sample. No sampled data is read.
    //
    // Quirks kept on purpose (all proven against the original, docs/DSP-MD.md (P-I-MA (granular noise-grain resonator, maracas) machine review) section "Quirks"): the grain test uses the very
    // noise sample that is then modulated; the difference is taken against the resonator state BEFORE this sample's update
    // (two samples after an init are silent); the noise seeds are written by init only (a machine change), not by a trigger;
    // a trigger sets the pulse height directly (it does not add) and keeps every other state.
    //
    // The CPU writer's tables (grain threshold, two gain factors, resonator angle) come from the original or from FNA's own
    // laws (fnaPiMaTables.h); the 512-entry decay table is a closed form shared by both. No allocation, no locks.
    class PiMaCandidate
    {
    public:
        static constexpr size_t blockLength = 32;
        static constexpr size_t tableLength = 128;       // Ta, Tb, Tc, Td
        static constexpr size_t decayLength = 512;       // DT (closed form)
        static constexpr size_t knobCount = 5;           // GRNS DEC GLEN SIZE HARD
        static constexpr size_t effectiveWordCount = 8;  // the CPU writer reads eight effective words; three have no effect
        static constexpr int32_t noiseSeedA = 0x2228, noiseSeedB = 0x442, triggerLevel = 0x66666;
        using Block = std::array<float, blockLength>;
        using WordBlock = std::array<int32_t, blockLength>;
        using EffectiveWords = std::array<uint32_t, effectiveWordCount>;
        using KnobWords = std::array<uint16_t, knobCount>;

        // The effective word that each positional knob drives (GRNS = w0, DEC = w1, GLEN = w2, SIZE = w4, HARD = w5); w3, w6 and
        // w7 are ignored by the CPU writer.
        static constexpr std::array<size_t, knobCount> knobWord{0, 1, 2, 4, 5};

        // Borrowed. threshold, gainGrains, gainLength, angle: 128 words each; decay: 512 words.
        struct Tables
        {
            const int32_t* threshold = nullptr;
            const int32_t* gainGrains = nullptr;
            const int32_t* gainLength = nullptr;
            const int32_t* angle = nullptr;
            const int32_t* decay = nullptr;
            [[nodiscard]] bool valid() const { return threshold && gainGrains && gainLength && angle && decay; }
        };

        // The six control words the CPU writer puts into the voice record (y1..y6), signed 24-bit. They are written together on
        // every note and every parameter change; there is no note-only word and no enable flag.
        struct Raw
        {
            int32_t threshold = 0;     // y1 grain threshold
            int32_t gain = 0;          // y2 gain applied to the grain-enveloped noise
            int32_t pulseDecay = 0;    // y3 pulse height factor per sample
            int32_t leak = 0;          // y4 grain integrator leak per sample
            int32_t c1 = 0;            // y5 resonator coefficient -r cos(theta)
            int32_t c2 = 0;            // y6 resonator coefficient r^2
            bool operator==(const Raw& o) const
            {
                return threshold == o.threshold && gain == o.gain && pulseDecay == o.pulseDecay && leak == o.leak && c1 == o.c1 && c2 == o.c2;
            }
        };

        // What a track stores: the five effective knob words (14-bit, 128 * knob when set by a knob) and the six control words
        // derived from them through the writer's laws and the table source that was current when they were set.
        struct Controls
        {
            KnobWords words{};
            Raw raw{};
        };

        // The per-voice DSP state, signed 24-bit words. The record words y9 and yc are zeroed by init and never read: not state.
        struct State
        {
            int32_t level = 0;              // y7 pulse height, decays per sample
            int32_t integrator = 0;         // y8 grain integrator
            int32_t s1 = 0, s2 = 0;         // ya, yb resonator output history
            int32_t noiseA = 0, noiseB = 0; // yd, ye Fibonacci pair
            int32_t previous = 0;           // yf delayed value for the first difference
            bool operator==(const State& o) const
            {
                return level == o.level && integrator == o.integrator && s1 == o.s1 && s2 == o.s2 && noiseA == o.noiseA &&
                       noiseB == o.noiseB && previous == o.previous;
            }
        };
        static constexpr size_t stateWordCount = 7;

        static constexpr int32_t minimumWord = trxArith::minimumWord, maximumWord = trxArith::maximumWord;
        static bool validWord(int64_t w) { return trxArith::validWord(w); }
        static bool validRaw(const Raw& r)
        {
            return validWord(r.threshold) && validWord(r.gain) && validWord(r.pulseDecay) && validWord(r.leak) && validWord(r.c1) && validWord(r.c2);
        }
        static bool validControls(const Controls& c)
        {
            for(const auto w : c.words) if(w > 16383) return false;
            return validRaw(c.raw);
        }

        // ---- control laws (CPU writer, eight effective 14-bit words) ----
        // threshold = Ta[w0 >> 7]; gain = low 24 bits of Tb[w0 >> 7] * Tc[w2 >> 7]; pulseDecay = DT[256 + (w1 >> 7)];
        // leak = DT[128 + (w2 >> 7)]; with d = DT[w5 >> 8] >> 8: c1 = (Td[w4 >> 7] * d) >> 8, c2 = (d * d) >> 7.
        static bool fromEffectiveWords(const EffectiveWords& w, const Tables& t, Raw& out)
        {
            if(!t.valid()) return false;
            for(const auto word : w) if(word > 16383) return false;
            Raw r;
            r.threshold = t.threshold[w[0] >> 7];
            r.gain = trxArith::wrap24(int64_t(t.gainGrains[w[0] >> 7]) * int64_t(t.gainLength[w[2] >> 7]));
            r.pulseDecay = t.decay[0x100 + (w[1] >> 7)];
            r.leak = t.decay[0x80 + (w[2] >> 7)];
            const int64_t d = int64_t(t.decay[w[5] >> 8]) >> 8;
            r.c1 = trxArith::wrap24(wrap32(int64_t(t.angle[w[4] >> 7]) * d) >> 8);
            r.c2 = trxArith::wrap24(wrap32(d * d) >> 7);
            out = r;
            return true;
        }
        // The five knob words fill their effective words; the three ignored words are zero.
        static EffectiveWords effectiveWords(const KnobWords& words)
        {
            EffectiveWords w{};
            for(size_t i = 0; i < knobCount; ++i) w[knobWord[i]] = words[i];
            return w;
        }
        static bool fromKnobWords(const KnobWords& words, const Tables& t, Controls& out)
        {
            Controls next;
            next.words = words;
            if(!fromEffectiveWords(effectiveWords(words), t, next.raw)) return false;
            out = next;
            return true;
        }
        // One knob moved (index 0..4: GRNS DEC GLEN SIZE HARD); the other words are kept and the six control words recomputed
        // (gain depends on GRNS and GLEN, the resonator coefficients on SIZE and HARD).
        static bool setWord(Controls& c, size_t index, uint32_t word, const Tables& t)
        {
            if(index >= knobCount || word > 16383) return false;
            KnobWords next = c.words;
            next[index] = uint16_t(word);
            return fromKnobWords(next, t, c);
        }
        static bool validKnob(double knob) { return knob >= 0 && knob <= 127 && knob == double(uint32_t(knob)); }
        static bool fromKnobs(const std::array<double, knobCount>& knobs, const Tables& t, Controls& out)
        {
            KnobWords words{};
            for(size_t i = 0; i < knobCount; ++i)
            {
                if(!validKnob(knobs[i])) return false;
                words[i] = uint16_t(uint32_t(knobs[i]) * 128);
            }
            return fromKnobWords(words, t, out);
        }
        // FNA's defaults (not recovered): GRNS 64, DEC 64, GLEN 64, SIZE 64, HARD 64.
        static constexpr std::array<double, knobCount> defaultKnobs() { return {64, 64, 64, 64, 64}; }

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
            if(!m_prepared || !validRaw(raw)) return false;
            m_controls = raw;
            return true;
        }
        [[nodiscard]] const Raw& controls() const { return m_controls; }
        // Machine-change initialisation: the pulse height, integrator, resonator history and difference memory are cleared, the
        // noise generator is reseeded. A trigger never touches the noise.
        bool init()
        {
            if(!m_prepared) return false;
            m_state = {};
            m_state.noiseA = noiseSeedA; m_state.noiseB = noiseSeedB;
            return true;
        }
        // Trigger: the pulse height is set (not added); the noise, integrator, resonator and difference memory are kept.
        bool trigger()
        {
            if(!m_prepared) return false;
            m_state.level = triggerLevel;
            return true;
        }
        [[nodiscard]] const State& state() const { return m_state; }
        // Testing/continuation seam: any state of 24-bit words.
        bool setState(const State& s)
        {
            if(!m_prepared) return false;
            for(const int32_t w : {s.level, s.integrator, s.s1, s.s2, s.noiseA, s.noiseB, s.previous}) if(!validWord(w)) return false;
            m_state = s;
            return true;
        }

        // Renders the next 32 output words. Returns false (state and output untouched) when unprepared.
        bool processWords(WordBlock& output)
        {
            using namespace trxArith;
            if(!m_prepared) return false;
            auto& s = m_state;
            const Raw& c = m_controls;

            // 1. noise: u[n] = u[n-2] + u[n-1] modulo 2^24, 32 values per block; the pair carries over
            std::array<int32_t, blockLength> noise{};
            {
                uint32_t a = uint32_t(s.noiseA) & 0xffffff, b = uint32_t(s.noiseB) & 0xffffff;
                for(size_t k = 0; k < blockLength; ++k)
                {
                    const uint32_t sum = (a + b) & 0xffffff;
                    noise[k] = wrap24(sum);
                    a = b; b = sum;
                }
                s.noiseA = wrap24(a); s.noiseB = wrap24(b);
            }

            // 2. per sample: grain integrator, modulation, resonator, delayed difference, pulse decay
            for(size_t i = 0; i < blockLength; ++i)
            {
                const int32_t n = noise[i];
                int64_t acc = mpy(c.leak, s.integrator);
                if(int64_t(n < 0 ? -int64_t(n) : int64_t(n)) <= c.threshold) acc += up24(s.level);   // a grain starts
                const int32_t envelope = lim(acc);
                s.integrator = envelope;
                const int32_t grain = lim(roundHigh(mpy(envelope, n)));
                const int64_t scaled = roundHigh(mpy(c.gain, grain));
                int64_t a = scaled * 4;                                                                // gain 8 against the half-scale shift
                a = roundHigh(a - mpy(c.c1, s.s1));
                a = a * 2;
                a = roundHigh(a - mpy(c.c2, s.s2));
                s.s2 = s.s1;
                s.s1 = lim(a);
                output[i] = lim(up24(s.s2) - up24(s.previous));                                        // out = s[n-1] - s[n-2]
                s.previous = s.s2;
                s.level = lim(mpy(s.level, c.pulseDecay));
            }
            return true;
        }

        // The product path (mdvoice::VoicePath::Float, the default): the noise generator and the grain test stay exact integers, the audio (grain integrator,
        // modulation, resonator, difference) runs in float; the state words are converted at the block edges (stored truncated toward zero).
        // Exact renders processWords, the oracle.
        void setVoicePath(const mdvoice::VoicePath path) { m_path = path; }
        [[nodiscard]] mdvoice::VoicePath voicePath() const { return m_path; }

        // Float output: word / 2^23 on the oracle path.
        bool processBlock(Block& output)
        {
            if(m_path == mdvoice::VoicePath::Float) return processFloat(output);
            WordBlock words{};
            if(!processWords(words)) return false;
            for(size_t i = 0; i < blockLength; ++i) output[i] = float(words[i]) / 8388608.0f;
            return true;
        }

        // One block in float. Output level: kOutputLevel x the original's word scale (a default hit at the MD internal level).
        static constexpr float kOutputLevel = 1.0f;
        bool processFloat(Block& output)
        {
            using mdvoice::word;
            using mdvoice::sat;
            using mdvoice::wordD;
            using mdvoice::satD;
            if(!m_prepared) return false;
            auto& s = m_state;
            const Raw& c = m_controls;

            // 1. noise (exact integers), the grain test on the same sample
            std::array<int32_t, blockLength> noise{};
            std::array<bool, blockLength> grain{};
            {
                uint32_t a = uint32_t(s.noiseA) & 0xffffff, b = uint32_t(s.noiseB) & 0xffffff;
                for(size_t k = 0; k < blockLength; ++k)
                {
                    const uint32_t sum = (a + b) & 0xffffff;
                    const int32_t n = trxArith::wrap24(sum);
                    noise[k] = n;
                    grain[k] = int64_t(n < 0 ? -int64_t(n) : int64_t(n)) <= c.threshold;
                    a = b; b = sum;
                }
                s.noiseA = trxArith::wrap24(a); s.noiseB = trxArith::wrap24(b);
            }

            // 2. per sample: the grain integrator and the pulse height stay exact integer words (their floor in the original makes the pulse height ramp down
            //    linearly in its last -36 dB and the integrator settle to zero: audible in a maracas tail), then modulation, resonator
            //    (y = 8 g - 2 c1 y1 - c2 y2) and the delayed difference in float
            const float gain8 = 8.0f * word(c.gain);
            const double c1 = 2.0 * wordD(c.c1), c2 = wordD(c.c2);
            auto& f = m_float;
            if(s.s1 != f.written.s1) f.s1 = wordD(s.s1);
            if(s.s2 != f.written.s2) f.s2 = wordD(s.s2);
            if(s.previous != f.written.previous) f.previous = wordD(s.previous);
            int32_t level = s.level, integrator = s.integrator;
            double s1 = f.s1, s2 = f.s2, previous = f.previous;
            for(size_t i = 0; i < blockLength; ++i)
            {
                int64_t acc = trxArith::mpy(c.leak, integrator);
                if(grain[i]) acc += trxArith::up24(level);
                const int32_t envelope = trxArith::lim(acc);
                integrator = envelope;
                const float g = sat(word(envelope) * word(noise[i]));
                const double y = satD(double(gain8 * g) - c1 * s1 - c2 * s2);
                s2 = s1;
                s1 = y;
                // s2 (the output below) is the value before this sample's update, as the original
                output[i] = float(s2 - previous) * kOutputLevel;
                previous = s2;
                level = trxArith::lim(trxArith::mpy(level, c.pulseDecay));
            }
            mdvoice::flush(s1); mdvoice::flush(s2); mdvoice::flush(previous);
            f.s1 = s1; f.s2 = s2; f.previous = previous;
            s.level = level;
            s.integrator = integrator;
            s.s1 = f.written.s1 = mdvoice::toWord(float(s1)); s.s2 = f.written.s2 = mdvoice::toWord(float(s2));
            s.previous = f.written.previous = mdvoice::toWord(float(previous));
            return true;
        }

    private:
        // Convergent rounding of an accumulator to its high word (ties to the even high word); the low word becomes zero.
        static int64_t roundHigh(int64_t acc)
        {
            const int64_t low = acc & 0xffffff;
            int64_t rounded = (acc + 0x800000) & ~int64_t(0xffffff);
            if(low == 0x800000) rounded &= ~(int64_t(1) << 24);
            return rounded;
        }
        // A 32-bit signed product as the CPU forms it.
        static int64_t wrap32(int64_t v) { return int64_t(int32_t(uint32_t(uint64_t(v) & 0xffffffffu))); }

        Raw m_controls{};
        State m_state{};
        // The float path's state at full precision, and the words it last wrote (a word that differs was changed from outside).
        struct FloatState
        {
            double s1 = 0, s2 = 0, previous = 0;
            State written{};
        };
        FloatState m_float{};
        mdvoice::VoicePath m_path = mdvoice::defaultPath();
        bool m_prepared = false;
    };
}
