#pragma once

#include "fnaMdVoiceFloat.h"
#include "fnaTrxArith.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cmath>
#include <cstdint>

// Shared stages of the P-I (physical-instrument) machine family, docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine). Every stage is a small exact integer
// function written from the arithmetic the record specifies: words of 24 bits, accumulators of 56 bits held in an int64,
// the data limiter on every accumulator-to-word move. P-I-BD is the first user; the later family members (SD, MT, ML,
// RS) compose the same pitch envelope, sample player, leaky one-pole, modular delay addressing, modal resonators and
// per-track delay memory with their own constants. No allocation, no locks, no I/O.
namespace fna::pim
{
    using trxArith::lim;
    using trxArith::mpy;
    using trxArith::up24;
    using trxArith::wrap24;

    constexpr size_t blockLength = 32;
    using WordBlock = std::array<int32_t, blockLength>;

    // 56-bit accumulator wrap.
    inline int64_t wrap56(const int64_t v) { return int64_t(uint64_t(v) << 8) >> 8; }
    // Fractional multiply of a signed word and an unsigned 24-bit word (the fraction of the sample pointer).
    inline int64_t mpySignedUnsigned(const int32_t signedWord, const uint32_t unsignedWord)
    {
        return 2 * int64_t(signedWord) * int64_t(unsignedWord & 0xffffff);
    }
    // High and low word of an accumulator (a plain register move: the high word wraps, the low word is unsigned).
    inline int32_t highWord(const int64_t acc) { return wrap24(acc >> 24); }
    inline uint32_t lowWord(const int64_t acc) { return uint32_t(acc & 0xffffff); }
    // A 48-bit value held as a high:low pair, limited when the accumulator is out of range (a long-memory store).
    inline void limit48(const int64_t acc, int32_t& high, uint32_t& low)
    {
        if(acc > ((int64_t(1) << 47) - 1)) { high = 0x7fffff; low = 0xffffff; }
        else if(acc < -(int64_t(1) << 47)) { high = -0x800000; low = 0; }
        else { high = wrap24(acc >> 24); low = uint32_t(acc & 0xffffff); }
    }

    // ---- per-track delay memory --------------------------------------------------------------------------------
    // Every P-I machine of a track keeps its delay lines in one region of 1,536 words (three lines of 512, each an
    // aligned block) that belongs to the TRACK, not to the machine: it is cleared once (engine prepare / project reset)
    // and never by a machine's init or trigger, so the next P-I machine on the track starts on the previous one's lines.
    // The record holds absolute word addresses (so a state exactly equals the original's); `base` is the address of
    // word 0 of the region.
    constexpr size_t lineLength = 512, lineCount = 3, delayRegionWords = lineLength * lineCount;
    constexpr uint32_t delayRegionBase = 0x135600, delayRegionStride = 0x600;
    constexpr uint32_t delayRegionAddress(const size_t track) { return delayRegionBase + delayRegionStride * uint32_t(track); }

    struct DelayRegion
    {
        int32_t* words = nullptr;    // delayRegionWords entries
        uint32_t base = 0;           // absolute address of words[0]
        // The DSP's low scratch word Y:$20 (cluster B: RC, CC and HH). RC and CC read it before they write it (the crackle's
        // first sample), HH leaves its last value there: it belongs to the track (or to a pool voice), not to a machine. Null
        // reads zero and discards writes (an engine that does not model it).
        int32_t* y20 = nullptr;
        [[nodiscard]] bool valid() const { return words != nullptr; }
        // The word at an absolute address; an address outside the region (only a corrupt record can name one) reads and
        // writes a scratch word instead of leaving the region.
        int32_t& at(const uint32_t address)
        {
            const uint32_t offset = (address & 0xffffff) - base;
            if(offset < delayRegionWords) return words[offset];
            scratch = 0;
            return scratch;
        }
        int32_t scratch = 0;
        [[nodiscard]] int32_t readY20() const { return y20 ? *y20 : 0; }
        void writeY20(const int32_t value) { if(y20) *y20 = value; }
    };

    // Modulo-512 address update inside the aligned block of `address` (the DSP's single-wrap modulo addressing).
    inline uint32_t moduloAdd(const uint32_t address, const int32_t step)
    {
        return ((address & 0xffffff) & ~uint32_t(lineLength - 1)) | ((address + uint32_t(step)) & (lineLength - 1));
    }

    // ---- CPU control helpers shared by the writers ------------------------------------------------------------------
    // DT(i) = round(2^23 exp(-0.29643787191667104 exp(-12 i / 511))), i = 0..511: the exact closed form of the CPU decay table
    // (the part of it the writers index below 512; the entries 692..919 are data, PiFnaTables::decayLong).
    inline int32_t decayTime(const int index)
    {
        return int32_t(std::round(8388608.0 * std::exp(-0.29643787191667104 * std::exp(-12.0 * double(index) / 511.0))));
    }

