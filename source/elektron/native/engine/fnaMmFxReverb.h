#pragma once
// FX-REVERB (descriptor 13, engine id 80; P:$14538e init, $1453db trigger = rts, $1453dc..$14561b render): a mono-in, stereo-out reverb. The stereo input is summed to a
// mono block, smeared by five all-pass diffusers (rings in the processor RAM), fed into six damped comb lines (four fixed, two with an LFO-modulated, interpolated read)
// whose outputs are mixed by an orthogonal (sum / difference) matrix with the six decay gains of the DEC row, gated by an envelope follower with a hold counter and a
// ramped gain, filtered by a one-pole high pass (HP) and low pass (LP), and mixed with the dry input.
// Recovered from the Monomachine OS 1.32B routine in the DSP56300 interpreter; independent code (docs/MACHINES.md (Monomachine FX machines and the bus model (review record))). Knobs DEC DAMP GATE MIX HP LP - INP =
// Y(+4..+0xb) (Y(+0xa) unused). The ROM data (the decay and damping rows, the ring moduli, the all-pass coefficients) is engine/romTables/mmReverbRom.h.
#include "fnaMmFx.h"
#include "fnaMmFxRom.h"

namespace fna::mm
{
    struct FxReverb
    {
        static constexpr uint32_t ringBase = 0x114000, ringSlot = 0x4000;
        using Snapshot = void (*)(int stage, const std::array<int32_t, 0x100>& x, const std::array<int32_t, 0x100>& y);
        static inline Snapshot snapshot = nullptr;
        static inline const std::array<int32_t, 0x100>* debugX0 = nullptr;
        static inline const std::array<int32_t, 0x100>* debugY0 = nullptr;

        static void init(Record& r, const int slot = 0)
        {
            const int32_t base = wrap24(int64_t(ringBase) + int64_t(ringSlot) * slot);
            for(int i = 0x26; i < 0x2c; ++i) r.y(i) = 0;
            r.y(0x20) = 0; r.y(0x25) = 1000000; r.y(0x32) = 0x14a000;
            constexpr int32_t readOffset[6] = {0, 0x1000, 0x2000, 0x2800, 0x3000, 0xc00};
            constexpr int32_t writeOffset[6] = {0xa67, 0x1000 + 0x98f, 0x2713, 0x2e55, 0x3577, 0xc00 + 0x265};
            for(int i = 0; i < 6; ++i) { r.y(0x33 + i) = base + readOffset[i]; r.y(0x39 + i) = base + writeOffset[i]; }
            constexpr int32_t diffuser[5] = {0x19c0, 0x1a00, 0x1a80, 0x1b00, 0x1c00};
            for(int i = 0; i < 5; ++i) r.y(0x3f + i) = base + diffuser[i];
            r.y(0x48) = 0; r.y(0x47) = 0;
        }
        static void trigger(Record&) {}
        // the record words that hold addresses of the host's buffers: Y(+0x45) is the output address, Y(+0x46) the input address (written and read back in one render)
        static bool junkWord(const bool, const int) { return false; }

