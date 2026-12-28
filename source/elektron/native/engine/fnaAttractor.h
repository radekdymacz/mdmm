#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <type_traits>

// The attractor core (docs/PHYSICS-MACHINES.md, "One attractor core for the voice and the modulator"). FNA design, own code, from published maths only:
// Lorenz 1963, Chen and Ueta 1999, Rossler 1976, Lu and Chen 2002, Chua 1983 / Matsumoto 1984, Sprott 1997 (jerk functions), Rikitake 1958,
// Hindmarsh and Rose 1984, Rabinovich and Fabrikant 1979, Lorenz 1984; fixed-step Runge-Kutta 4 (any numerical analysis text). docs/PROVENANCE.md lists them.
//
// What lives here: the systems as data (`table`, generated from contract/schema/attractors.json + attractors.measured.json by scripts/fna-attractors.mjs),
// one derivative template per system, the RK4 step, the blow-up guard and the Character tables (the constant, the centre, the half-extent and the
// orbit time of each axis, measured offline at 16 points of the Character range by fnaAttractorMeasure). What does not live here: any timing policy.
// The Chaos modulator (fnaModChaos.h) calls it on its control lattice; the CHAOS voice (fnaChaosVoice.h) at audio rate. No allocation, no lock, no
// virtual call; all maths in double.
//
// Constants as the three-vector `c` (the owner copies `base` and replaces the tuned one): Lorenz sigma rho beta; Chen a b c; Rossler a b c; Lu a b c;
// Chua alpha beta - (m0 -1.143 and m1 -0.714 fixed); Sprott A; Rikitake mu a; Hindmarsh-Rose I (a 1, b 3, c 1, d 5, r 0.006, s 4, xR -1.6 fixed);
// Rabinovich-Fabrikant alpha gamma; Lorenz-84 F G b (a 0.25 fixed).
namespace fna::attractor
{
    constexpr int systemCount = 10;
    constexpr int characterPoints = 16;   // the measured Character grid: knob k = i x 127 / 15

    // One Character grid point, measured offline: the tuned constant there, the centre and half-extent of each coordinate over a long run, the
    // dominant period (model time) of each coordinate (the autocorrelation peak), how regular that period is (the peak's height, 1 = a pure orbit) and a state on the
    // attractor of that constant (where a voice starts, so a note never integrates a transient).
    struct Point
    {
        double constant, centre[3], scale[3], loop[3], regularity, start[3];
    };

    // One system. The first block belongs to the modulator (the classic constant at knob 64, its fixed step and its loop time on z), the second to the voice
    // (the tuned constant at Character 0 = a periodic orbit and at 127 = full chaos, the largest stable step, the transient to discard, a start point).
    struct Spec
    {
        const char* key;
        const char* name;
        double base[3];
        uint8_t tuned;
        double lo, hi, h, loop;
        double start[3], centre[3], scale[3];
        double periodic, chaotic, hv, transient;
        double vstart[3];
        Point points[characterPoints];
    };

#include "generated/fnaAttractorTable.h"

    inline const Spec& spec(const int s) { return table[s < 0 ? 0 : s >= systemCount ? systemCount - 1 : s]; }

    // The tuned constant of the Character knob (0 = periodic .. 127 = chaotic), a straight line between the two ends.
    inline double characterConstant(const Spec& sp, const double knob)
    {
        const double k = knob < 0.0 ? 0.0 : knob > 127.0 ? 127.0 : knob;
        return sp.periodic + (sp.chaotic - sp.periodic) * (k / 127.0);
    }
    // The measured columns at a Character knob, interpolated linearly between the 16 grid points (the start state is the nearest point's).
    inline Point characterAt(const Spec& sp, const double knob)
    {
        const double k = knob < 0.0 ? 0.0 : knob > 127.0 ? 127.0 : knob;
        const double p = k * double(characterPoints - 1) / 127.0;
        int i = int(p);
        if(i >= characterPoints - 1) i = characterPoints - 2;
        const double f = p - double(i);
        const Point& a = sp.points[i];
        const Point& b = sp.points[i + 1];
        Point out{};
        out.constant = characterConstant(sp, k);
        out.regularity = a.regularity + (b.regularity - a.regularity) * f;
        for(int j = 0; j < 3; ++j) out.start[j] = f < 0.5 ? a.start[j] : b.start[j];
        for(int j = 0; j < 3; ++j)
        {
            out.centre[j] = a.centre[j] + (b.centre[j] - a.centre[j]) * f;
            out.scale[j] = a.scale[j] + (b.scale[j] - a.scale[j]) * f;
            out.loop[j] = a.loop[j] + (b.loop[j] - a.loop[j]) * f;
        }
        return out;
    }

