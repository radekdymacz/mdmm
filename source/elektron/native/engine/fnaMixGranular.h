#pragma once
// Granular: a grain delay (insert kind 68, key "granular"). Our own code, first principles (Radek's brief 2026-11-05, rework 2026-11-06: "not really crazy enough"):
// from audio-rate grains tuned to a note (a pitched buzz or formant, pulsar style) to 2 s clouds and a time-stretched past. The idea only, no code or numbers of
// any product. No latency: every grain reads sound already in the buffer, so it sits on a track, a bus or a return.
//
//   in (+ feedback) -> circular buffer of 2^n frames (10.9 .. 11.9 s; not written while frozen) -> up to 32 grains read Delay behind -> sum -> out (wet only; the
//   slot's Mix sets the dry).
//
//   * Delay 0 .. 2000 ms: every grain reads sound that old at its middle (to the frame: at Pitch 0 and Stretch 0 an impulse comes back exactly Delay later).
//   * Size 1 .. 500 ms: the grain length (Hann window, a 1024-point table, linear interpolation; 4-point cubic Hermite reads at the grain's pitch).
//   * Density 1 .. 1000 per second. Below 20 a cloud: random intervals of 0.5 .. 1.5 x the mean (no comb at the spawn rate). From 20 the grains come at a steady
//     rate snapped to the nearest semitone (A = 440 Hz), started on the exact fraction of a frame: the grain stream is a pitched buzz at that note, and Size and
//     Pitch shape its formant (pulsar synthesis): the grains of about 25 ms (one at 20 per second, 25 at 1000) read one and the same snippet, so the train is
//     periodic, then move on to the next. A grain longer than the pool allows at that rate is shortened (overlap <= 0.95 x 32).
//   * Pitch -24 .. +24 semitones for every grain.
//   * Stretch -100 .. +100 %: the read head's speed, 0 .. 2 x real time (-100 % = frozen: the buffer stops listening and the grains keep the past). Away from 0 the head
//     drifts against the write head and jumps back by a 3 s window when it has drifted that far: the past played slower or faster in 3 s pieces.
//   * Spray 0 .. 100 %: each grain starts up to 1 s x Spray^2 later at random and pans up to full left / right (Spray x 1.5); above 50 % a grain may also take
//     an octave or a fifth (+12, -12, +7, -5; the chance grows to 100 % at the top).
//   * Reverse 0 .. 100 %: the chance a grain plays backwards.
//   * Feedback 0 .. 100 %: 0.9 x the knob of the grain sum goes back into the buffer, divided by max(1, the sum of the grain amplitudes at that sample), so a fed-back
//     sample is never louder than 0.9 x the loudest one it was read from: every pass loses at least 0.9 dB and a tail always ends. The grains read their own output,
//     so with Pitch the repeats climb or fall (a cascade).
//   * Level: the grains are scaled by 1 / sqrt(0.375 x max(1.5, overlap)), overlap = min(Density x Size, 32), so a dense cloud keeps the input's power.
//   * Every read is at least 68 frames behind the write head (the 64-frame internal chunk + 4 for the interpolator), so a chunk reads only sound written before it;
//     the result does not depend on how the host splits its blocks. Spawns are sample accurate (and to the fraction of a frame at a steady rate).
//   * Cost: per active grain and frame one cubic stereo read and one window lookup. Memory: the buffer, 2 x 2^19 floats = 4 MiB at 44.1 / 48 kHz (2^20, 8 MiB, at
//     88.2 / 96 kHz). process() allocates nothing, takes no lock, no libm per sample (exp2 / sqrt once per grain). Fixed-seed xorshift: two runs are equal.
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
        inline constexpr uint16_t kindInsertGranular = 68;

        enum GranularParam : uint16_t { gnDelay, gnSize, gnDensity, gnPitch, gnStretch, gnSpray, gnReverse, gnFeedback, gnCount };   // eight knobs (MixGraph shadow)

        inline constexpr std::array<ParamSpec, gnCount> granularParams{{
            {gnDelay,    "gndelay",    0,    2000, 251.0f, 0.0f, ParamSpec::Lin},
            {gnSize,     "gnsize",     1,    500,  90.0f,  0.0f, ParamSpec::Log},
            {gnDensity,  "gndensity",  1,    1000, 14.0f,  0.0f, ParamSpec::Log},
            {gnPitch,    "gnpitch",    -24,  24,   0.0f,   0.0f, ParamSpec::Lin},
            {gnStretch,  "gnstretch",  -100, 100,  0.0f,   0.0f, ParamSpec::Lin},
            {gnSpray,    "gnspray",    0,    100,  25.0f,  0.0f, ParamSpec::Lin},
            {gnReverse,  "gnreverse",  0,    100,  30.0f,  0.0f, ParamSpec::Lin},
            {gnFeedback, "gnfeedback", 0,    100,  40.0f,  0.0f, ParamSpec::Lin},
        }};

        class GranularProcessor final : public MixProcessor
        {
        public:
            static constexpr int maxGrains = 32;
            static constexpr uint32_t chunk = 64;
            static constexpr uint32_t margin = chunk + 4;
            static constexpr uint32_t winSize = 1024;
            static constexpr double maxDelaySeconds = 2.0, stretchWindowSeconds = 3.0, maxSpraySeconds = 1.0, tunedFrom = 20.0, feedbackMax = 0.9;

            bool prepare(const double rate, const uint32_t) override
            {
                if(!(rate > 0)) return false;
                m_rate = rate;
                // farthest reach: 2 s of Delay + 3 s of Stretch window + 1 s of Spray + a reversed 500 ms grain at 4 x ((1 + 4) x 0.25 s) = 7.25 s, inside the ring
                uint32_t len = 1; while(double(len) < 9.0 * rate) len <<= 1;   // 10.9 .. 11.9 s
                m_len = len; m_mask = len - 1;
                m_buf[0].assign(len, 0.0f); m_buf[1].assign(len, 0.0f);
                m_win.resize(winSize + 2);
                for(uint32_t i = 0; i <= winSize + 1; ++i) m_win[i] = i > winSize ? 0.0f : float(0.5 - 0.5 * std::cos(2.0 * 3.14159265358979323846 * double(i) / double(winSize)));
                for(auto* v : {&m_wetL, &m_wetR, &m_wsum}) v->assign(chunk, 0.0f);
                m_window = stretchWindowSeconds * rate;
                reset();
                return true;
            }
            void reset() override
            {
                std::fill(m_buf[0].begin(), m_buf[0].end(), 0.0f); std::fill(m_buf[1].begin(), m_buf[1].end(), 0.0f);
                for(auto& g : m_grains) g = Grain{};
                m_w = 0; m_next = 1.0; m_drift = 0.0; m_holdLeft = 0; m_holdCentre = 0.0; m_rng = 0x6A41C0DEu; m_clock = 0x3C6EF372u; m_active = 0; m_peakActive = 0; m_skipped = 0;
                m_sinceWrite = m_len; m_sinceOut = 1u << 30;
            }
            void setParam(const uint16_t id, const float value) override
            {
                if(!std::isfinite(value)) return;
                switch(id)
                {
                    case gnDelay:    m_delayMs = std::clamp(value, 0.0f, 2000.0f); break;
                    case gnSize:     m_sizeMs = std::clamp(value, 1.0f, 500.0f); break;
                    case gnDensity:  m_density = std::clamp(value, 1.0f, 1000.0f); break;
                    case gnPitch:    m_pitch = std::clamp(value, -24.0f, 24.0f); break;
                    case gnStretch:  m_speed = 1.0 + double(std::clamp(value, -100.0f, 100.0f)) * 0.01; break;
                    case gnSpray:    m_spray = std::clamp(value, 0.0f, 100.0f) * 0.01f; break;
                    case gnReverse:  m_reverse = std::clamp(value, 0.0f, 100.0f) * 0.01f; break;
                    case gnFeedback: m_feedback = std::clamp(value, 0.0f, 100.0f) * 0.01f; break;
                    default: return;
                }
                m_dirty = true;
            }
            void process(float* l, float* r, uint32_t n) override
            {
                if(m_dirty) controls();
                while(n)
                {
                    const uint32_t c = std::min(n, chunk);
                    block(l, r, c);
                    l += c; r += c; n -= c;
                }
            }
            // The buffer can still hand back sound while it holds any written since the last loud one (bounded by its length; a frozen buffer holds it on purpose).
            [[nodiscard]] bool tailActive() const override { return m_sinceWrite < m_len || m_sinceOut < m_len; }   // grains over a silent buffer are silence
            [[nodiscard]] bool pending() const override { return m_sinceWrite < m_len; }
            [[nodiscard]] bool stereo() const override { return m_spray > 0.0f; }   // random pans
            [[nodiscard]] int activeGrains() const { return m_active; }
            [[nodiscard]] int peakGrains() const { return m_peakActive; }
            [[nodiscard]] uint32_t skippedGrains() const { return m_skipped; }
            [[nodiscard]] double grainRate() const { return m_rateHz; }   // the spawn rate after the semitone snap

        private:
            struct Grain
            {
                bool on = false;
                uint32_t left = 0;             // frames still to play
                double pos = 0.0, inc = 1.0;   // read position (frames, absolute in the ring) and its step
                float wpos = 0.0f, winStep = 0.0f, gl = 0.0f, gr = 0.0f;
            };

            static uint32_t next(uint32_t& s) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
            float u01() { return float(next(m_rng) >> 8) * (1.0f / 16777216.0f); }
            float clockU01() { return float(next(m_clock) >> 8) * (1.0f / 16777216.0f); }   // the spawn intervals have their own generator

            // Per knob change (exp2 / log2 / sqrt here, never per sample).
            void controls()
            {
                m_dirty = false;
                m_rateHz = double(m_density);
                m_tuned = m_rateHz >= tunedFrom;
                if(m_tuned) m_rateHz = 440.0 * std::exp2(std::round(12.0 * std::log2(m_rateHz / 440.0)) / 12.0);
                m_period = m_rate / m_rateHz;
                m_sizeFrames = std::max(8.0, std::min(std::floor(double(m_sizeMs) * 0.001 * m_rate), std::floor(0.95 * double(maxGrains) * m_period)));
                m_delayFrames = std::floor(double(m_delayMs) * 0.001 * m_rate + 0.5);
                const double overlap = std::min(m_sizeFrames / m_period, double(maxGrains));
                m_gain = float(1.0 / std::sqrt(0.375 * std::max(1.5, overlap)));
                m_frozen = m_speed <= 0.0;
                m_holdCount = std::max<uint32_t>(1u, uint32_t(std::lround(0.025 * m_rateHz)));
                m_holdLeft = 0;
                if(m_speed == 1.0) m_drift = 0.0;
            }

            int jitterInterval()
            {
                static constexpr int set[4] = {12, -12, 7, -5};
                const float chance = std::max(0.0f, 2.0f * m_spray - 1.0f);
                const float a = u01(), b = u01();
                return a < chance ? set[std::min(3, int(b * 4.0f))] : 0;
            }

            // a grain whose ideal start was `ago` (0 .. 1) frames before frame `at` of this chunk
            void spawn(const uint32_t at, const double ago)
            {
                Grain* g = nullptr;
                for(auto& v : m_grains) if(!v.on) { g = &v; break; }
                const float rpan = u01(), rjit = u01(), rrev = u01();
                const int iv = jitterInterval();
                if(!g) { ++m_skipped; return; }
                const double S = m_sizeFrames;
                const double ratio = std::exp2(std::clamp(double(m_pitch) + double(iv), -36.0, 24.0) / 12.0);
                const bool back = rrev < m_reverse;
                const double jitter = std::floor(double(m_spray) * double(m_spray) * maxSpraySeconds * m_rate * double(rjit));
                // the age of the sound at the grain's middle; at least the margin at every frame of the grain, never past the ring
                const double need = double(margin) + (back ? 1.0 + ratio : std::fabs(1.0 - ratio)) * S * 0.5, most = double(m_len) - double(margin) - (1.0 + ratio) * S * 0.5 - 8.0;
                const double head = double(m_w) + (m_frozen ? 0.0 : double(at) - ago);   // the write head at the grain's ideal start
                // the sound the grain's middle reads (absolute ring position): Delay (+ the Stretch drift and the Spray) before the head at that moment. At a steady
                // rate the grains of about 25 ms keep one middle, so they repeat one snippet: a periodic train, a buzz at the rate's note (its formant is the snippet).
                double centre = head + S * 0.5 - std::clamp(m_delayFrames + std::floor(m_drift) + (m_tuned && m_holdLeft != 0 ? 0.0 : jitter), need, most);
                if(m_tuned)
                {
                    const double heldAge = head + S * 0.5 - m_holdCentre;
                    if(m_holdLeft == 0 || heldAge < need || heldAge > most) m_holdLeft = m_holdCount; else centre = m_holdCentre;
                    m_holdCentre = centre;
                    --m_holdLeft;
                }
                const double inc = back ? -ratio : ratio;
                double p = centre - inc * S * 0.5 + inc * ago;   // forward: from S/2 x r before the middle; reversed: from S/2 x r after it
                p -= double(m_len) * std::floor(p / double(m_len));
                g->on = true; g->pos = p; g->inc = inc;
                g->winStep = float(double(winSize) / S);
                g->wpos = float(ago) * g->winStep;
                g->left = uint32_t(std::ceil((double(winSize) - double(g->wpos)) / double(g->winStep)));
                if(g->left == 0) { g->on = false; return; }
                const float pan = std::min(1.0f, m_spray * 1.5f) * (2.0f * rpan - 1.0f);
                g->gl = m_gain * float(std::sqrt(0.5 * (1.0 - pan))) * 1.41421356f;
                g->gr = m_gain * float(std::sqrt(0.5 * (1.0 + pan))) * 1.41421356f;
                if(pan == 0.0f) { g->gl = m_gain; g->gr = m_gain; }
                ++m_active; m_peakActive = std::max(m_peakActive, m_active);
            }

            // The grains from frame a to b of this chunk, in pool order (the order of the sum does not depend on the host's blocks).
            void render(const uint32_t a, const uint32_t b)
            {
                const float* bl = m_buf[0].data(); const float* br = m_buf[1].data();
                const uint32_t mask = m_mask;
                const double lenD = double(m_len);
                for(auto& g : m_grains)
                {
                    if(!g.on) continue;
                    const uint32_t end = std::min(b, a + g.left);
                    for(uint32_t f = a; f < end; ++f)
                    {
                        const float wp = std::min(g.wpos, float(winSize));
                        const uint32_t wi = uint32_t(wp);
                        const float w = m_win[wi] + (m_win[wi + 1] - m_win[wi]) * (wp - float(wi));
                        const double p = g.pos;
                        const int64_t ip = int64_t(p);
                        const float fr = float(p - double(ip));
                        const uint32_t i1 = uint32_t(ip) & mask, i0 = (i1 - 1) & mask, i2 = (i1 + 1) & mask, i3 = (i1 + 2) & mask;
                        const auto herm = [fr](const float y0, const float y1, const float y2, const float y3)
                        {
                            const float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
                            return ((c3 * fr + c2) * fr + c1) * fr + y1;
                        };
                        const float sl = herm(bl[i0], bl[i1], bl[i2], bl[i3]), sr = herm(br[i0], br[i1], br[i2], br[i3]);
                        m_wetL[f] += sl * w * g.gl; m_wetR[f] += sr * w * g.gr;
                        m_wsum[f] += w * std::max(g.gl, g.gr);
                        g.wpos += g.winStep;
                        double np = p + g.inc;
                        if(np >= lenD) np -= lenD; else if(np < 0.0) np += lenD;
                        g.pos = np;
                    }
                    g.left -= end - a;
                    if(g.left == 0) { g.on = false; --m_active; }
                }
            }

            void block(float* l, float* r, const uint32_t n)
            {
                std::fill(m_wetL.begin(), m_wetL.begin() + n, 0.0f); std::fill(m_wetR.begin(), m_wetR.begin() + n, 0.0f); std::fill(m_wsum.begin(), m_wsum.begin() + n, 0.0f);
                // the spawns of this chunk, sample accurate: the grains are rendered up to each spawn, so a grain that ended frees its voice on its exact frame
                uint32_t done = 0;
                for(uint32_t f = 0; f < n; ++f)
                {
                    // the read head's drift against the write head (Stretch), wrapped into the 3 s window
                    if(!m_frozen && m_speed != 1.0)
                    {
                        m_drift += 1.0 - m_speed;
                        if(m_drift >= m_window) m_drift -= m_window; else if(m_drift < 0.0) m_drift += m_window;
                    }
                    m_next -= 1.0;
                    if(m_next > 0.0) continue;
                    render(done, f); done = f;
                    spawn(f, -m_next);
                    m_next += m_tuned ? m_period : m_period * (0.5 + double(clockU01()));
                }
                render(done, n);
                // write the chunk (input + bounded feedback) unless frozen; the grains of this chunk read only frames written before it
                const float fb = float(feedbackMax) * m_feedback;
                float inPeak = 0.0f, outPeak = 0.0f;
                for(uint32_t f = 0; f < n; ++f)
                {
                    const float wl = m_wetL[f], wr = m_wetR[f];
                    outPeak = std::max(outPeak, std::max(std::fabs(wl), std::fabs(wr)));
                    if(!m_frozen)
                    {
                        const float k = fb / std::max(1.0f, m_wsum[f]);
                        float xl = l[f] + k * wl, xr = r[f] + k * wr;
                        if(std::fabs(xl) < 1e-20f) xl = 0.0f;
                        if(std::fabs(xr) < 1e-20f) xr = 0.0f;
                        inPeak = std::max(inPeak, std::max(std::fabs(xl), std::fabs(xr)));
                        m_buf[0][m_w] = xl; m_buf[1][m_w] = xr;
                        m_w = (m_w + 1) & m_mask;
                    }
                    l[f] = wl; r[f] = wr;
                }
                if(!m_frozen) { if(inPeak > restFloorMix) m_sinceWrite = 0; else if(m_sinceWrite < m_len) m_sinceWrite = std::min(m_len, m_sinceWrite + n); }
                if(outPeak > restFloorMix) m_sinceOut = 0; else if(m_sinceOut < (1u << 30)) m_sinceOut += n;
            }

            double m_rate = 44100.0, m_next = 1.0, m_drift = 0.0, m_window = 1.0, m_speed = 1.0;
            double m_rateHz = 14.0, m_period = 3150.0, m_sizeFrames = 3969.0, m_delayFrames = 11025.0, m_holdCentre = 0.0;
            uint32_t m_holdCount = 1, m_holdLeft = 0, m_len = 1, m_mask = 0, m_w = 0, m_rng = 1, m_clock = 1, m_skipped = 0, m_sinceWrite = 0, m_sinceOut = 0;
            int m_active = 0, m_peakActive = 0;
            float m_delayMs = 251.0f, m_sizeMs = 90.0f, m_density = 14.0f, m_pitch = 0.0f, m_spray = 0.25f, m_reverse = 0.3f, m_feedback = 0.4f, m_gain = 1.0f;
            bool m_frozen = false, m_tuned = false, m_dirty = true;
            std::array<Grain, maxGrains> m_grains{};
            std::vector<float> m_buf[2], m_win, m_wetL, m_wetR, m_wsum;
        };
    }
}
