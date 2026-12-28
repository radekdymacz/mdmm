#pragma once
// Fold: an insert kind (id 69, key "ins-fold"), a drastic wave folder. Our own code, first principles (Radek, 2026-11-06, after the Overdrive's Fold model: "not drastic
// enough. Should be more drastic folding on itself"; the idea of a wave folder shaper, written here from scratch). Eight knobs:
//   Drive     0 .. 60 dB into the folder (an aligned hit at -10 dBFS sits at 0.6 fold units at 0 dB); at the top it folds over many times.
//   Shape     Sine, Triangle, Serial, Rectify, Wrap (engine/fnaMixFoldCore.h).
//   Bias      an offset before the folder, +-1 fold unit: even harmonics and folds that lean to one side; at +-100 a small signal sits on the folder's peak and comes
//             out an octave up. The static offset it would put on the output is taken off at once (no DC step), a 15 Hz DC blocker takes the rest.
//   Feedback  the folded output goes back into the folder's input ("folding on itself") through a very short delay tuned to the input's pitch: a pitch tracker
//             (a 900 Hz low pass, a Schmitt trigger at +-30 % of its peak, the time between rising crossings, interpolated to a fraction of a frame) gives the period;
//             the delay is the period divided by the smallest whole number that brings it under 10 ms (so every echo lands on a harmonic), 0.1 ms at least; without a
//             pitch (noise, a drum) it wanders with the crossings. Positive adds the echo, negative subtracts it. The amount is Feedback x (2.5 fold units + half
//             the folder's input amplitude), so it pulls the folds around at every Drive, at most what keeps the loop's band inside the shape's fold rate limit:
//             chaotic and screaming at the top. The loop runs at the oversampled rate (a 7 kHz low pass and a 20 Hz high pass inside it) and is bounded by the
//             folder (|y| <= 1); so it ends when the input ends, the loop gain follows the input level (full above -50 dBFS on the aligned scale, 0 at -70 dBFS).
//   Focus     the pre EQ: a +12 dB bell (Q 0.7, about two octaves) at Focus (60 Hz .. 8 kHz) before the folder, and a -6 dB bell at the same place behind it: the band at
//             Focus folds first and hardest, the EQ change it leaves is half of it.
//   Damp      a 12 dB per octave low pass behind the folder, 18 kHz at 0 down to 800 Hz at 100 %: tames the fizz.
//   Motion    an envelope follower of the input (attack 2 ms, release 120 ms, -40 .. -10 dBFS mapped to 0 .. 1) drives Drive (+-30 dB) and Bias (+-0.5): positive
//             opens the folds when it plays hard, negative when it plays soft.
//   Output    -12 .. +12 dB, after the level compensation.
// The Mix is the slot's generic Mix row (ProcessorSlot keeps the dry signal delayed by latency(), so a half mix never combs).
// Level compensation: an automatic gain that keeps the output's level at the input's: the energy of both (linked stereo, the input's delayed by the latency, an 80 ms
// one pole on the squares) gives sqrt(Ein / Eout), at most +12 dB and at least -30 dB, recomputed every 16 frames and ramped; so Drive, Shape, Bias, Feedback,
// Focus and Damp change the character, not the loudness. When the input stops, the gain falls with it, so a screaming loop never outlives its input.
// Anti-aliasing: 8x oversampling (the Overdrive's linear phase Kaiser stages, 71 / 17 / 9 taps), ADAA on the folder, and a fold index limit: the drive is turned
// down where the folder's input would pass the shape's amplitude limit or sweep the folds faster than its fold rate limit (held 26 ms peaks, so a steady tone
// gets a steady gain). Latency: 40 frames (0.9 ms at 44.1 kHz).
// Real time: no allocation, lock or file in process(); every buffer (the feedback lines at the oversampled rate) is sized in prepare(); the controls glide (20 ms) and
// are recomputed on an absolute grid of 16 frames (the result does not depend on how the host splits its blocks); the folder maths is double, without libm per sample.
// Gain staging: folding depends on the level, so the kind sits in the LevelAligned pair; every level above is on the aligned scale (a hit peaks near -10 dBFS there).
#include "fnaMixFoldCore.h"
#include "fnaMixOverdrive.h"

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
        inline constexpr uint16_t kindInsertFold = 69;

        enum FoldParam : uint16_t { fdDrive, fdShape, fdBias, fdFeedback, fdFocus, fdDamp, fdMotion, fdOutput, fdCount };   // 8 knobs: an insert stores at most eight

        inline constexpr std::array<ParamSpec, fdCount> foldParams{{
            {fdDrive,    "fddrive",    0,    60,   24.1f,  0.0f, ParamSpec::Db},
            {fdShape,    "fdshape",    0,    4,    0.0f,   0.0f, ParamSpec::Step},
            {fdBias,     "fdbias",     -100, 100,  0.0f,   0.0f, ParamSpec::Lin},
            {fdFeedback, "fdfeedback", -100, 100,  0.0f,   0.0f, ParamSpec::Lin},
            {fdFocus,    "fdfocus",    60,   8000, 1000.0f, 0.0f, ParamSpec::Log},
            {fdDamp,     "fddamp",     0,    100,  25.2f,  0.0f, ParamSpec::Lin},
            {fdMotion,   "fdmotion",   -100, 100,  0.0f,   0.0f, ParamSpec::Lin},
            {fdOutput,   "fdoutput",   -12,  12,   0.0f,   0.0f, ParamSpec::Db},
        }};

        namespace fd
        {
            inline constexpr uint32_t kChunk = 16;
            inline constexpr uint32_t kLatency = 40;     // the 8x Kaiser pair (od::Up2 / od::Down2 at 71 / 17 / 9 taps)
            inline constexpr int kOs = 8;
            inline constexpr float kRef = 0.5f;          // fold units per aligned sample at Drive 0: a hit at -10 dBFS (0.3) sits at 0.6, just before the first fold
            inline constexpr double kLimit[foldcore::ShapeCount] = {100.0, 100.0, 300.0, 70.0, 100.0};   // the soft limit of the folder's input per shape (fold units)
            inline constexpr double kFoldRate[foldcore::ShapeCount] = {100000.0, 60000.0, 20000.0, 60000.0, 12000.0};   // the most folds per second each shape may make (Hz)
            inline constexpr double kFoldPeriod[foldcore::ShapeCount] = {4.0, 4.0, 25.3, 2.0, 2.0};   // the shape's period in fold units (Serial: its first stage's)
            inline constexpr double kFbMax = 2.5;        // the feedback at +-100 % (fold units)
            inline constexpr double kMaxDelayS = 0.010, kMinDelayS = 0.0001;

            struct Chan
            {
                od::Up2 upA, upB, upC;
                od::Down2 dnA, dnB, dnC;
                od::SvfS pre, post, damp1;
                double dc = 0;                       // the DC blocker's one pole state (double: 15 Hz at the base rate)
                foldcore::Folder fold;
                std::vector<float> line;             // the feedback line at the oversampled rate (power of two)
                uint32_t mask = 0, w = 0;
                double loopLp = 0, loopHp = 0;
                void prepare(const double osRate)
                {
                    upA.init(71, 5.65, kChunk); upB.init(17, 6.5, kChunk * 2); upC.init(9, 4.8, kChunk * 4);
                    dnA.init(71, 5.65, kChunk); dnB.init(17, 6.5, kChunk * 2); dnC.init(9, 4.8, kChunk * 4);
                    uint32_t n = 1;
                    while(n < uint32_t(osRate * kMaxDelayS * 1.05) + 8) n <<= 1;
                    line.assign(n, 0.0f); mask = n - 1;
                    reset();
                }
                void reset()
                {
                    upA.reset(); upB.reset(); upC.reset(); dnA.reset(); dnB.reset(); dnC.reset();
                    pre = post = damp1 = od::SvfS{};
                    dc = 0; fold.reset();
                    std::fill(line.begin(), line.end(), 0.0f); w = 0; loopLp = loopHp = 0;
                }
            };
            struct Ctl
            {
                float D0 = 1, D1 = 1, B0 = 0, B1 = 0, off0 = 0, off1 = 0, F0 = 0, F1 = 0, g0 = 1, g1 = 1, d0 = 100, d1 = 100;   // drive, bias, the bias offset, feedback, gain, delay (os frames), start and end of the chunk
                od::Svf pre, post, damp;
                double limit = 20, slew = 1;   // the folder input's amplitude limit (fold units) and its slope limit (fold units per oversampled frame)
            };
        }

        class Fold final : public MixProcessor
        {
        public:
            bool prepare(const double rate, const uint32_t maxBlock) override
            {
                if(!(rate > 0)) return false;
                m_rate = rate; m_osRate = rate * fd::kOs;
                (void)maxBlock;
                m_alpha = float(1.0 - std::exp(-double(fd::kChunk) / (0.020 * rate)));
                m_att = std::exp(-1.0 / (0.002 * rate)); m_rel = std::exp(-1.0 / (0.120 * rate));
                m_eA = std::exp(-1.0 / (0.080 * rate));
                m_relU = std::exp(-1.0 / (0.030 * m_osRate));
                m_blockLen = std::max<uint32_t>(1, uint32_t(std::lround(0.00145 * m_osRate)));
                m_trLp = od::svfLow(od::gOf(rate, 900.0), 0.70710678);
                m_trRel = std::exp(-1.0 / (0.050 * rate));
                m_dcA = 1.0 - std::exp(-2.0 * foldcore::kPi * 15.0 / rate);
                m_loopLpA = 1.0 - std::exp(-2.0 * foldcore::kPi * 7000.0 / m_osRate);
                m_loopHpA = 1.0 - std::exp(-2.0 * foldcore::kPi * 20.0 / m_osRate);
                m_delayA = 1.0 - std::exp(-double(fd::kChunk) / (0.005 * rate));
                m_sub = std::clamp(int(fd::kMinDelayS * m_osRate) - 2, 1, 32);   // the folder's piece: shorter than the shortest feedback delay
                for(auto& c : m_ch) c.prepare(m_osRate);
                for(size_t i = 0; i < fdCount; ++i) m_p[i] = foldParams[i].def;
                reset();
                return true;
            }
            void reset() override
            {
                for(auto& c : m_ch) c.reset();
                m_envIn = 0; m_amp = 0; std::fill(std::begin(m_eLine), std::end(m_eLine), 0.0); m_eLinePos = 0; m_ringPos = 0; m_blockPos = 0; for(int k = 0; k < 2; ++k) { m_env[k] = m_blockMax[k] = m_held[k] = m_prev[k] = 0; std::fill(std::begin(m_ring[k]), std::end(m_ring[k]), 0.0); } m_eIn = 0; m_eOut = 0; m_hold = 0; m_off = 0; m_snap = true;
                m_trS = od::SvfS{}; m_trEnv = 0; m_trHigh = false; m_trPrev = 0; m_trSince = 0; m_trFirst = true;
                m_period = 0.004 * m_rate; m_logDelay = std::log(0.004 * m_osRate);
            }
            void setParam(const uint16_t id, const float value) override
            {
                if(id >= fdCount || !std::isfinite(value)) return;
                m_p[id] = std::clamp(value, foldParams[id].min, foldParams[id].max);
                if(id == fdShape) { const int s = std::clamp(int(m_p[fdShape] + 0.5f), 0, foldcore::ShapeCount - 1); if(s != m_shape) { m_shape = s; for(auto& c : m_ch) c.fold.reset(); } }
            }
            [[nodiscard]] uint32_t latency() const override { return fd::kLatency; }
            [[nodiscard]] double feedbackDelayMs() const { return 1000.0 * double(m_d) / m_osRate; }   // tests: the feedback delay the pitch tracker set
            [[nodiscard]] bool tailActive() const override { return m_hold > 0; }

            void process(float* l, float* r, const uint32_t n) override
            {
                uint32_t pos = 0;
                float peak = 0.0f;
                while(pos < n)
                {
                    if(m_off == 0) m_ct = makeCtl();
                    const uint32_t c = std::min(fd::kChunk - m_off, n - pos);
                    float* io[2] = {l + pos, r + pos};
                    for(int ch = 0; ch < 2; ++ch) for(uint32_t i = 0; i < c; ++i) if(!std::isfinite(io[ch][i])) io[ch][i] = 0.0f;
                    for(uint32_t i = 0; i < c; ++i)   // the linked followers of the input: Motion's level, the feedback gate, the input energy, the pitch tracker
                    {
                        const double a = double(io[0][i]), b = double(io[1][i]);
                        const double m = std::max(std::fabs(a), std::fabs(b));
                        m_envIn = m > m_envIn ? m + m_att * (m_envIn - m) : m + m_rel * (m_envIn - m);
                        // the input energy, delayed by the latency so it lines up with the folded output it is compared with (else an onset would see the input
                        // rise 40 frames before the output and the gain would jump up)
                        const double eNow = 0.5 * (a * a + b * b), eThen = m_eLine[m_eLinePos];
                        m_eLine[m_eLinePos] = eNow; m_eLinePos = (m_eLinePos + 1) % fd::kLatency;
                        m_eIn = eThen + m_eA * (m_eIn - eThen);
                        track(float(0.5 * (a + b)));
                        peak = std::max(peak, float(m));
                    }
                    for(int ch = 0; ch < 2; ++ch) driveIn(m_ch[ch], io[ch], m_u[ch], m_c8[ch], int(c), int(m_off));
                    limitIndex(int(c) * fd::kOs);
                    for(int ch = 0; ch < 2; ++ch) run(m_ch[ch], m_c8[ch], m_wet[ch], int(c), int(m_off));
                    // the level compensation: the energy of the folded signal before the gain, then the gain ramped over the chunk
                    constexpr float inv = 1.0f / float(fd::kChunk);
                    for(uint32_t i = 0; i < c; ++i)
                    {
                        const double a = double(m_wet[0][i]), b = double(m_wet[1][i]);
                        const double e = 0.5 * (a * a + b * b);
                        m_eOut = e + m_eA * (m_eOut - e);
                        const float g = m_ct.g0 + (m_ct.g1 - m_ct.g0) * float(m_off + i + 1) * inv;
                        io[0][i] = m_wet[0][i] * g; io[1][i] = m_wet[1][i] * g;
                        peak = std::max(peak, std::max(std::fabs(io[0][i]), std::fabs(io[1][i])));
                    }
                    m_off = (m_off + c) % fd::kChunk;
                    pos += c;
                }
                if(peak > restFloorMix) m_hold = 2048; else m_hold = m_hold > n ? m_hold - n : 0;
            }

        private:
            struct Smooth { float drive = 0, bias = 0, fb = 0, focus = 0, damp = 0, motion = 0, out = 1; };

            // the pitch tracker (base rate, the mono input): a period from the time between rising Schmitt crossings
            void track(const float x)
            {
                const double y = double(m_trS.tick(m_trLp, x));
                const double ay = std::fabs(y);
                m_trEnv = ay > m_trEnv ? ay : ay + m_trRel * (m_trEnv - ay);
                m_trSince += 1.0;
                const double thr = 0.3 * m_trEnv;
                if(m_trEnv > 1e-4)
                {
                    if(!m_trHigh && y > thr)
                    {
                        const double frac = (y - thr) / std::max(y - m_trPrev, 1e-12);   // how far past the threshold the crossing happened, in frames
                        const double since = m_trSince - std::clamp(frac, 0.0, 1.0);
                        if(!m_trFirst && since > 0.0005 * m_rate && since < 0.040 * m_rate) m_period = since;
                        m_trFirst = false; m_trSince = std::clamp(frac, 0.0, 1.0); m_trHigh = true;
                    }
                    else if(m_trHigh && y < -thr) m_trHigh = false;
                }
                m_trPrev = y;
                if(m_trSince > 0.1 * m_rate) { m_trFirst = true; m_trSince = 0.1 * m_rate; }
            }

            fd::Ctl makeCtl()
            {
                const float a = m_snap ? 1.0f : m_alpha;
                auto glide = [&](float& s, const float t) { s += (t - s) * a; };
                glide(m_s.drive, m_p[fdDrive]); glide(m_s.bias, m_p[fdBias] * 0.01f); glide(m_s.fb, m_p[fdFeedback] * 0.01f);
                glide(m_s.focus, float(std::log2(double(m_p[fdFocus])))); glide(m_s.damp, m_p[fdDamp] * 0.01f); glide(m_s.motion, m_p[fdMotion] * 0.01f);
                glide(m_s.out, std::pow(10.0f, m_p[fdOutput] * 0.05f));
                fd::Ctl ct;
                const double fs = m_rate;
                const double lvlDb = 20.0 * std::log10(m_envIn + 1e-9);
                const double lvl = std::clamp((lvlDb + 40.0) / 30.0, 0.0, 1.0);
                const double driveDb = std::clamp(double(m_s.drive) + 30.0 * double(m_s.motion) * lvl, 0.0, 72.0);
                const double D1 = std::pow(10.0, driveDb / 20.0) / double(fd::kRef);
                const double B1 = std::clamp(double(m_s.bias) + 0.5 * double(m_s.motion) * lvl, -1.0, 1.0);
                ct.limit = fd::kLimit[m_shape];
                ct.slew = fd::kFoldRate[m_shape] / m_osRate * fd::kFoldPeriod[m_shape];   // a fold rate of R folds per second is a slope of R x the shape's period
                const double off1 = foldcore::plain(m_shape, foldcore::softLimit(B1, 3.0 * ct.limit));
                // the feedback gate: full above -50 dBFS, falling to 0 at -70 dBFS (linear in dB), so the loop dies with the input
                const double gate = std::clamp((lvlDb + 70.0) / 20.0, 0.0, 1.0);
                // the feedback grows with the folding: 2.5 fold units plus half the folder's input amplitude, so it still pulls the folds around at the top; at most
                // what keeps the loop's 7 kHz band inside the shape's fold rate limit (the echo must not sweep the folds faster than the drive may)
                const double fbCap = 0.8 * ct.slew / (2.0 * foldcore::kPi * 7000.0 / m_osRate);
                const double F1 = double(m_s.fb) * std::min(fd::kFbMax + 0.5 * m_amp, fbCap) * gate;
                // the delay: the tracked period over the smallest whole number that brings it under 10 ms
                double T = m_period / fs;
                if(T > fd::kMaxDelayS) T /= std::ceil(T / fd::kMaxDelayS);
                T = std::clamp(T, fd::kMinDelayS, fd::kMaxDelayS);
                m_logDelay += (std::log(T * m_osRate) - m_logDelay) * (m_snap ? 1.0 : m_delayA);
                const double d1 = std::exp(m_logDelay);
                // the level compensation from the energies so far
                const double g1 = std::clamp(std::sqrt((m_eIn + 1e-14) / (m_eOut + 1e-14)), 0.0316, 3.98);
                const double focus = std::clamp(std::exp2(double(m_s.focus)), 40.0, std::min(16000.0, 0.45 * fs));
                const double gF = od::gOf(fs, focus);
                ct.pre = od::svfBell(gF, 12.0, 0.7);
                ct.post = od::svfBell(gF, -6.0, 0.7);
                ct.damp = od::svfLow(od::gOf(fs, 18000.0 * std::pow(800.0 / 18000.0, double(m_s.damp))), 0.70710678);
                ct.D0 = m_D; ct.D1 = float(D1); m_D = ct.D1;
                ct.B0 = m_B; ct.B1 = float(B1); m_B = ct.B1;
                ct.off0 = m_offB; ct.off1 = float(off1); m_offB = ct.off1;
                ct.F0 = m_F; ct.F1 = float(F1); m_F = ct.F1;
                ct.g0 = m_g; ct.g1 = float(g1) * m_s.out; m_g = ct.g1;
                ct.d0 = m_d; ct.d1 = float(d1); m_d = ct.d1;
                if(m_snap) { ct.D0 = ct.D1; ct.B0 = ct.B1; ct.off0 = ct.off1; ct.F0 = ct.F1; ct.g0 = ct.g1; ct.d0 = ct.d1; }
                m_snap = false;
                return ct;
            }

            // the pre EQ, the drive and the 8x upsampling of one channel
            void driveIn(fd::Chan& ch, const float* io, float* u, float* c8, const int n, const int off)
            {
                const fd::Ctl& ct = m_ct;
                constexpr float inv = 1.0f / float(fd::kChunk);
                for(int i = 0; i < n; ++i)
                {
                    const float t = float(off + i + 1) * inv;
                    const float D = ct.D0 + (ct.D1 - ct.D0) * t;
                    u[i] = ch.pre.tick(ct.pre, io[i]) * D;
                }
                float a2[fd::kChunk * 2], b4[fd::kChunk * 4];
                ch.upA.process(u, a2, n);
                ch.upB.process(a2, b4, n * 2);
                ch.upC.process(b4, c8, n * 4);
            }
            // The fold index limit (linked, at the oversampled rate): the peak of the driven signal and the peak of its slope over the last 26 ms (held maxima, so a steady
            // tone gets a steady gain: no ripple, no sidebands; they rise at once and fall with a 30 ms release) turn the drive down where the folder's input would pass the
            // shape's amplitude limit, or would sweep through the folds faster than the shape's fold rate limit (the folds of a high note would land past the oversampled band).
            // So the wave keeps its shape (no squared edges), the fold count stops at the limit, and a high note gets fewer folds than a low one.
            void limitIndex(const int m)
            {
                const double L = m_ct.limit, S = m_ct.slew;
                for(int i = 0; i < m; ++i)
                {
                    const double x0 = double(m_c8[0][i]), x1 = double(m_c8[1][i]);
                    const double a = std::max(std::fabs(x0), std::fabs(x1));
                    const double sl = std::max(std::fabs(x0 - m_prev[0]), std::fabs(x1 - m_prev[1]));
                    m_prev[0] = x0; m_prev[1] = x1;
                    m_blockMax[0] = std::max(m_blockMax[0], a); m_blockMax[1] = std::max(m_blockMax[1], sl);
                    if(++m_blockPos >= m_blockLen)
                    {
                        for(int k = 0; k < 2; ++k)
                        {
                            m_ring[k][m_ringPos] = m_blockMax[k]; m_blockMax[k] = 0;
                            m_held[k] = 0; for(const double x : m_ring[k]) m_held[k] = std::max(m_held[k], x);
                        }
                        m_ringPos = (m_ringPos + 1) % kRing; m_blockPos = 0;
                    }
                    for(int k = 0; k < 2; ++k)
                    {
                        const double target = std::max(m_held[k], m_blockMax[k]);
                        m_env[k] = target > m_env[k] ? target : target + m_relU * (m_env[k] - target);
                    }
                    const double g = std::min(L / std::max(m_env[0], L), S / std::max(m_env[1], S));
                    m_c8[0][i] = float(x0 * g); m_c8[1][i] = float(x1 * g);
                    m_amp = m_env[0] * g;
                }
            }
            void run(fd::Chan& ch, float* c8, float* wet, const int n, const int off)
            {
                using namespace fd;
                const fd::Ctl& ct = m_ct;
                float v[kChunk];
                const int m = n * kOs;
                const double invM = 1.0 / double(kChunk * kOs), base = double(off * kOs);
                // in pieces no longer than the shortest feedback delay, so every echo a piece reads was written before it: the folder's input for the piece first
                // (the loop filters run sample by sample), then the folder over the piece in one go (fnaMixFoldCore.h: passes the processor can overlap)
                for(int at = 0; at < m; at += m_sub)
                {
                    const int len = std::min(m_sub, m - at);
                    double vin[32], y[32];
                    for(int k = 0; k < len; ++k)
                    {
                        const int i = at + k;
                        const double t = (base + double(i + 1)) * invM;
                        const double B = ct.B0 + (ct.B1 - ct.B0) * t, F = ct.F0 + (ct.F1 - ct.F0) * t;
                        double fb = 0;
                        if(F != 0.0)
                        {
                            const double d = ct.d0 + (ct.d1 - ct.d0) * t;
                            const double rp = double(ch.w + uint32_t(k)) - d;
                            const double fl = foldcore::fastFloor(rp);
                            const uint32_t i0 = uint32_t(int64_t(fl)) & ch.mask, i1 = (i0 + 1) & ch.mask;
                            const double fr = rp - fl;
                            const double e = double(ch.line[i0]) + (double(ch.line[i1]) - double(ch.line[i0])) * fr;
                            ch.loopLp += (e - ch.loopLp) * m_loopLpA;
                            ch.loopHp += (ch.loopLp - ch.loopHp) * m_loopHpA;
                            fb = F * (ch.loopLp - ch.loopHp);
                        }
                        vin[k] = foldcore::softLimit(double(c8[i]) + B + fb, 3.0 * ct.limit);   // a safety net only: the index limit keeps the drive under it
                    }
                    ch.fold.run(m_shape, vin, y, len);
                    for(int k = 0; k < len; ++k)
                    {
                        const int i = at + k;
                        const double t = (base + double(i + 1)) * invM;
                        const float o = float(y[k] - (ct.off0 + (ct.off1 - ct.off0) * t));
                        ch.line[ch.w] = o; ch.w = (ch.w + 1) & ch.mask;
                        c8[i] = o;
                    }
                }
                float d4[kChunk * 4], d2[kChunk * 2];
                ch.dnC.process(c8, d4, n * 4);
                ch.dnB.process(d4, d2, n * 2);
                ch.dnA.process(d2, v, n);
                for(int i = 0; i < n; ++i)
                {
                    float p = ch.post.tick(ct.post, v[i] * kRef);
                    p = ch.damp1.tick(ct.damp, p);
                    ch.dc += (double(p) - ch.dc) * m_dcA;
                    p = float(double(p) - ch.dc);
                    wet[i] = p;
                }
                ch.pre.flush(); ch.post.flush(); ch.damp1.flush();
                if(std::fabs(ch.loopLp) < 1e-20) ch.loopLp = 0;
                if(std::fabs(ch.loopHp) < 1e-20) ch.loopHp = 0;
            }

            double m_rate = 44100.0, m_osRate = 352800.0, m_att = 0, m_rel = 0, m_eA = 0, m_envIn = 0, m_eIn = 0, m_eOut = 0;
            double m_dcA = 0, m_loopLpA = 0, m_loopHpA = 0, m_delayA = 0, m_logDelay = 0, m_period = 176;
            od::Svf m_trLp; od::SvfS m_trS; double m_trEnv = 0, m_trRel = 0, m_trPrev = 0, m_trSince = 0; bool m_trHigh = false, m_trFirst = true;
            float m_wet[2][fd::kChunk] = {}, m_u[2][fd::kChunk] = {}, m_c8[2][fd::kChunk * fd::kOs] = {};
            double m_eLine[fd::kLatency] = {}; uint32_t m_eLinePos = 0;
            double m_amp = 0;   // the folder input's amplitude after the index limit (fold units)
            double m_relU = 0, m_env[2] = {}, m_blockMax[2] = {}, m_held[2] = {}, m_prev[2] = {};
            static constexpr int kRing = 18;
            double m_ring[2][kRing] = {};
            int m_ringPos = 0; uint32_t m_blockPos = 0, m_blockLen = 64;
            uint32_t m_hold = 0, m_off = 0;
            int m_sub = 32;
            fd::Ctl m_ct;
            float m_alpha = 0.02f;
            std::array<float, fdCount> m_p{};
            int m_shape = 0;
            Smooth m_s{};
            fd::Chan m_ch[2];
            float m_D = 1, m_B = 0, m_offB = 0, m_F = 0, m_g = 1, m_d = 100;
            bool m_snap = true;
        };
    }
}
