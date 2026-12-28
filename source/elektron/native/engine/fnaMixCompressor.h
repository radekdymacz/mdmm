#pragma once
// Compressor: a feed-forward compressor with real knobs, an insert kind (id 53, key "ins-comp2"). Our own code. The one-knob Comp (kind 14, ButterComp2) is a colour; this
// one is for glue and parallel drum compression (docs/genres/11-techno-sound-design-gaps.md rows 4 and 49): Threshold, Ratio, Attack, Release, soft Knee, Makeup, a
// parallel Mix and a high pass on the detector (so the kick's low end does not pump a whole bus).
//   * Detector: the louder of the two channels (stereo linked), after a one-pole high pass at "Detect HP" (20 Hz = off). Level in dB from a fast log2 (no libm).
//   * Gain computer: the usual static curve with a quadratic soft knee of width Knee (Giannoulis, Massberg, Reiss 2012), in dB.
//   * Smoothing: in the dB domain, one pole with the Attack time while the gain is being pulled down and the Release time while it recovers (a peak-style branching
//     detector), so a time is the time to 63 % of the step. Gain = fast exp2 of (gain reduction + Makeup).
//   * Mix: output = dry + (compressed x makeup - dry) x Mix; the dry path is not delayed (zero latency), so the blend is phase exact. Mix 0 is neutral.
// Gain staging: the compressor works on the level, so the kind sits inside the LevelAligned pair (levelDependent); the Threshold is on that aligned scale, the page shows it
// at the mix level (effect-kinds.json `show`, 1.96 dB lower). Everything is per sample, so the block split does not change the result. process() has no libm.
#include "fnaMixProcessor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindInsertComp2 = 53;

        enum Comp2Param : uint16_t { cpThreshold, cpRatio, cpAttack, cpRelease, cpKnee, cpMakeup, cpMix, cpDetectHp, cpCount };

        // real units; the grid laws live in contract/schema/effect-kinds.json
        inline constexpr std::array<ParamSpec, cpCount> comp2Params{{
            {cpThreshold, "cpthr",    -60,  0,    -18.0f, 0.0f, ParamSpec::Db},
            {cpRatio,     "cpratio",  1.1f, 20,   4.0f,   0.0f, ParamSpec::Log},
            {cpAttack,    "cpatk",    0.1f, 100,  10.2f,  0.0f, ParamSpec::Log},
            {cpRelease,   "cprel",    10,   1000, 122.0f, 0.0f, ParamSpec::Log},
            {cpKnee,      "cpknee",   0,    24,   6.0f,   0.0f, ParamSpec::Lin},
            {cpMakeup,    "cpmakeup", 0,    24,   3.0f,   0.0f, ParamSpec::Db},
            {cpMix,       "cpmix",    0,    100,  100.0f, 0.0f, ParamSpec::Lin},
            {cpDetectHp,  "cphp",     20,   400,  20.0f,  0.0f, ParamSpec::Log},
        }};

        namespace fastmath
        {
            // log2 of a positive finite float, accurate to about 1e-7: the exponent bits plus 2 atanh(z) / ln 2 of the mantissa folded to [0.707, 1.414)
            inline float log2f(const float x)
            {
                uint32_t b; std::memcpy(&b, &x, 4);
                int e = int((b >> 23) & 255u) - 127;
                b = (b & 0x007FFFFFu) | 0x3F800000u;
                float m; std::memcpy(&m, &b, 4);
                if(m > 1.41421356f) { m *= 0.5f; ++e; }
                const float z = (m - 1.0f) / (m + 1.0f), z2 = z * z;
                return float(e) + z * (2.8853900817779268f + z2 * (0.9617966939259756f + z2 * (0.5770780163555854f + z2 * 0.41219858311113245f)));
            }
            // 2^x for x in about -126 .. 126: the fractional part by a degree 5 polynomial (error below 2e-4 relative), the integer part by the exponent bits
            inline float exp2f(const float x)
            {
                const float xi = std::floor(x), f = x - xi;
                const float p = 1.0f + f * (0.6931472f + f * (0.2402265f + f * (0.0555041f + f * (0.0096181f + f * 0.0013334f))));
                const int e = std::clamp(int(xi) + 127, 1, 254);
                const uint32_t b = uint32_t(e) << 23;
                float s; std::memcpy(&s, &b, 4);
                return p * s;
            }
        }

        class Compressor2 final : public MixProcessor
        {
        public:
            bool prepare(const double rate, const uint32_t) override
            {
                if(!(rate > 0)) return false;
                m_rate = rate;
                for(size_t i = 0; i < cpCount; ++i) m_p[i] = comp2Params[i].def;
                design();
                reset();
                return true;
            }
            void reset() override { m_gr = 0.0f; m_hp[0] = m_hp[1] = 0.0f; m_minGain = 1.0f; m_quiet = false; }
            void setParam(const uint16_t id, const float value) override
            {
                if(id >= cpCount || !std::isfinite(value)) return;
                m_p[id] = std::clamp(value, comp2Params[id].min, comp2Params[id].max);
                design();
            }
            void process(float* l, float* r, const uint32_t n) override
            {
                float minGr = 0.0f, peak = 0.0f;
                for(uint32_t i = 0; i < n; ++i)
                {
                    const float a = l[i], b = r[i];
                    float da = a, db = b;
                    if(m_hpOn)
                    {
                        m_hp[0] += m_hpCoef * (a - m_hp[0]); da = a - m_hp[0];
                        m_hp[1] += m_hpCoef * (b - m_hp[1]); db = b - m_hp[1];
                    }
                    const float level = std::max(std::fabs(da), std::fabs(db));
                    const float levelDb = level > 1e-9f ? 6.0205999f * fastmath::log2f(level) : -180.0f;
                    const float target = staticGain(levelDb);   // <= 0
                    m_gr += (target < m_gr ? m_attackCoef : m_releaseCoef) * (target - m_gr);
                    if(m_gr > -1e-6f) m_gr = 0.0f;
                    const float g = fastmath::exp2f((m_gr + m_makeupDb) * 0.16609640f);
                    const float wl = a * g, wr = b * g;
                    const float ol = a + (wl - a) * m_mix, orr = b + (wr - b) * m_mix;
                    l[i] = ol; r[i] = orr;
                    if(m_gr < minGr) minGr = m_gr;
                    peak = std::max(peak, std::max(std::fabs(ol), std::fabs(orr)));
                }
                if(!std::isfinite(peak)) { reset(); return; }
                m_minGain = fastmath::exp2f(minGr * 0.16609640f);
                m_quiet = peak > 1e-9f || m_gr < -1e-3f;
            }
            [[nodiscard]] bool tailActive() const override { return m_quiet; }
            [[nodiscard]] bool neutral() const override { return m_p[cpMix] < 0.05f; }
            [[nodiscard]] float gainReduction() const override { return m_minGain; }

        private:
            // the static curve: gain change in dB (<= 0) for an input level in dB, with the soft knee
            [[nodiscard]] float staticGain(const float levelDb) const
            {
                const float over = levelDb - m_p[cpThreshold], w = m_p[cpKnee];
                if(w < 0.01f) return over > 0.0f ? over * m_slope : 0.0f;
                if(2.0f * over < -w) return 0.0f;
                if(2.0f * std::fabs(over) <= w) { const float k = over + 0.5f * w; return m_slope * k * k / (2.0f * w); }
                return over * m_slope;
            }
            void design()
            {
                m_slope = 1.0f / m_p[cpRatio] - 1.0f;
                m_attackCoef = float(1.0 - std::exp(-1.0 / (double(m_p[cpAttack]) * 0.001 * m_rate)));
                m_releaseCoef = float(1.0 - std::exp(-1.0 / (double(m_p[cpRelease]) * 0.001 * m_rate)));
                m_makeupDb = m_p[cpMakeup];
                m_mix = m_p[cpMix] * 0.01f;
                m_hpOn = m_p[cpDetectHp] > 20.5f;
                m_hpCoef = float(1.0 - std::exp(-2.0 * 3.14159265358979323846 * double(m_p[cpDetectHp]) / m_rate));   // the low pass whose complement is the high pass
            }
            double m_rate = 44100.0;
            std::array<float, cpCount> m_p{};
            float m_slope = -0.75f, m_attackCoef = 0.01f, m_releaseCoef = 0.001f, m_makeupDb = 0.0f, m_mix = 1.0f, m_hpCoef = 0.01f;
            float m_gr = 0.0f, m_minGain = 1.0f;
            float m_hp[2] = {0.0f, 0.0f};
            bool m_hpOn = false, m_quiet = false;
        };
    }
}
