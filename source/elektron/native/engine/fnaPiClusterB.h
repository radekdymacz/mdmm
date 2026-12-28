#pragma once

#include "fnaPiArith.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

// Shared stages of the three cymbal machines P-I-RC (ride, original id 70), P-I-CC (crash, 71) and P-I-HH (hi-hat, 72), the
// "cluster B" of the P-I family. They are three variations of one physical model: a Fibonacci noise source, a threshold
// "crackle" envelope, two software-pipelined biquads in series, an amplitude gate, a four-line feedback delay network in the
// track's delay memory, and a click through the first biquad. Each stage here is a small exact integer function, written from
// the arithmetic in docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine): words of 24 bits, accumulators of 56 bits held in an int64, a limiter on every
// accumulator-to-word move. No allocation, no locks, no I/O.
namespace fna::pim::cb
{
    // ---- table reads -------------------------------------------------------------------------------------------------
    // The biquad tables: 128 records of four words (T0..T3). A record index outside 0..127 (only a corrupt record has one) is
    // clamped to the table; the original would read whatever lies beyond it.
    constexpr size_t filterRecords = 128, filterLength = 4 * filterRecords;
    constexpr int clampRecord(const int64_t index) { return index < 0 ? 0 : index > 127 ? 127 : int(index); }

    // The sine at X:$148000 (32,768 words, the engine's generated oscillator table). An address outside it reads zero.
    struct SineView
    {
        static constexpr uint32_t base = 0x148000, length = 32768;
        const int32_t* words = nullptr;
        [[nodiscard]] int32_t at(const uint32_t address) const
        {
            const uint32_t offset = (address & 0xffffff) - base;
            return words && offset < length ? words[offset] : 0;
        }
    };

    // The DSP56300 address update with a modulo-m address register as the emulator computes it (one correction by the modulus,
    // none when n & mask == 0, unsigned compares on 32-bit words, result masked to 24 bits): the rule the delay-line pointers
    // (m = $ff) and the sine pointer (m = $7fff) of these machines follow.
    inline uint32_t emulatorModulo(uint32_t r, const int32_t n, const uint32_t m)
    {
        uint32_t mask = m;
        mask |= mask >> 1; mask |= mask >> 2; mask |= mask >> 4; mask |= mask >> 8;
        const uint32_t modulus = m + 1, lower = r & ~mask, upper = lower + m;
        r += uint32_t(n);
        const uint32_t correction = (uint32_t(n) & mask) ? modulus : 0;
        if(r < lower) r += correction;
        if(r > upper) r -= correction;
        return r & 0xffffff;
    }

    // ---- noise ------------------------------------------------------------------------------------------------------
    // Additive (Fibonacci) generator modulo 2^24 over the pair (u, v) = (older, newer): out[0] = v, then out[k] = out[k-1] +
    // out[k-2] with the pair as the two words before. Afterwards (u, v) = (the word after the last one, the last one): the order
    // of the two swaps with every block. RC and CC draw 32 words, HH 34.
    template<size_t count>
    inline void noise(int32_t& u, int32_t& v, std::array<int32_t, count>& out)
    {
        int32_t older = u, newer = v;
        out[0] = newer;
        int32_t next = 0;
        for(size_t k = 1; k <= count; ++k)
        {
            next = wrap24(int64_t(older) + newer);
            older = newer; newer = next;
            if(k < count) out[k] = next;
        }
        u = newer; v = older;
    }

