#pragma once
// Drive Rack: an insert kind (id 71, key "ins-driverack", web "driverack"). Our own code, first principles (Radek, 2026-11-06: "replicate its controls and ideas, rather than
// simple fuzz / tube": a multi-stage distortion rack with routings, a feedback loop with a compressor in it, and its own modulation). The idea only, no code or numbers of any product.
//
//   in -> [Drive, the Tone tilt] -> 4x oversampled (the Overdrive's Kaiser stages, 71 + 17 taps) -> the Routing of up to three Stages, the Feedback loop and the Compressor ->
//         [Color: the mirrored tilt] -> DC blocker -> Output gain -> hard clip at 1.0 (still at 4x) -> decimation (whose ripple can lift a clipped wave's peak above 1.0, at most by the filter's L1 gain, under 2). The slot's Mix row is the dry / wet (dry delayed by latency()).
//
//   Routing (7): Single (Stage 1), Serial (Blend: Stage 1 alone .. Stage 1 then 2), Parallel (Blend: Stage 1 .. Stage 2), Multi Band (Linkwitz-Riley 4 splits at Low split and
//   High split: Stage 1 the lows, 2 the mids, 3 the highs; the low band runs through the high split's all-pass so the three bands sum flat), Mid Side (Stage 1 the mid, Stage 2 the
//   side: a mono input stays mono), Feedback (Stage 1 the input, Stage 2 the fed-back signal), Delay (Stage 2 plays Stage 1's delayed signal; Feedback sets how much of Stage 2
//   goes round again).
//   A Stage: On, Shaper (12), Amount (what the shaper does: input gain for the curves, bits, blend or noise for the others), Bias (a DC shift in front of the curve, the shift
//   itself taken off after it, so silence stays silence), Filter (Off, Low, Band, High, Notch, Peak, Morph, Comb, Resample, Smear) after the shaper or, with Filter first, before
//   it; Freq, Res, Morph (Peak: the boost or cut; Morph: Low -> Band -> High -> Notch; Comb: the sign of its feedback; Resample: jitter; Smear: the number of all-pass sections, 2 .. 24, and Res spreads their corners),
//   Level. Shapers: Soft (a sine up to its peaks), Clip (hard), Bits (2 .. 12 bits), Diode (a knee, the negative side at 0.6), Tube (asymmetric), Half and Full (rectifiers,
//   Amount blends them in), Poly (2nd and 3rd harmonic polynomials after a soft limit), Fractal (three nested sines), Fold (a triangle fold, soft-limited to about three folds),
//   Noise (the signal times 1 + noise: silence stays silent), Shards (the curve cut into hashed segments, some run backwards). Soft, Clip, Diode, Tube, Half, Full and Fold use
//   first order antiderivative anti-aliasing (ADAA) on top of the oversampling; Bits, Poly, Fractal, Noise and Shards are oversampled only.
//   Every curve works at a reference level of 2.0 (u = x k / 2, out x 2), so Drive 0 and a small Amount leave a hot bus alone.
//   Level: each stage takes off the measured level change of its shaper at its Drive and Amount (compTable, written by `fnaDriveRackTest tune` on the gain test's pink noise), so
//   Drive and Amount change the character more than the loudness.
//   Feedback: Time mode (Time ms, Sync, Triplet, Dotted, Note: the loop delay is one period of the Note, so the loop rings at that pitch), Feedback (loop gain, at most 0.97),
//   Invert, Gate (after the input stops, the loop keeps ringing for 8 s x (1 - Gate)^2, then fades (a time constant of 10 .. 100 ms): every tail ends), a band-pass in the loop (Loop freq, Loop width;
//   width 100 % = no filter), a soft limit at 4.0. The delay line runs at the 4x rate; every read is at least one chunk (64 samples at 4x) behind the write, so the loop is
//   processed in blocks and the result does not depend on how the host splits its blocks.
//   Compressor: Compress 0 .. 100 % (threshold 0 .. -30 dB, ratio 1 .. 10, attack 1 ms, release 150 ms; Low cut: the detector hears above 150 Hz). Its gain applies to the
//   output and to what goes back into the loop, so a loud input pulls the feedback down.
//   Modulation (control rate, every 16 frames): LFO 1 and 2 (Sine, Triangle, Square, Up, Down; Free rate or a tempo division; Morph skews the cycle; Smooth rounds it), an
//   envelope follower (Attack, Hold, Release, Threshold, gain, band Freq / Width), Noise (Smooth, Wander, Steps, Brown; Rate, Smooth; a fixed-seed generator) and a matrix of
//   4 sources x 8 targets (Drive, Amount 1, Bias 1, Freq 1, Amount 2, Bias 2, Freq 2, Feedback), each cell -100 .. +100 %, times Mod amount.
//
// Parameters: 103 knob rows. The first eight (Drive, Tone, Amount 1, Bias 1, Freq 1, Blend, Feedback, Output) are the macro knobs the Mod 1 .. 4 node slots reach; the rest is
// the extended block (docs/MIXER.md section 3, "Macro knobs and the extended block"), set by the same command and stored in the same insert `p` object.
// Real time: everything is sized in prepare() (the delay lines: 1 s at the 4x rate; the comb lines: 1 / 20 Hz at the 4x rate); process() allocates nothing and takes no lock;
// the controls glide (20 ms) and are recomputed on an absolute grid of 16 frames; gains ramp inside the grid step. Latency 39 frames (the 4x Kaiser pair).
// Gain staging: a distortion depends on the level, so the kind sits in the LevelAligned pair (a hit near -10 dBFS on the aligned scale).
#include "fnaMixOverdrive.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindInsertDriveRack = 71;

        namespace dr
        {
            enum Id : uint16_t
            {
                Drive, Tone, AAmt, ABias, AFreq, Blend, FbAmt, Out,          // the macro knobs (node slots)
                ToneFreq, Color, Route, XLo, XHi,
                AOn, AShape, AFilt, ARes, AMorph, APre, ALevel,
                BOn, BShape, BAmt, BBias, BFilt, BFreq, BRes, BMorph, BPre, BLevel,
                COn, CShape, CAmt, CBias, CFilt, CFreq, CRes, CMorph, CPre, CLevel,
                FbMode, FbTime, FbSync, FbNote, FbInv, FbGate, FbFreq, FbWidth,
                Comp, CompHp,
                LaShape, LaRate, LaSync, LaMorph, LaSmooth,
                LbShape, LbRate, LbSync, LbMorph, LbSmooth,
                EnAtk, EnHold, EnRel, EnThr, EnGain, EnFreq, EnWidth,
                NzType, NzRate, NzSmooth,
                ModAmt,
                Matrix,                                                      // 4 sources (LFO 1, LFO 2, Env, Noise) x 8 targets, source major
                Count = Matrix + 32
            };
            struct StageIds { uint16_t on, shape, amt, bias, filt, freq, res, morph, pre, level; };
            inline constexpr StageIds stageIds[3] = {
                {AOn, AShape, AAmt, ABias, AFilt, AFreq, ARes, AMorph, APre, ALevel},
                {BOn, BShape, BAmt, BBias, BFilt, BFreq, BRes, BMorph, BPre, BLevel},
                {COn, CShape, CAmt, CBias, CFilt, CFreq, CRes, CMorph, CPre, CLevel}};
            enum Shape : int { shSoft, shClip, shBits, shDiode, shTube, shHalf, shFull, shPoly, shFractal, shFold, shNoise, shShards, shCount };
            enum Filt : int { fOff, fLow, fBand, fHigh, fNotch, fPeak, fMorph, fComb, fResample, fSmear, fCount };
            enum RouteMode : int { rSingle, rSerial, rParallel, rMulti, rMidSide, rFeedback, rDelay, rCount };
            enum Target : int { tDrive, tAmt1, tBias1, tFreq1, tAmt2, tBias2, tFreq2, tFeedback, tCount };
            inline constexpr int kSources = 4;
        }

        inline constexpr std::array<ParamSpec, dr::Count> driveRackParams{{
                {0, "drdrive", 0, 36, 0, 0.0f, ParamSpec::Db},   // Drive
                {1, "drtone", -12, 12, 0, 0.0f, ParamSpec::Db},   // Tone
                {2, "draamt", 0, 100, 30, 0.0f, ParamSpec::Lin},   // Amount 1
                {3, "drabias", -100, 100, 0, 0.0f, ParamSpec::Lin},   // Bias 1
                {4, "drafreq", 20, 20000, 1004, 0.0f, ParamSpec::Log},   // Freq 1
                {5, "drblend", 0, 100, 50, 0.0f, ParamSpec::Lin},   // Blend
                {6, "drfbamt", 0, 100, 0, 0.0f, ParamSpec::Lin},   // Feedback
                {7, "drout", -12, 12, 0, 0.0f, ParamSpec::Db},   // Output
                {8, "drtonef", 100, 10000, 1018, 0.0f, ParamSpec::Log},   // Tone freq
                {9, "drcolor", 0, 1, 0, 0.0f, ParamSpec::Step},   // Color
                {10, "drroute", 0, 6, 0, 0.0f, ParamSpec::Step},   // Routing
                {11, "drxlo", 40, 2000, 254, 0.0f, ParamSpec::Log},   // Low split
                {12, "drxhi", 500, 12000, 2480, 0.0f, ParamSpec::Log},   // High split
                {13, "draon", 0, 1, 1, 0.0f, ParamSpec::Step},   // On 1
                {14, "drashape", 0, 11, 4, 0.0f, ParamSpec::Step},   // Shaper 1
                {15, "drafilt", 0, 9, 0, 0.0f, ParamSpec::Step},   // Filter 1
                {16, "drares", 0, 100, 20, 0.0f, ParamSpec::Lin},   // Res 1
                {17, "dramorph", -100, 100, 0, 0.0f, ParamSpec::Lin},   // Morph 1
                {18, "drapre", 0, 1, 0, 0.0f, ParamSpec::Step},   // Filter first 1
                {19, "dralevel", -12, 12, 0, 0.0f, ParamSpec::Db},   // Level 1
                {20, "drbon", 0, 1, 1, 0.0f, ParamSpec::Step},   // On 2
                {21, "drbshape", 0, 11, 0, 0.0f, ParamSpec::Step},   // Shaper 2
                {22, "drbamt", 0, 100, 30, 0.0f, ParamSpec::Lin},   // Amount 2
                {23, "drbbias", -100, 100, 0, 0.0f, ParamSpec::Lin},   // Bias 2
                {24, "drbfilt", 0, 9, 0, 0.0f, ParamSpec::Step},   // Filter 2
                {25, "drbfreq", 20, 20000, 1004, 0.0f, ParamSpec::Log},   // Freq 2
                {26, "drbres", 0, 100, 20, 0.0f, ParamSpec::Lin},   // Res 2
                {27, "drbmorph", -100, 100, 0, 0.0f, ParamSpec::Lin},   // Morph 2
                {28, "drbpre", 0, 1, 0, 0.0f, ParamSpec::Step},   // Filter first 2
                {29, "drblevel", -12, 12, 0, 0.0f, ParamSpec::Db},   // Level 2
                {30, "drcon", 0, 1, 1, 0.0f, ParamSpec::Step},   // On 3
                {31, "drcshape", 0, 11, 1, 0.0f, ParamSpec::Step},   // Shaper 3
                {32, "drcamt", 0, 100, 30, 0.0f, ParamSpec::Lin},   // Amount 3
                {33, "drcbias", -100, 100, 0, 0.0f, ParamSpec::Lin},   // Bias 3
                {34, "drcfilt", 0, 9, 0, 0.0f, ParamSpec::Step},   // Filter 3
                {35, "drcfreq", 20, 20000, 1004, 0.0f, ParamSpec::Log},   // Freq 3
                {36, "drcres", 0, 100, 20, 0.0f, ParamSpec::Lin},   // Res 3
                {37, "drcmorph", -100, 100, 0, 0.0f, ParamSpec::Lin},   // Morph 3
                {38, "drcpre", 0, 1, 0, 0.0f, ParamSpec::Step},   // Filter first 3
                {39, "drclevel", -12, 12, 0, 0.0f, ParamSpec::Db},   // Level 3
                {40, "drfbmode", 0, 4, 0, 0.0f, ParamSpec::Step},   // Time mode
                {41, "drfbtime", 1, 1000, 255, 0.0f, ParamSpec::Lin},   // Time
                {42, "drfbsync", 0, 6, 3, 0.0f, ParamSpec::Step},   // Division
                {43, "drfbnote", 24, 96, 57, 0.0f, ParamSpec::Lin},   // Note
                {44, "drfbinv", 0, 1, 0, 0.0f, ParamSpec::Step},   // Invert
                {45, "drfbgate", 0, 100, 0, 0.0f, ParamSpec::Lin},   // Gate
                {46, "drfbfreq", 40, 12000, 1015, 0.0f, ParamSpec::Log},   // Loop freq
                {47, "drfbwidth", 0, 100, 100, 0.0f, ParamSpec::Lin},   // Loop width
                {48, "drcomp", 0, 100, 0, 0.0f, ParamSpec::Lin},   // Compress
                {49, "drcomphp", 0, 1, 0, 0.0f, ParamSpec::Step},   // Low cut
                {50, "drlashape", 0, 4, 0, 0.0f, ParamSpec::Step},   // LFO 1 wave
                {51, "drlarate", 0.1, 40, 1, 0.0f, ParamSpec::Log},   // LFO 1 rate
                {52, "drlasync", 0, 8, 0, 0.0f, ParamSpec::Step},   // LFO 1 sync
                {53, "drlamorph", -100, 100, 0, 0.0f, ParamSpec::Lin},   // LFO 1 morph
                {54, "drlasmooth", 0, 100, 0, 0.0f, ParamSpec::Lin},   // LFO 1 smooth
                {55, "drlbshape", 0, 4, 1, 0.0f, ParamSpec::Step},   // LFO 2 wave
                {56, "drlbrate", 0.1, 40, 0.3, 0.0f, ParamSpec::Log},   // LFO 2 rate
                {57, "drlbsync", 0, 8, 0, 0.0f, ParamSpec::Step},   // LFO 2 sync
                {58, "drlbmorph", -100, 100, 0, 0.0f, ParamSpec::Lin},   // LFO 2 morph
                {59, "drlbsmooth", 0, 100, 0, 0.0f, ParamSpec::Lin},   // LFO 2 smooth
                {60, "drenatk", 0.1, 100, 5, 0.0f, ParamSpec::Log},   // Attack
                {61, "drenhold", 0, 500, 0, 0.0f, ParamSpec::Lin},   // Hold
                {62, "drenrel", 5, 2000, 149, 0.0f, ParamSpec::Log},   // Release
                {63, "drenthr", -60, 0, -40, 0.0f, ParamSpec::Db},   // Threshold
                {64, "drengain", -24, 24, 0, 0.0f, ParamSpec::Db},   // Env gain
                {65, "drenfreq", 40, 12000, 1015, 0.0f, ParamSpec::Log},   // Env freq
                {66, "drenwidth", 0, 100, 100, 0.0f, ParamSpec::Lin},   // Env width
                {67, "drnztype", 0, 3, 0, 0.0f, ParamSpec::Step},   // Noise
                {68, "drnzrate", 0.1, 40, 1, 0.0f, ParamSpec::Log},   // Noise rate
                {69, "drnzsmooth", 0, 100, 0, 0.0f, ParamSpec::Lin},   // Noise smooth
                {70, "drmodamt", 0, 100, 100, 0.0f, ParamSpec::Lin},   // Mod amount
                {71, "drmaa", -100, 100, 0, 0.0f, ParamSpec::Lin},   // LFO 1 to Drive
                {72, "drmab", -100, 100, 0, 0.0f, ParamSpec::Lin},   // LFO 1 to Amount 1
                {73, "drmac", -100, 100, 0, 0.0f, ParamSpec::Lin},   // LFO 1 to Bias 1
                {74, "drmad", -100, 100, 0, 0.0f, ParamSpec::Lin},   // LFO 1 to Freq 1
                {75, "drmae", -100, 100, 0, 0.0f, ParamSpec::Lin},   // LFO 1 to Amount 2
                {76, "drmaf", -100, 100, 0, 0.0f, ParamSpec::Lin},   // LFO 1 to Bias 2
                {77, "drmag", -100, 100, 0, 0.0f, ParamSpec::Lin},   // LFO 1 to Freq 2
                {78, "drmah", -100, 100, 0, 0.0f, ParamSpec::Lin},   // LFO 1 to Feedback
                {79, "drmba", -100, 100, 0, 0.0f, ParamSpec::Lin},   // LFO 2 to Drive
                {80, "drmbb", -100, 100, 0, 0.0f, ParamSpec::Lin},   // LFO 2 to Amount 1
                {81, "drmbc", -100, 100, 0, 0.0f, ParamSpec::Lin},   // LFO 2 to Bias 1
                {82, "drmbd", -100, 100, 0, 0.0f, ParamSpec::Lin},   // LFO 2 to Freq 1
                {83, "drmbe", -100, 100, 0, 0.0f, ParamSpec::Lin},   // LFO 2 to Amount 2
                {84, "drmbf", -100, 100, 0, 0.0f, ParamSpec::Lin},   // LFO 2 to Bias 2
                {85, "drmbg", -100, 100, 0, 0.0f, ParamSpec::Lin},   // LFO 2 to Freq 2
                {86, "drmbh", -100, 100, 0, 0.0f, ParamSpec::Lin},   // LFO 2 to Feedback
                {87, "drmca", -100, 100, 0, 0.0f, ParamSpec::Lin},   // Env to Drive
                {88, "drmcb", -100, 100, 0, 0.0f, ParamSpec::Lin},   // Env to Amount 1
                {89, "drmcc", -100, 100, 0, 0.0f, ParamSpec::Lin},   // Env to Bias 1
                {90, "drmcd", -100, 100, 0, 0.0f, ParamSpec::Lin},   // Env to Freq 1
                {91, "drmce", -100, 100, 0, 0.0f, ParamSpec::Lin},   // Env to Amount 2
                {92, "drmcf", -100, 100, 0, 0.0f, ParamSpec::Lin},   // Env to Bias 2
                {93, "drmcg", -100, 100, 0, 0.0f, ParamSpec::Lin},   // Env to Freq 2
                {94, "drmch", -100, 100, 0, 0.0f, ParamSpec::Lin},   // Env to Feedback
                {95, "drmda", -100, 100, 0, 0.0f, ParamSpec::Lin},   // Noise to Drive
                {96, "drmdb", -100, 100, 0, 0.0f, ParamSpec::Lin},   // Noise to Amount 1
                {97, "drmdc", -100, 100, 0, 0.0f, ParamSpec::Lin},   // Noise to Bias 1
                {98, "drmdd", -100, 100, 0, 0.0f, ParamSpec::Lin},   // Noise to Freq 1
                {99, "drmde", -100, 100, 0, 0.0f, ParamSpec::Lin},   // Noise to Amount 2
                {100, "drmdf", -100, 100, 0, 0.0f, ParamSpec::Lin},   // Noise to Bias 2
                {101, "drmdg", -100, 100, 0, 0.0f, ParamSpec::Lin},   // Noise to Freq 2
                {102, "drmdh", -100, 100, 0, 0.0f, ParamSpec::Lin},   // Noise to Feedback
        }};

        namespace dr
        {
            inline constexpr uint32_t kChunk = 16;            // control grid (frames at the host rate)
            inline constexpr uint32_t kOs = 4;
            inline constexpr uint32_t kChunkOs = kChunk * kOs;
            inline constexpr uint32_t kLatency = 39;          // the 4x Kaiser pair (71 + 17 taps up, 17 + 71 down)
            inline constexpr int kSmearMax = 24;
            inline constexpr double kPi = 3.14159265358979323846;
            inline constexpr float kFbCap = 0.97f;            // the largest loop gain
            inline constexpr float kFbLimit = 4.0f;           // the loop's soft limit
            inline constexpr float kRef = 2.0f;               // the curves' reference level: u = x k / kRef, out x kRef (Drive 0 and a small Amount leave a hot bus alone; a hit at -10 dBFS on the aligned scale meets the knee at about +12 dB of Drive and Amount)
            inline constexpr int kDrivePts = 7, kAmtPts = 11; // compTable: Drive 0 .. 36 dB in 6 dB steps x Amount 0 .. 100 % in 10 % steps
            // the input gain each shaper's Amount gives (dB at 100 %); 0 = Amount does something else (bits, blend, noise)
            inline constexpr float kAmtDb[shCount] = {30, 36, 0, 36, 30, 0, 0, 12, 12, 36, 0, 12};
#include "fnaMixDriveRackComp.inc"

            struct Rng   // xorshift32, uniform -1 .. 1; a fixed seed so two renders are equal
            {
                uint32_t s = 0x2545F491u;
                void seed(const uint32_t v) { s = v ? v : 1u; }
                float next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return float(int32_t(s)) * (1.0f / 2147483648.0f); }
            };
            inline float hash01(const int32_t v)
            {
                uint32_t x = uint32_t(v) * 0x9E3779B1u; x ^= x >> 15; x *= 0x85EBCA77u; x ^= x >> 13; x *= 0xC2B2AE3Du; x ^= x >> 16;
                return float(x & 0xffffffu) * (1.0f / 16777216.0f);
            }

            // ---- shaper curves (double); F is the antiderivative of f, for ADAA ----
            inline double softF0(const double u) { return u >= kPi * 0.5 ? 1.0 : u <= -kPi * 0.5 ? -1.0 : std::sin(u); }
            inline double softF1(const double u) { const double a = std::fabs(u); return a < kPi * 0.5 ? 1.0 - std::cos(u) : 1.0 + (a - kPi * 0.5); }
            inline double clipF0(const double u) { return std::clamp(u, -1.0, 1.0); }
            inline double clipF1(const double u) { const double a = std::fabs(u); return a <= 1.0 ? 0.5 * u * u : a - 0.5; }
            inline constexpr double kDiodeNeg = 0.6;
            inline double diodeF0(const double u) { return u >= 0 ? od::diode(u) : kDiodeNeg * od::diode(u / kDiodeNeg); }
            inline double diodeF1(const double u) { return u >= 0 ? od::diodeF(u) : kDiodeNeg * kDiodeNeg * od::diodeF(u / kDiodeNeg); }
            inline double tubeF0(const double u) { return od::asymF0(u, 0.7); }
            inline double tubeF1(const double u) { return od::asymF1(u, 0.7); }
            inline double triF0(const double u) { double t = std::fmod(u + 1.0, 4.0); if(t < 0) t += 4.0; return t <= 2.0 ? t - 1.0 : 3.0 - t; }
            inline double triF1(const double u) { double t = std::fmod(u + 1.0, 4.0); if(t < 0) t += 4.0; return t <= 2.0 ? 0.5 * t * t - t : 3.0 * (t - 2.0) - 0.5 * (t * t - 4.0); }
            inline double foldLimit(const double u) { return u / std::sqrt(1.0 + (u / 12.0) * (u / 12.0)); }   // about three folds at the most

            struct StageCtl
            {
                bool on = true, pre = false, driven = true;
                int shape = shTube, filt = fOff;
                float k0 = 1, k1 = 1, c0 = 1, c1 = 1, l0 = 1, l1 = 1;
                double a = 0, bias = 0, fb = 0;     // Amount 0..1, the bias, f(bias)
                double bitsQ = 2048, fracG = 1;
                float shardM = 3;
                od::Svf svf;
                int apN = 0;
                float apA[kSmearMax] = {};   // Smear: first order all-pass coefficients
                float combD = 1, combFb = 0, combNorm = 1;
                double rsStep = 0; float rsSmooth = 1, rsJit = 0;
            };
            struct StageSt
            {
                od::Adaa adaa;
                od::SvfS svf;
                float apx[kSmearMax] = {}, apy[kSmearMax] = {};
                float* comb = nullptr; uint32_t combLen = 0, combW = 0;
                double rsPh = 0; float rsHeld = 0, rsOut = 0;
                Rng rng;
                void reset()
                {
                    adaa.reset(); svf = od::SvfS{}; std::fill(apx, apx + kSmearMax, 0.0f); std::fill(apy, apy + kSmearMax, 0.0f);
                    if(comb) std::fill(comb, comb + combLen, 0.0f);
                    combW = 0; rsPh = 0; rsHeld = rsOut = 0; rng.seed(0x1234567u);
                }
            };
            struct Chan
            {
                od::Up2 upA, upB; od::Down2 dnA, dnB;
                od::Op tilt, colorOp, dc, compHp;
                od::SvfS fbBp;
                od::SvfS xlLp1, xlLp2, xlHp1, xlHp2, xhLp1, xhLp2, xhHp1, xhHp2, xhAp;
                std::vector<float> dl;   // the feedback delay line (4x rate)
                void prepare(const uint32_t len)
                {
                    upA.init(71, 5.65, kChunk); upB.init(17, 6.5, kChunk * 2);
                    dnA.init(71, 5.65, kChunk); dnB.init(17, 6.5, kChunk * 2);
                    dl.assign(len, 0.0f);
                }
                void reset()
                {
                    upA.reset(); upB.reset(); dnA.reset(); dnB.reset();
                    tilt = colorOp = dc = compHp = od::Op{};
                    fbBp = xlLp1 = xlLp2 = xlHp1 = xlHp2 = xhLp1 = xhLp2 = xhHp1 = xhHp2 = xhAp = od::SvfS{};
                    std::fill(dl.begin(), dl.end(), 0.0f);
                }
            };
        }

        class DriveRack final : public MixProcessor
        {
        public:
            bool prepare(const double rate, const uint32_t maxBlock) override
            {
                if(!(rate > 0)) return false;
                m_rate = rate; m_fs4 = rate * dr::kOs; (void)maxBlock;
                m_alpha = float(1.0 - std::exp(-double(dr::kChunk) / (0.020 * rate)));
                m_dlLen = uint32_t(std::ceil(m_fs4 * 1.0)) + dr::kChunkOs + 8;
                for(auto& c : m_ch) c.prepare(m_dlLen);
                m_combLen = uint32_t(std::ceil(m_fs4 / 20.0)) + 8;
                m_combMem.assign(size_t(m_combLen) * 6, 0.0f);
                for(int s = 0; s < 3; ++s) for(int c = 0; c < 2; ++c) { auto& st = m_st[s][c]; st.comb = m_combMem.data() + size_t(s * 2 + c) * m_combLen; st.combLen = m_combLen; }
                for(size_t i = 0; i < dr::Count; ++i) m_p[i] = driveRackParams[i].def;
                reset();
                return true;
            }
            void reset() override
            {
                for(auto& c : m_ch) c.reset();
                for(auto& row : m_st) for(auto& s : row) s.reset();
                m_off = 0; m_snap = true; m_hold = 0; m_sinceLoud = 1u << 30; m_dw = 0;
                m_envMod = 0; m_envHoldLeft = 0; m_envBp = od::SvfS{}; m_gateEnv = 0; m_silent = 0; m_gate = 1; m_gatePrev = 1;
                m_compEnv = 0; m_compG = 1;
                m_lfoPh[0] = m_lfoPh[1] = 0; m_lfoOut[0] = m_lfoOut[1] = 0;
                m_nzPh = 0; m_nzPrev = 0; m_nzNext = 0; m_nzVal = 0; m_nzOut = 0; m_modRng.seed(0x51ED270Bu);
                m_nzNext = m_modRng.next();
                for(auto& s : m_src) s = 0;
                m_shapeSeen[0] = m_shapeSeen[1] = m_shapeSeen[2] = -1;
                m_D0 = m_D1 = 0; m_fb0 = m_fb1 = 0; m_out0 = m_out1 = 1;
            }
            void setParam(const uint16_t id, const float value) override
            {
                if(id >= dr::Count || !std::isfinite(value)) return;
                m_p[id] = std::clamp(value, driveRackParams[id].min, driveRackParams[id].max);
            }
            void setTempo(const double bpm) override { if(bpm > 0 && std::isfinite(bpm)) m_bpm = bpm; }
            [[nodiscard]] uint32_t latency() const override { return dr::kLatency; }
            [[nodiscard]] bool tailActive() const override { return m_hold > 0; }
            [[nodiscard]] bool pending() const override { return m_loopOn && m_sinceLoud < m_dlFrames + 2 * dr::kChunk; }
            [[nodiscard]] float gainReduction() const override { return m_grMin; }
            [[nodiscard]] bool stereo() const override { return int(m_p[dr::Route] + 0.5f) == dr::rMidSide; }
            // For `fnaDriveRackTest tune` only: true = every stage runs without its level compensation (the table is measured against this).
            void setCompBypass(const bool on) { m_compBypass = on; }
            // For the tests: the modulation sources of the last control step (LFO 1, LFO 2, Env, Noise).
            [[nodiscard]] float source(const int i) const { return i >= 0 && i < dr::kSources ? m_src[size_t(i)] : 0.0f; }

            void process(float* l, float* r, const uint32_t n) override
            {
                uint32_t pos = 0;
                float peak = 0.0f;
                m_grMin = 1.0f;
                while(pos < n)
                {
                    if(m_off == 0) control();
                    const uint32_t c = std::min(dr::kChunk - m_off, n - pos);
                    float* io[2] = {l + pos, r + pos};
                    for(int ch = 0; ch < 2; ++ch) for(uint32_t i = 0; i < c; ++i) if(!std::isfinite(io[ch][i])) io[ch][i] = 0.0f;
                    followers(io[0], io[1], c);
                    run4x(io, c);
                    for(int ch = 0; ch < 2; ++ch) for(uint32_t i = 0; i < c; ++i) peak = std::max(peak, std::fabs(io[ch][i]));
                    m_off = (m_off + c) % dr::kChunk;
                    pos += c;
                }
                const uint32_t tail = 512 + (m_loopOn ? m_dlFrames : 0);
                if(peak > restFloorMix) m_hold = tail; else m_hold = m_hold > n ? m_hold - n : 0;
            }

        private:
            // ---- control (every 16 frames on an absolute grid) ----
            static bool isLog(const uint16_t id) { return driveRackParams[id].taper == ParamSpec::Log; }
            static bool isStep(const uint16_t id) { return driveRackParams[id].taper == ParamSpec::Step; }
            int choice(const uint16_t id) const { return int(std::lround(m_p[id])); }
            double compDb(const int shape, const double driveDb, const double amt) const
            {
                if(m_compBypass) return 0.0;
                const double x = std::clamp(driveDb / 6.0, 0.0, double(dr::kDrivePts - 1) - 1e-9), y = std::clamp(amt / 10.0, 0.0, double(dr::kAmtPts - 1) - 1e-9);
                const int i = int(x), j = int(y);
                const double fx = x - i, fy = y - j;
                const auto& t = dr::compTable[shape];
                const double a = t[i][j] + (t[i][j + 1] - t[i][j]) * fy, b = t[i + 1][j] + (t[i + 1][j + 1] - t[i + 1][j]) * fy;
                return a + (b - a) * fx;
            }
            static double shapeAt(const int shape, const double u, const double a, const double bitsQ, const double fracG, const float shardM)
            {
                using namespace dr;
                switch(shape)
                {
                case shSoft: return softF0(u);
                case shClip: return clipF0(u);
                case shBits: { const double v = std::clamp(u, -1.0, 1.0); return std::nearbyint(v * bitsQ) / bitsQ; }
                case shDiode: return diodeF0(u);
                case shTube: return tubeF0(u);
                case shHalf: return u + a * std::fabs(u);
                case shFull: return (1.0 - a) * u + a * std::fabs(u);
                case shPoly: { const double v = softF0(u); return v + a * (0.6 * (4.0 * v * v * v - 3.0 * v) + 0.8 * v * v); }
                case shFractal: { const double v1 = std::sin(u / std::sqrt(1.0 + (u / 3.0) * (u / 3.0))); const double v2 = std::sin(fracG * v1); return std::sin(fracG * v2); }
                case shFold: return triF0(foldLimit(u));
                case shShards:
                {
                    const double v = softF0(u), s = v * shardM, seg = std::floor(s), fr = s - seg;
                    const float h = hash01(int32_t(seg) + 7919);
                    const double ys = (seg + (h < 0.5f ? fr : 1.0 - fr) + 0.3 * (double(hash01(int32_t(seg) + 104729)) - 0.5)) / shardM;
                    return v + a * (ys - v);
                }
                default: return u;   // Noise is not a curve of u
                }
            }
            void control()
            {
                using namespace dr;
                const float al = m_snap ? 1.0f : m_alpha;
                for(uint16_t id = 0; id < Count; ++id)
                {
                    if(isStep(id)) { m_g[id] = m_p[id]; continue; }
                    const float t = isLog(id) ? float(std::log2(std::max(1e-6, double(m_p[id])))) : m_p[id];
                    m_g[id] = m_snap ? t : m_g[id] + (t - m_g[id]) * al;
                }
                const double dt = double(kChunk) / m_rate;
                const auto lg = [this](const uint16_t id) { return std::exp2(double(m_g[id])); };
                // sources
                static constexpr double divBeats[9] = {0, 16, 8, 4, 2, 1, 0.5, 0.25, 0.125};
                for(int k = 0; k < 2; ++k)
                {
                    const uint16_t base = k ? LbShape : LaShape;
                    const int sync = std::clamp(choice(uint16_t(base + 2)), 0, 8);
                    const double hz = sync == 0 ? lg(uint16_t(base + 1)) : m_bpm / 60.0 / divBeats[sync];
                    m_lfoPh[k] += hz * dt; m_lfoPh[k] -= std::floor(m_lfoPh[k]);
                    const double w = 0.5 + 0.45 * double(m_g[base + 3]) * 0.01, p = m_lfoPh[k];
                    const double q = p < w ? 0.5 * p / w : 0.5 + 0.5 * (p - w) / (1.0 - w);
                    double v = 0;
                    switch(std::clamp(choice(base), 0, 4))
                    {
                    case 0: v = std::sin(2.0 * kPi * q); break;
                    case 1: v = q < 0.25 ? 4.0 * q : q < 0.75 ? 2.0 - 4.0 * q : 4.0 * q - 4.0; break;
                    case 2: v = q < 0.5 ? 1.0 : -1.0; break;
                    case 3: v = 2.0 * q - 1.0; break;
                    default: v = 1.0 - 2.0 * q; break;
                    }
                    const double sm = double(m_g[base + 4]) * 0.01;
                    const double ka = sm <= 0 ? 1.0 : 1.0 - std::exp(-dt / (0.002 + 0.25 * sm * sm));
                    m_lfoOut[k] += float((v - m_lfoOut[k]) * (m_snap ? 1.0 : ka));
                    m_src[size_t(k)] = m_lfoOut[k];
                }
                {   // the envelope follower's level (followers() runs it per frame)
                    const double lvl = 20.0 * std::log10(m_envMod + 1e-9);
                    const double norm = std::clamp((lvl - double(m_g[EnThr])) / 24.0, 0.0, 1.0) * std::pow(10.0, double(m_g[EnGain]) / 20.0);
                    m_src[2] = float(std::min(1.0, norm));
                }
                {   // noise
                    const double hz = lg(NzRate);
                    m_nzPh += hz * dt;
                    const int type = std::clamp(choice(NzType), 0, 3);
                    while(m_nzPh >= 1.0) { m_nzPh -= 1.0; m_nzPrev = m_nzNext; m_nzNext = m_modRng.next(); }
                    switch(type)
                    {
                    case 0: { const double t = m_nzPh, s = t * t * (3.0 - 2.0 * t); m_nzVal = float(m_nzPrev + (m_nzNext - m_nzPrev) * s); break; }
                    case 1: { m_nzVal += m_modRng.next() * float(0.6 * std::sqrt(hz * dt)); if(m_nzVal > 1) m_nzVal = 2 - m_nzVal; if(m_nzVal < -1) m_nzVal = -2 - m_nzVal; break; }
                    case 2: m_nzVal = m_nzPrev; break;
                    default: { const double leak = std::min(1.0, hz * dt * 0.5); m_nzVal = float(std::clamp(double(m_nzVal) * (1.0 - leak) + double(m_modRng.next()) * std::sqrt(hz * dt) * 0.8, -1.0, 1.0)); break; }
                    }
                    const double sm = double(m_g[NzSmooth]) * 0.01;
                    const double ka = sm <= 0 ? 1.0 : 1.0 - std::exp(-dt / (0.002 + 0.5 * sm * sm));
                    m_nzOut += float((m_nzVal - m_nzOut) * (m_snap ? 1.0 : ka));
                    m_src[3] = m_nzOut;
                }
                // the matrix
                double mod[tCount] = {};
                const double depth = double(m_g[ModAmt]) * 0.01;
                if(depth > 0)
                    for(int s = 0; s < kSources; ++s)
                        for(int t = 0; t < tCount; ++t)
                        {
                            const float cell = m_g[Matrix + s * tCount + t];
                            if(cell != 0.0f) mod[t] += depth * double(cell) * 0.01 * double(m_src[size_t(s)]);
                        }
                const double driveDb = std::clamp(double(m_g[Drive]) + 24.0 * mod[tDrive], 0.0, 36.0);
                m_route = std::clamp(choice(Route), 0, rCount - 1);
                // stages
                const bool drivenOf[rCount][3] = {{true, false, false}, {true, false, false}, {true, true, false}, {true, true, true}, {true, true, false}, {true, false, false}, {true, false, false}};
                for(int s = 0; s < 3; ++s)
                {
                    const auto& id = stageIds[s];
                    auto& c = m_sc[s];
                    const double amt = std::clamp(double(m_g[id.amt]) + 100.0 * (s == 0 ? mod[tAmt1] : s == 1 ? mod[tAmt2] : 0.0), 0.0, 100.0);
                    const double bias = std::clamp(double(m_g[id.bias]) + 100.0 * (s == 0 ? mod[tBias1] : s == 1 ? mod[tBias2] : 0.0), -100.0, 100.0);
                    const double freq = std::clamp(std::exp2(double(m_g[id.freq]) + 4.0 * (s == 0 ? mod[tFreq1] : s == 1 ? mod[tFreq2] : 0.0)), 20.0, std::min(20000.0, 0.45 * m_fs4));
                    c.on = choice(id.on) != 0;
                    c.pre = choice(id.pre) != 0;
                    c.driven = drivenOf[m_route][s];
                    c.shape = std::clamp(choice(id.shape), 0, shCount - 1);
                    if(c.shape != m_shapeSeen[s]) { m_shapeSeen[s] = c.shape; for(auto& st : m_st[s]) st.adaa.reset(); }
                    c.filt = std::clamp(choice(id.filt), 0, fCount - 1);
                    c.a = amt * 0.01;
                    const double dIn = c.driven ? driveDb : 0.0;
                    const float k1 = float(std::pow(10.0, (dIn + double(kAmtDb[c.shape]) * c.a) / 20.0)) / kRef;
                    const float c1 = float(std::pow(10.0, compDb(c.shape, dIn, amt) / 20.0)) * kRef;
                    const float l1 = float(std::pow(10.0, double(m_g[id.level]) / 20.0));
                    c.k0 = m_snap ? k1 : c.k1; c.k1 = k1;
                    c.c0 = m_snap ? c1 : c.c1; c.c1 = c1;
                    c.l0 = m_snap ? l1 : c.l1; c.l1 = l1;
                    c.bias = bias * 0.01;
                    c.bitsQ = std::exp2(11.0 - 10.0 * c.a);
                    c.fracG = 1.2 + 1.0 * c.a;
                    c.shardM = float(3.0 + 13.0 * c.a);
                    c.fb = c.shape == shNoise ? 0.0 : shapeAt(c.shape, c.bias, c.a, c.bitsQ, c.fracG, c.shardM);
                    // the filter
                    const double res = double(m_g[id.res]) * 0.01, morph = double(m_g[id.morph]) * 0.01;
                    const double q = 0.6 * std::pow(30.0, res), k = 1.0 / q, g = od::gOf(m_fs4, freq);
                    switch(c.filt)
                    {
                    case fLow: c.svf = od::svfG(g, k, 0, 0, 1); break;
                    case fBand: c.svf = od::svfG(g, k, 0, float(k), 0); break;
                    case fHigh: c.svf = od::svfG(g, k, 1, float(-k), -1); break;
                    case fNotch: c.svf = od::svfG(g, k, 1, float(-k), 0); break;
                    case fPeak: c.svf = od::svfBell(g, 18.0 * morph, q); break;
                    case fMorph:
                    {
                        const double p = std::clamp((morph + 1.0) * 1.5, 0.0, 3.0);
                        static constexpr double mx[4][3] = {{0, 0, 1}, {0, 1, 0}, {1, -1, -1}, {1, -1, 0}};   // Low, Band, High, Notch (m1 in units of k)
                        const int i = std::min(int(p), 2); const double f = p - i;
                        const double m0 = mx[i][0] + (mx[i + 1][0] - mx[i][0]) * f, m1 = mx[i][1] + (mx[i + 1][1] - mx[i][1]) * f, m2 = mx[i][2] + (mx[i + 1][2] - mx[i][2]) * f;
                        c.svf = od::svfG(g, k, float(m0), float(m1 * k), float(m2));
                        break;
                    }
                    case fComb:
                    {
                        c.combD = float(std::clamp(m_fs4 / freq, 1.0, double(m_combLen - 4)));
                        const double fbk = 0.97 * res * (morph < 0 ? -1.0 : 1.0);
                        c.combFb = float(fbk); c.combNorm = float(std::sqrt(1.0 - fbk * fbk));
                        break;
                    }
                    case fResample:
                        c.rsStep = freq / m_fs4; c.rsSmooth = float(1.0 - 0.98 * res); c.rsJit = float(std::fabs(morph) * 0.5);
                        break;
                    case fSmear:
                    {
                        // 2 .. 24 first order all-pass sections; Res spreads their corners over +-2 octaves around Freq (0: all at Freq, the sharpest chirp)
                        c.apN = std::clamp(int(std::lround(2.0 + 22.0 * (morph + 1.0) * 0.5)), 2, kSmearMax);
                        for(int i = 0; i < c.apN; ++i)
                        {
                            const double spread = c.apN > 1 ? (double(i) / double(c.apN - 1) - 0.5) * 4.0 * res : 0.0;
                            const double t = std::tan(kPi * std::clamp(freq * std::exp2(spread), 10.0, 0.45 * m_fs4) / m_fs4);
                            c.apA[i] = float((t - 1.0) / (t + 1.0));
                        }
                        break;
                    }
                    default: break;
                    }
                }
                // tone tilt, color, crossovers
                const double tone = double(m_g[Tone]);
                m_toneOn = std::fabs(tone) > 1e-6;
                m_toneLo = float(std::pow(10.0, -tone / 40.0)); m_toneHi = float(std::pow(10.0, tone / 40.0));
                m_Gtilt = od::opG(m_fs4, std::exp2(double(m_g[ToneFreq])));
                m_color = choice(Color) != 0 && m_toneOn;
                const double lo = std::exp2(double(m_g[XLo])), hi = std::max(lo * 1.5, std::exp2(double(m_g[XHi])));
                const double gl = od::gOf(m_fs4, lo), gh = od::gOf(m_fs4, hi), kq = std::sqrt(2.0);
                m_xlLp = od::svfLow(gl, 0.70710678); m_xlHp = od::svfHigh(gl, 0.70710678);
                m_xhLp = od::svfLow(gh, 0.70710678); m_xhHp = od::svfHigh(gh, 0.70710678);
                m_xhAp = od::svfG(gh, kq, 1, float(-2.0 * kq), 0);
                m_Gdc = od::opG(m_fs4, 5.0);
                // feedback
                const int mode = std::clamp(choice(FbMode), 0, 4);
                static constexpr double syncBeats[7] = {0.0625, 0.125, 0.25, 0.5, 1, 2, 4};
                const double beat = 60.0 / m_bpm, divB = syncBeats[std::clamp(choice(FbSync), 0, 6)];
                double sec = 0;
                switch(mode)
                {
                case 0: sec = double(m_g[FbTime]) * 0.001; break;
                case 1: sec = divB * beat; break;
                case 2: sec = divB * beat * 2.0 / 3.0; break;
                case 3: sec = divB * beat * 1.5; break;
                default: sec = 1.0 / (440.0 * std::exp2((double(m_g[FbNote]) - 69.0) / 12.0)); break;
                }
                double D = sec * m_fs4 - (mode == 4 ? loopLag() : 0.0);
                D = std::clamp(D, double(kChunkOs + 2), double(m_dlLen - 4));
                m_D0 = m_snap ? D : m_D1; m_D1 = D;
                if(mode == 4) m_D0 = D;   // a tuned loop does not glide its pitch
                m_dlFrames = uint32_t(D / kOs) + 1;
                const double fbAmt = std::clamp(double(m_g[FbAmt]) + 100.0 * mod[tFeedback], 0.0, 100.0) * 0.01;
                m_loopOn = fbAmt > 0.0 || m_route == rDelay;
                m_inv = choice(FbInv) != 0;
                const double width = std::clamp(double(m_g[FbWidth]) * 0.01, 0.0, 1.0);
                m_bpMix = float(width * width * width);
                {   // normalised band pass: m1 = k
                    const double kk = 1.0 / (0.7 + 15.0 * (1.0 - width) * (1.0 - width));
                    m_fbBp = od::svfG(od::gOf(m_fs4, std::exp2(double(m_g[FbFreq]))), kk, 0, float(kk), 0);
                }
                // the gate: after the input stops the loop rings for hold seconds, then fades
                const double gate = double(m_g[FbGate]) * 0.01;
                const double hold = 8.0 * (1.0 - gate) * (1.0 - gate) + 0.02;
                if(m_silent * (1.0 / m_rate) > hold) m_gate *= float(std::exp(-dt / (0.01 + 0.09 * (1.0 - gate)))); else m_gate += (1.0f - m_gate) * float(1.0 - std::exp(-dt / 0.005));
                if(m_gate < 1e-5f) m_gate = 0.0f;
                if(m_snap) m_gate = 1.0f;
                const float fb1 = float(fbAmt) * kFbCap * m_gate;
                m_fb0 = m_snap ? fb1 : m_fb1; m_fb1 = fb1;
                // compressor
                const double comp = double(m_g[Comp]) * 0.01;
                m_compOn = comp > 0.0;
                m_compT = float(std::pow(10.0, -30.0 * comp / 20.0)); m_compE = float(1.0 - 1.0 / (1.0 + 9.0 * comp));
                m_compAtt = float(1.0 - std::exp(-1.0 / (0.001 * m_fs4))); m_compRel = float(1.0 - std::exp(-1.0 / (0.150 * m_fs4)));
                m_compHp = choice(CompHp) != 0; m_Ghp = od::opG(m_fs4, 150.0);
                // output
                const float o1 = float(std::pow(10.0, double(m_g[Out]) / 20.0));
                m_out0 = m_snap ? o1 : m_out1; m_out1 = o1;
                // the blend
                m_blend = float(double(m_g[Blend]) * 0.01);
                // envelope follower coefficients (per frame at the host rate)
                m_envAtt = float(1.0 - std::exp(-1.0 / (std::exp2(double(m_g[EnAtk])) * 0.001 * m_rate)));
                m_envRel = float(1.0 - std::exp(-1.0 / (std::exp2(double(m_g[EnRel])) * 0.001 * m_rate)));
                m_envHoldN = uint32_t(double(m_g[EnHold]) * 0.001 * m_rate);
                const double ew = std::clamp(double(m_g[EnWidth]) * 0.01, 0.0, 1.0);
                m_envBpMix = float(ew * ew * ew);
                { const double kk = 1.0 / (0.7 + 15.0 * (1.0 - ew) * (1.0 - ew)); m_envBpC = od::svfG(od::gOf(m_rate, std::exp2(double(m_g[EnFreq]))), kk, 0, float(kk), 0); }
                m_snap = false;
            }
            // the loop's own delay besides the line (at the 4x rate): half a sample per ADAA shaper the loop passes
            double loopLag() const
            {
                using namespace dr;
                const auto adaa = [](const StageCtl& c) { return c.on && (c.shape == shSoft || c.shape == shClip || c.shape == shDiode || c.shape == shTube || c.shape == shHalf || c.shape == shFull || c.shape == shFold) ? 0.5 : 0.0; };
                switch(m_route)
                {
                case rSingle: return adaa(m_sc[0]);
                case rSerial: return adaa(m_sc[0]) + (m_blend > 0.5f ? adaa(m_sc[1]) : 0.0);
                case rFeedback: case rDelay: return adaa(m_sc[1]);
                default: return adaa(m_sc[0]);
                }
            }

            // ---- per frame at the host rate: the envelope follower (modulation) and the input level (the gate) ----
            void followers(const float* l, const float* r, const uint32_t c)
            {
                const float relGate = float(1.0 - std::exp(-1.0 / (0.010 * m_rate)));
                for(uint32_t i = 0; i < c; ++i)
                {
                    const float x = 0.5f * (l[i] + r[i]);
                    const float bp = m_envBp.tick(m_envBpC, x);
                    const float a = std::fabs(bp + m_envBpMix * (x - bp));
                    if(a > m_envMod) { m_envMod += (a - m_envMod) * m_envAtt; m_envHoldLeft = m_envHoldN; }
                    else if(m_envHoldLeft > 0) --m_envHoldLeft;
                    else m_envMod += (a - m_envMod) * m_envRel;
                    const float g = std::max(std::fabs(l[i]), std::fabs(r[i]));
                    m_gateEnv = g > m_gateEnv ? g : m_gateEnv + (g - m_gateEnv) * relGate;
                    if(m_gateEnv < 3e-4f) { if(m_silent < (1u << 30)) ++m_silent; } else m_silent = 0;
                }
                m_envBp.flush();
            }

            // ---- one stage on a block at the 4x rate ----
            void runStage(const int s, dr::StageSt& st, float* x, const int m, const int off4)
            {
                using namespace dr;
                const StageCtl& c = m_sc[s];
                if(!c.on) return;
                if(c.pre) filter(c, st, x, m);
                constexpr float inv = 1.0f / float(kChunkOs);
                const double a = c.a, b = c.bias, fb = c.fb;
                const auto ramp = [&](const int i, const float v0, const float v1) { return v0 + (v1 - v0) * float(off4 + i + 1) * inv; };
                switch(c.shape)
                {
                case shSoft: for(int i = 0; i < m; ++i) x[i] = float((st.adaa.step(double(ramp(i, c.k0, c.k1)) * x[i] + b, softF0, softF1) - fb) * ramp(i, c.c0, c.c1)); break;
                case shClip: for(int i = 0; i < m; ++i) x[i] = float((st.adaa.step(double(ramp(i, c.k0, c.k1)) * x[i] + b, clipF0, clipF1) - fb) * ramp(i, c.c0, c.c1)); break;
                case shDiode: for(int i = 0; i < m; ++i) x[i] = float((st.adaa.step(double(ramp(i, c.k0, c.k1)) * x[i] + b, diodeF0, diodeF1) - fb) * ramp(i, c.c0, c.c1)); break;
                case shTube: for(int i = 0; i < m; ++i) x[i] = float((st.adaa.step(double(ramp(i, c.k0, c.k1)) * x[i] + b, tubeF0, tubeF1) - fb) * ramp(i, c.c0, c.c1)); break;
                case shHalf:
                    for(int i = 0; i < m; ++i)
                        x[i] = float((st.adaa.step(double(ramp(i, c.k0, c.k1)) * x[i] + b, [a](double u) { return u + a * std::fabs(u); }, [a](double u) { return 0.5 * u * u + 0.5 * a * u * std::fabs(u); }) - fb) * ramp(i, c.c0, c.c1));
                    break;
                case shFull:
                    for(int i = 0; i < m; ++i)
                        x[i] = float((st.adaa.step(double(ramp(i, c.k0, c.k1)) * x[i] + b, [a](double u) { return (1.0 - a) * u + a * std::fabs(u); }, [a](double u) { return 0.5 * (1.0 - a) * u * u + 0.5 * a * u * std::fabs(u); }) - fb) * ramp(i, c.c0, c.c1));
                    break;
                case shFold:
                    for(int i = 0; i < m; ++i)
                        x[i] = float((st.adaa.step(foldLimit(double(ramp(i, c.k0, c.k1)) * x[i] + b), triF0, triF1) - fb) * ramp(i, c.c0, c.c1));
                    break;
                case shNoise:
                    for(int i = 0; i < m; ++i) x[i] = float(double(ramp(i, c.k0, c.k1)) * x[i] * (1.0 + a * double(st.rng.next())) * ramp(i, c.c0, c.c1));
                    break;
                default:
                    for(int i = 0; i < m; ++i) x[i] = float((shapeAt(c.shape, double(ramp(i, c.k0, c.k1)) * x[i] + b, a, c.bitsQ, c.fracG, c.shardM) - fb) * ramp(i, c.c0, c.c1));
                    break;
                }
                if(!c.pre) filter(c, st, x, m);
                if(c.l0 != 1.0f || c.l1 != 1.0f) for(int i = 0; i < m; ++i) x[i] *= ramp(i, c.l0, c.l1);
            }
            void filter(const dr::StageCtl& c, dr::StageSt& st, float* x, const int m)
            {
                using namespace dr;
                switch(c.filt)
                {
                case fLow: case fBand: case fHigh: case fNotch: case fPeak: case fMorph:
                    for(int i = 0; i < m; ++i) x[i] = st.svf.tick(c.svf, x[i]);
                    st.svf.flush();
                    break;
                case fComb:
                    for(int i = 0; i < m; ++i)
                    {
                        float rp = float(st.combW) - c.combD; if(rp < 0) rp += float(st.combLen);
                        const uint32_t i0 = uint32_t(rp); const float fr = rp - float(i0); const uint32_t i1 = i0 + 1 < st.combLen ? i0 + 1 : 0;
                        const float d = st.comb[i0] + (st.comb[i1] - st.comb[i0]) * fr;
                        float y = x[i] + c.combFb * d;
                        if(std::fabs(y) < 1e-20f) y = 0.0f;
                        st.comb[st.combW] = y; st.combW = st.combW + 1 < st.combLen ? st.combW + 1 : 0;
                        x[i] = y * c.combNorm;
                    }
                    break;
                case fResample:
                    for(int i = 0; i < m; ++i)
                    {
                        st.rsPh += c.rsStep * (1.0 + double(c.rsJit) * double(st.rng.next()));
                        if(st.rsPh >= 1.0) { st.rsPh -= std::floor(st.rsPh); st.rsHeld = x[i]; }
                        st.rsOut += (st.rsHeld - st.rsOut) * c.rsSmooth;
                        x[i] = st.rsOut;
                    }
                    if(std::fabs(st.rsOut) < 1e-20f) st.rsOut = 0;
                    break;
                case fSmear:
                    for(int k = 0; k < c.apN; ++k)
                    {
                        const float a = c.apA[k];
                        float x1 = st.apx[k], y1 = st.apy[k];
                        for(int i = 0; i < m; ++i) { const float y = a * (x[i] - y1) + x1; x1 = x[i]; y1 = y; x[i] = y; }
                        st.apx[k] = std::fabs(x1) < 1e-20f ? 0.0f : x1; st.apy[k] = std::fabs(y1) < 1e-20f ? 0.0f : y1;
                    }
                    break;
                default: break;
                }
            }

            // ---- the 4x block: routing, the loop, the compressor, the output ----
            void run4x(float** io, const uint32_t c)
            {
                using namespace dr;
                const int m = int(c * kOs), off4 = int(m_off * kOs);
                constexpr float inv = 1.0f / float(kChunkOs);
                float X[2][kChunkOs], F[2][kChunkOs], A[2][kChunkOs], B[2][kChunkOs], C[2][kChunkOs];
                for(int ch = 0; ch < 2; ++ch)
                {
                    float a2[kChunk * 2];
                    m_ch[ch].upA.process(io[ch], a2, int(c));
                    m_ch[ch].upB.process(a2, X[ch], int(c * 2));
                }
                // the loop's input: read, band pass, sign, amount (Delay: the amount is applied to what goes back, not to what Stage 2 hears)
                const bool loop = m_loopOn;
                if(loop)
                {
                    const float sign = m_inv ? -1.0f : 1.0f;
                    for(int ch = 0; ch < 2; ++ch)
                    {
                        const auto& dl = m_ch[ch].dl;
                        for(int j = 0; j < m; ++j)
                        {
                            const double t = double(off4 + j + 1) * inv;
                            double rp = double(m_dw) + j - (m_D0 + (m_D1 - m_D0) * t);
                            if(rp < 0) rp += double(m_dlLen);
                            const uint32_t i0 = uint32_t(rp); const float fr = float(rp - double(i0)); const uint32_t i1 = i0 + 1 < m_dlLen ? i0 + 1 : 0;
                            float v = dl[i0] + (dl[i1] - dl[i0]) * fr;
                            const float bp = m_ch[ch].fbBp.tick(m_fbBp, v);
                            v = sign * (bp + m_bpMix * (v - bp));
                            if(m_route != rDelay) v *= m_fb0 + (m_fb1 - m_fb0) * float(t);
                            F[ch][j] = kFbLimit * float(od::sigm(double(v) / kFbLimit));
                        }
                        m_ch[ch].fbBp.flush();
                    }
                }
                else for(int ch = 0; ch < 2; ++ch) std::fill(F[ch], F[ch] + m, 0.0f);
                // the input with the loop added (the routings that feed it back to the front) and the tone tilt
                const bool front = m_route != rFeedback && m_route != rDelay;
                for(int ch = 0; ch < 2; ++ch)
                {
                    auto& h = m_ch[ch];
                    for(int j = 0; j < m; ++j)
                    {
                        float x = X[ch][j] + (front ? F[ch][j] : 0.0f);
                        const float lp = h.tilt.lp(m_Gtilt, x);
                        if(m_toneOn) x = m_toneLo * lp + m_toneHi * (x - lp);
                        X[ch][j] = x;
                    }
                    h.tilt.flush();
                }
                // the routing
                switch(m_route)
                {
                case rSingle:
                    for(int ch = 0; ch < 2; ++ch) runStage(0, m_st[0][ch], X[ch], m, off4);
                    break;
                case rSerial:
                    for(int ch = 0; ch < 2; ++ch)
                    {
                        runStage(0, m_st[0][ch], X[ch], m, off4);
                        std::copy(X[ch], X[ch] + m, A[ch]);
                        runStage(1, m_st[1][ch], A[ch], m, off4);
                        for(int j = 0; j < m; ++j) X[ch][j] += m_blend * (A[ch][j] - X[ch][j]);
                    }
                    break;
                case rParallel:
                    for(int ch = 0; ch < 2; ++ch)
                    {
                        std::copy(X[ch], X[ch] + m, A[ch]);
                        runStage(0, m_st[0][ch], X[ch], m, off4);
                        runStage(1, m_st[1][ch], A[ch], m, off4);
                        for(int j = 0; j < m; ++j) X[ch][j] += m_blend * (A[ch][j] - X[ch][j]);
                    }
                    break;
                case rMulti:
                    for(int ch = 0; ch < 2; ++ch)
                    {
                        auto& h = m_ch[ch];
                        for(int j = 0; j < m; ++j)
                        {
                            const float x = X[ch][j];
                            const float lo = h.xlLp2.tick(m_xlLp, h.xlLp1.tick(m_xlLp, x));
                            const float rest = h.xlHp2.tick(m_xlHp, h.xlHp1.tick(m_xlHp, x));
                            A[ch][j] = h.xhAp.tick(m_xhAp, lo);
                            B[ch][j] = h.xhLp2.tick(m_xhLp, h.xhLp1.tick(m_xhLp, rest));
                            C[ch][j] = h.xhHp2.tick(m_xhHp, h.xhHp1.tick(m_xhHp, rest));
                        }
                        h.xlLp1.flush(); h.xlLp2.flush(); h.xlHp1.flush(); h.xlHp2.flush(); h.xhLp1.flush(); h.xhLp2.flush(); h.xhHp1.flush(); h.xhHp2.flush(); h.xhAp.flush();
                        runStage(0, m_st[0][ch], A[ch], m, off4);
                        runStage(1, m_st[1][ch], B[ch], m, off4);
                        runStage(2, m_st[2][ch], C[ch], m, off4);
                        for(int j = 0; j < m; ++j) X[ch][j] = A[ch][j] + B[ch][j] + C[ch][j];
                    }
                    break;
                case rMidSide:
                    for(int j = 0; j < m; ++j) { const float mid = 0.5f * (X[0][j] + X[1][j]), side = 0.5f * (X[0][j] - X[1][j]); X[0][j] = mid; X[1][j] = side; }
                    runStage(0, m_st[0][0], X[0], m, off4);
                    runStage(1, m_st[1][0], X[1], m, off4);
                    for(int j = 0; j < m; ++j) { const float mid = X[0][j], side = X[1][j]; X[0][j] = mid + side; X[1][j] = mid - side; }
                    break;
                case rFeedback:
                    for(int ch = 0; ch < 2; ++ch)
                    {
                        runStage(0, m_st[0][ch], X[ch], m, off4);
                        if(loop) { runStage(1, m_st[1][ch], F[ch], m, off4); for(int j = 0; j < m; ++j) X[ch][j] += F[ch][j]; }
                    }
                    break;
                case rDelay:
                default:
                    for(int ch = 0; ch < 2; ++ch)
                    {
                        runStage(0, m_st[0][ch], X[ch], m, off4);
                        std::copy(F[ch], F[ch] + m, A[ch]);
                        runStage(1, m_st[1][ch], A[ch], m, off4);   // the echo: Stage 2 on the delayed signal
                        for(int j = 0; j < m; ++j)
                        {
                            const float t = float(off4 + j + 1) * inv;
                            B[ch][j] = X[ch][j] + (m_fb0 + (m_fb1 - m_fb0) * t) * A[ch][j];   // what goes into the line
                            X[ch][j] += A[ch][j];
                        }
                    }
                    break;
                }
                // color, DC blocker, compressor, the line, output
                const bool delayMode = m_route == rDelay;
                for(int j = 0; j < m; ++j)
                {
                    float y[2];
                    for(int ch = 0; ch < 2; ++ch)
                    {
                        auto& h = m_ch[ch];
                        float v = X[ch][j];
                        if(m_color) { const float lp = h.colorOp.lp(m_Gtilt, v); v = lp / m_toneLo + (v - lp) / m_toneHi; }
                        v -= h.dc.lp(m_Gdc, v);
                        y[ch] = v;
                    }
                    float g = 1.0f;
                    if(m_compOn)
                    {
                        float d0 = y[0], d1 = y[1];
                        if(m_compHp) { d0 -= m_ch[0].compHp.lp(m_Ghp, d0); d1 -= m_ch[1].compHp.lp(m_Ghp, d1); }
                        const float d = std::max(std::fabs(d0), std::fabs(d1));
                        m_compEnv += (d - m_compEnv) * (d > m_compEnv ? m_compAtt : m_compRel);
                        if(((off4 + j) & 3) == 0) m_compG = m_compEnv > m_compT ? float(std::pow(double(m_compT / m_compEnv), double(m_compE))) : 1.0f;
                        g = m_compG;
                        m_grMin = std::min(m_grMin, g);
                    }
                    const float t = float(off4 + j + 1) * inv;
                    const float og = m_out0 + (m_out1 - m_out0) * t;
                    for(int ch = 0; ch < 2; ++ch)
                    {
                        const float w = (delayMode ? B[ch][j] : y[ch]) * g;
                        const float wc = std::fabs(w) < 1e-20f ? 0.0f : w;
                        m_ch[ch].dl[m_dw] = wc;
                        if(std::fabs(wc) > restFloorMix) m_loudThisChunk = true;
                        X[ch][j] = std::clamp(y[ch] * g * og, -1.0f, 1.0f);
                    }
                    m_dw = m_dw + 1 < m_dlLen ? m_dw + 1 : 0;
                }
                for(auto& h : m_ch) { h.colorOp.flush(); h.dc.flush(); h.compHp.flush(); }
                if(m_compEnv < 1e-20f) m_compEnv = 0.0f;
                if(m_loudThisChunk) m_sinceLoud = 0; else if(m_sinceLoud < (1u << 30)) m_sinceLoud += c;
                m_loudThisChunk = false;
                for(int ch = 0; ch < 2; ++ch)
                {
                    float d2[kChunk * 2];
                    m_ch[ch].dnB.process(X[ch], d2, int(c * 2));
                    m_ch[ch].dnA.process(d2, io[ch], int(c));
                    for(uint32_t i = 0; i < c; ++i) if(std::fabs(io[ch][i]) < 1e-30f) io[ch][i] = 0.0f;   // the filters' first taps on a fresh start
                }
            }

            double m_rate = 44100.0, m_fs4 = 176400.0, m_bpm = 120.0;
            float m_alpha = 0.02f;
            std::array<float, dr::Count> m_p{}, m_g{};
            dr::Chan m_ch[2];
            dr::StageCtl m_sc[3];
            dr::StageSt m_st[3][2];
            std::vector<float> m_combMem;
            uint32_t m_combLen = 0, m_dlLen = 0, m_dw = 0, m_dlFrames = 0;
            uint32_t m_off = 0, m_hold = 0, m_sinceLoud = 1u << 30;
            bool m_snap = true, m_compBypass = false, m_loopOn = false, m_inv = false, m_toneOn = false, m_color = false, m_compOn = false, m_compHp = false, m_loudThisChunk = false;
            int m_route = 0;
            int m_shapeSeen[3] = {-1, -1, -1};
            double m_D0 = 0, m_D1 = 0;
            float m_fb0 = 0, m_fb1 = 0, m_out0 = 1, m_out1 = 1, m_blend = 0.5f, m_bpMix = 1;
            od::Svf m_fbBp, m_xlLp, m_xlHp, m_xhLp, m_xhHp, m_xhAp, m_envBpC;
            float m_toneLo = 1, m_toneHi = 1, m_Gtilt = 0, m_Gdc = 0, m_Ghp = 0;
            float m_compT = 1, m_compE = 0, m_compAtt = 0, m_compRel = 0, m_compEnv = 0, m_compG = 1, m_grMin = 1;
            // modulation
            std::array<float, dr::kSources> m_src{};
            double m_lfoPh[2] = {0, 0}, m_nzPh = 0;
            float m_lfoOut[2] = {0, 0}, m_nzPrev = 0, m_nzNext = 0, m_nzVal = 0, m_nzOut = 0;
            dr::Rng m_modRng;
            od::SvfS m_envBp;
            float m_envMod = 0, m_envAtt = 0, m_envRel = 0, m_envBpMix = 1, m_gateEnv = 0, m_gate = 1, m_gatePrev = 1;
            uint32_t m_envHoldLeft = 0, m_envHoldN = 0, m_silent = 0;
        };
    }
}
