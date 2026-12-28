#pragma once

#include "fnaMmSwaveCore.h"

// SWAVE-PULS (Monomachine machine 5, docs/MACHINES.md (SWAVE-PULS and SWAVE-ENS (Monomachine) machine DSP review)): three band-limited pulse oscillators, each a pair of alternating steps
// (up after one period, down after the other: the two periods split one cycle by the pulse width), one centre and two detuned by the
// spread word; two sine sub-oscillators; a fixed one-pole smoother and the DC blocker of the family. The routine reads the CPU words
// y4 (UNIL, the detune spread of the side oscillators), y5 (UNIW, the detune of their periods), y6 / y7 (the two sub gains),
// y8 / y9 (pulse width and its sweep rate), y10 (trigger option) and the pitch word x(-0x27); it owns the rest.
namespace fna::mm::swave
{
    struct PulsVoice
    {
        // Record words used (offsets from the track record; y = Y half, x = X half):
        //   x/y 0x16..0x18 time to the next step of oscillator 0..2 (pairs)          y 0x19 ring write pointer         y 0x1a..0x1c amplitude cell pointer
        //   y 0x1d..0x1f period list pointer                                          x 0x20..0x22 cleared at init, otherwise unused
        //   x 0x23 / y 0x24 DC blocker state                                          x 0x25 smoother state              y 0x26 pulse width (folded)
        //   x/y 0x27..0x29 first period of oscillator 0..2, 0x2a..0x2c the second     x/y 0x2d, 0x2e, y 0x2f / x/y 0x30, 0x31, y 0x32 sub oscillators
        //   x 0x33 DC pole index (last block)                                         y 0x34 pulse width sweep phase
        static void init(Record& r)
        {
            for(int o = 0x16; o <= 0x18; ++o) { r.x(o) = 0; r.y(o) = 0; }
            r.y(0x34) = 0;
            r.x(0x23) = 0; r.x(0x24) = 0; r.x(0x25) = 0; r.x(0x20) = 0; r.x(0x21) = 0; r.x(0x22) = 0;
            for(int i = 0; i < 0x30; ++i) r.x(ringBase + i) = 0;
            r.y(0x19) = 0x88;
            for(int o = 0x1a; o <= 0x1f; ++o) r.y(o) = 0x80;
            r.x(0x2e) = 0x14a000;
            r.x(0x31) = 0x14a000;
            for(size_t i = 0; i < kLaneFloats; ++i) r.fs[i] = 0.0f;   // the float voice's ring and filters
        }
        // A trigger restarts the pulse width sweep when the trigger option (y10) is on.
        static void trigger(Record& r)
        {
            if(geAcc(fromWord(r.y(0xa)), fromWord(0x400000))) r.y(0x34) = 0;
        }

        // One oscillator: the period pair is (first, second) as the record holds them, the list pointer index is kept in y(listWord).
        template<bool Float, class Rom>
        static void oscillator(Record& r, Scratch& s, const Rom& rom, const int timeWord, const int firstWord, const int secondWord,
                               const int listWord, const int cellWord, const int ringPointer)
        {
            const Acc first = fromPair(r.x(firstWord), uint32_t(r.y(firstWord)) & 0xffffff);
            const Acc second = fromPair(r.x(secondWord), uint32_t(r.y(secondWord)) & 0xffffff);
            int index = r.y(listWord) & 1;
            Acc b = r.pair(timeWord);
            const Acc other = index == 0 ? second : first;
            if(gtAcc(b, other)) b = other;
            b = collectStepsAlternating(s, b, first, second, index);
            r.y(listWord) = (r.y(listWord) & ~1) | index;
            r.putPairRaw(timeWord, b);
            int amp = r.y(cellWord) & 1;
            if constexpr(Float) accumulateStepsFloat(r, s, rom.floatTables(), ringPointer, amp); else accumulateSteps(r, s, rom, ringPointer, amp);
            r.y(cellWord) = (r.y(cellWord) & ~1) | amp;
        }

