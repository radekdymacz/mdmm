#pragma once
// Parametric EQ: an insert kind (id 51, key "ins-peq"). Our own code (RBJ cookbook biquads, fnaMixBiquad.h). Techno sound design needs a surgical EQ the three-band EQ3 does not
// give (docs/genres/11-techno-sound-design-gaps.md rows 5, 35, 50): a low shelf (corner 100 Hz), two bells and a high shelf (corner 8 kHz). Bell A reaches 40 Hz and a Q of 20,
// a narrow notch at the bass note; bell B has a fixed Q of 1. An insert has at most 8 knobs (the modulation nodes address them), so the high pass and low pass with their slopes
// are the separate Cut Filter (fnaMixCutFilter.h). Linear, so it works at any level and is not wrapped in LevelAligned.
//   Mode: Stereo filters left and right; Mid filters only the mid (L+R)/2 and leaves the side exactly as it was; Side filters only the side (L-R)/2 (the mid/side EQ
//   of row 50: cut the sides at 300 Hz, lift them above 8 kHz, keep the middle).
//   All gains at 0 dB changes nothing: the slot is skipped bit for bit (neutral()).
// Coefficients are designed once per block from the last parameters (no libm per sample), the filters are double precision, and nothing is smoothed inside the block, so the
// result does not depend on how the host splits the blocks. Every stage keeps its own filter state when another stage is switched on or off.
#include "fnaMixBiquad.h"
#include "fnaMixProcessor.h"

#include <array>
#include <cstdint>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindInsertPeq = 51;

        enum PeqParam : uint16_t { peqLsGain, peqAFreq, peqAGain, peqAQ, peqBFreq, peqBGain, peqHsGain, peqMode, peqCount };

        // real units; the grid laws live in contract/schema/effect-kinds.json (fnaMixTechnoFxTest proves def = the law at the default grid value)
        inline constexpr std::array<ParamSpec, peqCount> peqParams{{
            {peqLsGain,  "pqlsg",  -15, 15,   0,       0.0f, ParamSpec::Db},
            {peqAFreq,   "pqaf",   40, 1500,  100.0f,  0.0f, ParamSpec::Log},
            {peqAGain,   "pqag",   -24, 24,   0,       0.0f, ParamSpec::Db},
            {peqAQ,      "pqaq",   0.3f, 20,  1.0f,    0.0f, ParamSpec::Log},
            {peqBFreq,   "pqbf",   200, 16000, 1012.0f, 0.0f, ParamSpec::Log},
            {peqBGain,   "pqbg",   -24, 24,   0,       0.0f, ParamSpec::Db},
            {peqHsGain,  "pqhsg",  -15, 15,   0,       0.0f, ParamSpec::Db},
            {peqMode,    "pqmode", 0,  2,     0,       0.0f, ParamSpec::Step},
        }};

        class PeqProcessor final : public MixProcessor
        {
        public:
            static constexpr double lowShelfHz = 100.0, highShelfHz = 8000.0, bellBQ = 1.0;
            static constexpr int slots = 4;   // 0 low shelf, 1 bell A, 2 bell B, 3 high shelf

            bool prepare(const double rate, const uint32_t) override
            {
                if(!(rate > 0)) return false;
                m_rate = rate;
                for(size_t i = 0; i < peqCount; ++i) m_p[i] = peqParams[i].def;
                m_dirty = true;
                reset();
                return true;
            }
            void reset() override { for(auto& ch : m_state) for(auto& s : ch) s.clear(); m_tail = false; }
            void setParam(const uint16_t id, const float value) override
            {
                if(id >= peqCount || !std::isfinite(value)) return;
                m_p[id] = std::clamp(value, peqParams[id].min, peqParams[id].max);
                m_dirty = true;
            }
            void process(float* l, float* r, const uint32_t n) override
            {
                if(m_dirty) design();
                if(m_count == 0) return;
                const int mode = m_mode;
                float peak = 0.0f;
                for(uint32_t i = 0; i < n; ++i)
                {
                    float a = l[i], b = r[i];
                    if(mode == 0) { a = chain(0, a); b = chain(1, b); }
                    else
                    {
                        const float m = 0.5f * (a + b), s = 0.5f * (a - b);
                        if(mode == 1) { const float m2 = chain(0, m); a = m2 + s; b = m2 - s; }
                        else { const float s2 = chain(0, s); a = m + s2; b = m - s2; }
                    }
                    l[i] = a; r[i] = b;
                    peak = std::max(peak, std::max(std::fabs(a), std::fabs(b)));
                }
                for(auto& ch : m_state) for(auto& s : ch) s.flush();
                if(!std::isfinite(peak)) { reset(); return; }
                m_tail = peak > 1e-9f;
            }
            [[nodiscard]] bool tailActive() const override { return m_count != 0 && m_tail; }
            [[nodiscard]] bool neutral() const override
            {
                return std::fabs(m_p[peqLsGain]) < 0.01f && std::fabs(m_p[peqAGain]) < 0.01f && std::fabs(m_p[peqBGain]) < 0.01f && std::fabs(m_p[peqHsGain]) < 0.01f;
            }

        private:
            float chain(const int ch, float x)
            {
                auto& st = m_state[size_t(ch)];
                for(int k = 0; k < m_count; ++k) x = st[size_t(m_slot[size_t(k)])].tick(m_coef[size_t(k)], x);
                return x;
            }
            void design()
            {
                m_dirty = false;
                m_count = 0;
                m_mode = std::clamp(int(m_p[peqMode] + 0.5f), 0, 2);
                const auto add = [&](const int slot, const BiquadCoef& c) { m_slot[size_t(m_count)] = slot; m_coef[size_t(m_count++)] = c; };
                if(std::fabs(m_p[peqLsGain]) >= 0.01f) add(0, BiquadCoef::lowShelf(lowShelfHz, m_p[peqLsGain], m_rate));
                if(std::fabs(m_p[peqAGain]) >= 0.01f) add(1, BiquadCoef::peaking(m_p[peqAFreq], m_p[peqAQ], m_p[peqAGain], m_rate));
                if(std::fabs(m_p[peqBGain]) >= 0.01f) add(2, BiquadCoef::peaking(m_p[peqBFreq], bellBQ, m_p[peqBGain], m_rate));
                if(std::fabs(m_p[peqHsGain]) >= 0.01f) add(3, BiquadCoef::highShelf(highShelfHz, m_p[peqHsGain], m_rate));
            }
            double m_rate = 44100.0;
            std::array<float, peqCount> m_p{};
            bool m_dirty = true, m_tail = false;
            int m_count = 0, m_mode = 0;
            std::array<BiquadCoef, slots> m_coef{};
            std::array<int, slots> m_slot{};
            std::array<std::array<BiquadState, slots>, 2> m_state{};
        };
    }
}
