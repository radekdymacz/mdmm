#pragma once
// Our port of the Airwindows DrumSlam as the Drum Punch insert kind (Chris Johnson, MIT; upstream commit e68f75154ed0, docs/PROVENANCE.md
// "Airwindows code (MIT)"; docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 13, M30). The upstream *Proc.cpp is vendored for the port test only
// (engine/third_party/airwindows/); this file is written for the engine.
// Signal path as upstream (per channel): the input times Drive is split into three bands by two pairs of one-pole filters (a low band, a mid band
// and the rest as the high band; the filter states alternate every other sample, as upstream does with its A/B and C/D sets); the low and high
// bands are clipped at +-1 and bent by a cubic (x - x (0.448 |x|)^2, high 0.599), the mid band goes through a two-stage sine shaper steered by its
// own slope (the "skew"), each band is multiplied by Drive again, and the sum is divided by Drive and scaled by Output.
// Knobs, plain names (upstream names in brackets): Drive [Drive] 0..100 % (upstream gain 1 + 3 x Drive, so 0 % is gain 1 and 100 % is gain 4),
// Output [Output] 0..100 % (a gain 0..1, 100 % = unity). Dry/Wet [Dry/Wet] is fixed at fully wet: the slot Mix does the blend.
// Port changes: Dry/Wet fixed; no dither and no tiny-noise lines (silence stays silence); a non-finite sample reads as 0; the filter coefficients
// are relative to 44.1 kHz (divided by rate / 44100, as upstream's overallscale); Drive and Output glide linearly over each block (upstream
// takes them as they come); sin() is a polynomial after a reduction to +-pi/2 (error under 1e-8), so the callback calls no libm per sample.
// No latency. The filter memory is a few milliseconds, so tailActive() is false; the setting is never neutral (even at 0 % / 100 % the bands are bent).
#include "fnaMixProcessor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindInsertPunch = 28;

        enum PunchParam : uint16_t { punchDrive = 0, punchOutput = 1 };

        inline constexpr std::array<ParamSpec, 2> punchParams{{
            {punchDrive, "drive", 0, 100, 50, 0.0f, ParamSpec::Lin},
            {punchOutput, "output", 0, 100, 34, 0.0f, ParamSpec::Lin},
        }};

        class PunchProcessor final : public MixProcessor
        {
        public:
            bool prepare(const double rate, const uint32_t) override
            {
                const double scale = (rate > 0 ? rate : 44100.0) / 44100.0;
                m_iirLow = 0.0819 / scale;
                m_iirHigh = 0.377933067 / scale;
                design();
                reset();
                return true;
            }

            void reset() override
            {
                m_drive = m_driveTarget;
                m_out = m_outTarget;
                m_flip = true;
                for(auto& c : m_ch) c = Chan{};
            }

            void setParam(const uint16_t id, const float value) override
            {
                if(id >= punchParams.size() || !std::isfinite(value)) return;
                m_values[id] = std::clamp(value, punchParams[id].min, punchParams[id].max);
                design();
            }

            void process(float* l, float* r, const uint32_t n) override
            {
                if(n == 0) return;
                const double inv = 1.0 / double(n);
                const double driveA = m_drive, dDrive = (m_driveTarget - driveA) * inv;
                const double outA = m_out, dOut = (m_outTarget - outA) * inv;
                const double keepL = 1.0 - m_iirLow, keepH = 1.0 - m_iirHigh, iL = m_iirLow, iH = m_iirHigh;
                bool flip = m_flip;
                Chan a = m_ch[0], b = m_ch[1];
                for(uint32_t k = 0; k < n; ++k)
                {
                    const double drive = driveA + dDrive * double(k + 1);
                    const double out = outA + dOut * double(k + 1);
                    double xl = l[k], xr = r[k];
                    if(!(std::fabs(xl) <= 1e3)) xl = std::fabs(xl) > 1e3 ? std::copysign(1e3, xl) : 0.0;   // a non-finite sample reads as 0, a huge one is held at +-1000
                    if(!(std::fabs(xr) <= 1e3)) xr = std::fabs(xr) > 1e3 ? std::copysign(1e3, xr) : 0.0;
                    const int p = flip ? 0 : 1;
                    flip = !flip;
                    const double scale = out / drive;
                    l[k] = float(channel(a, p, xl * drive, drive, keepL, iL, keepH, iH) * scale);
                    r[k] = float(channel(b, p, xr * drive, drive, keepL, iL, keepH, iH) * scale);
                }
                a.flush(); b.flush();
                m_ch[0] = a; m_ch[1] = b;
                m_flip = flip;
                m_drive = m_driveTarget;
                m_out = m_outTarget;
            }

            [[nodiscard]] bool tailActive() const override { return false; }

        private:
            struct Set { double a = 0.0, b = 0.0, e = 0.0, f = 0.0; };   // low pole 1 and 2, mid pole 1 and 2 (upstream A B E F, or C D G H)
            struct Chan
            {
                Set set[2];
                double last = 0.0;
                void flush()
                {
                    for(auto& s : set) for(double* v : {&s.a, &s.b, &s.e, &s.f}) if(std::fabs(*v) < 1e-20) *v = 0.0;
                    if(std::fabs(last) < 1e-20) last = 0.0;
                }
            };

            // sin(t) for |t| <= pi/2: an odd polynomial to t^9 fitted over +-pi/2 (error under 1e-8, below the float rounding of the output).
            static double poly(const double t)
            {
                const double t2 = t * t;
                return t * (0.9999999827737761 + t2 * (-0.16666651514235062 + t2 * (0.008332963909002592 + t2 * (-0.000198047481348849 + t2 * 2.598095112894305e-06))));
            }
            // sin(x) for x <= pi/2 and any negative value: the plain series inside +-pi/2, a reduction by multiples of pi below it.
            static double sineBelow(const double x)
            {
                constexpr double pi = 3.14159265358979323846;
                if(x >= -1.5707963267948966) return poly(x);
                const double k = std::floor(x * (1.0 / pi) + 0.5);
                const double p = poly(x - k * pi);
                return (int64_t(k) & 1) ? -p : p;
            }

            static double channel(Chan& c, const int par, const double x, const double drive, const double keepL, const double iL, const double keepH, const double iH)
            {
                Set& s = c.set[par];
                s.a = s.a * keepL + x * iL;
                s.b = s.b * keepL + s.a * iL;
                s.e = s.e * keepH + x * iH;
                s.f = s.f * keepH + s.e * iH;
                double low = s.b, mid = s.f - s.b, high = x - s.f;
                low = std::clamp(low, -1.0, 1.0);
                const double lk = std::fabs(low) * 0.448;
                low = (low - low * lk * lk) * drive;
                high = std::clamp(high, -1.0, 1.0);
                const double hk = std::fabs(high) * 0.599;
                high = (high - high * hk * hk) * drive;
                mid *= drive;
                double skew = mid - c.last;
                c.last = mid;
                const double ax = std::min(std::fabs(skew), 3.1415926);
                double br = poly(std::min(ax, 3.14159265358979323846 - ax));   // sin(x) = sin(pi - x), so the series only sees +-pi/2
                skew = (skew > 0 ? br : -br) * 3.1415926;
                skew *= mid;
                skew *= 1.557079633;
                br = std::fabs(mid) + skew;
                if(br > 1.57079633) br = 1.57079633;
                br = sineBelow(br) * drive + skew;
                if(br > 1.57079633) br = 1.57079633;
                br = sineBelow(br);
                mid = mid > 0 ? br : -br;
                return low + mid + high;
            }

            void design()
            {
                m_driveTarget = double(m_values[punchDrive]) * 0.03 + 1.0;
                m_outTarget = double(m_values[punchOutput]) * 0.01;
            }

            std::array<float, 2> m_values{punchParams[0].def, punchParams[1].def};
            double m_iirLow = 0.0819, m_iirHigh = 0.377933067;
            double m_drive = 2.5, m_driveTarget = 2.5, m_out = 1.0, m_outTarget = 1.0;
            bool m_flip = true;
            std::array<Chan, 2> m_ch{};
        };
    }
}
