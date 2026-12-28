#pragma once

#include "fnaMmDsp.h"
#include "fnaMmRomSet.h"

#include <array>
#include <cstdint>

namespace fna
{
    // The EQ, the 2x oversampled low-pass and high-pass filters, the distortion and the resampler of the Monomachine track chain
    // (stages S4..S9, P:$56d..$88d of OS 1.32b; docs/MACHINES.md (Monomachine track chain and effects (OS 1.32b)) section 4, docs/MACHINES.md (MM EQ, oversampled filters, distortion and resampler (review record))).
    //
    // The stages hand each other 16-sample blocks through the DSP's scratch memory and keep their state in the track block, so the model
    // keeps both as word arrays at the original addresses (x and y: the low X and Y memory, the track block at B = $500). Each stage is
    // written as the arithmetic of the recovered routine: 24-bit words, 56-bit accumulators held in int64 (fna::mm), the data limiter
    // wherever an accumulator is moved into a word, convergent rounding where the DSP rounds, the 24-step restoring division.
    // Allocation-free; the whole object is plain data.
    //
    // Register discipline (2026-10-31): every stage loads the registers it uses from `g` into locals once, runs on the locals and the
    // raw word arrays, and stores the registers back once; the hot sample loops are static helpers over `__restrict` X / Y pointers.
    // The operation order and the integer semantics are the transliteration's (`engine/fnaMmFilterTestReference.h` keeps the register-file
    // version as the test oracle; `fnaMmFilterTest` requires whole-object equality over random memory, random controls and sequences).
    // The address modifiers are the constants the routines set (`m4` = 3 for the EQ ring, the `n` steps), written to `g` as the
    // original leaves them.
    class MmFilterChain
    {
    public:
        static constexpr int B = 0x500;
        static constexpr size_t memoryWords = 0x700;
        std::array<int32_t, memoryWords> x{}, y{};
        uint32_t romMisses = 0;   // table reads outside the recovered ROM block (outside the model's domain)
        const MmRomSet* tables = &MmRomSet::standard();   // the filter ROM: the original words or the independent alternatives (MmTrackChain sets it)

        // Address registers, accumulators and data registers: they pass from one stage to the next, so they are members.
        struct Regs
        {
            int64_t a = 0, b = 0;
            int32_t x0 = 0, x1 = 0, y0 = 0, y1 = 0;
            uint32_t r[8] = {}, n[8] = {}, m[8] = {0xffffff, 0xffffff, 0xffffff, 0xffffff, 0xffffff, 0xffffff, 0xffffff, 0xffffff};
        } g;

        // The control words of the stages and the one call that runs a block (the chain's input split S1, then S4..S9).
        struct Controls
        {
            int32_t eqFrequency = 0, eqGain = 0;      // Y(B+$10), Y(B+$11): EFX EQF, EQG
            int32_t highPassResonance = 0, lowPassResonance = 0;   // Y(B+$a), Y(B+$b): FLT HPQ, LPQ
            int32_t distortion = 0;                   // Y(B+4): AMP DIST
            int32_t machineScale = 0x200000;          // X(B+$b): the machine's output scale (the dispatcher's default is $200000; a machine init may set its own)
            int32_t highPassIndex = 0, lowPassIndex = 0;   // X(B+$d9), Y(B+$da): the cutoff indices of S3
            bool mono = false;                        // X(B+$f) bit 0: the machine is mono, the stages skip the right channel (the dispatcher sets the word to 1 on a machine change; a stereo machine's render clears it)
        };
        // `in`: the 32 words of the machine block (left, right interleaved). The 16 output samples per channel are then
        // outputHigh/outputLow(channel, frame) (the 48-bit words the gain application reads). With `mono` the stages skip the right channel
        // as the original does (X(B+$f) bit 0): the right outputs are then stale and the gain application takes the left data for both sides.
        void block(const Controls& c, const int32_t* in)
        {
            y[B + 0x10] = c.eqFrequency; y[B + 0x11] = c.eqGain;
            y[B + 0xa] = c.highPassResonance; y[B + 0xb] = c.lowPassResonance;
            y[B + 4] = c.distortion; x[B + 0xb] = c.machineScale;
            x[B + 0xd9] = c.highPassIndex; y[B + 0xda] = c.lowPassIndex;
            x[B + 0xf] = c.mono ? 1 : 0;
            for(int k = 0; k < 16; ++k) { x[0x98 + k] = in[2 * k]; x[0xd8 + k] = in[2 * k + 1]; }
            process();
        }
        [[nodiscard]] int32_t outputHigh(int channel, int frame) const { return x[size_t((channel ? 0xad : 0x6d) + frame)]; }
        [[nodiscard]] int32_t outputLow(int channel, int frame) const { return y[size_t((channel ? 0xad : 0x6d) + frame)]; }

        // The six stages in the chain's order, as one block (P:$56b..$88d). The caller has put the 17 input words per channel at x:$97.. / x:$d7.. and
        // the control words in the track block; the 16 output samples per channel are the 48-bit words x:$6d..$7c / y:$6d..$7c (left) and
        // x:$ad..$bc / y:$ad..$bc (right).
        void process()
        {
            eq();
            upsample();
            lowpass();
            highpass();
            distortion();
            downsample();
        }

        // ---- S4: the EQ (P:$56d..$5be) --------------------------------------------------------------------------------------------------
        // Reads the EQ words Y(B+$10) (frequency) and Y(B+$11) (gain), the previous frequency word Y(B+$d9), the 17 words per channel of
        // the input block (x:$97..$a7 left, x:$d7..$e7 right) and the channel state X/Y(B+$dc..$df); filters both channels in place.
        void eq()
        {
            using namespace mm;
            int32_t* const X = x.data();
            int32_t* const Y = y.data();
            int64_t a = g.a, b = g.b;
            int32_t x0 = g.x0, x1 = g.x1, y0 = g.y0, y1 = g.y1;
            uint32_t r0 = g.r[0], r1 = g.r[1], r2 = g.r[2], r4 = g.r[4], r6 = g.r[6], r7 = g.r[7];
            r6 = B;
            r7 = B + 0xdc;
            a = fromWord(Y[B + 0xd9]);
            b = fromWord(Y[B + 0x10]);
            b -= a;
            b = asl(b, 8);
            b = rnd(b);
            b = asr(b, 8);
            a += b;
            // m4 = 3 from here to the end of the stage: r4 runs the ring y:4..7 (ring4)
            x0 = limit(a);
            Y[B + 0xd9] = x0;
            a = mpy(x0, 0x4af);
            r0 = u24(limit(a));
            y0 = Y[B + 0x11];
            b = mpy(y0, 0x80);
            r2 = u24(limit(b));
            x0 = rom(0x143f95 + r0);
            y1 = rom(0x144446 + r2);
            b = fromWord(x0);
            b += fromWord(y1);
            b = asr(b, 1);
            a = fromWord(0x010000);
            x1 = limit(b);
            bool carry = false;
            for(int i = 0; i < 24; ++i) a = div(a, x1, carry);
            b = fromWord(y1);
            b -= fromWord(x0);
            x1 = sext24(a0(a));
            y0 = rom(0x141ca7 + r0);
            x0 = limit(b);
            b = mpy(x1, x0);
            b = asl(b, 6);
            r4 = 4;
            x0 = limit(b);
            a = mpy(-int64_t(y0), x0);
            a -= fromWord(y0);
            r0 = 0x96;
            a = asr(a, 1);
            r1 = 0x93;
            y0 = rom(0x1444c6 + r2);
            y1 = rom(0x144546 + r2);
            Y[r4] = limit(a); r4 = ring4(r4, 1);
            Y[r4] = x0; r4 = ring4(r4, 1);
            // 059b: the left channel's state words
            x1 = X[r7]; x0 = Y[r7]; ++r7;
            X[r0] = x1; ++r0; Y[r4] = y0; r4 = ring4(r4, 1);
            X[r0] = x0; --r0; Y[r4] = y1; r4 = ring4(r4, 1);
            x1 = X[r7]; x0 = Y[r7]; --r7;
            X[r1] = x1; ++r1;
            X[r1] = x0; --r1;
            run340(X, Y, r0, r1, r4, a, b, x0, x1, y0, y1);
            afterRun(X, Y, r0, r1, b, x0, x1, y0, y1);
            X[r7] = y1; Y[r7] = y0; ++r7;
            X[r7] = x1; Y[r7] = x0; ++r7;
            x0 = X[B + 0xf];
            if(!(x0 & 1))
            {
                r4 = 4; r0 = 0xd6; r1 = 0xd3;
                x1 = X[r7]; x0 = Y[r7]; ++r7;
                X[r0] = x1; ++r0;
                X[r0] = x0; --r0;
                x1 = X[r7]; x0 = Y[r7]; --r7;
                X[r1] = x1; ++r1;
                X[r1] = x0; --r1;
                run340(X, Y, r0, r1, r4, a, b, x0, x1, y0, y1);
                afterRun(X, Y, r0, r1, b, x0, x1, y0, y1);
            }
            X[r7] = y1; Y[r7] = y0; ++r7;
            X[r7] = x1; Y[r7] = x0; ++r7;
            g.a = a; g.b = b; g.x0 = x0; g.x1 = x1; g.y0 = y0; g.y1 = y1;
            g.r[0] = r0; g.r[1] = r1; g.r[2] = r2; g.r[4] = r4; g.r[6] = r6; g.r[7] = r7;
            g.n[1] = 2;        // run340 sets n1
            g.m[4] = 0xffffff; // the ring modifier is restored at the end of the stage
        }

