#pragma once
// The pieces FX-FLANGER and FX-CHORUS share (docs/MACHINES.md (Monomachine FX machines and the bus model (review record))): the input scaling into the scratch, the coupled-form quadrature oscillator, and the width angle
// that rotates the oscillator's two phases (sine and cosine of a smoothed WID, ramped over the block). They work on the routine's scratch memory (X and Y, 0x100 words
// each) at the addresses the routines use; FX-PHASER has its own variant (other state words and a planar block).
#include "fnaMmFx.h"

namespace fna::mm::fxlfo
{
    using Scratch = std::array<int32_t, 0x100>;

    // The input block scaled by 4 v^2 (v = INP, Y(+0xb)) into Y:$0..$1f, left and right interleaved.
    inline void scaleInterleaved(const Record& r, const int32_t* in, Scratch& Y)
    {
        const int32_t v = r.y(0xb);
        const int32_t g = limitWord(mpy(v, v));
        for(size_t i = 0; i < 32; ++i) Y[i] = limitWord(asl(mpy(in[i], g), 2));
    }

    // The oscillator, 16 steps: c = limit(2 x `step` x SPD^2); X:$20+k = b and Y:$20+k = a before step k; state X(+0x11), X(+0x12). The interpreter does not
    // saturate the accumulators in the saturation mode the routine sets around the loop (see FxPhaser).
    inline void oscillator(Record& r, const int32_t step, Scratch& X, Scratch& Y)
    {
        const int32_t v = r.y(6);
        const int32_t c = limitWord(mpy(limitWord(mpy(v, v)), step));
        int64_t a = fromWord(r.x(0x11)), b = fromWord(r.x(0x12));
        int32_t x1 = limitWord(a);
        for(size_t k = 0; k < 16; ++k)
        {
            const int32_t bOld = limitWord(b), aOld = limitWord(a);
            X[0x20 + k] = bOld;
            const int64_t nb = mac(b, -int64_t(x1), c);
            const int64_t na = mac(a, bOld, c);
            Y[0x20 + k] = aOld;
            x1 = aOld;
            a = na; b = nb;
        }
        r.x(0x11) = limitWord(a);
        r.x(0x12) = limitWord(b);
    }

    // The width angle: WID (Y(+9)) smoothed in Y(+0x24) picks an angle in a quarter of the sine table; the sine and the cosine, ramped over 16 steps from the previous
    // pair (Y(+0x26), Y(+0x25)), go to Y:`ramp`+k (sine) and X:`ramp`+k (cosine).
    inline void widthRamps(Record& r, const FxContext& ctx, const size_t ramp, Scratch& X, Scratch& Y, std::array<int32_t, 16>& sinRamp, std::array<int32_t, 16>& cosRamp)
    {
        int64_t a = fromWord(r.y(0x24));
        const int32_t y0 = r.y(9), y1 = limitWord(a);
        a = mac(a, y0, 0x28f5c);
        a = mac(a, y1, sext24(0xfd70a4));
        r.y(0x24) = limitWord(a);
        const uint32_t index = u24(limitWord(mpy(limitWord(a), 0x800)));
        const int32_t sine = ctx.sine[index & 8191], cosine = ctx.sine[(index + 0x800) & 8191];
        const int32_t oldCosine = r.y(0x25), oldSine = r.y(0x26);
        r.y(0x25) = cosine; r.y(0x26) = sine;
        const int32_t dSine = limitWord(wrap56(fromWord(sine) - fromWord(oldSine)));
        const int32_t dCosine = limitWord(wrap56(fromWord(cosine) - fromWord(oldCosine)));
        int64_t sa = fromWord(oldSine), sb = fromWord(oldCosine);
        for(size_t k = 0; k < 16; ++k)
        {
            sinRamp[k] = limitWord(sa); cosRamp[k] = limitWord(sb);
            Y[ramp + k] = sinRamp[k]; X[ramp + k] = cosRamp[k];
            sa = mac(sa, dSine, 0x080000);
            sb = mac(sb, 0x080000, dCosine);
        }
    }

