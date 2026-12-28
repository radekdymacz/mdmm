#pragma once
// Low Align: the phase of the low end, an insert kind (id 58, key "ins-lowalign"). Our own code (docs/genres/11-techno-sound-design-gaps.md row 12). Kick and bass add up
// loudest in the mono sum when their low ends are in phase: Flip turns everything below Split upside down (smoothed over 5 ms, no click) and Delay moves it later by 0 to 5 ms
// (fractional, linear interpolation, smoothed). Slide Delay on the bass until the sum is loudest.
//   The split is a Linkwitz-Riley 4th order crossover (two Butterworth biquads per branch) whose branches sum back to an all-pass: with Flip off and Delay 0 the sound keeps its
//   level at every frequency, and the slot is neutral (skipped bit for bit, cleared when it wakes). Per sample, no libm, allocation only in prepare().
#include "fnaMixBiquad.h"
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
        inline constexpr uint16_t kindInsertLowAlign = 58;

        enum LowAlignParam : uint16_t { laSplit, laFlip, laDelay, laCount };

        inline constexpr std::array<ParamSpec, laCount> lowAlignParams{{
            {laSplit, "lasplit", 40, 400, 121.0f, 0.0f, ParamSpec::Log},
            {laFlip,  "laflip",  0,  1,   0,      0.0f, ParamSpec::Step},
            {laDelay, "ladelay", 0,  5,   0,      0.0f, ParamSpec::Lin},
        }};

        class LowAlign final : public MixProcessor
        {
        public:
            bool prepare(const double rate, const uint32_t) override
            {
                if(!(rate > 0)) return false;
                m_rate = rate;
                m_ring[0].assign(size_t(std::ceil(0.0052 * rate)) + 8, 0.0f);
                m_ring[1].assign(m_ring[0].size(), 0.0f);
                m_glide = float(1.0 - std::exp(-1.0 / (0.005 * rate)));
                for(size_t i = 0; i < laCount; ++i) m_p[i] = lowAlignParams[i].def;
                design();
                m_wasNeutral = neutral();
                clearState();
                return true;
            }
            void reset() override { clearState(); }
            void setParam(const uint16_t id, const float value) override
            {
                if(id >= laCount || !std::isfinite(value)) return;
                m_p[id] = std::clamp(value, lowAlignParams[id].min, lowAlignParams[id].max);
                design();
                const bool now = neutral();
                if(m_wasNeutral && !now) clearState();   // it slept: wake clean
                m_wasNeutral = now;
            }
            void process(float* l, float* r, const uint32_t n) override
            {
                const size_t ringN = m_ring[0].size();
                float peak = 0.0f;
                for(uint32_t i = 0; i < n; ++i)
                {
                    m_pol += (m_polTarget - m_pol) * m_glide; if(std::fabs(m_polTarget - m_pol) < 1e-4f) m_pol = m_polTarget;
                    m_delay += (m_delayTarget - m_delay) * m_glide; if(std::fabs(m_delayTarget - m_delay) < 1e-4f) m_delay = m_delayTarget;
                    float* io[2] = {l, r};
                    for(int c = 0; c < 2; ++c)
                    {
                        const float x = io[c][i];
                        auto& s = m_f[c];
                        const float low = s.lp2.tick(m_lp, s.lp1.tick(m_lp, x)), high = s.hp2.tick(m_hp, s.hp1.tick(m_hp, x));
                        auto& ring = m_ring[c];
                        ring[m_w] = low;
                        float lowOut = low;
                        if(m_delay > 0.0f)
                        {
                            const size_t whole = size_t(m_delay);
                            const float frac = m_delay - float(whole);
                            const size_t i0 = (m_w + ringN - whole) % ringN, i1 = (i0 + ringN - 1) % ringN;
                            lowOut = ring[i0] + (ring[i1] - ring[i0]) * frac;
                        }
                        const float y = lowOut * m_pol + high;
                        io[c][i] = y;
                        peak = std::max(peak, std::fabs(y));
                    }
                    if(++m_w >= ringN) m_w = 0;
                }
                for(auto& s : m_f) { s.lp1.flush(); s.lp2.flush(); s.hp1.flush(); s.hp2.flush(); }
                if(!std::isfinite(peak)) { clearState(); return; }
                m_quiet = peak > 1e-9f;
            }
            [[nodiscard]] bool tailActive() const override { return m_quiet; }
            [[nodiscard]] bool neutral() const override { return m_p[laFlip] < 0.5f && m_p[laDelay] < 0.005f; }

        private:
            void design()
            {
                m_lp = BiquadCoef::lowPass(m_p[laSplit], butterworthQ(1, 0), m_rate);
                m_hp = BiquadCoef::highPass(m_p[laSplit], butterworthQ(1, 0), m_rate);
                m_polTarget = m_p[laFlip] >= 0.5f ? -1.0f : 1.0f;
                m_delayTarget = float(double(m_p[laDelay]) * 0.001 * m_rate);
            }
            void clearState()
            {
                for(auto& s : m_f) s = Filters{};
                for(auto& r : m_ring) std::fill(r.begin(), r.end(), 0.0f);
                m_w = 0; m_pol = m_polTarget; m_delay = m_delayTarget; m_quiet = false;
            }
            struct Filters { BiquadState lp1, lp2, hp1, hp2; };
            double m_rate = 44100.0;
            std::array<float, laCount> m_p{};
            BiquadCoef m_lp{}, m_hp{};
            std::array<Filters, 2> m_f{};
            std::array<std::vector<float>, 2> m_ring;
            size_t m_w = 0;
            float m_polTarget = 1, m_pol = 1, m_delayTarget = 0, m_delay = 0, m_glide = 0.01f;
            bool m_wasNeutral = false, m_quiet = false;
        };
    }
}