        // ---- S5: the 2x up-sampling filter pair (P:$5bf..$5fe) --------------------------------------------------------------------------
        // Two all-pass sections (coefficients $f528bd and $4a4df0) per channel turn the 16 EQ outputs (Y:$93..) into the interleaved
        // double-rate block x:$71..$91 (left) and x:$b1..$d1 (right); the three state words per channel are X/Y(B+$c8..$ca).
        void upsample()
        {
            using namespace mm;
            int32_t* const X = x.data();
            int32_t* const Y = y.data();
            int64_t a = g.a, b = g.b;
            int32_t x0 = g.x0, x1 = g.x1, y0 = g.y0, y1 = g.y1;
            uint32_t r0 = g.r[0], r1 = g.r[1], r2 = g.r[2], r4 = g.r[4], r5 = g.r[5];
            const uint32_t r7 = g.r[7];
            r4 = r7 - 0x18;
            r5 = r4;
            r0 = 0x91; r2 = 0xd1;
            x1 = X[r4]; x0 = Y[r4]; ++r4;
            Y[r0] = x0; ++r0; Y[r0] = x1; ++r0;
            x1 = X[r4]; x0 = Y[r4]; ++r4;
            Y[r0] = x0; ++r0; Y[r2] = x1; ++r2;
            x1 = X[r4]; x0 = Y[r4]; ++r4;
            Y[r2] = x0; ++r2; Y[r2] = x1; ++r2;
            r4 = 0x91;
            x0 = sext24(0xf528bd); x1 = 0x4a4df0;
            r1 = 0x71; r2 = 0x73;
            y0 = Y[r4]; ++r4;
            allpassRun(X, Y, r1, r2, r4, a, b, x0, x1, y0, y1);
            y1 = Y[r4]; ++r4;
            X[r5] = y1; Y[r5] = y0; ++r5;
            y1 = Y[r4]; --r4;
            Y[r5] = y1;
            y1 = X[B + 0xf];
            if(!(y1 & 1))
            {
                r4 = 0xd1; r1 = 0xb1; r2 = 0xb3;
                y0 = Y[r4]; ++r4;
                allpassRun(X, Y, r1, r2, r4, a, b, x0, x1, y0, y1);
            }
            X[r5] = y0; ++r5;
            y0 = Y[r4]; ++r4;
            y1 = Y[r4]; ++r4;
            X[r5] = y1; Y[r5] = y0;
            g.a = a; g.b = b; g.x0 = x0; g.x1 = x1; g.y0 = y0; g.y1 = y1;
            g.r[0] = r0; g.r[1] = r1; g.r[2] = r2; g.r[4] = r4; g.r[5] = r5;
            g.n[4] = 0xfffffe; g.n[1] = 3; g.n[2] = 3;
        }

