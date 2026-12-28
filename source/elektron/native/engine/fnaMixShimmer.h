#pragma once
// Shimmer: a reverb whose tail is pitch shifted and fed back into the reverb, a return kind (id 50, key "shimmer"). Our own code (docs/PROVENANCE.md "Pitch, Grain Delay,
// Repeat, Shimmer"). It is the Quad network (fnaMixQuad.h, Hall mode, its 16-bit grain and its own predelay, Size and Mod) with the dual-delay shifter of the Pitch insert
// (fnaMixPitch.h, one mono PitchCore) in a loop around it:
//   send -> + loop -> Quad (Hall) -> wet -> mono -> Tone low pass -> shifter (+12, +7, +5 or -12 semitones) -> x loop gain -> back to the network input -> Level -> out.
//   Every pass of the tail through the loop climbs the interval and dies out: the loop gain is min(0.7 x Shimmer, 0.95 - decayGain), decayGain = 0.2 + 0.4 x (position of
//   Decay on its 0.5 .. 15 s range), so a longer decay leaves less room for the loop and the sum of loop and reverb never regenerates.
//   * The loop is a fixed 16-frame delay (plus the shifter's half window of 25 ms): the signal is processed in chunks of at most 16 frames, so the loop itself does not depend on
//     the block size the host sends (the Quad network inside keeps its control timing per block, as Quad alone, so the graph's 32-frame block is part of the sound).
//   * Decay 0.5 .. 15 s is Quad's RT60 (0.2 x 75^(d / 100), capped at 15 s); Predelay 0 .. 200 ms is Quad's predelay (0 .. 250 ms) scaled; Size and Mod are Quad's.
//   * Gain staging: the Quad network is level dependent (16-bit words), so the kind is built behind mix::insertAlignDb like Quad; the loop is bounded to +-2.
//   * Memory: Quad's 65,536 words (131,072 bytes) plus the shifter (one 100 ms channel, 32 KiB at 44.1 / 48 kHz, 64 KiB at 96 kHz) and a 32-frame loop line = about 164 KB.
#include "fnaMixPitch.h"
#include "fnaMixQuad.h"

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindShimmer = 50;

        // Return parameter ids are one shared name table (decay 0, predelay 2, tone 4, mod 6, level 13 as in the other returns; shimmer 14, interval 15, room 16 are new).
        enum ShimmerParam : uint16_t { shimmerDecay = 0, shimmerPredelay = 2, shimmerTone = 4, shimmerMod = 6, shimmerLevel = 13, shimmerAmount = 14, shimmerInterval = 15, shimmerRoom = 16 };

        inline constexpr std::array<ParamSpec, 8> shimmerParams{{
            {shimmerDecay,    "decay",    500,  15000, 6035, 6.0f, ParamSpec::Log},
            {shimmerAmount,   "shimmer",  0,    100,   50,   6.0f, ParamSpec::Lin},
            {shimmerInterval, "interval", 0,    3,     0,    0.0f, ParamSpec::Step},   // +12, +7, +5, -12 semitones
            {shimmerTone,     "tone",     1000, 16000, 5991, 6.0f, ParamSpec::Log},
            {shimmerPredelay, "predelay", 0,    200,   20,   6.0f, ParamSpec::Lin},
            {shimmerRoom,     "room",     0,    100,   70,   6.0f, ParamSpec::Lin},
            {shimmerMod,      "mod",      0,    100,   20,   6.0f, ParamSpec::Lin},
            {shimmerLevel,    "level",    0,    100,   100,  6.0f, ParamSpec::Lin},
        }};

        class ShimmerReturn final : public MixProcessor
        {
        public:
            static constexpr uint32_t chunk = 16;      // the loop delay in frames; also the most a chunk holds
            static constexpr double windowSeconds = 0.05;

            bool prepare(const double rate, const uint32_t maxBlock) override
            {
                if(!(rate > 0)) return false;
                m_rate = rate;
                if(!m_quad.prepare(rate, maxBlock)) return false;
                m_core.prepare(rate);
                m_window = float(windowSeconds * rate);
                m_coef = glideCoefficient(rate, chunk, 12.0);
                apply();
                reset();
                return true;
            }
            void reset() override
            {
                m_quad.reset(); m_core.clear();
                for(auto& v : m_loop) v = 0.0f;
                m_w = 0; m_lp = 0.0f; m_ratio = targetRatio();
            }
            void setParam(const uint16_t id, const float value) override
            {
                if(!std::isfinite(value)) return;
                switch(id)
                {
                    case shimmerDecay:    m_decayMs = std::clamp(value, 500.0f, 15000.0f); break;
                    case shimmerAmount:   m_shimmer = std::clamp(value, 0.0f, 100.0f); break;
                    case shimmerInterval: m_interval = std::clamp(int(std::lround(value)), 0, 3); break;
                    case shimmerTone:     m_toneHz = std::clamp(value, 1000.0f, 16000.0f); break;
                    case shimmerPredelay: m_preMs = std::clamp(value, 0.0f, 200.0f); break;
                    case shimmerRoom:     m_room = std::clamp(value, 0.0f, 100.0f); break;
                    case shimmerMod:      m_mod = std::clamp(value, 0.0f, 100.0f); break;
                    case shimmerLevel:    m_level = std::clamp(value, 0.0f, 100.0f); break;
                    default: return;
                }
                apply();
            }
            void process(float* l, float* r, const uint32_t n) override
            {
                uint32_t done = 0;
                while(done < n)
                {
                    const uint32_t c = std::min(chunk, n - done);
                    float* pl = l + done; float* pr = r + done;
                    for(uint32_t i = 0; i < c; ++i)
                    {
                        const float fb = m_gain * m_loop[(m_w + i - chunk) & 31u];
                        pl[i] += fb; pr[i] += fb;
                    }
                    m_ratio += (targetRatio() - m_ratio) * m_coef;
                    m_quad.process(pl, pr, c);
                    const double dph = (1.0 - m_ratio) / double(m_window);
                    for(uint32_t i = 0; i < c; ++i)
                    {
                        const float mono = 0.5f * (pl[i] + pr[i]);
                        m_lp += m_a * (mono - m_lp);
                        float s = m_core.tick(m_lp, m_window, dph);
                        s = std::clamp(s, -2.0f, 2.0f);
                        m_loop[(m_w + i) & 31u] = std::fabs(s) < 1e-25f ? 0.0f : s;
                    }
                    m_w += c;
                    for(uint32_t i = 0; i < c; ++i) { pl[i] *= m_levelGain; pr[i] *= m_levelGain; }
                    done += c;
                }
                if(!m_quad.tailActive() && m_lp != 0.0f) { m_core.clear(); for(auto& v : m_loop) v = 0.0f; m_lp = 0.0f; }
            }
            [[nodiscard]] bool tailActive() const override { return m_quad.tailActive(); }

            [[nodiscard]] size_t memoryBytes() const { return QuadReturn::memWords * sizeof(int16_t) + m_core.bytes() + sizeof(m_loop); }
            [[nodiscard]] float loopGain() const { return m_gain; }

        private:
            static constexpr double ratios[4] = {2.0, 1.4983070768766815, 1.3348398541700344, 0.5};
            double targetRatio() const { return ratios[m_interval]; }
            void apply()
            {
                if(!(m_rate > 0)) return;
                const double sec = double(m_decayMs) * 0.001;
                const double pct = std::clamp(100.0 * std::log(sec / 0.2) / std::log(75.0), 0.0, 100.0);
                m_quad.setParam(quadMode, 3.0f);
                m_quad.setParam(quadDecay, float(pct));
                m_quad.setParam(quadPredelay, float(double(m_preMs) * 0.4));
                m_quad.setParam(quadSize, m_room);
                m_quad.setParam(quadMod, m_mod);
                m_quad.setParam(quadDamp, 40.0f);
                m_quad.setParam(quadDiffusion, 75.0f);
                m_quad.setParam(quadLowCut, 10.0f);
                const double pos = std::clamp(std::log(sec / 0.5) / std::log(30.0), 0.0, 1.0);
                const double decayGain = 0.2 + 0.4 * pos;
                m_gain = float(std::max(0.0, std::min(0.7 * double(m_shimmer) * 0.01, 0.95 - decayGain)));
                const double fc = std::min(double(m_toneHz), 0.45 * m_rate);
                m_a = float(1.0 - std::exp(-2.0 * 3.14159265358979323846 * fc / m_rate));
                m_levelGain = m_level * 0.01f;
            }

            QuadReturn m_quad;
            PitchCore m_core;
            double m_rate = 44100.0, m_coef = 0.1, m_ratio = 2.0;
            float m_window = 2205.0f;
            float m_decayMs = 6035.0f, m_shimmer = 50.0f, m_toneHz = 5991.0f, m_preMs = 20.0f, m_room = 70.0f, m_mod = 20.0f, m_level = 100.0f;
            int m_interval = 0;
            float m_gain = 0.0f, m_a = 0.5f, m_levelGain = 1.0f, m_lp = 0.0f;
            float m_loop[32] = {};
            uint32_t m_w = 0;
        };
    }
}
