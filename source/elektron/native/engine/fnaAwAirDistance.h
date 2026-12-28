#pragma once
// The Air / Distance insert kind (docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 13, M43): one knob that is the Air insert (M42) above centre and the Distance
// insert (M38) below it. Centre is exact bypass (neutral(), the wrapper skips the slot bit-exactly). No new DSP: it owns one AirProcessor and one
// DistanceProcessor (Airwindows Air2 and Distance ports, MIT, docs/PROVENANCE.md) and runs only the side the knob points to.
// Knob law: k = value / 100 in -1..1. Up (k > 0): Air = k, Sparkle = 0.7 k, Top = 0.5 k (the Air insert's own bands and cubic law), Silk 0,
// Amount 25 % (unity). Down (k < 0): Distance = |k| 100 %, blended in with weight min(1, 4 |k|) so the first turn is not a jump (Distance at 0 is a
// gentle roll-off, not neutral). Both sides glide: Air's intensities ramp over each block, the Distance weight ramps linearly per sample, and a
// Distance that wakes up starts clean at weight 0. A swap from one side to the other therefore crosses centre within one or two blocks, click-free.
// No latency. tailActive() while either side rings.
#include "fnaAwAir.h"
#include "fnaAwDistance.h"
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
        inline constexpr uint16_t kindInsertAirDistance = 39;

        enum AirDistanceParam : uint16_t { airDistanceKnob = 0 };

        inline constexpr std::array<ParamSpec, 1> airDistanceParams{{
            {airDistanceKnob, "airdist", -100, 100, 0, 0.0f, ParamSpec::Lin},
        }};

        class AirDistanceProcessor final : public MixProcessor
        {
        public:
            bool prepare(const double rate, const uint32_t maxBlock) override
            {
                m_maxBlock = std::max<uint32_t>(1, maxBlock);
                for(auto& c : m_dry) c.assign(m_maxBlock, 0.0f);
                if(!m_air.prepare(rate, maxBlock) || !m_dist.prepare(rate, maxBlock)) return false;
                design();
                reset();
                return true;
            }

            void reset() override
            {
                m_air.reset();
                m_dist.reset();
                m_w = m_wTarget;
                m_distOn = m_wTarget > 0.0;
            }

            void setParam(const uint16_t id, const float value) override
            {
                if(id != airDistanceKnob || !std::isfinite(value)) return;
                m_knob = std::clamp(value, airDistanceParams[0].min, airDistanceParams[0].max);
                design();
            }

            void process(float* l, float* r, const uint32_t n) override
            {
                for(uint32_t at = 0; at < n; at += m_maxBlock)
                {
                    const uint32_t len = std::min(m_maxBlock, n - at);
                    block(l + at, r + at, len);
                }
            }

            [[nodiscard]] bool tailActive() const override { return m_air.tailActive() || (m_distOn && m_dist.tailActive()); }
            [[nodiscard]] bool neutral() const override { return m_air.neutral() && !m_distOn && m_wTarget == 0.0 && m_w == 0.0; }

        private:
            void block(float* l, float* r, const uint32_t n)
            {
                if(!m_air.neutral() || m_air.tailActive()) m_air.process(l, r, n);
                if(m_wTarget == 0.0 && m_w == 0.0) { m_distOn = false; return; }
                if(!m_distOn)
                {
                    m_dist.reset();   // a Distance that wakes up starts clean, at weight 0
                    m_distOn = true;
                }
                for(uint32_t k = 0; k < n; ++k)
                {
                    m_dry[0][k] = float(awmath::sanitise(l[k]));   // Distance reads the same cleaned sample, so the blend never carries a NaN
                    m_dry[1][k] = float(awmath::sanitise(r[k]));
                }
                m_dist.process(l, r, n);
                const double dw = (m_wTarget - m_w) / double(n);
                for(uint32_t k = 0; k < n; ++k)
                {
                    const float w = float(m_w + dw * double(k + 1));
                    l[k] = m_dry[0][k] + (l[k] - m_dry[0][k]) * w;
                    r[k] = m_dry[1][k] + (r[k] - m_dry[1][k]) * w;
                }
                m_w = m_wTarget;
                if(m_w == 0.0) m_distOn = false;
            }

            void design()
            {
                const double k = double(m_knob) / 100.0;
                const double up = std::max(0.0, k), down = std::max(0.0, -k);
                m_air.setParam(airTop, float(50.0 * up));
                m_air.setParam(airSparkle, float(70.0 * up));
                m_air.setParam(airAir, float(100.0 * up));
                m_air.setParam(airSilk, 0.0f);
                m_air.setParam(airAmount, 25.0f);
                m_dist.setParam(distanceAmount, float(100.0 * down));
                m_wTarget = std::min(1.0, 4.0 * down);
            }

            float m_knob = airDistanceParams[0].def;
            uint32_t m_maxBlock = 32;
            double m_w = 0.0, m_wTarget = 0.0;
            bool m_distOn = false;
            AirProcessor m_air;
            DistanceProcessor m_dist;
            std::array<std::vector<float>, 2> m_dry;
        };
    }
}
