#pragma once
// Our port of the Airwindows Slew3 as the Soften insert kind (Chris Johnson, MIT; upstream commit e68f75154ed0, docs/PROVENANCE.md
// "Airwindows code (MIT)"; docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 13, M35). The upstream *Proc.cpp is vendored for the port test only
// (engine/third_party/airwindows/); this file is written for the engine.
// What it does (slew limiting): per channel it keeps the last three samples. It predicts how far the new sample may move from the last one and
// refuses any step bigger than a threshold per sample: if the new sample jumps more than the threshold away from the previous sample (the jump
// is measured with a correction from the two steps before it), the output is the previous sample plus or minus the threshold. The stored last
// sample is then replaced by a blend of 62 % limited output and 38 % raw input, so a big jump is fed back as a partial step. Fast edges and
// bright high-frequency content lose level and steepness (the highs soften, clicks and edges round off); slow material passes untouched.
// Threshold = (1 - Clamping)^4 / (rate / 44100) per sample, so the same Amount softens the same range of frequencies at every sample rate.
// Knob, plain name (upstream name in brackets): Amount [Clampng] 0..100 %. 0 % = the threshold is 1.0 per sample at 44.1 kHz, which passes any
// signal inside +-1 unchanged, so the port calls 0 % neutral and skips the slot; 100 % = a threshold of 0: the output can only repeat older samples, so a loud 10 kHz tone is left at about a third. No Dry/Wet
// upstream: the slot Mix does the blend.
// Port changes: no dither and no tiny-noise line (silence stays silence); a non-finite sample reads as 0 and a huge one is held at +-1000;
// the threshold glides linearly over each block (upstream takes the knob as it comes); the history is cleared when the knob leaves 0 %, so a
// slot that was skipped does not wake with stale samples. No latency; the memory is three samples, so tailActive() is false.
#include "fnaMixProcessor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindInsertSoften = 32;

        enum SoftenParam : uint16_t { softenAmount = 0 };

        inline constexpr std::array<ParamSpec, 1> softenParams{{
            {softenAmount, "amount", 0, 100, 50, 0.0f, ParamSpec::Lin},
        }};

        class SoftenProcessor final : public MixProcessor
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
                m_threshold = m_target;
                for(auto& c : m_ch) c = Chan{};
            }

            void setParam(const uint16_t id, const float value) override
            {
                if(id != softenAmount || !std::isfinite(value)) return;
                const float v = std::clamp(value, softenParams[0].min, softenParams[0].max);
                const bool wake = m_amount == 0.0f && v != 0.0f;
                m_amount = v;
                design();
                if(wake) reset();
            }

            void process(float* l, float* r, const uint32_t n) override
            {
                if(n == 0) return;
                const double t0 = m_threshold, dT = (m_target - t0) / double(n);
                Chan a = m_ch[0], b = m_ch[1];
                for(uint32_t k = 0; k < n; ++k)
                {
                    const double threshold = t0 + dT * double(k + 1);
                    l[k] = float(channel(a, sanitise(l[k]), threshold));
                    r[k] = float(channel(b, sanitise(r[k]), threshold));
                }
                m_ch[0] = a; m_ch[1] = b;
                m_threshold = m_target;
            }

            [[nodiscard]] bool tailActive() const override { return false; }
            [[nodiscard]] bool neutral() const override { return m_amount == 0.0f; }

        private:
            struct Chan { double a = 0.0, b = 0.0, c = 0.0; };   // upstream lastSampleA/B/C: the newest (blended) sample and the two before it

            static double sanitise(const double x)
            {
                if(!(std::fabs(x) <= 1e3)) return std::fabs(x) > 1e3 ? std::copysign(1e3, x) : 0.0;   // a non-finite sample reads as 0, a huge one is held at +-1000
                return x;
            }

            static double channel(Chan& s, double x, const double threshold)
            {
                double clamp = (s.b - s.c) * 0.381966011250105;
                clamp -= (s.a - s.b) * 0.6180339887498948482045;
                clamp += x - s.a;   // regular slew clamping added
                s.c = s.b;
                s.b = s.a;
                s.a = x;
                if(clamp > threshold) x = s.b + threshold;
                if(-clamp > threshold) x = s.b - threshold;
                s.a = s.a * 0.381966011250105 + x * 0.6180339887498948482045;   // split the difference between raw and limited for the history
                return x;
            }

            void design()
            {
                const double open = 1.0 - double(m_amount) / 100.0;
                m_target = open * open * open * open / m_scale;
            }

            float m_amount = softenParams[0].def;
            double m_scale = 1.0;
            double m_threshold = 0.0625, m_target = 0.0625;
            std::array<Chan, 2> m_ch{};
        };
    }
}
