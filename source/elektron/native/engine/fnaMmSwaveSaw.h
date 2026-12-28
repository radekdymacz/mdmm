#pragma once

#include <cstddef>

#include "fnaMmSwaveCore.h"

// SWAVE-SAW (Monomachine machine 4, docs/MACHINES.md (Machine status map)): five band-limited saw oscillators (one centre, four detuned), two
// extra square-wave style levels, two sub-oscillator sines, two one-pole post filters. The routine reads the CPU words
// y4 (UNIL), y5 (UNIW), y6 (UNIX), y8 (SUBX), y9 (SUB1), ya (SUB2) and the pitch word x(-0x27); it owns the rest.
namespace fna::mm::swave
{
    struct SawVoice
    {
        // Machine change: clear the ring and the oscillator state, set the write pointer and the two sub-oscillator phases.
        static void init(Record& r)
        {
            for(int i = 0; i < 0x30; ++i) r.x(ringBase + i) = 0;
            for(int i = 0; i < 15; ++i) { r.x(oscState + i) = 0; r.y(oscState + i) = 0; }
            r.y(ringWrite) = 0x88;
            r.y(ampParity) = 0x80;
            r.x(0xd) = 0x14a000 - 0x1000000 * 0;
            r.x(0x10) = 0x14a000;
            for(size_t i = 0; i < kLaneFloats; ++i) r.fs[i] = 0.0f;   // the float voice's ring and filters
        }
        static void trigger(Record&) {}

