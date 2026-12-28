#pragma once
// Clip Drive: a clipper with a drive knob, an insert kind (id 54, key "ins-clipdrive"). Our own code. The existing Clipper (kind 18, ClipOnly2) has no knobs; hard techno
// clips in stages (kick, drum bus, before the limiter: docs/genres/11-techno-sound-design-gaps.md rows 6, 7 and 10), so this one has Drive into the clip, a Ceiling the
// output never passes, a Shape from soft to hard, and a parallel Mix (clip the drum bus 40 % and keep the punch).
//   in = x x Drive / Ceiling, out = f(in) x Ceiling, with f(u) = (1 - s) soft(u) + s hard(u), s = Shape / 100:
//     soft(u) = u - 4 u^3 / 27 up to |u| = 1.5, then 1 (the cubic that leaves the middle alone and reaches the ceiling with zero slope);
//     hard(u) = u up to |u| = 1, then 1.
//   Aliasing: first-order antiderivative anti-aliasing (ADAA, Parker, Zavalishin and Le Bivic 2016): the output sample is the mean of f over the step from the last input to
//   this one, (F(u1) - F(u0)) / (u1 - u0) with F the integral of f, which is closed form for both shapes, so there is no oversampling filter, no delay line and no libm. It
//   delays the signal by half a sample (the mean of the step) and removes most of the folded harmonics a plain clip makes (fnaMixTechnoFxTest measures it).
//   The output can never pass the Ceiling: f is bounded by 1 and a mean of bounded values is bounded.
//   Drive glides over 5 ms per sample, so turning it does not zipper; the Ceiling is a guarantee and applies at once. Shape and Mix change at once (both are blends of values that are equal at the ends).
// Gain staging: clipping depends on the level, so the kind sits in the LevelAligned pair; Ceiling is on that aligned scale and the page shows it at the mix level.
#include "fnaMixProcessor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindInsertClipDrive = 54;

        enum ClipDriveParam : uint16_t { cdDrive, cdCeiling, cdShape, cdMix, cdCount };

        inline constexpr std::array<ParamSpec, cdCount> clipDriveParams{{
            {cdDrive,   "cdrive",  0,   24, 0.0f,  0.0f, ParamSpec::Db},
            {cdCeiling, "cdceil",  -18, 0,  -6.0f, 0.0f, ParamSpec::Db},
            {cdShape,   "cdshape", 0,   100, 50.0f, 0.0f, ParamSpec::Lin},
            {cdMix,     "cdmix",   0,   100, 100.0f, 0.0f, ParamSpec::Lin},
        }};

        class ClipDrive final : public MixProcessor
        {
        public:
            bool prepare(const double rate, const uint32_t) override
            {
                if(!(rate > 0)) return false;
                m_rate = rate;
                m_glide = float(1.0 - std::exp(-1.0 / (0.005 * rate)));
                for(size_t i = 0; i < cdCount; ++i) m_p[i] = clipDriveParams[i].def;
                design();
                m_inGain = m_inTarget;
                reset();
                return true;
            }
            void reset() override { m_u1[0] = m_u1[1] = 0.0; m_quiet = false; }
            void setParam(const uint16_t id, const float value) override
            {
                if(id >= cdCount || !std::isfinite(value)) return;
                m_p[id] = std::clamp(value, clipDriveParams[id].min, clipDriveParams[id].max);
                design();
            }
            void process(float* l, float* r, const uint32_t n) override
            {
                float peak = 0.0f;
                const float s = m_shape, mix = m_mix;
                for(uint32_t i = 0; i < n; ++i)
                {
                    m_inGain += (m_inTarget - m_inGain) * m_glide;
                    float* io[2] = {l, r};
                    for(int c = 0; c < 2; ++c)
                    {
                        const float x = std::isfinite(io[c][i]) ? io[c][i] : 0.0f;
                        const double u = double(x) * double(m_inGain), u0 = m_u1[c];
                        const double du = u - u0;
                        double y;
                        if(std::fabs(du) > 1e-5) y = (antiderivative(u, double(s)) - antiderivative(u0, double(s))) / du;   // double: a small step of a large F would lose it in float
                        else y = curve(0.5 * (u + u0), double(s));
                        m_u1[c] = u;
                        const float wet = float(y) * m_outTarget;   // the ceiling is applied at once: it is a guarantee, so it never glides
                        const float out = x + (wet - x) * mix;
                        io[c][i] = out;
                        peak = std::max(peak, std::fabs(out));
                    }
                }
                m_quiet = peak > 1e-9f;
            }
            [[nodiscard]] bool tailActive() const override { return m_quiet; }
            [[nodiscard]] bool neutral() const override { return m_p[cdMix] < 0.05f; }

        private:
            // f and its integral F, both even/odd as needed (F even, f odd), blended by Shape
            static double curve(const double u, const double s)
            {
                const double a = std::fabs(u);
                const double soft = a >= 1.5 ? 1.0 : a - a * a * a * (4.0 / 27.0);
                const double hard = a >= 1.0 ? 1.0 : a;
                const double v = soft + (hard - soft) * s;
                return u < 0.0 ? -v : v;
            }
            static double antiderivative(const double u, const double s)
            {
                const double a = std::fabs(u);
                const double soft = a >= 1.5 ? 0.9375 + (a - 1.5) : a * a * 0.5 - a * a * a * a * (1.0 / 27.0);
                const double hard = a >= 1.0 ? a - 0.5 : a * a * 0.5;
                return soft + (hard - soft) * s;
            }
            void design()
            {
                const double ceil = std::pow(10.0, double(m_p[cdCeiling]) / 20.0), drive = std::pow(10.0, double(m_p[cdDrive]) / 20.0);
                m_inTarget = float(drive / ceil);
                m_outTarget = float(ceil);
                m_shape = m_p[cdShape] * 0.01f;
                m_mix = m_p[cdMix] * 0.01f;
            }
            double m_rate = 44100.0;
            std::array<float, cdCount> m_p{};
            float m_glide = 0.01f, m_inTarget = 1, m_outTarget = 1, m_inGain = 1, m_shape = 0.5f, m_mix = 1.0f;
            double m_u1[2] = {0.0, 0.0};
            bool m_quiet = false;
        };
    }
}
