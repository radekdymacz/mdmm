#pragma once
// FX-RINGMOD (descriptor 17, engine id 83; P:$14789e init, $1478c6 trigger = rts, $1478c7..$147ab6 render, shared sections $147ab7..$147b25): a ring modulator.
// The carrier is a band-limited square wave of the track's pitch (the SWAVE step machinery: the times of the steps from the pitch increment, the polyphase step
// responses added into the 64-word ring of the record, a leaky integrator, a pitch-tracked smoother crossfaded by WAVE, a DC blocker) and a sine of the same pitch;
// WAVE crossfades the two, EXT adds the external audio input, the input block (scaled by INP squared) goes with the carrier through two chains of four all-pass
// sections (the polyphase halves of the shared filter) and MIX blends the result. Recovered from the Monomachine OS 1.32B routine in the DSP56300 interpreter;
// independent code (docs/MACHINES.md (Monomachine FX machines and the bus model (review record))). Knobs WAVE EXT - MIX - - - INP = Y(+4..+0xb). The phase increment the dispatcher's pitch stage forms arrives in the
// accumulator, here FxContext::increment.
//
// The routine keeps its work lists in the processor's low memory and its filter states in the record, addressed through the same pointer registers, so the model
// keeps one address space: the scratch words (X and Y 0..0x1ff) and the record at its DSP address Mem::rb. The external audio input is the 64-word ring the routine
// reads through Y(+0x11): the caller preloads it into the scratch words 0x100..0x13f (FxContext::external).
#include "fnaMmDecimatorFloat.h"
#include "fnaMmFx.h"
#include "fnaMmFxRom.h"
#include "fnaMmSwaveCore.h"
#include "fnaMmSwaveRom.h"
#include "fnaMmSineTable.h"
#include "romTables/mmSwaveStep.h"

namespace fna::mm
{
    struct FxRingmod
    {
        using Snapshot = void (*)(int stage, const swave::Scratch& s, const Record& r);
        static inline Snapshot snapshot = nullptr;
        static inline const swave::Scratch* debugScratch = nullptr;   // the scratch the routine starts with (private gates); null: zeros

        static inline int stageBase = 0;   // debug: the stage number the chain's sections report from (0: none)
        static inline uint32_t dmaAddress = 0;   // the receive DMA address register init reads (the interpreter reads 0)

        // One address space: scratch below 0x200, the record at rb.
        struct Mem
        {
            static constexpr uint32_t rb = 0x528;
            Record& r; swave::Scratch& s; int32_t junk = 0;
            int32_t& x(uint32_t a) { a &= 0xffffff; if(a >= rb + Record::first && a < rb + Record::first + Record::count) return r.x(int(a) - int(rb)); if(a < 0x200) return s.x[a]; junk = 0; return junk; }
            int32_t& y(uint32_t a) { a &= 0xffffff; if(a >= rb + Record::first && a < rb + Record::first + Record::count) return r.y(int(a) - int(rb)); if(a < 0x200) return s.y[a]; junk = 0; return junk; }
            [[nodiscard]] Acc pairAt(const uint32_t a) { return fromPair(x(a), uint32_t(y(a)) & 0xffffff); }
            void putPair(const uint32_t a, const Acc v) { const Pair p = limitPairWords(v); x(a) = p.high; y(a) = wrap24(p.low); }
        };

        struct Rom
        {
            const FxRomReader& f; const int32_t* sine; const SwaveRom* swave;
            [[nodiscard]] int32_t x(const uint32_t a) const { const uint32_t w = a & 0xffffff; if(w >= 0x14a000 && w < 0x14c000 && sine != nullptr) return sine[w - 0x14a000]; return f.x(w); }
            [[nodiscard]] int32_t y(const uint32_t a) const
            {
                if(swave != nullptr) return swave->y(a);   // the step table of the engine's table source
                namespace t = fna::romTables;
                if(a >= t::mmSwaveStepBase && a - t::mmSwaveStepBase < t::mmSwaveStepCount) return t::mmSwaveStep[a - t::mmSwaveStepBase];
                return 0;
            }
        };

        static void init(Record& r, const int = 0)
        {
            r.y(0xe) = 1;                                        // x0 on entry: the dispatcher's 1
            r.x(0x55) = 0; r.y(0x55) = 0;
            r.x(0x57) = 0;
            for(int i = 0; i < 0x30; ++i) r.x(0x58 + i) = 0;
            for(int i = 0; i < 0x41; ++i) { r.x(0x14 + i) = 0; r.y(0x14 + i) = 0; }
            r.x(0x56) = 0x88; r.y(0x56) = 0x80; r.x(0x11) = 0x80;
            int32_t a = int32_t(dmaAddress & 0xfffffe) - 0x22;
            if(a < 0x100) a += 0x40;
            r.y(0x11) = a;
        }
        static void trigger(Record&) {}
        static bool junkWord(const bool, const int) { return false; }