        static void render(Record& r, const FxContext& ctx, const int32_t* in, int32_t* out)
        {
            const FxRomReader& rom = ctx.rom != nullptr ? *ctx.rom : FxRomReader::original();
            std::array<int32_t, 0x100> X{}, Y{};
            if(debugX0 != nullptr) { X = *debugX0; Y = *debugY0; }
            auto ramR = [&](const uint32_t a) { return ctx.ramRead(a); };
            r.x(-0x19) = 0;
            r.y(0x45) = 0x100;
            r.y(0x46) = int32_t(ctx.inputAddress);
            // fade-in (256 blocks): the flag Y(+0x47) is the gain of the combs' decay
            {
                int64_t a = fromWord(r.y(0x48)), b = fromWord(0x7fffff);
                if(!(a >= fromWord(0x100))) { a = wrap56(a + fromWord(1)); b = 0; }
                r.y(0x48) = limitWord(a);
                r.y(0x47) = limitWord(b);
            }
            // the table rows: damping (a row of zeros while fading) and decay
            {
                uint32_t damp = 0x1457ac;
                if(r.y(0x47) != 0) damp = uint32_t(0x1457b2 + 6 * (r.y(5) >> 17));
                r.y(0x13) = int32_t(damp & 0xffffff);
                r.y(0x12) = int32_t(uint32_t(0x14562c + 6 * (r.y(4) >> 17)) & 0xffffff);
            }
            // the gate threshold
            {
                const int32_t g = r.y(6);
                int64_t b = asr(mpy(g, g), 11);
                if(b > fromWord(0xfa0)) b = fromWord(0xf4240);
                r.y(0x25) = limitWord(b);
            }
            // the mono block Y:$0..$f
            {
                const int32_t v = r.y(0xb);
                const int32_t g = limitWord(mpy(v, v));
                for(size_t k = 0; k < 16; ++k)
                {
                    int64_t a = mpy(g, in[2 * k]);
                    a = mac(a, g, in[2 * k + 1]);
                    a = asl(a, 1);
                    Y[k] = limitWord(a);
                }
            }
            if(snapshot) snapshot(1, X, Y);   // P:$145421
            // five all-pass diffusers, in place on Y:$0..$f
            {
                int64_t t = mpy(r.y(4), 0x66666);
                t = wrap56(t + fromWord(0x59999a));
                const int32_t y1 = limitWord(mpy(limitWord(t), r.y(0x47)));
                for(int i = 0; i < 5; ++i)
                {
                    const uint32_t m = uint32_t(rom.x(0x14561c + 5 + uint32_t(i))) & 0xffffff;
                    uint32_t r1 = uint32_t(r.y(0x3f + i)) & 0xffffff;
                    const int32_t coefficient = rom.x(0x14561c + uint32_t(i));
                    const int32_t x1 = limitWord(mpy(y1, coefficient));
                    int32_t x0 = ramR(r1);
                    int64_t b = fromWord(r.x(0x3f + i));
                    size_t r7 = 0, r5 = 0;
                    for(size_t n = 0; n < 16; ++n)
                    {
                        int64_t a = fromWord(x0);
                        ctx.ramWrite(r1, limitWord(b)); r1 = advance(r1, 1, m);
                        const int32_t y0 = limitWord(b);
                        a = mac(a, -int64_t(x1), y0);
                        b = fromWord(Y[r7++]);
                        x0 = ramR(r1);
                        b = mac(b, x1, x0);
                        Y[r5++] = limitWord(a);
                    }
                    r.y(0x3f + i) = int32_t(r1);
                    r.x(0x3f + i) = limitWord(b);
                }
            }
            if(snapshot) snapshot(2, X, Y);   // P:$145442
            // four fixed combs with damping: Y:$20+16j
            const uint32_t row = uint32_t(r.y(0x13)) & 0xffffff;
            {
                constexpr uint32_t modulus[4] = {0xa76, 0x99e, 0x722, 0x664};
                for(int j = 0; j < 4; ++j)
                {
                    const uint32_t m = modulus[j];
                    const int32_t x0 = rom.x(row + uint32_t(j));
                    int64_t a = fromPair(r.y(0x26 + j), uint32_t(r.y(0x2c + j)) & 0xffffff);
                    uint32_t r1 = uint32_t(r.y(0x33 + j)) & 0xffffff;
                    int32_t y0 = ramR(r1); r1 = advance(r1, 1, m);
                    size_t r4 = 0x20 + 16 * size_t(j);
                    for(size_t k = 0; k < 16; ++k)
                    {
                        const int32_t x1 = limitWord(a);
                        Y[r4++] = x1;
                        a = mac(a, y0, x0);
                        a = mac(a, -int64_t(x1), x0);
                        y0 = ramR(r1); r1 = advance(r1, 1, m);
                    }
                    r1 = advance(r1, -1, m);
                    r.y(0x26 + j) = hiWord(a); r.y(0x2c + j) = sext24(loWord(a));
                    r.y(0x33 + j) = int32_t(r1);
                }
            }
            if(snapshot) snapshot(3, X, Y);   // P:$145493
            // two combs with an LFO-modulated read: Y:$60.., Y:$70..
            {
                uint32_t r4 = uint32_t(r.y(0x32)) & 0xffffff;
                const int32_t sine = ctx.sine[(r4 - 0x14a000) & 8191];
                r4 = advance(r4, 0x10, 0x1fff);
                int64_t b = asr(fromWord(sine), 21);
                r.y(0x32) = int32_t(r4);
                const int32_t n1 = hiWord(b);
                b = withHiWord(b, 0);
                b = asr(b, 1);
                const int32_t y1f = int32_t(loWord(b));
                b = wrap56(fromWord(0x7fffff) - fromWord(y1f));
                int32_t x0 = limitWord(b);
                int32_t y1 = y1f;
                const int32_t damping = rom.x(row + 4);
                const int32_t x1d = damping;
                b = mpy(x1d, x0);
                int64_t a = mpy(y1, x1d);
                x0 = limitWord(b); y1 = limitWord(a);
                int32_t xs[2] = {x1d, x0};
                size_t r3 = 0;
                for(int j = 4; j < 6; ++j)
                {
                    const uint32_t m = j == 4 ? 0x7ff : 0x3ff;
                    uint32_t r1 = advance(uint32_t(r.y(0x33 + j)) & 0xffffff, n1, m);
                    int64_t acc = fromPair(r.y(0x26 + j), uint32_t(r.y(0x2c + j)) & 0xffffff);
                    size_t o = j == 4 ? 0x60 : 0x70;
                    int32_t s = ramR(r1); r1 = advance(r1, 1, m);
                    for(size_t k = 0; k < 16; ++k)
                    {
                        Y[o] = limitWord(acc);
                        acc = mac(acc, s, x0);
                        s = ramR(r1); r1 = advance(r1, 1, m);
                        acc = mac(acc, y1, s);
                        x0 = xs[r3]; r3 = (r3 + 1) & 1;
                        const int32_t y0 = Y[o]; ++o;
                        acc = mac(acc, -int64_t(y0), x0);
                        x0 = xs[r3]; r3 = (r3 + 1) & 1;
                    }
                    s = ramR(r1); r1 = advance(r1, -1, m);
                    r1 = advance(r1, -n1, m);
                    r.y(0x26 + j) = hiWord(acc); r.y(0x2c + j) = sext24(loWord(acc));
                    r.y(0x33 + j) = int32_t(r1);
                    (void) s;
                }
                X[0] = xs[0]; X[1] = xs[1];
            }
            if(snapshot) snapshot(4, X, Y);   // P:$1454d8
            // the matrix: X:$0..$1f from the comb outputs and the decay row
            const uint32_t decay = uint32_t(r.y(0x12)) & 0xffffff;
            auto d = [&](const uint32_t i) { return rom.x(decay + i); };
            {
                const int32_t ring[5] = {d(2), d(5), d(3), d(1), d(0)};
                size_t rp = 0;
                auto next = [&]() { const int32_t v = ring[rp]; rp = (rp + 1) % 5; return v; };
                size_t r2 = 0, r0 = 0x40, r6 = 0x70, r4 = 0x50, r7 = 0x30, r5 = 0x20;
                int32_t y1 = Y[r0++];
                int32_t x0 = next();
                int64_t a = mpy(x0, y1); x0 = next(); y1 = Y[r6++];
                int64_t b = 0;
                int32_t x1 = 0;
                for(size_t k = 0; k < 16; ++k)
                {
                    a = mac(a, -int64_t(x0), y1); x0 = next(); y1 = Y[r4++];
                    a = mac(a, -int64_t(x0), y1); x0 = next(); y1 = Y[r7++];
                    b = a; x1 = next();
                    a = mac(a, x0, y1); y1 = Y[r5++];
                    a = asl(a, 1); x0 = next();
                    const int64_t aStore = a;
                    b = mac(b, y1, x1); y1 = Y[r0++];
                    b = asl(b, 1);
                    X[r2++] = limitWord(aStore);
                    a = mpy(x0, y1); x0 = next(); y1 = Y[r6++];
                    X[r2++] = limitWord(b);
                }
            }
            for(size_t i = 0; i < 5; ++i) X[0x20 + i] = (i == 0 ? d(2) : i == 1 ? d(5) : i == 2 ? d(3) : i == 3 ? d(1) : d(0));
            if(snapshot) snapshot(5, X, Y);   // P:$145506
            // the sum and difference pairs: X:$20..$7f
            {
                auto pairs = [&](const size_t outA, const size_t outB, const size_t inA, const size_t inB, const int32_t x0, const int32_t x1, const bool negate)
                {
                    size_t r1 = outA, r2 = outB, r4 = inA, r5 = inB;
                    int32_t y0 = Y[r4++], y1 = Y[r5++];
                    int64_t a = mpy(negate ? -int64_t(y0) : int64_t(y0), x0), b = a;
                    for(size_t k = 0; k < 16; ++k)
                    {
                        const int64_t aOld = a, bOld = b;
                        a = mac(a, y1, x1); y0 = Y[r4++];
                        b = mac(b, -int64_t(y1), x1); y1 = Y[r5++];
                        (void) aOld; (void) bOld;
                        X[r1++] = limitWord(a);
                        X[r2++] = limitWord(b);
                        a = mpy(negate ? -int64_t(y0) : int64_t(y0), x0);
                        b = a;
                    }
                };
                (void) pairs;
                // written out like the routine: the stores read the accumulators before the next products overwrite them
                auto run = [&](const size_t outA, const size_t outB, const size_t inA, const size_t inB, const int32_t x0, const int32_t x1, const bool negate)
                {
                    size_t r1 = outA, r2 = outB, r4 = inA, r5 = inB;
                    int32_t y0 = Y[r4++], y1 = Y[r5++];
                    const int64_t sign = negate ? -1 : 1;
                    int64_t a = mpy(sign * y0, x0), b = mpy(sign * y0, x0);
                    for(size_t k = 0; k < 16; ++k)
                    {
                        a = mac(a, y1, x1); y0 = Y[r4++];
                        b = mac(b, -int64_t(y1), x1); y1 = Y[r5++];
                        X[r1++] = limitWord(a); a = mpy(sign * y0, x0);
                        X[r2++] = limitWord(b); b = mpy(sign * y0, x0);
                    }
                };
                run(0x30, 0x40, 0x20, 0x50, d(0), d(3), false);
                run(0x20, 0x50, 0x60, 0x70, d(4), d(5), true);
                run(0x60, 0x70, 0x30, 0x40, d(1), d(2), false);
            }
            if(snapshot) snapshot(6, X, Y);   // P:$145547
            // the combs take the mixed block plus a sixth of the diffused input
            {
                constexpr int32_t sixth = 0x155556;
                size_t r0 = 0x20, r4 = 0;
                for(int j = 0; j < 6; ++j)
                {
                    const uint32_t m = uint32_t(rom.x(0x145626 + uint32_t(j))) & 0xffffff;
                    uint32_t r3 = uint32_t(r.y(0x39 + j)) & 0xffffff;
                    for(size_t n = 0; n < 16; ++n)
                    {
                        const int64_t v = mac(fromWord(X[r0 + 16 * size_t(j) + n]), Y[r4 + n], sixth);
                        ctx.ramWrite(r3, limitWord(v)); r3 = advance(r3, 1, m);
                    }
                    r.y(0x39 + j) = int32_t(r3);
                }
            }
            if(snapshot) snapshot(7, X, Y);   // P:$145562
            // the envelope follower and the gate: Y:$0..$f becomes the gate gain per sample
            {
                int64_t a = fromWord(r.y(0x1e));
                int64_t b = 0;
                size_t r4 = 0;
                for(size_t k = 0; k < 16; ++k)
                {
                    const int32_t x1 = limitWord(a);
                    a = fromWord(Y[r4++]);
                    a = abs56(a);
                    const int32_t x0 = limitWord(a);
                    a = mpy(x1, 0x7fef9e);
                    a = mac(a, x0, 0x1062);
                    const int64_t aa = a < 0 ? -a : a, bb = b < 0 ? -b : b;
                    if(aa >= bb) b = a;
                }
                r.y(0x1e) = limitWord(a);
                const int64_t previous = fromWord(r.y(0x1f));
                r.y(0x1f) = limitWord(b);
                b = wrap56(b - previous);
                // hold counter and gain
                const int32_t threshold = r.y(0x25);
                int64_t c = fromWord(r.y(0x20));
                bool open = true;
                if(c < fromWord(threshold)) { c = wrap56(c + fromWord(1)); r.y(0x20) = limitWord(c); }
                else r.y(0x20) = 0x7ffff0;
                if(threshold == 0x7fffff) open = true;
                else if(b >= fromWord(0xa8)) { r.y(0x20) = 0; open = true; }
                else open = !(fromWord(r.y(0x20)) >= fromWord(threshold));
                size_t o = 0;
                if(open)
                {
                    int64_t g = fromWord(r.y(0x21));
                    for(size_t k = 0; k < 16; ++k) { Y[o++] = limitWord(g); g = wrap56(g + fromWord(0x147ae)); }
                    r.y(0x21) = limitWord(g);
                }
                else
                {
                    int32_t x1 = r.y(0x21);
                    int64_t g = fromWord(x1);
                    // mpy x1,x0,a with a,x1: the product uses the x1 of the step before, so the decay runs on the output two steps back
                    for(size_t k = 0; k < 16; ++k) { const int32_t old = limitWord(g); Y[o++] = old; g = mpy(x1, 0x7eb852); x1 = old; }
                    r.y(0x21) = limitWord(g);
                }
            }
            if(snapshot) snapshot(8, X, Y);   // P:$1455a8
            // the gate gain on the mix
            for(size_t k = 0; k < 16; ++k)
            {
                X[2 * k] = limitWord(mpy(Y[k], X[2 * k]));
                X[2 * k + 1] = limitWord(mpy(Y[k], X[2 * k + 1]));
            }
            if(snapshot) snapshot(9, X, Y);   // P:$1455b4
            // the one-pole high pass: X:$20..$3f (left, right interleaved); each channel: a <- a - (1-c) x[n-1] - c a + (1-c) x[n], out = a before the step
            {
                const int32_t x1 = rom.x(0x144ac7 + uint32_t(r.y(8) >> 16));
                int64_t t = wrap56(fromWord(x1) + fromWord(sext24(0x800000)));
                const int32_t y0c = limitWord(t);
                const int32_t y1 = limitWord(mpy(-int64_t(0x400000), y0c));
                int64_t a = fromPair(r.y(0x18), uint32_t(r.y(0x19)) & 0xffffff);
                int64_t b = fromPair(r.y(0x1a), uint32_t(r.y(0x1b)) & 0xffffff);
                int32_t x0 = r.y(0x1c), y0 = 0;
                size_t r0 = 0, r1 = 1, r2 = 0x20;
                // sample 0 of the left channel, with the previous block's last input
                y0 = limitWord(a); X[r2++] = y0; a = mac(a, -int64_t(x0), y1);
                a = mac(a, -int64_t(x1), y0); x0 = X[r0];
                a = mac(a, x0, y1);
                x0 = r.y(0x1d);
                r.y(0x1c) = X[0x1e]; r.y(0x1d) = X[0x1f];
                // sample 0 of the right channel
                y0 = limitWord(b); X[r2++] = y0; b = mac(b, -int64_t(x0), y1);
                b = mac(b, -int64_t(x1), y0); x0 = X[r1];
                b = mac(b, x0, y1); x0 = X[r0]; r0 += 2;
                for(size_t k = 0; k < 15; ++k)
                {
                    y0 = limitWord(a); X[r2++] = y0; a = mac(a, -int64_t(x0), y1);
                    a = mac(a, -int64_t(x1), y0); x0 = X[r0];
                    a = mac(a, x0, y1); x0 = X[r1]; r1 += 2;
                    y0 = limitWord(b); X[r2++] = y0; b = mac(b, -int64_t(x0), y1);
                    b = mac(b, -int64_t(x1), y0); x0 = X[r1];
                    b = mac(b, x0, y1); x0 = X[r0]; r0 += 2;
                }
                r.y(0x18) = hiWord(a); r.y(0x19) = sext24(loWord(a)); r.y(0x1a) = hiWord(b); r.y(0x1b) = sext24(loWord(b));
            }
            if(snapshot) snapshot(10, X, Y);   // P:$1455e3
            // the one-pole low pass: X:$0..$1f
            {
                const int32_t y0 = rom.x(0x144ac7 + uint32_t(r.y(9) >> 16));
                int64_t a = fromPair(r.y(0x14), uint32_t(r.y(0x15)) & 0xffffff);
                int64_t b = fromPair(r.y(0x16), uint32_t(r.y(0x17)) & 0xffffff);
                size_t r1 = 0x20, r0 = 0;
                int32_t x1 = X[r1++];
                for(size_t k = 0; k < 16; ++k)
                {
                    int32_t y1 = limitWord(a);
                    X[r0++] = y1;
                    a = mac(a, x1, y0);
                    a = mac(a, -int64_t(y1), y0); x1 = X[r1++];
                    y1 = limitWord(b);
                    X[r0++] = y1;
                    b = mac(b, x1, y0);
                    b = mac(b, -int64_t(y1), y0); x1 = X[r1++];
                }
                r.y(0x14) = hiWord(a); r.y(0x15) = sext24(loWord(a)); r.y(0x16) = hiWord(b); r.y(0x17) = sext24(loWord(b));
            }
            if(snapshot) snapshot(11, X, Y);   // P:$145600
            // dry / wet
            {
                const int32_t mix = r.y(7);
                int64_t a = wrap56(fromWord(0x7fffff) - fromWord(mix));
                const int32_t v = r.y(0xb);
                int64_t b = mpy(v, v);
                const int32_t x1 = limitWord(a), x0 = limitWord(b);
                const int32_t dry = limitWord(mpy(x1, x0));
                for(size_t k = 0; k < 16; ++k)
                {
                    int64_t l = mpy(mix, X[2 * k]);
                    l = mac(l, dry, in[2 * k]);
                    l = asl(l, 2);
                    int64_t rr = mpy(mix, X[2 * k + 1]);
                    rr = mac(rr, dry, in[2 * k + 1]);
                    rr = asl(rr, 2);
                    out[2 * k] = limitWord(l);
                    out[2 * k + 1] = limitWord(rr);
                }
            }
        }
    };
}