        // Float: the float lane (fnaMmSwaveFloat.h, the product path); false: the integer transliteration (the oracle).
        template<bool Float = false, class Rom>
        static void render(Record& r, const Rom& rom, WordBlock& out, const int stage = 99)
        {
            Scratch s;
            const int32_t pitch = r.x(-0x27);
            Acc a = pitchIncrement(rom, pitch);

            // ---- reciprocal of the increment (the period of the oscillators) and the sub-oscillator increment ----
            {
                const int32_t x0c = 0x17c6f9;
                const Acc scaled = dmacSS(mpysu(x0c, int32_t(a0(a))), x0c, a1(a));
                s.putPair(0x40, scaled);
            }
            if(geAcc(a, fromWord(0x4074))) a = fromWord(0x4074);
            Acc b = fromWord(clb(a));
            a = normf(a1(b), a);
            {
                const int32_t divisor = limit(a);
                a = fromWord(0x2b1100);
                bool carry = false;
                for(int i = 0; i < 24; ++i) a = divStep(a, divisor, carry);
                a = fromWord(sext24(a0(a)));
            }
            b = wrap56(b + fromWord(0x1d));
            a = normf(a1(b), a);
            s.putPair(0, a);

            // ---- pulse width: sweep phase y(0x34) and the folded width y(0x26) ----
            a = asr(fromWord(r.y(9)), 9);
            a = wrap56(a + fromWord(r.y(0x34)));
            b = fromWord(r.y(8));
            r.y(0x34) = a1(a);
            b = wrap56(b + fromWord(a1(a)));
            b = asr(b, 1);
            // x1 = #$80: a short immediate into a data register is the byte left-aligned (0x800000, minus one): the fold of the triangle
            if(geAcc(b, fromWord(0x400000))) b = wrap56(b + fromWord(-0x800000));
            b = asl(b, 1);
            if(b < 0) b = wrap56(-b);
#ifdef SWDBG
            printf("DBG b before limit %016llx y9 %06x y8 %06x y34 %06x\n", (unsigned long long)b, r.y(9) & 0xffffff, r.y(8) & 0xffffff, r.y(0x34) & 0xffffff);
#endif
            r.y(0x26) = limit(b);

            // ---- the three oscillators' period pairs: (duty * R, R - duty * R), then the detuned pairs ----
            a = s.pairAt(0);
            b = wrap56(fromWord(0x147ae) + 2 * int64_t(0x7d70a4) * r.y(0x26));
            int32_t x1 = a1(a); int32_t x0 = int32_t(a0(a));
            const int32_t y0 = limit(b);
            b = a;
            s.x[1] = y0;
            a = dmacSS(mpysu(y0, x0), y0, x1);
            b = wrap56(b - a);
            r.putPairRaw(0x27, a);
            r.putPairRaw(0x2a, b);
            const int32_t y1 = r.y(5);
            b = wrap56(-2 * int64_t(y1) * unsignedWord(x0));
            b = wrap56((b >> 24) + (-2 * int64_t(y1) * x1));
            b = asr(b, 6);
            b = wrap56(b + fromPair(x1, uint32_t(x0)));
            if(b < 0) b = 0;
            a = dmacSS(mpysu(y1, x0), y1, x1);
            a = asr(a, 6);
            a = wrap56(a + fromPair(x1, uint32_t(x0)));
            s.putPair(0, b);
            {
                const int32_t yy = s.x[1];
                x1 = a1(a); x0 = int32_t(a0(a));
                b = a;
                a = dmacSS(mpysu(yy, x0), yy, x1);
                b = wrap56(b - a);
                r.putPairRaw(0x28, a);
                r.putPairRaw(0x2b, b);
                x1 = s.x[0]; x0 = s.y[0] & 0xffffff;
                b = s.pairAt(0);
                a = dmacSS(mpysu(yy, x0), yy, x1);
                b = wrap56(b - a);
                r.putPairRaw(0x29, a);
                r.putPairRaw(0x2c, b);
            }
            r.x(-0x1d) = 0x19999a;
            {
                const Acc g6 = mpy(0x200000, r.y(6)), g7 = mpy(0x200000, r.y(7));
                r.y(0x32) = limit(g7);
                r.y(0x2f) = limit(g6);
            }
            if(stage == 1) return;

            // ---- ring write position advances by 16, the new block's 16 words start cleared ----
            const int oldWrite = r.y(0x19);
            int write = oldWrite + 0x10;
            if(write == 0x98) write -= 0x40;
            // oscillator 0 (constant amplitude), then the two detuned oscillators (amplitude from y4)
            // The ring is cleared before the first oscillator adds into it.
            // (the order of the clear and the 0x3aa call in the original: clear first)
            r.y(0x19) = write;
            for(int i = 0; i < 0x10; ++i) r.x(oldWrite + i) = 0;
            if constexpr(Float) clearRingFloat(r, oldWrite);
            const int pointer = write - ringBase;
            s.y[ampCell] = 0x70a3d; s.y[ampCell + 1] = int32_t(0xf8f5c3 - 0x1000000);
            oscillator<Float>(r, s, rom, 0x16, 0x27, 0x2a, 0x1d, 0x1a, pointer);
            {
                const Acc amplitude = mpy(0x70a3d, r.y(4));
                s.y[ampCell] = limit(amplitude); s.y[ampCell + 1] = limit(wrap56(-amplitude));
            }
            oscillator<Float>(r, s, rom, 0x17, 0x28, 0x2b, 0x1e, 0x1b, pointer);
            oscillator<Float>(r, s, rom, 0x18, 0x29, 0x2c, 0x1f, 0x1c, pointer);
            if(stage == 2) return;

            // ---- fixed smoother, DC blocker, sub-oscillators, output ----
            if constexpr(Float)
            {
                alignas(16) float lane[16];
                smootherFloat(r, pointer, float(0x333333) * kWordF, float(0x54) * kWordF, lane);
                Acc acc = mpy(0x80000, r.x(-0x27));
                acc = wrap56(acc + fromWord(-0x80));
                if(acc < 0) acc = 0;
                if(gtAcc(acc, fromWord(0x63f))) acc = fromWord(0x63f);
                const int32_t oldIndex = r.x(0x33);
                r.x(0x33) = limit(acc);
                r.x(-0x1a) = oldIndex;
                const int32_t pole = rom.x((0x1435c6 + uint32_t(oldIndex)) & 0xffffff);
                acc = fromWord(0x7fffff);
                const int32_t full = limit(acc);
                acc = wrap56(acc - fromWord(pole));
                acc = wrap56(acc + fromWord(full));
                acc = asr(acc, 1);
                dcBlockerFloat(r, pole, limit(acc), 4.0f, lane);
                subOscillatorsFloat(r, s, rom.floatTables(), 0x2d, lane);
                laneToWords(lane, out);
                return;
            }
            {
                Acc acc = fromWord(r.x(0x25));
                int32_t xs = r.x(ringBase + pointer);
                for(int i = 0; i < 16; ++i)
                {
                    const int32_t held = limit(acc);
                    acc = mac(acc, 0x333333, xs);
                    s.x[size_t(i)] = held;
                    acc = mac(acc, -0x54, held);
                    xs = r.x(ringBase + pointer + i + 1);
                }
                r.x(0x25) = limit(acc);
            }
            {
                Acc acc = mpy(0x80000, r.x(-0x27));
                acc = wrap56(acc + fromWord(-0x80));
                if(acc < 0) acc = 0;
                if(gtAcc(acc, fromWord(0x63f))) acc = fromWord(0x63f);
                const int32_t oldIndex = r.x(0x33);
                r.x(0x33) = limit(acc);
                r.x(-0x1a) = oldIndex;
                const int32_t pole = rom.x((0x1435c6 + uint32_t(oldIndex)) & 0xffffff);
                acc = fromWord(0x7fffff);
                const int32_t full = limit(acc);
                acc = wrap56(acc - fromWord(pole));
                acc = wrap56(acc + fromWord(full));
                acc = asr(acc, 1);
                const int32_t gain = limit(acc);
                acc = fromWord(r.x(0x23));
                int32_t xp = r.y(0x24);
                Acc lag = asl(acc, 2);
                for(int i = 0; i < 16; ++i)
                {
                    const int32_t held = limit(acc);
                    acc = mac(acc, -xp, gain);
                    xp = s.x[size_t(i)];
                    acc = mac(acc, xp, gain);
                    s.x[size_t(i)] = limit(lag);
                    acc = mac(acc, -pole, held);
                    lag = asl(acc, 2);
                }
                r.y(0x24) = xp;
                r.x(0x23) = limit(acc);
            }
            subOscillators(r, s, rom, 0x2d);
            for(size_t i = 0; i < 16; ++i) { out[2 * i] = s.x[i]; out[2 * i + 1] = s.x[i]; }
        }
    };
}