        // ---- the four all-pass sections: the shared routines P:$147ae1 (A) and P:$147b03 (B) -------------------------------------------------------------
        struct Regs { Acc a = 0, b = 0; int32_t x0 = 0, x1 = 0, y0 = 0, y1 = 0; uint32_t r7 = 0; };

        static void sectionA(Mem& m, Regs& g, uint32_t& r2, uint32_t& r3)
        {
            uint32_t r4 = uint32_t(m.y(g.r7)) & 0xffffff; g.r7 = advance(g.r7, 1, 1);
            uint32_t r5 = uint32_t(m.y(g.r7)) & 0xffffff; g.r7 = advance(g.r7, 1, 1);
            uint32_t r0 = r4, r1 = r5;
            g.a = m.pairAt(r2++); g.b = m.pairAt(r2++);
            m.putPair(r4, g.a); ++r4; m.putPair(r4, g.b); --r4;
            g.x1 = a1(g.b);
            g.a = m.pairAt(r2++); g.b = m.pairAt(r2++);
            m.putPair(r5, g.b); --r5; m.putPair(r5, g.a);
            g.a = fromWord(m.y(r4)); ++r4;
            for(int i = 0; i < 16; ++i)
            {
                { const Acc na = mac(g.a, -g.x1, g.x0); g.y0 = m.y(r4); ++r4; g.a = na; }
                { const Acc ob = g.b; g.a = mac(g.a, g.y0, g.x0); m.x(r1) = limit(ob); --r1; g.y0 = m.y(r4); --r4; }
                { g.a = mac(g.a, g.y1, g.y0); g.y0 = m.x(r0); r0 += 2; }
                { const Acc ob = g.b; g.a = mac(g.a, -g.y1, g.y0); g.x1 = limit(ob); g.b = fromWord(m.y(r5)); ++r5; }
                { g.b = mac(g.b, -g.x1, g.x0); g.y0 = m.y(r5); ++r5; }
                { const Acc oa = g.a; g.b = mac(g.b, g.y0, g.x0); m.x(r0) = limit(oa); --r0; g.y0 = m.y(r5); --r5; }
                { g.b = mac(g.b, g.y1, g.y0); g.y0 = m.x(r1); r1 += 2; }
                { const Acc oa = g.a; g.b = mac(g.b, -g.y1, g.y0); g.x1 = limit(oa); g.a = fromWord(m.y(r4)); ++r4; }
            }
            g.a = m.pairAt(r0); ++r0;
            m.x(r1) = limit(g.b); --r1;
            g.b = m.pairAt(r0); ++r0;
            m.putPair(r3++, g.a); m.putPair(r3++, g.b);
            g.a = m.pairAt(r1); ++r1; g.b = m.pairAt(r1);
            m.putPair(r3++, g.a); m.putPair(r3++, g.b);
        }

        static void sectionB(Mem& m, Regs& g, uint32_t& r2, uint32_t& r3)
        {
            uint32_t r0 = uint32_t(m.y(g.r7)) & 0xffffff; g.r7 = advance(g.r7, 1, 1);
            uint32_t r1 = uint32_t(m.y(g.r7)) & 0xffffff; g.r7 = advance(g.r7, 1, 1);
            uint32_t r4 = r0, r5 = r1;
            g.a = m.pairAt(r2++); g.b = m.pairAt(r2++);
            m.putPair(r0, g.a); ++r0; m.putPair(r0, g.b); --r0;
            g.y0 = sext24(a0(g.b));
            g.a = m.pairAt(r2++); g.b = m.pairAt(r2++);
            m.putPair(r1, g.b); --r1; m.putPair(r1, g.a);
            g.b = fromWord(sext24(a0(g.b)));
            g.a = fromWord(m.x(r0)); ++r0;
            for(int i = 0; i < 16; ++i)
            {
                { const Acc na = mac(g.a, -g.y1, g.y0); g.x0 = m.x(r0); ++r0; g.a = na; }
                { const Acc ob = g.b; g.a = mac(g.a, g.x0, g.y1); g.x0 = m.x(r0); --r0; m.y(r5) = limit(ob); --r5; }
                { g.a = mac(g.a, g.x1, g.x0); g.x0 = m.y(r4); r4 += 2; }
                { const Acc ob = g.b; g.a = mac(g.a, -g.x1, g.x0); g.b = fromWord(m.x(r1)); ++r1; g.y0 = limit(ob); }
                { g.b = mac(g.b, -g.y1, g.y0); g.x0 = m.x(r1); ++r1; }
                { const Acc oa = g.a; g.b = mac(g.b, g.x0, g.y1); g.x0 = m.x(r1); --r1; m.y(r4) = limit(oa); --r4; }
                { g.b = mac(g.b, g.x1, g.x0); g.x0 = m.y(r5); r5 += 2; }
                { const Acc oa = g.a; g.b = mac(g.b, -g.x1, g.x0); g.a = fromWord(m.x(r0)); ++r0; g.y0 = limit(oa); }
            }
            g.a = m.pairAt(r4); ++r4;
            m.y(r5) = limit(g.b); --r5;
            g.b = m.pairAt(r4); ++r4;
            m.putPair(r3++, g.a); m.putPair(r3++, g.b);
            g.a = m.pairAt(r5); ++r5; g.b = m.pairAt(r5);
            m.putPair(r3++, g.a); m.putPair(r3++, g.b);
        }

