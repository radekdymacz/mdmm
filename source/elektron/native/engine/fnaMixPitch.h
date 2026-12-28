#pragma once
// Pitch: a low-latency pitch shifter, an insert kind (id 47, key "ins-pitch") for buses and tracks. Our own code. The algorithm is the public textbook
// dual-delay (delay-line sweep) shifter: nothing copied, nothing external (docs/PROVENANCE.md "Pitch, Grain Delay, Repeat, Shimmer").
//   * Two read heads on a short circular buffer sweep their delay at (1 - ratio) frames per frame over a window of `Grain` ms and are crossfaded 180 degrees apart
//     with a raised window that sums to exactly one (S(t) + S(1 - t) = 1, S the smoothstep). ratio = 2^(Pitch / 12 + Fine / 1200). Linear interpolation, no formant
//     handling. The delay of a head runs 2 .. 2 + window frames, so the sound is late by half a window: latency() says so and the slot delays the dry Mix to match.
//   * Pitch 0 / Fine 0 / Tone off is neutral: the slot skips it bit for bit. Gain staging: linear, so it is not wrapped in LevelAligned.
//   * Tone is a one-pole low pass after the shifter (1 .. 20 kHz, 20 kHz = off).
//   * Pitch and Grain glide once per block (12 ms), so a move never clicks. process() has no libm, no allocation, no lock. Memory: one circular buffer per channel,
//     the next power of two above 100 ms + 16 frames (8,192 floats at 44.1 / 48 kHz = 32 KiB, 16,384 at 96 kHz = 64 KiB), 64 KiB for the pair at 44.1 / 48 kHz.
// PitchCore is one mono channel and is shared with the Shimmer return, which shifts the tail inside its feedback (fnaMixShimmer.h).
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
        inline constexpr uint16_t kindInsertPitch = 47;

        enum PitchParam : uint16_t { pitchSemi = 0, pitchFine = 1, pitchGrain = 2, pitchTone = 3 };

        inline constexpr uint32_t pitchMaxLatency = 4800;   // half of the longest window (100 ms) at 96 kHz

        inline constexpr std::array<ParamSpec, 4> pitchParams{{
            {pitchSemi,  "pitch", -24,   24,    0,     12.0f, ParamSpec::Lin},
            {pitchFine,  "fine",  -100,  100,   0,     12.0f, ParamSpec::Lin},
            {pitchGrain, "grain", 20,    100,   40,    12.0f, ParamSpec::Log},
            {pitchTone,  "tone",  1000,  20000, 20000, 12.0f, ParamSpec::Log},
        }};

        // One mono shifter channel.
        class PitchCore
        {
        public:
            static constexpr double maxWindowSeconds = 0.1;

            void prepare(const double rate)
            {
                const size_t need = size_t(std::ceil(rate * maxWindowSeconds)) + 16;
                size_t len = 64;
                while(len < need) len <<= 1;
                m_buf.assign(len, 0.0f);
                m_mask = len - 1;
                m_len = len;
                m_dec = rate > 60000.0 ? 8 : 4;
                m_seg = int(0.009 * rate) / m_dec * m_dec;
                m_maxOff = int(0.02 * rate);
                clear();
            }
            void clear() { std::fill(m_buf.begin(), m_buf.end(), 0.0f); m_w = 0; m_phase = 0.0; m_off[0] = m_off[1] = 0.0f; }
            [[nodiscard]] size_t length() const { return m_len; }
            [[nodiscard]] size_t bytes() const { return m_len * sizeof(float); }
            [[nodiscard]] double maxWindowFrames() const { return double(m_len - 16); }

            // window: frames of one sweep (<= maxWindowFrames); dph: phase step per frame = (1 - ratio) / window.
            // Head a reads at 2 + off[0] + pa * window, head b at 2 + off[1] + pb * window. Each head's own `off` is re-chosen each time it wraps (its weight is 0
            // then) so that it hears the same waveform as the other head: see align().
            float tick(float x, const float window, const double dph)
            {
                if(!(std::fabs(x) <= 1e30f)) x = 0.0f;
                m_buf[m_w & m_mask] = x;
                float pa = float(m_phase), pb = pa + 0.5f;
                if(pb >= 1.0f) pb -= 1.0f;
                const float y = shape(pa) * read(2.0f + m_off[0] + pa * window) + shape(pb) * read(2.0f + m_off[1] + pb * window);
                ++m_w;
                const double before = m_phase;
                m_phase += dph;
                bool wrapA = false;
                if(m_phase >= 1.0) { m_phase -= 1.0; wrapA = true; }
                else if(m_phase < 0.0) { m_phase += 1.0; wrapA = true; }
                const double bb = before + 0.5 - std::floor(before + 0.5), nb = m_phase + 0.5 - std::floor(m_phase + 0.5);
                const bool wrapB = std::fabs(nb - bb) > 0.5;
                if(wrapA) align(0, window);
                if(wrapB) align(1, window);
                return y;
            }

        private:
            // Why heads re-align. Two heads 180 degrees apart see the input a half window apart; at a hand-off the output phase moves from one to the other by that
            // delay difference, taken the short way round by the crossfade. Only a whole number of input cycles keeps the pitch exact: any fraction of a cycle f * (window / 2)
            // adds a constant frequency error (10 Hz at 440 Hz and a 40 ms window, +12 st). So when a head wraps, it moves its start delay (0 .. 20 ms, fractional) to
            // the lag at which the input best matches what the other head is reading (least squares over 9 ms, coarse on a decimated grid then refined, parabolic
            // to a fraction), preferring the smallest such lag. A periodic input then hands off a whole number of cycles; noise and drums get a waveform-aligned splice.
            void align(const int head, const float window)
            {
                const float pOther = float(head == 0 ? (m_phase + 0.5 >= 1.0 ? m_phase - 0.5 : m_phase + 0.5) : m_phase);
                const float pSelf = float(head == 0 ? m_phase : (m_phase + 0.5 >= 1.0 ? m_phase - 0.5 : m_phase + 0.5));
                const int dY = int(2.0f + m_off[1 - head] + pOther * window);
                const int baseX = int(2.0f + pSelf * window);
                const int lim = std::min(m_maxOff, int(m_len) - 8 - m_seg - baseX);
                if(lim < m_dec || dY + m_seg >= int(m_len) - 2) { m_off[head] = 0.0f; return; }
                auto ssd = [&](const int off, const int step)
                {
                    const int dX = baseX + off;
                    float e = 0.0f;
                    for(int j = 0; j < m_seg; j += step) { const float d = at(size_t(dY + j)) - at(size_t(dX + j)); e += d * d; }
                    return e;
                };
                int best = 0; float bestScore = 1e30f;
                for(int off = 0; off <= lim; off += m_dec)
                {
                    const float sc = ssd(off, m_dec) * (1.0f + 0.03f * float(off) / float(lim)) + 1e-12f * float(off);
                    if(sc < bestScore) { bestScore = sc; best = off; }
                }
                int fine = best; float fineScore = 1e30f;
                for(int off = std::max(0, best - m_dec); off <= std::min(lim, best + m_dec); ++off)
                {
                    const float sc = ssd(off, 1) * (1.0f + 0.03f * float(off) / float(lim)) + 1e-12f * float(off);
                    if(sc < fineScore) { fineScore = sc; fine = off; }
                }
                float frac = 0.0f;
                if(fine > 0 && fine < lim)
                {
                    const float s0 = ssd(fine - 1, 1), s1 = ssd(fine, 1), s2 = ssd(fine + 1, 1);
                    const float den = s0 - 2.0f * s1 + s2;
                    if(den > 1e-20f) frac = std::clamp(0.5f * (s0 - s2) / den, -0.5f, 0.5f);
                }
                m_off[head] = std::max(0.0f, float(fine) + frac);
            }
            float at(const size_t k) const { return m_buf[(m_w - k) & m_mask]; }
            // 0 at the ends of the sweep, 1 in the middle, S(t) with t the triangle of the phase; shape(p) + shape(p + 0.5) = 1
            static float shape(const float p)
            {
                const float t = p < 0.5f ? 2.0f * p : 2.0f * (1.0f - p);
                return t * t * (3.0f - 2.0f * t);
            }
            float read(const float d) const
            {
                const size_t k = size_t(d);
                const float f = d - float(k);
                const float a = m_buf[(m_w - k) & m_mask], b = m_buf[(m_w - k - 1) & m_mask];
                return a + (b - a) * f;
            }
            std::vector<float> m_buf;
            size_t m_mask = 0, m_len = 0, m_w = 0;
            double m_phase = 0.0;
            float m_off[2] = {0.0f, 0.0f};
            int m_dec = 4, m_seg = 396, m_maxOff = 882;
        };

        class PitchProcessor final : public MixProcessor
        {
        public:
            bool prepare(const double rate, const uint32_t) override
            {
                if(!(rate > 0)) return false;
                m_rate = rate;
                m_core[0].prepare(rate); m_core[1].prepare(rate);
                m_coef = glideCoefficient(m_rate, 32, 12.0);
                setTone(m_toneHz);
                m_window = windowFrames(m_grainMs);
                reset();
                return true;
            }
            void reset() override
            {
                m_core[0].clear(); m_core[1].clear();
                m_ratio = targetRatio(); m_window = windowFrames(m_grainMs);
                m_lp[0] = m_lp[1] = 0.0f;
                m_idle = 0; m_stale = false;
            }
            void setParam(const uint16_t id, const float value) override
            {
                if(!std::isfinite(value)) return;
                const bool was = neutral();
                switch(id)
                {
                    case pitchSemi:  m_semi = std::clamp(value, -24.0f, 24.0f); break;
                    case pitchFine:  m_fine = std::clamp(value, -100.0f, 100.0f); break;
                    case pitchGrain: m_grainMs = std::clamp(value, 20.0f, 100.0f); break;
                    case pitchTone:  m_toneHz = std::clamp(value, 1000.0f, 20000.0f); setTone(m_toneHz); break;
                    default: return;
                }
                if(was && !neutral()) m_stale = true;   // it slept: the buffers are stale, clear them at the first block
            }
            void process(float* l, float* r, const uint32_t n) override
            {
                if(neutral()) { m_idle = uint32_t(std::min<size_t>(size_t(m_idle) + n, 0x7fffffffu)); return; }
                if(m_stale) { m_core[0].clear(); m_core[1].clear(); m_lp[0] = m_lp[1] = 0.0f; m_ratio = targetRatio(); m_window = windowFrames(m_grainMs); m_stale = false; }
                bool silent = true;
                for(uint32_t i = 0; i < n; ++i) if(std::fabs(l[i]) > 1e-9f || std::fabs(r[i]) > 1e-9f) { silent = false; break; }
                m_idle = silent ? uint32_t(std::min<size_t>(size_t(m_idle) + n, 0x7fffffffu)) : 0u;
                // glide the ratio and the window once per block
                const double tr = targetRatio(), tw = windowFrames(m_grainMs);
                m_ratio += (tr - m_ratio) * m_coef; if(std::fabs(tr - m_ratio) < 1e-9) m_ratio = tr;
                m_window += (tw - m_window) * m_coef; if(std::fabs(tw - m_window) < 1e-3) m_window = tw;
                const float window = float(m_window);
                const double dph = (1.0 - m_ratio) / m_window;
                const bool lowpass = m_toneHz < 19999.5f;
                for(uint32_t i = 0; i < n; ++i)
                {
                    float a = m_core[0].tick(l[i], window, dph), b = m_core[1].tick(r[i], window, dph);
                    if(lowpass)
                    {
                        m_lp[0] += m_a * (a - m_lp[0]); m_lp[1] += m_a * (b - m_lp[1]);
                        a = m_lp[0]; b = m_lp[1];
                    }
                    l[i] = a; r[i] = b;
                }
                if(!(std::fabs(m_lp[0]) < 1e30f) || !(std::fabs(m_lp[1]) < 1e30f)) reset();
                flush();
            }
            [[nodiscard]] uint32_t latency() const override { return neutral() ? 0u : uint32_t(windowFrames(m_grainMs) * 0.5); }
            [[nodiscard]] bool tailActive() const override { return !neutral() && size_t(m_idle) < m_core[0].length(); }
            [[nodiscard]] bool neutral() const override { return m_semi == 0.0f && m_fine == 0.0f && m_toneHz >= 19999.5f; }

            [[nodiscard]] size_t memoryBytes() const { return m_core[0].bytes() + m_core[1].bytes(); }

        private:
            double targetRatio() const { return std::exp2(double(m_semi) / 12.0 + double(m_fine) / 1200.0); }
            double windowFrames(const float ms) const { return std::min(double(ms) * 0.001 * m_rate, m_core[0].maxWindowFrames()); }
            void setTone(const float hz)
            {
                const double fc = std::min(double(hz), 0.45 * m_rate);
                m_a = float(1.0 - std::exp(-2.0 * 3.14159265358979323846 * fc / m_rate));
            }
            void flush() { for(auto& s : m_lp) if(std::fabs(s) < 1e-25f) s = 0.0f; }

            PitchCore m_core[2];
            double m_rate = 44100.0, m_coef = 0.1, m_ratio = 1.0, m_window = 1764.0;
            float m_semi = 0.0f, m_fine = 0.0f, m_grainMs = 40.0f, m_toneHz = 20000.0f, m_a = 1.0f;
            float m_lp[2] = {0.0f, 0.0f};
            uint32_t m_idle = 0;
            bool m_stale = false;
        };
    }
}