        // ---- S6: the low-pass stage (P:$5ff..$6cc) ---------------------------------------------------------------------------------------
        // The low-pass cutoff index Y(B+$da), the resonance Y(B+$b) (LPQ) and the distortion drive Y(B+4) design the coefficient set
        // (three interpolated table curves, two 24-step divisions, a per-block coefficient ramp from the previous set); the double-rate
        // block x:$74.. is then filtered in place into 48-bit samples (X high, Y low) for both channels. State: X/Y(B+$c2), X/Y(B+$e0..$e5).
        void lowpass()
        {
            using namespace mm;
            int32_t* const X = x.data();
            int32_t* const Y = y.data();
            int64_t a = g.a, b = g.b;
            int32_t x0 = g.x0, x1 = g.x1, y0 = g.y0, y1 = g.y1;
            uint32_t r0 = g.r[0], r1 = g.r[1], r2 = g.r[2], r3 = g.r[3], r4 = g.r[4], r7 = g.r[7];
            x1 = Y[r7 - 6];
            a = fromWord(x1);
            a -= fromWord(0x5bf);
            if(a < 0) a = 0;
            y0 = limit(a);
            a -= fromWord(0x80);
            if(a < 0) a = 0;
            y1 = limit(a);
            x0 = 0x63f;
            a = fromWord(x1);
            if(a > fromWord(x0)) a = fromWord(x0);
            x1 = limit(a);
            r0 = u24(x1);
            a = fromWord(Y[B + 0xb]);
            b = mpy(x1, sext24(0xfffdf3));
            b = mac(b, y0, sext24(0xffe666));
            b = mac(b, y1, sext24(0xffa666));
            b = asl(b, 0x18);
            y0 = limit(b); b = fromWord(x1);
            x0 = limit(a);
            a = mac(a, y0, x0);
            if(a < 0) a = 0;
            x0 = limit(a);
            b = mac(b, x0, sext24(0xfff912));
            x0 = X[r7 - 0x1e];
            a = fromWord(Y[r7 - 0x1e]);
            X[r7 - 0x1e] = hiWord(b);
            Y[r7 - 0x1e] = x1;
            a += fromWord(x1);
            r2 = u24(hiWord(b));
            a = asr(a, 1);
            b += fromWord(x0);
            r1 = u24(hiWord(a)); b = asr(b, 1);
            x0 = sext24(a0(a));
            x1 = sext24(a0(b));
            y0 = rom(0x141a98 + r1);
            y1 = rom(0x141a99 + r1);
            a = fromWord(y0); r3 = u24(hiWord(b));
            a = macsu(a, -int64_t(y0), x0);
            a = macsu(a, y1, x0);
            y0 = rom(0x142158 + r1);
            y1 = rom(0x142159 + r1);
            b = mpysu(-int64_t(y0), x0);
            { const int32_t old = y0; y0 = limit(a); b += fromWord(old); }
            b = macsu(b, y1, x0);
            x0 = rom(0x142f06 + r3);
            y1 = rom(0x142f07 + r3);
            a = mpysu(y1, x1);
            a += fromWord(x0); y1 = limit(b);
            a = macsu(a, -int64_t(x0), x1);
            x0 = sext24(0x7fffa4);
            if(a > fromWord(x0)) a = fromWord(x0);
            x0 = limit(a);
            b = mpy(x0, y1);
            a = mpy(y0, x0);
            y0 = limit(b);
            a += fromWord(sext24(0x800000));
            Y[0x1e] = limit(b);
            Y[0x1d] = limit(a);
            b = mpy(x0, x0);
            b = asr(b, 1) - a;   // subr a,b
            b -= fromWord(0x400000);
            a = divide24(0x800, y0);
            y1 = hiWord(b); y0 = sext24(loWord(b)); x1 = sext24(a0(a));
            b = mpysu(x1, y0);
            b = dmac(b, x1, y1);
            b = asl(b, 10);
            a = fromWord(Y[B + 4]);
            y1 = limit(b); a = asl(a, 1);
            x0 = limit(a);
            a = mpy(x0, 0x100);
            r1 = u24(limit(a));
            x0 = rom(0x143c06 + r1);
            b = mpy(x0, y1);
            y0 = rom(0x141a98 + r0);
            Y[0x1c] = limit(b);
            y1 = rom(0x142158 + r0);
            a = fromWord(rom(0x142f06 + r2));
            x0 = sext24(0x7fffa4);
            if(a > fromWord(x0)) a = fromWord(x0);
            r4 = 5;
            x0 = limit(a);
            a = mpy(y0, x0);
            b = mpy(x0, y1);
            Y[r4] = limit(a); ++r4;
            y0 = limit(b); Y[r4] = y0; ++r4;
            b = mpy(x0, x0);
            b = asr(b, 1) - a;   // subr a,b
            b += fromWord(0x400000);
            a = divide24(0x800, y0);
            y1 = hiWord(b); y0 = sext24(loWord(b)); x1 = sext24(a0(a));
            b = mpysu(x1, y0);
            b = dmac(b, x1, y1);
            b = asl(b, 10);
            a = fromWord(Y[B + 4]);
            y1 = limit(b); a = asl(a, 1);
            r0 = 5;
            x0 = limit(a);
            a = mpy(x0, 0x100);
            r1 = u24(limit(a));
            x0 = rom(0x143c06 + r1);
            r1 = 4;
            b = mpy(x0, y1); a = fromWord(Y[r0]); ++r0;
            a += fromWord(sext24(0x800000));
            Y[4] = limit(b);
            x1 = X[r7]; x0 = Y[r7];
            Y[r7] = limit(a);
            a = fromWord(Y[0x1d]);
            a -= fromWord(x0); y1 = Y[r0]; --r0;
            X[r7] = y1;
            b = fromWord(Y[0x1e]);
            b -= fromWord(x1); y0 = limit(a);
            a = fromWord(x0); x0 = 0x100000;
            { const int32_t old = limit(b); b = fromWord(x1); y1 = old; }
            rampPair(Y, r0, 8, 2, a, b, y0, x0, y1);   // n0 = 2
            x0 = Y[r0]; ++r0;
            b = fromWord(X[r7]); a = fromWord(Y[r7]); ++r7;
            a -= fromWord(x0); x1 = Y[r0]; --r0;
            b -= fromWord(x1);
            y0 = limit(a); a = fromWord(x0);
            y1 = limit(b); b = fromWord(x1);
            x0 = 0x100000;
            rampPair(Y, r0, 8, 2, a, b, y0, x0, y1);
            r0 = 0x1c;   // n0 = 3, n1 = 3
            x1 = Y[0x1c];
            a = fromWord(x1); b = fromWord(Y[r1]);
            x0 = Y[r7];
            a -= fromWord(x0); Y[r7] = limit(b); ++r7;
            b -= fromWord(x1);
            y0 = limit(a); a = fromWord(x0);
            y1 = limit(b); b = fromWord(x1);
            x0 = 0x100000;
            rampTwo(Y, r1, r0, 3, a, b, y0, x0, y1);
            r0 = 0x74; r1 = r0; r4 = 4;
            a = pairAt(X, Y, r7); ++r7;
            b = pairAt(X, Y, r7); --r7;
            run350(X, Y, r0, r1, r4, a, b, x0, x1, y0, y1);
            storePairAt(X, Y, r7, a); ++r7;
            storePairAt(X, Y, r7, b); ++r7;
            x0 = X[B + 0xf];
            if(!(x0 & 1))
            {
                r0 = 0xb4; r1 = r0; r4 = 4;
                a = pairAt(X, Y, r7); ++r7;
                b = pairAt(X, Y, r7); --r7;
                run350(X, Y, r0, r1, r4, a, b, x0, x1, y0, y1);
            }
            storePairAt(X, Y, r7, a); ++r7;
            storePairAt(X, Y, r7, b); ++r7;
            g.a = a; g.b = b; g.x0 = x0; g.x1 = x1; g.y0 = y0; g.y1 = y1;
            g.r[0] = r0; g.r[1] = r1; g.r[2] = r2; g.r[3] = r3; g.r[4] = r4; g.r[7] = r7;
            g.n[0] = 3; g.n[1] = 3; g.n[4] = 0xfffffe;
        }

