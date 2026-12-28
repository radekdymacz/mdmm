#pragma once
// A 2x oversampling pair for one nonlinear spot inside a stage (not the whole engine): an up-sampler and a down-sampler built from the same polyphase
// half-band, two branches of first-order allpass sections in z^-2 (a "minimum phase" IIR half-band, no linear-phase delay line). Our own design from the published
// method (Gazsi / Schuessler: an odd-order elliptic half-band has its poles on the imaginary axis, and the two branches' allpass coefficients are the squared pole
// radii, the smallest and the third going to one branch, the second and the fourth to the other).
//   order 9 (four coefficients), stop band 80 dB, pass-band edge 0.1834 of the doubled rate (16.2 kHz at 44.1 kHz, 17.6 kHz at 48 kHz), pass-band ripple 4e-8 dB,
//   the half-power point exactly at a quarter of the doubled rate. The coefficients come from `scipy.signal.ellip(9, rp, 80, ...)` with rp from the power-complementary
//   rule and the edge solved so that |H| is -3.01 dB at a quarter of the doubled rate; the test (fnaBusInsertTest, "oversample2x") measures the pair itself.
// Use: `Oversample2x::Chan c; y = c.run(x, [](double v) { return std::clamp(v, -1.0, 1.0); });` per base-rate sample, per channel. Cost: eight allpass sections
// and two calls of the shaper per sample. Delay: about one base-rate sample in the pass band (frequency dependent, all-pass phase); the caller blends or
// accepts it (docs/MIXER.md "Filter": the 2x path fades in and out over 64 samples). Not allocated, no locks, no tables. reset() clears the state.
#include <cmath>

namespace fna
{
    namespace mix
    {
        struct Oversample2x
        {
            static constexpr double a0[2] = {0.065896324634779457, 0.49485547690594672};   // branch 0 (even samples)
            static constexpr double a1[2] = {0.24357791161538234, 0.80721649876025092};   // branch 1 (odd samples)

            struct Branch
            {
                double x1[2] = {0.0, 0.0}, y1[2] = {0.0, 0.0};
                // two first-order allpass sections in series, y[n] = c x[n] + x[n-1] - c y[n-1]
                double run(double x, const double* c)
                {
                    for(int k = 0; k < 2; ++k)
                    {
                        const double y = c[k] * x + x1[k] - c[k] * y1[k];
                        x1[k] = x; y1[k] = y; x = y;
                    }
                    return x;
                }
            };

            struct Chan
            {
                Branch up0, up1, dn0, dn1;
                double oddPrev = 0.0;
                void reset() { *this = Chan{}; }
                // one base-rate sample in, one out; `shape` runs twice, at the doubled rate
                template <class F> double run(const double x, F&& shape)
                {
                    const double e = shape(up0.run(x, a0)), o = shape(up1.run(x, a1));
                    const double y = 0.5 * (dn0.run(e, a0) + dn1.run(oddPrev, a1));
                    oddPrev = o;
                    return y;
                }
            };
        };
    }
}
