#pragma once

#include <cstdint>

namespace fna::mmArith
{
    // The integer vocabulary of the recovered Monomachine chain (docs/MACHINES.md (Monomachine track chain and effects (OS 1.32b))): words of 24 bits, accumulators of
    // 56 bits held in int64 with the word in bits 47..24 (the "high part"), a data limiter wherever a whole accumulator
    // is moved into a word, and the extension flag E (the accumulator no longer fits one word).
    constexpr int32_t minimumWord = -0x800000, maximumWord = 0x7fffff;

    // A word as an accumulator (high part, low part zero).
    inline int64_t acc(int64_t word) { return word * 16777216; }
    // The low 24 bits of v as a signed word.
    inline int32_t wrap24(int64_t v) { return int32_t(((v + 0x800000) & 0xffffff) - 0x800000); }
    // Fractional multiply of two words into an accumulator: 2 * a * b.
    inline int64_t mpy(int64_t a, int64_t b) { return 2 * a * b; }
    // Extension flag: the accumulator's value does not fit in one signed word of the high part.
    inline bool extension(int64_t accumulator)
    {
        const int64_t w = accumulator >> 24;
        return w < minimumWord || w > maximumWord;
    }
    // Data limiter of "move a,x:": the high part, saturated to a word.
    inline int32_t lim(int64_t accumulator)
    {
        const int64_t w = accumulator >> 24;
        return w > maximumWord ? maximumWord : w < minimumWord ? minimumWord : int32_t(w);
    }
    // Table index from a control word: (w + $7fff) >> 16 with two's complement rounding, i.e. (w + $ffff) >> 16.
    inline int32_t roundIndex(int64_t word) { return int32_t((word + 0xffff) >> 16); }
}
