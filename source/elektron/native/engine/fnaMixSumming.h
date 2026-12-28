#pragma once
// Analog summing for the mix graph (docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 2 "Analog summing" and section 6, milestone M5): our own port of the
// Airwindows Console7 pair (MIT, Chris Johnson; docs/PROVENANCE.md "Airwindows code (MIT)"). Console7Channel is the encode on every
// `out` edge, Console7Buss the decode of every sum. The upstream sources are vendored only as the test reference
// (third_party/airwindows/, compiled against a tiny shim by fnaAirwindowsPortTest); this file is the shipped code.
//
// Deviations from upstream, all documented in docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 6 and held below 1e-5 by the port test:
//   * float state and float arithmetic (upstream double);
//   * polynomial sin / asin instead of libm (the shapers are written as x * poly(x^2) so there is no division and no libm);
//   * a block-ramped gain pair (gi, go) instead of `gainchase`; upstream's Channel is gi = g^3, go = 1/g, its Buss gi = go = sqrt(g);
//   * no 32-bit dither and no tiny-noise injection (the graph stays float; denormals are flushed once per block by the owner);
//   * the 20 kHz low-pass corner is clamped to 0.45 of the sample rate (upstream at 44.1 kHz sits at 0.4535);
//   * the hard clamp at +/-1 in front of asin is kept and counted, and a non-finite sample is counted and read as 0.
// No allocation, no lock, no libm per sample: sqrtf is the only library call and it is exactly rounded on every target.
#include "fnaInternalLevel.h"
#include <cmath>
#include <cstdint>

namespace fna::mix
{
    namespace summing
    {
        // sin(t) / t as a polynomial in u = t^2 (Taylor to t^12: error below 2e-9 for u <= 1.5).
        inline float sincOfSquare(const float u)
        {
            return 1.0f + u * (-1.6666667163e-1f + u * (8.3333337680e-3f + u * (-1.9841270114e-4f + u * (2.7557319224e-6f
                 + u * (-2.5052107943e-8f + u * 1.6059043837e-10f)))));
        }

        // asin(u) / u as a polynomial in u^2: the Taylor series to u^15. Error below 2e-7 for |u| <= 0.5.
        inline float asinSeries(const float v)
        {
            return 1.0f + v * (1.6666667163e-1f + v * (7.5000002980e-2f + v * (4.4642858207e-2f + v * (3.0381944031e-2f
                 + v * (2.2372159362e-2f + v * (1.7352764308e-2f + v * 1.3964843936e-2f))))));
        }

        // Abramowitz and Stegun 4.4.46: acos(a) = sqrt(1 - a) * P(a) on [0, 1], error 2e-8.
        inline float acosPoly(const float a)
        {
            return 1.5707963050f + a * (-0.2145988016f + a * (0.0889789874f + a * (-0.0501743046f + a * (0.0308918810f
                 + a * (-0.0170881256f + a * (0.0066700901f + a * -0.0012624911f))))));
        }

        constexpr float halfPi = 1.5707963268f;

        // asin(x) on [-1, 1]; the caller clamps. Series below 0.5 (no cancellation near 0), the sqrt form above.
        inline float asinPoly(const float x)
        {
            const float a = std::fabs(x);
            if(a <= 0.5f) return x * asinSeries(x * x);
            const float r = halfPi - std::sqrt(1.0f - a) * acosPoly(a);
            return x < 0.0f ? -r : r;
        }

        // asin(x * |x|) / |x| for x in [-1, 1] (0 at 0), the "spiral" term of Console7Buss.
        inline float asinSpiral(const float x)
        {
            const float a = std::fabs(x), t = a * a;
            if(t <= 0.5f) return x * asinSeries(t * t);
            const float r = (halfPi - std::sqrt(1.0f - t) * acosPoly(t)) / a;
            return x < 0.0f ? -r : r;
        }
    }

    // Direct form I second-order low-pass section. Coefficients are set off the audio path (libm allowed there).
    struct Lowpass
    {
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
        // freq as a fraction of the sample rate; the Console7 corner is 20 kHz clamped to 0.45 fs.
        void set(const double freq, const double q)
        {
            const double K = std::tan(3.14159265358979323846 * freq);
            const double norm = 1.0 / (1.0 + K / q + K * K);
            b0 = float(K * K * norm);
            b1 = 2.0f * b0;
            b2 = b0;
            a1 = float(2.0 * (K * K - 1.0) * norm);
            a2 = float((1.0 - K / q + K * K) * norm);
        }
    };

