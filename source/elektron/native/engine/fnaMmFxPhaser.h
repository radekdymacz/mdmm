#pragma once
// FX-PHASER (descriptor 18, engine id 84; P:$145036 init, $145044 trigger = rts, $145045..$14513f render): a phaser with an LFO that is rotated by a
// width angle, a six-stage all-pass cascade whose coefficient is the modulation, feedback from the last stage and a dry/wet mix.
// Recovered from the Monomachine OS 1.32B routine in the DSP56300 interpreter; independent code (docs/MACHINES.md (Monomachine FX machines and the bus model (review record))). Knobs CNTR DEP SPD MIX FB WID - INP =
// Y(+4..+0xb) (Y(+0xa) unused).
//
// Per 16-frame block:
//   1. the input scaled by 4 v^2 (v = INP) into two planar blocks (left, right);
//   2. a coupled-form quadrature oscillator (c = limit(2 x $9566 x SPD^2); state X(+0x11), X(+0x12)) gives 16 values of each phase. The routine sets the
//      status register's arithmetic saturation mode around this loop; the interpreter does not saturate the accumulators in that mode (it only sets the overflow
//      flag), so neither does this model: the stored state and the outputs are limited to 24 bits as usual (docs/MACHINES.md (Monomachine FX machines and the bus model (review record)));
//   3. WID (smoothed by a one-pole, state Y(+0x1b)) picks an angle in a quarter of the sine table; the sine and cosine (smoothed per block by a 16-step ramp from
//      the previous pair, Y(+0x1c), Y(+0x1d)) rotate the two LFO phases into the modulation of the left and of the right channel;
//   4. CNTR and DEP are smoothed (48-bit states Y/X(+0x18), (+0x19)); the depth is DEP x (1 - |2 (CNTR - 1/2)|) ramped over 16 steps (state Y(+0x1a)); the
//      modulation is rotated LFO x depth + 2 (CNTR - 1/2);
//   5. FB (2 FB - 1, ramped over 16 steps, state Y(+0x13)) is the feedback amount;
//   6. per channel, per sample: u = input + feedback x (last stage output); six all-pass stages with the modulation as the coefficient, out_i = s_i + m (in_i - s_{i+1})
//      with the seven stage states s_0..s_6 of the channel in X(+0x1e..) and X(+0x26..) (the Y halves of the pairs are copies of scratch, not state); the wet
//      sample is 0.7071 (input + last stage output);
//   7. dry x (1 - MIX) + wet x MIX.
#include "fnaMmFx.h"

namespace fna::mm
{
    struct FxPhaser
    {
        static void init(Record& r, int = 0)
        {
            r.x(0x11) = sext24(0x800000);
            r.x(0x12) = 0;
            r.x(0x19) = 0; r.y(0x19) = 0; r.x(0x18) = 0; r.y(0x18) = 0;
            for(int i = 0; i < 16; ++i) { r.x(0x1e + i) = 0; r.y(0x1e + i) = 0; }
        }
        static void trigger(Record&) {}

        // The record words that carry no state: the Y halves of the all-pass state pairs (the routine copies scratch Y:$30..$36 into them).
        static bool junkWord(const bool isY, const int offset)
        {
            return isY && ((offset >= 0x1e && offset <= 0x24) || (offset >= 0x26 && offset <= 0x2c));
        }

