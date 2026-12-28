#pragma once

#include "fnaMmArith.h"

#include <cstdint>

namespace fna
{
    // Cutoff indices of the Monomachine filter stages (P:$537..$56c, docs/MACHINES.md (Monomachine track chain and effects (OS 1.32b)) S3). One call per 16-frame block.
    // Inputs are DSP words: FLT BASE, WDTH, BOFS, WOFS (Y(B+8), Y(B+9), Y(B+$e), Y(B+$f)), the filter envelope level
    // (X(B+$db)), the key word X(B+1) and the mode word Y(B+$25) (bit 11 and bit 9). Outputs: the high-pass index
    // X(B+$d9) and the low-pass index Y(B+$da); the filter stages turn an index (1/16 semitone-like steps, 0..$700 + width)
    // into coefficients.
    struct MmCutoff
    {
        struct Result { int32_t highPass = 0, lowPass = 0; };

        static Result compute(int32_t base, int32_t width, int32_t baseOffset, int32_t widthOffset, int32_t envelope, int32_t key, int32_t mode)
        {
            using namespace mmArith;
            // base index: 16 * BASE - 128, rounded
            int64_t b = mpy(0x800, base) - acc(0x80);
            b = (b + 0x800000) & ~int64_t(0xffffff);
            // offset knob around the centre, squared with sign, scaled by the envelope
            auto offsetTerm = [&](int32_t offsetWord) {
                const int64_t centred = acc(offsetWord) - acc(0x400000);
                const int32_t y0 = lim(centred);
                const int64_t magnitude = centred < 0 ? -centred : centred;
                const int32_t y1 = lim(magnitude);
                return lim(mpy(y1, y0) * 4);
            };
            int64_t a = mpy(lim(mpy(envelope, offsetTerm(baseOffset))), 0x700) + b;
            if(a >= acc(0x700)) a = acc(0x700);
            Result r;
            r.highPass = wrap24(a >> 24);
            const int64_t keyStep = mpy(key, 0x080000);
            a += keyStep;
            if(mode & 0x800) r.highPass = wrap24(a >> 24);
            if(!(mode & 0x200)) a -= keyStep;
            a += mpy(0x800, width);
            const int32_t widthTerm = offsetTerm(widthOffset);
            int64_t c = a;
            c += mpy(lim(mpy(envelope, widthTerm)), 0x700);
            if(c < 0) c = 0;
            r.lowPass = wrap24(c >> 24);
            return r;
        }
    };
}