        // ---- S7: the high-pass stage (P:$6cd..$79e) --------------------------------------------------------------------------------------
        // As the low-pass stage with the high-pass index X(B+$d9), resonance Y(B+$a), no distortion, and a different filter section ($365)
        // that runs the 32 samples of the 48-bit block x/y:$74.. (left) and $b4.. (right) in place. State: X/Y(B+$c1), X/Y(B+$e6..$eb).
        void highpass()
        {
            using namespace mm;
            int32_t* const X = x.data();
            int32_t* const Y = y.data();
            int64_t a = g.a, b = g.b;
            int32_t x0 = g.x0, x1 = g.x1, y0 = g.y0, y1 = g.y1;
            uint32_t r0 = g.r[0], r1 = g.r[1], r2 = g.r[2], r3 = g.r[3], r4 = g.r[4], r5 = g.r[5], r7 = g.r[7];
            x1 = X[r7 - 0xd];
            a = fromWord(x1);
            a -= fromWord(0x5bf);
            if(a < 0) a = 0;
            y0 = limit(a);
            a -= fromWord(0x80);
            if(a < 0) a = 0;
            y1 = limit(a);
            x0 = 0x63f;
            a = fromWord(x1);
            if(a > fromWord(x0)) a = fromWord(x0);
            if(a < 0) a = 0;
            x1 = limit(a);
            r0 = u24(x1);
            a = fromWord(Y[B + 0xa]);
            b = mpy(x1, sext24(0xfffdf3));
            b = mac(b, y0, sext24(0xffe666));
            b = mac(b, y1, sext24(0xffd99a));
            b = asl(b, 0x18);
            y0 = limit(b); b = fromWord(x1);
            x0 = limit(a);
            a = mac(a, y0, x0);
            if(a < 0) a = 0;
            x0 = limit(a);
            b = mac(b, x0, sext24(0xfff912));
            x0 = X[r7 - 0x25];
            a = fromWord(Y[r7 - 0x25]);
            X[r7 - 0x25] = hiWord(b);
            Y[r7 - 0x25] = x1;
            a += fromWord(x1);
            r2 = u24(hiWord(b));
            a = asr(a, 1);
            b += fromWord(x0);
            r1 = u24(limit(a)); b = asr(b, 1);
            x0 = sext24(a0(a));
            x1 = sext24(a0(b));
            y0 = rom(0x141a98 + r1);
            y1 = rom(0x141a99 + r1);
            a = fromWord(y0); r3 = u24(hiWord(b));
            a = macsu(a, -int64_t(y0), x0);
            a = macsu(a, y1, x0);
            y0 = rom(0x142158 + r1);
            y1 = rom(0x142159 + r1);
            b = mpysu(-int64_t(y0), x0);
            { const int32_t old = y0; y0 = limit(a); b += fromWord(old); }
            b = macsu(b, y1, x0);
            y1 = rom(0x142f07 + r3);
            x0 = rom(0x142f06 + r3);
            a = mpysu(y1, x1);
            a += fromWord(x0); y1 = limit(b);
            a = macsu(a, -int64_t(x0), x1);
            x0 = sext24(0x7fffa4);
            if(a > fromWord(x0)) a = fromWord(x0);
            x0 = limit(a);
            b = mpy(x0, y1);
            a = mpy(y0, x0);
            y0 = limit(b);
            a += fromWord(sext24(0x800000));
            Y[0x1e] = limit(b);
            Y[0x1d] = limit(a);
            b = mpy(x0, x0);
            b = asr(b, 1) - a;   // subr a,b
            b -= fromWord(0x400000);
            a = divide24(0x800, y0);
            y1 = hiWord(b); y0 = sext24(loWord(b)); x1 = sext24(a0(a));
            b = mpysu(x1, y0);
            b = dmac(b, x1, y1);
            b = asl(b, 10);
            y0 = rom(0x141a98 + r0);
            Y[0x1c] = limit(b);
            y1 = rom(0x142158 + r0);
            a = fromWord(rom(0x142f06 + r2));
            x0 = sext24(0x7fffa4);
            if(a > fromWord(x0)) a = fromWord(x0);
            r4 = 5;
            x0 = limit(a);
            a = mpy(y0, x0);
            b = mpy(x0, y1);
            Y[r4] = limit(a); ++r4;
            y0 = limit(b);
            { const int64_t oldb = b; b = mpy(x0, x0); Y[r4] = limit(oldb); ++r4; }
            b = asr(b, 1) - a;   // subr a,b
            b += fromWord(0x400000);
            a = divide24(0x800, y0);
            y1 = hiWord(b); y0 = sext24(loWord(b)); x1 = sext24(a0(a));
            b = mpysu(x1, y0);
            b = dmac(b, x1, y1);
            b = asl(b, 10);   // n0 = 2
            y1 = limit(b);
            r0 = 5; r1 = 4;
            a = fromWord(Y[r0]); ++r0;
            a += fromWord(sext24(0x800000));
            Y[4] = limit(b);
            x1 = X[r7]; x0 = Y[r7];
            Y[r7] = limit(a);
            a = fromWord(Y[0x1d]);
            a -= fromWord(x0); y1 = Y[r0]; --r0;
            X[r7] = y1;
            b = fromWord(Y[0x1e]);
            b -= fromWord(x1); y0 = limit(a);
            a = fromWord(x0); x0 = 0x100000;
            { const int32_t old = limit(b); b = fromWord(x1); y1 = old; }
            rampPair(Y, r0, 8, 2, a, b, y0, x0, y1);
            x0 = Y[r0]; ++r0;
            b = fromWord(X[r7]); a = fromWord(Y[r7]); ++r7;
            a -= fromWord(x0); x1 = Y[r0]; --r0;
            b -= fromWord(x1);
            y0 = limit(a); a = fromWord(x0);
            y1 = limit(b); b = fromWord(x1);
            x0 = 0x100000;
            rampPair(Y, r0, 8, 2, a, b, y0, x0, y1);
            r0 = 0x1c;   // n0 = 3, n1 = 3
            x1 = Y[0x1c];
            a = fromWord(x1); b = fromWord(Y[r1]);
            x0 = Y[r7];
            a -= fromWord(x0); Y[r7] = limit(b); ++r7;
            b -= fromWord(x1);
            y0 = limit(a); a = fromWord(x0);
            y1 = limit(b); b = fromWord(x1);
            x0 = 0x100000;
            rampTwo(Y, r1, r0, 3, a, b, y0, x0, y1);
            r5 = 0; r2 = 1;   // n7 = -2
            r0 = 0x74; r1 = 0x72; r4 = 4;
            x0 = 0x100000;
            Y[r5] = x0;
            y1 = X[r7]; y0 = Y[r7]; ++r7;
            a = pairAt(X, Y, r7); ++r7;
            b = pairAt(X, Y, r7); r7 = (r7 + 0xfffffe) & 0xffffff;
            X[r1] = y0; ++r1;
            X[r1] = y1; --r1;
            run365(X, Y, r0, r1, r2, r4, r5, a, b, x0, x1, y0, y1);
            x0 = X[r1]; ++r1;
            x1 = X[r1];
            X[r7] = x1; Y[r7] = x0; ++r7;
            storePairAt(X, Y, r7, a); ++r7;
            storePairAt(X, Y, r7, b); ++r7;
            x0 = X[B + 0xf];
            if(!(x0 & 1))
            {
                r0 = 0xb4; r1 = 0xb2; r4 = 4;
                y1 = X[r7]; y0 = Y[r7]; ++r7;
                a = pairAt(X, Y, r7); ++r7;
                b = pairAt(X, Y, r7); r7 = (r7 + 0xfffffe) & 0xffffff;
                X[r1] = y0; ++r1;
                X[r1] = y1; --r1;
                run365(X, Y, r0, r1, r2, r4, r5, a, b, x0, x1, y0, y1);
                x0 = X[r1]; ++r1;
                x1 = X[r1];
            }
            X[r7] = x1; Y[r7] = x0; ++r7;
            storePairAt(X, Y, r7, a); ++r7;
            storePairAt(X, Y, r7, b); ++r7;
            g.a = a; g.b = b; g.x0 = x0; g.x1 = x1; g.y0 = y0; g.y1 = y1;
            g.r[0] = r0; g.r[1] = r1; g.r[2] = r2; g.r[3] = r3; g.r[4] = r4; g.r[5] = r5; g.r[7] = r7;
            g.n[0] = 3; g.n[1] = 3; g.n[4] = 0xfffffe; g.n[7] = 0xfffffe;
        }