    template <int S> inline void derivative(const double* y, const double* c, double* d)
    {
        if constexpr(S == 0) { d[0] = c[0] * (y[1] - y[0]); d[1] = y[0] * (c[1] - y[2]) - y[1]; d[2] = y[0] * y[1] - c[2] * y[2]; }                                  // Lorenz: sigma, rho, beta
        else if constexpr(S == 1) { d[0] = c[0] * (y[1] - y[0]); d[1] = (c[2] - c[0]) * y[0] - y[0] * y[2] + c[2] * y[1]; d[2] = y[0] * y[1] - c[1] * y[2]; }    // Chen: a, b, c
        else if constexpr(S == 2) { d[0] = -y[1] - y[2]; d[1] = y[0] + c[0] * y[1]; d[2] = c[1] + y[2] * (y[0] - c[2]); }                                          // Rossler: a, b, c
        else if constexpr(S == 3) { d[0] = c[0] * (y[1] - y[0]); d[1] = -y[0] * y[2] + c[2] * y[1]; d[2] = y[0] * y[1] - c[1] * y[2]; }                            // Lu: a, b, c
        else if constexpr(S == 4)                                                                                                                                    // Chua: alpha, beta, the piecewise-linear diode g(x)
        {
            const double x = y[0], g = -0.714 * x + 0.5 * (-1.143 + 0.714) * (std::fabs(x + 1.0) - std::fabs(x - 1.0));
            d[0] = c[0] * (y[1] - x - g); d[1] = x - y[1] + y[2]; d[2] = -c[1] * y[1];
        }
        else if constexpr(S == 5) { d[0] = y[1]; d[1] = y[2]; d[2] = -c[0] * y[2] - y[1] + std::fabs(y[0]) - 1.0; }                                                 // Sprott jerk: A
        else if constexpr(S == 6) { d[0] = -c[0] * y[0] + y[1] * y[2]; d[1] = -c[0] * y[1] + (y[2] - c[1]) * y[0]; d[2] = 1.0 - y[0] * y[1]; }                    // Rikitake: mu, a
        else if constexpr(S == 7)                                                                                                                                    // Hindmarsh-Rose: I
        {
            const double x = y[0];
            d[0] = y[1] - x * x * x + 3.0 * x * x - y[2] + c[0]; d[1] = 1.0 - 5.0 * x * x - y[1]; d[2] = 0.006 * (4.0 * (x + 1.6) - y[2]);
        }
        else if constexpr(S == 8)                                                                                                                                    // Rabinovich-Fabrikant: alpha, gamma
        {
            d[0] = y[1] * (y[2] - 1.0 + y[0] * y[0]) + c[1] * y[0]; d[1] = y[0] * (3.0 * y[2] + 1.0 - y[0] * y[0]) + c[1] * y[1]; d[2] = -2.0 * y[2] * (c[0] + y[0] * y[1]);
        }
        else                                                                                                                                                         // Lorenz-84: F, G, b
        {
            d[0] = -0.25 * y[0] - y[1] * y[1] - y[2] * y[2] + 0.25 * c[0]; d[1] = -y[1] + y[0] * y[1] - c[2] * y[0] * y[2] + c[1]; d[2] = -y[2] + c[2] * y[0] * y[1] + y[0] * y[2];
        }
    }
    template <int S> inline void rk4(double* y, const double* c, const double h)
    {
        double k1[3], k2[3], k3[3], k4[3], t[3];
        derivative<S>(y, c, k1);
        for(int i = 0; i < 3; ++i) t[i] = y[i] + 0.5 * h * k1[i];
        derivative<S>(t, c, k2);
        for(int i = 0; i < 3; ++i) t[i] = y[i] + 0.5 * h * k2[i];
        derivative<S>(t, c, k3);
        for(int i = 0; i < 3; ++i) t[i] = y[i] + h * k3[i];
        derivative<S>(t, c, k4);
        for(int i = 0; i < 3; ++i) y[i] += h * (k1[i] + 2.0 * k2[i] + 2.0 * k3[i] + k4[i]) / 6.0;
    }

