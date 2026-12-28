#pragma once

#include "fnaMmSwaveCore.h"

// SWAVE-ENS (Monomachine machine 14, docs/MACHINES.md (SWAVE-PULS and SWAVE-ENS (Monomachine) machine DSP review)): an ensemble of four band-limited pulse oscillators (the centre and three at
// pitch intervals set by the PCH1..PCH3 knobs), a fixed smoother and the DC blocker; and, as a second routine of the machine that the
// firmware runs inside the track chain, a chorus-like ENSEMBLE stage (EnsEnsemble below).
//
// Voice routine (init P:$145ab5, render P:$145ae3, trigger an immediate return). Words read: y4..y6 (PCH1..PCH3, interval index = the knob
// words >> 16), y7 (oscillator amplitude), y8 (pulse width) and the pitch word x(-0x27); it owns the rest of the record.
namespace fna::mm::swave
{
    struct EnsVoice
    {
        // Record words (offsets from the track record):
        //   x/y 0x23..0x26 time to the next step of oscillator 0..3 (pairs)        x/y 0x2a..0x2d frequency of oscillator 0..3 (pairs)
        //   y 0x1a ring write pointer, y 0x1b..0x1e amplitude cell pointers, y 0x1f..0x22 period list pointers
        //   x 0x27 / y 0x28 DC blocker state, x 0x29 smoother state, y 0x2e smoother coefficient
        //   (the ensemble stage:) x 0x30 / 0x31 quadrature LFO state, y 0x32 smoothed rate, y 0x33 fade flag, y 0x34 fade counter, y 0x36 delay pointer
        static constexpr uint32_t continuation = 0x145c48;   // the address the voice leaves in x(-0x1c) for the chain to run the ensemble
        static void init(Record& r, const int slot = 0)
        {
            for(int i = 0; i < 0x30; ++i) r.x(ringBase + i) = 0;
            for(int i = 0; i < 12; ++i) { r.x(0x23 + i) = 0; r.y(0x23 + i) = 0; }
            r.y(0x1a) = 0x88;
            for(int o = 0x1b; o <= 0x1e; ++o) r.y(o) = 0x80;
            for(int o = 0x1f; o <= 0x22; ++o) r.y(o) = 0xc0;
            r.x(0x37) = 0x7f5c29;
            r.y(0x37) = 0x147ae;
            r.x(0x31) = 0; r.y(0x34) = 0; r.y(0x32) = 0;
            r.y(0x36) = 0x114000 + 0x4000 * slot;
            r.x(0x30) = -0x800000;                                  // #$80 into a data register is the byte left-aligned
            for(size_t i = 0; i < kLaneFloats; ++i) r.fs[i] = 0.0f;   // the float voice's ring and filters
        }
        static void trigger(Record&) {}

