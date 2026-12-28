#pragma once
// Our port of the Airwindows SingleEndedTriode as the Valve insert kind (Chris Johnson, MIT; upstream commit e68f75154ed0, docs/PROVENANCE.md
// "Airwindows code (MIT)"; docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 13, M36). The upstream *Proc.cpp is vendored for the port test only
// (engine/third_party/airwindows/); this file is written for the engine.
// Signal path as upstream (per channel, no memory between samples): three stages in a row, each skipped when its knob is 0.
//  1. Triode: x * k - 0.5, then a sine curve (the argument is held at +-pi/2, so it flattens there), then + sin(0.5) and / k, with k = 8 Triode^2 + 0.001.
//     The -0.5 puts the curve off centre: the positive side flattens later and higher than the negative side, so the shape is lopsided (asymmetric).
//     A lopsided curve makes even harmonics (2nd, 4th) as well as odd ones, and it moves the average of the wave away from 0 (a DC offset).
//     Silence stays 0. For a small signal the stage gains cos(0.5) = 0.878 (-1.1 dB); at full Triode a full-scale input comes out between about
//     -0.065 and +0.185, so the stage is quiet and the slot Mix or the fader brings it back up.
//  2. Class AB: |x| - s (|x| + sqrt|x|) with s = Class AB^3 / 8, floored at 0: a soft dead zone round zero (crossover distortion).
//  3. Class B: |x| - h with h = Class B^7 / 8, floored at 0: a hard dead zone round zero.
// Upstream does not remove the DC offset of stage 1. This port does (coordinator decision, M37 step 0): a one-pole high-pass at 5 Hz on the output of
// all three stages, per channel, in double, active only while Triode > 0 (Class AB and Class B alone add no DC). Without it a full-scale sine left 0.15 DC
// at Triode 50 %. The port test compares against upstream followed by the same blocker.
// Knobs, plain names (upstream names in brackets): Triode [Triode] 0..100 %, Class AB [Clas AB] 0..100 %, Class B [Clas B] 0..100 %.
// No Dry/Wet upstream: the slot Mix does the blend.
// Port changes: no dither and no tiny-noise line (silence stays silence); a non-finite sample reads as 0 and a huge one is held at +-1000; the
// three amounts glide linearly over each block (upstream takes the knob as it comes); sin() is a polynomial on 0..pi/2 (error under 1e-13), so the
// callback calls no libm per sample; the divide by k is one divide per frame, shared by both channels. No latency and no memory, so
// tailActive() is false; all three knobs at 0 % is neutral (the slot is skipped).
#include "fnaMixProcessor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindInsertValve = 33;

        // M51: the triode stage lowers the level by about 1.8 dB at the default; a fixed make-up (only while Triode > 0) brings it back inside +-1 dB.
        inline constexpr double valveMakeup = 1.2;

        enum ValveParam : uint16_t { valveTriode = 0, valveClassAb = 1, valveClassB = 2 };

        inline constexpr std::array<ParamSpec, 3> valveParams{{
            {valveTriode, "triode", 0, 100, 50, 0.0f, ParamSpec::Lin},
            {valveClassAb, "classab", 0, 100, 0, 0.0f, ParamSpec::Lin},
            {valveClassB, "classb", 0, 100, 0, 0.0f, ParamSpec::Lin},
        }};

        class ValveProcessor final : public MixProcessor
        {
        public:
            bool prepare(const double sampleRate, const uint32_t) override
            {
                m_blockA = std::exp(-6.283185307179586 * 5.0 / std::max(sampleRate, 1000.0));
                design();
                reset();
                return true;
            }

            void reset() override
            {
                m_k = m_kTarget; m_soft = m_softTarget; m_hard = m_hardTarget;
                m_triodeWas = m_triodeOn;
                m_x1[0] = m_x1[1] = m_y1[0] = m_y1[1] = 0.0;
            }

            void setParam(const uint16_t id, const float value) override
            {
                if(id >= valveParams.size() || !std::isfinite(value)) return;
                const bool wake = neutral();
                m_values[id] = std::clamp(value, valveParams[id].min, valveParams[id].max);
                design();
                if(wake) reset();
            }

            void process(float* l, float* r, const uint32_t n) override
            {
                if(n == 0) return;
                const double inv = 1.0 / double(n);
                const double dK = (m_kTarget - m_k) * inv, dS = (m_softTarget - m_soft) * inv, dH = (m_hardTarget - m_hard) * inv;
                const bool triode = m_triodeOn || m_triodeWas;   // the stage stays on for the block in which its knob returns to 0 %, so it glides out
                const bool soft = m_softTarget > 0.0 || m_soft > 0.0, hard = m_hardTarget > 0.0 || m_hard > 0.0;
                for(uint32_t i = 0; i < n; ++i)
                {
                    const double k = m_k + dK * double(i + 1), s = m_soft + dS * double(i + 1), h = m_hard + dH * double(i + 1);
                    const double invK = triode ? 1.0 / k : 1.0;
                    double yl = channel(sanitise(l[i]), triode, soft, hard, k, invK, s, h), yr = channel(sanitise(r[i]), triode, soft, hard, k, invK, s, h);
                    if(m_triodeOn) { yl = block(0, yl) * valveMakeup; yr = block(1, yr) * valveMakeup; }
                    l[i] = float(yl);
                    r[i] = float(yr);
                }
                if(!m_triodeOn) m_x1[0] = m_x1[1] = m_y1[0] = m_y1[1] = 0.0;
                m_k = m_kTarget; m_soft = m_softTarget; m_hard = m_hardTarget;
                m_triodeWas = m_triodeOn;
            }

            [[nodiscard]] bool tailActive() const override { return false; }
            [[nodiscard]] bool neutral() const override { return m_values[valveTriode] == 0.0f && m_values[valveClassAb] == 0.0f && m_values[valveClassB] == 0.0f; }

        private:
            static double sanitise(const double x)
            {
                if(!(std::fabs(x) <= 1e3)) return std::fabs(x) > 1e3 ? std::copysign(1e3, x) : 0.0;   // a non-finite sample reads as 0, a huge one is held at +-1000
                return x;
            }

            // One-pole DC blocker, y = x - x1 + a y1, in double; the state is flushed to 0 when it falls under the denormal range.
            double block(const int ch, const double x)
            {
                double y = x - m_x1[ch] + m_blockA * m_y1[ch];
                if(std::fabs(y) < 1e-30) y = 0.0;
                m_x1[ch] = x; m_y1[ch] = y;
                return y;
            }

            // sin(t) for 0 <= t <= 1.57079633: an odd polynomial to t^13 fitted over that range (error under 1e-13).
            static double sine(const double t)
            {
                const double t2 = t * t;
                return t * (0.9999999999997197 + t2 * (-0.16666666666184263 + t2 * (0.008333333310885168 + t2 * (-0.00019841265340345325 + t2 * (2.7556861016896885e-06 + t2 * (-2.5027261147688992e-08 + t2 * 1.5373466650263644e-10))))));
            }

            static double channel(double x, const bool triode, const bool soft, const bool hard, const double k, const double invK, const double s, const double h)
            {
                if(triode)
                {
                    x = x * k - 0.5;
                    x = std::copysign(sine(std::min(std::fabs(x), 1.57079633)), x);
                    x = (x + postSine()) * invK;
                }
                if(soft)
                {
                    double a = std::fabs(x);
                    if(a > 0.0) a -= s * (a + std::sqrt(a));
                    a = std::max(a, 0.0);
                    x = std::copysign(a, x);
                }
                if(hard)
                {
                    const double a = std::max(std::fabs(x) - h, 0.0);
                    x = std::copysign(a, x);
                }
                return x;
            }

            static double postSine() { return sine(0.5); }   // the same polynomial as the curve, so an input of 0 cancels to exactly 0

            void design()
            {
                const double a = double(m_values[valveTriode]) / 100.0, b = double(m_values[valveClassAb]) / 100.0, c = double(m_values[valveClassB]) / 100.0;
                m_triodeOn = a > 0.0;
                m_kTarget = a * a * 8.0 + 0.001;
                m_softTarget = b * b * b / 8.0;
                m_hardTarget = std::pow(c, 7.0) / 8.0;
            }

            std::array<float, 3> m_values{valveParams[0].def, valveParams[1].def, valveParams[2].def};
            double m_k = 2.001, m_kTarget = 2.001, m_soft = 0.0, m_softTarget = 0.0, m_hard = 0.0, m_hardTarget = 0.0;
            bool m_triodeOn = true, m_triodeWas = true;
            double m_blockA = 0.9993, m_x1[2]{}, m_y1[2]{};
        };
    }
}
