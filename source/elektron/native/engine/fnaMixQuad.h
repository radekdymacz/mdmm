#pragma once
// Quad: a reverb return with the grainy character of a late-80s 16-bit hardware unit (kind 46, key "quad"). Our own algorithm and our own code; no source, microcode,
// ROM or plug-in was read or copied (docs/PROVENANCE.md "Quad"; design and tuning record: docs/MIXER.md "Quad").
//
// Signal path (one mono send, stereo out), all inside the slot at the internal rate of 41,666.67 Hz:
//   host rate -> two-biquad low pass (15 kHz) -> 4-point Hermite resample down -> [ low cut -> predelay -> 6 series input allpasses (Diffusion)
//   -> early reflections (12 taps a side) + an 8-line feedback delay network with a Householder matrix, one allpass and a damping pole in every line, slow LFO taps on all eight ] -> Hermite resample up -> low pass.
//   Reverse mode replaces the network by a 32-tap multitap per side with rising gains over a window, cut off through four short allpasses.
// The grain: every delay write goes through one shared memory of 65,536 int16 words (preallocated in prepare) and is TRUNCATED (toward zero) to a word, as are the
//   products of the loop gains (the allpasses truncate once, at their write); a soft clip comes before the write. One float unit = wordsPerUnit words. The kind is level dependent: it is built behind
//   mix::insertAlignDb, so the words are filled like a line-level unit (a track hit at the internal level peaks near 1 / 3 of the range: 0.316 x 32,000 words). Truncation toward zero has no DC bias
//   and a dead zone of one word, so every tail ends in exact silence on its own; the RT60 cap (20 s) and loop gains below one end it anyway.
// Modes: Plate, Room, Chamber, Hall (feedback networks with their own line lengths, mutually prime) and Reverse. Changing Mode fades the wet out (15 ms), swaps the layout
//   (the memory is cleared) and fades back in; Size, Predelay and the window glide their delays (a short pitch bend, no step), so nothing clicks.
// Nothing allocates, locks or calls libm per sample in process(); control-rate work (every 32 internal samples) and design() on a parameter change do use exp / pow.
// Host rates below 41.7 kHz are not supported (the resampler treats them as 41.7 kHz).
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
        inline constexpr uint16_t kindQuad = 46;

        // Return parameter ids are one shared name table (decay 0 and size 4 as in Space, predelay 2 as in Plate); the knobs are percent except Mode (0..4).
        enum QuadParam : uint16_t { quadDecay = 0, quadMode = 1, quadPredelay = 2, quadDamp = 3, quadSize = 4, quadDiffusion = 5, quadMod = 6, quadLowCut = 7 };

        inline constexpr std::array<ParamSpec, 8> quadParams{{
            {quadDecay,     "decay",     0, 100, 56, 6.0f, ParamSpec::Lin},
            {quadMode,      "mode",      0, 4,   3,  0.0f, ParamSpec::Step},   // 0 Plate, 1 Room, 2 Chamber, 3 Hall, 4 Reverse
            {quadPredelay,  "predelay",  0, 100, 12, 6.0f, ParamSpec::Lin},    // 0..250 ms
            {quadDamp,      "damp",      0, 100, 45, 6.0f, ParamSpec::Lin},
            {quadSize,      "size",      0, 100, 50, 6.0f, ParamSpec::Lin},
            {quadDiffusion, "diffusion", 0, 100, 75, 6.0f, ParamSpec::Lin},
            {quadMod,       "mod",       0, 100, 55, 6.0f, ParamSpec::Lin},
            {quadLowCut,    "lowcut",    0, 100, 10, 6.0f, ParamSpec::Lin},
        }};

        class QuadReturn final : public MixProcessor
        {
        public:
            static constexpr double internalRate = 125000.0 / 3.0;      // 41,666.67 Hz
            static constexpr size_t memWords = 65536;                    // the one shared delay memory
            static constexpr int lines = 8, erTaps = 12, revTaps = 32;
                        using Word = int16_t;
            static constexpr float wordsPerUnit = 32000.0f;              // float 1.0 = 32,000 words (the soft clip knee is at 24,000, the limit at 31,949)
            static constexpr float wordLimit = 31949.0f;
            static constexpr int preCap = 10496;                         // 250 ms of predelay at the internal rate
            static constexpr int erCap = 4608, revCap = 25200;           // 600 ms of reverse window at the internal rate (+ slack)
            static constexpr int apCount = 6;
            static constexpr int apLen[apCount] = {113, 167, 241, 331, 457, 619};   // the input allpasses, primes
            static constexpr int rapLen[2][4] = {{179, 257, 353, 449}, {193, 271, 367, 463}}; // the Reverse output allpasses, per side
            static constexpr int lapLen[8] = {211, 263, 317, 389, 449, 521, 593, 659};         // one allpass inside each network line (density), primes
            static constexpr uint32_t quietLimit = 32768;               // internal samples of silence in and out before the memory is cleared and the slot sleeps

            struct ModeCfg { float minLen, maxLen, erTime, erGain, apLow; };
            static constexpr ModeCfg modes[4] = {
                {500.0f,  2000.0f, 0.0f,  0.0f, 0.45f},   // Plate: dense short network, no early reflections, higher diffusion floor
                {1000.0f, 3200.0f, 0.55f, 1.0f, 0.0f},    // Room
                {1300.0f, 4200.0f, 0.85f, 0.8f, 0.0f},    // Chamber
                {1700.0f, 5600.0f, 1.25f, 0.6f, 0.0f},    // Hall
            };
            static constexpr float erMsL[erTaps] = {3.1f, 5.9f, 9.2f, 12.7f, 16.9f, 21.3f, 26.8f, 32.4f, 38.9f, 46.1f, 53.3f, 61.7f};
            static constexpr float erMsR[erTaps] = {4.3f, 7.1f, 10.6f, 14.9f, 18.7f, 24.1f, 29.5f, 35.2f, 41.9f, 49.7f, 57.9f, 66.3f};
            static constexpr float erSign[erTaps] = {1, -1, 1, 1, -1, 1, -1, -1, 1, -1, 1, -1};
            static constexpr int lfoCount = 8;
            static constexpr float lfoHz[lfoCount] = {0.31f, 0.53f, 0.77f, 1.13f, 0.41f, 0.67f, 0.97f, 1.31f};
            static constexpr float injSign[lines] = {1, 1, -1, 1, -1, -1, 1, -1};
            static constexpr float outSignL[lines] = {1, -1, 1, -1, 1, -1, 1, -1};
            static constexpr float outSignR[lines] = {1, 1, -1, -1, 1, 1, -1, -1};

            // tunables found with the analysis harness (engine/fnaQuadAnalyze.cpp); injectGain x tailGain keeps the first echo at the level it had when the network was voiced
            static constexpr float injectGain = 1.0f, tailGain = 0.21f, erLevel = 0.5f, revGain = 1.1f;

            bool prepare(const double rate, const uint32_t) override
            {
                m_hostRate = std::max(rate > 0 ? rate : 44100.0, 41700.0);
                m_hostPerInt = m_hostRate / internalRate;
                m_mem.assign(memWords, Word(0));
                // layout
                size_t at = 0;
                m_preOff = at; at += preCap;
                for(int j = 0; j < apCount; ++j) { m_apOff[j] = at; at += size_t(apLen[j]); }
                m_erOff = at; at += erCap;
                m_tailOff = at;
                size_t tail = 0;
                for(int i = 0; i < lines; ++i)
                {
                    const double hall = double(modes[3].minLen) * std::pow(double(modes[3].maxLen) / modes[3].minLen, double(i) / 7.0);
                    m_lineCap[i] = int(std::ceil(hall * 1.3)) + 96;
                    m_lineOff[i] = at + tail;
                    tail += size_t(m_lineCap[i]);
                }
                // the modes are exclusive, so they share the tail region: the network lines and their allpasses, or the reverse line and its output allpasses
                for(int i = 0; i < lines; ++i) { m_lapOff[i] = at + tail; tail += size_t(lapLen[i]); }
                m_revOff = m_tailOff;
                size_t rev = size_t(revCap);
                for(int s = 0; s < 2; ++s) for(int j = 0; j < 4; ++j) { m_rapOff[s][j] = m_tailOff + rev; rev += size_t(rapLen[s][j]); }
                const size_t used = m_tailOff + std::max(tail, rev);
                if(used > memWords) return false;
                m_memUsed = used;
                // primes for the line lengths
                m_primes.clear();
                std::vector<char> sieve(9000, 1);
                for(size_t p = 2; p < sieve.size(); ++p) if(sieve[p]) { m_primes.push_back(uint16_t(p)); for(size_t q = p * p; q < sieve.size(); q += p) sieve[q] = 0; }
                // reverse tap table
                for(int s = 0; s < 2; ++s)   // one random position in every stratum of the window (a fixed seed per side: no regular comb, no clumps)
                {
                    uint32_t rng = s ? 0x9E3779B9u : 0x2545F491u;
                    for(int k = 0; k < revTaps; ++k)
                    {
                        rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
                        m_revPos[s][k] = (double(k) + 0.05 + 0.9 * double(rng >> 8) / 16777216.0) / double(revTaps);
                    }
                }
                // host-rate low passes: 4th order Butterworth at 15 kHz (two biquads)
                const double fc = std::min(15000.0, 0.42 * m_hostRate);
                const double w0 = 2.0 * 3.14159265358979323846 * fc / m_hostRate, cw = std::cos(w0), sw = std::sin(w0);
                const double qs[2] = {0.5411961, 1.3065630};
                for(int b = 0; b < 2; ++b)
                {
                    const double alpha = sw / (2.0 * qs[b]), a0 = 1.0 + alpha;
                    Biquad bq;
                    bq.b0 = float((1.0 - cw) / 2.0 / a0); bq.b1 = float((1.0 - cw) / a0); bq.b2 = bq.b0;
                    bq.a1 = float(-2.0 * cw / a0); bq.a2 = float((1.0 - alpha) / a0);
                    m_inLp[b] = bq; m_outLp[0][b] = bq; m_outLp[1][b] = bq;
                }
                m_mode = int(std::clamp(m_values[quadMode] + 0.5f, 0.0f, 4.0f));
                m_pendingMode = m_mode;
                design();
                reset();
                return true;
            }

            void reset() override
            {
                std::fill(m_mem.begin(), m_mem.end(), Word(0));
                m_preW = 0; m_erW = 0; m_revW = 0;
                for(auto& w : m_apW) w = 0;
                for(auto& s : m_rapW) for(auto& w : s) w = 0;
                for(auto& w : m_lapW) w = 0;
                for(auto& w : m_lineW) w = 0;
                for(int i = 0; i < lines; ++i) { m_curLen[i] = m_tgtLen[i]; m_lp[i] = 0.0f; }
                m_curPre = m_preTgt; m_curErScale = m_erScaleTgt; m_curWin = m_winTgt;
                m_hp = 0.0f;
                for(auto& p : m_phase) p = 0.0f;
                for(int k = 0; k < lfoCount; ++k) m_phase[k] = 0.137f * float(k);
                m_rLp[0] = m_rLp[1] = 0.0f;
                for(auto& b : m_inLp) b.clear();
                for(auto& c : m_outLp) for(auto& b : c) b.clear();
                for(auto& v : m_hx) v = 0.0f;
                for(auto& c : m_y) for(auto& v : c) v = 0.0f;
                m_qRel = 0.0; m_kn = -1; m_sAbs = -3.0;
                m_tick = 0; m_quiet = 0;
                m_fade = 1.0f; m_fadeTarget = 1.0f; m_pendingMode = m_mode;
                m_asleep = true;
                control();
            }

            void setParam(const uint16_t id, const float value) override
            {
                if(id >= quadParams.size() || !std::isfinite(value)) return;
                m_values[id] = std::clamp(value, quadParams[id].min, quadParams[id].max);
                if(id == quadMode)
                {
                    const int mode = int(std::clamp(m_values[quadMode] + 0.5f, 0.0f, 4.0f));
                    if(m_mem.empty() || mode == m_mode) { m_pendingMode = m_mode; m_fadeTarget = 1.0f; return; }
                    if(m_asleep) { m_mode = mode; m_pendingMode = mode; }
                    else { m_pendingMode = mode; m_fadeTarget = 0.0f; }
                }
                if(!m_mem.empty()) { design(); if(m_asleep) snap(); }   // nothing is playing: no glide, the lengths are the targets
            }

            void process(float* l, float* r, const uint32_t n) override
            {
                if(m_mem.empty()) return;
                float inPeak = 0.0f;
                for(uint32_t i = 0; i < n; ++i)
                {
                    if(!(std::fabs(l[i]) <= 1e30f)) l[i] = 0.0f;
                    if(!(std::fabs(r[i]) <= 1e30f)) r[i] = 0.0f;
                    inPeak = std::max(inPeak, std::max(std::fabs(l[i]), std::fabs(r[i])));
                }
                const bool loud = inPeak > 1e-9f;
                if(m_asleep)
                {
                    if(!loud) { std::fill(l, l + n, 0.0f); std::fill(r, r + n, 0.0f); return; }
                    m_asleep = false; m_quiet = 0;
                }
                const double tInc = 1.0 / m_hostPerInt;
                float outPeak = 0.0f;
                for(uint32_t i = 0; i < n; ++i)
                {
                    float x = 0.5f * (l[i] + r[i]);
                    x = m_inLp[0].run(x); x = m_inLp[1].run(x);
                    m_hx[3] = m_hx[2]; m_hx[2] = m_hx[1]; m_hx[1] = m_hx[0]; m_hx[0] = x;
                    while(m_qRel <= 1.0)   // internal samples between x[i-2] and x[i-1]
                    {
                        const float s = hermite(m_hx[3], m_hx[2], m_hx[1], m_hx[0], float(m_qRel));
                        float oL, oR;
                        tick(s, oL, oR);
                        ++m_kn;
                        const int slot = int(m_kn & 7);
                        m_y[0][slot] = oL; m_y[1][slot] = oR;
                        m_qRel += m_hostPerInt;
                    }
                    m_qRel -= 1.0;
                    // output sample at internal time T - 3
                    const int64_t m = int64_t(std::floor(m_sAbs));
                    const float f = float(m_sAbs - double(m));
                    float o[2];
                    for(int c = 0; c < 2; ++c)
                    {
                        const float ym1 = m_y[c][(m - 1) & 7], y0 = m_y[c][m & 7], y1 = m_y[c][(m + 1) & 7], y2 = m_y[c][(m + 2) & 7];
                        float v = hermite(ym1, y0, y1, y2, f);
                        v = m_outLp[c][0].run(v); v = m_outLp[c][1].run(v);
                        o[c] = std::fabs(v) < 1e-25f ? 0.0f : v;   // no subnormal leaves the processor
                    }
                    m_sAbs += tInc;
                    if(m_kn >= (int64_t(1) << 20)) { m_kn -= int64_t(1) << 20; m_sAbs -= double(int64_t(1) << 20); }
                    l[i] = o[0]; r[i] = o[1];
                    outPeak = std::max(outPeak, std::max(std::fabs(o[0]), std::fabs(o[1])));
                }
                if(!(outPeak <= 1e30f)) { reset(); std::fill(l, l + n, 0.0f); std::fill(r, r + n, 0.0f); return; }
                if(m_quiet >= quietLimit) { reset(); return; }   // asleep, memory cleared; the block just written is the last of the tail
                if(outPeak < 1e-12f) { for(auto& b : m_inLp) b.clear(); for(auto& c : m_outLp) for(auto& b : c) b.clear(); for(auto& v : m_hx) v = 0.0f; m_hp = 0.0f; }
            }

            [[nodiscard]] bool tailActive() const override { return !m_asleep; }

            [[nodiscard]] size_t memoryWordsUsed() const { return m_memUsed; }
            [[nodiscard]] double rt60Seconds() const { return m_rt60; }

        private:
            struct Biquad
            {
                float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
                float run(const float x) { const float y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
                void clear() { z1 = z2 = 0.0f; }
            };

            static float hermite(const float ym1, const float y0, const float y1, const float y2, const float f)
            {
                const float c1 = 0.5f * (y1 - ym1), c2 = ym1 - 2.5f * y0 + 2.0f * y1 - 0.5f * y2, c3 = 0.5f * (y2 - ym1) + 1.5f * (y0 - y1);
                return ((c3 * f + c2) * f + c1) * f + y0;
            }
            // phase 0..1 to about sin(2 pi p), as the Vinyl wobble
            static float sine(const float p)
            {
                const float tri = 4.0f * std::fabs(p - 0.5f) - 1.0f;
                return tri * (1.5f - 0.5f * tri * tri);
            }
            // soft clip before the memory write: identity up to three quarters of the word range, a smooth knee to 31,949 words
            static float clip(const float v)
            {
                constexpr float top = wordLimit / wordsPerUnit, knee = 0.75f * top, room = top - knee;
                const float a = std::fabs(v);
                if(a <= knee) return v;
                const float o = (a - knee) * (1.0f / room);
                const float s = knee + room * (o / (1.0f + o));
                return v < 0 ? -s : s;
            }
            static Word quant(const float v) { return Word(int(clip(v) * wordsPerUnit)); }   // truncation toward zero
            static float tr(const float v) { return float(int(v * wordsPerUnit)) * (1.0f / wordsPerUnit); }   // a product truncated to a word
            static constexpr float invUnit = 1.0f / wordsPerUnit;

            void put(const size_t off, int& w, const int cap, const float v) { m_mem[off + size_t(w)] = quant(v); if(++w == cap) w = 0; }
            // d samples ago (d >= 1), linear interpolation; the write slot is w (the next to be written)
            float readF(const size_t off, const int w, const int cap, const float d) const
            {
                const int k = int(d);
                const float f = d - float(k);
                int i0 = w - k; if(i0 < 0) i0 += cap;
                int i1 = i0 - 1; if(i1 < 0) i1 += cap;
                const float a = float(m_mem[off + size_t(i0)]), b = float(m_mem[off + size_t(i1)]);
                return (a + (b - a) * f) * invUnit;
            }
            float readI(const size_t off, const int w, const int cap, const int d) const
            {
                int i0 = w - d; if(i0 < 0) i0 += cap;
                return float(m_mem[off + size_t(i0)]) * invUnit;
            }

            static float approach(const float cur, const float tgt, const float step)
            { const float d = tgt - cur; return d > step ? cur + step : (d < -step ? cur - step : tgt); }

            int nextPrime(const int v) const
            {
                const auto it = std::lower_bound(m_primes.begin(), m_primes.end(), uint16_t(std::min(v, 8999)));
                return it == m_primes.end() ? v : int(*it);
            }

            void design()
            {
                const float decay = m_values[quadDecay], damp = m_values[quadDamp], size = m_values[quadSize], diff = m_values[quadDiffusion];
                m_rt60 = std::min(20.0, 0.2 * std::pow(75.0, double(decay) / 100.0));
                const double fd = 16000.0 * std::pow(0.15, double(damp) / 100.0);
                m_dampC = float(1.0 - std::exp(-2.0 * 3.14159265358979323846 * fd / internalRate));
                const double fh = 20.0 * std::pow(40.0, double(m_values[quadLowCut]) / 100.0);
                m_hpC = float(1.0 - std::exp(-2.0 * 3.14159265358979323846 * fh / internalRate));
                m_preTgt = std::max(1.0f, float(0.25 * internalRate * double(m_values[quadPredelay]) / 100.0));
                m_modDepth = 20.0f * m_values[quadMod] / 100.0f;
                const float scale = 0.7f + 0.6f * size / 100.0f;
                const int mode = std::min(m_mode, 3);
                const ModeCfg& cfg = modes[mode];
                m_apA = cfg.apLow + (0.75f - cfg.apLow) * diff / 100.0f;
                m_lapA = std::min(0.72f, (mode == 0 ? 1.1f : 0.9f) * m_apA);
                m_erScaleTgt = cfg.erTime * scale;
                m_erGain = cfg.erGain * erLevel;
                int prev = 0;
                for(int i = 0; i < lines; ++i)
                {
                    const double base = double(cfg.minLen) * std::pow(double(cfg.maxLen) / cfg.minLen, double(i) / 7.0) * scale;
                    int len = nextPrime(int(std::lround(base)));
                    if(len <= prev) len = nextPrime(prev + 1);
                    prev = len;
                    m_tgtLen[i] = float(std::min(len, m_lineCap[i] - 20));
                }
                m_winTgt = float((0.1 + 0.5 * double(size) / 100.0) * internalRate);
                m_revPow = 0.5f + 2.5f * decay / 100.0f;
                float norm = 0.0f;
                for(int k = 0; k < revTaps; ++k) { const float g = std::pow(float(k + 1) / float(revTaps), m_revPow); m_revG[k] = g; norm += g * g; }
                norm = revGain / std::sqrt(norm);
                for(int k = 0; k < revTaps; ++k) m_revG[k] *= norm;
            }

            void snap()
            {
                for(int i = 0; i < lines; ++i) m_curLen[i] = m_tgtLen[i];
                m_curPre = m_preTgt; m_curErScale = m_erScaleTgt; m_curWin = m_winTgt;
                control();
            }

            // control rate: the loop gains from the (gliding) line lengths and the RT60
            void control()
            {
                const double k = -6.907755 / (m_rt60 * internalRate);
                for(int i = 0; i < lines; ++i) m_g[i] = float(std::exp(k * double(m_curLen[i] + float(lapLen[i]))));
            }

            void applyMode()
            {
                m_mode = m_pendingMode;
                std::fill(m_mem.begin(), m_mem.end(), Word(0));
                m_preW = 0; m_erW = 0; m_revW = 0;
                for(auto& w : m_apW) w = 0;
                for(auto& s : m_rapW) for(auto& w : s) w = 0;
                for(auto& w : m_lapW) w = 0;
                for(auto& w : m_lineW) w = 0;
                for(auto& v : m_lp) v = 0.0f;
                m_rLp[0] = m_rLp[1] = 0.0f;
                design();
                for(int i = 0; i < lines; ++i) m_curLen[i] = m_tgtLen[i];
                m_curErScale = m_erScaleTgt; m_curWin = m_winTgt; m_curPre = m_preTgt;
                control();
                m_fadeTarget = 1.0f;
            }

            void tick(const float in, float& oL, float& oR)
            {
                if((m_tick++ & 31u) == 0) control();
                // fade for a mode change
                if(m_fade != m_fadeTarget)
                {
                    m_fade = approach(m_fade, m_fadeTarget, 1.0f / 600.0f);
                    if(m_fade == 0.0f && m_pendingMode != m_mode) applyMode();
                }
                // low cut
                m_hp += m_hpC * (in - m_hp);
                float s = in - m_hp;
                // predelay (the glide slews the read position)
                m_curPre = approach(m_curPre, m_preTgt, 0.3f);
                {
                    const float pd = readF(m_preOff, m_preW, preCap, m_curPre);
                    put(m_preOff, m_preW, preCap, s);
                    s = pd;
                }
                // input allpasses
                for(int j = 0; j < apCount; ++j)
                {
                    const int w = m_apW[j];
                    const size_t at = m_apOff[j] + size_t(w);
                    const float d = float(m_mem[at]) * invUnit;
                    const float v = s - m_apA * d;
                    m_mem[at] = quant(v);
                    s = d + m_apA * v;
                    if(++m_apW[j] == apLen[j]) m_apW[j] = 0;
                }
                float eL = 0.0f, eR = 0.0f, tL = 0.0f, tR = 0.0f;
                if(m_mode == 4)
                {
                    m_curWin = approach(m_curWin, m_winTgt, 0.3f);
                    m_lfoStep();
                                        float a[2] = {0, 0};
                    for(int c = 0; c < 2; ++c)
                        for(int k = 0; k < revTaps; ++k)
                        {
                            const float d = std::max(2.0f, m_revPos[c][k] * m_curWin + m_modDepth * m_lfo[(k + 3 * c) & 7]);
                            a[c] += m_revG[k] * readF(m_revOff, m_revW, revCap, d);
                        }
                    put(m_revOff, m_revW, revCap, s);
                    // short diffused cut-off
                    for(int c = 0; c < 2; ++c)
                    {
                        float x = a[c];
                        for(int j = 0; j < 4; ++j)
                        {
                            const int w = m_rapW[c][j];
                            const size_t at = m_rapOff[c][j] + size_t(w);
                            const float d = float(m_mem[at]) * invUnit;
                            const float v = x - 0.65f * d;
                            m_mem[at] = quant(v);
                            x = d + 0.65f * v;
                            if(++m_rapW[c][j] == rapLen[c][j]) m_rapW[c][j] = 0;
                        }
                        m_rLp[c] += m_dampC * (x - m_rLp[c]);
                        if(std::fabs(m_rLp[c]) < 1e-20f) m_rLp[c] = 0.0f;
                        (c ? tR : tL) = m_rLp[c];
                    }
                }
                else
                {
                    // early reflections
                    if(m_erGain > 0.0f)
                    {
                        m_curErScale = approach(m_curErScale, m_erScaleTgt, 2.5e-5f);
                        const float k = float(internalRate) * 0.001f * m_curErScale;
                        float g = m_erGain;
                        for(int t = 0; t < erTaps; ++t)
                        {
                            eL += erSign[t] * g * readF(m_erOff, m_erW, erCap, std::min(float(erCap - 3), std::max(2.0f, erMsL[t] * k)));
                            eR += erSign[(t + 5) % erTaps] * g * readF(m_erOff, m_erW, erCap, std::min(float(erCap - 3), std::max(2.0f, erMsR[t] * k)));
                            g *= 0.86f;
                        }
                        put(m_erOff, m_erW, erCap, s);
                    }
                    // feedback delay network
                    m_lfoStep();
                    float d[lines], v[lines];
                    float sum = 0.0f;
                    for(int i = 0; i < lines; ++i)
                    {
                        m_curLen[i] = approach(m_curLen[i], m_tgtLen[i], 0.05f);
                        float len = m_curLen[i];
                        len += m_modDepth * m_lfo[i];
                        d[i] = readF(m_lineOff[i], m_lineW[i], m_lineCap[i], len);
                        {   // the line's own allpass
                            const size_t at = m_lapOff[i] + size_t(m_lapW[i]);
                            const float dd = float(m_mem[at]) * invUnit;
                            const float vv = d[i] - m_lapA * dd;
                            m_mem[at] = quant(vv);
                            d[i] = dd + m_lapA * vv;
                            if(++m_lapW[i] == lapLen[i]) m_lapW[i] = 0;
                        }
                        float x = tr(m_g[i] * d[i]);
                        m_lp[i] += m_dampC * (x - m_lp[i]);
                        if(std::fabs(m_lp[i]) < 1e-20f) m_lp[i] = 0.0f;
                        v[i] = m_lp[i];
                        sum += v[i];
                    }
                    const float mean = sum * 0.25f;   // 2 / N, N = 8
                    const float in2 = s * injectGain;
                    for(int i = 0; i < lines; ++i)
                    {
                        put(m_lineOff[i], m_lineW[i], m_lineCap[i], v[i] - mean + injSign[i] * in2);
                        tL += outSignL[i] * d[i];
                        tR += outSignR[i] * d[i];
                    }
                    tL *= tailGain; tR *= tailGain;
                }
                oL = (eL + tL) * m_fade;
                oR = (eR + tR) * m_fade;
                if(std::fabs(oL) + std::fabs(oR) < 1e-7f && std::fabs(in) < 1e-7f) ++m_quiet; else m_quiet = 0;
            }

            void m_lfoStep()
            {
                for(int q = 0; q < lfoCount; ++q)
                {
                    m_phase[q] += lfoHz[q] * float(1.0 / internalRate);
                    if(m_phase[q] >= 1.0f) m_phase[q] -= 1.0f;
                    m_lfo[q] = sine(m_phase[q]);
                }
            }

            std::array<float, 8> m_values{quadParams[0].def, quadParams[1].def, quadParams[2].def, quadParams[3].def, quadParams[4].def, quadParams[5].def, quadParams[6].def, quadParams[7].def};
            double m_hostRate = 44100.0, m_hostPerInt = 1.0584;
            std::vector<Word> m_mem;
            std::vector<uint16_t> m_primes;
            size_t m_memUsed = 0, m_preOff = 0, m_erOff = 0, m_tailOff = 0, m_revOff = 0;
            size_t m_apOff[apCount]{}, m_rapOff[2][4]{}, m_lapOff[lines]{}, m_lineOff[lines]{};
            int m_lineCap[lines]{};
            int m_preW = 0, m_erW = 0, m_revW = 0, m_apW[apCount]{}, m_rapW[2][4]{}, m_lapW[lines]{}, m_lineW[lines]{};
            int m_mode = 3, m_pendingMode = 3;
            float m_fade = 1.0f, m_fadeTarget = 1.0f;
            double m_rt60 = 2.0;
            float m_dampC = 0.5f, m_hpC = 0.001f, m_preTgt = 1.0f, m_curPre = 1.0f, m_modDepth = 0.0f, m_apA = 0.5f, m_lapA = 0.45f;
            float m_erScaleTgt = 0.0f, m_curErScale = 0.0f, m_erGain = 0.0f;
            float m_tgtLen[lines]{}, m_curLen[lines]{}, m_g[lines]{}, m_lp[lines]{};
            float m_winTgt = 1.0f, m_curWin = 1.0f, m_revPow = 1.0f, m_revG[revTaps]{}, m_revPos[2][revTaps]{}, m_rLp[2]{};
            float m_phase[lfoCount]{}, m_lfo[lfoCount]{}, m_hp = 0.0f;
            Biquad m_inLp[2], m_outLp[2][2];
            float m_hx[4]{}, m_y[2][8]{};
            double m_qRel = 0.0, m_sAbs = -3.0;
            int64_t m_kn = -1;
            uint32_t m_tick = 0, m_quiet = 0;
            bool m_asleep = true;
        };
    }
}