        static void render(Record& r, const FxContext& ctx, const int32_t* in, int32_t* out)
        {
            std::array<int32_t, 0x100> X{}, Y{};
            r.x(-0x19) = 0;
            // 1. scaled input: left Y:$0.., right Y:$10..
            {
                const int32_t v = r.y(0xb);
                const int32_t g = limitWord(mpy(v, v));
                for(size_t k = 0; k < 16; ++k) { Y[k] = limitWord(asl(mpy(in[2 * k], g), 2)); Y[0x10 + k] = limitWord(asl(mpy(in[2 * k + 1], g), 2)); }
            }
            // 2. the quadrature oscillator: X:$20+k = b before the step, Y:$20+k = a before the step
            {
                const int32_t v = r.y(6);
                const int32_t sq = limitWord(mpy(v, v));
                const int32_t c = limitWord(mpy(sq, 0x9566));
                int64_t a = fromWord(r.x(0x11)), b = fromWord(r.x(0x12));
                int32_t x1 = limitWord(a);
                for(size_t k = 0; k < 16; ++k)
                {
                    const int32_t bOld = limitWord(b), aOld = limitWord(a);
                    X[0x20 + k] = bOld;
                    int64_t nb = mac(b, -int64_t(x1), c);
                    const int32_t y0 = bOld;
                    int64_t na = mac(a, y0, c);
                    Y[0x20 + k] = aOld;
                    x1 = aOld;
                    a = na; b = nb;
                }
                r.x(0x11) = limitWord(a);
                r.x(0x12) = limitWord(b);
            }
            // 3. the width angle: smoothed WID, sine and cosine, ramped
            std::array<int32_t, 16> sinRamp{}, cosRamp{};
            {
                int64_t a = fromWord(r.y(0x1b));
                const int32_t y0 = r.y(9), y1 = limitWord(a);
                a = mac(a, y0, 0x28f5c);
                a = mac(a, y1, sext24(0xfd70a4));
                r.y(0x1b) = limitWord(a);
                const int32_t angle = limitWord(a);
                const uint32_t index = u24(limitWord(mpy(angle, 0x800)));
                const int32_t sine = ctx.sine[index & 8191], cosine = ctx.sine[(index + 0x800) & 8191];
                const int32_t oldCosine = r.y(0x1c), oldSine = r.y(0x1d);
                r.y(0x1c) = cosine; r.y(0x1d) = sine;
                const int32_t dSine = limitWord(wrap56(fromWord(sine) - fromWord(oldSine)));
                const int32_t dCosine = limitWord(wrap56(fromWord(cosine) - fromWord(oldCosine)));
                int64_t sa = fromWord(oldSine), sb = fromWord(oldCosine);
                for(size_t k = 0; k < 16; ++k)
                {
                    sinRamp[k] = limitWord(sa); cosRamp[k] = limitWord(sb);
                    sa = mac(sa, dSine, 0x080000);
                    sb = mac(sb, 0x080000, dCosine);
                }
            }
            // rotate the LFO phases: A = cos X + sin Y into X:$20.., B = cos X - sin Y into X:$30..
            for(size_t k = 0; k < 16; ++k)
            {
                const int32_t lx = X[0x20 + k], ly = Y[0x20 + k];
                const int64_t cx = mpy(cosRamp[k], lx);
                X[0x20 + k] = limitWord(mac(cx, sinRamp[k], ly));
                X[0x30 + k] = limitWord(wrap56(cx - mpy(sinRamp[k], ly)));
            }
            // 4. centre and depth
            std::array<int32_t, 16> depth{};
            int32_t centre = 0;
            {
                int64_t b = fromPair(r.x(0x18), uint32_t(r.y(0x18)) & 0xffffff);
                int32_t x1 = limitWord(b);
                b = mac(b, r.y(4), 0x28f5c);
                b = mac(b, x1, sext24(0xfd70a4));
                r.x(0x18) = hiWord(b); r.y(0x18) = sext24(loWord(b));
                int64_t a = fromPair(r.x(0x19), uint32_t(r.y(0x19)) & 0xffffff);
                x1 = limitWord(a);
                a = mac(a, r.y(5), 0x28f5c);
                a = mac(a, x1, sext24(0xfd70a4));
                r.x(0x19) = hiWord(a); r.y(0x19) = sext24(loWord(a));
                const int32_t x0 = limitWord(a);
                b = wrap56(b - fromWord(0x400000));
                b = asl(b, 1);
                centre = limitWord(b);
                b = abs56(b);
                b = wrap56(b + fromWord(sext24(0x800000)));
                b = wrap56(-b);
                const int32_t y1 = limitWord(b);
                a = mpy(x0, y1);
                const int32_t previous = r.y(0x1a);
                r.y(0x1a) = limitWord(a);
                const int32_t delta = limitWord(wrap56(a - fromWord(previous)));
                int64_t ramp = fromWord(previous);
                for(size_t k = 0; k < 16; ++k) { depth[k] = limitWord(ramp); ramp = mac(ramp, 0x80000, delta); }
            }
            // modulation: x:$0..$1f = rotated LFO x depth + centre
            for(size_t n = 0; n < 32; ++n) X[n] = limitWord(wrap56(mpy(X[0x20 + n], depth[n & 15]) + fromWord(centre)));
            // 5. feedback ramp Y:$90..
            {
                int64_t a = wrap56(fromWord(r.y(8)) - fromWord(0x400000));
                a = asl(a, 1);
                int64_t b = fromWord(r.y(0x13));
                r.y(0x13) = limitWord(a);
                a = wrap56(a - b);
                const int32_t y0 = limitWord(a);
                a = mpy(y0, 0x80000);
                for(size_t k = 0; k < 16; ++k) { Y[0x90 + k] = limitWord(b); b = wrap56(b + a); }
            }
            // 6. the all-pass cascades: left (state at +0x1e, modulation x:$0.., input Y:$0.., wet x:$60..), right (+0x26, $10.., $10.., $70..)
            for(int pass = 0; pass < 2; ++pass)
            {
                const int stateBase = pass == 0 ? 0x1e : 0x26;
                size_t r0 = pass == 0 ? 0 : 0x10, r5 = r0, r3 = pass == 0 ? 0x60 : 0x70;
                for(int j = 0; j < 7; ++j) { X[0x20 + size_t(j)] = r.x(stateBase + j); Y[0x20 + size_t(j)] = r.y(stateBase + j); }
                int32_t x1 = r.x(stateBase + 6);   // the last pair loaded by the copy: the feedback sample of the previous block
                size_t r1 = 0x21, r2 = 0x20, r4 = 0x90;
                int32_t x0 = X[r0++];
                int32_t y1 = Y[r4++];
                for(size_t k = 0; k < 16; ++k)
                {
                    int64_t b = mpy(y1, x1);
                    int32_t y0 = Y[r5];
                    b = wrap56(b + fromWord(y0));
                    y0 = X[r2++];
                    int64_t a = fromWord(y0);
                    x1 = limitWord(b);
                    const int32_t u = x1;
                    a = mac(a, x1, x0);
                    x1 = X[r2++];
                    a = mac(a, -int64_t(x1), x0);
                    X[r1++] = u;
                    // stages: each is out = s_i + m (in - s_{i+1}); the odd ones sit in a, the even ones in b
                    int64_t cur = a;           // stage 1 output (in a)
                    b = fromWord(x1);          // tfr x1,b : s_1
                    x1 = X[r2++];
                    b = mac(b, -int64_t(x1), x0);
                    y0 = limitWord(cur);
                    b = mac(b, y0, x0);
                    X[r1++] = limitWord(cur);
                    // stage 3 (a)
                    a = fromWord(x1);
                    x1 = X[r2++];
                    a = mac(a, -int64_t(x1), x0);
                    y0 = limitWord(b);
                    a = mac(a, y0, x0);
                    X[r1++] = limitWord(b);
                    // stage 4 (b)
                    b = fromWord(x1);
                    x1 = X[r2++];
                    b = mac(b, -int64_t(x1), x0);
                    y0 = limitWord(a);
                    b = mac(b, y0, x0);
                    X[r1++] = limitWord(a);
                    // stage 5 (a)
                    a = fromWord(x1);
                    x1 = X[r2++];
                    a = mac(a, -int64_t(x1), x0);
                    y0 = limitWord(b);
                    a = mac(a, y0, x0);
                    X[r1++] = limitWord(b);
                    // stage 6 (b)
                    b = fromWord(x1);
                    x1 = X[r2];
                    r2 = r2 + 1 - 6;
                    b = mac(b, -int64_t(x1), x0);
                    y0 = limitWord(a);
                    b = mac(b, y0, x0);
                    X[r1++] = limitWord(a);
                    // the wet sample
                    y1 = 0x5a8241;
                    x0 = X[r0++];
                    y0 = Y[r5++];
                    a = mpy(y1, y0);
                    x1 = limitWord(b);
                    a = mac(a, y1, x1);
                    X[r1] = limitWord(b);
                    r1 = r1 + 1 - 6;
                    y1 = Y[r4++];
                    X[r3++] = limitWord(a);
                }
                // the state after the block: X:$30..$36 (the Y halves are scratch copies)
                for(int j = 0; j < 7; ++j) { r.x(stateBase + j) = X[r2 + size_t(j)]; r.y(stateBase + j) = Y[r2 + size_t(j)]; }
            }
            // 7. dry / wet
            {
                const int32_t mix = r.y(7);
                const int32_t x1 = limitWord(wrap56(fromWord(0x7fffff) - fromWord(mix)));
                for(size_t k = 0; k < 16; ++k)
                {
                    int64_t a = mpy(x1, Y[k]);
                    a = mac(a, X[0x60 + k], mix);
                    int64_t b = mpy(x1, Y[0x10 + k]);
                    b = mac(b, X[0x70 + k], mix);
                    out[2 * k] = limitWord(a);
                    out[2 * k + 1] = limitWord(b);
                }
            }
        }
    };
}
