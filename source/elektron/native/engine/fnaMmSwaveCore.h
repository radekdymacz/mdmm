#pragma once

#include <cstddef>

#include "fnaMmRecord.h"
#include "fnaMmSwaveFloat.h"

#include <array>
#include <cstdint>

// Shared parts of the SWAVE family (SWAVE-SAW, SWAVE-PULS, SWAVE-ENS; docs/MACHINES.md (Machine status map)): band-limited step synthesis
// into a 64-word ring held in the record, and the post filters and sub-oscillator read-out that produce the 16 output
// samples. All arithmetic is the integer arithmetic of the original voice routines (fnaMmDsp.h), checked against them
// by the machine gates. Template parameter Rom supplies table words: x(address) and y(address) in the original's flat
// address space (docs/MACHINES.md (Machine status map) lists the windows that are read).
namespace fna::mm::swave
{
    constexpr int ringBase = 0x58;          // X: the 64-word ring buffer (0x58..0x97) in the record
    constexpr int oscState = 0x18;          // X:Y pairs 0x18..0x1c: time to the next step of oscillator 0..4, in samples
    constexpr int ringWrite = 0x27;         // Y: write pointer offset (0x58, 0x68, 0x78, 0x88)
    constexpr int ampParity = 0x2d;         // Y: parity pointer of the alternating step amplitude (0x80 / 0x81)
    constexpr int ampCell = 0x80;           // scratch y cells 0x80 / 0x81: step amplitudes
    constexpr int maxEventWords = 0x1f0;    // the event list of one oscillator and block (x:0.. and y:0.. of the scratch) never grows past this

    // The low scratch memory of the original routines (events, amplitude cells, work areas). Nothing here outlives a call.
    struct Scratch
    {
        std::array<int32_t, 0x200> x, y;
        int eventWords = 0;
        Scratch() : x{}, y{} {}
        // Words not cleared: for a float voice that has written every word it reads (the 4 KB clear is about 50 ns a block).
        struct Uninit {};
        explicit Scratch(Uninit) {}
        [[nodiscard]] Acc pairAt(const int a) const { return fromPair(x[size_t(a)], uint32_t(y[size_t(a)]) & 0xffffff); }
        void putPair(const int a, const Acc acc) { const Pair p = limitPairWords(acc); x[size_t(a)] = p.high; y[size_t(a)] = wrap24(p.low); }
    };

    // The pitch word's frequency increment as the dispatcher forms it before the render (a 56-bit value).
    template<class Rom>
    Acc pitchIncrement(const Rom& rom, const int32_t pitch)
    {
        Acc a = fromWord(pitch);
        const int octave = a1(asr(a, 11));
        const uint32_t index = uint32_t(a1(a)) & 0x7ff;
        a = fromWord(rom.x(0x140000 + index));
        a = asl(asr(a, 10), octave);
        const int32_t x0 = limit(a);
        return asr(mpy(0x1d22a, x0), 3);
    }

    // 56-bit signed "greater or equal" as the CCR computes it (N xor V of the subtraction a - b), for the original's cmp / if-ge pairs.
    inline bool geAcc(const Acc a, const Acc b)
    {
        const Acc d = wrap56(a - b);
        const bool n = d < 0, v = ((a ^ b) & (a ^ d)) < 0;
        return n == v;
    }
    inline bool gtAcc(const Acc a, const Acc b) { return geAcc(a, b) && a != b; }

    // The 56300 DIV instruction (one step of a non-restoring fractional division, `div x0,a` repeated 24 times after clearing the carry):
    // the divisor is the 24-bit word s, the accumulator d. The quotient builds up in the low word.
    inline Acc divStep(const Acc d, const int32_t s, bool& carry)
    {
        const bool differ = (d < 0) != (s < 0);
        Acc shifted = wrap56(Acc(uint64_t(d) << 1) | (carry ? 1 : 0));
        shifted = differ ? wrap56(shifted + fromWord(s)) : wrap56(shifted - fromWord(s));
        carry = shifted >= 0;
        return shifted;
    }

    // The 24 DIV steps (`div x0,a` after clearing the carry, the numerator a positive word in the accumulator's high word) in one integer division: while
    // the divisor is above the numerator, the loop's quotient (the accumulator's low word) is exactly floor(numerator x 2^23 / divisor) (checked for every
    // divisor above the numerator, for the numerators 0x2b1100 and 0x040000); any other divisor runs the loop. Used by the float paths (the oracle keeps
    // the loop). Returns the low word as the loop leaves it (24-bit, not sign-extended).
    inline int32_t divideWord(const int32_t numerator, const int32_t divisor)
    {
        if(numerator > 0 && divisor > numerator) return int32_t((uint64_t(uint32_t(numerator)) << 23) / uint64_t(uint32_t(divisor)));
        Acc a = fromWord(numerator);
        bool carry = false;
        for(int i = 0; i < 24; ++i) a = divStep(a, divisor, carry);
        return int32_t(uint32_t(a0(a)) & 0xffffff);
    }
    // The step period of the SWAVE machinery: the pitch increment's mantissa into 0x2b1100 / x.
    inline int32_t periodQuotient(const int32_t divisor) { return sext24(divideWord(0x2b1100, divisor)); }