        // P:$147ab7: the four sections of one chain, the state pairs read from r2 and written back to r3 (16 pairs).
        static void chain(Mem& m, Regs& g, uint32_t r2, uint32_t r3)
        {
            g.x0 = 0x349cf2; g.y1 = sext24(0xd31fd6); sectionA(m, g, r2, r3);
            if(snapshot && stageBase) snapshot(stageBase + 1, m.s, m.r);
            g.y1 = 0x568ef0; g.x1 = 0x1dafa8; sectionB(m, g, r2, r3);
            if(snapshot && stageBase) snapshot(stageBase + 2, m.s, m.r);
            g.x0 = 0x0075b6; g.y1 = 0x188629; sectionA(m, g, r2, r3);
            if(snapshot && stageBase) snapshot(stageBase + 3, m.s, m.r);
            g.y1 = sext24(0xb39915); g.x1 = 0x170fca; sectionB(m, g, r2, r3);
        }

        // P:$147ad4: `count` x two words from X (r2 = the record) to Y (r4), then the same count from Y (r5) to X (r3).
        static void copy(Mem& m, Regs& g, uint32_t r2, uint32_t r3, uint32_t r4, uint32_t r5, const int count)
        {
            g.a = fromWord(m.x(r2)); ++r2; g.b = fromWord(m.x(r2)); ++r2;
            for(int i = 0; i < count; ++i)
            {
                { const Acc oa = g.a; g.a = fromWord(m.x(r2)); ++r2; m.y(r4) = limit(oa); ++r4; }
                { const Acc ob = g.b; g.b = fromWord(m.x(r2)); ++r2; m.y(r4) = limit(ob); ++r4; }
            }
            g.a = fromWord(m.y(r5)); ++r5; g.b = fromWord(m.y(r5)); ++r5;
            for(int i = 0; i < count; ++i)
            {
                { const Acc oa = g.a; m.x(r3) = limit(oa); ++r3; g.a = fromWord(m.y(r5)); ++r5; }
                { const Acc ob = g.b; m.x(r3) = limit(ob); ++r3; g.b = fromWord(m.y(r5)); ++r5; }
            }
        }

