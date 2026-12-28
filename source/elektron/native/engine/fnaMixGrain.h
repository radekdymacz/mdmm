#pragma once
// Grain Delay: a granular delay / texture return (kind 48, key "grain"). Our own algorithm and code; nothing copied (docs/PROVENANCE.md "Pitch, Grain Delay, Repeat, Shimmer").
//   input -> 2.5 s stereo circular buffer -> up to 16 grains, each a window of `Size` ms read at a random place `Spread` ms behind the write head, at pitch ratio
//   2^((Pitch + random +-Scatter cents) / 12), with a random left / right balance -> sum -> `Tone` one-pole low pass -> `Feedback` (soft-saturated) back into the buffer
//   -> `Level` -> out. A new grain starts every `Density` ms with +-30 % jitter; the grains are a fixed array, the window is a smoothstep triangle (C1, ends at zero),
//   linear interpolation, own xorshift PRNG with a fixed seed (reset reseeds, so a render is repeatable).
//   * Overlap normalisation: the grain sum is scaled by 1 / max(1, 0.5 x size / density) so even a coherent pile of grains never exceeds the input level.
//   * Feedback ends: the feedback gain is min(Feedback x 0.92, 10^(-4.5 x D / 6 s)) with D = 10 ms + Spread / 2 the mean read delay, so the tail is 90 dB down in about six
//     seconds at the mean delay (the longest paths take a little more), and the feedback signal goes through x / (1 + 3|x|), which is bounded. A grain never reads closer than
//     10 ms to the write head (no pitched comb), and never past the head when it is shifted up.
//   * Gain staging: the saturator sits at the level a -10 dBFS track would reach, so the kind is flagged level dependent and built behind mix::insertAlignDb.
//   * Memory: 2.5 s x 2 channels x 4 bytes = 880,000 bytes at 44.1 kHz, 960,000 at 48 kHz, 1,920,000 at 96 kHz (all in prepare). Nothing allocates, locks or calls libm per sample;
//     a grain start (control rate, at most 200 per second per instance) uses one exp2 and one sqrt-free balance.
#include "fnaMixProcessor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindGrain = 48;

        // Return parameter ids are one shared name table (feedback 2 and tone 4 as in the other returns, level 13).
        enum GrainParam : uint16_t { grainFeedback = 2, grainTone = 4, grainSize = 8, grainDensity = 9, grainSpread = 10, grainPitch = 11, grainScatter = 12, grainLevel = 13 };

        inline constexpr std::array<ParamSpec, 8> grainParams{{
            {grainSize,     "grainsize", 10,   250,   80,    6.0f, ParamSpec::Log},
            {grainDensity,  "density",   5,    200,   40,    6.0f, ParamSpec::Log},
            {grainSpread,   "spread",    0,    2000,  508,   6.0f, ParamSpec::Lin},
            {grainPitch,    "pitch",     -24,  24,    0,     6.0f, ParamSpec::Lin},
            {grainScatter,  "scatter",   0,    100,   10,    6.0f, ParamSpec::Lin},
            {grainFeedback, "feedback",  0,    100,   30,    6.0f, ParamSpec::Lin},
            {grainTone,     "tone",      1000, 20000, 7971,  6.0f, ParamSpec::Log},
            {grainLevel,    "level",     0,    100,   100,   6.0f, ParamSpec::Lin},
        }};

        class GrainReturn final : public MixProcessor
        {
        public:
            static constexpr int maxGrains = 16;
            static constexpr double bufferSeconds = 2.5, minDelaySeconds = 0.010, tailSeconds = 6.0;
            static constexpr float quietLevel = 3.2e-5f;   // -90 dBFS

            bool prepare(const double rate, const uint32_t) override
            {
                if(!(rate > 0)) return false;
                m_rate = rate;
                size_t len = 1024;
                while(double(len) < rate * bufferSeconds) len <<= 1;
                m_len = len; m_mask = len - 1;
                m_buf[0].assign(len, 0.0f); m_buf[1].assign(len, 0.0f);
                m_usable = size_t(rate * bufferSeconds);   // the farthest a read may reach
                m_hotLimit = uint32_t(rate * (bufferSeconds + 0.1));
                design();
                reset();
                return true;
            }
            void reset() override
            {
                std::fill(m_buf[0].begin(), m_buf[0].end(), 0.0f); std::fill(m_buf[1].begin(), m_buf[1].end(), 0.0f);
                m_w = 0;
                for(auto& g : m_grains) g.active = false;
                m_rng = 0x2545F491u;
                m_nextGrain = 0.0;
                m_lp[0] = m_lp[1] = 0.0f; m_fb[0] = m_fb[1] = 0.0f;
                m_hot = m_hotLimit;
            }
            void setParam(const uint16_t id, const float value) override
            {
                if(!std::isfinite(value)) return;
                switch(id)
                {
                    case grainSize:     m_size = std::clamp(value, 10.0f, 250.0f); break;
                    case grainDensity:  m_density = std::clamp(value, 5.0f, 200.0f); break;
                    case grainSpread:   m_spread = std::clamp(value, 0.0f, 2000.0f); break;
                    case grainPitch:    m_pitch = std::clamp(value, -24.0f, 24.0f); break;
                    case grainScatter:  m_scatter = std::clamp(value, 0.0f, 100.0f); break;
                    case grainFeedback: m_feedback = std::clamp(value, 0.0f, 100.0f); break;
                    case grainTone:     m_tone = std::clamp(value, 1000.0f, 20000.0f); break;
                    case grainLevel:    m_level = std::clamp(value, 0.0f, 100.0f); break;
                    default: return;
                }
                design();
            }
            void process(float* l, float* r, const uint32_t n) override
            {
                if(m_buf[0].empty()) return;
                float outPeak = 0.0f;
                bool anyIn = false;
                for(uint32_t i = 0; i < n; ++i)
                {
                    float inL = l[i], inR = r[i];
                    if(!(std::fabs(inL) <= 1e30f)) inL = 0.0f;
                    if(!(std::fabs(inR) <= 1e30f)) inR = 0.0f;
                    if(std::fabs(inL) > 1e-9f || std::fabs(inR) > 1e-9f) anyIn = true;
                    // the buffer takes the input plus the feedback of the sum of the last frame
                    m_buf[0][m_w & m_mask] = inL + m_fbGain * saturate(m_fb[0]);
                    m_buf[1][m_w & m_mask] = inR + m_fbGain * saturate(m_fb[1]);
                    if(m_nextGrain <= 0.0) { spawn(); m_nextGrain += nextInterval(); }
                    m_nextGrain -= 1.0;
                    float sumL = 0.0f, sumR = 0.0f;
                    for(auto& g : m_grains)
                    {
                        if(!g.active) continue;
                        const float p = g.age * g.invLen;
                        const float win = shape(p) * g.gain;
                        const float d = g.delay + g.age * (1.0f - g.ratio);   // frames behind the write head: moves by (1 - ratio) per frame
                        sumL += win * g.balL * read(m_buf[0], d);
                        sumR += win * g.balR * read(m_buf[1], d);
                        g.age += 1.0f;
                        if(g.age >= g.len) g.active = false;
                    }
                    sumL *= m_norm; sumR *= m_norm;
                    m_lp[0] += m_a * (sumL - m_lp[0]); m_lp[1] += m_a * (sumR - m_lp[1]);
                    m_fb[0] = m_lp[0]; m_fb[1] = m_lp[1];
                    ++m_w;
                    const float oL = m_lp[0] * m_levelGain, oR = m_lp[1] * m_levelGain;
                    l[i] = std::fabs(oL) < 1e-25f ? 0.0f : oL;
                    r[i] = std::fabs(oR) < 1e-25f ? 0.0f : oR;
                    outPeak = std::max(outPeak, std::max(std::fabs(l[i]), std::fabs(r[i])));
                }
                if(!(outPeak <= 1e30f)) { reset(); std::fill(l, l + n, 0.0f); std::fill(r, r + n, 0.0f); return; }
                if(anyIn || outPeak > quietLevel) m_hot = 0; else m_hot = uint32_t(std::min<uint64_t>(uint64_t(m_hot) + n, 0xffffffffu));
                if(m_hot >= m_hotLimit)
                {   // the buffer holds nothing audible any more: clear it once so the next sound starts from rest
                    if(!m_asleep) { std::fill(m_buf[0].begin(), m_buf[0].end(), 0.0f); std::fill(m_buf[1].begin(), m_buf[1].end(), 0.0f); for(auto& g : m_grains) g.active = false; m_lp[0] = m_lp[1] = m_fb[0] = m_fb[1] = 0.0f; m_asleep = true; }
                }
                else m_asleep = false;
            }
            [[nodiscard]] bool tailActive() const override { return m_hot < m_hotLimit; }
            [[nodiscard]] bool pending() const override { return tailActive(); }   // grains read up to 2.5 s back: bounded by the buffer length (m_hotLimit)

            [[nodiscard]] size_t memoryBytes() const { return (m_buf[0].size() + m_buf[1].size()) * sizeof(float); }
            [[nodiscard]] float feedbackGain() const { return m_fbGain; }

        private:
            struct Grain { bool active = false; float age = 0, len = 1, invLen = 1, delay = 0, ratio = 1, gain = 1, balL = 1, balR = 1; };

            static float shape(const float p)
            {
                const float t = p < 0.5f ? 2.0f * p : 2.0f * (1.0f - p);
                return t * t * (3.0f - 2.0f * t);
            }
            // x / (1 + 3|x|): unity slope at rest, bounded by 1/3; the one nonlinearity (level dependence) of the kind
            static float saturate(const float x) { return x / (1.0f + 3.0f * std::fabs(x)); }
            float rnd() { m_rng ^= m_rng << 13; m_rng ^= m_rng >> 17; m_rng ^= m_rng << 5; return float(m_rng >> 8) * (1.0f / 16777216.0f); }
            float read(const std::vector<float>& b, const float d) const
            {
                const size_t k = size_t(d);
                const float f = d - float(k);
                const float x = b[(m_w - k) & m_mask], y = b[(m_w - k - 1) & m_mask];
                return x + (y - x) * f;
            }
            double nextInterval() { return std::max(1.0, double(m_densityFrames) * (0.7 + 0.6 * double(rnd()))); }

            void design()
            {
                if(!(m_rate > 0)) return;
                m_lenFrames = float(double(m_size) * 0.001 * m_rate);
                m_densityFrames = float(double(m_density) * 0.001 * m_rate);
                const double overlap = 0.5 * double(m_size) / double(m_density);
                m_norm = float(1.0 / std::max(1.0, overlap));
                const double meanDelay = minDelaySeconds + 0.5 * double(m_spread) * 0.001;
                m_fbGain = float(std::min(double(m_feedback) * 0.01 * 0.92, std::pow(10.0, -4.5 * meanDelay / tailSeconds)));
                const double fc = std::min(double(m_tone), 0.45 * m_rate);
                m_a = float(1.0 - std::exp(-2.0 * 3.14159265358979323846 * fc / m_rate));
                m_levelGain = m_level * 0.01f;
            }
            void spawn()
            {
                Grain* g = nullptr;
                for(auto& c : m_grains) if(!c.active) { g = &c; break; }
                if(!g) return;
                const double cents = double(m_pitch) * 100.0 + double(m_scatter) * (2.0 * double(rnd()) - 1.0);
                const float ratio = float(std::exp2(cents / 1200.0));
                const float len = std::max(8.0f, m_lenFrames);
                // the read delay at the start: 10 ms .. 10 ms + Spread, far enough that a shifted-up grain never catches the write head and a shifted-down one stays inside the buffer
                float delay = float(minDelaySeconds * m_rate + double(rnd()) * double(m_spread) * 0.001 * m_rate);
                const float drift = len * (ratio - 1.0f);   // frames the head gains on the write position over the grain (negative when shifted down)
                if(drift > 0.0f) delay = std::max(delay, drift + 4.0f);
                else if(delay - drift + 4.0f > float(m_usable)) delay = std::max(4.0f, float(m_usable) - 4.0f + drift);
                g->active = true; g->age = 0.0f; g->len = len; g->invLen = 1.0f / len; g->delay = delay; g->ratio = ratio;
                g->gain = 1.0f;
                const float pan = 0.5f + (rnd() - 0.5f) * 0.7f;   // 0.15 .. 0.85
                g->balL = std::min(1.0f, 2.0f * (1.0f - pan)); g->balR = std::min(1.0f, 2.0f * pan);
            }

            double m_rate = 44100.0;
            std::vector<float> m_buf[2];
            size_t m_len = 0, m_mask = 0, m_usable = 0, m_w = 0;
            std::array<Grain, maxGrains> m_grains{};
            uint32_t m_rng = 0x2545F491u;
            double m_nextGrain = 0.0;
            float m_size = 80.0f, m_density = 40.0f, m_spread = 508.0f, m_pitch = 0.0f, m_scatter = 10.0f, m_feedback = 30.0f, m_tone = 7971.0f, m_level = 100.0f;
            float m_lenFrames = 3528.0f, m_densityFrames = 1764.0f, m_norm = 1.0f, m_fbGain = 0.0f, m_a = 0.5f, m_levelGain = 1.0f;
            float m_lp[2] = {0.0f, 0.0f}, m_fb[2] = {0.0f, 0.0f};
            uint32_t m_hot = 0, m_hotLimit = 1;
            bool m_asleep = true;
        };
    }
}