    // ---- crackle ----------------------------------------------------------------------------------------------------
    // A leaky envelope that is raised by `amount` whenever the noise word exceeds `threshold`, decays by `leak` per sample, and
    // multiplies the previous noise word (`first` stands in for the word before the block). The envelope is stored limited.
    inline void crackle(int32_t& envelope, const int32_t threshold, const int32_t amount, const int32_t leak, const int32_t* noiseWords,
                        const int32_t first, WordBlock& out)
    {
        int64_t acc = up24(envelope);
        std::array<int32_t, blockLength> level{};
        for(size_t i = 0; i < blockLength; ++i)
        {
            if(noiseWords[i] > threshold) acc = wrap56(acc + up24(amount));
            level[i] = lim(acc);
            acc = mpy(level[i], leak);
        }
        envelope = lim(acc);
        for(size_t i = 0; i < blockLength; ++i) out[i] = lim(mpy(level[i], i ? noiseWords[i - 1] : first));
    }

    // ---- biquad -----------------------------------------------------------------------------------------------------
    // The original's software-pipelined second-order section: y[n] = (1 + 2 T1) y[n-1] + T0 y[n-2] + T2 (x[n] + x[n-2]) + T3 x[n-1]
    // evaluated in a 48-bit accumulator that is carried from block to block (limited high word, raw low word). Its state is five
    // record words: the low word of the carried accumulator, the last two limited outputs and the last two inputs.
    struct BiquadState
    {
        int32_t low = 0, outLast = 0, outPrev = 0, inLast = 0, inPrev = 0;   // y21..y25 (A), y26..y2a (B), y2b..y2f (click)
        bool operator==(const BiquadState& o) const
        { return low == o.low && outLast == o.outLast && outPrev == o.outPrev && inLast == o.inLast && inPrev == o.inPrev; }
    };
    // c = T0, T1, T2, T3, T2 (the numerator of the click is scaled).
    struct Coefficients { int32_t c0 = 0, c1 = 0, c2 = 0, c3 = 0, c4 = 0; };
    inline Coefficients coefficients(const int32_t* table, const int64_t index)
    {
        const int32_t* t = table + 4 * clampRecord(index);
        return {t[0], t[1], t[2], t[3], t[2]};
    }
    // The same record with the numerator scaled by `gain` (lim(gain T)).
    inline Coefficients scaledCoefficients(const int32_t* table, const int64_t index, const int32_t gain)
    {
        const int32_t* t = table + 4 * clampRecord(index);
        const int32_t n2 = lim(mpy(gain, t[2])), n3 = lim(mpy(gain, t[3]));
        return {t[0], t[1], n2, n3, n2};
    }
    // Runs 32 samples. `lowAt30` (optional) receives the low word of the accumulator at sample 30 as a 48-bit long store leaves it
    // (the word the click biquad leaves in Y:$20).
    inline void biquad(const Coefficients& k, BiquadState& s, const WordBlock& in, WordBlock& out, int32_t* lowAt30 = nullptr)
    {
        int64_t acc = wrap56(up24(s.outLast) + int64_t(uint32_t(s.low) & 0xffffff));
        acc = wrap56(acc + mpy(k.c0, s.outPrev) + mpy(k.c1, s.outLast));
        int32_t previousOut = s.outLast, inTwo = s.inPrev, inOne = s.inLast;
        int64_t last = 0;
        for(size_t n = 0; n < blockLength; ++n)
        {
            acc = wrap56(acc + mpy(k.c1, previousOut) + mpy(k.c2, inTwo) + mpy(k.c3, inOne) + mpy(k.c4, in[n]));
            last = acc;
            const int32_t y = lim(acc);
            out[n] = y;
            if(n == 30 && lowAt30)
            {
                int32_t high = 0; uint32_t low = 0;
                limit48(acc, high, low);
                *lowAt30 = wrap24(low);
            }
            acc = wrap56(acc + mpy(k.c0, previousOut) + mpy(k.c1, y));
            inTwo = inOne; inOne = in[n]; previousOut = y;
        }
        s.outPrev = out[blockLength - 2]; s.outLast = out[blockLength - 1];
        s.low = wrap24(last & 0xffffff);
        s.inPrev = in[blockLength - 2]; s.inLast = in[blockLength - 1];
    }
    // The cascade's two-sample skew: the in-place layout of the original makes each stage's input the previous stage's output
    // stream delayed by two samples. `history` = (outPrev, outLast) of the previous stage BEFORE it ran this block.
    inline WordBlock skewed(const int32_t previousPrev, const int32_t previousLast, const WordBlock& stream)
    {
        WordBlock s{};
        s[0] = previousPrev; s[1] = previousLast;
        for(size_t n = 2; n < blockLength; ++n) s[n] = stream[n - 2];
        return s;
    }