        // ---- the two all-pass chains in float (the product path): each chain is four second-order all-pass sections, H(z) = (d + c z^-1 + z^-2) / (1 + c z^-1 + d z^-2),
        // alternating sections A (c = x0, d = y1) and B (c = y1, d = x1) of the transliteration (read off the routines' multiply order and confirmed by fitting the
        // impulse responses: the cascade of the four against the integer chain on random lists is 114 dB under the signal, the 24-bit rounding). The lists are the
        // 16 samples of the right channel at Y:$98.. and the 16 of the left at Y:$aa.. (the heads at $96 / $97 / $a8 / $a9 carry the sections' state words in the
        // original and are never read as signal downstream); the section outputs are limited like the original's. States are floats in Record::fs, 16 a chain.
        struct AllPass { float c, d; };
        static constexpr AllPass allPass[4] = {{float(0x349cf2) / 8388608.0f, float(int32_t(0xd31fd6) - 0x1000000) / 8388608.0f},
                                               {float(0x568ef0) / 8388608.0f, float(0x1dafa8) / 8388608.0f},
                                               {float(0x0075b6) / 8388608.0f, float(0x188629) / 8388608.0f},
                                               {float(int32_t(0xb39915) - 0x1000000) / 8388608.0f, float(0x170fca) / 8388608.0f}};
        static void chainFloat(swave::Scratch& S, Record& r, const size_t base)
        {
            FNA_MM_FLOAT_FAST
            constexpr float kW = 1.0f / 8388608.0f, kHi = 8388607.0f / 8388608.0f, kTiny = 1.0f / 16777216.0f;
            float* st = &r.fs[base];   // [channel][section][s1, s2]
            float u[16], v[16];
            for(size_t k = 0; k < 16; ++k) { u[k] = float(S.y[0x98 + k]) * kW; v[k] = float(S.y[0xaa + k]) * kW; }
            float s1u[4], s2u[4], s1v[4], s2v[4];
            for(size_t s = 0; s < 4; ++s) { s1u[s] = st[2 * s]; s2u[s] = st[2 * s + 1]; s1v[s] = st[8 + 2 * s]; s2v[s] = st[8 + 2 * s + 1]; }
            for(size_t k = 0; k < 16; ++k)
            {
                float a = u[k], b = v[k];
                for(size_t s = 0; s < 4; ++s)
                {
                    const float c = allPass[s].c, d = allPass[s].d;
                    const float ya = d * a + s1u[s], yb = d * b + s1v[s];
                    s1u[s] = c * (a - ya) + s2u[s]; s1v[s] = c * (b - yb) + s2v[s];
                    s2u[s] = a - d * ya; s2v[s] = b - d * yb;
                    a = ya < -1.0f ? -1.0f : (ya > kHi ? kHi : ya);
                    b = yb < -1.0f ? -1.0f : (yb > kHi ? kHi : yb);
                }
                u[k] = a; v[k] = b;
            }
            // flush tiny states (no denormal tails; a tail ends where the 24-bit words end it)
            for(size_t s = 0; s < 4; ++s)
            {
                st[2 * s] = std::fabs(s1u[s]) < kTiny ? 0.0f : s1u[s]; st[2 * s + 1] = std::fabs(s2u[s]) < kTiny ? 0.0f : s2u[s];
                st[8 + 2 * s] = std::fabs(s1v[s]) < kTiny ? 0.0f : s1v[s]; st[8 + 2 * s + 1] = std::fabs(s2v[s]) < kTiny ? 0.0f : s2v[s];
            }
            for(size_t k = 0; k < 16; ++k) { S.y[0x98 + k] = floatToWord(u[k]); S.y[0xaa + k] = floatToWord(v[k]); }
        }

        static void render(Record& r, const FxContext& ctx, const int32_t* in, int32_t* out) { renderT<false>(r, ctx, in, out); }