        // ---- S8: the distortion (P:$79f..$808) -------------------------------------------------------------------------------------------
        // A gain from the drive Y(B+4) and the word X(B+$b) (a 24-step division, a table curve) turns the two 34-sample blocks x:$b2.. and
        // x:$72.. into a squared and a linear mix, which are scaled up by 2 while stored; a second curve from the index word y(r7-$14) sets a
        // pair of coefficients that crossfade in the double-rate block and in the pair scratch (state X/Y(B+$ef..) after the high-pass state).
        void distortion()
        {
            using namespace mm;
            int32_t* const X = x.data();
            int32_t* const Y = y.data();
            int64_t a = g.a, b = g.b;
            int32_t x0 = g.x0, x1 = g.x1, y0 = g.y0, y1 = g.y1;
            uint32_t r0 = g.r[0], r1 = g.r[1], r2 = g.r[2], r3 = g.r[3], r4 = g.r[4], r5 = g.r[5], r7 = g.r[7];
            y0 = X[B + 0xb];
            a = divide24(0x080000, y0);
            y1 = sext24(a0(a));
            a = fromWord(Y[B + 4]);
            a = asl(a, 1); r0 = 0xb2;
            a += fromWord(sext24(0x800000));
            if(a < 0) a = 0;
            r1 = 0x72;
            x0 = limit(a);
            b = mpy(x0, 0x100);
            a = mpy(x0, x0); r5 = 0x70;
            r4 = 0xb0;
            r2 = u24(limit(b));
            x1 = limit(a);
            a = mpy(x1, 0x7deccd);
            a += fromWord(0x21333);
            x1 = rom(0x1447c6 + r2);
            b = mpy(x1, y0); y0 = limit(a);
            a = mpy(y1, y0);
            x1 = limit(b);
            x0 = X[r0]; ++r0; y0 = limit(a);
            driveSquare(X, Y, r0, r1, r4, r5, a, b, x0, y0);
            // scaling mode "up" (SR bit 11) while the blocks are stored back
            r5 = 0x70; r4 = 0xb0; r1 = r5; r0 = r4;
            x0 = sext24(0x800000);
            y0 = Y[r4]; ++r4;
            y1 = Y[r5]; ++r5;
            driveStore(X, Y, r0, r1, r4, r5, a, b, x0, y0, y1);
            X[r0] = limitUp(a); ++r0;
            X[r1] = limitUp(b); ++r1;
            x0 = 0x6a3;
            a = fromWord(Y[r7 - 0x14]);
            y1 = x1;
            if(a >= fromWord(x0)) a = fromWord(x0);
            x1 = X[r7]; x0 = Y[r7];
            r0 = u24(limit(a));
            y0 = rom(0x143546 + r0);
            b = mpy(y1, y0);
            a = fromWord(y0);
            r0 = 0x72; r4 = 4;
            { const int32_t ob = limit(b), oa = limit(a); a -= fromWord(x0); X[r7] = ob; Y[r7] = oa; ++r7; }
            b -= fromWord(x1);
            y0 = limit(a);
            { const int32_t old = limit(b); b = fromWord(x1); y1 = old; }
            a = fromWord(x0); x0 = 0x080000;
            rampPair(Y, r4, 16, 1, a, b, y0, x0, y1);
            r4 = 4; r1 = r0; r2 = 0xb2; r3 = r2;
            a = pairAt(X, Y, r7); ++r7;
            b = pairAt(X, Y, r7); --r7;
            x0 = X[r0]; ++r0; y0 = Y[r4]; ++r4;
            x1 = Y[r4]; ++r4;
            crossfade(X, Y, r0, r1, r2, r3, r4, a, b, x0, x1, y0, y1);
            X[r1] = limit(a); ++r1;
            X[r3] = limit(b); ++r3;
            storePairAt(X, Y, r7, a); ++r7;
            storePairAt(X, Y, r7, b); ++r7;
            r4 = 4; r0 = 0x72; r1 = r0; r2 = 0xb2; r3 = r2;   // n4 = 2
            a = pairAt(X, Y, r7); ++r7;
            b = pairAt(X, Y, r7); --r7;
            run37c(X, Y, r0, r1, r2, r3, r4, a, b, x0, y0, y1);
            storePairAt(X, Y, r7, a); ++r7;
            storePairAt(X, Y, r7, b); ++r7;
            g.a = a; g.b = b; g.x0 = x0; g.x1 = x1; g.y0 = y0; g.y1 = y1;
            g.r[0] = r0; g.r[1] = r1; g.r[2] = r2; g.r[3] = r3; g.r[4] = r4; g.r[5] = r5; g.r[7] = r7;
            g.n[4] = 2;
        }

        // ---- S9: the 2x down-sampling pair (P:$809..$88d) --------------------------------------------------------------------------------
        // A decimating filter (coefficients $f75277, $0eeb88, $39c201, 16 outputs per channel from the double-rate block at x:$6d../$ad..), a gain
        // curve x:$1435c6 + index (index word X(r7-$1a), clamped to 0..$63f), and two all-pass rotations (P:$38a), one per channel.
        void downsample()
        {
            using namespace mm;
            int32_t* const X = x.data();
            int32_t* const Y = y.data();
            int64_t a = g.a, b = g.b;
            int32_t x0 = g.x0, x1 = g.x1, y0 = g.y0, y1 = g.y1;
            uint32_t r0 = g.r[0], r1 = g.r[1], r2 = g.r[2], r3 = g.r[3], r4 = g.r[4], r7 = g.r[7];
            y0 = 0xeeb88; y1 = 0x39c201;
            r3 = r7 - 0x30; r4 = r3;
            r0 = 0x6d; r2 = 0x6c;
            x1 = X[r3]; x0 = Y[r3]; ++r3;
            X[r0] = x0; ++r0; X[r0] = x1; ++r0;
            x1 = X[r3]; x0 = Y[r3]; ++r3;
            X[r0] = x0; ++r0; X[r0] = x1; ++r0;
            x1 = X[r3];
            X[r0] = x1; ++r0;
            r0 = 0x6d;
            x1 = sext24(0xf75277);   // n0 = -3
            x0 = X[r0]; ++r0;
            decimate(X, r0, r2, a, b, x0, x1, y0, y1);
            a = fromWord(x0); r1 = r0;
            x1 = X[r0]; ++r0;
            X[r4] = x1; Y[r4] = x0; ++r4;
            x0 = X[r0]; ++r0;
            x1 = X[r0]; ++r0;
            X[r4] = x1; Y[r4] = x0; ++r4;
            x1 = X[r0]; ++r0;
            X[r4] = x1;
            x0 = limit(a);
            r0 = r1;
            x1 = X[B + 0xf];
            if(!(x1 & 1))
            {
                r0 = 0xad; r2 = 0xac;
                x0 = Y[r3]; ++r3;
                X[r0] = x0; ++r0;
                x1 = X[r3]; x0 = Y[r3]; ++r3;
                X[r0] = x0; ++r0; X[r0] = x1; ++r0;
                x1 = X[r3]; x0 = Y[r3]; ++r3;
                X[r0] = x0; ++r0; X[r0] = x1; ++r0;
                r0 = 0xad;
                x1 = sext24(0xf75277);
                x0 = X[r0]; ++r0;
                decimate(X, r0, r2, a, b, x0, x1, y0, y1);
            }
            Y[r4] = x0; ++r4;
            x0 = X[r0]; ++r0;
            x1 = X[r0]; ++r0;
            X[r4] = x1; Y[r4] = x0; ++r4;
            x0 = X[r0]; ++r0;
            x1 = X[r0]; ++r0;
            X[r4] = x1; Y[r4] = x0; ++r4;
            // the gain curve
            x0 = 0x63f;
            a = fromWord(X[r7 - 0x1a]);
            if(a < 0) a = 0;
            if(a > fromWord(x0)) a = fromWord(x0);
            r0 = u24(limit(a));
            a = fromWord(0x7fffff);
            x1 = X[r7]; x0 = Y[r7];
            b = fromWord(rom(0x1435c6 + r0));
            { const int32_t old = limit(a); a -= b; y0 = old; }
            a += fromWord(y0); r0 = 0x6c;
            a = asr(a, 1); r4 = 4;
            { const int32_t xb = limit(b), ya = limit(a); a -= fromWord(x0); X[r7] = xb; Y[r7] = ya; ++r7; }
            b -= fromWord(x1); y0 = limit(a);
            a = fromWord(x0); x0 = 0x080000;
            { const int32_t old = limit(b); b = fromWord(x1); y1 = old; }
            rampLong(X, Y, r4, a, b, y0, x0, y1);
            for(int channel = 0; channel < 2; ++channel)
            {
                r4 = 4;
                if(channel == 0) { r1 = r0; }
                else { r0 = 0x6c; r1 = r0; }
                r2 = 0xac; r3 = r2;
                a = pairAt(X, Y, r7); ++r7;
                b = pairAt(X, Y, r7); ++r7;
                x1 = X[r7]; x0 = Y[r7];
                X[r0] = x0; X[r2] = x1;
                x0 = X[r0 + 0x10]; x1 = X[r2 + 0x10];
                X[r7] = x1; Y[r7] = x0; --r7;
                run38a(X, Y, r0, r1, r2, r3, r4, a, b, x0, x1, y0);
                storePairAt(X, Y, r7, b); --r7;
                storePairAt(X, Y, r7, a);
                r7 += 3;
            }
            g.a = a; g.b = b; g.x0 = x0; g.x1 = x1; g.y0 = y0; g.y1 = y1;
            g.r[0] = r0; g.r[1] = r1; g.r[2] = r2; g.r[3] = r3; g.r[4] = r4; g.r[7] = r7;
            g.n[0] = 0xfffffd;
        }