    // ---- gate -------------------------------------------------------------------------------------------------------
    // The amplitude gate: a linear attack (step `attack` per sample, only while it is non-zero; the first two samples share a
    // gain) or the exponential decay by `decay` once per TWO samples. `gain` is the record's gate gain.
    inline void gate(int32_t& gain, int32_t& attack, const int32_t decay, WordBlock& g)
    {
        if(attack != 0)
        {
            int64_t previous = up24(gain), current = wrap56(previous + up24(attack));
            g[0] = lim(mpy(lim(previous), g[0]));
            for(size_t k = 1; k < blockLength; ++k)
            {
                g[k] = lim(mpy(lim(previous), g[k]));
                previous = current;
                current = wrap56(current + up24(attack));
            }
            gain = lim(current);
            if(!(current - up24(0x7fffff) < 0)) attack = 0;
            return;
        }
        int32_t q = gain;
        int64_t product = 0;
        for(size_t pair = 0; pair < blockLength / 2; ++pair)
        {
            g[2 * pair] = lim(mpy(g[2 * pair], q));
            g[2 * pair + 1] = lim(mpy(g[2 * pair + 1], q));
            product = mpy(q, decay);
            q = lim(product);
        }
        gain = wrap24(product >> 24);
    }

    // ---- burst window -----------------------------------------------------------------------------------------------
    // The counter logic of the sine burst: runs while counter < limit; counter += 32 (limited); the window is
    // |min(limit - counter, 32)| samples, half of that (rounded down) is the pair count; a zero pair count runs no loop. Returns
    // whether the burst branch runs at all. The window length is not monotonic in `limit` (the absolute value is on purpose).
    inline bool burstWindow(int32_t& counter, const int32_t limit, uint32_t& pairs)
    {
        const int64_t before = up24(counter);
        const int64_t advanced = wrap56(before + up24(0x20));
        if(!(before - up24(limit) < 0)) return false;
        counter = lim(advanced);
        int64_t window = wrap56(-wrap56(advanced - up24(limit)));
        if(window - up24(0x20) > 0) window = up24(0x20);
        if(window < 0) window = wrap56(-window);
        window >>= 1;
        pairs = uint32_t(wrap24(window >> 24)) & 0xffffff;
        return true;
    }
    // Walks the sine pointer through a burst: `sample(j, word)` is called with the word read at the pointer after j steps for
    // j < 2 pairs; the pointer ends after 2 pairs + 1 steps of `step` and one step back (a zero pair count: one step and one back).
    // Returns the new pointer word.
    template<class F>
    inline int32_t walkSine(const SineView& sine, const int32_t pointerWord, const int32_t step, const uint32_t pairs, F&& sample)
    {
        uint32_t pointer = uint32_t(pointerWord) & 0xffffff;
        const uint32_t samples = 2 * pairs;
        for(uint32_t j = 0; j < samples; ++j) { sample(j, sine.at(pointer)); pointer = emulatorModulo(pointer, step, 0x7fff); }
        pointer = emulatorModulo(pointer, step, 0x7fff);
        pointer = emulatorModulo(pointer, -step, 0x7fff);
        return wrap24(pointer);
    }

