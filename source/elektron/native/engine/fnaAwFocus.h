#pragma once
// Our port of the Airwindows Focus as the Focus insert kind (Chris Johnson, MIT; upstream commit e68f75154ed0, docs/PROVENANCE.md
// "Airwindows code (MIT)"; docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 13, M37). The upstream *Proc.cpp is vendored for the port test only
// (engine/third_party/airwindows/); this file is written for the engine.
// What Focus does (read from the source, not from the plug-in blurb): it is NOT a slew-rate detector. It cuts one fixed band out of the signal,
// bends only that band, and puts it back.
//  1. The input goes through sin() ("Console5 encode"), then a fixed band-pass at 3.5158 kHz (a biquad, peak gain 1), then is clamped at +-1 and
//     goes through asin() ("decode"). The result is the band, "the focused area".
//  2. ground = dry - band (UnBox): everything outside the band stays clean and untouched.
//  3. The band is raised by Boost (0..12 dB), then goes through a saturation curve chosen by Mode: Density = clip at pi/2 then sin; Drive = clip at 1
//     and a cubic that rounds the top (x - x (0.6 |x|)^2, times 1.6); Spiral = clip at 1.2533 then sin(x |x|) / |x|; Mojo = sin(x m pi/2) / m * 0.98765
//     with m = |x|^0.25, which flattens very softly then folds over (a wave folder); Dyno = sin(x d) / d * 1.16543 with d = x^4, which raises peak
//     energy and folds hard. Every curve is odd (mirror-symmetric), so it makes odd harmonics only, and a band-pass passes no DC.
//  4. The saturated band is scaled by Output (0..1, only the band, never the ground) and added back to the ground.
// Focus sets the band-pass resonance Q = (2 Focus^3)^2 + 0.0001: at 0 % Q is tiny, the band is the whole signal and the effect is a full-range
// saturator; at 100 % Q is 4 and only a narrow slice round 3.5 kHz is bent.
// Knobs, plain names (upstream names in brackets), in slot order: Boost [Boost] 0..12 dB, Output [Output] 0..100 %, Focus [Focus] 0..100 %,
// Mode [Mode] 0..4 (Density, Drive, Spiral, Mojo, Dyno). No Dry/Wet upstream knob is kept: the slot Mix does the blend (upstream Dry/Wet fixed at wet).
// Port changes: no dither and no tiny-noise line (silence stays silence); a non-finite sample reads as 0 and a huge one is held at +-1000; Boost,
// Output and the three band-pass coefficients glide linearly over each block (upstream takes the knob as it comes; the coefficient set stays
// stable because the stable region of a biquad is convex); the mode changes at once as upstream does; sin() is a polynomial after a reduction by
// multiples of pi (error under 1e-12) and asin() a polynomial after the half-angle step (error under 1e-13), so the callback calls no libm per
// sample (|x|^0.25 is two sqrt, x^4 two multiplies). No latency. The band-pass memory rings for milliseconds (up to about half a second at Focus 0 %):
// tailActive() is true until it falls below -140 dB. The setting is never neutral (the band always goes through the curve).
#include "fnaMixProcessor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindInsertFocus = 34;

        // Output is slot 1 like Drum Punch and Filter (the host and page map a knob name to one index for all kinds).
        enum FocusParam : uint16_t { focusBoost = 0, focusOutput = 1, focusFocus = 2, focusMode = 3 };

        inline constexpr std::array<ParamSpec, 4> focusParams{{
            {focusBoost, "boost", 0, 12, 0, 0.0f, ParamSpec::Lin},
            {focusOutput, "output", 0, 100, 100, 0.0f, ParamSpec::Lin},
            {focusFocus, "focus", 0, 100, 50, 0.0f, ParamSpec::Lin},
            {focusMode, "mode", 0, 4, 2, 0.0f, ParamSpec::Step},
        }};

        class FocusProcessor final : public MixProcessor
        {
        public:
            bool prepare(const double rate, const uint32_t) override
            {
                m_rate = std::max(rate, 8000.0);
                design();
                reset();
                return true;
            }

            void reset() override
            {
                m_boost = m_boostTarget; m_out = m_outTarget;
                m_b0 = m_b0Target; m_a1 = m_a1Target; m_a2 = m_a2Target;
                for(auto& c : m_s) c = {};
                m_tail = false;
            }

            void setParam(const uint16_t id, const float value) override
            {
                if(id >= focusParams.size() || !std::isfinite(value)) return;
                m_values[id] = std::clamp(value, focusParams[id].min, focusParams[id].max);
                design();
            }

            void process(float* l, float* r, const uint32_t n) override
            {
                if(n == 0) return;
                const double inv = 1.0 / double(n);
                const double dBoost = (m_boostTarget - m_boost) * inv, dOut = (m_outTarget - m_out) * inv;
                const double dB0 = (m_b0Target - m_b0) * inv, dA1 = (m_a1Target - m_a1) * inv, dA2 = (m_a2Target - m_a2) * inv;
                const int mode = m_mode;
                for(uint32_t i = 0; i < n; ++i)
                {
                    const double f = double(i + 1);
                    const double boost = m_boost + dBoost * f, out = m_out + dOut * f;
                    const double b0 = m_b0 + dB0 * f, a1 = m_a1 + dA1 * f, a2 = m_a2 + dA2 * f;
                    l[i] = float(channel(m_s[0], sanitise(l[i]), mode, boost, out, b0, a1, a2));
                    r[i] = float(channel(m_s[1], sanitise(r[i]), mode, boost, out, b0, a1, a2));
                }
                m_boost = m_boostTarget; m_out = m_outTarget;
                m_b0 = m_b0Target; m_a1 = m_a1Target; m_a2 = m_a2Target;
                settle();
            }

            [[nodiscard]] bool tailActive() const override { return m_tail; }

        private:
            struct Chan { double s1 = 0.0, s2 = 0.0; };

            // Once the band-pass memory is below -140 dB it is zeroed and the processor may sleep. A low Focus has a slow pole (the time constant
            // is 1 / (Q 2 pi 3.5 kHz): 15 ms at Focus 30 %, about half a second at 0 %), so the memory is not always short.
            void settle()
            {
                double peak = 0.0;
                for(const Chan& c : m_s) peak = std::max({peak, std::fabs(c.s1), std::fabs(c.s2)});
                if(peak < 1e-7) { for(auto& c : m_s) c = Chan{}; m_tail = false; }
                else m_tail = true;
            }

            static double sanitise(const double x)
            {
                if(!(std::fabs(x) <= 1e3)) return std::fabs(x) > 1e3 ? std::copysign(1e3, x) : 0.0;   // a non-finite sample reads as 0, a huge one is held at +-1000
                return x;
            }

            // sin(t) for |t| <= pi/2: an odd polynomial to t^13 fitted over that range (error under 1e-13).
            static double poly(const double t)
            {
                const double t2 = t * t;
                return t * (0.9999999999997197 + t2 * (-0.16666666666184263 + t2 * (0.008333333310885168 + t2 * (-0.00019841265340345325 + t2 * (2.7556861016896885e-06 + t2 * (-2.5027261147688992e-08 + t2 * 1.5373466650263644e-10))))));
            }
            // sin(x) for any |x| up to about 1e5: a reduction by multiples of pi (k = nearest), then the polynomial; odd k flips the sign.
            static double sine(const double x)
            {
                constexpr double pi = 3.14159265358979323846;
                if(std::fabs(x) <= 1.5707963267948966) return poly(x);
                const double k = std::floor(x * (1.0 / pi) + 0.5);
                const double p = poly(x - k * pi);
                return (int64_t(k) & 1) ? -p : p;
            }
            // asin(s) / s as a polynomial in u = s^2 on 0..0.25 (degree 9, error under 1e-13).
            static double asinOverS(const double u)
            {
                return 0.9999999999999457 + u * (0.1666666667094316 + u * (0.07499999443779061 + u * (0.04464313673734477 + u * (0.030374843007415706
                     + u * (0.022474998055920143 + u * (0.016456582306476626 + u * (0.018702681137949206 + u * (-0.0029937315309974417 + u * 0.03206648308412953))))))));
            }
            // asin(x) for |x| <= 1: the polynomial up to 0.5, above it pi/2 - 2 asin(sqrt((1 - |x|) / 2)).
            static double arcsine(const double x)
            {
                const double a = std::fabs(x);
                if(a <= 0.5) return x * asinOverS(x * x);
                const double s = std::sqrt((1.0 - a) * 0.5);
                const double r = 1.5707963267948966 - 2.0 * s * asinOverS(s * s);
                return x < 0.0 ? -r : r;
            }

            static double curve(double x, const int mode)
            {
                switch(mode)
                {
                    case 0:   // Density
                        return poly(std::clamp(x, -1.570796326794897, 1.570796326794897));
                    case 1:   // Drive
                    {
                        x = std::clamp(x, -1.0, 1.0);
                        const double k = std::fabs(x) * 0.6;
                        return (x - x * k * k) * 1.6;
                    }
                    case 2:   // Spiral
                    {
                        x = std::clamp(x, -1.2533141373155, 1.2533141373155);
                        const double a = std::fabs(x);
                        return poly(x * a) / (a == 0.0 ? 1.0 : a);
                    }
                    case 3:   // Mojo
                    {
                        const double m = std::sqrt(std::sqrt(std::fabs(x)));
                        return m > 0.0 ? (sine(x * m * 1.5707963267948966) / m) * 0.987654321 : x;
                    }
                    default:  // Dyno
                    {
                        const double q = x * x, d = q * q;
                        return d > 0.0 ? (sine(x * d) / d) * 1.1654321 : x;
                    }
                }
            }

            static double channel(Chan& c, const double dry, const int mode, const double boost, const double out, const double b0, const double a1, const double a2)
            {
                const double encoded = sine(dry);
                const double t = encoded * b0 + c.s1;                 // band-pass: b1 = 0, b2 = -b0
                c.s1 = -(t * a1) + c.s2;
                c.s2 = -encoded * b0 - t * a2;
                const double band = arcsine(std::clamp(t, -1.0, 1.0));
                const double ground = dry - band;                     // UnBox: what the band does not hold
                return curve(band * boost, mode) * out + ground;
            }

            void design()
            {
                constexpr double pi = 3.14159265358979323846;
                const double focus = double(m_values[focusFocus]) / 100.0;
                const double q = std::pow(std::pow(focus, 3.0) * 2.0, 2.0) + 0.0001;
                const double K = std::tan(pi * 3515.775 / m_rate);
                const double norm = 1.0 / (1.0 + K / q + K * K);
                m_b0Target = K / q * norm;
                m_a1Target = 2.0 * (K * K - 1.0) * norm;
                m_a2Target = (1.0 - K / q + K * K) * norm;
                m_boostTarget = std::pow(10.0, double(m_values[focusBoost]) / 20.0);
                m_outTarget = double(m_values[focusOutput]) / 100.0;
                m_mode = std::clamp(int(m_values[focusMode] + 0.5f), 0, 4);
            }

            std::array<float, 4> m_values{focusParams[0].def, focusParams[1].def, focusParams[2].def, focusParams[3].def};   // boost, output, focus, mode
            double m_rate = 48000.0;
            double m_boost = 1.0, m_boostTarget = 1.0, m_out = 1.0, m_outTarget = 1.0;
            double m_b0 = 0.0, m_b0Target = 0.0, m_a1 = 0.0, m_a1Target = 0.0, m_a2 = 0.0, m_a2Target = 0.0;
            int m_mode = 2;
            bool m_tail = false;
            std::array<Chan, 2> m_s{};
        };
    }
}