    // Time of the next steps of one oscillator inside the 16-sample block. b is the oscillator's 48-bit time-to-step state
    // (integer samples in the high word), period the 48-bit period. Each step writes (integer position, fractional index and
    // remainder) to the event list in scratch x/y[0..]; the word count is kept. Returns the new state.
    inline Acc collectSteps(Scratch& s, Acc b, const Acc period)
    {
        int w = 0;
        while(b <= fromWord(0x10))
        {
            if(w >= maxEventWords) { b = fromWord(0x11); break; }          // outside what the original is built for (a step shorter than 1/30 sample)
            const Acc scaled = mpysu(0x10, int32_t(a0(b)));              // fraction * 32 as a 48-bit value
            s.x[size_t(w++)] = a1(b);                                      // integer position
            b = wrap56(b + period);
            s.putPair(w++, scaled);                                        // fractional index (high) and remainder (low)
        }
        s.eventWords = w;
        return wrap56(b - fromWord(0x10));
    }

    // collectSteps for the two-period oscillators (SWAVE-PULS, SWAVE-ENS' pairs): the period read for each step alternates between
    // the entries of a two-entry list (the original's modulo-2 pointer, which is kept in the record: index 0 or 1 of p).
    inline Acc collectStepsAlternating(Scratch& s, Acc b, const Acc p0, const Acc p1, int& index)
    {
        int w = 0;
        while(b <= fromWord(0x10))
        {
            if(w >= maxEventWords) { b = fromWord(0x11); break; }          // outside what the original is built for (a step shorter than 1/30 sample)
            const Acc scaled = mpysu(0x10, int32_t(a0(b)));
            s.x[size_t(w++)] = a1(b);
            b = wrap56(b + (index == 0 ? p0 : p1));
            index ^= 1;
            s.putPair(w++, scaled);
        }
        s.eventWords = w;
        return wrap56(b - fromWord(0x10));
    }

    // Adds the band-limited steps of the event list into the ring: for each event a 16-tap polyphase step response
    // (table rows chosen by the 1/32 fractional index) is accumulated into the ring around the event position. Only the
    // ring (X 0x58..0x97) is written. writePointer is the ring position (0..63) of the block start, ampIndex the 0/1
    // parity of the amplitude cell read next (it toggles per event).
    template<class Rom>
    void accumulateSteps(Record& r, Scratch& s, const Rom& rom, const int writePointer, int& ampIndex)
    {
        auto ring = [&](const int p) -> int32_t& { return r.x(ringBase + (p & 63)); };
        const int events = s.eventWords >> 1;
        int ev = 0;
        int n0 = s.x[size_t(ev++)];
        for(int k = 0; k < events; ++k)
        {
            const int32_t fractionIndex = s.x[size_t(ev)];
            const int32_t fractionLow = s.y[size_t(ev)];
            ++ev;
            int p0 = (writePointer + n0) & 63;
            int p2 = p0;
            int r4 = 0x152 - fractionIndex;
            int r5 = fractionIndex + 0x312;
            const int32_t amplitude = s.y[size_t(ampCell + ampIndex)];
            ampIndex ^= 1;
            Acc b = asr(mpysu(amplitude, fractionLow), 1);
            p0 = (p0 - 1) & 63;
            const int32_t x1 = limit(b);
            b = wrap56(-b + fromWord(amplitude));
            p2 = (p2 + 0x10) & 63;
            Acc a = fromWord(ring(p2));
            int32_t y1 = rom.y(uint32_t(r5)); --r5;
            const int32_t y0 = limit(b);
            b = fromWord(ring(p0));
            for(int i = 0; i < 16; ++i)
            {
                a = mac(a, y1, x1);
                y1 = rom.y(uint32_t(r5)); r5 -= 0x1f;
                a = mac(a, y1, y0);
                ring(p0) = limit(b); p0 = (p0 + 1) & 63;
                b = fromWord(ring(p0));
                y1 = rom.y(uint32_t(r4)); ++r4;
                b = mac(b, y1, x1);
                ring(p2) = limit(a); p2 = (p2 + 1) & 63;
                y1 = rom.y(uint32_t(r4)); r4 += 0x1f;
                b = mac(b, y1, y0);
                a = fromWord(ring(p2));
                y1 = rom.y(uint32_t(r5)); --r5;
            }
            n0 = s.x[size_t(ev++)];
            ring(p0) = limit(b);
        }
    }