    // ---- four-line feedback delay network ---------------------------------------------------------------------------
    // The four lines are 256-word circular blocks at the start of the track's delay memory (write pointers at +$000, $100, $200,
    // $300). Per batch of 8 samples: every line is read `tap x pitch` samples behind its write pointer through a one-pole damping
    // filter (state kept limited, one-sample delay), then the outputs mix and the lines scatter back through a 4x4 sign matrix
    // scaled by K (loop gain / sqrt 2) plus the gated input. Lines 1 and 2 feed the output.
    struct Fdn
    {
        std::array<int32_t, 4> tap;          // taps per line (samples at pitch word full scale)
        int32_t ringMix;                     // output weight of lines 1 and 2
        int32_t inputMix;                    // output weight of the gated input
        int32_t scatterInput;                // weight of the gated input written back into the lines
    };
    // `pitch` = the record's PTCH word (the offset is lim(pitch x -tap)); `k` = lim(C x 0.7071); `damping` = G of the one-poles.
    inline void fdnRun(const Fdn& config, DelayRegion& region, std::array<int32_t, 4>& pointer, std::array<int32_t, 4>& state,
                       const int32_t pitch, const int32_t k, const int32_t damping, const WordBlock& in, WordBlock& out)
    {
        std::array<int32_t, 4> offset{};
        for(size_t line = 0; line < 4; ++line) offset[line] = lim(mpy(pitch, -config.tap[line]));
        for(size_t batch = 0; batch < 4; ++batch)
        {
            std::array<std::array<int32_t, 8>, 4> p{};
            for(size_t line = 0; line < 4; ++line)
            {
                uint32_t address = emulatorModulo(uint32_t(pointer[line]) & 0xffffff, offset[line], 0xff);
                int64_t f = up24(state[line]);
                for(size_t n = 0; n < 8; ++n)
                {
                    const int32_t d = region.at(address);
                    address = emulatorModulo(address, 1, 0xff);
                    const int32_t previous = lim(f);
                    p[line][n] = previous;
                    f = wrap56(f + mpy(d, damping) - mpy(previous, damping));
                }
                state[line] = lim(f);
            }
            const int32_t* u = in.data() + 8 * batch;
            for(size_t n = 0; n < 8; ++n)
                out[8 * batch + n] = lim(wrap56(mpy(config.ringMix, p[1][n]) + mpy(config.ringMix, p[2][n]) + mpy(u[n], config.inputMix)));
            std::array<uint32_t, 4> write{};
            for(size_t line = 0; line < 4; ++line) write[line] = uint32_t(pointer[line]) & 0xffffff;
            for(size_t n = 0; n < 8; ++n)
            {
                const int64_t e = mpy(config.scatterInput, u[n]);
                region.at(write[1]) = lim(wrap56(-mpy(k, p[3][n]) - mpy(k, p[2][n]) + e)); write[1] = emulatorModulo(write[1], 1, 0xff);
                region.at(write[0]) = lim(wrap56(-mpy(k, p[3][n]) + mpy(k, p[2][n]) + e)); write[0] = emulatorModulo(write[0], 1, 0xff);
            }
            for(size_t n = 0; n < 8; ++n)
            {
                const int64_t e = mpy(config.scatterInput, u[n]);
                region.at(write[2]) = lim(wrap56(mpy(k, p[0][n]) - mpy(k, p[1][n]) + e)); write[2] = emulatorModulo(write[2], 1, 0xff);
                region.at(write[3]) = lim(wrap56(mpy(k, p[0][n]) + mpy(k, p[1][n]) + e)); write[3] = emulatorModulo(write[3], 1, 0xff);
            }
            for(size_t line = 0; line < 4; ++line) pointer[line] = wrap24(write[line]);
        }
    }
    // K from the loop-gain table: C[index] (clamped to the table) x 0.7071.
    inline int32_t loopGain(const int32_t* decay, const int32_t index)
    {
        return lim(mpy(decay[index < 0 ? 0 : index > 511 ? 511 : index], 0x5a827a));
    }
    // G: the one-pole coefficient of the damping, 0.9 + 0.1 AG.
    inline int32_t dampingCoefficient(const int32_t ag) { return lim(wrap56(up24(0x733333) + mpy(0xccccd, ag))); }