    // ---- pitch envelope ----------------------------------------------------------------------------------------
    // Per block: the envelope decays by `factor`, the pitch word is pitch * (0.5 + depth * oldEnvelope) * 2 and the 48-bit
    // playback step is that product shifted right by `stepShift` (the player's pointer is a 48-bit high:low pair).
    struct PitchOut { int32_t word = 0; int64_t step = 0; };
    inline PitchOut pitchEnvelope(int32_t& envelope, const int32_t pitch, const int32_t depth, const int32_t factor, const int stepShift)
    {
        const int32_t previous = envelope;
        envelope = lim(mpy(previous, factor));
        const int32_t scale = lim(mpy(depth, previous) + up24(0x400000));
        const int64_t acc = wrap56(mpy(scale, pitch) * 2);
        PitchOut out;
        out.word = lim(acc);
        const int64_t step = acc >> stepShift;
        out.step = int64_t(uint64_t(step) << 16) >> 16;   // x1:x0, a 48-bit value
        return out;
    }

    // ---- sample player -----------------------------------------------------------------------------------------
    // The words of a sample as the DSP reads them: `words` from absolute address `base`; the 240-word zero pad that follows
    // the sample in the original is implicit (any address from the sample's end on reads zero, as does any address below).
    struct SampleView
    {
        const int32_t* words = nullptr;
        uint32_t base = 0;
        uint32_t length = 0;
        static constexpr uint32_t pad = 240;
        [[nodiscard]] int32_t at(const uint32_t address) const
        {
            const uint32_t offset = (address & 0xffffff) - base;
            return offset < length ? words[offset] : 0;
        }
        [[nodiscard]] uint32_t end() const { return base + length; }
    };
    // 48-bit pointer (integer address high, fraction low), advanced by `step` for 32 samples, linear interpolation between
    // the two words around the pointer (signed word x unsigned fraction), the pointer clamped to `end` (fraction 0) after
    // the block when it has reached it. The block may therefore read up to `step * 32` words past the end (the pad).
    inline void playSample(const SampleView& sample, int32_t& pointerHigh, int32_t& pointerLow, const int64_t step, WordBlock& out,
                           int32_t* scratch20 = nullptr)
    {
        int64_t pointer = wrap56(up24(pointerHigh) + int64_t(uint32_t(pointerLow) & 0xffffff));
        std::array<int32_t, blockLength> address{};
        std::array<uint32_t, blockLength> fraction{};
        for(size_t i = 0; i < blockLength; ++i)
        {
            pointer = wrap56(pointer + step);
            limit48(pointer, address[i], fraction[i]);
        }
        // The original's interpolation loop leaves the complement of the first fraction in Y:$20 (the scratch of the DSP's low page).
        if(scratch20) *scratch20 = wrap24(int64_t(0xffffff) - int64_t(fraction[0]));
        if(pointer >= up24(int32_t(sample.end()))) pointer = up24(int32_t(sample.end()));
        pointerLow = int32_t(lowWord(pointer));
        pointerHigh = highWord(pointer);
        for(size_t i = 0; i < blockLength; ++i)
        {
            const uint32_t at = uint32_t(address[i]) & 0xffffff;
            out[i] = lim(mpySignedUnsigned(sample.at(at), ~fraction[i]) + mpySignedUnsigned(sample.at(at + 1), fraction[i]));
        }
    }