    // Calls f(std::integral_constant<int, S>{}) with the system as a compile-time constant: one switch per tick or block, never per sample.
    template <class F> inline auto dispatch(const int system, F&& f)
    {
        switch(system)
        {
        case 0: return f(std::integral_constant<int, 0>{});
        case 1: return f(std::integral_constant<int, 1>{});
        case 2: return f(std::integral_constant<int, 2>{});
        case 3: return f(std::integral_constant<int, 3>{});
        case 4: return f(std::integral_constant<int, 4>{});
        case 5: return f(std::integral_constant<int, 5>{});
        case 6: return f(std::integral_constant<int, 6>{});
        case 7: return f(std::integral_constant<int, 7>{});
        case 8: return f(std::integral_constant<int, 8>{});
        default: return f(std::integral_constant<int, 9>{});
        }
    }
    // One RK4 step of any system (for the offline tool and the tests; the owners dispatch once per tick or block).
    inline void step(const int system, double* y, const double* c, const double h)
    {
        dispatch(system, [&](auto s) { rk4<decltype(s)::value>(y, c, h); return 0; });
    }

    // The largest Lyapunov exponent (per model time unit) by the renormalised two-trajectory method (Benettin, Galgani, Giorgilli, Strelcyn 1980): a companion a
    // distance d0 from the orbit is brought back to d0 along the separation every 20 steps and the mean log growth is the exponent. Offline: for the tests, the measure
    // tool and the picture's readout (never in the audio callback).
    inline double lyapunov(const int system, const double* c, const double h, const double* start, const double transient, const double time)
    {
        double a[3] = {start[0], start[1], start[2]}, b[3];
        const double d0 = 1e-8;
        const long pre = long(transient / h), n = long(time / (h * 20.0));
        double sum = 0.0;
        dispatch(system, [&](auto s) {
            for(long i = 0; i < pre; ++i) rk4<decltype(s)::value>(a, c, h);
            for(int j = 0; j < 3; ++j) b[j] = a[j];
            b[0] += d0;
            for(long i = 0; i < n; ++i)
            {
                for(int j = 0; j < 20; ++j) { rk4<decltype(s)::value>(a, c, h); rk4<decltype(s)::value>(b, c, h); }
                const double dx = b[0] - a[0], dy = b[1] - a[1], dz = b[2] - a[2], d = std::sqrt(dx * dx + dy * dy + dz * dz);
                if(!(d > 0.0) || !std::isfinite(d)) { sum = std::nan(""); return 0; }
                sum += std::log(d / d0);
                const double k = d0 / d;
                b[0] = a[0] + dx * k; b[1] = a[1] + dy * k; b[2] = a[2] + dz * k;
            }
            return 0;
        });
        return sum / (double(n) * 20.0 * h);
    }

    // The blow-up guard: false when a coordinate is not finite or lies further than `factor` x the half-extent from the centre.
    inline bool within(const double* y, const double* centre, const double* scale, const double factor)
    {
        for(int i = 0; i < 3; ++i)
        {
            if(!std::isfinite(y[i])) return false;
            if(std::fabs(y[i] - centre[i]) > factor * scale[i]) return false;
        }
        return true;
    }
}
