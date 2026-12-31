#pragma once
// Steel: a plate reverb return (id 74, key "steel"). Our own code, first principles: what makes a large studio plate sound as it does, built from a feedback network.
//   - It is dense at once. A plate has no walls and no early reflections: eight allpasses spread the input within a few milliseconds before it reaches the network.
//   - High notes travel faster in steel than low ones, so each hit has a short falling chirp in front ("boing", softened): a chain of stretched first-order allpasses.
//   - Sixteen delay lines of 11 to 61 ms (no common divisors) feed each other through a Hadamard matrix, which loses nothing by itself; every line has two shelves of its own that
//     make the time exact at each end: lows ring as long as DECAY says, 1 kHz 0.85 of it, 8 kHz between 0.16 and 0.55 of it with TONE.
//   - Slow drifts of four samples on half of the lines, each with its own random walk, so no mode of the network stands still and long tails don't ring metallically.
//   - Two pickups: left and right hear the lines with different signs, so the return is wide and falls together to mono without a hole.
// Knobs: Decay 0.4 .. 12 s, Tone, Predelay 0 .. 120 ms. Mono in (left + right), stereo out, always fully wet. Constant loudness: the output is scaled by the decay.
// The tail always ends: each line's loop gain is below 1 at every frequency. Asleep (a cheap silence) once input and tail are below the rest floor. process() allocates nothing.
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
        inline constexpr uint16_t kindSteel = 74;
        enum SteelParam : uint16_t { slDecay, slTone, slPredelay, slCount };
        inline constexpr std::array<ParamSpec, slCount> steelParams{{
            {slDecay,    "decay",    0.4f, 12,  3.2f, 0.0f, ParamSpec::Log},
            {slTone,     "tone",     0,    100, 60,   0.0f, ParamSpec::Lin},
            {slPredelay, "predelay", 0,    120, 8,    0.0f, ParamSpec::Lin},
        }};

        class Steel final : public MixProcessor
        {
        public:
            static constexpr int lines = 16, spreads = 8, bends = 16;

            bool prepare(const double rate, const uint32_t) override
            {
                if(!(rate > 0)) return false;
                m_rate = rate;
                const double sc = rate / 44100.0;
                // primes at 44.1 kHz: 11 .. 61 ms
                static constexpr int len[lines] = {487, 569, 653, 739, 827, 919, 1019, 1123, 1237, 1361, 1493, 1637, 1801, 1987, 2239, 2683};
                static constexpr int spread[spreads] = {37, 59, 89, 127, 173, 229, 293, 367};
                for(int i = 0; i < lines; ++i)
                {
                    m_len[i] = float(len[i] * sc);
                }
                m_size = 1; while(m_size < size_t(m_len[lines - 1]) + 16) m_size <<= 1;
                m_mask = uint32_t(m_size - 1);
                m_stride = m_size + 80;   // not a power of two, or the sixteen writes of a sample fall onto one another in the cache
                m_buf.assign(m_stride * lines, 0.0f);
                for(int i = 0; i < spreads; ++i) m_spread[i].buf.assign(size_t(std::max(3.0, std::round(spread[i] * sc))), 0.0f);
                for(int i = 0; i < bends; ++i) m_bend[i].buf.assign(size_t(std::max(2.0, std::round(2 * sc))), 0.0f);
                size_t n = 1; while(n < size_t(0.125 * rate) + 4) n <<= 1;
                m_pre.assign(n, 0.0f);
                for(size_t i = 0; i < slCount; ++i) m_p[i] = steelParams[i].def;
                design();
                reset();
                return true;
            }
            void reset() override
            {
                std::fill(m_buf.begin(), m_buf.end(), 0.0f);
                m_low.fill(0.0f); m_high.fill(0.0f); m_step.fill(0.0f); m_tap = m_to = m_len;
                for(auto& a : m_spread) { std::fill(a.buf.begin(), a.buf.end(), 0.0f); a.at = 0; }
                for(auto& a : m_bend) { std::fill(a.buf.begin(), a.buf.end(), 0.0f); a.at = 0; }
                std::fill(m_pre.begin(), m_pre.end(), 0.0f);
                m_at = 0; m_rng = 0x51EE1u; m_cut = 0; m_quiet = 1 << 30; m_block = 0;
            }
            void setParam(const uint16_t id, const float value) override
            {
                if(id >= slCount || !std::isfinite(value)) return;
                m_p[id] = std::clamp(value, steelParams[id].min, steelParams[id].max);
                design();
            }
            void process(float* l, float* r, const uint32_t n) override
            {
                float in = 0;
                for(uint32_t i = 0; i < n; ++i) in = std::max(in, std::max(std::fabs(l[i]), std::fabs(r[i])));
                const bool heard = in > restFloorMix;
                if(!heard && m_quiet > int64_t(m_rate * 0.25)) { std::fill(l, l + n, 0.0f); std::fill(r, r + n, 0.0f); if(m_live) { reset(); m_live = false; } return; }
                m_live = true;
                float out = 0;
                for(uint32_t i = 0; i < n; ++i)
                {
                    if(m_block-- <= 0) { m_block = 31; wander(); }
                    const size_t pm = m_pre.size() - 1;
                    m_pre[m_at & pm] = 0.5f * (l[i] + r[i]);
                    float x = m_pre[(size_t(m_at) + m_pre.size() - m_preLen) & pm];
                    m_cut += (x - m_cut) * m_cutK; x -= m_cut;                        // the drive coil gives no deep bass
                    for(auto& a : m_spread) x = a.run(x, 0.62f);
                    for(auto& a : m_bend) x = a.run(x, -0.58f);
                    float y[lines], v[lines], w[lines];
                    for(int k = 0; k < lines; ++k)
                    {
                        const float at = m_tap[k] += m_step[k];
                        const auto whole = uint32_t(at); const float f = at - float(whole);
                        const float* const row = m_buf.data() + size_t(k) * m_stride;
                        const float p = row[(m_at - whole) & m_mask], q = row[(m_at - whole - 1) & m_mask];
                        y[k] = p + (q - p) * f;
                    }
                    // full at the lows, less above 250 Hz, less again above 5 kHz
                    for(int k = 0; k < lines; ++k) m_low[k] += (y[k] - m_low[k]) * m_lowK;
                    for(int k = 0; k < lines; ++k) m_high[k] += (y[k] - m_high[k]) * m_highK;
                    for(int k = 0; k < lines; ++k) v[k] = m_gLow[k] * m_low[k] + m_gMid[k] * m_high[k] + m_gHigh[k] * y[k];
                    // the two pickups
                    float a = 0, b = 0;
                    for(int k = 0; k < lines; k += 4) { a += v[k] - v[k + 1] + v[k + 2] - v[k + 3]; b += v[k] + v[k + 1] - v[k + 2] - v[k + 3]; }
                    // Hadamard, 16 x 16, scaled to lose nothing
                    for(int k = 0; k < 8; ++k) { w[k] = v[2 * k] + v[2 * k + 1]; w[k + 8] = v[2 * k] - v[2 * k + 1]; }
                    for(int k = 0; k < 8; ++k) { v[k] = w[2 * k] + w[2 * k + 1]; v[k + 8] = w[2 * k] - w[2 * k + 1]; }
                    for(int k = 0; k < 8; ++k) { w[k] = v[2 * k] + v[2 * k + 1]; w[k + 8] = v[2 * k] - v[2 * k + 1]; }
                    for(int k = 0; k < 8; ++k) { v[k] = w[2 * k] + w[2 * k + 1]; v[k + 8] = w[2 * k] - w[2 * k + 1]; }
                    const uint32_t here = m_at & m_mask;
                    for(int k = 0; k < lines; ++k) m_buf[size_t(k) * m_stride + here] = v[k] * 0.25f + ((k * 7 & 5) == 1 ? -x : x);
                    ++m_at;
                    l[i] = a * m_level; r[i] = b * m_level;
                    out = std::max(out, std::max(std::fabs(l[i]), std::fabs(r[i])));
                }
                if(heard || out > restFloorMix) m_quiet = 0; else m_quiet += n;
                if(std::fabs(m_cut) < 1e-20f) m_cut = 0;
                for(int k = 0; k < lines; ++k) { if(std::fabs(m_low[k]) < 1e-20f) m_low[k] = 0; if(std::fabs(m_high[k]) < 1e-20f) m_high[k] = 0; }
            }
            bool tailActive() const override { return m_live; }
            bool pending() const override { return m_live; }
            bool stereo() const override { return true; }

        private:
            struct Allpass
            {
                std::vector<float> buf; size_t at = 0;
                float run(const float x, const float g)
                {
                    const float d = buf[at], w = x + g * d;
                    buf[at] = std::fabs(w) < 1e-20f ? 0.0f : w; if(++at == buf.size()) at = 0;
                    return d - g * w;
                }
            };
            void design()
            {
                const double decay = m_p[slDecay], tone = m_p[slTone] * 0.01;
                const auto gain = [&](const double samples, const double seconds) { return float(std::pow(10.0, -3.0 * samples / (seconds * m_rate))); };
                for(int k = 0; k < lines; ++k)
                {
                    // the shelves as shares of the low-passed signals: lows, lows and mids, all
                    const float low = gain(m_len[k], decay), mid = gain(m_len[k], decay * 0.85), high = gain(m_len[k], decay * (0.10 + 0.32 * tone));
                    m_gLow[k] = low - mid; m_gMid[k] = mid - high; m_gHigh[k] = high;
                }
                const auto pole = [&](const double hz) { return float(1.0 - std::exp(-2.0 * 3.14159265358979 * hz / m_rate)); };
                m_lowK = pole(250); m_highK = pole(2600 + 3800 * tone); m_cutK = pole(70);
                m_preLen = size_t(std::lround(m_p[slPredelay] * 0.001 * m_rate));
                m_level = float(0.17 / std::sqrt(decay));
            }
            void wander()
            {
                for(int k = 0; k < lines; k += 2)
                {
                    const int i = k + (k >> 1 & 1);
                    if(std::fabs(m_to[i] - m_tap[i]) < 0.05f) { m_rng ^= m_rng << 13; m_rng ^= m_rng >> 17; m_rng ^= m_rng << 5; m_to[i] = m_len[i] + float(int32_t(m_rng)) * (4.0f * float(m_rate / 44100.0) / 2147483648.0f); }
                    // 5 to 19 samples a second: under a cent
                    m_step[i] = (m_to[i] > m_tap[i] ? 1.0f : -1.0f) * (5.0f + float(k)) / 44100.0f;
                }
            }

            double m_rate = 44100.0;
            std::array<float, slCount> m_p{};
            std::vector<float> m_buf;   // the lines, one behind the other
            size_t m_size = 0, m_stride = 0;
            uint32_t m_mask = 0;
            std::array<float, lines> m_len{}, m_tap{}, m_to{}, m_step{}, m_low{}, m_high{}, m_gLow{}, m_gMid{}, m_gHigh{};
            std::array<Allpass, spreads> m_spread{};
            std::array<Allpass, bends> m_bend{};
            std::vector<float> m_pre;
            size_t m_preLen = 0;
            uint32_t m_at = 0, m_rng = 1;
            int m_block = 0;
            float m_lowK = 0, m_highK = 0, m_cutK = 0, m_cut = 0, m_level = 1;
            int64_t m_quiet = 1 << 30;
            bool m_live = false;
        };
    }
}
