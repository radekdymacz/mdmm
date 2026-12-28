#pragma once
// FX-DYNAMIX (descriptor 16, engine id 82; P:$1477de init, $1477e5 trigger = rts, $1477e6..$14789d render): a compressor with a smoothed energy detector.
// Recovered from the Monomachine OS 1.32B routine in the DSP56300 interpreter; independent code (docs/MACHINES.md (Monomachine FX machines and the bus model (review record))). Knobs ATK REL THRS MIX RAT GAIN RMS INP =
// Y(+4..+0xb).
//
// Render, per 16-frame block:
//   1. the input scaled by 4 v^2 (v = INP, as FX-THRU) into a scratch block s;
//   2. per frame the larger of the two squares, p[k] = limit(max(2 L^2, 2 R^2));
//   3. the detector: a one-pole smoother over the 16 values, coefficient X:$1446c6[RMS >> 16], state the 48-bit pair X/Y(+0x15) (u += c (p - u));
//   4. per frame a gain target from the normalised energy: clb / normf, a mantissa curve X:$1444c6, the threshold and ratio arithmetic, an exponent split of the
//      result, a table X:$1407ff - n (the pitch table) shifted right by the exponent;
//   5. the gain is smoothed towards the target with the attack coefficient X:$1446c6[ATK >> 16] when the target does not rise above the last one, else with the
//      release coefficient X:$144746[REL >> 16]; the state is Y(+0x11) (the smoothed gain) and X(+0x11) (the last target);
//   6. the scaled input times the smoothed gain, then dry x (1 - MIX) + compressed x wet, wet = limit(MIX x (GAIN^2 x $7f8000 + $8000)) with the product shifted left 8.
#include "fnaMmFx.h"
#include "fnaMmFxRom.h"