    // The two sine sub-oscillators of the family, added to the 16-sample lane in s.x[0..15]: phase pointers into the 8192-word sine table
    // (x 0x14a000), linearly interpolated, the frequency pair taken from scratch pair 0x40 (the pitch increment already scaled by
    // 0x17c6f9). r5 is the record offset of the first oscillator's three words (frequency pair, phase pair, gain y); the second follows.
    template<class Rom>
    void subOscillators(Record& r, Scratch& s, const Rom& rom, int r5)
    {
        Acc b = 0;
        for(int it = 0; it < 2; ++it)
        {
            Acc a = asr(s.pairAt(0x40), 1);
            b = r.pair(r5);
            s.putPair(0x40, a);
            r.putPair(r5, a); ++r5;
            a = asr(wrap56(a - b), 4);
            const int32_t stepHigh = a1(a); const uint32_t stepLow = a0(a);
            a = b;
            b = r.pair(r5);
            for(int j = 0; j < 16; ++j)
            {
                a = wrap56(a + fromPair(stepHigh, stepLow));
                s.putPair(0x10 + j, b);
                b = wrap56(b + a);
                b = withA1(b, a1(b) & 0x1fff);
                b = wrap56(b + fromWord(0x14a000));
            }
            r.x(r5) = a1(b); r.y(r5) = wrap24(a0(b)); ++r5;
            const int32_t gain = r.y(r5); ++r5;
            int r1 = 0x11, r4 = 0x10;
            uint32_t r2 = uint32_t(s.x[0x10]) & 0xffffff;
            int32_t y0 = s.y[size_t(r4++)];
            int32_t x1 = rom.x(r2); r2 = advance(r2, 1, 0x1fff);
            uint32_t r0 = uint32_t(s.x[size_t(r1++)]) & 0xffffff;
            int r3 = 0;
            for(int j = 0; j < 8; ++j)
            {
                a = mpysu(-x1, y0);
                int32_t x0 = rom.x(r2);
                a = wrap56(a + fromWord(x1));
                a = wrap56(a + fromWord(x1)); r2 = uint32_t(s.x[size_t(r1++)]) & 0xffffff;
                a = macsu(a, x0, y0);
                a = asr(a, 1); x1 = rom.x(r0); r0 = advance(r0, 1, 0x1fff); y0 = s.y[size_t(r4++)];
                b = mpysu(-x1, y0);
                x0 = rom.x(r0);
                b = wrap56(b + fromWord(x1));
                b = wrap56(b + fromWord(x1)); r0 = uint32_t(s.x[size_t(r1++)]) & 0xffffff;
                b = macsu(b, x0, y0);
                const int32_t first = limit(a);
                b = asr(b, 1);
                a = fromWord(s.x[size_t(r3++)]);
                y0 = first;
                a = mac(a, gain, y0);
                const int32_t second = limit(b);
                b = fromWord(s.x[size_t(r3--)]);
                (void)second;
                b = mac(b, x0, gain);
                x1 = rom.x(r2); r2 = advance(r2, 1, 0x1fff); y0 = s.y[size_t(r4++)];
                s.x[size_t(r3++)] = limit(a);
                s.x[size_t(r3++)] = limit(b);
            }
        }
    }

