#pragma once

#include <cmath>
#include <cstdint>

namespace fna::trxArith
{
    // The integer vocabulary of the recovered TRX machines (docs/DSP-MD.md (TRX-XT (analogue-model tom / kick) machine review) ...): words of 24 bits, accumulators of 56
    // bits held in int64, a data limiter wherever an accumulator is moved into a word.
    constexpr int32_t minimumWord = -0x800000, maximumWord = 0x7fffff;

    inline bool validWord(int64_t w) { return w >= minimumWord && w <= maximumWord; }
    // A word shifted into the accumulator's high part.
    inline int64_t up24(int64_t v) { return v * 16777216; }
    // Fractional multiply: 2 * a * b.
    inline int64_t mpy(int64_t a, int64_t b) { return 2 * a * b; }
    // Limiter of an accumulator moved to a word: floor(acc / 2^24), saturated to 24 bits.
    inline int32_t lim(int64_t acc)
    {
        const int64_t w = acc >> 24;
        return w > maximumWord ? maximumWord : w < minimumWord ? minimumWord : int32_t(w);
    }
    // The low 24 bits of v as a signed word.
    inline int32_t wrap24(int64_t v) { return int32_t(((v + 0x800000) & 0xffffff) - 0x800000); }

    // The two shared CPU lookup laws (closed forms, exact against the CPU tables over their whole used range).
    // Pitch: PT(i) = round(2048 * 2^(i / 127.5)), i = 0..127.
    inline uint32_t pitchCoefficient(uint32_t index) { return uint32_t(std::round(2048.0 * std::exp2(index / 127.5))); }
    // Decay: DT(i) = round(2^23 * exp(-0.29643787191667104 * exp(-12 i / 511))), i = 0..511 (inferred constant, exact on all 512 words).
    inline uint32_t decayCoefficient(uint32_t index)
    {
        constexpr double inferredC = 0.29643787191667104;
        return uint32_t(std::round(8388608.0 * std::exp(-inferredC * std::exp(-12.0 * index / 511.0))));
    }
}
