#pragma once
// The Monomachine oscillator machines' decimating filter in float (the product path since 2026-10-31, owner decision "as long as it sounds the same";
// the integer transliteration fnaMmDecimator.h stays as the test oracle). What the original routine is, in DSP terms (read from its instruction order):
// a fifth-order IIR in parallel form, run at the lane rate. Three all-pole sections (two second-order, one first-order) are fed by the same input
// times the input gain g:
//     u[n] = g x[n] - 2 (c0 u[n-2] + c2 u[n-1]),   v[n] = g x[n] - 2 (c4 v[n-2] + c6 v[n-1]),   w[n] = g x[n] - 2 c8 w[n-1]
// and the numerator is taken only once per output frame (the decimation), from the sections' states before the frame's last input:
//     y = 2^shift (c1 u[n-2] + c3 u[n-1] + c5 v[n-2] + c7 v[n-1] + c9 w[n-1])
// SID-6581 runs it with 12 inputs per frame (innerLoops 10), DPRO-WAVE / DPRO-BBOX with 4. The integer original rounds every section output to 24 bits;
// the float one does not (its rounding noise, about -140 dB, is gone). No saturation inside: the sections' DC gain is about 0.1 (SID) and the input is
// a lane in [-1, 1]; the output word is clamped as the original's limiter does.
#include "fnaMmDsp.h"
#include <cstddef>
#include <cstdint>

// The float voices' former fast-math scope (docs/PERF-AUDIT.md section 8.7). It was `clang fp contract(fast)`, which fused multiply-adds only where
// clang targets an FMA unit (macOS arm64), so the same render differed between macOS arm64 and macOS x86_64, Linux GCC and WebAssembly (CI 2026-11-01).
// Every target now rounds each product and sum separately (-ffp-contract=off, CMakeLists.txt): the macro stays empty so the call sites keep their scope marks.
#define FNA_MM_FLOAT_FAST

namespace fna::mm
{
    // The frame as one linear map (the run is linear and time-invariant): the five section states S and the frame's n inputs x give the output and the next
    // states, out = Os.S + Ox.x and S' = Ss.S + Sx.x. The matrices are computed once, in double, by running the recurrence above on unit vectors; a frame
    // is then n + 5 independent multiply-adds into an 8-wide accumulator (no serial dependency: the 12 x 3 recursive steps of a SID frame become one
    // vectorisable sweep). Rows: input k (0..n-1), then state i; columns 0..4 the next states, 5 the output.
    struct FloatDecimator
    {
        static constexpr int kMaxInputs = 12, kRows = kMaxInputs + 5;
        alignas(16) float m[kRows][8] = {};
        int perFrame = 12;       // inputs per output frame (innerLoops + 2)

        FloatDecimator() = default;
        FloatDecimator(const int32_t* const words, const int32_t gainWord, const int innerLoops, const int outputShift, const double level = 1.0)
        {
            double c[10];
            for(int i = 0; i < 10; ++i) c[i] = double(words[i]) / 8388608.0;
            const double g = double(gainWord) / 8388608.0, outScale = double(1 << outputShift) * level;
            perFrame = innerLoops + 2;
            const int n = perFrame;
            // one frame of the recurrence (state u[n-2], u[n-1], v[n-2], v[n-1], w[n-1])
            const auto frame = [&](double S[5], const double* x, double& out) {
                const auto step = [&](const double in) {
                    const double gx = g * in;
                    const double u = gx - 2.0 * (c[0] * S[0] + c[2] * S[1]);
                    const double v = gx - 2.0 * (c[4] * S[2] + c[6] * S[3]);
                    const double w = gx - 2.0 * c[8] * S[4];
                    S[0] = S[1]; S[1] = u; S[2] = S[3]; S[3] = v; S[4] = w;
                };
                for(int k = 0; k < n - 1; ++k) step(x[k]);
                out = outScale * (c[1] * S[0] + c[3] * S[1] + c[5] * S[2] + c[7] * S[3] + c[9] * S[4]);
                step(x[n - 1]);
            };
            for(int row = 0; row < n + 5; ++row)
            {
                double S[5] = {}, x[kMaxInputs] = {}, out = 0;
                if(row < n) x[row] = 1.0; else S[row - n] = 1.0;
                frame(S, x, out);
                const int r = row < n ? row : kMaxInputs + (row - n);
                for(int j = 0; j < 5; ++j) m[r][j] = float(S[j]);
                m[r][5] = float(out);
            }
        }
    };

    // Float to an output word, as the original's limiter stores a fraction (truncation toward minus infinity is not kept: a half-LSB difference).
    inline int32_t floatToWord(const float v)
    {
        const float s = v * 8388608.0f;
        if(!(s < 8388607.0f)) return s != s ? 0 : 0x7fffff;
        if(s < -8388608.0f) return -0x800000;
        return int32_t(s);
    }

    // `in`: frames x perFrame lane samples (fractions); `state`: the five section states (u[n-2], u[n-1], v[n-2], v[n-1], w[n-1]); every frame is written
    // twice to `out` (left, right words).
    inline void runFloatDecimator(float* const __restrict state, const FloatDecimator& f, const float* __restrict in, const size_t frames,
                                  int32_t* const __restrict out)
    {
        // no FNA_MM_FLOAT_FAST here: measured slower (a fused multiply-add lengthens the accumulators' dependency chain, SID 221 -> 287 ns a block)
        const int n = f.perFrame;
        float S[5] = {state[0], state[1], state[2], state[3], state[4]};
        for(size_t frame = 0; frame < frames; ++frame)
        {
            alignas(16) float acc[8] = {};
            for(int i = 0; i < 5; ++i)
            {
                const float s = S[i];
                const float* const row = f.m[FloatDecimator::kMaxInputs + i];
                for(int j = 0; j < 8; ++j) acc[j] += s * row[j];
            }
            for(int k = 0; k < n; ++k)
            {
                const float x = in[k];
                const float* const row = f.m[k];
                for(int j = 0; j < 8; ++j) acc[j] += x * row[j];
            }
            for(int i = 0; i < 5; ++i) S[i] = acc[i];
            const int32_t word = floatToWord(acc[5]);
            out[2 * frame] = word; out[2 * frame + 1] = word;
            in += n;
        }
        // tiny-tail flush (WebAssembly has no flush-to-zero): a silent lane lets the sections decay into subnormals otherwise
        for(int i = 0; i < 5; ++i) state[i] = (S[i] > -1.0e-20f && S[i] < 1.0e-20f) ? 0.0f : S[i];
    }
}
