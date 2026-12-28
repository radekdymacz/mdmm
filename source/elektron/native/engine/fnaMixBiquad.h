#pragma once
// A small RBJ biquad toolbox shared by the techno effect kinds (Parametric EQ, Low Duck, Compressor, Dub Echo, Clap Room). Our own code from the public Audio EQ Cookbook
// formulas. Coefficients are designed at control rate (libm allowed, never per sample) in double; the state is double, transposed direct form II, so a long low-frequency
// filter keeps its precision. Nothing here allocates.
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace fna
{
    namespace mix
    {
        inline constexpr double biquadPi = 3.14159265358979323846;

        struct BiquadCoef
        {
            double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;   // a0 normalised to 1

            static BiquadCoef make(const double b0, const double b1, const double b2, const double a0, const double a1, const double a2)
            { return {b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0}; }
            static double clampHz(const double hz, const double rate) { return std::clamp(hz, 5.0, 0.45 * rate); }

            static BiquadCoef lowPass(double hz, const double q, const double rate)
            {
                hz = clampHz(hz, rate);
                const double w = 2.0 * biquadPi * hz / rate, c = std::cos(w), al = std::sin(w) / (2.0 * q);
                return make((1.0 - c) * 0.5, 1.0 - c, (1.0 - c) * 0.5, 1.0 + al, -2.0 * c, 1.0 - al);
            }
            static BiquadCoef highPass(double hz, const double q, const double rate)
            {
                hz = clampHz(hz, rate);
                const double w = 2.0 * biquadPi * hz / rate, c = std::cos(w), al = std::sin(w) / (2.0 * q);
                return make((1.0 + c) * 0.5, -(1.0 + c), (1.0 + c) * 0.5, 1.0 + al, -2.0 * c, 1.0 - al);
            }
            static BiquadCoef peaking(double hz, const double q, const double db, const double rate)
            {
                hz = clampHz(hz, rate);
                const double A = std::pow(10.0, db / 40.0), w = 2.0 * biquadPi * hz / rate, c = std::cos(w), al = std::sin(w) / (2.0 * q);
                return make(1.0 + al * A, -2.0 * c, 1.0 - al * A, 1.0 + al / A, -2.0 * c, 1.0 - al / A);
            }
            static BiquadCoef lowShelf(double hz, const double db, const double rate)
            {
                hz = clampHz(hz, rate);
                const double A = std::pow(10.0, db / 40.0), w = 2.0 * biquadPi * hz / rate, c = std::cos(w), s = std::sin(w) / std::sqrt(2.0), t = 2.0 * std::sqrt(A) * s;   // S = 1
                return make(A * ((A + 1.0) - (A - 1.0) * c + t), 2.0 * A * ((A - 1.0) - (A + 1.0) * c), A * ((A + 1.0) - (A - 1.0) * c - t),
                            (A + 1.0) + (A - 1.0) * c + t, -2.0 * ((A - 1.0) + (A + 1.0) * c), (A + 1.0) + (A - 1.0) * c - t);
            }
            static BiquadCoef highShelf(double hz, const double db, const double rate)
            {
                hz = clampHz(hz, rate);
                const double A = std::pow(10.0, db / 40.0), w = 2.0 * biquadPi * hz / rate, c = std::cos(w), s = std::sin(w) / std::sqrt(2.0), t = 2.0 * std::sqrt(A) * s;
                return make(A * ((A + 1.0) + (A - 1.0) * c + t), -2.0 * A * ((A - 1.0) + (A + 1.0) * c), A * ((A + 1.0) + (A - 1.0) * c - t),
                            (A + 1.0) - (A - 1.0) * c + t, 2.0 * ((A - 1.0) - (A + 1.0) * c), (A + 1.0) - (A - 1.0) * c - t);
            }
        };

        // The Q of each second-order section of a Butterworth filter: 1 section is 12 dB per octave, 2 sections 24, 4 sections 48.
        inline constexpr double butterworthQ(const int sections, const int index)
        {
            constexpr double q1[1] = {0.70710678118654752};
            constexpr double q2[2] = {0.54119610014619698, 1.30656296487637653};
            constexpr double q4[4] = {0.50979557910415917, 0.60134488693504529, 0.89997622313641570, 2.56291544774150617};
            return sections == 1 ? q1[0] : sections == 2 ? q2[index] : q4[index];
        }

        struct BiquadState
        {
            double z1 = 0.0, z2 = 0.0;
            float tick(const BiquadCoef& c, const float x)
            {
                const double xd = double(x), y = c.b0 * xd + z1;
                z1 = c.b1 * xd - c.a1 * y + z2;
                z2 = c.b2 * xd - c.a2 * y;
                return float(y);
            }
            void flush() { if(std::fabs(z1) < 1e-25) z1 = 0.0; if(std::fabs(z2) < 1e-25) z2 = 0.0; }
            void clear() { z1 = z2 = 0.0; }
        };
    }
}
