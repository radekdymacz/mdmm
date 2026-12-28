#pragma once
// FX-FLANGER (descriptor 19, engine id 85; P:$144e81 init, $144e99 trigger = rts, $144e9a..$145035 render): a flanger. Two 4096-word delay lines in the processor's
// RAM (left, right; ring pointer Y(+0x10)), a fractional delay read with a four-point cubic (Lagrange) interpolation whose weights are computed per sample, the same
// width-rotated LFO as FX-PHASER modulating the delay, a feedback tap pair, a 0.7071 wet sum and a dry/wet mix.
// Recovered from the Monomachine OS 1.32B routine in the DSP56300 interpreter; independent code (docs/MACHINES.md (Monomachine FX machines and the bus model (review record))). Knobs DEL DEP SPD MIX FB WID - INP = Y(+4..+0xb).
//
// Original behaviour kept: the depth smoother's first coefficient is the negative of its second (both are the negative of the other smoothers'), so the smoothed
// depth settles at minus DEP. Short and long immediates of the ALU instructions are both aligned to the accumulator's high word.
#include "fnaMmFx.h"
#include "fnaMmFxLfo.h"

namespace fna::mm
{
    struct FxFlanger
    {
        // Debug hook of the private gates: called at stage boundaries with the scratch memory (null in the product).
        using Snapshot = void (*)(int stage, const std::array<int32_t, 0x100>& x, const std::array<int32_t, 0x100>& y);
        static inline Snapshot snapshot = nullptr;
        static inline const std::array<int32_t, 0x100>* debugX0 = nullptr;   // the scratch the routine starts with (null: zeros)
        static inline const std::array<int32_t, 0x100>* debugY0 = nullptr;
        static constexpr uint32_t ringBase = 0x114000, ringSlot = 0x4000;
        static void init(Record& r, const int slot = 0)
        {
            r.y(0x10) = wrap24(int64_t(ringBase) + int64_t(ringSlot) * slot);
            r.x(0x11) = sext24(0x800000);
            r.x(0x12) = 0;
            int64_t a = mpy(r.y(4), sext24(0xfffc03));
            a = wrap56(a - fromWord(3));          // sub #<3: a short immediate is aligned like a long one (to the high word)
            r.x(0x1d) = limitWord(a);
            r.y(0x21) = 0; r.y(0x20) = 0; r.y(0x1d) = 0; r.x(0x22) = 0; r.y(0x22) = 0; r.y(0x13) = 0;
        }
        static void trigger(Record&) {}
        static bool junkWord(const bool, const int) { return false; }