    // ---- click ------------------------------------------------------------------------------------------------------
    // The trigger click: `input` (a few samples of a constant, then zeros) through the click biquad; its output stream lags by
    // two samples, so output sample k adds stream word k+2 and the last two samples add the (zero) inputs 30 and 31. The click
    // biquad leaves the low word of its accumulator at sample 30 in Y:$20. Result: lim(2 (body + click)).
    inline void clickMix(const Coefficients& k, BiquadState& state, const WordBlock& input, const WordBlock& body, DelayRegion& region,
                         WordBlock& out)
    {
        WordBlock stream{};
        int32_t left = 0;
        biquad(k, state, input, stream, &left);
        for(size_t n = 0; n < blockLength; ++n)
        {
            const int32_t z = n < blockLength - 2 ? stream[n + 2] : input[n];
            out[n] = lim(wrap56((up24(body[n]) + up24(z)) * 2));
        }
        region.writeY20(left);
    }

    // ---- the same stages with the audio in float (mdvoice::VoicePath::Float, fnaMdVoiceFloat.h) ----------------------------------------------
    // The control path (noise words, thresholds, the burst and its sine pointer, coefficient words, the gate's attack decision, the line pointers)
    // stays exact integer; the per-sample audio runs in float. The click biquad stays the exact integer stage: it leaves its accumulator's low word
    // in Y:$20, which the next block's first crackle sample multiplies by (a word of noise in the original, not an audio signal to approximate) and
    // is idle (all zero) between notes. State that other code reads or sets by word (the crackle envelope, the gate gain, the choke) stays a word in
    // the record, converted at block edges (stored truncated toward zero).
    struct BiquadF
    {
        double acc = 0, outLast = 0, outPrev = 0, inLast = 0, inPrev = 0;
        void clear() { *this = {}; }
    };
    struct FloatVoice
    {
        BiquadF filterA, filterB;
        std::array<float, 4> damping{};
        void clear() { filterA.clear(); filterB.clear(); damping = {}; }
    };
    struct FloatCoefficients { double c0, c1, c2, c3, c4; };
    inline FloatCoefficients floatCoefficients(const Coefficients& k)
    {
        return {mdvoice::wordD(k.c0), mdvoice::wordD(k.c1), mdvoice::wordD(k.c2), mdvoice::wordD(k.c3), mdvoice::wordD(k.c4)};
    }

    // The crackle envelope in float: raised by `amount` when the (exact) noise word exceeds `threshold`, decays by `leak`, multiplies the previous noise word.
    inline void crackleFloat(int32_t& envelope, const int32_t threshold, const int32_t amountWord, const int32_t leakWord, const int32_t* noiseWords,
                             const int32_t first, float* __restrict out)
    {
        using mdvoice::word;
        const float amount = word(amountWord), leak = word(leakWord);
        float acc = word(envelope);
        float level[blockLength];
        for(size_t i = 0; i < blockLength; ++i)
        {
            if(noiseWords[i] > threshold) acc += amount;
            const float l = mdvoice::sat(acc);
            level[i] = l;
            acc = l * leak;
        }
        envelope = mdvoice::toWord(mdvoice::sat(acc));
        out[0] = level[0] * word(first);
        for(size_t i = 1; i < blockLength; ++i) out[i] = level[i] * word(noiseWords[i - 1]);
    }

