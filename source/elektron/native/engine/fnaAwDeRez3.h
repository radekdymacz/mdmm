#pragma once
// Our port of the Airwindows DeRez3 as the Crush return kind and the Crush insert kind (Chris Johnson, MIT; upstream commit e68f75154ed0,
// docs/PROVENANCE.md "Airwindows code (MIT)"; docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 13, M29). The upstream *Proc.cpp is vendored for the port test only
// (engine/third_party/airwindows/); this file is written for the engine.
// Same signal path as upstream's double path: each sample is rounded down to a grid of 2^-bits (a bit crusher; the offset 0.5 / 2^bits of upstream
// is kept, so the rounding is a floor and a tiny negative input reads as one step below zero), then a sample-and-hold at a lower rate is
// reconstructed with a bezier curve through the last three held values (the "new undersampling": the held values are smoothed, not stepped).
// The aliasing this makes is the sound. There is no alias gate and none is wanted; the crush is meant to be lo-fi (docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) M29).
// CAP2 Anti-alias (third knob, 0 = off, 1 = on; our addition, not in upstream): on, the input goes through two one-pole low passes at 0.45 of the hold rate before
// it is rounded and held, as the anti-alias filter of a real converter does, so a low Rate gives a dull, clean grit instead of folded-down highs. Off is upstream.
// Knobs, plain names (upstream names in brackets): Rate [Rate] 0..100 % (the hold rate is Rate cubed of the sample rate, 100 % = no holding,
// but the bezier still averages two samples, so 100 % is a gentle low pass, not a bypass), Bits [Bits] 0..100 % (bits = 1 + 15 x Bits, so
// 100 % is 16 bits and 0 % is 1 bit). Dry/Wet [Dry/Wet] is fixed at fully wet: the slot Mix (insert) or the return fader does the blend.
// Port changes: Dry/Wet fixed; no dither and no tiny-noise denormal lines (silence stays silence); a non-finite sample reads as 0; the hold rate
// is relative to the 44.1 kHz grid (rate / 44100, as upstream's overallscale); the bit depth glides over a block as upstream does but the
// factor 2^bits is stepped multiplicatively instead of with pow per sample (a block ramp therefore equals upstream to about 1e-13, not bit for bit).
// One class serves both roles: the return (kind 26, key "crush") and the insert (kind 27, key "ins-crush") share the code and the two knobs.
// No latency, no tail, no memory beyond a few doubles, so tailActive() is false and neutral() is never true (even at 100 % / 100 % it quantises).
#include "fnaMixProcessor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindCrush = 26, kindInsertCrush = 27;

        enum CrushParam : uint16_t { crushRate = 0, crushBits = 1, crushAntiAlias = 2 };

        // Rate id 0 matches the modulation returns' first knob; Bits is id 1 (no other kind names it).
        inline constexpr std::array<ParamSpec, 3> crushParams{{
            {crushRate, "rate", 0, 100, 60, 0.0f, ParamSpec::Lin},
            {crushBits, "bits", 0, 100, 60, 0.0f, ParamSpec::Lin},
            {crushAntiAlias, "antialias", 0, 1, 0, 0.0f, ParamSpec::Step},
        }};

        class CrushProcessor final : public MixProcessor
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
                m_rez = m_rezTarget;
                m_bit = m_bitTarget;
                m_cycle = 1.0;
                for(auto& c : m_ch) c = Chan{};
                m_aa = {};
            }

            void setParam(const uint16_t id, const float value) override
            {
                if(id >= crushParams.size() || !std::isfinite(value)) return;
                m_values[id] = std::clamp(value, crushParams[id].min, crushParams[id].max);
                design();
            }

            void process(float* l, float* r, const uint32_t n) override
            {
                if(n == 0) return;
                const double inv = 1.0 / double(n);
                const double rezA = m_rez, rezB = m_rezTarget, bitA = m_bit, bitB = m_bitTarget;
                const double dRez = rezB - rezA;
                const bool ramp = bitA != bitB;
                const double ratio = ramp ? std::exp2((bitB - bitA) * inv) : 1.0;
                double factor = ramp ? std::exp2(bitA) : std::exp2(bitB);
                double cycle = m_cycle;
                const bool antiAlias = m_values[crushAntiAlias] >= 0.5f;
                const double aaCoef = 1.0 - std::exp(-6.283185307179586 * std::min(0.45, 0.45 * rezB));   // rezB is the hold rate in cycles per host sample
                Chan a = m_ch[0], b = m_ch[1];
                for(uint32_t k = 0; k < n; ++k)
                {
                    // upstream: temp = (frames left) / frames, rez = A x temp + B x (1 - temp), so sample k sits (k + 1) / n of the way to B
                    double rez = rezA + dRez * double(k + 1) * inv;
                    if(rez < 0.0005) rez = 0.0005;
                    factor *= ratio;
                    const double back = 1.0 / factor;
                    const double offset = 0.5 * back;
                    double xl = l[k], xr = r[k];
                    if(!std::isfinite(xl)) xl = 0.0;
                    if(!std::isfinite(xr)) xr = 0.0;
                    if(antiAlias)
                    {   // CAP2: two one-poles at 0.45 of the hold rate, ahead of the rounding and the hold
                        m_aa[0] += aaCoef * (xl - m_aa[0]); m_aa[1] += aaCoef * (m_aa[0] - m_aa[1]); xl = m_aa[1];
                        m_aa[2] += aaCoef * (xr - m_aa[2]); m_aa[3] += aaCoef * (m_aa[2] - m_aa[3]); xr = m_aa[3];
                    }
                    xl = std::floor(xl * factor + offset) * back;
                    xr = std::floor(xr * factor + offset) * back;
                    cycle += rez;
                    if(cycle > 1.0)
                    {
                        cycle -= 1.0;
                        a.c = a.b; a.b = a.a; a.a = xl;
                        b.c = b.b; b.b = b.a; b.a = xr;
                    }
                    const double inCy = 1.0 - cycle;
                    l[k] = float(bezier(a, cycle, inCy));
                    r[k] = float(bezier(b, cycle, inCy));
                }
                m_ch[0] = a; m_ch[1] = b;
                m_cycle = cycle;
                m_rez = rezB;
                m_bit = bitB;
            }

            [[nodiscard]] bool tailActive() const override { return false; }

        private:
            struct Chan { double a = 0.0, b = 0.0, c = 0.0; };   // the last three held values, newest first

            static double bezier(const Chan& s, const double cy, const double inCy)
            {
                const double cb = s.c * inCy + s.b * cy;
                const double ba = s.b * inCy + s.a * cy;
                return (s.b + cb * inCy + ba * cy) * 0.5;
            }

            void design()
            {
                const double a = double(m_values[crushRate]) / 100.0, b = double(m_values[crushBits]) / 100.0;
                m_rezTarget = a * a * a / m_scale;
                m_bitTarget = b * 15.0 + 1.0;
            }

            std::array<float, 3> m_values{crushParams[0].def, crushParams[1].def, crushParams[2].def};
            std::array<double, 4> m_aa{};   // the anti-alias poles, left then right
            double m_scale = 1.0;
            double m_rez = 0.0, m_rezTarget = 0.0, m_bit = 1.0, m_bitTarget = 1.0;
            double m_cycle = 1.0;
            std::array<Chan, 2> m_ch{};
        };
    }
}