        // Float: the float lane (fnaMmSwaveFloat.h, the product path); false: the integer transliteration (the oracle).
        template<bool Float = false, class Rom>
        static void render(Record& r, const Rom& rom, WordBlock& out)
        {
            Scratch s;
            const int32_t pitch = r.x(-0x27);

            // ---- the centre oscillator's period and frequency from the (clamped) pitch word ----
            Acc a = fromWord(pitch);
            if(geAcc(a, fromWord(0x4d55))) a = fromWord(0x4d55);
            a = wrap56(a - fromWord(0x800));
            if(a < 0) a = 0;
            Acc b = asr(a, 11);
            a = andHigh(a, 0x7ff);
            const uint32_t indexUp = uint32_t(a1(a)) & 0xffffff;
            a = wrap56(-a);
            int32_t x0 = limit(b);
            const uint32_t indexDown = uint32_t(a1(a)) & 0xffffff;
            b = fromWord(rom.x((0x140000 + indexUp) & 0xffffff));
            b = asr(b, 12);
            b = asl(b, x0 & 0x3f);
            a = fromWord(rom.x((0x1407ff + indexDown) & 0xffffff));
            int32_t x1 = limit(b);
            a = asr(a, x0 & 0x3f);
            x0 = limit(a);
            a = mpy(0x17a6, x0);
            b = mpy(0x56982b, x1);
            s.putPair(0, a);
            s.putPair(1, b);

            // ---- the three other oscillators: period and frequency scaled by the interval tables (index = the PCH knob words) ----
            int32_t oldY1 = r.x(0x2a), oldY0 = r.y(0x2a);
            r.putPair(0x2a, b);
            s.putPair(0xc0, a);
            {
                int knobWord = 4, freqWord = 0x2b, periodWord = 0xc1, oldWord = 0xc8, ratioWord = 0x8c;
                for(int i = 0; i < 3; ++i)
                {
                    const int32_t k = r.y(knobWord++);
                    const Acc t = mpy(0x80, k);
                    const int32_t n = a1(t);
                    s.x[size_t(oldWord)] = oldY1; s.y[size_t(oldWord)] = oldY0; ++oldWord;
                    int32_t y1 = s.x[0], y0 = s.y[0];
                    int32_t c = rom.x((0x101a7b + uint32_t(n)) & 0xffffff);
                    Acc pa = dmacSS(mpysu(c, y0), c, y1);
                    c = rom.x((0x101afb + uint32_t(n)) & 0xffffff);
                    y1 = s.x[1]; y0 = s.y[1];
                    Acc pb = dmacSS(mpysu(c, y0), c, y1);
                    s.y[size_t(ratioWord++)] = c;
                    pb = asl(pb, 2);
                    pa = asl(pa, 2);
                    s.putPair(periodWord++, pa);
                    oldY1 = r.x(freqWord); oldY0 = r.y(freqWord);
                    r.putPair(freqWord++, pb);
                }
                s.x[size_t(oldWord)] = oldY1; s.y[size_t(oldWord)] = oldY0;
            }

            // ---- each period splits into a high and a low part by the pulse width (y8): pairs 0xa0..0xa7 ----
            {
                const int32_t duty = limit(wrap56(fromWord(0x147ae) + 2 * int64_t(0x7d70a4) * r.y(8)));
                int32_t px1 = s.x[0xc0], px0 = s.y[0xc0];
                for(int k = 0; k < 4; ++k)
                {
                    Acc whole = s.pairAt(0xc0 + k);
                    const Acc high = dmacSS(mpysu(duty, px0), duty, px1);
                    whole = wrap56(whole - high);
                    px1 = s.x[size_t(0xc0 + k + 1)]; px0 = s.y[size_t(0xc0 + k + 1)];
                    s.putPair(0xa0 + 2 * k, high);
                    s.putPair(0xa0 + 2 * k + 1, whole);
                }
            }

            // ---- when a frequency moved, rescale that oscillator's time-to-step state ----
            {
                int32_t py1 = s.x[0xc0], py0 = s.y[0xc0];
                int next = 0xc1;
                for(int i = 0; i < 4; ++i)
                {
                    int32_t px = s.x[size_t(0xc8 + i)];
                    Acc t = dmacSU(mpysu(px, py0), px, py1);
                    Acc u = fromWord(clb(t));
                    t = normf(a1(u), t);
                    u = wrap56(-u);
                    const int32_t sy1 = r.x(0x23 + i), sy0 = r.y(0x23 + i);
                    u = wrap56(u - fromWord(0x18));
                    px = limit(t);
                    t = dmacSU(mpysu(px, sy0), px, sy1);
                    t = normf(a1(u), t);
                    u = fromWord(r.x(0x2a + i));
                    const bool unchanged = u == fromWord(s.x[size_t(0xc8 + i)]);
                    if(unchanged) t = r.pair(0x23 + i);
                    py1 = s.x[size_t(next)]; py0 = s.y[size_t(next)]; ++next;
                    r.putPair(0x23 + i, t);
                }
            }

            // ---- oscillator 0, its steps into the ring ----
            const int oldWrite = r.y(0x1a);
            for(int o = 0; o < 4; ++o)
            {
                s.putPair(0xc0, s.pairAt(0xa0 + 2 * o));
                s.putPair(0xc1, s.pairAt(0xa0 + 2 * o + 1));
                int index = r.y(0x1f + o) & 1;
                const Acc state = collectStepsAlternating(s, r.pair(0x23 + o), s.pairAt(0xc0), s.pairAt(0xc1), index);
                r.y(0x1f + o) = (r.y(0x1f + o) & ~1) | index;
                r.putPairRaw(0x23 + o, state);
                if(o == 0)
                {
                    const int32_t amplitude = r.y(7);
                    const Acc up = wrap56(fromWord(0x5c28f) + 2 * int64_t(sext24(0xf62183)) * amplitude);
                    const Acc down = wrap56(fromWord(0x5c28f) + 2 * int64_t(sext24(0xfe4226)) * amplitude);
                    s.y[0x82] = limit(up); s.y[0x80] = limit(up);
                    s.y[0x81] = limit(down); s.y[0x83] = limit(down);
                    r.x(-0x1d) = 0x280000;                              // #$28 into a data register: left-aligned
                    int write = oldWrite + 0x10;
                    if(write == 0x98) write -= 0x40;
                    r.y(0x1a) = write;
                    for(int i = 0; i < 0x10; ++i) r.x(oldWrite + i) = 0;
                    if constexpr(Float) clearRingFloat(r, oldWrite);
                }
                else
                {
                    const bool muted = s.y[size_t(0x8b + o)] == 0x200000;
                    const Acc a82 = muted ? 0 : fromWord(s.y[0x82]), a83 = muted ? 0 : fromWord(s.y[0x83]);
                    s.y[0x80] = limit(a82); s.y[0x81] = limit(a83);
                }
                int amp = r.y(0x1b + o) & 1;
                if constexpr(Float) accumulateStepsFloat(r, s, rom.floatTables(), r.y(0x1a) - ringBase, amp);
                else accumulateSteps(r, s, rom, r.y(0x1a) - ringBase, amp);
                r.y(0x1b + o) = (r.y(0x1b + o) & ~1) | amp;
            }
            const int pointer = r.y(0x1a) - ringBase;
            if constexpr(Float)
            {
                // the same control words as below; the smoother (gain 0.5) and the DC blocker (pole index 0, output x 8) on the float lane
                Acc f = mpy(0x15555, pitch);
                f = wrap56(f - fromWord(0x15));
                if(f < 0) f = 0;
                const uint32_t index = uint32_t(a1(f)) & 0xffffff;
                const int32_t fraction = int32_t(a0(f));
                const int32_t low = rom.x((0x143d06 + index) & 0xffffff), high = rom.x((0x143d07 + index) & 0xffffff);
                f = macsu(mpysu(high, fraction), -low, fraction);
                f = asr(f, 1);
                f = wrap56(f + fromWord(low));
                const int32_t coefficient = r.y(0x2e);
                r.y(0x2e) = limit(f);
                alignas(16) float lane[16];
                smootherFloat(r, pointer, 0.5f, float(coefficient) * kWordF, lane);
                const int32_t pole = rom.x(0x1435c6);
                Acc acc = fromWord(0x7fffff);
                const int32_t full = limit(acc);
                acc = wrap56(acc - fromWord(pole));
                acc = wrap56(acc + fromWord(full));
                acc = asr(acc, 1);
                dcBlockerFloat(r, pole, limit(acc), 8.0f, lane);
                laneToWords(lane, out);
                r.x(-0x1c) = int32_t(continuation);
                return;
            }

            // ---- smoother (gain 0.5, coefficient from the pitch) ----
            {
                Acc f = mpy(0x15555, pitch);
                f = wrap56(f - fromWord(0x15));
                if(f < 0) f = 0;
                const uint32_t index = uint32_t(a1(f)) & 0xffffff;
                const int32_t fraction = int32_t(a0(f));
                const int32_t low = rom.x((0x143d06 + index) & 0xffffff), high = rom.x((0x143d07 + index) & 0xffffff);
                f = macsu(mpysu(high, fraction), -low, fraction);
                f = asr(f, 1);
                f = wrap56(f + fromWord(low));
                const int32_t coefficient = r.y(0x2e);
                r.y(0x2e) = limit(f);
                Acc acc = fromWord(r.x(0x29));
                int32_t xs = r.x(ringBase + pointer);
                for(int i = 0; i < 16; ++i)
                {
                    const int32_t held = limit(acc);
                    acc = mac(acc, 0x400000, xs);
                    s.x[size_t(i)] = held;
                    acc = mac(acc, -coefficient, held);
                    xs = r.x(ringBase + pointer + i + 1);
                }
                r.x(0x29) = limit(acc);
            }

            // ---- DC blocker (pole index 0: the original multiplies the pitch word by zero) and the output ----
            {
                Acc acc = wrap56(mpy(0, pitch) + fromWord(-0x80));
                if(acc < 0) acc = 0;
                if(gtAcc(acc, fromWord(0x63f))) acc = fromWord(0x63f);
                const uint32_t poleIndex = uint32_t(a1(acc)) & 0xffffff;
                const int32_t pole = rom.x((0x1435c6 + poleIndex) & 0xffffff);
                acc = fromWord(0x7fffff);
                const int32_t full = limit(acc);
                acc = wrap56(acc - fromWord(pole));
                acc = wrap56(acc + fromWord(full));
                acc = asr(acc, 1);
                const int32_t gain = limit(acc);
                acc = fromWord(r.x(0x27));
                int32_t xv = r.y(0x28);
                for(int i = 0; i < 16; ++i)
                {
                    const Acc lag = asl(acc, 3);
                    const int32_t held = limit(acc);
                    acc = mac(acc, -xv, gain);
                    xv = s.x[size_t(i)];
                    acc = mac(acc, xv, gain);
                    acc = mac(acc, -pole, held);
                    out[size_t(2 * i)] = limit(lag); out[size_t(2 * i + 1)] = limit(lag);
                }
                r.y(0x28) = xv;
                r.x(0x27) = limit(acc);
            }
            r.x(-0x1c) = int32_t(continuation);
        }
    };