        template<bool Float>
        static void renderT(Record& r, const FxContext& ctx, const int32_t* in, int32_t* out)
        {
            swave::Scratch S;
            if(debugScratch != nullptr) S = *debugScratch;
            else if(ctx.external != nullptr) for(int i = 0; i < 64; ++i) S.x[0x100 + size_t(i)] = ctx.external[i];
            Mem m{r, S};
            const FxRomReader& fx = ctx.rom != nullptr ? *ctx.rom : FxRomReader::original();
            const Rom rom{fx, ctx.sine, ctx.swave};
            Regs g;

            // ---- the increment and the period ----
            r.x(-0x19) = 0;
            S.putPair(0xff, ctx.increment);
            {
                Acc a = S.pairAt(0xff);
                if(swave::geAcc(a, fromWord(0x4074))) a = fromWord(0x4074);
                Acc b = fromWord(clb(a));
                a = normf(a1(b), a);
                const int32_t x0 = limit(a);
                if constexpr(Float) a = fromWord(swave::periodQuotient(x0));
                else
                {
                    a = fromWord(0x2b1100);
                    bool carry = false;
                    for(int i = 0; i < 24; ++i) a = swave::divStep(a, x0, carry);
                    a = fromWord(sext24(a0(a)));
                }
                b = wrap56(b + fromWord(0x1d));
                a = normf(a1(b), a);
                S.putPair(0xfd, a);
            }
            if(snapshot) snapshot(1, S, r);   // P:$1478e1

            // ---- the sine's phase list: 17 positions at X/Y:$7f.. ----
            {
                Acc b = r.pair(0x55); b = asl(b, 1); b = asl(b, 8);
                const int32_t y1 = S.x[0xff]; const int32_t y0 = S.y[0xff];
                const int32_t x0c = 0x17c6f9;
                Acc a = dmacSS(mpysu(x0c, y0), x0c, y1);
                const int32_t py1 = a1(b);
                b = r.pair(0x10);
                r.putPairRaw(0x10, a);
                a = asr(wrap56(a - b), 4);
                S.putPair(0xfc, b);
                b = asl(b, 10);
                S.putPair(0xfb, a);
                const int32_t x1 = a1(b);
                b = mpy(py1, x1); b = asl(b, 4);
                if(fromWord(r.y(0x56)) == fromWord(0x80)) b = wrap56(b + fromWord(0x1000));
                b = wrap56(b - fromWord(0x800));
                b = andHigh(b, 0x1fff);
                b = wrap56(b - fromWord(0x1fff));
                b = wrap56(-b);
                b = wrap56(b + fromWord(0x14a000));
                a = fromPair(r.y(0xe), uint32_t(r.y(0xf)) & 0xffffff);
                r.y(0xe) = a1(b); r.y(0xf) = wrap24(a0(b));
                b = a;
                a = S.pairAt(0xfc);
                uint32_t r1 = 0x7f;
                for(int i = 0; i < 16; ++i)
                {
                    S.putPair(r1++, b);
                    b = wrap56(b + a); b = andHigh(b, 0x1fff); b = wrap56(b + fromWord(0x14a000));
                }
                S.putPair(r1++, b);
                g.a = a; g.b = b;
            }
            if(snapshot) snapshot(2, S, r);   // P:$14791e

            // ---- the sine: linear interpolation of 16 samples into Y:$63.. ----
            {
                Acc a = g.a, b = g.b;
                uint32_t r1 = 0x80, r4 = 0x80, r5 = 0x63;
                uint32_t r2 = uint32_t(S.x[r1++]) & 0xffffff;
                int32_t y0 = S.y[r4++];
                int32_t x1 = rom.x(r2); r2 = advance(r2, 1, 0x1fff);
                uint32_t r3 = uint32_t(S.x[r1++]) & 0xffffff;
                int32_t x0 = 0;
                for(int i = 0; i < 8; ++i)
                {
                    a = mpysu(-x1, y0);
                    { const Acc ob = b; x0 = rom.x(r2); S.y[r5++] = limit(ob); a = wrap56(a + fromWord(x1)); }
                    { a = wrap56(a + fromWord(x1)); r2 = uint32_t(S.x[r1++]) & 0xffffff; }
                    a = macsu(a, x0, y0);
                    { a = asr(a, 1); x1 = rom.x(r3); r3 = advance(r3, 1, 0x1fff); y0 = S.y[r4++]; }
                    b = mpysu(-x1, y0);
                    { x0 = rom.x(r3); S.y[r5++] = limit(a); b = wrap56(b + fromWord(x1)); }
                    { b = wrap56(b + fromWord(x1)); r3 = uint32_t(S.x[r1++]) & 0xffffff; }
                    b = macsu(b, x0, y0);
                    { b = asr(b, 1); x1 = rom.x(r2); r2 = advance(r2, 1, 0x1fff); y0 = S.y[r4++]; }
                }
                S.y[r5++] = limit(b);
            }
            if(snapshot) snapshot(3, S, r);   // P:$14793b

            // ---- the previous increment's ratio rescales the step timer (X/Y(+0x55)) ----
            {
                Acc a = fromPair(r.x(0x12), uint32_t(r.y(0x12)) & 0xffffff);
                r.x(0x12) = S.x[0xff]; r.y(0x12) = S.y[0xff];
                a = asl(a, 8);
                const int32_t py1 = S.x[0xfd], py0 = S.y[0xfd];
                int32_t x0 = limit(a);
                a = dmacSS(mpysu(x0, py0), x0, py1);
                Acc b = fromWord(clb(a));
                a = normf(a1(b), a);
                b = wrap56(-b);
                b = wrap56(b - fromWord(0x17));
                x0 = limit(a);
                const int32_t ty1 = r.x(0x55), ty0 = r.y(0x55);
                a = dmacSS(mpysu(x0, ty0), x0, ty1);
                x0 = 0x5f1be3;
                const int32_t hy1 = a1(a), hy0 = sext24(a0(a));
                a = dmacSS(mpysu(x0, hy0), x0, hy1);
                a = normf(a1(b), a);
                r.x(0x55) = a1(a); r.y(0x55) = wrap24(a0(a));
            }
            if(snapshot) snapshot(4, S, r);   // P:$14795e

            // ---- the times of the carrier's steps (P:$3d3): a square, half the period each way ----
            int eventWords = 0;
            {
                Acc a = asr(S.pairAt(0xfd), 1);
                S.putPair(0x80, a); S.putPair(0x81, a);
                uint32_t r0 = uint32_t(r.x(0x11)) & 0xffffff;
                Acc b = r.pair(0x55);
                int w = 0;
                while(b <= fromWord(0x10))
                {
                    if(w >= swave::maxEventWords) { b = fromWord(0x11); break; }
                    const Acc scaled = mpysu(0x10, int32_t(a0(b)));
                    const Acc period = fromPair(S.x[r0], uint32_t(S.y[r0]) & 0xffffff); r0 = advance(r0, 1, 1);
                    S.x[w++] = a1(b);
                    b = wrap56(b + period);
                    S.putPair(uint32_t(w++), scaled);
                }
                S.x[size_t(w)] = w;
                eventWords = w;
                b = wrap56(b - fromWord(0x10));
                r.x(0x11) = int32_t(r0); r.putPairRaw(0x55, b);
            }
            if(snapshot) snapshot(5, S, r);   // P:$147979

            // ---- the steps into the ring ----
            S.y[0x80] = 0x5ae148; S.y[0x81] = sext24(0xa51eb8);
            const int oldWrite = r.x(0x56);
            int write = oldWrite + 0x10;
            if(write == 0x98) write -= 0x40;
            const uint32_t ampPointer = uint32_t(r.y(0x56)) & 0xffffff;
            r.x(0x56) = write;
            for(int i = 0; i < 16; ++i) r.x(oldWrite + i) = 0;
            S.eventWords = eventWords;
            {
                int amp = int(ampPointer & 1);
                swave::accumulateSteps(r, S, rom, write - swave::ringBase, amp);
                r.y(0x56) = int32_t((ampPointer & ~1u) | uint32_t(amp));
            }
            if(snapshot) snapshot(6, S, r);   // P:$14799a

            // ---- the leaky integrator over the new ring window, into X:$f..$1f ----
            {
                const int32_t x1 = 0x2ccccd, y1 = 0x54;
                int p = write; uint32_t r1 = 0xf;
                Acc a = fromWord(r.y(0xc));
                int32_t x0 = r.x(p++), y0 = 0;
                for(int i = 0; i < 16; ++i)
                {
                    { const Acc oa = a; a = mac(a, x1, x0); S.x[r1++] = limit(oa); y0 = limit(oa); }
                    { a = mac(a, -y1, y0); x0 = r.x(p++); }
                }
                r.y(0xc) = limit(a);
                S.x[r1++] = limit(a);
            }
            if(snapshot) snapshot(7, S, r);   // P:$1479ad

            // ---- a pitch-tracked smoother crossfaded with the integrator by WAVE ----
            {
                Acc a = mpy(0x15555, r.x(-0x27)); a = wrap56(a - fromWord(2)); if(a < 0) a = 0;
                if(swave::geAcc(a, fromWord(0xff))) a = fromWord(0xff);
                const int32_t y1 = r.y(0x13);
                const uint32_t r2 = uint32_t(limit(a)) & 0xffffff;
                uint32_t r1 = 0xf, r0 = 0xf;
                int32_t x0 = rom.x(0x143d06 + r2);
                r.y(0x13) = x0;
                Acc b = fromWord(r.y(4));
                b = wrap56(b - fromWord(0x400000)); if(b < 0) b = 0;
                b = asl(b, 1);
                x0 = limit(b);
                b = wrap56(fromWord(0x7fffff) - fromWord(x0));
                a = mpy(0x19999a, x0);
                const int32_t x1 = limit(b); x0 = limit(a);
                a = fromWord(r.y(0xd));
                int32_t y0 = S.x[r0++];
                for(int i = 0; i < 16; ++i)
                {
                    { const Acc oa = a, ob = b; a = mac(a, y1, y0); S.x[r1++] = limit(ob); y0 = limit(oa); }
                    a = mac(a, -y1, y0);
                    { b = mpy(x1, y0); y0 = S.x[r0++]; }
                    b = mac(b, x0, y0);
                }
                r.y(0xd) = limit(a);
                S.x[r1++] = limit(b);
            }
            if(snapshot) snapshot(8, S, r);   // P:$1479d6

            // ---- the DC blocker, into Y:$10..$1f ----
            {
                Acc a = mpy(0x80000, r.x(-0x27)); a = wrap56(a + fromWord(-0x80)); if(a < 0) a = 0;
                if(swave::gtAcc(a, fromWord(0x63f))) a = fromWord(0x63f);
                const uint32_t r2 = uint32_t(r.x(0x13)) & 0xffffff;
                r.x(0x13) = limit(a);
                a = fromWord(0x7fffff);
                const int32_t x1 = rom.x(0x1435c6 + r2);
                int32_t x0 = limit(a);
                a = wrap56(a - fromWord(x1));
                a = wrap56(a + fromWord(x0));
                a = asr(a, 1);
                uint32_t r0 = 0x10, r1 = 0x10;
                const int32_t y1 = limit(a);
                a = fromWord(r.x(0x57)); x0 = r.y(0x57);
                Acc b = asl(a, 4);
                int32_t y0 = 0;
                for(int i = 0; i < 16; ++i)
                {
                    { const Acc oa = a; const int32_t ox0 = x0; a = mac(a, -ox0, y1); x0 = S.x[r0++]; y0 = limit(oa); }
                    a = mac(a, x0, y1);
                    { const Acc ob = b; a = mac(a, -x1, y0); S.y[r1++] = limit(ob); }
                    b = asl(a, 4);
                }
                r.y(0x57) = x0; r.x(0x57) = limit(a);
                g.a = a; g.b = b;
            }
            if(snapshot) snapshot(9, S, r);   // P:$1479fd

            // ---- the mix: sine and carrier by WAVE, the external ring by EXT ----
            {
                uint32_t r0 = uint32_t(r.y(0x11)) & 0xffffff;
                Acc b = fromWord(r.y(4)); b = asl(b, 1);
                Acc a = fromWord(0x7f0000);
                const int32_t y0i = limit(b);
                b = a;
                const int32_t y1 = r.y(5);
                a = wrap56(a - fromWord(y1));
                b = wrap56(b - fromWord(y0i));
                const int32_t x1i = limit(a);
                int32_t x0 = limit(b);
                b = mpy(x1i, y0i);
                a = mpy(x1i, x0);
                S.x[0] = limit(a); S.x[1] = limit(b);
                uint32_t r2 = 0, r4 = 0x64, r5 = 0x3e, r7 = 0x10;
                x0 = S.x[r2]; r2 = advance(r2, 1, 1);
                int32_t py0 = S.y[r4++];
                int32_t x1 = S.y[r7++];
                for(int i = 0; i < 16; ++i)
                {
                    { const Acc oa = a; a = mpy(py0, x0); x0 = S.x[r2]; r2 = advance(r2, 1, 1); S.y[r5++] = limit(oa); }
                    { const Acc ob = b; a = mac(a, x1, x0); x0 = S.x[r0 & 0x1ff]; r0 = advance(r0, 1, 0x3f); S.y[r5++] = limit(ob); }
                    { b = a; x1 = S.y[r7++]; }
                    { a = mac(a, x0, y1); x0 = S.x[r0 & 0x1ff]; r0 = advance(r0, 1, 0x3f); }
                    { b = mac(b, x0, y1); x0 = S.x[r2]; r2 = advance(r2, 1, 1); py0 = S.y[r4++]; }
                }
                S.y[r5++] = limit(a); S.y[r5++] = limit(b);
                r.y(0x11) = int32_t(r0);
                g.a = a; g.b = b; g.x0 = x0; g.x1 = x1; g.y0 = py0; g.y1 = y1;
            }
            if(snapshot) snapshot(10, S, r);   // P:$147a24

            // ---- the input, scaled by INP squared, into the planar lists ----
            {
                const int32_t x0 = r.y(0xb);
                Acc a = mpy(x0, x0), b = g.b;
                const int32_t gain = limit(a);
                uint32_t r0 = 0, r4 = 0x72, r1 = 0x97, r2 = 0xaa;
                int32_t x1 = in[r0++];
                for(int i = 0; i < 16; ++i)
                {
                    { const Acc oa = a; a = mpy(x1, gain); x1 = r0 < 32 ? in[r0] : 0; ++r0; S.y[r4++] = limit(oa); }
                    { S.y[r1++] = limit(b); }
                    a = asl(a, 2);
                    { const Acc ob = b; b = mpy(x1, gain); x1 = r0 < 32 ? in[r0] : 0; ++r0; S.y[r4++] = limit(ob); }
                    { S.y[r2++] = limit(a); }
                    b = asl(b, 2);
                }
                S.y[r4++] = limit(a); S.y[r1++] = limit(b); S.y[r4++] = limit(b);
                g.a = a; g.b = b;
            }
            if(snapshot) snapshot(11, S, r);   // P:$147a3f

            // ---- chain 1 (state at r+0x34), then the copy through the record's X block (r+0x44) ----
            S.y[0] = 0x96; S.y[1] = 0xa9;
            g.r7 = 0;
            if constexpr(Float) chainFloat(S, r, 0);
            else
            {
                stageBase = 20;
                chain(m, g, Mem::rb + 0x34, Mem::rb + 0x34);
                stageBase = 0;
            }
            if(snapshot) snapshot(12, S, r);  // P:$147a4d
            copy(m, g, Mem::rb + 0x44, Mem::rb + 0x44, 0x64, 0x84, 8);
            if(snapshot) snapshot(13, S, r);  // P:$147a55

            // ---- the dry / wet mix of the two lists ----
            {
                uint32_t r0 = 0x10, r1 = 0xd, r4 = 0x40;
                const Acc mixAcc = fromWord(r.y(7));
                const int32_t mixFull = limit(mixAcc);
                Acc a = asr(mixAcc, 1);
                int32_t py0 = r.y(0x54), py1 = r.x(0x54);
                const int32_t x0 = limit(a);
                const int32_t x1 = mixFull;
                Acc b = g.b;
                py0 = r.y(0x54);
                for(int i = 0; i < 16; ++i)
                {
                    { const Acc ob = b; b = mpy(py0, x0); S.x[r1] = limit(ob); r1 += 2; py0 = S.y[r4++]; }
                    b = mac(b, py0, x0);
                    { const Acc oa = a; a = mpy(x1, py0); S.x[r1] = limit(oa); r1 += 2; }
                    { const Acc ob = b; b = mpy(x0, py1); S.x[r0] = limit(ob); r0 += 2; py1 = S.y[r4++]; }
                    b = mac(b, x0, py1);
                    { const Acc oa = a; a = mpy(py1, x1); S.x[r0] = limit(oa); r0 += 2; }
                }
                r.y(0x54) = py0; r.x(0x54) = py1;
                S.x[r1] = limit(b); r1 += 2;
                S.x[r1++] = limit(a);
                g.a = a; g.b = b; g.x0 = x0; g.x1 = x1; g.y0 = py0; g.y1 = py1;
            }
            if(snapshot) snapshot(14, S, r);  // P:$147a74

            // ---- the dry / wet blend of the lists into Y:$97.., Y:$a9.., Y:$56..: the three-quarter mix of two lists ----
            {
                Acc a = fromWord(0x7f0000), b = g.b;
                a = wrap56(a - fromWord(g.x1));
                if(a < 0) a = 0;
                uint32_t r0 = 0x10, r5 = 0x64, r4 = r5, r6 = 0x97, r7 = 0xa9;
                const int32_t x1 = limit(a);
                int32_t y0 = S.y[r5++], y1 = S.y[r5++];
                int32_t x0 = S.x[r0++];
                for(int i = 0; i < 16; ++i)
                {
                    { const Acc oa = a; a = mpy(y0, x0); x0 = S.x[r0++]; S.y[r6++] = limit(oa); }
                    { a = mac(a, x1, y0); y0 = S.y[r6]; }
                    { const Acc ob = b; b = mpy(x0, y1); x0 = S.x[r0++]; S.y[r7++] = limit(ob); }
                    { b = mac(b, y1, x1); y1 = S.y[r7]; }
                    { const Acc oa = a; a = mpy(y0, x0); x0 = S.x[r0++]; S.y[r4++] = limit(oa); }
                    { a = mac(a, x1, y0); y0 = S.y[r5++]; }
                    { const Acc ob = b; b = mpy(x0, y1); x0 = S.x[r0++]; S.y[r4++] = limit(ob); }
                    { b = mac(b, y1, x1); y1 = S.y[r5++]; }
                }
                S.y[r6++] = limit(a); S.y[r7++] = limit(b);
                g.a = a; g.b = b; g.x0 = x0; g.x1 = x1; g.y0 = y0; g.y1 = y1;
            }
            if(snapshot) snapshot(15, S, r);  // P:$147a91

            // ---- chain 2 (state at r+0x14) ----
            g.r7 = 0;
            if constexpr(Float) chainFloat(S, r, 16);
            else chain(m, g, Mem::rb + 0x14, Mem::rb + 0x14);
            if(snapshot) snapshot(16, S, r);  // P:$147a99
            copy(m, g, Mem::rb + 0x24, Mem::rb + 0x24, 0x56, 0x76, 7);
            if(snapshot) snapshot(17, S, r);  // P:$147aa1

            // ---- the two halves averaged into the output Y:$100.. ----
            {
                uint32_t r2 = 0x98, r3 = 0xaa, r4 = 0x56, r7 = 0x100;
                const int32_t x1 = 0x400000, y1 = 0x400000;
                int32_t x0 = S.y[r2++], y0 = 0;
                for(int i = 0; i < 16; ++i)
                {
                    Acc a = mpy(x1, x0); y0 = S.y[r4++];
                    a = mac(a, y1, y0); x0 = S.y[r3++];
                    Acc b = mpy(x1, x0); y0 = S.y[r4++];
                    b = mac(b, y1, y0); x0 = S.y[r2++];
                    S.y[r7++] = limit(a); S.y[r7++] = limit(b);
                }
            }
            if(snapshot) snapshot(18, S, r);  // P:$147ab6 (the rts)
            for(int i = 0; i < 32; ++i) out[i] = S.y[0x100 + size_t(i)];
        }
    };
}
