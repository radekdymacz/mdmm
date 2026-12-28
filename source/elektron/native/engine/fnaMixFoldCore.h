#pragma once
// The wave folder core shared by Fold (insert kind 69, fnaMixFold.h) and the Fold model of Overdrive (kind 66, fnaMixOverdrive.h). Our own code, first principles.
// Every shape works in "fold units": the input v is linear up to |v| = 1 (the first peak, output +-1), then the shape folds the wave back. Each shape has its antiderivative,
// so a caller runs it with first order antiderivative anti-aliasing (ADAA, Parker, Zavalishin and Le Bivic 2016: the output is the mean of f over the step,
// (F(v1) - F(v0)) / (v1 - v0)) at an oversampled rate:
//   Sine      f(v) = sin(pi / 2 v): smooth folds, a fold every 2 units, a small signal slope of pi / 2.
//   Triangle  a triangle wave of period 4 with slope 1: hard reflections at +-1, +-3, ...
//   Serial    three Sine folders in a row with a gain of 2.4 between them (each stage folds what the one before already folded; a cascade of folding cells, the idea of
//             a serial timbre circuit): the fold count multiplies, so it is the most drastic. The input is scaled so the small signal slope stays pi / 2. The first two
//             stages fold a smooth, band-limited wave by a few turns and run plain; the last one runs with ADAA.
//   Rectify   a full-wave rectifier into the Sine folder, f(v) = sin(pi / 2 x 2 |v|): every fold happens twice per cycle, an octave-up grind (the DC it makes is
//             removed behind the folder).
//   Wrap      a modulo wrap-around: past +1 the wave jumps to -1 (a saw of period 2, slope 1): harsh and digital.
// A caller keeps the fold count inside the oversampled band (Fold: a fold index limit on the amplitude and the slope of the input; Overdrive: a soft limit,
// v / sqrt(1 + (v / L)^2)).
#include <cmath>
#include <cstdint>

namespace fna::mix::foldcore
{
    enum Shape : int { Sine, Triangle, Serial, Rectify, Wrap, ShapeCount };

    inline constexpr double kPi = 3.14159265358979323846;
    inline constexpr double kHalfPi = kPi * 0.5;
    inline constexpr double kSerialGain = 2.4;                                            // the gain between the Serial stages
    inline constexpr double kSerialIn = 1.0 / (kHalfPi * kHalfPi * kSerialGain * kSerialGain);   // the Serial input scale: small signal slope pi / 2, as Sine

    inline double softLimit(const double v, const double L) { const double q = v / L; return v / std::sqrt(1.0 + q * q); }

    // sin and cos of a quarter turn times v (pi / 2 v), double, without libm: v is reduced to the nearest whole quarter turn k and a rest r in [-0.5, 0.5], then a Taylor
    // series to the 13th / 12th power on +-pi / 4 (error under 1e-12, so the ADAA difference quotient stays clean down to its smallest step)
    // floor without a libm call (the engine is built without SSE4.1's round instruction): right for |x| < 2^20, and every folder input is soft-limited far below that
    inline double fastFloor(const double x) { return double(int64_t(x + 1048576.0)) - 1048576.0; }
    inline void quarterSinCos(const double v, double& s, double& c)
    {
        const double k = fastFloor(v + 0.5), r = v - k, x = kHalfPi * r, x2 = x * x;
        const double sr = x * (1.0 + x2 * (-1.0 / 6 + x2 * (1.0 / 120 + x2 * (-1.0 / 5040 + x2 * (1.0 / 362880 + x2 * (-1.0 / 39916800 + x2 * (1.0 / 6227020800.0)))))));
        const double cr = 1.0 + x2 * (-0.5 + x2 * (1.0 / 24 + x2 * (-1.0 / 720 + x2 * (1.0 / 40320 + x2 * (-1.0 / 3628800 + x2 * (1.0 / 479001600.0))))));
        const int64_t q = int64_t(k) & 3;   // the quadrant, without a branch (it changes at every fold, so a branch would mispredict)
        const double sign = 1.0 - double(q & 2);
        const bool odd = (q & 1) != 0;
        s = (odd ? cr : sr) * sign;
        c = (odd ? -sr : cr) * sign;
    }
    inline double qsin(const double v) { double s, c; quarterSinCos(v, s, c); return s; }
    inline double qcos(const double v) { double s, c; quarterSinCos(v, s, c); return c; }