    // The 1024-word delay line of one ensemble (Y memory in the original, 0x114000 + 0x4000 * slot); the record's y(0x36) points into it.
    struct EnsRing
    {
        std::array<int32_t, 1024> w{};
    };

    // The ensemble stage (P:$145c48..$145ccd): the firmware runs it at the start of the track chain's delay stage (P:$97c), on the chain's
    // 16-frame stereo block (x:0..0xf left, x:0x10..0x1f right) after the amplifier gain and the sample-rate reduction; panSin and panCos
    // are the pan words the chain has left in y:0 and y:1. It fades in over 64 blocks, runs a quadrature LFO, reads two LFO-modulated
    // interpolating taps (one per LFO phase) from the delay line of the block's mono mix, and mixes the taps with the dry block.
    struct EnsEnsemble
    {
        // The control of a block (shared by the float stage): the fade-in, the four tap gains (y:0xc0..0xc3) and the dry gain (y:0xc4), the LFO series
        // (x:0x20.. and x:0x30..) and its state x(0x30), x(0x31).
        static void control(Record& r, Scratch& s, const int32_t panSin, const int32_t panCos)
        {
            s.y[0] = panSin; s.y[1] = panCos;
            // ---- fade-in counter and the four mixing gains (y:0xc0..0xc3, dry gain y:0xc4) ----
            Acc b = fromWord(0x7fffff);
            Acc a = fromWord(r.y(0x34));
            if(!geAcc(a, fromWord(0x40))) { a = wrap56(a + fromWord(1)); b = 0; }
            r.y(0x34) = limit(a);
            r.y(0x33) = limit(b);
            a = fromWord(0x7fffff);
            int32_t x1 = r.y(9);
            b = mpy(0x66666, x1);
            x1 = r.y(0x32);
            b = mac(b, 0x79999a, x1);
            r.y(0x32) = limit(b);
            { const Acc previous = a; a = wrap56(a - fromWord(x1)); b = previous; }
            int32_t x0 = r.y(0xa);
            s.y[0xc4] = limit(a);
            int32_t y1 = limit(b);
            a = b;
            a = mac(a, -0x400000, x0);
            { const Acc next = mpy(y1, x1); y1 = s.y[1]; b = next; }
            int32_t y0 = limit(a);
            { const Acc next = mpy(x1, y0); y0 = s.y[0]; a = next; }
            x0 = r.y(0x33);
            { const Acc next = mpy(y0, x0); x1 = limit(b); b = next; }
            { const Acc next = mpy(x0, y1); x0 = limit(a); a = next; }
            y0 = limit(b);
            { const Acc next = mpy(y0, x0); y1 = limit(a); b = next; }
            a = mpy(y1, x1);
            { const Acc next = mpy(x0, y1); s.y[0xc0] = limit(a); a = next; }
            { const Acc next = mpy(x1, y0); s.y[0xc1] = limit(b); b = next; }
            s.y[0xc2] = limit(a);
            s.y[0xc3] = limit(b);

            // ---- the quadrature LFO: 16 steps of a coupled pair (state x(0x30), x(0x31)); the series land in x:0x20.. and x:0x30.. ----
            y1 = r.x(0x30);
            b = fromWord(r.x(0x31));
            a = fromWord(y1);
            x0 = 0xef;
            {
                int r0 = 0x30, r1 = 0x20;
                for(int i = 0; i < 16; ++i)
                {
                    { const int32_t held = limit(b); s.x[size_t(r0++)] = held; y0 = held; b = mac(b, -x0, y1); }
                    { const int32_t held = limit(a); s.x[size_t(r1++)] = held; y1 = held; a = mac(a, y0, x0); }
                }
            }

            r.x(0x31) = limit(b);
            r.x(0x30) = limit(a);
        }