namespace fna::mm
{
    struct FxDynamix
    {
        static void init(Record& r, int = 0)
        {
            r.y(0x10) = 0x20c5;
            r.y(0x11) = 0; r.y(0x12) = 0; r.y(0x13) = 0;
        }
        static void trigger(Record&) {}
        static void render(Record& r, const FxContext& ctx, const int32_t* in, int32_t* out)
        {
            const FxRomReader& rom = ctx.rom != nullptr ? *ctx.rom : FxRomReader::original();
            r.x(-0x19) = 0;
            // 1. scaled input
            std::array<int32_t, 32> s{};
            {
                const int32_t v = r.y(0xb);
                const int32_t g = limitWord(mpy(v, v));
                for(size_t i = 0; i < 32; ++i) s[i] = limitWord(asl(mpy(in[i], g), 2));
            }
            // 2. the larger square per frame
            std::array<int32_t, 17> p{};
            for(size_t k = 0; k < 16; ++k)
            {
                const int64_t a = mpy(s[2 * k], s[2 * k]), b = mpy(s[2 * k + 1], s[2 * k + 1]);
                p[k] = limitWord((a >= b) ? a : b);
            }
            // 3. detector: u += c (p - u), 48-bit state
            std::array<int64_t, 16> energy{};
            {
                const int32_t index = int32_t(u24(limitWord(mpy(r.y(0xa), 0x80))));
                const int32_t c = rom.x(0x1446c6 + uint32_t(index));
                int64_t a = fromPair(r.x(0x15), uint32_t(r.y(0x15)) & 0xffffff);
                int32_t x0 = p[0];
                for(size_t k = 0; k < 16; ++k)
                {
                    const int32_t old = limitWord(a);
                    a = mac(a, c, x0);
                    x0 = old;
                    a = mac(a, -int64_t(c), x0);
                    x0 = p[k + 1];
                    const Pair stored = limitPairWords(a);
                    energy[k] = fromPair(stored.high, stored.low);
                }
                r.x(0x15) = limitWord(a);
                r.y(0x15) = sext24(loWord(a));
            }
            // 4. gain target per frame
            std::array<int32_t, 16> target{};
            for(size_t k = 0; k < 16; ++k)
            {
                int64_t a = energy[k];
                a = withHiWord(a, hiBits(a) | 1u);
                int64_t b = fromWord(clb(a));                   // clb a,b: b1 = the count
                a = normf(hiWord(b), a);
                const int32_t mantissa = hiWord(a);
                a = mpy(mantissa, 0x200);
                const uint32_t index = u24(hiWord(a));         // move a1,r1
                b = wrap56(-b);
                b = withA0(b, uint32_t(rom.x(0x1444c6 + index)));
                b = asl(b, 0x11);
                int64_t t = mpy(r.y(6), sext24(0xd00000));
                t = wrap56(t + fromWord(0x320000));
                const int32_t y0 = limitWord(b);
                b = wrap56(b - t);
                const int32_t y1 = limitWord(t);
                int64_t u = fromWord(0x400000);
                u = mac(u, r.y(8), sext24(0xc04000));
                u = asl(u, 1);
                const int32_t x0 = limitWord(b), x1 = limitWord(u);
                u = mpy(x1, x0);
                u = wrap56(u + fromWord(y1));
                u = wrap56(u - fromWord(y0));
                if(u < 0) u = 0;
                u = asr(u, 7);
                u = rnd(u);
                const int64_t shifted = asr(u, 11);
                u = andHigh(u, 0x7ff);
                u = wrap56(-u);
                const uint32_t r2 = u24(hiWord(u));
                const int32_t exponent = hiWord(shifted);
                int64_t m = fromWord(rom.x(0x1407ff + r2));
                m = asr(m, exponent & 0x3f);
                target[k] = limitWord(m);
            }
            // 5. smoothed gain
            std::array<int32_t, 16> gain{};
            {
                const int32_t attack = rom.x(0x1446c6 + u24(limitWord(mpy(r.y(4), 0x80))));
                const int32_t release = rom.x(0x144746 + u24(limitWord(mpy(r.y(5), 0x80))));
                int64_t a = fromWord(r.y(0x11));
                int64_t b = fromWord(r.x(0x11));
                for(size_t k = 0; k < 16; ++k)
                {
                    const int32_t y1 = target[k];
                    const int32_t x0 = (b >= fromWord(y1)) ? attack : release;
                    b = fromWord(y1);
                    const int32_t old = limitWord(a);
                    a = mac(a, x0, y1);
                    a = mac(a, -int64_t(x0), old);
                    gain[k] = limitWord(a);
                }
                r.y(0x11) = limitWord(a);
                r.x(0x11) = limitWord(b);
            }
            // 6. compress and mix
            std::array<int32_t, 32> comp{};
            for(size_t k = 0; k < 16; ++k) { comp[2 * k] = limitWord(mpy(s[2 * k], gain[k])); comp[2 * k + 1] = limitWord(mpy(s[2 * k + 1], gain[k])); }
            {
                int64_t a = fromWord(0x7fffff);
                const int32_t x0 = r.y(7);
                a = wrap56(a - fromWord(x0));
                const int32_t y0 = r.y(9);
                int64_t b = mpy(y0, y0);
                const int32_t x1 = limitWord(a);
                int32_t y1 = limitWord(b);
                b = mpy(y1, 0x7f8000);
                b = wrap56(b + fromWord(0x8000));
                y1 = limitWord(b);
                a = mpy(x0, y1);
                const int32_t wet = limitWord(a);
                for(size_t k = 0; k < 16; ++k)
                {
                    int64_t l = asl(mpy(comp[2 * k], wet), 8);
                    int64_t rr = asl(mpy(comp[2 * k + 1], wet), 8);
                    l = mac(l, x1, s[2 * k]);
                    rr = mac(rr, x1, s[2 * k + 1]);
                    out[2 * k] = limitWord(l);
                    out[2 * k + 1] = limitWord(rr);
                }
            }
        }
    };
}
