#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>

// The Machinedrum voices in our own float maths (owner decision, Radek 2026-11-01: every machine in high-performance float C++, "sounds the same" is
// the bar; the recovered integer voices stay as the test oracle). This header holds the switch and the shared float stages; each machine keeps its
// integer control path (pitch envelopes, laws, phases, noise generators: per block, exact, cheap) and renders its per-sample audio here.
//
// Conventions: a word w of the original is the float w / 2^23 (full scale 1.0); the original's fractional multiply is a plain product; a limited
// accumulator-to-word move is a clamp to [-1, 1 - 2^-23] (no floor: the original's -0.5 LSB bias is gone). Recursions that ring for seconds at low
// frequencies run in double (as the MD track chain). State that another machine of the track reads (the P-I delay memory, the Y:$20 scratch word)
// stays in 24-bit words: a float is stored truncated toward zero (no limit cycle on a decaying tail) and saturated.
namespace fna::mdvoice
{
    enum class VoicePath : uint8_t { Float, Exact };
    // FNA_MDVOICE=exact in the environment starts a process on the oracle voices (test and benchmark convenience; read once, never in the audio thread).
    inline VoicePath& defaultPath()
    {
        static VoicePath path = [] { const char* e = std::getenv("FNA_MDVOICE"); return e && std::strcmp(e, "exact") == 0 ? VoicePath::Exact : VoicePath::Float; }();
        return path;
    }

    constexpr size_t blockLength = 32;
    using FloatBlock = std::array<float, blockLength>;
    constexpr float wordScale = 1.0f / 8388608.0f;
    constexpr float maximum = 8388607.0f / 8388608.0f;
    constexpr double wordScaleD = 1.0 / 8388608.0;

    inline float word(const int32_t w) { return float(w) * wordScale; }
    inline double wordD(const int32_t w) { return double(w) * wordScaleD; }
    inline float sat(const float v) { return v < -1.0f ? -1.0f : (v > maximum ? maximum : v); }
    inline double satD(const double v) { return v < -1.0 ? -1.0 : (v > double(maximum) ? double(maximum) : v); }
    // A float to a 24-bit word: truncated toward zero, saturated.
    inline int32_t toWord(const float v)
    {
        const float s = v * 8388608.0f;
        return s >= 8388607.0f ? 8388607 : (s <= -8388608.0f ? -8388608 : int32_t(s));
    }
    // A state that decays toward zero flushes under `tiny` (no denormals, the tail ends).
    inline void flush(float& v, const float tiny = 1.0e-12f) { if(v < tiny && v > -tiny) v = 0.0f; }
    inline void flush(double& v, const double tiny = 1.0e-12) { if(v < tiny && v > -tiny) v = 0.0; }

    // The leaky one-pole of the P-I family: out[n] = the limited state before the update; state += k (in[n] - out[n]).
    inline void leaky(float& state, const float k, const float* __restrict in, float* __restrict out)
    {
        float s = state;
        for(size_t n = 0; n < blockLength; ++n) { const float o = sat(s); out[n] = o; s += k * (in[n] - o); }
        flush(s);
        state = s;
    }

    // A bank of N independent two-pole resonators driven by one input and summed into `bus`: y[n+1] = y[n] + c1 sat(y[n]) + c0 y[n-1] + c2 x[n] (the
    // original's accumulator form; y[n-1] is the limited previous output), bus[n] += y[n+1]. Structure of arrays, the mode loop innermost (it vectorises:
    // the modes are independent), double states (low modes with radius near 1 ring for seconds). Linear pass first: while no mode and no partial bus sum
    // reaches full scale (the bound |bus| + sum |y_j| stays under it) the limits are no-ops and y[n+1] = (1 + c1) y[n] + c0 y[n-1] + c2 x[n] with one
    // sum a sample; otherwise the block runs again from the same state with the original's limits (each mode's fed-back output, the bus after each
    // mode's add, the state stored limited).
    template<size_t N> struct ModalBank
    {
        alignas(16) std::array<double, N> y{}, y1{};
        alignas(16) std::array<double, N> a{}, c0{}, c2{};   // a = 1 + c1
        void clear() { y = {}; y1 = {}; }
        void run(const float* __restrict in, float* __restrict bus)
        {
            double Y[N], P[N], A[N], C0[N], C2[N];
            for(size_t j = 0; j < N; ++j) { Y[j] = y[j]; P[j] = y1[j]; A[j] = a[j]; C0[j] = c0[j]; C2[j] = c2[j]; }
            float bound = 0.0f;
            alignas(16) float sum[blockLength];
            for(size_t n = 0; n < blockLength; ++n)
            {
                const double x = double(in[n]);
                double s = 0.0, m = 0.0;
                for(size_t j = 0; j < N; ++j)
                {
                    const double next = A[j] * Y[j] + C0[j] * P[j] + C2[j] * x;
                    P[j] = Y[j];
                    Y[j] = next;
                    s += next;
                    m += next < 0.0 ? -next : next;
                }
                sum[n] = float(s);
                const float b = (bus[n] < 0.0f ? -bus[n] : bus[n]) + float(m);
                bound = b > bound ? b : bound;
            }
            if(bound < maximum)
            {
                for(size_t n = 0; n < blockLength; ++n) bus[n] += sum[n];
                for(size_t j = 0; j < N; ++j) { flush(Y[j]); flush(P[j]); y[j] = Y[j]; y1[j] = P[j]; }
                return;
            }
            for(size_t j = 0; j < N; ++j) { Y[j] = y[j]; P[j] = y1[j]; }
            for(size_t n = 0; n < blockLength; ++n)
            {
                const double x = double(in[n]);
                float v = bus[n];
                for(size_t j = 0; j < N; ++j)
                {
                    const double o = satD(Y[j]);
                    const double next = Y[j] + (A[j] - 1.0) * o + C0[j] * P[j] + C2[j] * x;
                    P[j] = o;
                    Y[j] = next;
                    v = sat(v + float(next));
                }
                bus[n] = v;
            }
            for(size_t j = 0; j < N; ++j) { y[j] = satD(Y[j]); y1[j] = P[j]; }
        }
    };
}