    // The same player with the audio in float: the pointer, fractions and the Y:$20 word stay exact integers; the interpolation is
    // out = sat(s0 (2 - f) + s1 f) in word-float units, f = fraction / 2^23 (the original's signed x unsigned product doubles the weights).
    // `fromStart`: the first sample is read at the current pointer (P-I-RS) instead of one step on (the others).
    inline void playSampleFloat(const SampleView& sample, int32_t& pointerHigh, int32_t& pointerLow, const int64_t step, float* __restrict out,
                                int32_t* scratch20 = nullptr, const bool fromStart = false)
    {
        int64_t pointer = wrap56(up24(pointerHigh) + int64_t(uint32_t(pointerLow) & 0xffffff));
        int32_t address[blockLength];
        uint32_t fraction[blockLength];
        for(size_t i = 0; i < blockLength; ++i)
        {
            if(!fromStart) pointer = wrap56(pointer + step);
            limit48(pointer, address[i], fraction[i]);
            if(fromStart) pointer = wrap56(pointer + step);
        }
        if(scratch20) *scratch20 = wrap24(int64_t(0xffffff) - int64_t(fraction[0]));
        if(pointer >= up24(int32_t(sample.end()))) pointer = up24(int32_t(sample.end()));
        pointerLow = int32_t(lowWord(pointer));
        pointerHigh = highWord(pointer);
        for(size_t i = 0; i < blockLength; ++i)
        {
            const uint32_t at = uint32_t(address[i]) & 0xffffff;
            const float f = float(fraction[i]) * mdvoice::wordScale;
            out[i] = mdvoice::sat(mdvoice::word(sample.at(at)) * (2.0f - f) + mdvoice::word(sample.at(at + 1)) * f);
        }
    }
    // 32 words of a delay line from `read` on (modulo 512) as floats; 32 words written from `write` on (the advanced pointer is returned).
    inline void readLine(DelayRegion& region, uint32_t read, float* __restrict out)
    {
        for(size_t n = 0; n < blockLength; ++n) { out[n] = mdvoice::word(region.at(read)); read = moduloAdd(read, 1); }
    }
    inline uint32_t writeLine(DelayRegion& region, uint32_t write, const int32_t* words)
    {
        for(size_t n = 0; n < blockLength; ++n) { region.at(write) = words[n]; write = moduloAdd(write, 1); }
        return write;
    }

    // ---- leaky one-pole ----------------------------------------------------------------------------------------
    // out[n] = limited state before the update; state += k * (in[n] - out[n]); the state word is stored limited. The exciter
    // low-pass and the delay-line loss filters are this stage.
    inline void leakyOnePole(int32_t& state, const int32_t k, const WordBlock& in, WordBlock& out)
    {
        int64_t acc = up24(state);
        for(size_t n = 0; n < blockLength; ++n)
        {
            const int32_t previous = lim(acc);
            out[n] = previous;
            acc = wrap56(acc + mpy(in[n], k));
            acc = wrap56(acc - mpy(previous, k));
        }
        state = lim(acc);
    }

    // ---- modal resonators --------------------------------------------------------------------------------------
    // cos(sqrt2 * w) to the fourth order, exactly as the DSP evaluates it: 1 - 2 w^2 ... through three limited moves.
    inline int32_t taylorCosine(const int32_t w)
    {
        const int64_t square = -mpy(w, w);
        int64_t acc = wrap56(up24(0x7fffff) + square);
        const int32_t limitedSquare = lim(square);
        const int32_t scaled = lim(mpy(limitedSquare, 0x155555));
        acc = wrap56(acc + mpy(scaled, limitedSquare));
        return lim(acc);
    }
    struct ModalCoefficients { int32_t c0 = 0, c1 = 0, c2 = 0; };
    // c0 = -r^2, c1 = 2 r c - 1 (2 r c can exceed 1), c2 = 2 h (2 r c - 1 - r^2) with r the radius, c the cosine word and h the
    // mode gain: y[n+1] = y[n] + c1 y[n] + c0 y[n-1] + c2 x[n].
    inline ModalCoefficients modalCoefficients(const int32_t radius, const int32_t cosine, const int32_t gain)
    {
        ModalCoefficients m;
        int64_t acc = wrap56(mpy(radius, cosine) * 2);
        acc = wrap56(acc + up24(-0x800000));
        const int64_t negativeSquare = -mpy(radius, radius);
        m.c1 = lim(acc);
        acc = wrap56(acc + negativeSquare);
        m.c0 = lim(negativeSquare);
        m.c2 = lim(wrap56(mpy(gain, lim(acc)) * 2));
        return m;
    }
    // The state of one resonator: the limited 48-bit accumulator in two words (high limited, low raw) and the limited previous
    // output.
    struct ModalState { int32_t accumulatorHigh = 0, accumulatorLow = 0, previous = 0; };
    // One resonator over a block, driven by `in`, added into `bus` (each store limited).
    inline void modalRun(const ModalCoefficients& c, ModalState& state, const WordBlock& in, WordBlock& bus)
    {
        int64_t acc = up24(state.accumulatorHigh) + int64_t(uint32_t(state.accumulatorLow) & 0xffffff);
        int32_t previous = state.previous;
        for(size_t n = 0; n < blockLength; ++n)
        {
            const int32_t output = lim(acc);
            acc = wrap56(acc + mpy(previous, c.c0));
            acc = wrap56(acc + mpy(output, c.c1));
            acc = wrap56(acc + mpy(c.c2, in[n]));
            previous = output;
            bus[n] = lim(wrap56(up24(bus[n]) + acc));
        }
        state.accumulatorHigh = lim(acc);
        state.accumulatorLow = int32_t(lowWord(acc));
        state.previous = previous;
    }
}
