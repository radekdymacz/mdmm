#pragma once
// Our port of the Airwindows Texturize as the Texture insert kind (Chris Johnson, MIT; upstream commit e68f75154ed0, docs/PROVENANCE.md
// "Airwindows code (MIT)"; docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 13, M41). The upstream *Proc.cpp is vendored for the port test only
// (engine/third_party/airwindows/); this file is written for the engine.
// What it does (read from the source): it adds a grain of tape-like texture that exists only where the sound moves. The idea is "noise that is
// scaled by the signal": a slow random walk (noiseA, +r then -r, r random 0..1, and the sign of the step is re-aimed at every zero crossing of the
// input so the walk stays near 0) is multiplied by the size of the (shaped) input and run through sin(); the result is smoothed by a one-pole whose
// speed follows the slew (how fast the input moves) and cross-faded with its own past by the same slew. Where the input does not move, the texture
// holds still; where it moves fast, the texture is lively and bright.
//  * Bright [Bright] 0..100 %: sets how much slew is needed to open the smoother, slewAmount = (Bright^2 * 4 + 0.71) / rate scale. More Bright, a faster,
//    brighter texture.
//  * Punchy [Punchy] 0..100 %: dynAmount = Punchy^2. Below 0.5 the input is bent towards sin (a gentle compression of peaks), above 0.5 towards asin
//    (an expansion), and the texture depth (0.2 - 0.125 dynAmount) and its memory (0.86 - 0.125 dynAmount) follow.
//  * Amount [Dry/Wet] 0..100 %: wet = (Amount)^5, the share of the texture that replaces the dry sound. Unlike most Dry/Wet knobs this one is the
//    effect's depth (the dry sound is the other share), so it is kept as a knob named Amount; the slot Mix then blends the whole result with the dry.
//    The default is 50 % (wet 3 %), a hint of grain.
// Port changes: no dither and no tiny-noise line (upstream feeds 1e-8 noise into silence so the walk keeps running; the port runs it on exact zeros);
// the random generator is upstream's xorshift32 with fixed seeds, stepped once per sample for each channel; a non-finite sample reads as 0 and a
// huge one is held at +-1000; Bright, Punchy and Amount glide linearly over each block; sin() and asin() are polynomials (no libm per sample); the
// random walk is held inside +-1e4. Upstream leaves the texture memory frozen when the input is silent (the slew is 0, so the smoother never moves):
// the port fades that memory out with a one-pole after 8192 samples (about 170 ms) of exact digital silence on a channel, so a stopped sound ends
// in silence; it never acts while there is signal. No latency. tailActive() is true until the memory is below -140 dB.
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
        inline constexpr uint16_t kindInsertTexture = 37;

        enum TextureParam : uint16_t { textureBright = 0, texturePunchy = 1, textureAmount = 2 };

        inline constexpr std::array<ParamSpec, 3> textureParams{{
            {textureBright, "bright", 0, 100, 50, 0.0f, ParamSpec::Lin},
            {texturePunchy, "punchy", 0, 100, 50, 0.0f, ParamSpec::Lin},
            {textureAmount, "texture", 0, 100, 50, 0.0f, ParamSpec::Lin},
        }};

        class TextureProcessor final : public MixProcessor
        {
        public:
            bool prepare(const double rate, const uint32_t) override
            {
                m_scale = std::clamp((rate > 0 ? rate : 44100.0) / 44100.0, 0.25, 8.0);
                design();
                reset();
                return true;
            }

            void reset() override
            {
                m_slewAmount = m_slewTarget; m_dyn = m_dynTarget; m_wet = m_wetTarget;
                for(auto& c : m_ch) c = Chan{};
                m_ch[0].seed = 0x1badc0deu; m_ch[1].seed = 0x2f6e2b11u;
                m_tail = false;
            }

            void setParam(const uint16_t id, const float value) override
            {
                if(id >= textureParams.size() || !std::isfinite(value)) return;
                m_values[id] = std::clamp(value, textureParams[id].min, textureParams[id].max);
                design();
            }

            void process(float* l, float* r, const uint32_t n) override
            {
                if(n == 0) return;
                const double inv = 1.0 / double(n);
                const double dSlew = (m_slewTarget - m_slewAmount) * inv, dDyn = (m_dynTarget - m_dyn) * inv, dWet = (m_wetTarget - m_wet) * inv;
                for(uint32_t i = 0; i < n; ++i)
                {
                    const double f = double(i + 1);
                    const double slewAmount = m_slewAmount + dSlew * f, dyn = m_dyn + dDyn * f, wet = m_wet + dWet * f;
                    l[i] = float(channel(m_ch[0], awmath::sanitise(l[i]), slewAmount, dyn, wet));
                    r[i] = float(channel(m_ch[1], awmath::sanitise(r[i]), slewAmount, dyn, wet));
                }
                m_slewAmount = m_slewTarget; m_dyn = m_dynTarget; m_wet = m_wetTarget;
                settle();
            }

            [[nodiscard]] bool stereo() const override { return true; }   // its two channels differ for a mono input: a track chain with it runs stereo
            [[nodiscard]] bool tailActive() const override { return m_tail; }

        private:
            struct Chan
            {
                bool polarity = false, flip = true;
                double lastSample = 0.0, iirSample = 0.0, noiseA = 0.0, noiseC = 0.0;
                uint32_t seed = 1;
                uint32_t silent = 0;   // samples of exact digital silence in a row
            };

            static constexpr uint32_t silenceHold = 8192;

            void settle()
            {
                m_tail = false;
                for(const Chan& c : m_ch) if(std::fabs(c.noiseC) >= 1e-9 || std::fabs(c.iirSample) >= 1e-9) m_tail = true;
            }

            double channel(Chan& c, const double dry, const double slewAmount, const double dyn, const double wet) const
            {
                double x = dry;
                if(x < 0.0)
                {
                    if(c.polarity) c.flip = c.noiseA < 0.0;
                    c.polarity = false;
                }
                else c.polarity = true;
                const double rnd = awmath::unit(c.seed);
                if(c.flip) c.noiseA += rnd; else c.noiseA -= rnd;   // the random walk
                c.noiseA = std::clamp(c.noiseA, -1e4, 1e4);
                c.flip = !c.flip;
                x = std::clamp(x, -1.0, 1.0);
                if(dyn < 0.4999) x = (x * dyn * 2.0) + (awmath::sine(x) * (1.0 - (dyn * 2.0)));
                if(dyn > 0.5001) x = (awmath::arcsine(x) * ((dyn * 2.0) - 1.0)) + (x * (1.0 - ((dyn * 2.0) - 1.0)));
                double noiseB = awmath::sine(c.noiseA * (0.2 - (dyn * 0.125)) * std::fabs(x));
                double slew = std::fabs(x - c.lastSample) * slewAmount;
                c.lastSample = x * (0.86 - (dyn * 0.125));
                if(slew > 1.0) slew = 1.0;
                double iirIntensity = slew * 2.472;
                iirIntensity *= iirIntensity;
                if(iirIntensity > 1.0) iirIntensity = 1.0;
                c.iirSample = (c.iirSample * (1.0 - iirIntensity)) + (noiseB * iirIntensity);
                noiseB = c.iirSample;
                noiseB = (noiseB * slew) + (c.noiseC * (1.0 - slew));
                c.noiseC = noiseB;
                if(dry == 0.0)
                {
                    if(c.silent < silenceHold) ++c.silent;
                    else { c.noiseC *= 0.999; c.iirSample *= 0.999; if(std::fabs(c.noiseC) < 1e-9) c.noiseC = 0.0; if(std::fabs(c.iirSample) < 1e-9) c.iirSample = 0.0; }
                }
                else c.silent = 0;
                awmath::xorshift(c.seed);
                return (c.noiseC * wet) + (dry * (1.0 - wet));
            }

            void design()
            {
                const double a = double(m_values[textureBright]) / 100.0, b = double(m_values[texturePunchy]) / 100.0, cc = double(m_values[textureAmount]) / 100.0;
                m_slewTarget = ((a * a * 4.0) + 0.71) / m_scale;
                m_dynTarget = b * b;
                m_wetTarget = cc * cc * cc * cc * cc;
            }

            std::array<float, 3> m_values{textureParams[0].def, textureParams[1].def, textureParams[2].def};
            double m_scale = 1.0;
            double m_slewAmount = 0.0, m_slewTarget = 0.0, m_dyn = 0.0, m_dynTarget = 0.0, m_wet = 0.0, m_wetTarget = 0.0;
            bool m_tail = false;
            std::array<Chan, 2> m_ch{};
        };
    }
}