    // The common tail of the family: a one-pole smoother over the ring window, a DC-blocking second filter, then two sine
    // sub-oscillators (phase pointers into the 8192-word sine table at x 0x14a000) added with interpolation. t is the
    // clamped pitch word, ringPointer the position of the current 16-sample window in the ring. The 16 samples are written
    // twice each (left, right) as 32 words.
    template<class Rom>
    void finishBlock(Record& r, Scratch& s, const Rom& rom, const int32_t t, const int ringPointer, WordBlock& out)
    {
        // ---- first filter: smoothing coefficient interpolated from the pitch, previous coefficient used ----
        {
            Acc a = wrap56(mpy(0x15555, t) - fromWord(0x14));
            if(a < 0) a = 0;
            const uint32_t index = uint32_t(a1(a));
            const int32_t fraction = int32_t(a0(a));
            const int32_t gain = 0x7eb852;
            const int32_t low = rom.x((0x143d06 + index) & 0xffffff), high = rom.x((0x143d07 + index) & 0xffffff);
            a = macsu(mpysu(high, fraction), -low, fraction);
            a = wrap56(asr(a, 1) + fromWord(low));
            const int32_t coefficient = r.y(0x2e);
            r.y(0x2e) = limit(a);
            Acc acc = fromWord(r.x(0x1f));
            int32_t x0 = r.x(ringBase + ringPointer);
            for(int i = 0; i < 16; ++i)
            {
                const int32_t held = limit(acc);
                acc = mac(acc, gain, x0);
                s.x[size_t(i)] = held;
                acc = mac(acc, -coefficient, held);
                x0 = r.x(ringBase + ringPointer + i + 1);
            }
            r.x(0x1f) = limit(acc);
        }
        // ---- second filter: DC blocker, pole from the pitch (previous pole used) ----
        {
            Acc a = wrap56(mpy(0xb3333, t) + fromWord(-0x80));
            if(a < 0) a = 0;
            if(a > fromWord(0x63f)) a = fromWord(0x63f);
            const uint32_t oldIndex = uint32_t(r.x(0x2e)) & 0xffffff;
            r.x(0x2e) = limit(a);
            const int32_t pole = rom.x((0x1435c6 + oldIndex) & 0xffffff);
            a = fromWord(0x7fffff);
            const int32_t full = limit(a);
            a = wrap56(a - fromWord(pole));
            a = wrap56(a + fromWord(full));
            a = asr(a, 1);
            const int32_t y1 = limit(a);
            a = fromWord(r.x(0x1d));
            int32_t x0 = r.y(0x1e);
            Acc b = asl(a, 3);
            for(int i = 0; i < 16; ++i)
            {
                const int32_t y0 = limit(a);
                a = mac(a, -x0, y1);
                x0 = s.x[size_t(i)];
                a = mac(a, x0, y1);
                s.x[size_t(i)] = limit(b);
                a = mac(a, -pole, y0);
                b = asl(a, 3);
            }
            r.y(0x1e) = x0;
            r.x(0x1d) = limit(a);
        }
        // ---- two sine sub-oscillators ----
        {
            const int32_t x0c = 0x17c6f9;
            const Acc scaled = dmacSS(mpysu(x0c, s.y[0x40]), x0c, s.x[0x40]);
            s.putPair(0x40, scaled);
            subOscillators(r, s, rom, 0xc);
        }
        for(size_t i = 0; i < 16; ++i) { out[2 * i] = s.x[i]; out[2 * i + 1] = s.x[i]; }
    }

    // finishBlock on the float lane (fnaMmSwaveFloat.h): the same control words (coefficient and pole of the previous block, the sub-oscillator increments),
    // the smoother, the DC blocker and the sub-oscillators in float.
    template<class Rom>
    void finishBlockFloat(Record& r, Scratch& s, const Rom& rom, const int32_t t, const int ringPointer, WordBlock& out)
    {
        alignas(16) float lane[16];
        {
            Acc a = wrap56(mpy(0x15555, t) - fromWord(0x14));
            if(a < 0) a = 0;
            const uint32_t index = uint32_t(a1(a));
            const int32_t fraction = int32_t(a0(a));
            const int32_t low = rom.x((0x143d06 + index) & 0xffffff), high = rom.x((0x143d07 + index) & 0xffffff);
            a = macsu(mpysu(high, fraction), -low, fraction);
            a = wrap56(asr(a, 1) + fromWord(low));
            const int32_t coefficient = r.y(0x2e);
            r.y(0x2e) = limit(a);
            smootherFloat(r, ringPointer, float(0x7eb852) * kWordF, float(coefficient) * kWordF, lane);
        }
        {
            Acc a = wrap56(mpy(0xb3333, t) + fromWord(-0x80));
            if(a < 0) a = 0;
            if(a > fromWord(0x63f)) a = fromWord(0x63f);
            const uint32_t oldIndex = uint32_t(r.x(0x2e)) & 0xffffff;
            r.x(0x2e) = limit(a);
            const int32_t pole = rom.x((0x1435c6 + oldIndex) & 0xffffff);
            a = fromWord(0x7fffff);
            const int32_t full = limit(a);
            a = wrap56(a - fromWord(pole));
            a = wrap56(a + fromWord(full));
            a = asr(a, 1);
            dcBlockerFloat(r, pole, limit(a), 8.0f, lane);
        }
        {
            const int32_t x0c = 0x17c6f9;
            const Acc scaled = dmacSS(mpysu(x0c, s.y[0x40]), x0c, s.x[0x40]);
            s.putPair(0x40, scaled);
            subOscillatorsFloat(r, s, rom.floatTables(), 0xc, lane);
        }
        laneToWords(lane, out);
    }
}