        static void run(Record& r, EnsRing& ring, std::array<int32_t, 32>& lanes, const int32_t panSin, const int32_t panCos)
        {
            Scratch s;
            for(size_t i = 0; i < 32; ++i) s.x[i] = lanes[i];
            control(r, s, panSin, panCos);
            auto slot = [&](const uint32_t address) -> int32_t& { return ring.w[address & 0x3ff]; };
            Acc a = fromWord(r.x(0x30)), b = 0;   // a: the LFO's last value (the routine stores it once more, at x:0x7f, unused)
            int32_t x0 = 0, x1 = 0, y0 = 0, y1 = 0;

            // ---- two LFO-modulated interpolating taps from the delay line, 16 samples each into x:0x80.. and x:0x90.. ----
            uint32_t r0 = uint32_t(r.y(0x36)) & 0xffffff;
            r0 = advance(r0, -0x190, 0x3ff);
            int r2 = 0x20;
            const uint32_t start = r0;
            uint32_t r4 = r0;
            x0 = 0x154;
            x1 = s.x[size_t(r2++)];
            { const Acc next = mpy(x1, x0); x1 = s.x[size_t(r2++)]; b = next; }
            int32_t n4 = a1(b);
            r0 = advance(r0, 1, 0x3ff);
            int r3 = 0x7f;
            int count = 0xf;
            r4 = advance(r4, n4, 0x3ff);
            y0 = slot(r4); r4 = advance(r4, 1, 0x3ff);
            for(int outer = 0; outer < 2; ++outer)
            {
                for(int inner = 0; inner < count; ++inner)
                {
                    { const Acc next = mpy(x1, x0); x1 = int32_t(a0(b)); b = next; }
                    s.x[size_t(r3++)] = limit(a);
                    y1 = slot(r4); r4 = advance(r4, 1, 0x3ff);
                    r4 = r0;
                    n4 = a1(b);
                    r0 = advance(r0, 1, 0x3ff);
                    a = mpysu(y1, x1);
                    a = macsu(a, -y0, x1);
                    a = asr(a, 1);
                    r4 = advance(r4, n4, 0x3ff);
                    a = wrap56(a + fromWord(y0));
                    x1 = s.x[size_t(r2++)];
                    y0 = slot(r4); r4 = advance(r4, 1, 0x3ff);
                }
                count = 0x11;
                r0 = start;
            }
            s.x[size_t(r3++)] = limit(a);

            // ---- the block's mono mix into the delay line ----
            {
                int p0 = 0, p1 = 0x10;
                r4 = uint32_t(r.y(0x36)) & 0xffffff;
                y0 = 0x400000;
                x0 = s.x[size_t(p0++)];
                { a = mpy(y0, x0); x0 = s.x[size_t(p1++)]; }
                { a = mac(a, y0, x0); x0 = s.x[size_t(p0++)]; }
                for(int i = 0; i < 8; ++i)
                {
                    { b = mpy(y0, x0); x0 = s.x[size_t(p1++)]; }
                    { b = mac(b, y0, x0); x0 = s.x[size_t(p0++)]; slot(r4) = limit(a); r4 = advance(r4, 1, 0x3ff); }
                    { a = mpy(y0, x0); x0 = s.x[size_t(p1++)]; }
                    { a = mac(a, y0, x0); x0 = s.x[size_t(p0++)]; slot(r4) = limit(b); r4 = advance(r4, 1, 0x3ff); }
                }
                r.y(0x36) = int32_t(r4);
            }

            // ---- dry block and the two taps mixed with the four gains ----
            {
                int p0 = 0, p3 = 0xf, p4 = 0, p1 = 0x80, p2 = 0x90, p5 = 0;
                y1 = s.y[0xc4];
                x1 = s.x[size_t(p0++)];
                b = fromWord(s.x[size_t(p3)]); ++p3;
                x0 = s.x[size_t(p3)]; --p3;
                auto gain = [&]() { const int32_t g = s.y[size_t(0xc0 + p5)]; p5 = (p5 + 1) & 3; return g; };
                for(int i = 0; i < 16; ++i)
                {
                    a = mpy(y1, x1);
                    s.x[size_t(p3)] = limit(b); p3 += 2;
                    { const Acc next = mpy(x0, y1); x1 = s.x[size_t(p1++)]; y0 = gain(); b = next; }
                    { a = mac(a, x1, y0); y0 = gain(); }
                    { b = mac(b, x1, y0); x1 = s.x[size_t(p2++)]; y0 = gain(); }
                    { a = mac(a, x1, y0); x0 = s.x[size_t(p3)]; --p3; y0 = gain(); }
                    { b = mac(b, x1, y0); x1 = s.x[size_t(p0++)]; }
                    s.x[size_t(p4++)] = limit(a);
                }
                s.x[size_t(p3)] = limit(b);
            }
            for(size_t i = 0; i < 32; ++i) lanes[i] = s.x[i];
        }

