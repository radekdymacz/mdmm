#pragma once
// Overdrive: an insert kind (id 66, key "ins-overdrive"). Our own code, first principles (Radek, 2026-11-05: "we need more overdrive; the core of overdrive is EQ before, so you
// push different frequencies into the overdrive"). Eight Models, each a small fixed circuit around a shaper (a pre filter, the shaper, a post filter), named by what they do:
//   Mid Screamer  the gain path is split at 720 Hz and only the highs get the Drive (lows stay at unity: clean low end, a mid hump), a soft knee that never squares (asinh(3u)/3, the
//                 curve of diodes in an amplifier's feedback loop), a one pole low pass at 3.2 kHz behind it.
//   Hard Rodent   a 60 Hz high pass, gain split at 1.5 kHz (lows get 0.4 of the Drive in dB), the op-amp's gain-bandwidth limit (a one pole low pass at 250 kHz / gain: a rounded, dark top end at high gain), a hard
//                 symmetric clip (a short quadratic knee to a flat ceiling), the 14 kHz low pass is 8 kHz here.
//   Wall Fuzz     two soft clip stages in a row (the second one 12 dB hotter: sustain), then a mid scoop: a 400 Hz low pass plus a 1.8 kHz high pass added (a notch near 1 kHz).
//   Clean Blend   a clean path (never clips) summed with a clipped path (soft asymmetric, germanium-like); the dirty share rises with the Drive, 12 % at 0 dB up to 100 % at 36 dB,
//                 and a +3 dB mid emphasis at 1.5 kHz behind it.
//   Tube          an asymmetric soft shaper (the negative side clips at 0.85) behind a bias that follows the loud input (grid-leak bias, about 0.35 of the peak envelope, 40 ms
//                 release): even harmonics at every level, a square that leans to one side at full drive.
//   Tape          a symmetric soft shaper with a memory: its input is pulled by 0.25 of a 3 kHz low-passed copy of its own output (a hysteresis-like lag); a +3 dB head bump at
//                 90 Hz and a 10 kHz low pass behind it.
//   Fuzz          a bias that follows the peak (0.55: the high side holds about 68 % of a cycle), a dead zone (the first 0.05 of the signal passes nothing: a gate, so a decay sputters), then a near-square clip, +1 above and
//                 -0.55 below; 8 kHz low pass.
//   Fold          the Serial wave folder of Fold (kind 69, fnaMixFoldCore.h: three sine folders in a row, each folding what the one before folded), its input u / (pi / 2)
//                 so the small signal slope is 1, soft-limited to 40 fold units (2026-11-06, Radek: "not drastic enough"; it was one sin(u) limited to 24 radians).
// The same around every model:
//   in -> [Low keep: a Linkwitz-Riley 4 split at the corner; the low band goes around the shaper, delayed to match; the driven side is the high band]
//      -> the user's pre EQ: a peaking filter (bell, Q 1.41, about one octave) at Focus with Push dB: THIS is what is pushed into the shaper (Motion moves Focus up to +-3 octaves
//         with the playing: an envelope follower of the input, attack 5 ms, release 120 ms, the level mapped -30 .. 0 dBFS to 0 .. 1)
//      -> the model's pre filter, the Drive gain, linear phase oversampling (2x, 4x or 8x by model; Kaiser FIR stages, 71 / 17 / 9 taps, flat to 19 kHz at 44.1 kHz), the shaper with first order antiderivative
//         anti-aliasing (ADAA, Parker, Zavalishin and Le Bivic 2016: the output is the mean of f over the step, (F(u1) - F(u0)) / (u1 - u0), with F the integral of f), decimation
//      -> the model's post filter, Thump (a +3 dB bell at the Low keep corner on the driven side, the tape-head idea), Tone (a first order tilt around 1 kHz, +-12 dB at the ends),
//         the fixed high cut (14 kHz, 8 kHz for Hard Rodent and Fuzz; 2 poles), a 2.5 Hz DC blocker, the level compensation
//   + the low band -> Output (-12 .. +12 dB, after the drive and the compensation). There is no Mix of its own: the slot's Mix row keeps the dry signal delayed by latency() (ProcessorSlot),
//     so a half mix never combs.
// Level compensation: the output takes off compTable[model](Drive) + pushTable[model](Focus) x |Push| / 12 + thumpTable[model] x Thump / 3 - trimTable[model] dB, all measured on the gain test's pink
// noise at -18 dBFS RMS by `fnaOverdriveTest tune` (the dB that keep the level of Drive 0; docs/MIXER.md "Overdrive"), so turning Drive up changes the character, not the loudness.
// Latency: fixed 40 frames (0.9 ms at 44.1 kHz) for every model (the longest oversampler pair, 8x); the shorter ones are padded.
// Real time: no allocation, lock or file in process(); everything is sized in prepare(); the controls glide (20 ms) and the coefficients are recomputed every 16 frames
// (modulation ready: a Focus sweep or a Chaos slot on Focus does not zipper); the shaper maths is double with a transcendental or a sqrt per oversampled sample.
// Gain staging: clipping depends on the level, so the kind sits in the LevelAligned pair; every level above is on the aligned scale (a hit peaks near -10 dBFS there).
#include "fnaMixFoldCore.h"
#include "fnaMixProcessor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindInsertOverdrive = 66;

        enum OverdriveParam : uint16_t { odDrive, odModel, odFocus, odPush, odLowKeep, odTone, odMotion, odOutput, odCount };   // 8 knobs: an insert stores at most eight (MixGraph shadow, node words)
        enum OverdriveModel : int { omScreamer, omRodent, omWall, omBlend, omTube, omTape, omFuzz, omFold, omCount };

        inline constexpr std::array<ParamSpec, odCount> overdriveParams{{
            {odDrive,   "oddrive",   0,    48,   18.1f,  0.0f, ParamSpec::Db},
            {odModel,   "odmodel",   0,    7,    0.0f,   0.0f, ParamSpec::Step},
            {odFocus,   "odfocus",   60,   8000, 1000.0f, 0.0f, ParamSpec::Log},
            {odPush,    "odpush",    -12,  18,   6.0f,   0.0f, ParamSpec::Db},
            {odLowKeep, "odlowkeep", 0,    400,  95.0f,  0.0f, ParamSpec::Lin},
            {odTone,    "odtone",    -12,  12,   0.0f,   0.0f, ParamSpec::Db},
            {odMotion,  "odmotion",  -100, 100,  0.0f,   0.0f, ParamSpec::Lin},
            {odOutput,  "odoutput",  -12,  12,   0.0f,   0.0f, ParamSpec::Db},
        }};

        namespace od
        {
            inline constexpr uint32_t kChunk = 16;
            inline constexpr uint32_t kLatency = 40;
            inline constexpr float kRef = 2.0f;   // the shapers' reference level: u = x D / kRef in, out x kRef (a hit at -10 dBFS reaches the knee at Drive 6 dB; Drive 0 leaves a hot signal alone)
            inline constexpr int kTable = 17;   // compensation rows: total drive 0, 4 .. 64 dB

            struct ModelSpec
            {
                uint8_t os;                    // oversampling factor 2, 4 or 8
                float hp;                      // pre high pass Hz (0 = none)
                float split;                   // gain split Hz (0 = the Drive applies to everything)
                float ratio;                   // the lows get Drive^ratio (in dB: ratio x Drive)
                float bellHz, bellDb, bellQ;   // post bell (bellDb 0 = none)
                float lpHz;                    // post one pole low pass (0 = none)
                bool stack;                    // mid scoop tone stack
                float hiCut;                   // fixed high cut Hz
            };
            inline constexpr std::array<ModelSpec, omCount> specs{{
                {2, 0,  720,  0.0f, 0,    0, 0,   3200,  false, 14000},   // Mid Screamer
                {4, 60, 1500, 0.4f, 0,    0, 0,   0,     false, 8000},    // Hard Rodent
                {8, 0,  0,    0.0f, 0,    0, 0,   0,     true,  14000},   // Wall Fuzz
                {4, 0,  0,    0.0f, 1500, 3, 0.8f, 0,    false, 14000},   // Clean Blend
                {4, 0,  0,    0.0f, 0,    0, 0,   0,     false, 14000},   // Tube
                {4, 0,  0,    0.0f, 90,   3, 0.8f, 10000, false, 14000},  // Tape
                {4, 0,  0,    0.0f, 0,    0, 0,   0,     false, 8000},    // Fuzz
                {8, 0,  0,    0.0f, 0,    0, 0,   0,     false, 14000},   // Fold
            }};

            // The measured level changes (dB) the output takes off (fnaOverdriveTest tune writes the file): compTable[model][Drive / 4 dB] on pink noise at -18 dBFS RMS against Drive 0;
            // pushTable[model][negative / positive Push][Focus at 60 Hz x 133^(k / 7), k = 0 .. 7] the level change of Push -12 / +12 at Drive 18 (scaled by Push / 12); thumpTable[model] the level change of the +3 dB Thump.
            inline constexpr int kFocusPoints = 8;   // trimTable[model]: dB the output gives back at every Drive above 0 (a peaky drum loop saturates harder than noise; the noise sits near +0.9, the drum loop near -1.5 at the defaults)
#include "fnaMixOverdriveComp.inc"

            // ---- filters ----
            struct Svf { float a1 = 1, a2 = 0, a3 = 0, m0 = 1, m1 = 0, m2 = 0; };   // Cytomic / Zavalishin TPT state variable filter coefficients
            struct SvfS
            {
                float i1 = 0, i2 = 0;
                float tick(const Svf& c, const float x)
                {
                    const float v3 = x - i2, v1 = c.a1 * i1 + c.a2 * v3, v2 = i2 + c.a2 * i1 + c.a3 * v3;
                    i1 = 2.0f * v1 - i1; i2 = 2.0f * v2 - i2;
                    return c.m0 * x + c.m1 * v1 + c.m2 * v2;
                }
                void flush() { if(std::fabs(i1) < 1e-20f) i1 = 0; if(std::fabs(i2) < 1e-20f) i2 = 0; }
            };
            inline Svf svfG(const double g, const double k, const float m0, const float m1, const float m2)
            {
                Svf c;
                const double a1 = 1.0 / (1.0 + g * (g + k));
                c.a1 = float(a1); c.a2 = float(g * a1); c.a3 = float(g * g * a1); c.m0 = m0; c.m1 = m1; c.m2 = m2;
                return c;
            }
            inline double gOf(const double fs, const double f) { return std::tan(3.14159265358979323846 * std::clamp(f, 1.0, 0.45 * fs) / fs); }
            inline Svf svfLow(const double g, const double q) { return svfG(g, 1.0 / q, 0, 0, 1); }
            inline Svf svfHigh(const double g, const double q) { const double k = 1.0 / q; return svfG(g, k, 1, float(-k), -1); }
            inline Svf svfBell(const double g, const double db, const double q)
            {
                const double A = std::pow(10.0, db / 40.0), k = 1.0 / (q * A);
                return svfG(g, k, 1, float(k * (A * A - 1.0)), 0);
            }
            struct Op   // TPT one pole low pass; G = g / (1 + g)
            {
                float s = 0;
                float lp(const float G, const float x) { const float v = (x - s) * G; const float y = v + s; s = y + v; return y; }
                void flush() { if(std::fabs(s) < 1e-20f) s = 0; }
            };
            inline float opG(const double fs, const double f) { const double g = gOf(fs, f); return float(g / (1.0 + g)); }

            // ---- linear phase oversampling: a Kaiser lowpass at a quarter of the stage's output rate, used as a 2x interpolator and as a 2x decimator ----
            inline double bessel0(const double x)
            {
                double s = 1, t = 1;
                for(int k = 1; k < 40; ++k) { t *= (x * 0.5 / k) * (x * 0.5 / k); s += t; }
                return s;
            }
            inline std::vector<float> kaiser(const int len, const double beta)
            {
                std::vector<double> h(static_cast<size_t>(len), 0.0);
                const int d = (len - 1) / 2;
                double sum = 0;
                for(int i = 0; i < len; ++i)
                {
                    const double n = i - d, r = d ? n / d : 0.0;
                    const double ideal = n == 0 ? 0.5 : std::sin(3.14159265358979323846 * 0.5 * n) / (3.14159265358979323846 * n);
                    h[size_t(i)] = ideal * bessel0(beta * std::sqrt(std::max(0.0, 1.0 - r * r))) / bessel0(beta);
                    sum += h[size_t(i)];
                }
                std::vector<float> o(static_cast<size_t>(len), 0.0f);
                for(int i = 0; i < len; ++i) o[size_t(i)] = float(h[size_t(i)] / sum);
                return o;
            }
            struct Up2
            {
                std::vector<float> h, buf;
                int len = 0, pre = 0;
                void init(const int l, const double beta, const uint32_t maxIn)
                {
                    len = l; h = kaiser(l, beta); for(auto& v : h) v *= 2.0f;
                    pre = (l + 1) / 2; buf.assign(size_t(pre) + maxIn, 0.0f);
                }
                void reset() { std::fill(buf.begin(), buf.end(), 0.0f); }
                void process(const float* in, float* out, const int n)
                {
                    std::memcpy(buf.data() + pre, in, size_t(n) * sizeof(float));
                    const int ke = (len + 1) / 2, ko = (len - 1) / 2;
                    for(int i = 0; i < n; ++i)
                    {
                        const float* x = buf.data() + pre + i;
                        float e = 0, o = 0;
                        for(int k = 0; k < ke; ++k) e += h[size_t(2 * k)] * x[-k];
                        for(int k = 0; k < ko; ++k) o += h[size_t(2 * k + 1)] * x[-k];
                        out[2 * i] = e; out[2 * i + 1] = o;
                    }
                    std::memmove(buf.data(), buf.data() + n, size_t(pre) * sizeof(float));
                }
            };
            struct Down2
            {
                std::vector<float> h, buf;
                int len = 0;
                void init(const int l, const double beta, const uint32_t maxOut)
                {
                    len = l; h = kaiser(l, beta);
                    buf.assign(size_t(l - 1) + size_t(maxOut) * 2, 0.0f);
                }
                void reset() { std::fill(buf.begin(), buf.end(), 0.0f); }
                void process(const float* in, float* out, const int nOut)   // in has 2 x nOut samples
                {
                    const int hist = len - 1, d = hist / 2, nIn = 2 * nOut;
                    std::memcpy(buf.data() + hist, in, size_t(nIn) * sizeof(float));
                    for(int i = 0; i < nOut; ++i)
                    {
                        const float* z = buf.data() + hist + 2 * i - d;   // z[0] is the centre tap's input
                        float acc = h[size_t(d)] * z[0];
                        for(int k = 1; k <= d; ++k) acc += h[size_t(d - k)] * (z[k] + z[-k]);
                        out[i] = acc;
                    }
                    std::memmove(buf.data(), buf.data() + nIn, size_t(hist) * sizeof(float));
                }
            };

            // ---- shapers (double; F is the antiderivative of f) ----
            struct Adaa
            {
                double v0 = 0, F0 = 0; bool primed = false;
                void reset() { primed = false; v0 = 0; F0 = 0; }
                template<class Fn, class FF> double step(const double v, Fn f, FF F)
                {
                    const double F1 = F(v);
                    if(!primed) { primed = true; v0 = 0; F0 = F(0.0); }
                    const double d = v - v0;
                    const double y = std::fabs(d) > 1e-5 ? (F1 - F0) / d : f(0.5 * (v + v0));
                    v0 = v; F0 = F1;
                    return y;
                }
            };
            inline double sigm(const double u) { return u / std::sqrt(1.0 + u * u); }
            inline double sigmF(const double u) { return std::sqrt(1.0 + u * u); }
            // asymmetric soft shaper: positive side level 1, negative side level a
            inline double asymF0(const double u, const double a) { return u >= 0 ? sigm(u) : a * sigm(u / a); }
            inline double asymF1(const double u, const double a) { return u >= 0 ? sigmF(u) - 1.0 : a * a * (sigmF(u / a) - 1.0); }
            // hard clip with a short quadratic knee (a = 0.75 linear up to, then a knee of width 2 (1 - a) to the ceiling 1)
            inline double diode(const double u)
            {
                constexpr double a = 0.75, w = 2.0 * (1.0 - a);
                const double m = std::fabs(u), t = m - a;
                const double v = m <= a ? m : t < w ? a + t - t * t / (2.0 * w) : 1.0;
                return u < 0 ? -v : v;
            }
            inline double diodeF(const double u)
            {
                constexpr double a = 0.75, w = 2.0 * (1.0 - a);
                const double m = std::fabs(u), t = m - a;
                if(m <= a) return m * m * 0.5;
                const double Fa = a * a * 0.5, Fb = Fa + a * w + w * w * 0.5 - w * w / 6.0;
                return t < w ? Fa + a * t + t * t * 0.5 - t * t * t / (6.0 * w) : Fb + (t - w);
            }
            // fuzz: dead zone t, then ramp, clipped at +p / -n
            inline double fuzz(const double v)
            {
                constexpr double t = 0.05;
                if(v >= 0) return v <= t ? 0.0 : std::min(v - t, 1.0);
                return v >= -t ? 0.0 : -std::min(-v - t, 0.55);
            }
            inline double fuzzG(const double m, const double c)   // integral of min(max(m - t, 0), c) from 0 to m
            {
                constexpr double t = 0.05;
                if(m <= t) return 0.0;
                if(m <= t + c) return (m - t) * (m - t) * 0.5;
                return c * c * 0.5 + c * (m - t - c);
            }
            inline double fuzzF(const double v) { return v >= 0 ? fuzzG(v, 1.0) : fuzzG(-v, 0.55); }
            inline constexpr double kFoldLimit = 40.0;   // the Fold model's soft limit (fold units) on the Serial folder's input

            struct Ctl
            {
                float D0 = 1, D1 = 1, lowG0 = 1, lowG1 = 1, comp0 = 1, comp1 = 1, out0 = 1, out1 = 1;
                float blend = 1, invD = 1;
                Svf bell, lr_lp, lr_hp, thump, tone;
                float toneLo = 1, toneHi = 1;
                bool split = false;
            };

            struct Chan
            {
                std::vector<float> dry, pad;
                size_t dryW = 0, padW = 0, padLen = 0;
                SvfS lp1, lp2, hp1, hp2, bell, post, thump, hicut;
                Op hpOp, splitOp, postLp, stackLo, stackHi, toneOp, dc, slewOp;
                Adaa a1, a2;
                foldcore::Folder fold;
                double env = 0, hist = 0, slew = 0;
                Up2 upA, upB, upC;
                Down2 dnA, dnB, dnC;
                void prepare(const uint32_t maxBlock)
                {
                    dry.assign(kLatency, 0.0f); pad.assign(kLatency + 1, 0.0f);
                    upA.init(71, 5.65, kChunk); upB.init(17, 6.5, kChunk * 2); upC.init(9, 4.8, kChunk * 4);
                    dnA.init(71, 5.65, kChunk); dnB.init(17, 6.5, kChunk * 2); dnC.init(9, 4.8, kChunk * 4);
                    (void)maxBlock;
                    reset();
                }
                void resetShaper() { a1.reset(); a2.reset(); fold.reset(); env = 0; hist = 0; slew = 0; }
                void reset()
                {
                    std::fill(dry.begin(), dry.end(), 0.0f); std::fill(pad.begin(), pad.end(), 0.0f); dryW = padW = 0;
                    lp1 = lp2 = hp1 = hp2 = bell = post = thump = hicut = SvfS{};
                    hpOp = splitOp = postLp = stackLo = stackHi = toneOp = dc = slewOp = Op{};
                    resetShaper();
                    upA.reset(); upB.reset(); upC.reset(); dnA.reset(); dnB.reset(); dnC.reset();
                }
            };
        }

        class Overdrive final : public MixProcessor
        {
        public:
            bool prepare(const double rate, const uint32_t maxBlock) override
            {
                if(!(rate > 0)) return false;
                m_rate = rate; m_maxBlock = maxBlock;
                m_alpha = float(1.0 - std::exp(-double(od::kChunk) / (0.020 * rate)));
                m_att = std::exp(-1.0 / (0.005 * rate)); m_rel = std::exp(-1.0 / (0.120 * rate));
                for(auto& c : m_ch) c.prepare(maxBlock);
                for(size_t i = 0; i < odCount; ++i) m_p[i] = overdriveParams[i].def;
                design();
                reset();
                m_snap = true;
                return true;
            }
            void reset() override
            {
                for(auto& c : m_ch) c.reset();
                m_envIn = 0; m_hold = 0; m_off = 0; m_snap = true;
            }
            void setParam(const uint16_t id, const float value) override
            {
                if(id >= odCount || !std::isfinite(value)) return;
                m_p[id] = std::clamp(value, overdriveParams[id].min, overdriveParams[id].max);
                if(id == odModel) { const int mdl = std::clamp(int(m_p[odModel] + 0.5f), 0, omCount - 1); if(mdl != m_model) { m_model = mdl; modelChanged(); } }
            }
            // For `fnaOverdriveTest tune` only: a finite value replaces the whole compensation (dB taken off the driven path), so the table can be solved against the real chain.
            void setCompOverrideDb(const double dB) { m_compOverride = dB; }
            [[nodiscard]] uint32_t latency() const override { return od::kLatency; }
            [[nodiscard]] bool tailActive() const override { return m_hold > 0; }

            // The controls are computed on an absolute grid of 16 frames (m_off counts the frames into the grid), so the result does not depend on how the host splits its blocks.
            void process(float* l, float* r, const uint32_t n) override
            {
                uint32_t pos = 0;
                float peak = 0.0f;
                while(pos < n)
                {
                    if(m_off == 0) m_ct = makeCtl();
                    const uint32_t c = std::min(od::kChunk - m_off, n - pos);
                    float* io[2] = {l + pos, r + pos};
                    for(int ch = 0; ch < 2; ++ch) for(uint32_t i = 0; i < c; ++i) if(!std::isfinite(io[ch][i])) io[ch][i] = 0.0f;
                    for(uint32_t i = 0; i < c; ++i)   // the envelope follower of the input (linked); Focus reads it at the start of each grid step
                    {
                        const double a = std::max(std::fabs(double(io[0][i])), std::fabs(double(io[1][i])));
                        m_envIn = a > m_envIn ? a + m_att * (m_envIn - a) : a + m_rel * (m_envIn - a);
                        peak = std::max(peak, float(a));
                    }
                    for(int ch = 0; ch < 2; ++ch) run(m_ch[ch], io[ch], m_ct, int(c), int(m_off));
                    for(int ch = 0; ch < 2; ++ch) for(uint32_t i = 0; i < c; ++i) peak = std::max(peak, std::fabs(io[ch][i]));
                    m_off = (m_off + c) % od::kChunk;
                    pos += c;
                }
                // under the rest floor nothing is audible: the slow DC blocker tail ends the hold
                if(peak > restFloorMix) m_hold = 512; else m_hold = m_hold > n ? m_hold - n : 0;
            }

        private:
            struct Smooth { float drive = 0, focus = 0, push = 0, low = 0, tone = 0, motion = 0, out = 1, thump = 0, comp = 0; };

            void modelChanged()
            {
                for(auto& c : m_ch) c.resetShaper();
                const int os = od::specs[size_t(m_model)].os;
                const uint32_t lw = os == 2 ? 35 : os == 4 ? 39 : 40;
                for(auto& c : m_ch) { c.padLen = od::kLatency - lw; std::fill(c.pad.begin(), c.pad.end(), 0.0f); c.padW = 0; }
                const auto& s = od::specs[size_t(m_model)];
                m_Gsplit = s.split > 0 ? od::opG(m_rate, s.split) : 0.0f;
                m_Ghp = s.hp > 0 ? od::opG(m_rate, s.hp) : 0.0f;
                m_Glp = s.lpHz > 0 ? od::opG(m_rate, s.lpHz) : 0.0f;
                m_Gstack[0] = od::opG(m_rate, 400.0); m_Gstack[1] = od::opG(m_rate, 1800.0);
                m_postBell = s.bellDb != 0 ? od::svfBell(od::gOf(m_rate, s.bellHz), s.bellDb, s.bellQ) : od::Svf{};
                m_hicut = od::svfLow(od::gOf(m_rate, s.hiCut), 0.70710678);
            }
            void design()
            {
                m_model = std::clamp(int(m_p[odModel] + 0.5f), 0, omCount - 1);
                m_Gtone = od::opG(m_rate, 1000.0);
                m_Gdc = od::opG(m_rate, 2.5);
                modelChanged();
            }
            static double compDb(const int model, const double g)
            {
                const double x = std::clamp(g, 0.0, 64.0) / 4.0;
                const int i = std::min(int(x), od::kTable - 2);
                const double f = x - i;
                return od::compTable[model][i] + (od::compTable[model][i + 1] - od::compTable[model][i]) * f;
            }
            // the level change of the user's pre EQ: the measured change at Push -12 / +12 for this Focus (interpolated on a log axis), scaled by Push / 12
            double pushDb(const double push, const double log2Focus) const
            {
                const double x = std::clamp((log2Focus - std::log2(60.0)) / (std::log2(8000.0) - std::log2(60.0)) * (od::kFocusPoints - 1), 0.0, double(od::kFocusPoints - 1) - 1e-9);
                const int i = int(x);
                const double f = x - i;
                const int side = push < 0 ? 0 : 1;
                return (od::pushTable[m_model][side][i] + (od::pushTable[m_model][side][i + 1] - od::pushTable[m_model][side][i]) * f) * std::fabs(push) / 12.0;
            }
            od::Ctl makeCtl()
            {
                const float a = m_snap ? 1.0f : m_alpha;
                auto glide = [&](float& s, const float t) { s += (t - s) * a; };
                glide(m_s.drive, m_p[odDrive]); glide(m_s.focus, float(std::log2(double(m_p[odFocus])))); glide(m_s.push, m_p[odPush]);
                glide(m_s.low, m_p[odLowKeep]); glide(m_s.tone, m_p[odTone]); glide(m_s.motion, m_p[odMotion]); glide(m_s.out, std::pow(10.0f, m_p[odOutput] * 0.05f));
                glide(m_s.thump, m_p[odLowKeep] > 0.5f ? 3.0f : 0.0f);
                od::Ctl ct;
                const double fs = m_rate;
                const auto& sp = od::specs[size_t(m_model)];
                // Motion: the follower's level (-30 .. 0 dBFS -> 0 .. 1) moves Focus by up to +-3 octaves
                const double lvl = std::clamp((20.0 * std::log10(m_envIn + 1e-9) + 30.0) / 30.0, 0.0, 1.0);
                const double focus = std::clamp(std::exp2(double(m_s.focus) + 3.0 * double(m_s.motion) * 0.01 * lvl), 40.0, std::min(16000.0, 0.45 * fs));
                ct.bell = od::svfBell(od::gOf(fs, focus), m_s.push, 1.41);
                const double D1 = std::pow(10.0, double(m_s.drive) / 20.0);
                const double comp1 = std::isfinite(m_compOverride) ? std::pow(10.0, -m_compOverride / 20.0) : std::pow(10.0, -(compDb(m_model, double(m_s.drive)) + pushDb(double(m_s.push), double(m_s.focus)) + double(od::thumpTable[m_model]) * double(m_s.thump) / 3.0 - double(od::trimTable[m_model]) * std::min(1.0, double(m_s.drive) * 0.25)) / 20.0);
                ct.D0 = m_D; ct.D1 = float(D1); m_D = ct.D1;
                const float lg1 = float(std::pow(D1, double(sp.ratio)));
                ct.lowG0 = m_lowG; ct.lowG1 = lg1; m_lowG = lg1;
                ct.comp0 = m_comp; ct.comp1 = float(comp1); m_comp = ct.comp1;
                ct.out0 = m_outPrev; ct.out1 = m_s.out; m_outPrev = m_s.out;
                if(m_snap) { ct.D0 = ct.D1; ct.lowG0 = ct.lowG1; ct.comp0 = ct.comp1; ct.out0 = ct.out1; }
                ct.blend = float(std::clamp(0.12 + 0.88 * double(m_s.drive) / 36.0, 0.0, 1.0));
                ct.invD = float(1.0 / D1);
                const double gl = od::gOf(fs, std::max(1.0, double(m_s.low)));
                ct.lr_lp = od::svfLow(gl, 0.70710678); ct.lr_hp = od::svfHigh(gl, 0.70710678);
                ct.split = m_p[odLowKeep] > 0.5f;
                ct.thump = od::svfBell(gl, m_s.thump, 1.0);
                ct.toneLo = float(std::pow(10.0, -double(m_s.tone) / 20.0)); ct.toneHi = float(std::pow(10.0, double(m_s.tone) / 20.0));
                m_snap = false;
                return ct;
            }

            void run(od::Chan& ch, float* io, const od::Ctl& ct, const int n, const int off)
            {
                using namespace od;
                const auto& sp = specs[size_t(m_model)];
                float lo[kChunk], u[kChunk], v[kChunk];
                constexpr float inv = 1.0f / float(kChunk);
                for(int i = 0; i < n; ++i)
                {
                    const float x = io[i];
                    const float d = ch.dry[ch.dryW]; ch.dry[ch.dryW] = x; ch.dryW = (ch.dryW + 1) % ch.dry.size();
                    const float lowBand = ch.lp2.tick(ct.lr_lp, ch.lp1.tick(ct.lr_lp, d));
                    const float highBand = ch.hp2.tick(ct.lr_hp, ch.hp1.tick(ct.lr_hp, x));
                    lo[i] = ct.split ? lowBand : 0.0f;
                    float y = ct.split ? highBand : x;
                    if(ch.padLen) { const size_t w = ch.padW; const size_t rd = (w + ch.pad.size() - ch.padLen) % ch.pad.size(); ch.pad[w] = y; ch.padW = (w + 1) % ch.pad.size(); y = ch.pad[rd]; }
                    y = ch.bell.tick(ct.bell, y);
                    if(sp.hp > 0) y -= ch.hpOp.lp(m_Ghp, y);
                    const float t = float(off + i + 1) * inv;
                    const float D = ct.D0 + (ct.D1 - ct.D0) * t;
                    if(sp.split > 0)
                    {
                        const float lp = ch.splitOp.lp(m_Gsplit, y);
                        const float lg = ct.lowG0 + (ct.lowG1 - ct.lowG0) * t;
                        y = lg * lp + D * (y - lp);
                        u[i] = y * (1.0f / kRef);
                    }
                    else u[i] = D * y * (1.0f / kRef);
                }
                // oversample, shape, decimate
                float a2[kChunk * 2], b4[kChunk * 4], c8[kChunk * 8];
                const int os = sp.os;
                int m = n * os;
                float* sh = nullptr;
                ch.upA.process(u, a2, n); sh = a2;
                if(os >= 4) { ch.upB.process(a2, b4, n * 2); sh = b4; }
                if(os >= 8) { ch.upC.process(b4, c8, n * 4); sh = c8; }
                shape(ch, sh, m, ct);
                float d4[kChunk * 4], d2[kChunk * 2];
                if(os >= 8) { ch.dnC.process(c8, d4, n * 4); sh = d4; }
                if(os >= 4) { ch.dnB.process(sh, d2, n * 2); sh = d2; }
                ch.dnA.process(sh, v, n);
                // post filters, thump, tone, high cut, DC blocker, compensation, output
                for(int i = 0; i < n; ++i)
                {
                    float p = v[i] * kRef;
                    if(sp.bellDb != 0) p = ch.post.tick(m_postBell, p);
                    if(sp.lpHz > 0) p = ch.postLp.lp(m_Glp, p);
                    if(sp.stack) p = ch.stackLo.lp(m_Gstack[0], p) + (p - ch.stackHi.lp(m_Gstack[1], p));
                    if(ct.split) p = ch.thump.tick(ct.thump, p);
                    const float tl = ch.toneOp.lp(m_Gtone, p);
                    p = ct.toneLo * tl + ct.toneHi * (p - tl);
                    p = ch.hicut.tick(m_hicut, p);
                    p -= ch.dc.lp(m_Gdc, p);
                    const float t = float(off + i + 1) * inv;
                    const float cg = ct.comp0 + (ct.comp1 - ct.comp0) * t;
                    p *= cg;
                    const float wet = lo[i] + p;
                    io[i] = wet * (ct.out0 + (ct.out1 - ct.out0) * t);
                }
                ch.lp1.flush(); ch.lp2.flush(); ch.hp1.flush(); ch.hp2.flush(); ch.bell.flush(); ch.post.flush(); ch.thump.flush(); ch.hicut.flush();
                ch.hpOp.flush(); ch.splitOp.flush(); ch.postLp.flush(); ch.stackLo.flush(); ch.stackHi.flush(); ch.toneOp.flush(); ch.dc.flush();
            }

            void shape(od::Chan& ch, float* x, const int m, const od::Ctl& ct)
            {
                using namespace od;
                const double fsOs = m_rate * specs[size_t(m_model)].os;
                switch(m_model)
                {
                case omScreamer:   // f(u) = asinh(3 u) / 3: slope 1 at 0, a knee at about 0.3, a logarithmic top that never squares
                    for(int i = 0; i < m; ++i)
                        x[i] = float(ch.a1.step(x[i], [](double v) { return std::asinh(3.0 * v) * (1.0 / 3.0); }, [](double v) { return (v * std::asinh(3.0 * v) - std::sqrt(1.0 + 9.0 * v * v) * (1.0 / 3.0)) * (1.0 / 3.0); }));
                    break;
                case omRodent:
                {
                    // the op-amp's gain-bandwidth: the closed loop bandwidth falls as the gain rises (250 kHz / gain, 20 kHz at most, 600 Hz at least): a rounded, dark top end at high gain
                    const float G = opG(fsOs, std::clamp(250000.0 / double(ct.D1), 600.0, 20000.0));
                    for(int i = 0; i < m; ++i)
                        x[i] = float(ch.a1.step(ch.slewOp.lp(G, x[i]), diode, diodeF));
                    break;
                }
                case omWall:
                    for(int i = 0; i < m; ++i)
                    {
                        const double y1 = ch.a1.step(x[i], sigm, sigmF);
                        x[i] = float(0.25 * ch.a2.step(4.0 * y1, sigm, sigmF));
                    }
                    break;
                case omBlend:
                {
                    const double w = ct.blend, iD = ct.invD;
                    for(int i = 0; i < m; ++i)
                    {
                        const double dirty = ch.a1.step(x[i], [](double v) { return asymF0(v, 0.78); }, [](double v) { return asymF1(v, 0.78); });
                        x[i] = float((1.0 - w) * double(x[i]) * iD + w * dirty);
                    }
                    break;
                }
                case omTube:
                {
                    const double rel = std::exp(-1.0 / (0.040 * fsOs));
                    for(int i = 0; i < m; ++i)
                    {
                        const double a = std::fabs(double(x[i]));
                        ch.env = std::max(a, ch.env * rel);
                        x[i] = float(ch.a1.step(double(x[i]) + 0.35 * ch.env, [](double v) { return asymF0(v, 0.85); }, [](double v) { return asymF1(v, 0.85); }));
                    }
                    break;
                }
                case omTape:
                {
                    const double ah = 1.0 - std::exp(-2.0 * 3.14159265358979323846 * 3000.0 / fsOs);
                    for(int i = 0; i < m; ++i)
                    {
                        const double y = ch.a1.step(double(x[i]) - 0.25 * ch.hist, sigm, sigmF);
                        ch.hist += (y - ch.hist) * ah;
                        x[i] = float(y);
                    }
                    break;
                }
                case omFuzz:
                {
                    const double rel = std::exp(-1.0 / (0.040 * fsOs));
                    for(int i = 0; i < m; ++i)
                    {
                        const double a = std::fabs(double(x[i]));
                        ch.env = std::max(a, ch.env * rel);
                        x[i] = float(ch.a1.step(double(x[i]) + 0.55 * ch.env, fuzz, fuzzF));
                    }
                    break;
                }
                case omFold:
                {
                    // the Serial folder of Fold (fnaMixFoldCore.h, kind 69): u in fold units with a small signal slope of 1, soft-limited to kFoldLimit fold units
                    double in[kChunk * 8], out[kChunk * 8];
                    for(int i = 0; i < m; ++i) in[i] = foldcore::softLimit(double(x[i]) * (1.0 / foldcore::kHalfPi), kFoldLimit);
                    ch.fold.run(foldcore::Serial, in, out, m);
                    for(int i = 0; i < m; ++i) x[i] = float(out[i]);
                    break;
                }
                default: break;
                }
            }

            double m_rate = 44100.0, m_att = 0, m_rel = 0, m_envIn = 0, m_compOverride = std::nan("");
            uint32_t m_maxBlock = 0, m_hold = 0, m_off = 0;
            od::Ctl m_ct;
            float m_alpha = 0.02f;
            std::array<float, odCount> m_p{};
            int m_model = 0;
            Smooth m_s{};
            od::Chan m_ch[2];
            float m_Gsplit = 0, m_Ghp = 0, m_Glp = 0, m_Gtone = 0, m_Gdc = 0, m_Gstack[2] = {0, 0};
            od::Svf m_postBell, m_hicut;
            float m_D = 1, m_lowG = 1, m_comp = 1, m_outPrev = 1;
            bool m_snap = true;
        };
    }
}
