#pragma once
// FX-CHORUS (descriptor 15, engine id 81; P:$147661 init, $14767a trigger = rts, $14767b..$1477dd render): a three-voice stereo chorus. Two 2048-word delay lines in the
// processor RAM (ring pointer Y(+0x10)), six LFO phases (the oscillator's two phases and the width-rotated pair, each plus two copies rotated by 120 and 240 degrees),
// 96 modulated delay positions read with a linear interpolation, the voices averaged (x fade/3), a one-pole low pass (coefficient from the delay-curve ROM block by LP),
// feedback into the lines and a dry/wet mix.
// Recovered from the Monomachine OS 1.32B routine in the DSP56300 interpreter; independent code (docs/MACHINES.md (Monomachine FX machines and the bus model (review record))). Knobs DEL DEP SPD MIX FB WID LP INP =
// Y(+4..+0xb). The shared pieces are in fnaMmFxLfo.h. As in FX-FLANGER the depth smoother's coefficients are both negative (the depth settles at minus DEP).
#include "fnaMmFx.h"
#include "fnaMmFxLfo.h"
#include "fnaMmFxRom.h"

namespace fna::mm
{
    struct FxChorus
    {
        static constexpr uint32_t ringBase = 0x114000, ringSlot = 0x4000;
        using Snapshot = void (*)(int stage, const std::array<int32_t, 0x100>& x, const std::array<int32_t, 0x100>& y);
        static inline Snapshot snapshot = nullptr;
        static inline const std::array<int32_t, 0x100>* debugX0 = nullptr;
        static inline const std::array<int32_t, 0x100>* debugY0 = nullptr;

        static void init(Record& r, const int slot = 0)
        {
            r.y(0x10) = wrap24(int64_t(ringBase) + int64_t(ringSlot) * slot);
            r.x(0x11) = sext24(0x800000);
            r.x(0x12) = 0;
            r.x(0x1d) = limitWord(mpy(r.y(4), sext24(0xfffc20)));
            r.y(0x1b) = 0x14a000;
            r.y(0x21) = 0; r.y(0x20) = 0; r.y(0x1d) = 0; r.x(0x22) = 0; r.y(0x22) = 0;
        }
        static void trigger(Record&) {}
        static bool junkWord(const bool, const int) { return false; }