    private:
        // X ROM read at a 24-bit wrapped address; reads outside the recovered block are counted (romMisses) and return 0
        int32_t rom(uint32_t address)
        {
            const uint32_t index = (address & 0xffffff) - romTables::mmFilterRomBase;
            if(index >= tables->filterWords) { ++romMisses; return 0; }
            return tables->filter[index];
        }
        static int64_t div(int64_t d, int32_t s, bool& carry)
        {
            using namespace mm;
            const bool signDiffers = (((d >> 55) & 1) != 0) != (((s >> 23) & 1) != 0);
            const int64_t shifted = wrap56(int64_t((uint64_t(d) << 1) | (carry ? 1u : 0u)));
            const int64_t operand = int64_t(s) * (int64_t(1) << 24);
            const int64_t result = wrap56(signDiffers ? shifted + operand : shifted - operand);
            carry = ((result >> 55) & 1) == 0;
            return result;
        }
        // `andi #$fe,ccr ; do #24,... ; div y0,a` with the divisor and the dividend as given; the quotient ends in a0
        static int64_t divide24(int32_t dividend, int32_t divisor)
        {
            using namespace mm;
            int64_t a = fromWord(dividend);
            bool carry = false;
            for(int i = 0; i < 24; ++i) a = div(a, divisor, carry);
            return a;
        }
        // `(r4)+` with m4 = 3: the modulo-4 ring that holds r4's upper bits (mm::advance(r, 1, 3) for any r)
        static uint32_t ring4(uint32_t r, uint32_t k) { return (r & ~3u) | ((r + k) & 3u); }
        // `move l:(r),a`: a pair of words X (high) and Y (low) as a 48-bit accumulator value
        static int64_t pairAt(const int32_t* X, const int32_t* Y, uint32_t address) { return mm::pair(X[address], Y[address]); }
        // `move a,l:(r)`: the accumulator through the long limiter
        static void storePairAt(int32_t* X, int32_t* Y, uint32_t address, int64_t acc)
        {
            const auto p = mm::limitPairWords(acc);
            X[address] = p.high; Y[address] = mm::sext24(p.low);
        }
        // `move a,x:` in scaling mode "up": the data shifter doubles the accumulator before the limiter
        static int32_t limitUp(int64_t acc) { return mm::limitWord(acc * 2); }

