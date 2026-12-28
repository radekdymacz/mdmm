#pragma once
// Reverbs in the track chain (docs/MIXER.md section 13, RV1 to RV3; Radek 2026-11-05: "reverb / space in the chain, not only as a send"). The insert
// versions of Space (Galactic3), Plate (kPlate140) and Hall (Verbity2) are the same processors as the return kinds inside ReverbInsert, which adds
// one Mix knob (0 .. 100 % wet, default 35 %): an equal-power crossfade, out = dry * cos(Mix pi/2) + wet * sin(Mix pi/2) (the level of a track stays within 1 dB
// of its dry level at any Mix, fnaMixGainTest), with the dry path untouched (no filter, no delay: the reverbs add no latency). Mix 0 is neutral (neutral() is true once the Mix glide has settled, so the slot wrapper skips the reverb bit-exactly and it costs nothing);
// the reverb starts from a cleared state when Mix leaves 0. Tails end: every one of the three has a loop gain below 1 (Space Decay, Plate Regen, Hall
// Decay are capped in their own files) and goes to sleep when its tail is down. Mix glides linearly over each block (no step).
// The insert knob ids follow the return's ids, the Mix is the next id. Insert parameter names carry a prefix because they are unique across insert kinds.
#include "fnaAwGalactic3.h"
#include "fnaAwKPlate140.h"
#include "fnaAwVerbity2.h"
#include "fnaMixProcessor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindInsertSpace = 60;
        inline constexpr uint16_t kindInsertPlate = 61;
        inline constexpr uint16_t kindInsertHall = 65;

        inline constexpr float reverbInsertMixDefault = 35.0f;

        inline constexpr std::array<ParamSpec, 6> insertSpaceParams{{
            {spaceDecay,      "spdecay",  0, 100, 50, 6.0f, ParamSpec::Lin},
            {spaceBrightness, "spbright", 0, 100, 50, 6.0f, ParamSpec::Lin},
            {spaceDetune,     "spdetune", 0, 100, 50, 6.0f, ParamSpec::Lin},
            {spaceLofi,       "splofi",   0, 100, 0,  6.0f, ParamSpec::Lin},
            {spaceSize,       "spsize",   0, 100, 70, 6.0f, ParamSpec::Lin},
            {5,               "spmix",    0, 100, reverbInsertMixDefault, 6.0f, ParamSpec::Lin},
        }};
        inline constexpr std::array<ParamSpec, 5> insertPlateParams{{
            {plateInput,    "plinput",    0, 100, 100, 6.0f, ParamSpec::Lin},
            {plateRegen,    "plregen",    0, 100, 50,  6.0f, ParamSpec::Lin},
            {platePredelay, "plpredelay", 0, 100, 0,   6.0f, ParamSpec::Lin},
            {plateLofi,     "pllofi",     0, 100, 0,   6.0f, ParamSpec::Lin},
            {4,             "plmix",      0, 100, reverbInsertMixDefault, 6.0f, ParamSpec::Lin},
        }};
        inline constexpr std::array<ParamSpec, 5> insertHallParams{{
            {hallDecay, "hldecay", 0, 100, 40, 6.0f, ParamSpec::Lin},
            {hallSize,  "hlsize",  0, 100, 70, 6.0f, ParamSpec::Lin},
            {hallTone,  "hltone",  0, 100, 35, 6.0f, ParamSpec::Lin},
            {hallWidth, "hlwidth", 0, 100, 60, 6.0f, ParamSpec::Lin},
            {4,         "hlmix",   0, 100, reverbInsertMixDefault, 6.0f, ParamSpec::Lin},
        }};

        // A return reverb as a track insert: `Knobs` is the reverb's own knob count, the Mix is the id after them.
        template <class Reverb, uint16_t Knobs>
        class ReverbInsert final : public MixProcessor
        {
        public:
            bool prepare(const double rate, const uint32_t maxBlock) override
            {
                if(!m_reverb.prepare(rate, maxBlock) || maxBlock == 0) return false;
                m_maxBlock = maxBlock;
                for(auto& c : m_wet) c.assign(maxBlock, 0.0f);
                reset();
                return true;
            }

            void reset() override
            {
                m_reverb.reset();
                m_mix = m_target;
            }

            void setParam(const uint16_t id, const float value) override
            {
                if(!std::isfinite(value)) return;
                if(id < Knobs) { m_reverb.setParam(id, value); return; }
                if(id != Knobs) return;
                const double t = std::clamp(double(value), 0.0, 100.0) * 0.01;
                if(m_mix == 0.0 && m_target == 0.0 && t > 0.0) m_reverb.reset();   // it slept: wake clean
                m_target = t;
            }

            void process(float* l, float* r, const uint32_t n) override
            {
                for(uint32_t base = 0; base < n; base += m_maxBlock)
                {
                    const uint32_t count = std::min(m_maxBlock, n - base);
                    chunk(l + base, r + base, count);
                }
            }

            [[nodiscard]] bool tailActive() const override { return !neutral() && m_reverb.tailActive(); }
            [[nodiscard]] bool neutral() const override { return m_mix == 0.0 && m_target == 0.0; }
            [[nodiscard]] bool stereo() const override { return true; }   // a mono input comes out with two different channels

        private:
            void chunk(float* l, float* r, const uint32_t n)
            {
                if(neutral()) return;
                std::copy(l, l + n, m_wet[0].begin());
                std::copy(r, r + n, m_wet[1].begin());
                m_reverb.process(m_wet[0].data(), m_wet[1].data(), n);
                // the weights glide linearly over the block between the equal-power gains of the old and the new Mix (two cos / sin per block)
                constexpr double halfPi = 1.5707963267948966;
                const double d0 = std::cos(m_mix * halfPi), w0 = std::sin(m_mix * halfPi), d1 = std::cos(m_target * halfPi), w1 = std::sin(m_target * halfPi);
                const double dStep = (d1 - d0) / double(n), wStep = (w1 - w0) / double(n);
                for(uint32_t i = 0; i < n; ++i)
                {
                    const float d = float(d0 + dStep * double(i + 1)), w = float(w0 + wStep * double(i + 1));
                    l[i] = l[i] * d + m_wet[0][i] * w;
                    r[i] = r[i] * d + m_wet[1][i] * w;
                }
                m_mix = m_target;
            }

            Reverb m_reverb;
            uint32_t m_maxBlock = 0;
            double m_mix = reverbInsertMixDefault * 0.01, m_target = reverbInsertMixDefault * 0.01;
            std::array<std::vector<float>, 2> m_wet;
        };

        using SpaceInsert = ReverbInsert<SpaceReturn, 5>;
        using PlateInsert = ReverbInsert<PlateReturn, 4>;
        using HallInsert = ReverbInsert<HallReturn, 4>;
    }
}
