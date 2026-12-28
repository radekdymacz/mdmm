#pragma once
// Portable maths for audio paths whose renders are pinned by hash (CI 2026-11-01, docs/TESTING.md "Cross-platform determinism"). glibc, Apple libm,
// MSVC and Emscripten's musl each round std::sin / std::exp differently in the last bit, so a per-sample libm call gives different bytes per platform.
// These use only IEEE +, *, floor and integer conversions, which round the same everywhere under -ffp-contract=off (CMakeLists.txt).
#include <cmath>
#include <cstdint>
#include <cstring>

namespace fna::portable
{
    // sin(2 pi t) for any finite t (turns). Range reduction is exact (t - floor), then the quarter-wave symmetry; the odd Taylor polynomial to x^23 on
    // |x| <= pi/2 has a truncation error under 2e-17, so the result is within a few ulp of the true value on every platform, and bit-identical between them.
    inline double sinTurns(double t)
    {
        t -= std::floor(t);                        // [0, 1)
        if(t >= 0.5) return -sinTurns(t - 0.5);    // sin(x + pi) = -sin(x); one level only (t - 0.5 is in [0, 0.5))
        if(t > 0.25) t = 0.5 - t;                  // sin(pi - x) = sin(x); now t in [0, 0.25]
        constexpr double twoPi = 6.283185307179586476925286766559;
        const double x = twoPi * t, x2 = x * x;
        // 1/(2k+1)! for k = 11 .. 1, Horner in x^2
        double p = 1.0 / 25852016738884976640000.0;    // 1/23!
        p = p * x2 - 1.0 / 51090942171709440000.0;     // 1/21!
        p = p * x2 + 1.0 / 121645100408832000.0;       // 1/19!
        p = p * x2 - 1.0 / 355687428096000.0;          // 1/17!
        p = p * x2 + 1.0 / 1307674368000.0;            // 1/15!
        p = p * x2 - 1.0 / 6227020800.0;               // 1/13!
        p = p * x2 + 1.0 / 39916800.0;                 // 1/11!
        p = p * x2 - 1.0 / 362880.0;                   // 1/9!
        p = p * x2 + 1.0 / 5040.0;                     // 1/7!
        p = p * x2 - 1.0 / 120.0;                      // 1/5!
        p = p * x2 + 1.0 / 6.0;                        // 1/3!
        return x - x * x2 * p;
    }

    // e^x for x in about [-700, 700]: x = k ln2 + r with |r| <= ln2 / 2 (Cody-Waite split of ln2), Taylor to r^17 (error under 1e-17), times 2^k.
    inline double exp(double x)
    {
        if(!(x > -708.0)) return x != x ? x : 0.0;
        if(x > 709.0) return HUGE_VAL;
        constexpr double invLn2 = 1.4426950408889634073599246810019, ln2Hi = 6.93147180369123816490e-01, ln2Lo = 1.90821492927058770002e-10;
        const double k = std::floor(x * invLn2 + 0.5);
        const double r = (x - k * ln2Hi) - k * ln2Lo;
        double p = 1.0 / 355687428096000.0;            // 1/17!
        constexpr double inv[] = {1.0 / 20922789888000.0, 1.0 / 1307674368000.0, 1.0 / 87178291200.0, 1.0 / 6227020800.0, 1.0 / 479001600.0,
            1.0 / 39916800.0, 1.0 / 3628800.0, 1.0 / 362880.0, 1.0 / 40320.0, 1.0 / 5040.0, 1.0 / 720.0, 1.0 / 120.0, 1.0 / 24.0, 1.0 / 6.0, 0.5, 1.0, 1.0};
        for(const double c : inv) p = p * r + c;
        // 2^k by building the exponent bits (k in [-1022, 1023] here)
        const int64_t bits = (int64_t(k) + 1023) << 52;
        double scale;
        static_assert(sizeof(double) == sizeof(int64_t), "IEEE double");
        std::memcpy(&scale, &bits, sizeof scale);
        return p * scale;
    }
}
