#pragma once

#include "fnaMdVoiceFloat.h"
#include "fnaTrxHatTables.h"
#include "fnaTrxResonator.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

// The float stages shared by the TRX voices (mdvoice::VoicePath::Float, fnaMdVoiceFloat.h): the pitch-indexed resonators of fnaTrxResonator.h in
// double (their poles sit close to the unit circle: the recursions run in double, where a scalar chain costs the same as in float), blocks of 32.
// A machine keeps its integer control path and its integer generators (oscillators, Fibonacci noise, envelopes) and runs the filter sections here.
//
// The original limits (saturates) at the end of every filter section. A limit that never bites is a no-op, so a block is run FIRST without limits
// (L = false: the recursion has no clamp on its dependent chain, a Peak records the largest value any limit point saw) and, only when that peak
// reached full scale, run AGAIN from the saved state with the limits (L = true): the two are the same code. Hot voices do reach full scale, the
// redo keeps the original's behaviour there (a limited value that feeds back is the limited one).
namespace fna::trxfloat
{
    constexpr size_t blockLength = mdvoice::blockLength;
    using Vec = std::array<double, blockLength>;

    // A resonator's three coefficient words as doubles, doubled for the 2 * (...) of the section.
    struct Cf
    {
        double p2 = 0, r2 = 0, q2 = 0;
        Cf() = default;
        explicit Cf(const trxArith::Coefficients& c) : p2(2.0 * mdvoice::wordD(c.p)), r2(2.0 * mdvoice::wordD(c.r)), q2(2.0 * mdvoice::wordD(c.q)) {}
    };

    struct Peak
    {
        double m = 0;
        void see(const double v) { const double a = v < 0 ? -v : v; m = a > m ? a : m; }
        [[nodiscard]] bool hit() const { return m >= double(mdvoice::maximum); }
    };

    // A limit point: the clamp when L, otherwise a no-op that records the value.
    template<bool L> inline double lm(const double v, Peak& pk)
    {
        pk.see(v);
        if constexpr(L) return mdvoice::satD(v);
        else return v;
    }

    // The sections as one-sample steppers: a voice runs ONE sample loop with all its sections in it (they are chains of their own, so the out-of-order core
    // overlaps them: the loop costs about its longest recursion, not the sum of the sections as one pass per section would).
    struct Ap
    {
        double y2 = 0, y1 = 0;
        void clear() { y2 = y1 = 0; }
        void flush() { mdvoice::flush(y2); mdvoice::flush(y1); }
        template<bool L> inline double step(const Cf& c, const double x, Peak& pk)
        {
            const double v = lm<L>((c.p2 * y2 + c.q2 * x) + c.r2 * y1, pk);
            y2 = y1; y1 = v;
            return v;
        }
    };
    struct Hp
    {
        double x2 = 0, x1 = 0, y2 = 0, y1 = 0;
        void clear() { x2 = x1 = y2 = y1 = 0; }
        void flush() { mdvoice::flush(x2); mdvoice::flush(x1); mdvoice::flush(y2); mdvoice::flush(y1); }
        template<bool L> inline double step(const Cf& c, const double x, Peak& pk)
        {
            const double v = lm<L>(((x - 2.0 * x1 + x2) + c.p2 * y2) + c.r2 * y1, pk);
            x2 = x1; x1 = x; y2 = y1; y1 = v;
            return v;
        }
    };

    // y = lim(2 (P y[-2] + R y[-1] + Q x)); in and out may not alias.
    template<bool L> inline void allPole(const Cf& c, Ap& s, const double* __restrict x, double* __restrict y, Peak& pk)
    {
        double y2 = s.y2, y1 = s.y1;
        for(size_t k = 0; k < blockLength; ++k)
        {
            const double v = lm<L>((c.p2 * y2 + c.q2 * x[k]) + c.r2 * y1, pk);
            y2 = y1; y1 = v; y[k] = v;
        }
        s.y2 = y2; s.y1 = y1;
    }

