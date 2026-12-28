#pragma once
// CAP2 Vinyl: the lo-fi set as one effect, a return (kind 43, key "vinyl") and an insert (kind 44, key "ins-vinyl") on the same code. Our own code, no port.
//   * Wow  = a slow pitch wobble: the signal is read back from a short delay line whose delay is  depth x (1 + m)  with m a sum of two sines (0.55 Hz and
//            1.41 Hz) and a slow seeded drift. Depth 100 % is +-24 samples at 44.1 kHz (0.54 ms), about +-0.35 % of pitch at the peak. Wow 0 reads the sample just
//            written, so the signal passes bit for bit and no latency is reported (the mean delay of a wobble is not a latency, as in a chorus).
//   * Crackle = seeded pops added to the signal: a Poisson stream of pops (up to 60 a second at 100 %), amplitude u^3 of a ceiling (many small, a few big), each a
//            two-sample alternating click, and a ten times denser stream of dust at a fifth of the size. Left and right share the pops; the right gets 60..100 % of
//            the size so the record has a little width.
//   * Noise = the noise floor: white noise through a one-pole low pass (about 7 kHz), -68 dBFS RMS at 1 % to -38 dBFS RMS at 100 % (the law is -60 to -30 dB on the white input); 0 is silent.
// The random numbers are an xorshift32 with a fixed seed (reset() reseeds it), so the same instance settings give the same samples on every host. Nothing
// allocates in process(); the delay line is built in prepare(). No libm per sample (a polynomial sine for the wobble).
#include "fnaMixProcessor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindVinyl = 43, kindInsertVinyl = 44;

        enum VinylParam : uint16_t { vinylWow = 0, vinylCrackle = 1, vinylNoise = 2 };

        inline constexpr std::array<ParamSpec, 3> vinylParams{{
            {vinylWow, "wow", 0, 100, 30, 0.0f, ParamSpec::Lin},
            {vinylCrackle, "crackle", 0, 100, 40, 0.0f, ParamSpec::Lin},
            {vinylNoise, "floor", 0, 100, 30, 0.0f, ParamSpec::Lin},
        }};

        class VinylProcessor final : public MixProcessor
        {
        public:
            static constexpr double maxWowSamples = 24.0;      // at 44.1 kHz, scaled with the rate
            static constexpr uint32_t seed = 0x2545F491u;

            bool prepare(const double rate, const uint32_t) override
            {
                m_rate = rate > 0 ? rate : 44100.0;
                const double scale = m_rate / 44100.0;
                m_wowMax = float(maxWowSamples * scale);
                m_size = 1;
                while(m_size < size_t(2.0 * maxWowSamples * scale) + 8) m_size <<= 1;
                m_line[0].assign(m_size, 0.0f);
                m_line[1].assign(m_size, 0.0f);
                m_mask = m_size - 1;
                m_wowInc1 = float(0.55 / m_rate);
                m_wowInc2 = float(1.41 / m_rate);
                m_driftCoef = float(1.0 - std::exp(-1.0 / (0.7 * m_rate)));
                m_driftEvery = uint32_t(0.9 * m_rate);
                design();
                reset();
                return true;
            }

            void reset() override
            {
                m_rng = seed;
                m_pos = 0;
                m_ph1 = 0.0f; m_ph2 = 0.25f; m_drift = 0.0f; m_driftTarget = 0.0f; m_driftLeft = 0;
                m_pop[0] = m_pop[1] = 0.0f;
                m_lp[0] = m_lp[1] = 0.0f;
                std::fill(m_line[0].begin(), m_line[0].end(), 0.0f);
                std::fill(m_line[1].begin(), m_line[1].end(), 0.0f);
            }

            void setParam(const uint16_t id, const float value) override
            {
                if(id >= vinylParams.size() || !std::isfinite(value)) return;
                m_values[id] = std::clamp(value, vinylParams[id].min, vinylParams[id].max);
                design();
            }

            void process(float* l, float* r, const uint32_t n) override
            {
                if(m_size == 0) return;
                float* ch[2] = {l, r};
                for(uint32_t i = 0; i < n; ++i)
                {
                    float x[2] = {ch[0][i], ch[1][i]};
                    if(!std::isfinite(x[0])) x[0] = 0.0f;
                    if(!std::isfinite(x[1])) x[1] = 0.0f;
                    // wow
                    if(m_wowDepth > 0.0f)
                    {
                        m_ph1 += m_wowInc1; if(m_ph1 >= 1.0f) m_ph1 -= 1.0f;
                        m_ph2 += m_wowInc2; if(m_ph2 >= 1.0f) m_ph2 -= 1.0f;
                        if(m_driftLeft == 0) { m_driftLeft = m_driftEvery; m_driftTarget = noise() * 2.0f - 1.0f; }
                        --m_driftLeft;
                        m_drift += m_driftCoef * (m_driftTarget - m_drift);
                        const float m = 0.55f * sine(m_ph1) + 0.25f * sine(m_ph2) + 0.2f * m_drift;   // -1 .. 1
                        const float d = m_wowDepth * (1.0f + m);
                        const size_t di = size_t(d);
                        const float fr = d - float(di);
                        for(int c = 0; c < 2; ++c)
                        {
                            m_line[c][m_pos & m_mask] = x[c];
                            const float a = m_line[c][(m_pos - di) & m_mask], b = m_line[c][(m_pos - di - 1) & m_mask];
                            x[c] = a + (b - a) * fr;
                        }
                        ++m_pos;
                    }
                    // crackle
                    if(m_popThresh)
                    {
                        const uint32_t u = next();
                        if(u < m_popThresh) pop(m_popCeiling, 1.0f);
                        else if(u < m_popThresh + m_dustThresh) pop(m_popCeiling * 0.2f, 0.0f);
                        for(int c = 0; c < 2; ++c)
                        {
                            x[c] += m_pop[c];
                            m_pop[c] *= -0.55f;
                            if(std::fabs(m_pop[c]) < 1e-6f) m_pop[c] = 0.0f;
                        }
                    }
                    // noise floor
                    if(m_noiseGain > 0.0f)
                        for(int c = 0; c < 2; ++c)
                        {
                            m_lp[c] += 0.6f * (noise() * 2.0f - 1.0f - m_lp[c]);
                            x[c] += m_lp[c] * m_noiseGain;
                        }
                    ch[0][i] = x[0]; ch[1][i] = x[1];
                }
                if(m_wowDepth == 0.0f) m_pos = 0;
            }

            [[nodiscard]] bool stereo() const override { return true; }   // its noise and crackle differ per channel: a track chain with it runs stereo
            [[nodiscard]] bool tailActive() const override { return m_pop[0] != 0.0f || m_pop[1] != 0.0f; }
            [[nodiscard]] bool neutral() const override { return m_values[vinylWow] == 0.0f && m_values[vinylCrackle] == 0.0f && m_values[vinylNoise] == 0.0f; }

        private:
            uint32_t next() { m_rng ^= m_rng << 13; m_rng ^= m_rng >> 17; m_rng ^= m_rng << 5; return m_rng; }
            float noise() { return float(next() >> 8) * (1.0f / 16777216.0f); }   // 0 .. 1
            // phase 0..1 to about sin(2 pi p): a triangle shaped by the cubic that gives the sine its round top
            static float sine(const float p)
            {
                const float tri = 4.0f * std::fabs(p - 0.5f) - 1.0f;   // 1 at 0, -1 at 0.5
                return tri * (1.5f - 0.5f * tri * tri);
            }
            void pop(const float ceiling, const float widthFrom)
            {
                const float u = noise();
                const float amp = ceiling * u * u * u;
                const float sign = (next() & 1u) ? 1.0f : -1.0f;
                m_pop[0] += sign * amp;
                m_pop[1] += sign * amp * (0.6f + 0.4f * (widthFrom > 0.0f ? noise() : 1.0f));
            }
            void design()
            {
                m_wowDepth = m_wowMax * m_values[vinylWow] / 100.0f;
                const double c = double(m_values[vinylCrackle]) / 100.0;
                const double popsPerSecond = 60.0 * c;
                m_popThresh = uint32_t(std::min(4.0e9, popsPerSecond / m_rate * 4294967296.0));
                m_dustThresh = c > 0.0 ? uint32_t(std::min(4.0e9, 10.0 * popsPerSecond / m_rate * 4294967296.0)) : 0u;
                m_popCeiling = float(0.12 + 0.2 * c);
                const double nz = double(m_values[vinylNoise]);
                m_noiseGain = nz > 0.0 ? float(std::pow(10.0, (-60.0 + 30.0 * (nz - 1.0) / 99.0) / 20.0)) : 0.0f;
            }

            std::array<float, 3> m_values{vinylParams[0].def, vinylParams[1].def, vinylParams[2].def};
            double m_rate = 44100.0;
            std::array<std::vector<float>, 2> m_line;
            size_t m_size = 0, m_mask = 0, m_pos = 0;
            uint32_t m_rng = seed;
            float m_wowMax = 24.0f, m_wowDepth = 0.0f;
            float m_wowInc1 = 0.0f, m_wowInc2 = 0.0f, m_ph1 = 0.0f, m_ph2 = 0.25f;
            float m_drift = 0.0f, m_driftTarget = 0.0f, m_driftCoef = 0.0f;
            uint32_t m_driftEvery = 1, m_driftLeft = 0;
            uint32_t m_popThresh = 0, m_dustThresh = 0;
            float m_popCeiling = 0.0f, m_noiseGain = 0.0f;
            std::array<float, 2> m_pop{}, m_lp{};
        };
    }
}
