#pragma once
// Our port of the Airwindows Distance as the Distance insert kind (Chris Johnson, MIT; upstream commit e68f75154ed0, docs/PROVENANCE.md
// "Airwindows code (MIT)"; docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 13, M38). The upstream *Proc.cpp is vendored for the port test only
// (engine/third_party/airwindows/); this file is written for the engine.
// What it does (read from the source): it makes a sound seem far away by rolling off the highs the way air does, and by more when the high end
// moves fast. Per channel, the input is multiplied by a "softslew" factor S, the step from the last sample is measured (clamp), the change of that
// step (the second difference) is taken, and a slew limiter 1 - sin(change) (change capped at pi/2) shrinks the step: a fast, busy step is cut
// to nothing, a slow one passes. The result is divided by S again and goes through two one-pole-like smoothers (the "IIR like thing"): one with
// weight S/3 against the sample two steps back, one with weight (change + S/2) against the sample one step back; the last stage is raised by
// 1 + S/6 to win the level back. A bigger S (more Distance) filters harder; because the second smoother weight follows the change, loud and bright
// passages are dulled more than quiet ones.
// S = (2 Distance)^3 * 12 + 0.6, scaled by rate / 44100 so the same setting dulls the same range at every sample rate. Distance 0..100 % is
// upstream's knob 0..1 (upstream shows it as 0..2); 0 % is S = 0.6, a gentle roll-off (not neutral); 100 % is S = 96.6, a muffled sound.
// Knob, plain name (upstream name in brackets): Distance [Distance] 0..100 %. No Dry/Wet knob is kept: the slot Mix does the blend.
// Port changes: no dither and no tiny-noise line (silence stays silence); a non-finite sample reads as 0 and a huge one is held at +-1000; S glides
// linearly over each block (upstream takes the knob as it comes); sin() on 0..pi/2 is a polynomial (error under 1e-13), so the callback calls no
// libm per sample. No latency. The smoothers ring for tens of samples (up to hundreds at 100 %): tailActive() is true until all memory is below
// -140 dB.
#include "fnaAwMath.h"
#include "fnaMixProcessor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindInsertDistance = 35;

        enum DistanceParam : uint16_t { distanceAmount = 0 };

        inline constexpr std::array<ParamSpec, 1> distanceParams{{
            {distanceAmount, "distance", 0, 100, 20, 0.0f, ParamSpec::Lin},
        }};

        class DistanceProcessor final : public MixProcessor
        {
        public:
            bool prepare(const double rate, const uint32_t) override
            {
                m_scale = (rate > 0 ? rate : 44100.0) / 44100.0;
                design();
                reset();
                return true;
            }

            void reset() override
            {
                m_slew = m_target;
                for(auto& c : m_ch) c = Chan{};
                m_tail = false;
            }

            void setParam(const uint16_t id, const float value) override
            {
                if(id != distanceAmount || !std::isfinite(value)) return;
                m_amount = std::clamp(value, distanceParams[0].min, distanceParams[0].max);
                design();
            }

            void process(float* l, float* r, const uint32_t n) override
            {
                if(n == 0) return;
                const double s0 = m_slew, dS = (m_target - s0) / double(n);
                Chan a = m_ch[0], b = m_ch[1];
                for(uint32_t k = 0; k < n; ++k)
                {
                    const double softslew = s0 + dS * double(k + 1);
                    l[k] = float(channel(a, awmath::sanitise(l[k]), softslew));
                    r[k] = float(channel(b, awmath::sanitise(r[k]), softslew));
                }
                m_ch[0] = a; m_ch[1] = b;
                m_slew = m_target;
                settle();
            }

            [[nodiscard]] bool tailActive() const override { return m_tail; }

        private:
            struct Chan { double lastclamp = 0.0, clamp = 0.0, third = 0.0, prev = 0.0, last = 0.0; };

            void settle()
            {
                double peak = 0.0;
                for(const Chan& c : m_ch) peak = std::max({peak, std::fabs(c.lastclamp), std::fabs(c.clamp), std::fabs(c.third), std::fabs(c.prev), std::fabs(c.last)});
                if(peak < 1e-7) { for(auto& c : m_ch) c = Chan{}; m_tail = false; }
                else m_tail = true;
            }

            static double channel(Chan& c, double x, const double softslew)
            {
                const double filtercorrect = softslew / 2.0, thirdfilter = softslew / 3.0, levelcorrect = 1.0 + softslew / 6.0;
                x *= softslew;
                c.lastclamp = c.clamp;
                c.clamp = x - c.last;
                double change = std::fabs(c.clamp - c.lastclamp);
                const double postfilter = change + filtercorrect;
                if(change > 1.5707963267949) change = 1.5707963267949;
                double rectifier = 1.0 - awmath::sinQuarter(change);
                if(rectifier < 0.0) rectifier = 0.0;
                x = c.last + c.clamp * rectifier;
                c.last = x;
                x /= softslew;
                x += c.third * thirdfilter;
                x /= thirdfilter + 1.0;
                x += c.prev * postfilter;
                x /= postfilter + 1.0;
                c.third = c.prev;
                c.prev = x;
                return x * levelcorrect;
            }

            void design()
            {
                const double a2 = double(m_amount) / 50.0;   // upstream's A * 2
                m_target = (a2 * a2 * a2 * 12.0 + 0.6) * m_scale;
            }

            float m_amount = distanceParams[0].def;
            double m_scale = 1.0;
            double m_slew = 1.0, m_target = 1.0;
            bool m_tail = false;
            std::array<Chan, 2> m_ch{};
        };
    }
}
