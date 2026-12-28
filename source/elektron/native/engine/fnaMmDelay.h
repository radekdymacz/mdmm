#pragma once

#include "fnaMmArith.h"
#include "fnaMmInterp.h"
#include "fnaMmRomSet.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace fna
{
    // The delay of the Monomachine track chain (P:$985..$b4b of OS 1.32b, docs/MACHINES.md (Monomachine track chain and effects (OS 1.32b)) S13, docs/MACHINES.md (MM sample-rate reduction and delay (review record))), including the
    // track level and multi-envelope gain and the output writes. Two mono delay lines of 16384 words each (the two channels of the
    // stereo delay), a slewed delay time with tempo sync, a fractional read by linear interpolation, a high-pass and a low-pass in the wet
    // path, a low-pass on the send, feedback, and the dry/wet output ramp. Everything is fixed point as the DSP: 24-bit words, 56-bit
    // accumulators held in int64, convergent rounding in the interpolator, one 24-step division.
    //
    // Limits of the model (the original reads memory the model does not have): the control words are the CPU's knob words (table indices
    // up to 127); the mode word X(B+$c) is zero (non-zero makes the DSP jump to a machine's own tail); the delay rate keeps the read
    // positions inside the 34-word line buffers (the rate target is at most about 1 and the rate stays below 1.6); the words of a written
    // block that the original takes from beyond its 17 input words are not reproduced (junkLineA/B; the original overwrites them in the
    // following blocks before the read window can reach them).
    struct MmDelay
    {
        static constexpr int lineWords = 16384;
        const MmRomSet* tables = &MmRomSet::standard();   // the delay ROM: the original words or the independent alternatives (MmTrackChain sets it)

        struct Words
        {
            int32_t time = 0, send = 0x400000, feedback = 0, base = 0, width = 0;   // Y(B+$13..$17): DTIM, DSND (centre: no send), DFB, DBAS, DWID
            int32_t holdUnit = 0;                                                   // Y(B+$23): tempo unit
            int32_t tempo = 0;                                                      // Y(B+$2a): tempo word
            int32_t level = 0x7fffff;                                               // Y(B+$1f): track level
            int32_t multiLevel = 0x7fffff;                                          // Y:$4ff: multi-envelope level
            bool killed = false;                                                    // the amplifier envelope is in state 4: the feedback is cut
        };

        // A 48-bit state value as the X word (high) and the Y word (low) of one address.
        struct Word48
        {
            int32_t hi = 0, lo = 0;
            int64_t value() const { return int64_t(hi) * 16777216 + (uint32_t(lo) & 0xffffff); }
            static Word48 of(int64_t v) { return {mmArith::wrap24(v >> 24), mmArith::wrap24(v)}; }
        };

        // state (the track block)
        Word48 rateTarget{1, 0};      // (B+$cd) delay rate target: 1.0, or the tempo-derived rate
        Word48 rate{1, 0};            // (B+$cf) delay rate, smoothed towards the target (0.9 / 0.1 per block) while the time is at its maximum
        Word48 time;                  // (B+$d0) slewed delay time (at most 4 per block towards the target)
        Word48 writePosition;         // (B+$d6) write pointer, 14-bit integer part
        int32_t gainPrevious = 0;     // (B+$ff) y: the previous block's output gain
        Word48 highPassInput;         // (B+$d3) x: last input of the first wet chain (x:$20..$2f), y: of the second (x:$30..$3f)
        Word48 highPass;              // (B+$d4) x: second chain, y: first chain
        Word48 lowPass;               // (B+$d5)
        Word48 sendFilter;            // (B+$cc)
        Word48 lastWritten;           // (B+$cb) x: last sample of the second written line, y: of the first
        std::vector<int32_t> lineA, lineB;     // the two lines, allocated by prepare()
        // Or borrowed: memory the engine owns (2 x lineWords words per track voice, allocated on the control thread at engine prepare), set before every block
        // by setMemory(). A copied engine never keeps a pointer into the original, and the voice does not own 128 KB per machine change.
        int32_t* externalA = nullptr;
        int32_t* externalB = nullptr;

        // Words of the lines written by the last step from positions beyond the 17 input words of a channel (not reproduced).
        std::array<bool, 16> junkLineA{}, junkLineB{};
        bool lineWriteSkipped = false;      // the last step did not write the lines (the rate is too low for one block)
        // Y:$6d..$6f as the send low-pass leaves them (its delayed outputs 5 and 6): the next block's gain application reads them as the low words of the
        // first three samples (the DSP's scratch is shared by the stages). The chain feeds them back into the EQ / filter memory.
        std::array<int32_t, 3> scratchY6d{};

        // Allocate and clear the lines. Not for the audio thread. Only needed when the send is used: without lines step() runs the neutral-send case.
        void prepare() { lineA.assign(lineWords, 0); lineB.assign(lineWords, 0); }
        // Borrow 2 x lineWords words (line A, then line B) the caller owns; nullptr returns to the own lines. The memory is not cleared here.
        void setMemory(int32_t* memory) { externalA = memory; externalB = memory != nullptr ? memory + lineWords : nullptr; }
        // Back to the cold state without touching the allocation (audio thread safe): the lines are cleared, the other members default.
        void resetState()
        {
            std::vector<int32_t> a = std::move(lineA), b = std::move(lineB);
            *this = MmDelay();   // also drops a borrowed memory: the engine sets it again before the next block (it clears the memory itself)
            lineA = std::move(a); lineB = std::move(b);
            std::fill(lineA.begin(), lineA.end(), 0);
            std::fill(lineB.begin(), lineB.end(), 0);
        }
        [[nodiscard]] bool ready() const
        {
            return (externalA != nullptr && externalB != nullptr) || (lineA.size() == size_t(lineWords) && lineB.size() == size_t(lineWords));
        }
        [[nodiscard]] int32_t* lineMemoryA() { return externalA != nullptr ? externalA : lineA.data(); }
        [[nodiscard]] int32_t* lineMemoryB() { return externalB != nullptr ? externalB : lineB.data(); }

        // The state of a delay that has been running with these words for a long time (the boot snapshot of the original: `time = target`, the rate at its
        // target): a voice that starts from silence does not slew its time up from zero (4 samples per block: seconds of pitch sweep). The product's choice;
        // the oracle gates start cold at `time = 0` and do not call this.
        void settleTime(const Words& w)
        {
            const size_t index = clampIndex((int64_t(w.time) + 0x8000) >> 16, 127);
            const int32_t timeUnit = tables->delay[258 + index], tempoDivisor = tables->delay[386 + index];
            Acc a = acc(0) + 2 * int64_t(w.holdUnit) * 0x791fd0 * 32;
            const int64_t unit = lim(a);
            a = 2 * int64_t(timeUnit) * unit;
            Word48 newRate{1, 0};
            if(a >= int64_t(0x4000) * 16777216)
            {
                Acc b = 2 * int64_t(w.tempo) * tempoDivisor;
                const int64_t y1 = hi(b), y0 = lo(b);
                b = 2 * 0x21d10 * y0;
                b = (b >> 24) + 2 * 0x21d10 * y1;
                a = int64_t(0x3ff0) * 16777216;
                newRate = Word48::of(b);
            }
            time = Word48::of(a);
            rateTarget = newRate;
            rate = newRate;
        }

        using Block = std::array<int32_t, 32>;

        // dry: the 32 words of the sample-rate reduction (x:$0..$f left, x:$10..$1f right). out: the 32 interleaved words (Y:$0..$1f, the
        // chain output, left first). mono: 16 words (the sum written to the mono bus).
        void step(const Words& w, const Block& dry, Block& out, std::array<int32_t, 16>& mono)
        {
            // The scratch is not zero-filled (it was 4 KB of zeros per 16 frames): every word a stage reads is written earlier in the same step, except
            // the words listed here, which the output stage reads as zero. Proved by fnaMmRestTest (the scratch poisoned with random words before each step
            // gives the same output and state as a zeroed one); `scratchPoison` is that test's hook, zero in the product.
            Scratch s;
            if(scratchPoison != 0) poison(s);
            for(size_t k = 0; k < 32; ++k) s.x[k] = dry[k];
            s.y[0x40] = 0; s.y[0x41] = 0;   // the output stage's trailing wet loads (never used)
            const Pointers p = timeAndPointers(w);
            if(!ready())
            {
                // No lines (never prepared): exact while the send is neutral (DSND = 64 << 16) and the lines have always been empty: the line input
                // is then zero in every block, the lines stay zero, the wet path is zero and its filter states stay zero. Only the time and the
                // write pointer, the send low-pass state (it follows the dry signal) and the output stage remain. Checked against the full step in
                // fnaMmFullChainTest. A send other than neutral needs prepare(); the caller (MmTrackChain) keeps it neutral until then.
                s.x[0x20] = 0;                                    // the output stage's trailing dry load (never used)
                for(size_t k = 0x20; k < 0x40; ++k) s.y[k] = 0;   // the wet words the output stage reads: zero without lines
                sendStage(s);
                output(w, s, out, mono);
                scratchY6d = {s.y[0x6d], s.y[0x6e], s.y[0x6f]};
                return;
            }
            readLines(w, p, s);
            highPassStage(w, s);
            lowPassStage(w, s);
            sendStage(s);
            feedbackStage(w, s);
            writeLines(p, s);
            output(w, s, out, mono);
            scratchY6d = {s.y[0x6d], s.y[0x6e], s.y[0x6f]};
        }

        // Tests only: a nonzero seed fills the step's scratch with pseudo-random words before the step (the proof that no stage reads a word it did not write).
        static inline uint32_t scratchPoison = 0;

    private:
        using Acc = int64_t;
        // The DSP's scratch words x:$0.. and y:$0.. that the stages use (the highest address is x:$83, the second line buffer); not zero-filled, see step().
        struct Scratch { std::array<int32_t, 0x100> x, y; };
        static void poison(Scratch& s)
        {
            uint32_t seed = scratchPoison;
            for(auto& v : s.x) { seed = seed * 1664525u + 1013904223u; v = int32_t(seed >> 8) - 0x800000; }
            for(auto& v : s.y) { seed = seed * 1664525u + 1013904223u; v = int32_t(seed >> 8) - 0x800000; }
            scratchPoison = seed | 1u;
        }
        struct Pointers { int32_t readOffset, writeOffset, positionLow, factor; bool swap; };

        static int32_t sx24(int64_t v) { return int32_t(((v & 0xffffff) ^ 0x800000) - 0x800000); }
        static int32_t hi(int64_t acc) { return sx24(acc >> 24); }        // a1
        static int32_t lo(int64_t acc) { return int32_t(acc & 0xffffff); }   // a0 (unsigned)
        static size_t clampIndex(int64_t v, int64_t top) { return size_t(v < 0 ? 0 : v > top ? top : v); }
        static int64_t lim(int64_t acc) { return mmArith::lim(acc); }
        static int64_t acc(int64_t word) { return mmArith::acc(word); }

        // ---- delay time (table, tempo sync, slew), smoothed rate, read and write pointers
        Pointers timeAndPointers(const Words& w)
        {
            const int32_t* const rom = tables->delay;
            const size_t index = clampIndex((int64_t(w.time) + 0x8000) >> 16, 127);
            const int32_t timeUnit = rom[258 + index], tempoDivisor = rom[386 + index];
            rateTarget = {1, 0};
            Acc a = acc(0) + 2 * int64_t(w.holdUnit) * 0x791fd0 * 32;
            const int64_t unit = lim(a);
            a = 2 * int64_t(timeUnit) * unit;
            if(a >= int64_t(0x4000) * 16777216)
            {
                // longer than the line: the time stays at its maximum and the delay rate drops
                Acc b = 2 * int64_t(w.tempo) * tempoDivisor;
                const int64_t y1 = hi(b), y0 = lo(b);
                b = 2 * 0x21d10 * y0;
                b = (b >> 24) + 2 * 0x21d10 * y1;
                a = int64_t(0x3ff0) * 16777216;
                rateTarget = Word48::of(b);
            }
            const int64_t target = Word48::of(a).value();
            a = time.value();
            int64_t kept = a;
            int32_t keptFactor = 0x400000, factor = 0x400000;     // a short immediate #$40 fills the high byte of a data register
            if(a != target)
            {
                const int64_t step = int64_t(4) * 16777216;
                const int64_t difference = target - a;
                if(a > target) { a += difference < -step ? -step : difference; factor = 0x500000; }
                else { a += difference > step ? step : difference; factor = 0x300000; }
            }
            if(!(rate.value() * 1024 < int64_t(0x3ff) * 16777216))
            {
                keptFactor = factor;
                kept = a;
            }
            {
                int64_t t = 2 * int64_t(0xccccd) * (uint32_t(rateTarget.lo) & 0xffffff) + 2 * int64_t(0x733333) * (uint32_t(rate.lo) & 0xffffff);
                t = (t >> 24) + 2 * int64_t(0xccccd) * rateTarget.hi;
                t += 2 * int64_t(rate.hi) * 0x733333;
                if(!(time.hi < 0x3ff0)) rate = Word48::of(t);
            }
            const Word48 oldPosition = writePosition;
            time = Word48::of(kept);
            Pointers p{};
            int64_t distance = oldPosition.value() - int64_t(hi(kept)) * 16777216;
            distance = (int64_t(hi(distance) & 0x3fff) * 16777216) | lo(distance);
            p.positionLow = lo(distance);
            p.readOffset = hi(distance) & 0x3fff;
            p.writeOffset = oldPosition.hi & 0x3fff;
            p.factor = keptFactor;
            p.swap = !(w.send < 0x400000);
            int64_t next = oldPosition.value() + rate.value() * 16;
            next = (int64_t(hi(next) & 0x3fff) * 16777216) | lo(next);
            writePosition = Word48::of(next);
            return p;
        }

        // ---- 34 words of each line at the read offset, then the fractional read of both
        void readLines(const Words&, const Pointers& p, Scratch& s)
        {
            const size_t firstBuffer = p.swap ? 0x62 : 0x40, secondBuffer = p.swap ? 0x40 : 0x62;
            const int32_t* const memoryA = lineMemoryA();
            const int32_t* const memoryB = lineMemoryB();
            for(size_t j = 0; j < 34; ++j)
            {
                s.x[firstBuffer + j] = memoryA[size_t((p.readOffset + int32_t(j)) & 0x3fff)];
                s.x[secondBuffer + j] = memoryB[size_t((p.readOffset + int32_t(j)) & 0x3fff)];
            }
            int64_t b = mmInterp::product(p.factor, rate.hi, rate.lo) * 2;
            const int64_t start = int64_t(0x40) * 16777216 + p.positionLow;
            const int64_t step = Word48::of(b).value();
            b >>= 1;
            int32_t pos[17], frac[17];
            mmInterp::positions(start, step, lo(b), uint32_t(p.positionLow), pos, frac, 17);
            for(size_t j = 0; j < 16; ++j)
            {
                const int32_t q = pos[j];
                s.x[0x20 + j] = mmInterp::lerp(s.x[size_t(q)], s.x[size_t(q + 1)], frac[j]);
                s.x[0x30 + j] = mmInterp::lerp(s.x[size_t(q + 0x23)], s.x[size_t(q + 0x24)], frac[j]);
            }
        }

        // ---- high pass on the two wet chains (coefficient c from the base knob), result interleaved at y:$62..: per frame
        // y = y + d * (in - previousIn) - c * y, with d = 1 - c / 2 and the held state delayed by one frame
        void highPassStage(const Words& w, Scratch& s)
        {
            const int64_t c = tables->delay[clampIndex(w.base >> 16, 127)];
            const int64_t d = lim(-((acc(c) >> 1) - int64_t(0x800000) * 16777216));
            Acc a = acc(highPass.lo), b = acc(highPass.hi);
            int64_t previousA = highPassInput.lo, previousB = highPassInput.hi;
            highPassInput.lo = s.x[0x3f];
            highPassInput.hi = s.x[0x2f];
            size_t out = 0x62;
            for(size_t k = 0; k < 16; ++k)
            {
                const int64_t inputA = s.x[0x30 + k], inputB = s.x[0x20 + k];
                const int64_t outputA = lim(a), outputB = lim(b);
                s.y[out++] = int32_t(outputA);
                s.y[out++] = int32_t(outputB);
                a += -2 * previousA * d - 2 * c * outputA + 2 * inputA * d;
                b += -2 * d * previousB - 2 * c * outputB + 2 * d * inputB;
                previousA = inputA;
                previousB = inputB;
            }
            highPass.lo = int32_t(lim(a));
            highPass.hi = int32_t(lim(b));
        }

        // A one-pole low pass over two interleaved chains: out = lim(state), state += c * (in - lim(state)); the output is delayed by a frame.
        template<class InputA, class InputB> static void lowPassPair(int64_t c, Word48& state, std::array<int32_t, 0x100>& y, size_t out,
                                                                     const InputA& inputA, const InputB& inputB)
        {
            Acc a = acc(state.lo), b = acc(state.hi);
            for(size_t k = 0; k < 16; ++k)
            {
                const int64_t outputA = lim(a);
                y[out++] = int32_t(outputA);
                a += 2 * inputA(k) * c - 2 * c * outputA;
                const int64_t outputB = lim(b);
                y[out++] = int32_t(outputB);
                b += 2 * inputB(k) * c - 2 * c * outputB;
            }
            state.lo = int32_t(lim(a));
            state.hi = int32_t(lim(b));
        }

        // ---- low pass on the filtered wet chains (coefficient from base + width, saturating at 127), result at y:$20..
        void lowPassStage(const Words& w, Scratch& s)
        {
            const int64_t sum = lim(acc(w.width) + acc(w.base));
            const int64_t c = tables->delay[clampIndex(sum >> 16, 127)];
            lowPassPair(c, lowPass, s.y, 0x20, [&](size_t k) { return int64_t(s.y[0x62 + 2 * k]); }, [&](size_t k) { return int64_t(s.y[0x63 + 2 * k]); });
        }

        // ---- low pass on the dry signal for the send (coefficient from the delay rate), result at y:$62..
        void sendStage(Scratch& s)
        {
            const int64_t shifted = rate.value() >> 17;
            const int64_t c = tables->delay[clampIndex(int64_t(lo(shifted)) + 0x81, 513)];
            lowPassPair(c, sendFilter, s.y, 0x62, [&](size_t k) { return int64_t(s.x[0x10 + k]); }, [&](size_t k) { return int64_t(s.x[k]); });
        }

        // ---- feedback and send into the new line input (x:$41..$50 and x:$52..$61; the first word of each is a leftover)
        void feedbackStage(const Words& w, Scratch& s)
        {
            Acc crossfade = acc(w.send) - acc(0x400000);
            crossfade = (crossfade < 0 ? -crossfade : crossfade) * 2;
            const int64_t law = lim(crossfade);
            const int64_t sendSquared = lim(2 * law * law);
            const int64_t feedback = w.killed ? 0 : w.feedback;
            Acc a = 2 * law * law, b = crossfade;           // the leftovers stored first
            size_t outA = 0x51, outB = 0x40;
            for(size_t k = 0; k < 16; ++k)
            {
                s.x[outA++] = int32_t(lim(a));
                a = 2 * feedback * s.y[0x20 + 2 * k] * 2 + 2 * int64_t(s.y[0x62 + 2 * k]) * sendSquared;
                s.x[outB++] = int32_t(lim(b));
                b = 2 * feedback * s.y[0x21 + 2 * k] * 2 + 2 * int64_t(s.y[0x63 + 2 * k]) * sendSquared;
            }
            s.x[outA] = int32_t(lim(a));
            s.x[outB] = int32_t(lim(b));
        }

        // ---- the write: the line step is the reciprocal of the rate (a 24-step division), the new line input is resampled to it
        void writeLines(const Pointers& p, Scratch& s)
        {
            const int64_t shiftedRate = rate.value() >> 2;
            const int32_t divisor = sx24(shiftedRate);
            int64_t d = acc(0x010000);
            bool carry = false;
            for(int k = 0; k < 24; ++k)
            {
                const bool signD = (d >> 55) & 1, signS = (divisor >> 23) & 1;
                d = sx56(d * 2 | (carry ? 1 : 0));
                d = sx56(signD != signS ? d + int64_t(divisor) * 16777216 : d - int64_t(divisor) * 16777216);
                carry = !((d >> 55) & 1);
            }
            const int64_t quotient = (int64_t(sx24(lo(d))) * 16777216) >> 17;
            const int32_t y1 = hi(quotient), y0 = lo(quotient);
            const int64_t x0 = uint32_t(p.positionLow) & 0xffffff;
            Acc a = 2 * (int64_t(y0) & 0xffffff) * x0;
            a = ((a >> 24) + 2 * int64_t(y1) * x0) >> 1;
            Acc b = a == 0 ? 0 : quotient;
            b -= a;
            lineWriteSkipped = !(b < int64_t(0x10) * 16777216);
            junkLineA.fill(false);
            junkLineB.fill(false);
            if(lineWriteSkipped) return;
            const int64_t start = b + int64_t(0x40) * 16777216;
            const int64_t step = Word48::of(quotient).value();
            const int32_t fractionStep = hi(acc(sx24(y0)) >> 1);
            int32_t pos[17], frac[17];
            mmInterp::positions(start, step, fractionStep, uint32_t(lo(start)), pos, frac, 17);
            s.x[0x40] = lastWritten.lo;
            s.x[0x51] = lastWritten.hi;
            lastWritten.lo = s.x[0x50];
            lastWritten.hi = s.x[0x61];
            std::array<int32_t, 17> forLineA{};
            forLineA[0] = lineMemoryA()[size_t((p.writeOffset - 1) & 0x3fff)];
            std::array<int32_t, 16> forLineB{};
            for(size_t j = 0; j < 16; ++j)
            {
                const int32_t q = pos[j];
                const auto at = [&](int32_t i) { return uint32_t(i) < s.x.size() ? int64_t(s.x[size_t(i)]) : int64_t(0); };   // a position outside the scratch reads 0 (it read past the array: ASan, readiness review B3)
                forLineA[1 + j] = mmInterp::lerp(at(q), at(q + 1), frac[j]);
                forLineB[j] = mmInterp::lerp(at(q + 0x11), at(q + 0x12), frac[j]);
                junkLineA[j] = q + 1 > 0x50;
                junkLineB[j] = q + 0x12 > 0x61;
            }
            int32_t* const memoryA = lineMemoryA();
            int32_t* const memoryB = lineMemoryB();
            for(size_t k = 0; k < 17; ++k) memoryA[size_t((p.writeOffset - 1 + int32_t(k)) & 0x3fff)] = forLineA[k];
            for(size_t j = 0; j < 16; ++j) memoryB[size_t((p.writeOffset + int32_t(j)) & 0x3fff)] = forLineB[j];
        }

        // ---- output gain (track level squared x multi-envelope squared) as a ramp, then dry + wet times the ramp to the output and the mono bus
        void output(const Words& w, Scratch& s, Block& out, std::array<int32_t, 16>& mono)
        {
            const int64_t levelSquared = lim(2 * int64_t(w.level) * w.level);
            const int64_t multiSquared = lim(2 * int64_t(w.multiLevel) * w.multiLevel);
            const int64_t previous = gainPrevious;
            Acc gain = 2 * multiSquared * levelSquared;
            gainPrevious = int32_t(lim(gain));
            const int64_t difference = lim(gain - acc(previous));
            Acc even = acc(previous), odd = acc(previous) + 2 * difference * 0x80000;
            for(size_t i = 0; i < 8; ++i)
            {
                s.y[0x10 + 2 * i] = int32_t(lim(even));
                even += 2 * 0x100000 * difference;      // a short immediate #$10 fills the high byte of a data register
                s.y[0x11 + 2 * i] = int32_t(lim(odd));
                odd += 2 * 0x100000 * difference;
            }
            int64_t signal = s.x[0x10], ramp = s.y[0x10];
            size_t dryLeft = 0, rampAt = 0x11, wet = 0x20;
            Acc right = 2 * signal * ramp;
            signal = s.x[dryLeft++];
            int64_t wetA = s.y[wet++];
            Acc left = 2 * signal * ramp;
            int64_t wetB = s.y[wet++];
            for(size_t k = 0; k < 16; ++k)
            {
                left += 2 * ramp * wetB;
                right += 2 * wetA * ramp;
                signal = s.x[rampAt];
                const int64_t nextRamp = s.y[rampAt];
                ++rampAt;
                out[2 * k] = int32_t(lim(left));
                left += right;
                out[2 * k + 1] = int32_t(lim(right));
                left >>= 1;
                ramp = nextRamp;
                right = 2 * signal * ramp;
                signal = s.x[dryLeft++];
                wetA = s.y[wet++];
                mono[k] = int32_t(lim(left));
                left = 2 * signal * ramp;
                wetB = s.y[wet++];
            }
        }
        static int64_t sx56(int64_t v) { return int64_t(uint64_t(v) << 8) >> 8; }     // wrap to 56 bits
    };
}