    // The software-pipelined biquad in double: the accumulator runs unlimited inside a block (only the output is limited, as the original); the carried
    // accumulator is stored limited.
    inline void biquadFloat(const FloatCoefficients& k, BiquadF& s, const float* __restrict in, float* __restrict out)
    {
        double acc = s.acc + k.c0 * s.outPrev + k.c1 * s.outLast;
        double previousOut = s.outLast, inTwo = s.inPrev, inOne = s.inLast, last = 0.0;
        for(size_t n = 0; n < blockLength; ++n)
        {
            const double x = double(in[n]);
            acc += k.c1 * previousOut + k.c2 * inTwo + k.c3 * inOne + k.c4 * x;
            last = acc;
            const double y = mdvoice::satD(acc);
            out[n] = float(y);
            acc += k.c0 * previousOut + k.c1 * y;
            inTwo = inOne; inOne = x; previousOut = y;
        }
        s.outPrev = double(out[blockLength - 2]); s.outLast = double(out[blockLength - 1]);
        s.acc = mdvoice::satD(last);
        s.inPrev = double(in[blockLength - 2]); s.inLast = double(in[blockLength - 1]);
        mdvoice::flush(s.acc); mdvoice::flush(s.outPrev); mdvoice::flush(s.outLast); mdvoice::flush(s.inPrev); mdvoice::flush(s.inLast);
    }
    inline void skewedFloat(const double previousPrev, const double previousLast, const float* __restrict stream, float* __restrict out)
    {
        out[0] = float(previousPrev); out[1] = float(previousLast);
        for(size_t n = 2; n < blockLength; ++n) out[n] = stream[n - 2];
    }

    // The amplitude gate in float: the attack ramp (exact integer decision, per-sample gains from the ramp) or the decay by `decay` per two samples.
    inline void gateFloat(int32_t& gain, int32_t& attack, const int32_t decay, float* __restrict g)
    {
        using mdvoice::word;
        if(attack != 0)
        {
            int64_t previous = up24(gain), current = wrap56(previous + up24(attack));
            g[0] *= word(lim(previous));
            for(size_t k = 1; k < blockLength; ++k)
            {
                g[k] *= word(lim(previous));
                previous = current;
                current = wrap56(current + up24(attack));
            }
            gain = lim(current);
            if(!(current - up24(0x7fffff) < 0)) attack = 0;
            return;
        }
        float q = word(gain), product = q;
        const float d = word(decay);
        for(size_t pair = 0; pair < blockLength / 2; ++pair)
        {
            g[2 * pair] *= q;
            g[2 * pair + 1] *= q;
            product = q * d;
            q = product;
        }
        gain = mdvoice::toWord(product);
    }

    // The four-line network in float: the same batches of 8, the delay memory stays words (read converted, written truncated toward zero).
    inline uint32_t nextInLine(const uint32_t address) { return (address & ~uint32_t(0xff)) | ((address + 1) & 0xff); }
    inline void fdnRunFloat(const Fdn& config, DelayRegion& region, std::array<int32_t, 4>& pointer, std::array<float, 4>& state, const int32_t pitch,
                            const int32_t kWord, const int32_t dampingWord, const float* __restrict in, float* __restrict out)
    {
        using mdvoice::word;
        using mdvoice::sat;
        std::array<int32_t, 4> offset{};
        for(size_t line = 0; line < 4; ++line) offset[line] = lim(mpy(pitch, -config.tap[line]));
        const float g = word(dampingWord), k = word(kWord), ring = word(config.ringMix), inputMix = word(config.inputMix), scatter = word(config.scatterInput);
        for(size_t batch = 0; batch < 4; ++batch)
        {
            float p[4][8];
            for(size_t line = 0; line < 4; ++line)
            {
                uint32_t address = emulatorModulo(uint32_t(pointer[line]) & 0xffffff, offset[line], 0xff);
                float f = state[line];
                for(size_t n = 0; n < 8; ++n)
                {
                    const float d = word(region.at(address));
                    address = nextInLine(address);
                    const float previous = sat(f);
                    p[line][n] = previous;
                    f += g * (d - previous);
                }
                mdvoice::flush(f);
                state[line] = sat(f);
            }
            const float* u = in + 8 * batch;
            for(size_t n = 0; n < 8; ++n) out[8 * batch + n] = sat(ring * (p[1][n] + p[2][n]) + u[n] * inputMix);
            uint32_t write[4];
            for(size_t line = 0; line < 4; ++line) write[line] = uint32_t(pointer[line]) & 0xffffff;
            for(size_t n = 0; n < 8; ++n)
            {
                const float e = scatter * u[n];
                region.at(write[1]) = mdvoice::toWord(sat(-k * (p[3][n] + p[2][n]) + e)); write[1] = nextInLine(write[1]);
                region.at(write[0]) = mdvoice::toWord(sat(k * (p[2][n] - p[3][n]) + e)); write[0] = nextInLine(write[0]);
            }
            for(size_t n = 0; n < 8; ++n)
            {
                const float e = scatter * u[n];
                region.at(write[2]) = mdvoice::toWord(sat(k * (p[0][n] - p[1][n]) + e)); write[2] = nextInLine(write[2]);
                region.at(write[3]) = mdvoice::toWord(sat(k * (p[0][n] + p[1][n]) + e)); write[3] = nextInLine(write[3]);
            }
            for(size_t line = 0; line < 4; ++line) pointer[line] = wrap24(write[line]);
        }
    }