        // Float: the float lane (fnaMmSwaveFloat.h, the product path); false: the integer transliteration (the oracle).
        template<bool Float = false, class Rom>
        static void render(Record& r, const Rom& rom, WordBlock& out, const int stage = 99)
        {
            Scratch s;
            const int32_t pitch = r.x(-0x27);
            const Acc increment = pitchIncrement(rom, pitch);
            s.putPair(0x40, increment);
            int32_t t = pitch > 0x6000 ? 0x6000 : pitch;
            s.y[0x24] = t;

            // ---- period and frequency of the centre oscillator from the pitch word ----
            const int octave = t >> 11;
            const uint32_t index = uint32_t(t) & 0x7ff;
            Acc fine = asr(fromWord(rom.x(0x140000 + index)), 12);
            Acc coarse = asr(fromWord(rom.x(0x1407ff - index)), octave);
            fine = asl(fine, octave);
            const Acc period0 = mpy(0x17a6, limit(coarse));
            const Acc frequency0 = mpy(limit(fine), 0x56982b);
            const int32_t previousHigh = r.x(0x22), previousLow = r.y(0x22);
            s.putPair(0xc0, period0);
            r.putPair(0x22, frequency0);
            s.x[0xc8] = previousHigh; s.y[0xc8] = previousLow;

            if(stage == 1) return;
            // ---- detuned frequencies (0x23..0x26) and periods (0xc1..0xc4) from the spread (y5) ----
            const int32_t spread = r.y(5);
            const Acc spreadA = rnd(mpy(spread, 0x80)), spreadB = rnd(mpy(spread, 0x40));
            s.y[0] = limit(spreadA); s.y[1] = limit(spreadB); s.y[2] = limit(spreadA); s.y[3] = limit(spreadB);
            {
                const int32_t xHigh = r.x(0x22), xLow = r.y(0x22);
                int ri = 1;
                int row = s.y[0];
                for(int i = 0; i < 2; ++i)
                {
                    const int32_t c0 = rom.x((0x101bfb + uint32_t(row)) & 0xffffff), c1 = rom.x((0x101cfb + uint32_t(row)) & 0xffffff);
                    Acc a = dmacSU(mpysu(c0, xLow), c0, xHigh);
                    a = asl(a, 1);
                    row = s.y[size_t(ri++)];
                    Acc b = dmacSU(mpysu(c1, xLow), c1, xHigh);
                    b = asl(b, 1);
                    const int slot = 0x23 + 2 * i;
                    const int32_t o1x = r.x(slot), o1y = r.y(slot), o2x = r.x(slot + 1), o2y = r.y(slot + 1);
                    r.putPair(slot, a); r.putPair(slot + 1, b);
                    s.x[size_t(0xc9 + 2 * i)] = o1x; s.y[size_t(0xc9 + 2 * i)] = o1y;
                    s.x[size_t(0xca + 2 * i)] = o2x; s.y[size_t(0xca + 2 * i)] = o2y;
                }
                const int32_t pHigh = s.x[0xc0], pLow = s.y[0xc0];
                for(int i = 0; i < 2; ++i)
                {
                    const int32_t c0 = rom.x((0x101b7b + uint32_t(row)) & 0xffffff), c1 = rom.x((0x101c7b + uint32_t(row)) & 0xffffff);
                    Acc a = asl(dmacSU(mpysu(c0, pLow), c0, pHigh), 1);
                    row = s.y[size_t(ri++)];
                    Acc b = asl(dmacSU(mpysu(c1, pLow), c1, pHigh), 1);
                    s.putPair(0xc1 + 2 * i, a); s.putPair(0xc2 + 2 * i, b);
                }
            }

            if(stage == 2) return;
            // ---- when the pitch moved, rescale the time-to-step state of all five oscillators ----
            if(fromWord(s.x[0xc8]) != fromWord(r.x(0x22)))
            {
                int32_t yHigh = s.x[0xc0], yLow = s.y[0xc0];
                for(int i = 0; i < 5; ++i)
                {
                    const int32_t previous = s.x[size_t(0xc8 + i)];
                    Acc a = dmacSU(mpysu(previous, yLow), previous, yHigh);
                    Acc b = fromWord(clb(a));
                    a = normf(a1(b), a);
                    b = wrap56(-b);
                    const int32_t sHigh = r.x(oscState + i), sLow = r.y(oscState + i);
                    b = wrap56(b - fromWord(0x18));
                    const int32_t x0 = limit(a);
                    a = dmacSU(mpysu(x0, sLow), x0, sHigh);
                    a = normf(a1(b), a);
                    if(i < 4) { yHigh = s.x[size_t(0xc1 + i)]; yLow = s.y[size_t(0xc1 + i)]; }
                    r.putPair(oscState + i, a);
                }
            }

            if(stage == 3) return;
            // ---- step amplitudes ----
            r.x(-0x1d) = 0xa05bc;
            Acc a = mpy(r.y(4), 0x1d41d);
            Acc b = fromWord(0x1d41d);
            s.y[0x21] = limit(b);
            b = wrap56(b + mpy(r.y(8), 0xebe67));
            s.y[0x22] = limit(a);
            a = mpy(r.y(6), limit(a));
            s.y[0x20] = limit(b);
            s.y[0x23] = limit(a);
            r.y(0xe) = limit(mpy(r.y(9), 0x80000));
            r.y(0x11) = limit(mpy(r.y(0xa), 0x80000));

            if(stage == 4) return;
            // ---- the five oscillators ----
            int parity = r.y(ampParity) - ampCell;
            const int oldWrite = r.y(ringWrite);
            {
                Acc state = collectSteps(s, r.pair(oscState), s.pairAt(0xc0));
                r.putPairRaw(oscState, state);
                s.y[ampCell] = s.y[0x20]; s.y[ampCell + 1] = s.y[0x21];
                Acc w = fromWord(oldWrite);
                w = wrap56(w + fromWord(0x10));
                if(w == fromWord(0x98)) w = wrap56(w - fromWord(0x40));
                r.y(ringWrite) = limit(w);
                for(int i = 0; i < 0x10; ++i) r.x(oldWrite + i) = 0;
                const int pointer = limit(w) - ringBase;
                if constexpr(Float) { clearRingFloat(r, oldWrite); accumulateStepsFloat(r, s, rom.floatTables(), pointer, parity); }
                else accumulateSteps(r, s, rom, pointer, parity);
                r.y(ampParity) = ampCell + parity;
            }
            const int pointer = r.y(ringWrite) - ringBase;
            for(int osc = 1; osc < 5; ++osc)
            {
                Acc state = collectSteps(s, r.pair(oscState + osc), s.pairAt(0xc0 + osc));
                r.putPairRaw(oscState + osc, state);
                if(osc == 1 || osc == 3)
                {
                    const int32_t amplitude = s.y[osc == 1 ? 0x22 : 0x23];
                    s.y[size_t(ampCell + parity)] = amplitude; parity ^= 1;
                    s.y[size_t(ampCell + parity)] = amplitude; parity ^= 1;
                }
                if constexpr(Float) accumulateStepsFloat(r, s, rom.floatTables(), pointer, parity); else accumulateSteps(r, s, rom, pointer, parity);
            }
            if(stage == 5) return;
            if constexpr(Float) finishBlockFloat(r, s, rom, t, pointer, out); else finishBlock(r, s, rom, t, pointer, out);
        }
    };
}