        static void render(Record& r, const FxContext& ctx, const int32_t* in, int32_t* out)
        {
            const FxRomReader& rom = ctx.rom != nullptr ? *ctx.rom : FxRomReader::original();
            fxlfo::Scratch X{}, Y{};
            if(debugX0 != nullptr) { X = *debugX0; Y = *debugY0; }
            r.x(-0x19) = 0;
            // fade-in: the counter Y(+0x21) runs to 0x80 blocks; Y(+0x20) is the gain it switches on
            {
                int64_t a = fromWord(r.y(0x21)), b = fromWord(0x7fffff);
                if(!(a >= fromWord(0x80))) { a = wrap56(a + fromWord(1)); b = 0; }
                r.y(0x21) = limitWord(a);
                r.y(0x20) = limitWord(b);
            }
            fxlfo::scaleInterleaved(r, in, Y);
            fxlfo::oscillator(r, 0x956, X, Y);
            std::array<int32_t, 16> sinRamp{}, cosRamp{};
            fxlfo::widthRamps(r, ctx, 0x80, X, Y, sinRamp, cosRamp);
            // rotate the two phases by the width angle: A = cos X + sin Y into X:$50.., B = cos Y - sin X into Y:$50..
            for(size_t k = 0; k < 16; ++k)
            {
                const int32_t lx = X[0x20 + k], ly = Y[0x20 + k];
                int64_t a = mpy(cosRamp[k], lx);
                a = mac(a, sinRamp[k], ly);
                int64_t b = mpy(ly, cosRamp[k]);
                b = mac(b, -int64_t(lx), sinRamp[k]);
                X[0x50 + k] = limitWord(a);
                Y[0x50 + k] = limitWord(b);
            }
            // the copies rotated by 120 degrees (X:$30, X:$60) and 240 degrees (X:$40, X:$70)
            for(int pass = 0; pass < 2; ++pass)
            {
                const int32_t y0 = sext24(0xc00000), y1 = pass == 0 ? 0x6ed9ec : sext24(0x912614);
                for(size_t k = 0; k < 16; ++k)
                {
                    int64_t a = mpy(y0, X[0x20 + k]);
                    a = mac(a, y1, Y[0x20 + k]);
                    int64_t b = mpy(y0, X[0x50 + k]);
                    b = mac(b, y1, Y[0x50 + k]);
                    X[0x30 + 16 * size_t(pass) + k] = limitWord(a);
                    X[0x60 + 16 * size_t(pass) + k] = limitWord(b);
                }
            }
            if(snapshot) snapshot(1, X, Y);   // P:$147702
            fxlfo::delayAndDepth(r, wrap56(mpy(r.y(4), sext24(0xfffc20)) + fromWord(sext24(0xfffff0))), 16, 8, 0x80, X, Y);
            if(snapshot) snapshot(2, X, Y);   // P:$14772e
            fxlfo::positions(r, 96, 8, 0x80, X, Y);
            if(snapshot) snapshot(3, X, Y);   // P:$14774b
            // the 96 interpolated reads: X:$80+n
            const uint32_t m = 0x7ff;
            const uint32_t pointer = uint32_t(r.y(0x10)) & 0xffffff;
            const uint32_t lineA = pointer, lineB = (pointer + 0x800) & 0xffffff;
            {
                size_t r2 = 0x20, r3 = 0x80;
                uint32_t r0 = lineA;
                for(int pass = 0; pass < 2; ++pass)
                {
                    int32_t n0 = X[r2];
                    uint32_t r4 = advance(r0, n0, m);
                    for(size_t i = 0; i < 48; ++i)
                    {
                        const int32_t y1 = Y[r2++];
                        const int32_t x0 = ctx.ramRead(r4); r4 = advance(r4, 1, m);
                        const int32_t x1 = ctx.ramRead(r4); r4 = advance(r4, 1, m);
                        int64_t a = mpysu(x1, y1);
                        a = macsu(a, -int64_t(x0), y1);
                        a = asr(a, 1);
                        n0 = X[r2];
                        a = wrap56(a + fromWord(x0));
                        r4 = advance(r0, n0, m);
                        X[r3++] = limitWord(a);
                    }
                    r0 = lineB;
                }
            }
            if(snapshot) snapshot(4, X, Y);   // P:$14776a
            // the three voices of each channel summed (x fade / 3) into Y:$40..
            {
                const int32_t y1 = limitWord(mpy(r.y(0x20), 0x2aaaab));
                for(size_t k = 0; k < 16; ++k)
                {
                    int64_t a = mpy(y1, X[0x80 + k]);
                    a = mac(a, y1, X[0x90 + k]);
                    a = mac(a, y1, X[0xa0 + k]);
                    int64_t b = mpy(y1, X[0xb0 + k]);
                    b = mac(b, y1, X[0xc0 + k]);
                    b = mac(b, y1, X[0xd0 + k]);
                    Y[0x40 + 2 * k] = limitWord(a);
                    Y[0x41 + 2 * k] = limitWord(b);
                }
            }
            if(snapshot) snapshot(5, X, Y);   // P:$147785
            // the one-pole low pass over the wet block into Y:$60.. (each output slot holds the previous output)
            {
                const int32_t c = rom.x(0x144ac7 + uint32_t(r.y(0xa) >> 16));
                int64_t a = fromWord(r.y(0x1e)), b = fromWord(r.y(0x1f));
                int32_t y1 = Y[0x40];
                size_t r5 = 0x41, r4 = 0x60;
                for(size_t k = 0; k < 16; ++k)
                {
                    int32_t x1 = limitWord(a); Y[r4++] = x1; a = mac(a, c, y1);
                    a = mac(a, -int64_t(x1), c); y1 = Y[r5++];
                    x1 = limitWord(b); Y[r4++] = x1; b = mac(b, c, y1);
                    b = mac(b, -int64_t(x1), c); y1 = Y[r5++];
                }
                r.y(0x1e) = limitWord(a); r.y(0x1f) = limitWord(b);
            }
            if(snapshot) snapshot(6, X, Y);   // P:$14779e
            // the lines take the dry block and the filtered wet block back (feedback)
            {
                int64_t a = wrap56(-fromWord(r.y(8)));
                a = wrap56(a - fromWord(0xfd71));
                int64_t b = wrap56(fromWord(0x7fffff) - a);
                b = asr(b, 1);
                const int32_t x1 = limitWord(a), x0 = limitWord(b);
                uint32_t r0 = lineA, r1 = lineB;
                for(int pass = 0; pass < 2; ++pass)
                {
                    size_t r4 = size_t(pass), r5 = 0x60 + size_t(pass);
                    for(size_t k = 0; k < 16; ++k)
                    {
                        int64_t s = mpy(Y[r4], x0);
                        s = mac(s, x1, Y[r5]);
                        r4 += 2; r5 += 2;
                        if(pass == 0) { ctx.ramWrite(r0, limitWord(s)); r0 = advance(r0, 1, m); }
                        else { ctx.ramWrite(r1, limitWord(s)); r1 = advance(r1, 1, m); }
                    }
                    if(pass == 0) r.y(0x10) = sext24(r0);
                }
            }
            // dry / wet
            {
                const int32_t mix = r.y(7);
                const int32_t x1 = limitWord(wrap56(fromWord(0x7fffff) - fromWord(mix)));
                for(size_t k = 0; k < 16; ++k)
                {
                    int64_t a = mpy(x1, Y[2 * k]);
                    a = mac(a, Y[0x40 + 2 * k], mix);
                    int64_t b = mpy(x1, Y[2 * k + 1]);
                    b = mac(b, Y[0x41 + 2 * k], mix);
                    out[2 * k] = limitWord(a);
                    out[2 * k + 1] = limitWord(b);
                }
            }
        }
    };
}