    // The click: the exact integer biquad (idle, and skipped, while its state and input are all zero), mixed as out = sat(2 (body + click)).
    inline void clickMixFloat(const Coefficients& k, BiquadState& state, const WordBlock& input, const float* __restrict body, DelayRegion& region,
                              float* __restrict out)
    {
        bool active = !(state == BiquadState{});
        for(size_t n = 0; n < blockLength && !active; ++n) active = input[n] != 0;
        if(!active)
        {
            for(size_t n = 0; n < blockLength; ++n) out[n] = mdvoice::sat(2.0f * body[n]);
            region.writeY20(0);
            return;
        }
        WordBlock stream{};
        int32_t left = 0;
        biquad(k, state, input, stream, &left);
        for(size_t n = 0; n < blockLength; ++n)
        {
            const int32_t z = n < blockLength - 2 ? stream[n + 2] : input[n];
            out[n] = mdvoice::sat(2.0f * (body[n] + mdvoice::word(z)));
        }
        region.writeY20(left);
    }

    // ---- shared record words ----------------------------------------------------------------------------------------
    // The words all three machines keep in the same places. Lines are numbered by their position in the delay memory; the
    // record stores their pointers and damping states in the order y14 y17 y16 y15 and y1c y1f y1e y1d.
    struct Voice
    {
        int32_t crackleAmount = 0x51eb8;           // y10
        int32_t crackleLeak = 0x79999a;            // y11
        int32_t threshold = -0x4ccccd;             // y12 (0xb33333)
        int32_t burstCounter = 0;                  // y13
        std::array<int32_t, 4> pointer{int32_t(delayRegionAddress(0)), int32_t(delayRegionAddress(0) + 0x100),
                                       int32_t(delayRegionAddress(0) + 0x200), int32_t(delayRegionAddress(0) + 0x300)};   // y14 y17 y16 y15
        std::array<int32_t, 4> damping{};          // y1c y1f y1e y1d
        int32_t reserved20 = 0;                    // y20 (cleared by init, never read: the scratch of the DSP is Y:$20, not this record word)
        BiquadState filterA, filterB, click;       // y21.. y26.. y2b..
        int32_t noiseU = 0, noiseV = 0;            // y30 y31
        int32_t gain = 0;                          // y32
        int32_t attack = 0;                        // y33
        int32_t envelope = 0;                      // y34
        int32_t sinePointer = 0x14a000;            // y35
        int32_t reserved36 = 0;                    // y36 (written by trigger, never read)
        int32_t flag = 0;                          // y37
        int32_t choke = 0;                         // y39
    };
    constexpr int32_t constantAmount = 0x51eb8, constantLeak = 0x79999a, constantThreshold = -0x4ccccd;
    // The words every machine's init writes: the filters, damping states and the unused y20 are cleared, the line pointers point at
    // the track's region, the noise pair is reseeded and the crackle constants are set.
    inline void initVoice(Voice& v, const size_t track)
    {
        v.damping = {};
        v.reserved20 = 0;
        v.filterA = v.filterB = v.click = {};
        const uint32_t base = delayRegionAddress(track);
        v.pointer = {int32_t(base), int32_t(base + 0x100), int32_t(base + 0x200), int32_t(base + 0x300)};
        v.noiseU = 0xa; v.noiseV = 1;
        v.crackleAmount = constantAmount; v.crackleLeak = constantLeak; v.threshold = constantThreshold;
    }
    // The record words by original index (the shared ones); nullptr when the index is not one of them.
    inline int32_t* voiceSlot(Voice& v, const unsigned index)
    {
        switch(index)
        {
        case 0x10: return &v.crackleAmount;
        case 0x11: return &v.crackleLeak;
        case 0x12: return &v.threshold;
        case 0x13: return &v.burstCounter;
        case 0x14: return &v.pointer[0];
        case 0x17: return &v.pointer[1];
        case 0x16: return &v.pointer[2];
        case 0x15: return &v.pointer[3];
        case 0x1c: return &v.damping[0];
        case 0x1f: return &v.damping[1];
        case 0x1e: return &v.damping[2];
        case 0x1d: return &v.damping[3];
        case 0x20: return &v.reserved20;
        case 0x21: return &v.filterA.low;
        case 0x22: return &v.filterA.outLast;
        case 0x23: return &v.filterA.outPrev;
        case 0x24: return &v.filterA.inLast;
        case 0x25: return &v.filterA.inPrev;
        case 0x26: return &v.filterB.low;
        case 0x27: return &v.filterB.outLast;
        case 0x28: return &v.filterB.outPrev;
        case 0x29: return &v.filterB.inLast;
        case 0x2a: return &v.filterB.inPrev;
        case 0x2b: return &v.click.low;
        case 0x2c: return &v.click.outLast;
        case 0x2d: return &v.click.outPrev;
        case 0x2e: return &v.click.inLast;
        case 0x2f: return &v.click.inPrev;
        case 0x30: return &v.noiseU;
        case 0x31: return &v.noiseV;
        case 0x32: return &v.gain;
        case 0x33: return &v.attack;
        case 0x34: return &v.envelope;
        case 0x35: return &v.sinePointer;
        case 0x36: return &v.reserved36;
        case 0x37: return &v.flag;
        case 0x39: return &v.choke;
        default: return nullptr;
        }
    }

