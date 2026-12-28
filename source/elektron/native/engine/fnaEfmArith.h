#pragma once

#include <array>
#include <cstdint>

// Fixed-point words of the EFM family (docs/DSP-MD.md (EFM family (FM drum machines) review)): signed 24-bit words and accumulators of 56 bits held
// in an int64. Independent of the research models; every operation here is a named, tiny integer function.
namespace fna::efm
{
    constexpr int32_t wordMinimum = -0x800000, wordMaximum = 0x7fffff;
    using Acc = int64_t;   // signed 56-bit accumulator; the word position ("high word") starts at bit 24

    // The low 24 bits of any integer as a signed word.
    inline int32_t wrapWord(const int64_t value) { return int32_t(((value + 0x800000) & 0xffffff) - 0x800000); }
    // Raw accumulator words: the high word wraps (a plain move of the register), the low word is unsigned.
    inline int32_t highWord(const Acc acc) { return wrapWord(acc >> 24); }
    inline int32_t lowWord(const Acc acc) { return int32_t(acc & 0xffffff); }
    // A word placed at the high-word position of an accumulator.
    inline Acc atHigh(const int32_t word) { return Acc(word) * 16777216; }
    // Fractional multiply: 2ab.
    inline Acc product(const int64_t a, const int64_t b) { return 2 * a * b; }
    // Fractional multiply where the second operand is an unsigned 24-bit word.
    inline Acc productUnsigned(const int32_t signedWord, const int32_t unsignedWord)
    {
        return 2 * Acc(signedWord) * Acc(uint32_t(unsignedWord) & 0xffffff);
    }
    // Convergent rounding to the high word (ties to the even high word).
    inline Acc roundToHigh(const Acc acc)
    {
        const Acc low = acc & 0xffffff;
        Acc rounded = (acc + 0x800000) & ~Acc(0xffffff);
        if(low == 0x800000) rounded &= ~(Acc(1) << 24);
        return rounded;
    }
    inline Acc productRounded(const int64_t a, const int64_t b) { return roundToHigh(product(a, b)); }
    // Data limiter of an accumulator moved to a word: floor(acc / 2^24) saturated to 24 bits.
    inline int32_t limitWord(const Acc acc)
    {
        const Acc word = acc >> 24;
        return word > wordMaximum ? wordMaximum : word < wordMinimum ? wordMinimum : int32_t(word);
    }
    inline Acc shiftLeft(const Acc acc, const int bits) { return acc * (Acc(1) << bits); }
    inline Acc shiftRight(const Acc acc, const int bits) { return acc >> bits; }
    // AND of the high word with a mask; the low word and the extension are untouched.
    inline Acc maskHigh(const Acc acc, const uint32_t mask)
    {
        const Acc kept = acc & ~(Acc(0xffffff) << 24);
        const Acc word = ((acc >> 24) & 0xffffff) & Acc(mask);
        return kept | (word << 24);
    }
    // A 48-bit phase stored as a high:low word pair: the low 48 bits of the accumulator, sign-extended from the high word.
    inline Acc storedPhase(const Acc acc) { return atHigh(highWord(acc)) + lowWord(acc); }
    // The sine-table index of a stored phase.
    constexpr uint32_t sineMask = 0x7fff;
    inline uint32_t sineIndex(const Acc phase) { return uint32_t(highWord(phase)) & sineMask; }

    // First-order DC-blocking high-pass: coefficient (1+pole)/2, state = last product word, previous = last limited output.
    // The recursion is rounded or truncated depending on the machine.
    struct HighPass
    {
        int32_t state = 0, previous = 0;
        static int32_t coefficient(const int32_t pole) { return highWord(shiftRight(atHigh(pole), 1) + atHigh(0x400000)); }
        int32_t step(const int32_t input, const int32_t pole, const int32_t coefficientWord, const bool rounded)
        {
            const Acc scaled = product(input, coefficientWord);
            const int32_t before = state;
            state = highWord(scaled);
            Acc sum = scaled - atHigh(before) + product(previous, pole);
            if(rounded) sum = roundToHigh(sum);
            previous = limitWord(sum);
            return previous;
        }
    };

    // Two phase-modulation oscillators with feedback on the first (the FM pair of BD, SD, XT, CP and RS).
    // modulator() advances the first oscillator and returns its sine word; carrier() advances the second one from the
    // modulator output the caller derived (an enveloped or a plain modulator word).
    struct FmPair
    {
        Acc phase1 = 0, phase2 = 0, feedback = 0;
        int32_t modulator(const int32_t* sine, const int32_t frequency, const int32_t ratio, const int32_t feedbackGain)
        {
            const Acc increment = shiftRight(product(frequency, ratio), 5);
            Acc sum = maskHigh(phase1 + feedback, sineMask);
            const uint32_t index = uint32_t(highWord(sum)) & sineMask;
            sum = sum - feedback + increment;
            const int32_t word = sine[index];
            phase1 = storedPhase(sum);
            feedback = storedPhase(shiftRight(product(feedbackGain, word), 8));
            return word;
        }
        int32_t carrier(const int32_t* sine, const int32_t modulatorOutput, const int32_t frequency, const int32_t index)
        {
            const int32_t depth = highWord(productRounded(modulatorOutput, frequency));
            const Acc increment = shiftRight(shiftLeft(product(depth, index), 3) + atHigh(frequency), 8);
            const uint32_t at = sineIndex(phase2);
            phase2 = storedPhase(maskHigh(phase2 + increment, sineMask));
            return sine[at];
        }
    };

    // The FM core of EFM-BD, XT, CP and SD: a pitch sweep d scaling the frequency word (m = pitch * (1 + 8d), the sweep
    // decays by rdec per sample), a modulator envelope, and the FM pair. SD runs it with rdec = 0 and sweep = 0.
    struct FmCore
    {
        int32_t sweep = 0, modulatorEnvelope = 0;
        FmPair pair;
        int32_t step(const int32_t* sine, const int32_t pitch, const int32_t ratio, const int32_t index, const int32_t modulatorDecay,
                     const int32_t feedbackGain, const int32_t sweepDecay)
        {
            const Acc decayed = product(sweepDecay, sweep);
            const Acc scaled = product(sweep, pitch);
            sweep = highWord(decayed);
            const int32_t frequency = highWord(shiftLeft(scaled, 3) + atHigh(pitch));
            const int32_t modulatorWord = pair.modulator(sine, frequency, ratio, feedbackGain);
            const int32_t output = highWord(productRounded(modulatorEnvelope, modulatorWord));
            modulatorEnvelope = highWord(product(modulatorDecay, modulatorEnvelope));
            return pair.carrier(sine, output, frequency, index);
        }
    };
}
