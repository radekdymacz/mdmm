#pragma once
// Our port of the Airwindows Tube2 as the Tube insert kind (Chris Johnson, MIT; upstream commit e68f75154ed0, docs/PROVENANCE.md
// "Airwindows code (MIT)"; docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 13, M31). The upstream *Proc.cpp is vendored for the port test only
// (engine/third_party/airwindows/); this file is written for the engine.
// Signal path as upstream (per channel): the input is scaled by Input and clipped at +-1; a first "flatten the bottom, point the top" asymmetric
// sine-like shaper (divided and multiplied by the power factor around it); the original Tube curve x - x^(p+1) / (p+1), times 1 + 1/p, where the
// power factor p = 1 + 9 x (1 - Tube) is a whole number 1..10 (it widens the linear region of the wave); then a hysteresis and spiky-fuzz stage
// steered by the slew against the previous sample, clipped at +-0.52 and scaled back by 1.923. At 88.2 kHz and above (upstream: rate over 1.9 x
// 44.1 kHz) the three stages each average with their previous sample, as upstream does.
// Knobs, plain names (upstream names in brackets): Input [Input] 0..100 % (a gain 0..1 ahead of the shaper; 100 % leaves the signal as it is),
// Tube [Tube] 0..100 % (0 % = power factor 10 = the most linear, 100 % = 1 = the softest). No Dry/Wet upstream: the slot Mix does the blend.
// Port changes: no dither and no tiny-noise lines (silence stays silence); a non-finite sample reads as 0 (a huge one is clipped by the first
// stage); Input glides linearly over each block (upstream takes it as it comes); Tube steps at once, because the power factor is a whole number.
// No latency. The memory is six samples, so tailActive() is false; the setting is never neutral (the signal is always shaped).
#include "fnaMixProcessor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindInsertTube = 29;

        enum TubeParam : uint16_t { tubeInput = 0, tubeTube = 1 };

        inline constexpr std::array<ParamSpec, 2> tubeParams{{
            {tubeInput, "input", 0, 100, 45, 0.0f, ParamSpec::Lin},
            {tubeTube, "tube", 0, 100, 50, 0.0f, ParamSpec::Lin},
        }};

        class TubeProcessor final : public MixProcessor
        {
        public:
            bool prepare(const double rate, const uint32_t) override
            {
                m_average = (rate > 0 ? rate : 44100.0) / 44100.0 > 1.9;
                design();
                reset();
                return true;
            }

            void reset() override
            {
                m_pad = m_padTarget;
                for(auto& c : m_ch) c = Chan{};
            }

            void setParam(const uint16_t id, const float value) override
            {
                if(id >= tubeParams.size() || !std::isfinite(value)) return;
                m_values[id] = std::clamp(value, tubeParams[id].min, tubeParams[id].max);
                design();
            }

            void process(float* l, float* r, const uint32_t n) override
            {
                if(n == 0) return;
                const double inv = 1.0 / double(n);
                const double padA = m_pad, dPad = (m_padTarget - padA) * inv;
                const int power = m_power;
                const double asym = double(power), gain = 1.0 / double(power + 1), outScale = 1.0 + 1.0 / double(power);
                const bool avg = m_average;
                Chan a = m_ch[0], b = m_ch[1];
                for(uint32_t k = 0; k < n; ++k)
                {
                    const double pad = padA + dPad * double(k + 1);
                    double xl = l[k], xr = r[k];
                    if(!(std::fabs(xl) <= 1e3)) xl = std::fabs(xl) > 1e3 ? std::copysign(1e3, xl) : 0.0;   // a non-finite sample reads as 0, a huge one is held at +-1000
                    if(!(std::fabs(xr) <= 1e3)) xr = std::fabs(xr) > 1e3 ? std::copysign(1e3, xr) : 0.0;
                    l[k] = float(channel(a, xl * pad, power, asym, gain, outScale, avg));
                    r[k] = float(channel(b, xr * pad, power, asym, gain, outScale, avg));
                }
                m_ch[0] = a; m_ch[1] = b;
                m_pad = m_padTarget;
            }

            [[nodiscard]] bool tailActive() const override { return false; }

        private:
            struct Chan { double pre = 0.0, post = 0.0, hyst = 0.0; };   // upstream previousSampleA/B, C/D and E/F

            static double channel(Chan& c, double x, const int power, const double asym, const double gain, const double outScale, const bool avg)
            {
                if(avg) { const double s = x; x += c.pre; c.pre = s; x *= 0.5; }
                x = std::clamp(x, -1.0, 1.0);
                // flatten the bottom, point the top
                x /= asym;
                double sharpen = -x;
                sharpen = sharpen > 0.0 ? 1.0 + std::sqrt(sharpen) : 1.0 - std::sqrt(-sharpen);
                x -= x * std::fabs(x) * sharpen * 0.25;
                x *= asym;
                // the original Tube curve
                double factor = x;
                for(int i = 0; i < power; ++i) factor *= x;
                if((power % 2 == 1) && x != 0.0) factor = (factor / x) * std::fabs(x);
                factor *= gain;
                x -= factor;
                x *= outScale;
                if(avg) { const double s = x; x += c.post; c.post = s; x *= 0.5; }
                // hysteresis and spiky fuzz
                double slew = c.hyst - x;
                if(avg) { const double s = x; x += c.hyst; c.hyst = s; x *= 0.5; } else c.hyst = x;
                slew = slew > 0.0 ? 1.0 + std::sqrt(slew) * 0.5 : 1.0 - std::sqrt(-slew) * 0.5;
                x -= x * std::fabs(x) * slew * gain;
                x = std::clamp(x, -0.52, 0.52);
                return x * 1.923076923076923;
            }

            void design()
            {
                m_padTarget = double(m_values[tubeInput]) / 100.0;
                m_power = std::clamp(int(9.0 * (1.0 - double(m_values[tubeTube]) / 100.0) + 1.0), 1, 10);   // a whole number 1..10 as upstream
            }

            std::array<float, 2> m_values{tubeParams[0].def, tubeParams[1].def};
            double m_pad = 0.5, m_padTarget = 0.5;
            int m_power = 5;
            bool m_average = false;
            std::array<Chan, 2> m_ch{};
        };
    }
}
