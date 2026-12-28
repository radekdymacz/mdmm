#pragma once

#include "fnaMmArith.h"

#include <cstdint>

namespace fna::mmInterp
{
    // Shared fixed-point pieces of the Monomachine chain stages that resample with linear interpolation (the DSP routine at P:$397 and the
    // position tables that feed it): docs/MACHINES.md (MM sample-rate reduction and delay (review record)). Accumulators are 56 bits held in int64, words are 24 bits.

    // Convergent round of an accumulator to its high word (RND, MACR): add half, clear the low word, clear bit 24 on an exact tie.
    inline int64_t round(int64_t v)
    {
        v += 0x800000;
        if((v & 0xffffff) == 0) v &= ~int64_t(0x1000000);
        return v & ~int64_t(0xffffff);
    }
    // mpysu y0,x0,b ; dmac ss y0,x1,b : a signed gain times (signed high word : unsigned low word), the low product shifted down 24
    inline int64_t product(int64_t gain, int64_t high, int64_t low)
    {
        return 2 * gain * high + ((2 * gain * (low & 0xffffff)) >> 24);
    }
    // The loop `add y,a ; add x0,b ; and x1,b` over `count` positions: integer parts (24-bit words) and 23-bit fractions.
    inline void positions(int64_t start, int64_t step, int32_t fracStep, uint32_t startLow, int32_t* high, int32_t* frac, int count)
    {
        int64_t a = start;
        int64_t f = startLow >> 1;
        for(int k = 0; k < count; ++k)
        {
            high[k] = mmArith::wrap24(a >> 24);
            frac[k] = int32_t(f);
            a += step;
            f = (f + fracStep) & 0x7fffff;
        }
    }
    // s0 + f * (s1 - s0), rounded (mpy -x1,y0 ; add x1 ; macr x1,y0); f is a 23-bit fraction
    inline int32_t lerp(int64_t s0, int64_t s1, int64_t f)
    {
        int64_t a = -2 * s0 * f;
        a += mmArith::acc(s0);
        a += 2 * s1 * f;
        return mmArith::lim(round(a));
    }
}
