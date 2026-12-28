#pragma once

#include <cstddef>

#include "fnaMmArith.h"

#include <array>
#include <cstdint>

namespace fna
{
    // The gain application of the Monomachine track chain (P:$901..$911, docs/MACHINES.md (Monomachine track chain and effects (OS 1.32b)) S12, first half): the 48-bit samples of
    // both channels are multiplied with the gain ramps of MmPanGain, scaled by 16, and delayed by one frame (each loop pass emits the
    // product of the previous pass). The held last products are the state (X(B+$112), Y(B+$112)).
    struct MmGainApply
    {
        struct Sample { int32_t high = 0, low = 0; };    // a 48-bit sample as the X word and the Y word of one address
        using Block = std::array<Sample, 16>;

        int32_t heldLeft = 0, heldRight = 0;

        // left, right: 16 frames. ramp: Y:$20.. (sine side, cosine side per frame). Outputs: left[17] (x:$0..$10) and right[17]
        // (x:$11..$21, the last one is written by the next stage's first instruction); the last products stay held.
        void step(const Block& left, const Block& right, const std::array<int32_t, 32>& ramp,
                  std::array<int32_t, 17>& outLeft, std::array<int32_t, 17>& outRight)
        {
            using namespace mmArith;
            int64_t a = acc(heldLeft), b = acc(heldRight);
            for(size_t k = 0; k < 16; ++k)
            {
                outLeft[k] = lim(a);
                outRight[k] = lim(b);
                const int64_t y1 = ramp[2 * k], y0 = ramp[2 * k + 1];
                a = product(y0, left[k]);
                b = product(y1, right[k]);
            }
            outLeft[16] = lim(a);
            outRight[16] = lim(b);
            heldLeft = lim(a);
            heldRight = lim(b);
        }

    private:
        // mpysu y,x0 (signed gain times the unsigned low word), then dmac ss y,x1 (high word) with the first product shifted
        // down 24, then asl #4.
        static int64_t product(int64_t gain, const Sample& s)
        {
            const int64_t low = uint32_t(s.low) & 0xffffff;
            int64_t acc1 = 2 * gain * low;
            acc1 = (acc1 >> 24) + 2 * gain * int64_t(s.high);
            return acc1 * 16;
        }
    };
}