    struct LowpassState
    {
        float x1 = 0.0f, x2 = 0.0f, y1 = 0.0f, y2 = 0.0f;
        float tick(const Lowpass& c, const float x)
        {
            const float y = c.b0 * x + c.b1 * x1 + c.b2 * x2 - c.a1 * y1 - c.a2 * y2;
            x2 = x1; x1 = x; y2 = y1; y1 = y;
            return y;
        }
        // Once per block: a state below -200 dB is zero. That keeps denormals out and lets a node whose input went silent fall asleep (the
        // 20 kHz section has poles at radius 0.91, so a tail reaches this in about 6 blocks).
        void flush(const float floor = 1e-10f)
        {
            if(std::fabs(x1) < floor) x1 = 0.0f;
            if(std::fabs(x2) < floor) x2 = 0.0f;
            if(std::fabs(y1) < floor) y1 = 0.0f;
            if(std::fabs(y2) < floor) y2 = 0.0f;
        }
        [[nodiscard]] bool active() const { return x1 != 0.0f || x2 != 0.0f || y1 != 0.0f || y2 != 0.0f; }
        void reset() { *this = LowpassState{}; }
    };

    // The three sections of the pair at one rate: Channel Q 1.618 (golden ratio), Buss Q 0.618 then Q 0.5, all with the same corner.
    struct Console7Coeffs
    {
        Lowpass channel, bussA, bussB;
        void set(const double rate)
        {
            const double freq = rate > 0.0 ? (20000.0 / rate < 0.45 ? 20000.0 / rate : 0.45) : 0.45;
            channel.set(freq, 1.618033988749894848204586);
            bussA.set(freq, 0.618033988749894848204586);
            bussB.set(freq, 0.5);
        }
    };

    // Console7Channel for one channel: low-pass, input gain gi, clamp at +/-1.097, the 80/20 blend of sin(x|x|)/|x| and sin(x), output gain go.
    struct EncodeChannel
    {
        LowpassState lp;
        float tick(const Console7Coeffs& c, const float x, const float gi, const float go)
        {
            float v = lp.tick(c.channel, x) * gi;
            v = v > 1.097f ? 1.097f : (v < -1.097f ? -1.097f : v);
            const float t = v * v;
            // sin(x|x|)/|x| = x * sin(x^2)/x^2 ; sin(x) = x * sin(x)/x
            return v * (0.8f * summing::sincOfSquare(t * t) + 0.2f * summing::sincOfSquare(t)) * go;
        }
        void flush() { lp.flush(1e-10f * wordToMix); }   // the channel low-pass runs on the mix-level track (normal levels, 2026-11-01): the same -200 dB of the word scale
        [[nodiscard]] bool active() const { return lp.active(); }
        void reset() { lp.reset(); }
    };

    // Console7Buss for one channel: low-pass, input gain gi, clamp at +/-1 (counted), the 0.618/0.382 blend of asin(x|x|)/|x| and asin(x),
    // second low-pass, output gain go. A sample that was clamped adds to `clips`; a non-finite sample is read as 0 and also counted.
    struct DecodeChannel
    {
        LowpassState a, b;
        float tick(const Console7Coeffs& c, const float x, const float gi, const float go, uint32_t& clips)
        {
            float v = a.tick(c.bussA, x) * gi;
            if(!(std::fabs(v) <= 1.0f))
            {
                ++clips;
                v = v > 1.0f ? 1.0f : (v < -1.0f ? -1.0f : 0.0f);   // NaN falls through to 0
            }
            v = summing::asinSpiral(v) * 0.618033988749894848204586f + summing::asinPoly(v) * 0.381966011250105f;
            return b.tick(c.bussB, v) * go;
        }
        void flush() { a.flush(); b.flush(); }
        [[nodiscard]] bool active() const { return a.active() || b.active(); }
        void reset() { a.reset(); b.reset(); }
    };

    // The reference level of the graph: encode sees x * drive * summingReference, decode multiplies by the inverse, so the pair is unity for small
    // signals at every Drive. It was 0.2 (-14 dB) when tracks peaked near -10 dBFS; gain fix 4 (2026-10-29, Radek: colour and glue, not clean) lifts
    // it by the one alignment (insertAlignGain, fnaInternalLevel.h) to 1.0 (0 dB), so a mix at the internal level meets the shaper where the voiced
    // mix did and Drive matters: THD of a default hit (-24 dBFS) -118 -> -90 dB at Drive 0, -106 -> -78 at +6; of a hot track (-12) -94 -> -67 / -82 -> -56.
    // Bounds (fnaAirwindowsPortTest aliasGate, 5 kHz at 44.1 kHz): at the internal level's full scale (-14 dBFS, the old gate case moved by the alignment)
    // aliases stay below -70 dB at Drive +6; a full-scale word (24 dB over a default hit, the MD Drive clip can deliver one) aliases at about -42 dB (encode)
    // at Drive 0 with no clamping, and about -23 dB at Drive +6 where the decode clamp counts (about 3 % of the samples); the gate holds both under -20 dB.
    // Normal levels (2026-11-01): the graph runs wordToMix above the word scale this was voiced on, so the reference carries mixToWord (exact: the shaper sees the same values).
    constexpr float summingReference = 0.2f * insertAlignGain * mixToWord;
    [[nodiscard]] inline float summingEncodeGain(const float driveDb) { return std::pow(10.0f, driveDb * 0.05f) * summingReference; }
}