        // The same stage in float (the product path since 2026-11-01, owner decision "sounds the same"; run() above is the oracle): the control and the LFO
        // exact (control()), the taps' integer offsets and fractions exact, the delay line, the interpolation and the mix in float. The ring's words hold
        // floats on this path (a cleared ring is 0.0f). `left`, `right`: the chain's 16 frames, changed in place.
        static void runFloat(Record& r, EnsRing& ring, float* const __restrict left, float* const __restrict right, const int32_t panSin, const int32_t panCos)
        {
#if defined(__GNUC__) || defined(__clang__)
            typedef float __attribute__((__may_alias__)) RingFloat;
#else
            typedef float RingFloat;
#endif
            RingFloat* const line = reinterpret_cast<RingFloat*>(ring.w.data());
            constexpr float kW = 1.0f / 8388608.0f, kHi = 8388607.0f / 8388608.0f;
            const auto clip = [=](const float v) { return v < -1.0f ? -1.0f : (v > kHi ? kHi : v); };
            Scratch s;
            control(r, s, panSin, panCos);
            const uint32_t write = uint32_t(r.y(0x36)) & 0xffffff;
            const uint32_t base = advance(write, -0x190, 0x3ff);
            // the taps: position base + m + the LFO's integer part, the fraction its low word (unsigned)
            float tap[2][16];
            for(int t = 0; t < 2; ++t)
                for(uint32_t m = 0; m < 16; ++m)
                {
                    const Acc p = mpy(s.x[0x20 + 0x10 * size_t(t) + m], 0x154);
                    const uint32_t at = advance(advance(base, int32_t(m), 0x3ff), a1(p), 0x3ff);
                    const float y0 = line[at & 0x3ff], y1 = line[(at + 1) & 0x3ff];
                    tap[t][m] = clip(y0 + (y1 - y0) * (float(a0(p)) * (1.0f / 16777216.0f)));
                }
            // the block's mono mix into the line, then the dry block and the taps by the four gains
            for(uint32_t k = 0; k < 16; ++k) line[(write + k) & 0x3ff] = clip(0.5f * (left[k] + right[k]));
            r.y(0x36) = int32_t(advance(write, 16, 0x3ff));
            const float dry = float(s.y[0xc4]) * kW, gA = float(s.y[0xc0]) * kW, gB = float(s.y[0xc1]) * kW, gC = float(s.y[0xc2]) * kW, gD = float(s.y[0xc3]) * kW;
            for(size_t k = 0; k < 16; ++k)
            {
                const float l = dry * left[k] + gA * tap[0][k] + gC * tap[1][k];
                const float rr = dry * right[k] + gB * tap[0][k] + gD * tap[1][k];
                left[k] = clip(l); right[k] = clip(rr);
            }
        }
    };
}