        // P:$340..$34f: one channel, 16 samples through the 4-coefficient section (y:4..7, read through the modulo-4 ring r4 with m4 = 3),
        // history x:$96/$97 and x:$93/$94, in place. The ring returns to the same word every iteration (four advances), so the four
        // coefficients are read once: the stores of the loop go to x:(r0), x:(r1) and y:(r1) (r1 = $93.. / $d3..), never into the ring.
        static void run340(int32_t* __restrict X, int32_t* __restrict Y, uint32_t& r0r, uint32_t& r1r, uint32_t& r4r,
                           int64_t& ar, int64_t& br, int32_t& x0r, int32_t& x1r, int32_t& y0r, int32_t& y1r)
        {
            using namespace mm;
            uint32_t r0 = r0r, r1 = r1r, r4 = r4r;
            int64_t a = ar, b = br;
            int32_t x0, x1, y0, y1;
            x0 = X[r0]; ++r0;
            a = fromWord(x0); x0 = X[r0]; ++r0; y0 = Y[r4]; r4 = ring4(r4, 1);
            const int32_t k1 = Y[r4], k2 = Y[ring4(r4, 1)], k3 = Y[ring4(r4, 2)], k0 = Y[ring4(r4, 3)];
            for(int i = 0; i < 16; ++i)
            {
                a = mac(a, y0, x0); x1 = X[r0]; --r0; y1 = k1;                                  // 0345
                a = mac(a, y0, x0);                                                             // 0346
                a = mac(a, y1, x1); x0 = X[r1]; ++r1;                                           // 0347
                a = mac(a, -int64_t(x0), y1); x0 = X[r1]; --r1;                                 // 0348
                Y[r1] = limit(b); r1 += 2; a = mac(a, -int64_t(y0), x0);                        // 0349
                a = mac(a, -int64_t(y0), x0); x0 = X[r0]; ++r0; y0 = k2;                        // 034a
                b = mpy(x1, y0); y1 = k3;                                                       // 034b
                { const int32_t la = limit(a); X[r1] = la; --r1; y0 = la; a = fromWord(x0); }   // 034c
                b = mac(b, y1, y0); x0 = X[r0]; ++r0; y0 = k0;                                  // 034d
                b = asl(b, 2);                                                                  // 034e
            }
            r0r = r0; r1r = r1; r4r = r4; ar = a; br = b; x0r = x0; x1r = x1; y0r = y0; y1r = y1;
        }
        // P:$5a2..$5a6: the history words after a channel run
        static void afterRun(const int32_t* __restrict X, int32_t* __restrict Y, uint32_t& r0, uint32_t& r1, int64_t b,
                             int32_t& x0, int32_t& x1, int32_t& y0, int32_t& y1)
        {
            --r0; y0 = X[r0];
            --r0; y1 = X[r0];
            x1 = X[r1]; ++r1;
            x0 = X[r1]; --r1;
            Y[r1] = mm::limit(b);
        }
        // P:$5da..$5e3 / $5f1..$5fa: eight iterations of the two interleaved all-pass chains (n1 = n2 = 3, n4 = -2), plus the two final stores
        static void allpassRun(int32_t* __restrict X, const int32_t* __restrict Y, uint32_t& r1r, uint32_t& r2r, uint32_t& r4r,
                               int64_t& ar, int64_t& br, int32_t x0, int32_t x1, int32_t& y0r, int32_t& y1r)
        {
            using namespace mm;
            uint32_t r1 = r1r, r2 = r2r, r4 = r4r;
            int64_t a = ar, b = br;
            int32_t y0 = y0r, y1 = y1r;
            for(int i = 0; i < 8; ++i)
            {
                X[r1] = limit(a); r1 += 3; a = mpy(y0, x0); y1 = Y[r4]; ++r4;
                X[r2] = limit(b); r2 += 3; b = mpy(x0, y1);
                a = mac(a, y1, x1); y0 = Y[r4]; ++r4;
                X[r1] = y1; ++r1; b = mac(b, x1, y0);
                a = mac(a, x1, y0); y1 = Y[r4]; ++r4;
                X[r2] = y0; ++r2; b = mac(b, y1, x1);
                a = mac(a, x0, y1); y0 = Y[r4]; r4 = (r4 + 0xfffffe) & 0xffffff;
                b = mac(b, y0, x0); y0 = Y[r4]; ++r4;
            }
            X[r1] = limit(a); r1 += 3;
            X[r2] = limit(b); r2 += 3;
            r1r = r1; r2r = r2; r4r = r4; ar = a; br = b; y0r = y0; y1r = y1;
        }
        // The per-block coefficient ramps: `count` iterations of "y:(r)+ = a ; a += y0 * x0 ; y:(r)+n = b ; b += x0 * y1"
        static void rampPair(int32_t* __restrict Y, uint32_t& rr, int count, uint32_t n, int64_t& ar, int64_t& br, int32_t y0, int32_t x0, int32_t y1)
        {
            using namespace mm;
            uint32_t r = rr;
            int64_t a = ar, b = br;
            for(int i = 0; i < count; ++i)
            {
                Y[r] = limit(a); ++r; a = mac(a, y0, x0);
                Y[r] = limit(b); r += n; b = mac(b, x0, y1);
            }
            rr = r; ar = a; br = b;
        }
        // Eight iterations of the two-pointer ramp: "y:(ra)+n = a ; a += y0 * x0 ; y:(rb)+n = b ; b += x0 * y1"
        static void rampTwo(int32_t* __restrict Y, uint32_t& rar, uint32_t& rbr, uint32_t n, int64_t& ar, int64_t& br, int32_t y0, int32_t x0, int32_t y1)
        {
            using namespace mm;
            uint32_t ra = rar, rb = rbr;
            int64_t a = ar, b = br;
            for(int i = 0; i < 8; ++i)
            {
                Y[ra] = limit(a); ra += n; a = mac(a, y0, x0);
                Y[rb] = limit(b); rb += n; b = mac(b, x0, y1);
            }
            rar = ra; rbr = rb; ar = a; br = b;
        }
        // The down-sampler's 16-step ramp into the pair table: "y:(r4) = a ; a += y0 * x0 ; x:(r4)+ = b ; b += x0 * y1"
        static void rampLong(int32_t* __restrict X, int32_t* __restrict Y, uint32_t& rr, int64_t& ar, int64_t& br, int32_t y0, int32_t x0, int32_t y1)
        {
            using namespace mm;
            uint32_t r = rr;
            int64_t a = ar, b = br;
            for(int i = 0; i < 0x10; ++i)
            {
                Y[r] = limit(a); a = mac(a, y0, x0);
                X[r] = limit(b); ++r; b = mac(b, x0, y1);
            }
            rr = r; ar = a; br = b;
        }
        // P:$350..$364: one channel of the low-pass section: 16 iterations, two samples each, from x:(r0) into l:(r1), coefficients y:(r4) (n4 = -2)
        static void run350(int32_t* __restrict X, int32_t* __restrict Y, uint32_t& r0r, uint32_t& r1r, uint32_t& r4r,
                           int64_t& ar, int64_t& br, int32_t& x0r, int32_t& x1r, int32_t& y0r, int32_t& y1r)
        {
            using namespace mm;
            uint32_t r0 = r0r, r1 = r1r, r4 = r4r;
            int64_t a = ar, b = br;
            int32_t x0, x1, y0 = y0r, y1;
            x0 = X[r0]; ++r0; y1 = Y[r4]; ++r4;
            x1 = limit(b);
            for(int i = 0; i < 16; ++i)
            {
                b = asr(b, 4);
                b = mac(b, x0, y1); y1 = Y[r4]; ++r4;
                b = asl(b, 4);
                { const int32_t xa = limit(a); b = mac(b, y1, x1); x0 = xa; y0 = Y[r4]; r4 = (r4 + 0xfffffe) & 0xffffff; }
                { const int64_t olda = a; b = mac(b, -int64_t(y0), x0); storePairAt(X, Y, r1, olda); ++r1; }
                a = mac(a, x0, y1); x0 = X[r0]; ++r0; y1 = Y[r4]; ++r4;
                { const int32_t xb = limit(b); a = mac(a, x1, y0); x1 = xb; }
                b = asr(b, 4);
                b = mac(b, x0, y1); y1 = Y[r4]; ++r4;
                b = asl(b, 4);
                { const int32_t xa = limit(a); b = mac(b, y1, x1); x0 = xa; y0 = Y[r4]; ++r4; }
                { const int64_t olda = a; b = mac(b, -int64_t(y0), x0); storePairAt(X, Y, r1, olda); ++r1; }
                a = mac(a, x0, y1); x0 = X[r0]; ++r0; y1 = Y[r4]; ++r4;
                { const int32_t xb = limit(b); a = mac(a, x1, y0); x1 = xb; }
            }
            r0r = r0; r1r = r1; r4r = r4; ar = a; br = b; x0r = x0; x1r = x1; y0r = y0; y1r = y1;
        }
        // P:$365..$37b: one channel of the high-pass section: 16 iterations, two samples each, from x:(r0) into l:(r1), pair scratch at l:(r2),
        // coefficients y:(r4) (n4 = -2), the constant y:(r5). The pair scratch l:(r2) is written and read back within the iteration: the words
        // are stored as the original does and the read takes the stored values (r2 = 1 lies outside the block the loop writes).
        static void run365(int32_t* __restrict X, int32_t* __restrict Y, uint32_t& r0r, uint32_t& r1r, uint32_t r2, uint32_t& r4r, uint32_t r5,
                           int64_t& ar, int64_t& br, int32_t& x0r, int32_t& x1r, int32_t& y0r, int32_t& y1r)
        {
            using namespace mm;
            uint32_t r0 = r0r, r1 = r1r, r4 = r4r;
            int64_t a = ar, b = br;
            int32_t x0, x1, y0, y1;
            x1 = X[r0]; ++r0; y1 = Y[r4]; ++r4;
            x0 = X[r1]; y0 = Y[r5];
            for(int i = 0; i < 16; ++i)
            {
                for(int half = 0; half < 2; ++half)
                {
                    { const int32_t xb = limit(b); b = mac(b, -int64_t(y1), x1); x1 = xb; y1 = Y[r4]; ++r4; }
                    Pair scratch;
                    { const int64_t olda = a; a = mac(a, y0, x0); scratch = limitPairWords(olda); X[r2] = scratch.high; Y[r2] = sext24(scratch.low); }
                    a = asl(a, 7);
                    b = mac(b, y1, x1); x0 = scratch.high; y0 = Y[r4]; r4 = (r4 + (half == 0 ? 0xfffffeu : 1u)) & 0xffffff;
                    { const int64_t olda = a; b = mac(b, -int64_t(y0), x0); storePairAt(X, Y, r1, olda); ++r1; }
                    a = fromPair(scratch.high, scratch.low);
                    a = mac(a, x0, y1); x0 = X[r1]; y1 = Y[r4]; ++r4;
                    a = mac(a, x1, y0); x1 = X[r0]; ++r0; y0 = Y[r5];
                }
            }
            r0r = r0; r1r = r1; r4r = r4; ar = a; br = b; x0r = x0; x1r = x1; y0r = y0; y1r = y1;
        }
        // P:$7bc..: the drive's squared and linear products of the two 34-word blocks, into y:$b0.. and y:$70..
        static void driveSquare(const int32_t* __restrict X, int32_t* __restrict Y, uint32_t& r0r, uint32_t& r1r, uint32_t& r4r, uint32_t& r5r,
                                int64_t& ar, int64_t& br, int32_t& x0r, int32_t y0)
        {
            using namespace mm;
            uint32_t r0 = r0r, r1 = r1r, r4 = r4r, r5 = r5r;
            int64_t a = ar, b = br;
            int32_t x0 = x0r;
            for(int i = 0; i < 0x22; ++i)
            {
                { const int64_t olda = a; a = mpy(y0, x0); x0 = X[r1]; ++r1; Y[r4] = limit(olda); ++r4; }
                a = asl(a, 8);
                { const int64_t oldb = b; b = mpy(y0, x0); x0 = X[r0]; ++r0; Y[r5] = limit(oldb); ++r5; }
                b = asl(b, 8);
            }
            r0r = r0; r1r = r1; r4r = r4; r5r = r5; ar = a; br = b; x0r = x0;
        }
        // The products stored back into x:$b0.. and x:$70.. through the "up" scaling mode
        static void driveStore(int32_t* __restrict X, const int32_t* __restrict Y, uint32_t& r0r, uint32_t& r1r, uint32_t& r4r, uint32_t& r5r,
                               int64_t& ar, int64_t& br, int32_t x0, int32_t& y0r, int32_t& y1r)
        {
            using namespace mm;
            uint32_t r0 = r0r, r1 = r1r, r4 = r4r, r5 = r5r;
            int64_t a = ar, b = br;
            int32_t y0 = y0r, y1 = y1r;
            for(int i = 0; i < 0x22; ++i)
            {
                { const int64_t olda = a; a = mpy(y0, x0); X[r0] = limitUp(olda); ++r0; y0 = Y[r4]; ++r4; }
                { const int64_t oldb = b; b = mpy(x0, y1); X[r1] = limitUp(oldb); ++r1; y1 = Y[r5]; ++r5; }
            }
            r0r = r0; r1r = r1; r4r = r4; r5r = r5; ar = a; br = b; y0r = y0; y1r = y1;
        }
        // P:$7e4..$7f3: the crossfade of both blocks with the ramped pair y:(r4)+, 16 iterations of two samples per channel
        static void crossfade(int32_t* __restrict X, const int32_t* __restrict Y, uint32_t& r0r, uint32_t& r1r, uint32_t& r2r, uint32_t& r3r, uint32_t& r4r,
                              int64_t& ar, int64_t& br, int32_t& x0r, int32_t& x1r, int32_t& y0r, int32_t& y1r)
        {
            using namespace mm;
            uint32_t r0 = r0r, r1 = r1r, r2 = r2r, r3 = r3r, r4 = r4r;
            int64_t a = ar, b = br;
            int32_t x0 = x0r, x1 = x1r, y0 = y0r, y1 = y1r;
            for(int i = 0; i < 0x10; ++i)
            {
                { const int64_t olda = a; a = mac(a, x1, x0); y1 = limit(olda); X[r1] = y1; ++r1; }
                a = mac(a, -int64_t(y1), y0); x0 = X[r2]; ++r2;
                { const int64_t oldb = b; b = mac(b, x1, x0); y1 = limit(oldb); X[r3] = y1; ++r3; }
                b = mac(b, -int64_t(y1), y0); x0 = X[r0]; ++r0;
                { const int64_t olda = a; a = mac(a, x1, x0); y1 = limit(olda); X[r1] = y1; ++r1; }
                a = mac(a, -int64_t(y1), y0); x0 = X[r2]; ++r2;
                { const int64_t oldb = b; b = mac(b, x1, x0); y1 = limit(oldb); X[r3] = y1; ++r3; }
                b = mac(b, -int64_t(y1), y0); x0 = X[r0]; ++r0; y0 = Y[r4]; ++r4;
                x1 = Y[r4]; ++r4;
            }
            r0r = r0; r1r = r1; r2r = r2; r3r = r3; r4r = r4; ar = a; br = b; x0r = x0; x1r = x1; y0r = y0; y1r = y1;
        }
        // P:$37c..$389: two-channel rotation over 16 iterations, x:(r0) and x:(r2) in, x:(r1) and x:(r3) out, coefficients y:(r4)+n4 (n4 = 2)
        static void run37c(int32_t* __restrict X, const int32_t* __restrict Y, uint32_t& r0r, uint32_t& r1r, uint32_t& r2r, uint32_t& r3r, uint32_t& r4r,
                           int64_t& ar, int64_t& br, int32_t& x0r, int32_t& y0r, int32_t& y1r)
        {
            using namespace mm;
            uint32_t r0 = r0r, r1 = r1r, r2 = r2r, r3 = r3r, r4 = r4r;
            int64_t a = ar, b = br;
            int32_t x0, y0, y1 = y1r;
            x0 = X[r0]; ++r0; y0 = Y[r4]; r4 = (r4 + 2) & 0xffffff;
            for(int i = 0; i < 16; ++i)
            {
                { const int64_t olda = a; a = mac(a, y0, x0); y1 = limit(olda); X[r1] = y1; ++r1; }
                a = mac(a, -int64_t(y1), y0); x0 = X[r2]; ++r2;
                { const int64_t oldb = b; b = mac(b, y0, x0); y1 = limit(oldb); X[r3] = y1; ++r3; }
                b = mac(b, -int64_t(y1), y0); x0 = X[r0]; ++r0;
                { const int64_t olda = a; a = mac(a, y0, x0); y1 = limit(olda); X[r1] = y1; ++r1; }
                a = mac(a, -int64_t(y1), y0); x0 = X[r2]; ++r2;
                { const int64_t oldb = b; b = mac(b, y0, x0); y1 = limit(oldb); X[r3] = y1; ++r3; }
                b = mac(b, -int64_t(y1), y0); x0 = X[r0]; ++r0; y0 = Y[r4]; r4 = (r4 + 2) & 0xffffff;
            }
            X[r1] = limit(a); ++r1;
            X[r3] = limit(b); ++r3;
            r0r = r0; r1r = r1; r2r = r2; r3r = r3; r4r = r4; ar = a; br = b; x0r = x0; y0r = y0; y1r = y1;
        }
        // P:$821..$828: the decimating filter, 16 outputs to x:(r2)+, with the history read through n0 (= -3)
        static void decimate(int32_t* __restrict X, uint32_t& r0r, uint32_t& r2r, int64_t& ar, int64_t& br, int32_t& x0r, int32_t x1, int32_t y0, int32_t y1)
        {
            using namespace mm;
            uint32_t r0 = r0r, r2 = r2r;
            int64_t a = ar, b = br;
            int32_t x0 = x0r;
            for(int i = 0; i < 16; ++i)
            {
                a = mpy(x1, x0); x0 = X[r0]; ++r0;
                a = mac(a, y0, x0); x0 = X[r0]; ++r0;
                a = mac(a, x0, y1); x0 = X[r0]; ++r0;
                a = mac(a, x0, y1); x0 = X[r0]; ++r0;
                a = mac(a, y0, x0); x0 = X[r0]; r0 = (r0 + 0xfffffd) & 0xffffff;
                a = mac(a, x1, x0); X[r2] = limit(b); ++r2;
                b = a; x0 = X[r0]; ++r0;
            }
            X[r2] = limit(a); ++r2;
            r0r = r0; r2r = r2; ar = a; br = b; x0r = x0;
        }
        // P:$38a..$396: 16 iterations over the pair table at l:(r4), x:(r0) and x:(r2) in, x:(r1) and x:(r3) out
        static void run38a(int32_t* __restrict X, const int32_t* __restrict Y, uint32_t& r0r, uint32_t& r1r, uint32_t& r2r, uint32_t& r3r, uint32_t& r4r,
                           int64_t& ar, int64_t& br, int32_t& x0r, int32_t& x1r, int32_t& y0r)
        {
            using namespace mm;
            uint32_t r0 = r0r, r1 = r1r, r2 = r2r, r3 = r3r, r4 = r4r;
            int64_t a = ar, b = br;
            int32_t x0 = x0r, x1 = x1r, y0;
            y0 = X[r0]; ++r0;
            for(int i = 0; i < 16; ++i)
            {
                x1 = X[r4]; x0 = Y[r4]; ++r4;
                { const int64_t olda = a; a = mac(a, -int64_t(y0), x0); y0 = limit(olda); X[r1] = y0; ++r1; }
                a = mac(a, -int64_t(x1), y0); y0 = X[r0];
                a = mac(a, y0, x0); y0 = X[r2]; ++r2;
                { const int64_t oldb = b; b = mac(b, -int64_t(y0), x0); y0 = limit(oldb); X[r3] = y0; ++r3; }
                b = mac(b, -int64_t(x1), y0); y0 = X[r2];
                b = mac(b, y0, x0); y0 = X[r0]; ++r0;
            }
            X[r1] = limit(a); ++r1;
            X[r3] = limit(b); ++r3;
            r0r = r0; r1r = r1; r2r = r2; r3r = r3; r4r = r4; ar = a; br = b; x0r = x0; x1r = x1; y0r = y0;
        }
    };
}
