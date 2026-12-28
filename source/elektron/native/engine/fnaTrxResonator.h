#pragma once

#include "fnaTrxArith.h"

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna::trxArith
{
    // The pitch-indexed resonators of the recovered percussion machines (docs/DSP-MD.md (TRX-CH (closed hi-hat) machine review) ...): a resonator is two
    // words read from the pole-angle and pole-radius tables at the pitch index plus a Q-row offset,
    //
    //   c1 = angle[pidx + offsetA[row]],  c2 = radius[pidx + offsetB[row]]       (24-bit address arithmetic)
    //   P  = lim(-2 c2 c2),  aPre = 4 c1 c2,  R = lim(aPre),  Q = lim(2^22 - aPre - P)     (fractions of 2^23)
    //
    // and run as the direct-form sections below. The tables (4096 words each, logical index -2048 .. 2047, and the
    // 128-row offset tables) are borrowed through PitchView, from the original words (engine/romTables/) or from FNA's
    // closed forms (fnaTrxPitchTables.h).
    struct PitchView
    {
        static constexpr int firstIndex = -2048, spanLength = 4096, rowCount = 128;
        const int32_t* offsetA = nullptr;   // 128 words, pole-angle index offset by Q row
        const int32_t* offsetB = nullptr;   // 128 words, pole-radius index offset by Q row
        const int32_t* angle = nullptr;     // c1 words, index -2048 .. 2047
        const int32_t* radius = nullptr;    // c2 words, index -2048 .. 2047
        [[nodiscard]] bool valid() const { return offsetA && offsetB && angle && radius; }
    };

    // Both offset families lie in [-577, 0], so a pitch index in [-1471, 2047] keeps both table indices inside the span
    // for every row; this is the domain of the contract (the CPU writers produce 0x2c0 .. 0x7ff).
    constexpr int32_t minimumPitchIndex = -1471, maximumPitchIndex = 2047;
    inline bool pitchSupported(int32_t pidx, int32_t row)
    {
        return row >= 0 && row < PitchView::rowCount && pidx >= minimumPitchIndex && pidx <= maximumPitchIndex;
    }
    // Table steps per octave of pole frequency: 2048 / log2(1000), the pole angle being 20 Hz * 1000^(index / 2048).
    constexpr double pitchIndexPerOctave = 205.50315033589563;
    // Moves a pitch index along the table by the octaves of a frequency ratio, inside the contract domain.
    inline int32_t shiftedPitchIndex(int32_t pidx, double ratio)
    {
        if(ratio == 1.0) return pidx;
        const double moved = std::floor(double(pidx) + pitchIndexPerOctave * std::log2(ratio) + 0.5);
        return int32_t(moved < minimumPitchIndex ? minimumPitchIndex : moved > maximumPitchIndex ? maximumPitchIndex : moved);
    }

    struct Coefficients
    {
        int32_t p = 0, r = 0, q = 0;
        bool operator==(const Coefficients& o) const { return p == o.p && r == o.r && q == o.q; }
    };

    // false (nothing written) when the view is incomplete or the pitch index and row are outside the contract domain.
    inline bool coefficients(const PitchView& view, int32_t pidx, int32_t row, Coefficients& out)
    {
        if(!view.valid() || !pitchSupported(pidx, row)) return false;
        const int32_t i1 = pidx + view.offsetA[row], i2 = pidx + view.offsetB[row];
        if(i1 < PitchView::firstIndex || i1 >= PitchView::firstIndex + PitchView::spanLength ||
           i2 < PitchView::firstIndex || i2 >= PitchView::firstIndex + PitchView::spanLength) return false;
        const int64_t c1 = view.angle[i1 - PitchView::firstIndex], c2 = view.radius[i2 - PitchView::firstIndex];
        const int64_t aPre = 2 * mpy(c1, c2);
        out.p = lim(-mpy(c2, c2));
        out.r = lim(aPre);
        out.q = lim(up24(0x400000) - aPre - up24(out.p));
        return true;
    }

    // One sample of the all-pole section: y = lim(2 (P y[-2] + R y[-1] + Q x)).
    inline int32_t allPole(const Coefficients& c, int32_t y2, int32_t y1, int32_t x)
    {
        return lim(2 * (mpy(c.p, y2) + mpy(c.r, y1) + mpy(c.q, x)));
    }
    // One sample of the resonant second-difference high-pass: zeros 0.5, -1, 0.5 and poles P, R.
    inline int32_t highPass(const Coefficients& c, int32_t x2, int32_t x1, int32_t x0, int32_t y2, int32_t y1)
    {
        return lim(2 * (mpy(0x400000, x2) + mpy(-0x800000, x1) + mpy(0x400000, x0) + mpy(c.p, y2) + mpy(c.r, y1)));
    }
}
