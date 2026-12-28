#pragma once
// Retro: a multi-module lo-fi insert (id 62, key "ins-retro"). Our own code, first principles (Radek, 2026-11-05: "we probably need a lo-fi effect"). Six character modules in
// series, each with ONE amount, each skipped exactly when its amount is 0 (and its state cleared when it engages again), plus three globals:
//   1 Noise     a bed under the sound: tape hiss (white tilted to the top), from 25 % up sparse vinyl clicks (Poisson, 1.5 + 18 a per second per channel, amplitude u^3 so most are small, each a
//               short filtered burst: the difference of two decays, 0.15 and 0.9 ms), from 50 % up a faint 50 Hz hum (three harmonics, 6 dB under the hiss). The bed is ducked by the input
//               (hiss x 1 / (1 + 12 level), a peak follower with a 150 ms release; clicks and hum by its square root), so it is felt more than heard: full amount is a hiss of -52 dBFS RMS on
//               silence, -80 dBFS at 0 % (dB law: the lower half of the knob is almost silent). (The Noise type choice of the first sketch did not fit: an insert stores eight knobs.)
//   2 Wobble    wow (0.325 .. 1.97 Hz, drifting about 0.8) and flutter (6.8 .. 11.9 Hz, about 9) through a delay line of 4.5 ms + modulation, cubic interpolation. The depth is set as pitch:
//               at 100 % the wow reaches +-25 cents (capped by a 4 ms swing at the lowest rates) and the flutter +-8 cents, plus a little low-passed noise; the delay is the amount times
//               (4.5 ms + the swings), so nothing is delayed at 0 %. The rates wander on slow random walks (1.5 s).
//   3 Distort   2x oversampled (a 4-coefficient polyphase allpass half band pair, about 1 sample of delay), drive 0 .. 30 dB, the curve goes from tanh to half clip as the amount goes
//               up, level compensated by drive^-0.8, then a low pass from 14 kHz down to 3.5 kHz (the tone follows the amount: a worn speaker).
//   4 Digital   sample rate reduction (a fractional hold, factor 1 .. 12) and bit reduction (16 .. 4 bits, fractional) from the one "dirt" law, factor = 1 + 11 a^1.5, bits = 16 - 12 a^0.8.
//               A fixed two pole anti-alias low pass at 0.45 of the reduced rate sits before the hold (a pre-filter, so the dirt is grit and not a wall of aliasing).
//   5 Magnetic  tape saturation (tanh, drive 1 .. 4 with a make-down of drive^-0.8, a small bias for even harmonics), high frequency loss (18 kHz down to 4.5 kHz) and random dropouts: a raised-cosine dip of 30 .. 150 ms,
//               depth up to 15 + 70 % of the amount, at 0.08 + 2.2 a^2 per second (rarer at low amounts).
//   6 Space     a small dark room: four damped combs and two all-passes per channel (the left and right delays differ), feedback 0.62 .. 0.80 (a tail of well under a second), mixed in
//               at up to +0.9 of the dry level. The ring is flushed when it falls below 1e-6, so tails end.
//   Flux        random slow fluctuation of every module's amount, independent per module: amount x (1 + Flux x w), w a smoothed random walk in -1 .. 1 (a new target every 0.6 .. 2.5 s, one pole
//               of 0.6 s). Flux 0 is steady. A module at 0 stays at 0.
//   Amount      scales every module's amount at once; 0 = every module off = neutral (the wrapper skips the insert bit for bit).
// Everything runs on a fixed grid of 16 frames, so the result does not depend on how the host splits its blocks; control values glide (30 ms; Wobble 250 ms, because its amount is a delay).
// The PRNGs are fixed-seed xorshift generators (reset() rewinds them): two runs are equal. Buffers are sized in prepare(); process() allocates nothing and takes no lock.
// Gain staging: Distort and Magnetic depend on the level, so the kind sits in the LevelAligned pair (levelDependent in contract/schema/effect-kinds.json); every number above is on the aligned scale.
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
        inline constexpr uint16_t kindInsertRetro = 62;

        enum RetroParam : uint16_t { rtNoise, rtWobble, rtDistort, rtDigital, rtMagnetic, rtSpace, rtFlux, rtAmount, rtCount };   // eight knobs: an insert stores at most eight (MixGraph shadow)

        // the percent laws round to whole percent, so the defaults are whole percent (grid 32, 19, 38, 38)
        inline constexpr std::array<ParamSpec, rtCount> retroParams{{
            {rtNoise,     "retnoise",     0, 100, 0.0f,                  0.0f, ParamSpec::Lin},
            {rtWobble,    "retwobble",    0, 100, 25.0f,  0.0f, ParamSpec::Lin},
            {rtDistort,   "retdistort",   0, 100, 15.0f,  0.0f, ParamSpec::Lin},
            {rtDigital,   "retdigital",   0, 100, 0.0f,                  0.0f, ParamSpec::Lin},
            {rtMagnetic,  "retmagnetic",  0, 100, 30.0f,  0.0f, ParamSpec::Lin},
            {rtSpace,     "retspace",     0, 100, 0.0f,                  0.0f, ParamSpec::Lin},
            {rtFlux,      "retflux",      0, 100, 30.0f,  0.0f, ParamSpec::Lin},
            {rtAmount,    "retamount",    0, 100, 100.0f,                0.0f, ParamSpec::Lin},
        }};

        class Retro final : public MixProcessor
        {
        public:
            static constexpr uint32_t kChunk = 16;
            static constexpr int kModules = 6;

            bool prepare(const double rate, const uint32_t) override
            {
                if(!(rate > 0)) return false;
                m_rate = rate;
                const double tick = double(kChunk) / rate;
                m_kFast = 1.0 - std::exp(-tick / 0.030);
                m_kSlow = 1.0 - std::exp(-tick / 0.250);
                m_kFlux = 1.0 - std::exp(-tick / 0.6);
                m_kDrift = 1.0 - std::exp(-tick / 1.5);
                m_kFlutterNoise = 1.0 - std::exp(-2.0 * pi * 6.0 * tick);
                m_envRel = float(std::exp(-1.0 / (0.15 * rate)));
                m_d1 = float(std::exp(-1.0 / (0.00015 * rate)));
                m_d2 = float(std::exp(-1.0 / (0.0009 * rate)));
                m_humRot[0] = float(std::cos(2.0 * pi * 50.0 / rate));
                m_humRot[1] = float(std::sin(2.0 * pi * 50.0 / rate));
                size_t n = 1; while(n < size_t(0.006 * rate) + 16) n <<= 1;
                m_mask = n - 1;
                const double sc = rate / 44100.0;
                static constexpr int combLen[2][4] = {{1103, 1303, 1511, 1709}, {1151, 1361, 1549, 1783}};
                static constexpr int apLen[2][2] = {{241, 557}, {263, 587}};
                for(int c = 0; c < 2; ++c)
                {
                    m_ch[c].line.assign(n, 0.0f);
                    for(int k = 0; k < 4; ++k) m_ch[c].comb[k].buf.assign(size_t(std::max(8.0, std::round(combLen[c][k] * sc))), 0.0f);
                    for(int k = 0; k < 2; ++k) m_ch[c].ap[k].buf.assign(size_t(std::max(4.0, std::round(apLen[c][k] * sc))), 0.0f);
                }
                for(size_t i = 0; i < rtCount; ++i) m_p[i] = retroParams[i].def;
                m_snap = true;
                reset();
                return true;
            }
            void reset() override
            {
                for(int c = 0; c < 2; ++c)
                {
                    Channel& ch = m_ch[c];
                    std::fill(ch.line.begin(), ch.line.end(), 0.0f);
                    ch.rng = 0x9E3779B9u * uint32_t(c + 1) + 0x1234567u;
                    clearNoise(ch); clearDistort(ch); clearDigital(ch); clearMagnetic(ch); clearSpace(ch);
                }
                m_ctrl = 0xC0FFEE11u;
                m_dropRng = 0xBADC0DE5u;
                m_phase = 0;
                for(int i = 0; i < kModules; ++i) { m_cur[i] = 0.0; m_w[i] = 0.0; m_wt[i] = 0.0; m_wCount[i] = 20 + 17 * i; m_active[i] = false; }
                m_env = 0.0f; m_humC = 1.0f; m_humS = 0.0f;
                m_phW = 0.0; m_phF = 1.3; m_dw = m_df = 0.0; m_dwT = m_dfT = 0.0; m_driftCount = 40; m_fn = 0.0f; m_dPrev = 0.0f;
                m_srPh = 1.0f; m_dropGain = 1.0f; m_dropOn = false; m_dropT = 0; m_dropLen = 1; m_dropDepth = 0.0f; m_spaceRing = 0.0f; m_ringAcc = 0.0f; m_sinceInput = 1 << 30;
                m_wIdx = 0;
                if(m_snap) { design(); for(int i = 0; i < kModules; ++i) m_cur[i] = m_target[i]; }
                for(int i = 0; i < kModules; ++i) m_active[i] = m_cur[i] > 0.0;
            }
            void setParam(const uint16_t id, const float value) override
            {
                if(id >= rtCount || !std::isfinite(value)) return;
                m_p[id] = std::clamp(value, retroParams[id].min, retroParams[id].max);
                design();
            }
            void process(float* l, float* r, const uint32_t n) override
            {
                if(neutral()) return;
                for(uint32_t i = 0; i < n; ++i)
                {
                    if(!std::isfinite(l[i])) l[i] = 0.0f;
                    if(!std::isfinite(r[i])) r[i] = 0.0f;
                }
                uint32_t done = 0;
                while(done < n)
                {
                    const uint32_t m = std::min(n - done, kChunk - m_phase);
                    if(m_phase == 0) { tick(); plan(); }
                    chunk(l + done, r + done, m);
                    m_phase = (m_phase + m) % kChunk;
                    done += m;
                }
            }
            [[nodiscard]] bool tailActive() const override
            {
                return m_cur[0] > 0.0 || m_spaceRing > 1.0e-6f || m_sinceInput < int64_t(0.1 * m_rate);
            }
            [[nodiscard]] bool pending() const override { return m_spaceRing > 1.0e-6f; }
            [[nodiscard]] bool stereo() const override { return m_cur[0] > 0.0 || m_cur[5] > 0.0; }
            [[nodiscard]] bool neutral() const override
            {
                for(int i = 0; i < kModules; ++i) if(m_target[i] > 0.0 || m_cur[i] > 0.0) return false;
                return m_spaceRing <= 1.0e-6f;
            }

        private:
            static constexpr double pi = 3.14159265358979323846;

            struct Rng
            {
                static uint32_t next(uint32_t& s) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
                static float uni(uint32_t& s) { return float(int32_t(next(s))) * (1.0f / 2147483648.0f); }       // -1 .. 1
                static float u01(uint32_t& s) { return float(next(s) >> 8) * (1.0f / 16777216.0f); }               // 0 .. 1
            };
            struct Ap1 { float a = 0.0f, x1 = 0.0f, y1 = 0.0f; float run(const float x) { const float y = a * (x - y1) + x1; x1 = x; y1 = y; return y; } };
            struct Comb { std::vector<float> buf; size_t i = 0; float lp = 0.0f; };
            struct Ap { std::vector<float> buf; size_t i = 0; };
            struct Channel
            {
                uint32_t rng = 1;
                // noise
                float prev = 0.0f, c1 = 0.0f, c2 = 0.0f;
                // wobble
                std::vector<float> line;
                // distort
                Ap1 upA[2], upB[2], dnA[2], dnB[2];
                float z1 = 0.0f, tone = 0.0f;
                // digital
                float aa1 = 0.0f, aa2 = 0.0f, held = 0.0f;
                // magnetic
                float lp = 0.0f;
                // space
                Comb comb[4];
                Ap ap[2];
            };

            static float fastTanh(float x)
            {
                x = std::clamp(x, -3.0f, 3.0f);
                return x * (27.0f + x * x) / (27.0f + 9.0f * x * x);
            }
            static void clearNoise(Channel& c) { c.prev = c.c1 = c.c2 = 0.0f; }
            void clearDistort(Channel& c)
            {
                static constexpr float cf[4] = {0.07986642623635751f, 0.5453536510711322f, 0.28382934487410993f, 0.8344118914807379f};
                c.upA[0] = {cf[0]}; c.upA[1] = {cf[1]}; c.upB[0] = {cf[2]}; c.upB[1] = {cf[3]};
                c.dnA[0] = {cf[0]}; c.dnA[1] = {cf[1]}; c.dnB[0] = {cf[2]}; c.dnB[1] = {cf[3]};
                c.z1 = 0.0f; c.tone = 0.0f;
            }
            static void clearDigital(Channel& c) { c.aa1 = c.aa2 = c.held = 0.0f; }
            static void clearMagnetic(Channel& c) { c.lp = 0.0f; }
            static void clearSpace(Channel& c)
            {
                for(auto& k : c.comb) { std::fill(k.buf.begin(), k.buf.end(), 0.0f); k.i = 0; k.lp = 0.0f; }
                for(auto& k : c.ap) { std::fill(k.buf.begin(), k.buf.end(), 0.0f); k.i = 0; }
            }

            void design()
            {
                const double amount = double(m_p[rtAmount]) * 0.01;
                static constexpr int src[kModules] = {rtNoise, rtWobble, rtDistort, rtDigital, rtMagnetic, rtSpace};
                for(int i = 0; i < kModules; ++i) m_target[i] = amount * double(m_p[src[i]]) * 0.01;
            }

            // control rate: every 16 frames
            void tick()
            {
                const double flux = double(m_p[rtFlux]) * 0.01;
                for(int i = 0; i < kModules; ++i)
                {
                    const double k = i == 1 ? m_kSlow : m_kFast;
                    double& cur = m_cur[i];
                    cur += (m_target[i] - cur) * k;
                    if(std::fabs(m_target[i] - cur) < 1.0e-6) cur = m_target[i];
                    if(m_target[i] == 0.0 && cur < 1.0e-4) cur = 0.0;
                    if(--m_wCount[i] <= 0)
                    {
                        m_wt[i] = Rng::uni(m_ctrl);
                        m_wCount[i] = int(m_rate * (0.6 + 1.9 * Rng::u01(m_ctrl)) / double(kChunk));
                    }
                    m_w[i] += (m_wt[i] - m_w[i]) * m_kFlux;
                    m_eff[i] = cur > 0.0 ? std::clamp(cur * (1.0 + flux * m_w[i]), 0.0, 1.0) : 0.0;
                    const bool on = cur > 0.0;
                    if(on && !m_active[i]) engage(i);
                    m_active[i] = on;
                }
                if(m_cur[5] == 0.0) m_spaceRing = 0.0f;
                // denormals: a decaying state under 1e-20 is zero (WebAssembly has no flush-to-zero mode)
                auto z = [](float& v) { if(std::fabs(v) < 1.0e-20f) v = 0.0f; };
                for(auto& c : m_ch)
                {
                    z(c.c1); z(c.c2); z(c.prev); z(c.z1); z(c.tone); z(c.aa1); z(c.aa2); z(c.held); z(c.lp);
                    for(auto* a : {&c.upA[0], &c.upA[1], &c.upB[0], &c.upB[1], &c.dnA[0], &c.dnA[1], &c.dnB[0], &c.dnB[1]}) { z(a->x1); z(a->y1); }
                    for(auto& k : c.comb) z(k.lp);
                }
            }
            void engage(const int module)
            {
                for(auto& c : m_ch)
                    switch(module)
                    {
                        case 0: clearNoise(c); break;
                        case 1: std::fill(c.line.begin(), c.line.end(), 0.0f); break;
                        case 2: clearDistort(c); break;
                        case 3: clearDigital(c); break;
                        case 4: clearMagnetic(c); break;
                        default: clearSpace(c); break;
                    }
                if(module == 1) m_dPrev = 0.0f;
                if(module == 3) m_srPh = 1.0f;
                if(module == 4) m_dropOn = false;
            }

            // the plan of one 16-frame chunk: every coefficient and every random draw, made once at the chunk's first frame so a host block that ends inside a chunk changes nothing
            struct Plan
            {
                float duck = 1.0f, duckSq = 1.0f, hiss = 0.0f, crack = 0.0f, hum = 0.0f;
                uint32_t clickThr = 0;
                float dStart = 0.0f, dInc = 0.0f;
                float dist = 0.0f, distComp = 1.0f, distShape = 0.0f, distK = 0.0f;
                float srF = 1.0f, bitQ = 32768.0f, bitQi = 1.0f / 32768.0f, aaK = 0.5f;
                float magG = 1.0f, magNorm = 1.0f, magBias = 0.0f, magBiasOff = 0.0f, magK = 0.5f, gain0 = 1.0f, gainStep = 0.0f;
                float spFb = 0.7f, spWet = 0.0f;
            };

            void plan()
            {
                Plan& q = m_plan;
                if(m_active[0])
                {
                    const float eff = float(m_eff[0]);
                    q.duck = 1.0f / (1.0f + 12.0f * m_env);
                    q.duckSq = std::sqrt(q.duck);
                    const float lift = std::min(1.0f, eff * 20.0f);
                    const float level = float(std::pow(10.0, (-80.0 + 28.0 * double(eff)) / 20.0)) * lift;
                    auto smooth = [](const float x) { const float t = std::clamp(x, 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); };
                    // hiss from the first percent; crackle fades in between 25 and 60 %; a faint hum between 50 and 100 %
                    const float cs = smooth((eff - 0.25f) / 0.35f), hs = smooth((eff - 0.5f) / 0.5f);
                    q.hiss = level * q.duck;
                    q.crack = float(std::pow(10.0, (-40.0 + 14.0 * double(eff)) / 20.0)) * cs * q.duckSq;
                    q.clickThr = cs > 0.0f ? uint32_t(std::min(0.999, (1.5 + 18.0 * double(eff)) / m_rate) * 4294967296.0) : 0u;
                    q.hum = level * 0.5f * hs * q.duckSq;
                    const float n = std::sqrt(m_humC * m_humC + m_humS * m_humS);   // keep the rotation on the unit circle
                    if(n > 0.0f) { m_humC /= n; m_humS /= n; }
                }
                if(m_active[1])
                {
                    if(--m_driftCount <= 0)
                    {
                        m_dwT = Rng::uni(m_ctrl); m_dfT = Rng::uni(m_ctrl);
                        m_driftCount = int(1.5 * m_rate / double(kChunk));
                    }
                    m_dw += (m_dwT - m_dw) * m_kDrift; m_df += (m_dfT - m_df) * m_kDrift;
                    const double fw = 0.8 * std::exp2(1.3 * m_dw), ff = 9.0 * std::exp2(0.4 * m_df);
                    m_phW += 2.0 * pi * fw * double(kChunk) / m_rate; if(m_phW > 2.0 * pi) m_phW -= 2.0 * pi;
                    m_phF += 2.0 * pi * ff * double(kChunk) / m_rate; if(m_phF > 2.0 * pi) m_phF -= 2.0 * pi;
                    m_fn += (Rng::uni(m_ctrl) - m_fn) * float(m_kFlutterNoise);
                    const double aw = std::min(0.014550 / (2.0 * pi * fw), 0.004), af = 0.004620 / (2.0 * pi * ff);
                    const double sec = 0.0045 + aw * std::sin(m_phW) + af * std::sin(m_phF) + af * std::clamp(2.0 * double(m_fn), -1.0, 1.0);
                    const float dEnd = float(m_eff[1] * m_rate * std::max(0.0, sec));
                    q.dStart = m_dPrev; q.dInc = (dEnd - m_dPrev) / float(kChunk);
                    m_dPrev = dEnd;
                }
                if(m_active[2])
                {
                    const float eff = float(m_eff[2]);
                    q.dist = float(std::pow(10.0, 30.0 * double(eff) / 20.0)); q.distComp = std::pow(q.dist, -0.8f); q.distShape = 0.5f * eff;
                    q.distK = float(1.0 - std::exp(-2.0 * pi * std::min(14000.0 * std::pow(0.25, double(eff)), 0.45 * m_rate) / m_rate));
                }
                if(m_active[3])
                {
                    const float eff = float(m_eff[3]);
                    q.srF = 1.0f + 11.0f * std::pow(eff, 1.5f);
                    const float bits = 16.0f - 12.0f * std::pow(eff, 0.8f);
                    q.bitQ = std::exp2(bits - 1.0f); q.bitQi = 1.0f / q.bitQ;
                    q.aaK = float(1.0 - std::exp(-2.0 * pi * std::min(0.45 * m_rate / double(q.srF), 0.45 * m_rate) / m_rate));
                }
                if(m_active[4])
                {
                    const float eff = float(m_eff[4]);
                    q.magG = 1.0f + 3.0f * eff; q.magNorm = std::pow(q.magG, -0.8f); q.magBias = 0.04f * eff; q.magBiasOff = fastTanh(q.magBias);
                    q.magK = float(1.0 - std::exp(-2.0 * pi * std::min(18000.0 * std::pow(0.25, double(eff)), 0.45 * m_rate) / m_rate));
                    if(!m_dropOn)
                    {
                        const double rate = 0.08 + 2.2 * double(eff) * double(eff);
                        if(Rng::u01(m_dropRng) < float(rate * double(kChunk) / m_rate))
                        {
                            m_dropOn = true; m_dropT = 0;
                            m_dropLen = int64_t(m_rate * (0.03 + 0.12 * Rng::u01(m_dropRng)));
                            m_dropDepth = (0.15f + 0.7f * eff) * (0.4f + 0.6f * Rng::u01(m_dropRng));
                        }
                    }
                    float g1 = 1.0f;
                    if(m_dropOn)
                    {
                        m_dropT += kChunk;
                        if(m_dropT >= m_dropLen) m_dropOn = false;
                        else g1 = 1.0f - m_dropDepth * 0.5f * (1.0f - std::cos(float(2.0 * pi * double(m_dropT) / double(m_dropLen))));
                    }
                    q.gain0 = m_dropGain; q.gainStep = (g1 - m_dropGain) / float(kChunk);
                    m_dropGain = g1;
                }
                if(m_active[5]) { q.spFb = 0.62f + 0.18f * float(m_eff[5]); q.spWet = 0.9f * float(m_eff[5]); }
            }

            void chunk(float* l, float* r, const uint32_t m)
            {
                float peak = 0.0f;
                for(uint32_t i = 0; i < m; ++i) peak = std::max(peak, std::max(std::fabs(l[i]), std::fabs(r[i])));
                if(peak > 1.0e-9f) m_sinceInput = 0; else m_sinceInput += m;
                float* io[2] = {l, r};
                const uint32_t at = m_phase;   // the frame of the chunk this piece starts at
                if(m_active[0]) noise(io, m);
                if(m_active[1]) wobble(io, m, at);
                if(m_active[2]) distort(io, m);
                if(m_active[3]) digital(io, m);
                if(m_active[4]) magnetic(io, m, at);
                if(m_active[5]) space(io, m, at);
                else m_spaceRing = 0.0f;
            }

            // ---- 1 Noise ----
            void noise(float* const io[2], const uint32_t m)
            {
                const Plan& q = m_plan;
                float env = m_env;
                for(uint32_t i = 0; i < m; ++i)
                {
                    env = std::max(std::max(std::fabs(io[0][i]), std::fabs(io[1][i])), env * m_envRel);
                    float humNow = 0.0f;
                    if(q.hum > 0.0f)
                    {
                        const float c = m_humC * m_humRot[0] - m_humS * m_humRot[1], s = m_humC * m_humRot[1] + m_humS * m_humRot[0];
                        m_humC = c; m_humS = s;
                        const float h2 = 2.0f * s * c, h3 = 3.0f * s - 4.0f * s * s * s;
                        humNow = q.hum * (0.9f * s + 0.5f * h2 + 0.3f * h3) * 1.3193f;   // 1 / 0.758: the RMS of the sum is 0.758
                    }
                    for(int c = 0; c < 2; ++c)
                    {
                        Channel& ch = m_ch[c];
                        const float w = Rng::uni(ch.rng) * 1.7320508f;
                        float y = (w - 0.7f * ch.prev) * 0.8192f * q.hiss + humNow;   // tape hiss: white tilted to the top (the RMS of w - 0.7 w1 is 1.22)
                        ch.prev = w;
                        if(q.clickThr)
                        {
                            if(Rng::next(ch.rng) < q.clickThr)
                            {
                                const float u = Rng::u01(ch.rng), sgn = (Rng::next(ch.rng) & 1u) ? 1.0f : -1.0f;
                                const float amp = sgn * u * u * u * q.crack;
                                ch.c1 += amp; ch.c2 += amp;
                            }
                            ch.c1 *= m_d1; ch.c2 *= m_d2;
                            y += (ch.c2 - ch.c1) * 1.8f;
                        }
                        io[c][i] += y;
                    }
                }
                m_env = env;
            }

            // ---- 2 Wobble ----
            void wobble(float* const io[2], const uint32_t m, const uint32_t at)
            {
                const Plan& q = m_plan;
                for(uint32_t i = 0; i < m; ++i)
                {
                    const float d = q.dStart + q.dInc * float(at + i + 1);
                    const size_t w = m_wIdx;
                    for(int c = 0; c < 2; ++c)
                    {
                        Channel& ch = m_ch[c];
                        const float x = io[c][i];
                        ch.line[w] = x;
                        const float dd = std::max(d, 2.0f);
                        const float p = float(w) - dd;
                        const float fl = std::floor(p);
                        const float fr = p - fl;
                        const size_t i0 = size_t(int64_t(fl)) & m_mask;
                        const float y0 = ch.line[(i0 - 1) & m_mask], y1 = ch.line[i0], y2 = ch.line[(i0 + 1) & m_mask], y3 = ch.line[(i0 + 2) & m_mask];
                        const float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
                        const float y = ((c3 * fr + c2) * fr + c1) * fr + y1;
                        io[c][i] = d >= 2.0f ? y : x + (y - x) * (d * 0.5f);
                    }
                    m_wIdx = (w + 1) & m_mask;
                }
            }

            // ---- 3 Distort ----
            void distort(float* const io[2], const uint32_t m)
            {
                const Plan& q = m_plan;
                const float g = q.dist, comp = q.distComp, shape = q.distShape, k = q.distK;
                auto sat = [&](const float x)
                {
                    const float u = x * g, soft = fastTanh(u), hard = std::clamp(u, -1.0f, 1.0f);
                    return (soft + shape * (hard - soft)) * comp;
                };
                for(int c = 0; c < 2; ++c)
                {
                    Channel& ch = m_ch[c];
                    for(uint32_t i = 0; i < m; ++i)
                    {
                        const float x = io[c][i];
                        const float u0 = ch.upA[1].run(ch.upA[0].run(x)), u1 = ch.upB[1].run(ch.upB[0].run(x));
                        const float s0 = sat(u0), s1 = sat(u1);
                        const float out = 0.5f * (ch.dnA[1].run(ch.dnA[0].run(s0)) + ch.dnB[1].run(ch.dnB[0].run(ch.z1)));
                        ch.z1 = s1;
                        ch.tone += k * (out - ch.tone);
                        io[c][i] = ch.tone;
                    }
                }
            }

            // ---- 4 Digital ----
            void digital(float* const io[2], const uint32_t m)
            {
                const Plan& q = m_plan;
                float ph = m_srPh;
                for(uint32_t i = 0; i < m; ++i)
                {
                    const bool take = ph >= q.srF;
                    ph += 1.0f;
                    if(take) ph -= q.srF;
                    for(int c = 0; c < 2; ++c)
                    {
                        Channel& ch = m_ch[c];
                        ch.aa1 += q.aaK * (io[c][i] - ch.aa1);
                        ch.aa2 += q.aaK * (ch.aa1 - ch.aa2);
                        if(take) ch.held = std::nearbyint(ch.aa2 * q.bitQ) * q.bitQi;
                        io[c][i] = ch.held;
                    }
                }
                m_srPh = ph;
            }

            // ---- 5 Magnetic ----
            void magnetic(float* const io[2], const uint32_t m, const uint32_t at)
            {
                const Plan& q = m_plan;
                for(uint32_t i = 0; i < m; ++i)
                {
                    const float gain = q.gain0 + q.gainStep * float(at + i + 1);
                    for(int c = 0; c < 2; ++c)
                    {
                        Channel& ch = m_ch[c];
                        const float y = (fastTanh(q.magG * io[c][i] + q.magBias) - q.magBiasOff) * q.magNorm;
                        ch.lp += q.magK * (y - ch.lp);
                        io[c][i] = ch.lp * gain;
                    }
                }
            }

            // ---- 6 Space ----
            void space(float* const io[2], const uint32_t m, const uint32_t at)
            {
                const Plan& q = m_plan;
                const float fb = q.spFb, damp = 0.45f, wet = q.spWet;
                float ring = 0.0f;
                for(uint32_t i = 0; i < m; ++i)
                {
                    const float in0 = io[0][i], in1 = io[1][i];
                    for(int c = 0; c < 2; ++c)
                    {
                        Channel& ch = m_ch[c];
                        const float in = (0.7f * (c ? in1 : in0) + 0.3f * (c ? in0 : in1)) * 0.5f;
                        float sum = 0.0f;
                        for(auto& k : ch.comb)
                        {
                            const float o = k.buf[k.i];
                            k.lp = o * (1.0f - damp) + k.lp * damp;
                            k.buf[k.i] = in + k.lp * fb;
                            if(++k.i >= k.buf.size()) k.i = 0;
                            sum += o;
                        }
                        float y = sum;
                        for(auto& a : ch.ap)
                        {
                            const float bufOut = a.buf[a.i];
                            const float v = y + bufOut * 0.6f;
                            a.buf[a.i] = v;
                            y = bufOut - v * 0.6f;
                            if(++a.i >= a.buf.size()) a.i = 0;
                        }
                        ring = std::max(ring, std::fabs(y));
                        io[c][i] = (c ? in1 : in0) + y * wet;
                    }
                }
                // the ring: the loudest comb sum of the last pieces; under the floor with no input the state is flushed (denormals, and the tail ends)
                m_ringAcc = std::max(m_ringAcc, ring);
                if(at + m == kChunk)
                {
                    m_spaceRing = m_ringAcc; m_ringAcc = 0.0f;
                    if(m_spaceRing < 1.0e-6f && m_sinceInput > 64)
                        for(auto& ch : m_ch) clearSpace(ch);
                }
            }

            double m_rate = 44100.0;
            std::array<float, rtCount> m_p{};
            std::array<Channel, 2> m_ch{};
            size_t m_mask = 0, m_wIdx = 0;
            uint32_t m_phase = 0;
            bool m_snap = false;
            double m_kFast = 0.0, m_kSlow = 0.0, m_kFlux = 0.0, m_kDrift = 0.0, m_kFlutterNoise = 0.0;
            double m_target[kModules] = {}, m_cur[kModules] = {}, m_eff[kModules] = {}, m_w[kModules] = {}, m_wt[kModules] = {};
            int m_wCount[kModules] = {};
            bool m_active[kModules] = {};
            uint32_t m_ctrl = 1, m_dropRng = 1;
            Plan m_plan{};
            float m_ringAcc = 0.0f;
            // noise
            float m_env = 0.0f, m_envRel = 0.99f, m_d1 = 0.9f, m_d2 = 0.97f, m_humRot[2] = {1.0f, 0.0f}, m_humC = 1.0f, m_humS = 0.0f;
            // wobble
            double m_phW = 0.0, m_phF = 0.0, m_dw = 0.0, m_df = 0.0, m_dwT = 0.0, m_dfT = 0.0;
            int m_driftCount = 0;
            float m_fn = 0.0f, m_dPrev = 0.0f;
            // digital, magnetic, space
            float m_srPh = 1.0f, m_dropGain = 1.0f, m_dropDepth = 0.0f, m_spaceRing = 0.0f;
            bool m_dropOn = false;
            int64_t m_dropT = 0, m_dropLen = 1, m_sinceInput = 1 << 30;
        };
    }
}
