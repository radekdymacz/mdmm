#pragma once
// Cut Filter: a high pass and a low pass with a slope choice, an insert kind (id 59, key "ins-cutfilter"). Our own code (Butterworth sections of the RBJ cookbook, fnaMixBiquad.h).
// docs/genres/11-techno-sound-design-gaps.md rows 5, 35, 38: cut the sub from everything that is not the kick or the bass, band-limit a bass between 30 Hz and 4 kHz.
// Each side is Off, 12, 24 or 48 dB per octave (1, 2 or 4 Butterworth sections). Both Off is neutral: the slot is skipped bit for bit. Linear; the design is once per block and
// nothing is smoothed inside it, so the block split changes nothing. Each section keeps its state when the other side changes.
#include "fnaMixBiquad.h"
#include "fnaMixProcessor.h"

#include <array>
#include <cstdint>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindInsertCutFilter = 59;

        enum CutFilterParam : uint16_t { cfHpFreq, cfHpSlope, cfLpFreq, cfLpSlope, cfCount };

        inline constexpr std::array<ParamSpec, cfCount> cutFilterParams{{
            {cfHpFreq,  "cfhp",  20,   500,   20,    0.0f, ParamSpec::Log},
            {cfHpSlope, "cfhps", 0,    3,     0,     0.0f, ParamSpec::Step},
            {cfLpFreq,  "cflp",  1000, 20000, 20000, 0.0f, ParamSpec::Log},
            {cfLpSlope, "cflps", 0,    3,     0,     0.0f, ParamSpec::Step},
        }};

        class CutFilterProcessor final : public MixProcessor
        {
        public:
            static constexpr int slots = 8;   // 0..3 high pass, 4..7 low pass

            bool prepare(const double rate, const uint32_t) override
            {
                if(!(rate > 0)) return false;
                m_rate = rate;
                for(size_t i = 0; i < cfCount; ++i) m_p[i] = cutFilterParams[i].def;
                m_dirty = true;
                reset();
                return true;
            }
            void reset() override { for(auto& ch : m_state) for(auto& s : ch) s.clear(); m_tail = false; }
            void setParam(const uint16_t id, const float value) override
            {
                if(id >= cfCount || !std::isfinite(value)) return;
                m_p[id] = std::clamp(value, cutFilterParams[id].min, cutFilterParams[id].max);
                m_dirty = true;
            }
            void process(float* l, float* r, const uint32_t n) override
            {
                if(m_dirty) design();
                if(m_count == 0) return;
                float peak = 0.0f;
                for(uint32_t i = 0; i < n; ++i)
                {
                    float a = l[i], b = r[i];
                    for(int k = 0; k < m_count; ++k)
                    {
                        const size_t s = size_t(m_slot[size_t(k)]);
                        a = m_state[0][s].tick(m_coef[size_t(k)], a);
                        b = m_state[1][s].tick(m_coef[size_t(k)], b);
                    }
                    l[i] = a; r[i] = b;
                    peak = std::max(peak, std::max(std::fabs(a), std::fabs(b)));
                }
                for(auto& ch : m_state) for(auto& s : ch) s.flush();
                if(!std::isfinite(peak)) { reset(); return; }
                m_tail = peak > 1e-9f;
            }
            [[nodiscard]] bool tailActive() const override { return m_count != 0 && m_tail; }
            [[nodiscard]] bool neutral() const override { return m_p[cfHpSlope] < 0.5f && m_p[cfLpSlope] < 0.5f; }

        private:
            void design()
            {
                m_dirty = false;
                m_count = 0;
                const int hp = int(m_p[cfHpSlope] + 0.5f), lp = int(m_p[cfLpSlope] + 0.5f);   // 0 off, 1 12 dB, 2 24 dB, 3 48 dB
                const int hpSections = hp == 3 ? 4 : hp, lpSections = lp == 3 ? 4 : lp;
                for(int s = 0; s < hpSections; ++s) { m_slot[size_t(m_count)] = s; m_coef[size_t(m_count++)] = BiquadCoef::highPass(m_p[cfHpFreq], butterworthQ(hpSections, s), m_rate); }
                for(int s = 0; s < lpSections; ++s) { m_slot[size_t(m_count)] = 4 + s; m_coef[size_t(m_count++)] = BiquadCoef::lowPass(m_p[cfLpFreq], butterworthQ(lpSections, s), m_rate); }
            }
            double m_rate = 44100.0;
            std::array<float, cfCount> m_p{};
            bool m_dirty = true, m_tail = false;
            int m_count = 0;
            std::array<BiquadCoef, slots> m_coef{};
            std::array<int, slots> m_slot{};
            std::array<std::array<BiquadState, slots>, 2> m_state{};
        };
    }
}