        static void render(Record& r, const FxContext& ctx, const int32_t* in, int32_t* out)
        {
            std::array<int32_t, 0x100> X{}, Y{};
            if(debugX0 != nullptr) { X = *debugX0; Y = *debugY0; }
            r.x(-0x19) = 0;
            // fade-in: the counter Y(+0x21) runs to 0x80 blocks; Y(+0x20) is the gain it switches on (-1.0)
            {
                int64_t a = fromWord(r.y(0x21)), b = fromWord(sext24(0x800000));
                if(!(a >= fromWord(0x80))) { a = wrap56(a + fromWord(1)); b = 0; }
                r.y(0x21) = limitWord(a);
                r.y(0x20) = limitWord(b);
            }
            fxlfo::scaleInterleaved(r, in, Y);
            fxlfo::oscillator(r, 0x9566, X, Y);
            std::array<int32_t, 16> sinRamp{}, cosRamp{};
            fxlfo::widthRamps(r, ctx, 0xe0, X, Y, sinRamp, cosRamp);
            // rotate the two LFO phases by the width angle: A = cos X + sin Y into X:$20.., B = cos X - sin Y into X:$30..
            for(size_t k = 0; k < 16; ++k)
            {
                const int32_t lx = X[0x20 + k], ly = Y[0x20 + k];
                const int64_t cx = mpy(cosRamp[k], lx);
                X[0x20 + k] = limitWord(mac(cx, sinRamp[k], ly));
                X[0x30 + k] = limitWord(wrap56(cx - mpy(sinRamp[k], ly)));
            }
            if(snapshot) snapshot(1, X, Y);   // after the rotation (P:$144efa)
            fxlfo::delayAndDepth(r, wrap56(mpy(r.y(4), sext24(0xfffc03)) - fromWord(3)), 2, 10, 0xe0, X, Y);
            if(snapshot) snapshot(2, X, Y);   // after the depth ramp (P:$144f24)
            fxlfo::positions(r, 32, 10, 0xe0, X, Y);
            if(snapshot) snapshot(3, X, Y);   // after the positions (P:$144f40)
            // the fractions halved (unsigned 24 bits -> a positive fraction)
            for(size_t i = 0; i < 32; ++i) Y[0x20 + i] = int32_t((uint32_t(Y[0x20 + i]) & 0xffffff) >> 1);
            if(snapshot) snapshot(4, X, Y);   // after the halving (P:$144f4c)
            // squares X:$a0+n and cubes Y:$a0+n of the fractions
            {
                size_t r4 = 0x20, r0 = 0x9e;
                int32_t y0 = Y[r4++];
                int64_t a = fromWord(X[r0]), b = fromWord(X[r0 + 1]);
                for(size_t k = 0; k < 16; ++k)
                {
                    X[r0++] = limitWord(a); const int64_t na = mpy(y0, y0); y0 = Y[r4++]; a = na;
                    X[r0++] = limitWord(b); const int64_t nb = mpy(y0, y0); y0 = Y[r4++]; b = nb;
                }
                X[r0++] = limitWord(a); X[r0++] = limitWord(b);
            }
            {
                size_t r0 = 0xa0, r4 = 0x20, r5 = 0xa0;
                int32_t x0 = X[r0++], y0 = Y[r4++];
                for(size_t k = 0; k < 16; ++k)
                {
                    const int64_t a = mpy(y0, x0); x0 = X[r0++]; y0 = Y[r4++];
                    const int64_t b = mpy(y0, x0); x0 = X[r0++]; y0 = Y[r4++];
                    Y[r5++] = limitWord(a); Y[r5++] = limitWord(b);
                }
            }
            if(snapshot) snapshot(5, X, Y);   // after the cubes (P:$144f66)
            // the four interpolation weights of each sample: X:$40+4n..
            {
                static constexpr int32_t coefficient[11] = {sext24(0xeaaaab), 0x400000, sext24(0xd55555), 0x400000, sext24(0x800000), sext24(0xc00000), sext24(0xc00000), 0x400000, 0x7fffff, 0x155555, sext24(0xeaaaab)};
                for(size_t i = 0; i < 11; ++i) X[i] = coefficient[i];
                size_t r4 = 0x20, r0 = 0x40, r1 = 0xa0, r5 = 0xa0, r2 = 0;
                const int32_t y1 = sext24(0x800000);
                auto c = [&]() { const int32_t w = X[r2]; r2 = (r2 + 1) % 11; return w; };
                int32_t x0 = c(), y0 = Y[r5];
                for(size_t k = 0; k < 32; ++k)
                {
                    int64_t a = mpy(y0, x0); x0 = c();
                    const int32_t x1 = X[r1++];
                    a = mac(a, x1, x0); x0 = c(); y0 = Y[r4];
                    a = mac(a, y0, x0); x0 = c(); y0 = Y[r5];
                    int64_t b = mpy(y0, x0); x0 = c();
                    b = mac(b, x1, x0); x0 = c(); y0 = Y[r4];
                    b = mac(b, y0, x0);
                    b = wrap56(b - fromWord(y1)); x0 = c(); y0 = Y[r5];
                    X[r0++] = limitWord(a); X[r0++] = limitWord(b);
                    a = mpy(y0, x0); x0 = c();
                    a = mac(a, x1, x0); x0 = c(); y0 = Y[r4];
                    a = mac(a, y0, x0); x0 = c(); y0 = Y[r5++];
                    b = mpy(y0, x0); x0 = c(); y0 = Y[r4++];
                    b = mac(b, y0, x0); x0 = c(); y0 = Y[r5];
                    X[r0++] = limitWord(a); X[r0++] = limitWord(b);
                }
            }
            if(snapshot) snapshot(6, X, Y);   // after the weights (P:$144fa2)
            // the delay lines
            const uint32_t m = 0xfff;
            const uint32_t pointer = uint32_t(r.y(0x10)) & 0xffffff;
            const uint32_t lineA = pointer, lineB = (pointer + 0x1000) & 0xffffff;
            const int32_t whole = r.x(0x1d);
            // the feedback taps
            int32_t fy0 = 0, fy1 = 0, fx1 = 0x7fffff;
            {
                int64_t a = fromWord(int32_t((uint32_t(r.y(0x1d)) & 0xffffff) >> 1));
                int64_t b = fromWord(0x7fffff);
                const int32_t x0 = limitWord(a);
                b = wrap56(b - a);
                a = wrap56(fromWord(r.y(8)) - fromWord(0x400000));
                int32_t x1 = limitWord(a);
                a = mpy(x1, 0x410410);
                a = asl(a, 2);
                x1 = limitWord(a);
                a = mpy(x1, 0x7eb852);
                x1 = limitWord(a);
                const int64_t b1 = mpy(x1, x0);
                const int32_t x0b = limitWord(b);
                const int64_t a1 = mpy(x1, x0b);
                const int32_t y0 = limitWord(b1), y1 = limitWord(a1);
                const int32_t gate = r.y(0x20);
                const int64_t fa = mpy(-int64_t(y0), gate);
                const int64_t fb = mpy(-int64_t(gate), y1);
                fy0 = limitWord(fa); fy1 = limitWord(fb);
            }
            uint32_t r0 = lineA, r1 = lineB, r2 = advance(lineA, whole, m), r3 = advance(lineB, whole, m), r5 = 0, r4 = 0;
            for(int pass = 0; pass < 2; ++pass)
            {
                for(size_t k = 0; k < 16; ++k)
                {
                    const int32_t tap0 = ctx.ramRead(r2); r2 = advance(r2, 1, m);
                    int64_t a = mpy(tap0, fy1);
                    const int32_t tap1 = ctx.ramRead(r2);
                    a = mac(a, fy0, tap1);
                    const int32_t sample = Y[r4]; r4 += 2;
                    a = mac(a, fx1, sample);
                    ctx.ramWrite(r0, limitWord(a)); r0 = advance(r0, 1, m);
                }
                r5 = r0; r0 = r1; r2 = r3; r4 = 1;
            }
            // the ring pointer advances by 16 samples
            const uint32_t newPointer = advance(lineA, 16, m);
            r.y(0x10) = sext24(newPointer);
            (void) r5;
            // read with the interpolation weights at the delay positions
            {
                uint32_t p0 = lineA, p1 = lineB;
                size_t w = 0x40, n = 0x20, o = 0xe0;
                int32_t delay = X[n++];
                for(int pass = 0; pass < 2; ++pass)
                {
                    uint32_t p4 = advance(p0, delay, m);
                    for(size_t k = 0; k < 16; ++k)
                    {
                        int32_t x0 = X[w++];
                        int32_t y0 = ctx.ramRead(p4); p4 = advance(p4, 1, m);
                        delay = X[n++];
                        int64_t a = mpy(y0, x0); x0 = X[w++]; y0 = ctx.ramRead(p4); p4 = advance(p4, 1, m);
                        a = mac(a, y0, x0); x0 = X[w++]; y0 = ctx.ramRead(p4); p4 = advance(p4, 1, m);
                        a = mac(a, y0, x0); x0 = X[w++]; y0 = ctx.ramRead(p4); p4 = advance(p4, 1, m);
                        a = mac(a, y0, x0);
                        p4 = advance(p0, delay, m);
                        X[o++] = limitWord(a);
                    }
                    p0 = p1;
                }
            }
            if(snapshot) snapshot(7, X, Y);   // after the interpolated read (P:$145006)
            // wet sum: y0 = -gate x 0.7071; (dry x y0 + wet x 0.7071) per sample, left from X:$e0, right from X:$f0
            {
                const int32_t y1 = 0x5a8241;
                const int32_t y0 = limitWord(mpy(-int64_t(r.y(0x20)), y1));
                size_t r4 = 0x3e, r5 = 0, r0 = 0xe0;
                auto next = [&]() { const int32_t v = X[r0]; r0 = 0xe0 + ((r0 - 0xe0 + 0x10) & 0x1f); return v; };
                int32_t x1 = Y[r5++];
                int64_t a = 0, b = 0;
                for(size_t k = 0; k < 16; ++k)
                {
                    Y[r4++] = limitWord(a);
                    a = mpy(x1, y0); x1 = next();
                    a = mac(a, y1, x1); x1 = Y[r5++];
                    Y[r4++] = limitWord(b);
                    b = mpy(x1, y0); x1 = next();
                    b = mac(b, y1, x1); x1 = Y[r5++];
                    r0 = 0xe0 + ((r0 - 0xe0 + 1) & 0x1f);
                }
                Y[r4++] = limitWord(a); Y[r4++] = limitWord(b);
            }
            if(snapshot) snapshot(8, X, Y);   // after the wet sum (P:$145021)
            // dry / wet
            {
                const int32_t mix = r.y(7);
                const int32_t x1 = limitWord(wrap56(fromWord(0x7fffff) - fromWord(mix)));
                for(size_t k = 0; k < 16; ++k)
                {
                    int64_t a = mpy(x1, Y[2 * k]);
                    a = mac(a, Y[0x40 + 2 * k], mix);
                    int64_t b = mpy(x1, Y[2 * k + 1]);
                    b = mac(b, Y[0x40 + 2 * k + 1], mix);
                    out[2 * k] = limitWord(a);
                    out[2 * k + 1] = limitWord(b);
                }
            }
        }
    };
}
