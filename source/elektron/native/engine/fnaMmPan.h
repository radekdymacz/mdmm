#pragma once

#include <cstddef>

#include "fnaMmArith.h"
#include "fnaMmSineTable.h"

#include <array>
#include <cstdint>

namespace fna
{
    // Amplifier gain and pan of the Monomachine track chain (P:$8d8..$8f9, docs/MACHINES.md (Monomachine track chain and effects (OS 1.32b)) S11). One call per 16-frame block:
    // the per-channel gains of this block are VOL^2 x envelope x sine/cosine of the pan angle; the block ramps linearly from the
    // previous block's gains to these, 16 steps, and the ramp is what multiplies the audio.
    struct MmPanGain
    {
        // The previous gains (X(B+$110), Y(B+$110) of the track block): cosine side and sine side.
        int32_t previousCosine = 0, previousSine = 0;

        struct Result
        {
            int32_t sine = 0, cosine = 0;                 // Y:$0, Y:$1 (the unscaled pan pair)
            std::array<int32_t, 32> ramp{};               // Y:$20..$3f: sine-side, cosine-side pairs, 16 frames
        };

        // pan, vol: Y(B+6), Y(B+5); envelope: the amplifier envelope level Y(B+$ed). Words 0..$7fffff.
        Result step(int32_t pan, int32_t vol, int32_t envelope)
        {
            using namespace mmArith;
            Result r;
            const int64_t angle = (mpy(0x408e05, pan) * 2) >> 12;
            const int64_t angleIndex = angle >> 24;
            // the address register takes at most 2047 (observed: pan words from $7f0000 up all give 2047)
            const size_t index = size_t(angleIndex > 2047 ? 2047 : angleIndex);
            const int32_t volSquared = lim(mpy(vol, vol));
            const int32_t gain = lim(mpy(envelope, volSquared));
            r.sine = mm::sharedSineTable().at(uint32_t(index));
            r.cosine = mm::sharedSineTable().at(uint32_t(index + 0x801));
            const int64_t sineGain = mpy(r.sine, gain);
            const int64_t cosineGain = mpy(gain, r.cosine);
            const int32_t prevX = previousCosine, prevY = previousSine;
            previousCosine = lim(cosineGain);
            previousSine = lim(sineGain);
            const int32_t deltaY = lim(sineGain - acc(prevY));
            const int32_t deltaX = lim(cosineGain - acc(prevX));
            int64_t a = acc(prevY), b = acc(prevX);
            for(size_t i = 0; i < 16; ++i)
            {
                r.ramp[2 * i] = lim(a);
                a += mpy(0x080000, deltaY);
                r.ramp[2 * i + 1] = lim(b);
                b += mpy(deltaX, 0x080000);
            }
            return r;
        }
    };
}