    // The smoothed delay pair and the modulation depth (shared by both): the old pair is saved at X/Y:$ff, the new one is the smoother of the target `target` (a
    // 56-bit value) in X/Y(+0x1d); the depth is smoothed with Y(+5) in X/Y(+0x22) (both coefficients negative: it settles at minus DEP), multiplied by the time shifted
    // left by `timeShift` after adding `timeOffset` (in samples), and ramped over 16 steps (state Y(+0x23)) into X:`depthRamp`+k.
    inline void delayAndDepth(Record& r, const int64_t target, const int timeOffset, const int timeShift, const size_t depthRamp, Scratch& X, Scratch& Y)
    {
        int64_t b = fromPair(r.x(0x1d), uint32_t(r.y(0x1d)) & 0xffffff);
        const Pair old = limitPairWords(b);
        X[0xff] = old.high; Y[0xff] = sext24(old.low);
        const int32_t x0 = limitWord(target), x1 = limitWord(b);
        b = mac(b, x0, 0x28f5c);
        b = mac(b, x1, sext24(0xfd70a4));
        r.x(0x1d) = hiWord(b); r.y(0x1d) = sext24(loWord(b));
        int64_t d = fromPair(r.x(0x22), uint32_t(r.y(0x22)) & 0xffffff);
        const int32_t dx0 = r.y(5), dx1 = limitWord(d);
        d = mac(d, dx0, sext24(0xfd70a4));
        d = mac(d, dx1, sext24(0xfd70a4));
        r.x(0x22) = hiWord(d); r.y(0x22) = sext24(loWord(d));
        b = wrap56(b + fromWord(timeOffset));
        b = asl(b, timeShift);
        const int32_t ax1 = limitWord(d), ax0 = limitWord(b);
        const int64_t p = mpy(ax1, ax0);
        const int32_t previous = r.y(0x23);
        r.y(0x23) = limitWord(p);
        const int32_t delta = limitWord(wrap56(p - fromWord(previous)));
        int64_t ramp = fromWord(previous);
        for(size_t k = 0; k < 16; ++k) { X[depthRamp + k] = limitWord(ramp); ramp = mac(ramp, 0x80000, delta); }
    }

    // The positions of `count` samples (a multiple of 16): X:$20+n (integer part) and Y:$20+n (fraction) of the 48-bit pair
    // old + n x step + (X:$20+n x depth ramp) >> `shift`, where step = ((new - old) + 16) / 16 and old/new are the delay pairs before and after the smoothing. The
    // inputs are the 16 modulation values per phase in X:$20.. (consumed), the depth ramp at X:`depthRamp`+k.
    inline void positions(const Record& r, const size_t count, const int shift, const size_t depthRamp, Scratch& X, Scratch& Y)
    {
        int64_t b = fromPair(r.x(0x1d), uint32_t(r.y(0x1d)) & 0xffffff);
        const int64_t old = fromPair(X[0xff], uint32_t(Y[0xff]) & 0xffffff);
        b = wrap56(b - old);
        b = wrap56(b + fromWord(0x10));
        b = asr(b, 4);
        const int64_t step = fromPair(hiWord(b), loWord(b));
        size_t r1 = 0x21, r2 = 0x1f;
        int64_t a = fromPair(X[0x1f], uint32_t(Y[0x1f]) & 0xffffff);
        int32_t x1 = X[0x20];
        int32_t x0 = X[depthRamp];
        size_t depthIndex = 1;
        for(size_t outer = 0; outer < count / 16; ++outer)
        {
            int64_t pos = fromPair(X[0xff], uint32_t(Y[0xff]) & 0xffffff);
            for(size_t k = 0; k < 16; ++k)
            {
                const Pair st = limitPairWords(a);
                X[r2] = st.high; Y[r2] = sext24(st.low); ++r2;
                a = mpy(x1, x0);
                a = asr(a, shift);
                a = wrap56(a + pos);
                x1 = X[r1++];
                pos = wrap56(pos + step);
                x0 = X[depthRamp + (depthIndex & 15)];
                ++depthIndex;
            }
        }
        const Pair st = limitPairWords(a);
        X[r2] = st.high; Y[r2] = sext24(st.low);
    }
}