    // ---- the shapes and their antiderivatives ----
    inline double sinF0(const double v) { return qsin(v); }
    inline double sinF1(const double v) { return -qcos(v) * (1.0 / kHalfPi); }
    inline double wrap4(const double v) { const double p = v + 1.0; return p - 4.0 * fastFloor(p * 0.25); }   // the phase of a period of 4, 0 .. 4
    inline double triF0(const double v) { const double p = wrap4(v); return 1.0 - std::fabs(p - 2.0); }
    inline double triF1(const double v)   // the integral over one period is 0, so the phase alone gives a continuous antiderivative
    {
        const double p = wrap4(v);
        return p <= 2.0 ? p * p * 0.5 - p : 3.0 * (p - 2.0) - (p * p - 4.0) * 0.5;
    }
    inline double wrap2(const double v) { const double p = v + 1.0; return p - 2.0 * fastFloor(p * 0.5); }
    inline double wrapF0(const double v) { return wrap2(v) - 1.0; }
    inline double wrapF1(const double v) { const double p = wrap2(v); return p * p * 0.5 - p; }
    inline double rectF0(const double v) { return qsin(2.0 * std::fabs(v)); }
    inline double rectF1(const double v) { const double G = (1.0 - qcos(2.0 * std::fabs(v))) * (1.0 / kPi); return v < 0 ? -G : G; }   // sign(v) G(|v|), G(0) = 0

    // The static output of a shape (no ADAA): the offset a Bias puts on the output, taken off so a Bias move does not step the DC.
    inline double plain(const int shape, const double v)
    {
        switch(shape)
        {
        case Triangle: return triF0(v);
        case Serial: return sinF0(kSerialGain * sinF0(kSerialGain * sinF0(v * kSerialIn)));
        case Rectify: return rectF0(v);
        case Wrap: return wrapF0(v);
        default: return sinF0(v);
        }
    }

    // A folder: the shape run through ADAA over a block. The work is split into passes with no dependency from one sample to the next (the stage's input, its
    // antiderivative), then the difference quotient, so the processor overlaps the samples instead of waiting on one long chain per sample.
    struct Folder
    {
        static constexpr int kMax = 128;   // the most samples one pass takes (longer blocks are run in pieces)
        double v0 = 0, F0 = 0;
        bool primed = false;
        void reset() { primed = false; v0 = 0; F0 = 0; }

        void run(const int shape, const double* in, double* out, const int n)
        {
            for(int at = 0; at < n; at += kMax)
            {
                const int m = n - at < kMax ? n - at : kMax;
                switch(shape)
                {
                case Triangle: pass(in + at, out + at, m, [](double v) { return v; }, triF0, triF1); break;
                // Serial: the first two stages fold a smooth, band-limited wave by a few turns at most (the index limit holds their input), so their harmonics stay
                // inside the oversampled band and they run plain; the last stage, which makes the dense folds, runs with ADAA
                case Serial: pass(in + at, out + at, m, [](double v) { return kSerialGain * sinF0(kSerialGain * sinF0(v * kSerialIn)); }, sinF0, sinF1); break;
                case Rectify: pass(in + at, out + at, m, [](double v) { return v; }, rectF0, rectF1); break;
                case Wrap: pass(in + at, out + at, m, [](double v) { return v; }, wrapF0, wrapF1); break;
                default: pass(in + at, out + at, m, [](double v) { return v; }, sinF0, sinF1); break;
                }
            }
        }

    private:
        template<class Pre, class Fn, class FF> void pass(const double* in, double* out, const int n, Pre pre, Fn f, FF F)
        {
            double w[kMax], Fw[kMax];
            for(int i = 0; i < n; ++i) w[i] = pre(in[i]);
            for(int i = 0; i < n; ++i) Fw[i] = F(w[i]);
            if(!primed) { primed = true; v0 = w[0]; F0 = Fw[0]; }
            for(int i = 0; i < n; ++i)
            {
                const double d = w[i] - v0;
                out[i] = std::fabs(d) > 1e-6 ? (Fw[i] - F0) / d : f(0.5 * (w[i] + v0));
                v0 = w[i]; F0 = Fw[i];
            }
        }
    };
}