    // ---- CPU-writer laws shared by the three machines ---------------------------------------------------------------
    // y1: the delay-period scale, (0x40000000 / (PT[q & 127] << (q >> 7 & 1))) * 16 - 1 with q = w0 >> 6 (truncating division);
    // PT is the CPU's pitch table, round(2048 2^(i/127.5)) in closed form.
    inline int32_t periodScale(const uint32_t w0)
    {
        const uint32_t q = w0 >> 6;
        const int64_t period = int64_t(trxArith::pitchCoefficient(q & 127)) << ((q >> 7) & 1);
        return int32_t((int64_t(0x40000000) / period) * 16 - 1);
    }
    // y5: the sine step, numerator / (divisor (y1 >> 13)).
    inline int32_t sineStep(const int32_t y1, const int64_t numerator, const int64_t divisor)
    {
        const int64_t d = divisor * (y1 >> 13);
        return d > 0 ? int32_t(numerator / d) : 0;
    }
    // DEC and the choke / close word: DT[((w * 18) / 10 >> 7) + base] (the first 512 entries by their closed form, then the long
    // table); `decayLong` = DT[692..919].
    inline int32_t decayWord(const uint32_t w, const int32_t base)
    {
        return decayTime(int(((w * 18) / 10 >> 7)) + base);
    }
    inline int32_t decayLongWord(const uint32_t w, const int32_t* decayLong)
    {
        return w <= 0x3f3f ? decayLong[(w * 18) / 10 >> 7] : 0x7fffff;
    }
}
