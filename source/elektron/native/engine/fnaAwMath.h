#pragma once
// Shared sin / asin for the Airwindows ports of M38 onwards (our own code): polynomials after a range reduction, so the audio callback calls no libm
// per sample and native and WASM render the same bits. Errors: sin under 1e-12 for |x| up to 1e5, asin under 1e-13.
#include <cmath>
#include <cstdint>

namespace fna
{
    namespace mix
    {
        namespace awmath
        {
            // sin(t) for |t| <= pi/2: an odd polynomial to t^13 (error under 1e-13).
            inline double sinQuarter(const double t)
            {
                const double t2 = t * t;
                return t * (0.9999999999997197 + t2 * (-0.16666666666184263 + t2 * (0.008333333310885168 + t2 * (-0.00019841265340345325 + t2 * (2.7556861016896885e-06 + t2 * (-2.5027261147688992e-08 + t2 * 1.5373466650263644e-10))))));
            }
            // sin(x) for any |x| up to about 1e5: a reduction by multiples of pi (k = nearest), then the polynomial; odd k flips the sign.
            inline double sine(const double x)
            {
                constexpr double pi = 3.14159265358979323846;
                if(std::fabs(x) <= 1.5707963267948966) return sinQuarter(x);
                const double k = std::floor(x * (1.0 / pi) + 0.5);
                const double p = sinQuarter(x - k * pi);
                return (int64_t(k) & 1) ? -p : p;
            }
            // asin(s) / s as a polynomial in u = s^2 on 0..0.25 (degree 9, error under 1e-13).
            inline double asinOverS(const double u)
            {
                return 0.9999999999999457 + u * (0.1666666667094316 + u * (0.07499999443779061 + u * (0.04464313673734477 + u * (0.030374843007415706
                     + u * (0.022474998055920143 + u * (0.016456582306476626 + u * (0.018702681137949206 + u * (-0.0029937315309974417 + u * 0.03206648308412953))))))));
            }
            // asin(x) for |x| <= 1: the polynomial up to 0.5, above it pi/2 - 2 asin(sqrt((1 - |x|) / 2)).
            inline double arcsine(const double x)
            {
                const double a = std::fabs(x);
                if(a <= 0.5) return x * asinOverS(x * x);
                const double s = std::sqrt((1.0 - a) * 0.5);
                const double r = 1.5707963267948966 - 2.0 * s * asinOverS(s * s);
                return x < 0.0 ? -r : r;
            }
            // The same non-finite and huge-sample guard every port uses: a non-finite sample reads as 0, a huge one is held at +-1000.
            inline double sanitise(const double x)
            {
                if(!(std::fabs(x) <= 1e3)) return std::fabs(x) > 1e3 ? std::copysign(1e3, x) : 0.0;
                return x;
            }
            // The 32-bit xorshift upstream uses for its per-sample randomness (fpdL / fpdR), here a fixed-seed generator of our own.
            inline uint32_t xorshift(uint32_t& s) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
            inline double unit(const uint32_t s) { return double(s) / 4294967295.0; }
        }
    }
}