    // The resonant second-difference high-pass: y = lim(2 (0.5 x[-2] - x[-1] + 0.5 x + P y[-2] + R y[-1])). The input history lives in the section.
    template<bool L> inline void highPass(const Cf& c, Hp& s, const double* __restrict x, double* __restrict y, Peak& pk)
    {
        alignas(16) double ff[blockLength];
        ff[0] = x[0] - 2.0 * s.x1 + s.x2;
        ff[1] = x[1] - 2.0 * x[0] + s.x1;
        for(size_t k = 2; k < blockLength; ++k) ff[k] = x[k] - 2.0 * x[k - 1] + x[k - 2];
        double y2 = s.y2, y1 = s.y1;
        for(size_t k = 0; k < blockLength; ++k)
        {
            const double v = lm<L>((ff[k] + c.p2 * y2) + c.r2 * y1, pk);
            y2 = y1; y1 = v; y[k] = v;
        }
        s.x2 = x[blockLength - 2]; s.x1 = x[blockLength - 1];
        s.y2 = y2; s.y1 = y1;
    }

    // The two-sample delay: out[k] = in[k - 2], the first two from the history (older, newer) the section had before the block.
    inline void delay2(const double older, const double newer, const double* __restrict in, double* __restrict out)
    {
        out[0] = older; out[1] = newer;
        for(size_t k = 2; k < blockLength; ++k) out[k] = in[k - 2];
    }

    // The six square-wave windows of the hat family added into x (x holds the noise or zero): x += window * gain, window k read from offset[k] (advanced by
    // one block, modulo its period). The original limits after each add: a linear pass first, and only when a sum reaches full scale the same adds again
    // with the limit after each. gain[k] is the window gain as a float of the word scale (window word x gain word / 2^46 is applied here).
    inline void windowSum(const int32_t* windows, const std::array<int32_t, TrxHatFnaTables::windowCount>& gainWords, std::array<int32_t, TrxHatFnaTables::windowCount>& offset, Vec& x)
    {
        constexpr size_t count = TrxHatFnaTables::windowCount;
        const Vec first = x;
        std::array<int32_t, count> start = offset;
        std::array<double, count> gain{};
        for(size_t k = 0; k < count; ++k) gain[k] = mdvoice::wordD(gainWords[k]) * mdvoice::wordScaleD;
        Peak pk;
        for(size_t k = 0; k < count; ++k)
        {
            const int32_t* window = windows + TrxHatFnaTables::base[k];
            const int32_t period = int32_t(TrxHatFnaTables::period[k]);
            int32_t pos = offset[k];
            size_t i = 0;
            while(i < blockLength)
            {
                const size_t run = std::min(size_t(period - pos), blockLength - i);
                for(size_t j = 0; j < run; ++j) { const double v = x[i + j] + double(window[pos + int32_t(j)]) * gain[k]; pk.see(v); x[i + j] = v; }
                i += run; pos += int32_t(run);
                if(pos == period) pos = 0;
            }
            offset[k] = pos;
        }
        if(!pk.hit()) return;
        x = first;
        for(size_t k = 0; k < count; ++k)
        {
            const int32_t* window = windows + TrxHatFnaTables::base[k];
            const int32_t period = int32_t(TrxHatFnaTables::period[k]);
            int32_t pos = start[k];
            for(size_t i = 0; i < blockLength; ++i)
            {
                x[i] = mdvoice::satD(x[i] + double(window[pos]) * gain[k]);
                if(++pos == period) pos = 0;
            }
        }
    }

    inline void toVec(const int32_t* w, Vec& v) { for(size_t k = 0; k < blockLength; ++k) v[k] = double(w[k]) * mdvoice::wordScaleD; }

    // Run a block with the limits only when they bite. `run(limit, pk)` is the block's body, a generic lambda taking the limit flag as a std::bool_constant
    // and a Peak; `state` is the recursive state it mutates and `hot` the voice's memory of whether the last block reached full scale. Cool: the block runs
    // without the clamps on the dependent chains, and when its Peak reached full scale it runs again from the saved state with them. Hot: it runs with the
    // clamps at once (a hot voice would pay for both runs) and, when its Peak stays under full scale, the voice is cool again for the next block.
    template<class State, class Run> inline void limitedOrNot(State& state, bool& hot, Run&& run)
    {
        Peak pk;
        if(hot) { run(std::true_type{}, pk); hot = pk.hit(); return; }
        const State saved = state;
        run(std::false_type{}, pk);
        if(pk.hit()) { state = saved; Peak again; run(std::true_type{}, again); hot = true; }
    }
}
