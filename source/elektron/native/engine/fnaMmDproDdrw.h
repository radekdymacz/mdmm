#pragma once
// Monomachine DPRO-DDRW (machine descriptor 32, P:$147b38 init, $147b55 trigger, $147b56 render; docs/MACHINES.md (DPRO machines (Monomachine DigiPRO): sample-asset audit and machine DSP review)): the DigiPRO "draw" machine.
// Two voices, each of which morphs between two stored waves (WAV1, WAV2 pick the pair, MIX the balance, BR1 and BR2 two brightness settings that choose
// the mip level), are read through an interpolating stage and the 16-output resampler of fnaMmDproKernel.h, cross-faded by TIME, mixed with a
// width-dependent weight and sent through the four-section output filter. Like DPRO-DENS the machine writes the left words of the block only.
//
// Record words: y4 WAV1, y5 MIX, y6 WAV2, y7 TIME (a pointer into the reciprocal table), y8 and ya BR1 and BR2 (mip level words), y9 WID; voice k at +0x10 and +0x20:
// +0x09 phase pair, +0x0a/+0x0b read positions, +0x0c fade accumulator, +0x0f gain pair; +0x19..+0x1c and +0x29..+0x2c the wave selections of the two voices
// (current, previous, fade counter), +0x30/+0x31 the lane gains, +0x32..+0x36 the output filter state, +0x37 the mix phase.
#include "fnaMmDproCore.h"
#include "fnaMmDproKernel.h"

#ifdef FNA_DPRO_TRACE
namespace fna::mm { void dproTraceLow(const dpro::Low&); }
#endif
namespace fna::mm
{
    struct DproDdrw
    {
        // The float voice's output level relative to the original's word scale (one place for the later move to plug-in levels).
        static constexpr float kOutputLevel = 1.0f;
        static void init(Record& r)
        {
            for(const int o : {0x19, 0x29}) { r.x(o) = 0; r.y(o) = 0; }
            for(int o = 0x32; o < 0x37; ++o) { r.x(o) = 0; r.y(o) = 0; }
            for(size_t i = 0; i < 10; ++i) r.fs[i] = 0.0f;                         // the float voice's output filter state
            int64_t a = asr(andHigh(fromWord(r.y(4)), 0x7e0000), 6);              // `move #$7e,y0`: left-justified
            int64_t b = asr(andHigh(fromWord(r.y(6)), 0x7e0000), 6);
            r.y(0x1a) = hiWord(a); r.y(0x2a) = hiWord(b); r.y(0x1b) = hiWord(a); r.y(0x2b) = hiWord(b);
            a = asl(mulSS(r.y(5), 0x408102), 1);
            r.y(0x1c) = 0x7fffff; r.y(0x2c) = 0x7fffff; r.y(0x37) = limitWord(a);
        }
        static void trigger(Record&) {}

        // `env` supplies x(address) (the tables) and y(address) (the wave memory); `lowTemplate` the kernel tables of the low X/Y memory.
        // The left words of out are written, the odd ones are not.
        template<class Env>
        static void render(Record& r, const int64_t increment, const Env& env, const dpro::Low& lowTemplate, int32_t* const out, const bool floatPath = false)
        {
            dpro::Low mem;
            mem.initScratch(lowTemplate);
            const auto wave = [&](const uint32_t a) { return env.y(a); };
            const auto xt = [&](const uint32_t a) { return a < dpro::lowWords ? mem.X(a) : env.x(a); };
            int32_t x0 = r.y(9);
            int64_t b = roundAcc(mulSS(x0, 0x80));
            mem.putL(0, increment);
            uint32_t r0 = uint32_t(hiWord(b)) & 0xffffff;
            int64_t a = asl(fromWord(r.y(5)), 1);
            a = addWord(a, -0x800000);
            a = abs56(a);
            b = wrap56(fromWord(0x7fffff) - a);
            a = fromWord(xt(0x101bfb + r0));
            x0 = limitWord(b);
            b = fromWord(xt(0x101cfb + r0));
            b = addWord(b, -0x400000);
            a = addWord(a, -0x400000);
            int32_t y0 = limitWord(b), y1 = limitWord(a);
            b = mpy(y0, x0);
            a = mpy(x0, y1);
            b = addWord(b, 0x400000);
            a = addWord(a, 0x400000);
            y1 = limitWord(b); y0 = limitWord(a);
            int32_t x1 = mem.X(0); x0 = mem.Y(0);
            a = dmacSU(mpysu(y0, x0), y0, x1);
            a = asl(a, 1);
            y0 = 0x7e0000;
            b = dmacSU(mpysu(y1, x0), y1, x1);
            b = asl(b, 1);
            mem.putL(0, a);
            x0 = r.y(0x1a);
            a = andHigh(fromWord(r.y(4)), uint32_t(y0));
            mem.putL(1, b);
            b = asr(a, 6);
            if(b != fromWord(x0) && swave::geAcc(fromWord(r.y(0x1c)), fromWord(0x7fff00)))
            {
                const int32_t previous = r.y(0x1a);
                r.y(0x1a) = hiWord(b); r.y(0x1b) = previous; r.y(0x1c) = 0;
            }
            b = asr(andHigh(fromWord(r.y(6)), uint32_t(y0)), 6);
            x0 = r.y(0x2a);
            if(b != fromWord(x0) && swave::geAcc(fromWord(r.y(0x2c)), fromWord(0x7fff00)))
            {
                const int32_t previous = r.y(0x2a);
                r.y(0x2a) = hiWord(b); r.y(0x2b) = previous; r.y(0x2c) = 0;
            }
            // ---- the two time constants from the reciprocal table: TIME and the pointer word y7 ---------------------------------------------------------------------------------
            y0 = r.y(2); x1 = 0x7eb852; x0 = 0x8000;
            a = fromWord(r.y(7));
            y1 = y0;
            if(!swave::gtAcc(a, fromWord(x0))) y0 = x1;
            a = asr(a, 16);
            r0 = uint32_t(limitWord(a)) & 0xffffff;
            b = fromWord(r.y(7));
            if(!swave::gtAcc(b, fromWord(x0))) y1 = x1;
            b = asr(b, 16);
            uint32_t r1 = uint32_t(limitWord(b)) & 0xffffff;
            x1 = 0x21d10;
            x0 = xt(0x144c49 + r0);
            b = mpy(y0, x0);
            x0 = xt(0x144c49 + r1);
            a = mpy(x0, y1); y1 = hiWord(b);
            y0 = wrap24(int64_t(loWord(b)));
            b = dmac(mulSU(x1, uint32_t(y0)), x1, y1);
            b = asl(b, 0xb);
            y1 = hiWord(a); y0 = wrap24(int64_t(loWord(a)));
            a = dmac(mulSU(x1, uint32_t(y0)), x1, y1);
            a = asl(a, 0xb);
            r.x(0x1f) = limitWord(b); r.y(0x1f) = wrap24(int64_t(loWord(b)));
            r.x(0x2f) = limitWord(a); r.y(0x2f) = wrap24(int64_t(loWord(a)));
            // ---- the voices' increments and the six row constants of each (the pointers come from the clb of two scaled increments) --------------------------------------
            {
                uint32_t rr1 = 0xf8, rr2 = 0;
                for(int voice = 0; voice < 2; ++voice)
                {
                    const int v = 0x10 + 0x10 * voice;
                    const int32_t py1 = mem.X(rr2), py0 = mem.Y(rr2); ++rr2;
                    int64_t bb = mul48(0x17c70, py1, py0);
                    int64_t aa = wrap56(fromWord(clb(bb)) + fromWord(0x147ce0));
                    r.putPair(v, bb);
                    uint32_t pr0 = uint32_t(hiWord(aa)) & 0xffffff;
                    int64_t second = mul48(0x1aa17, py1, py0);
                    aa = wrap56(fromWord(clb(second)) + fromWord(0x147ce0));
                    bb = fromPair(r.x(v), uint32_t(r.y(v)) & 0xffffff);
                    uint32_t pr3 = uint32_t(hiWord(aa)) & 0xffffff;
                    const int32_t rowA0 = xt(pr0); pr0 += 0x14;
                    aa = asr(bb, rowA0 & 0x3f);
                    const int32_t rowA1 = xt(pr0); pr0 += 0x14;
                    r.y(v + 1) = rowA0;
                    mem.putL(rr1++, aa);
                    r.y(v + 2) = rowA1;
                    const int32_t rowA2 = xt(pr0);
                    const int32_t rowB0 = xt(pr3); pr3 += 0x14;
                    r.y(v + 3) = rowA2;
                    aa = fromWord(xt(pr3)); pr3 += 0x14;
                    const int64_t shifted = asr(bb, rowB0 & 0x3f);
                    r.y(v + 4) = rowB0;
                    const int32_t rowB2 = xt(pr3);
                    r.y(v + 5) = limitWord(aa);
                    r.y(v + 6) = rowB2;
                    mem.putL(rr1++, shifted);
                }
            }
            // ---- voice 1 ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------
            laneGains(r, env, xt, 0x140000 + 0, r.y(8));
            voice(r, mem, wave, xt, 0x10, 0xf8, 0x60, 0x81, floatPath, floatPath ? kernelOf(env) : nullptr, floatPath ? wavesOf(env) : nullptr);
            crossfade(r, mem, mem.L(0xf8), 0x61, 0x82, 0x80);
            laneGains(r, env, xt, 0, r.y(0xa));
            voice(r, mem, wave, xt, 0x20, 0xfa, 0x80, 0xa1, floatPath, floatPath ? kernelOf(env) : nullptr, floatPath ? wavesOf(env) : nullptr);
            crossfade(r, mem, mem.L(0xfa), 0x81, 0xa2, 0x1f);
#ifdef FNA_DPRO_TRACE
            fna::mm::dproTraceLow(mem);
#endif
            // ---- the mix of the two voices into Y:$20..$3f -----------------------------------------------------------------------------------------------------------------------------------------
            {
                uint32_t mr0 = 0, mr7 = 0x1f, mr4 = 0x20, mr5 = 0x81;
                int32_t mx1 = r.y(5);
                int64_t ma = asl(mulSS(mx1, 0x2a9296), 1);
                const int32_t previous = r.y(0x37);
                r.y(0x37) = limitWord(ma);
                ma = wrap56(ma - fromWord(previous));
                ma = asr(ma, 5);
                int64_t mb = fromWord(previous);
                int32_t my1 = limitWord(ma), my0 = 0;
                const int32_t mx0 = 0x547ae1;
                for(int i = 0; i < 32; ++i)
                {
                    { const int64_t nb = wrap56(mb + fromWord(my1)); const int32_t nx1 = limitWord(mb); const int32_t ny0 = mem.Y(mr4++); mb = nb; mx1 = nx1; my0 = ny0; }                          // 1
                    { const int64_t na = mpy(mx1, my0); mem.putX(mr0, limitWord(ma)); const int32_t ny0 = mem.Y(mr5++); ma = na; my0 = ny0; }                                                       // 2
                    { ma = mac(ma, -int64_t(mx1), my0); mx1 = mem.X(mr0); }                                                                                                                       // 3
                    { ma = mac(ma, my0, mx0); mem.putY(mr7++, mx1); }                                                                                                                              // 4
                    ma = asl(ma, 2);                                                                                                                                                              // 5
                }
                mem.putY(mr7++, limitWord(ma));
            }
            if(floatPath)
            {
                // the float voice: the output filter in float on the mix words (state in the record's float words), the words at the end
                constexpr float s = 1.0f / 8388608.0f;
                alignas(16) float mix[32], filtered[16];
                for(uint32_t i = 0; i < 32; ++i) mix[i] = float(mem.y[0x20 + i]) * s;
                dpro::outputFilterFloat(mix, &r.fs[0], filtered);
                for(uint32_t i = 0; i < 16; ++i)
                {
                    const float w = filtered[i] * (kOutputLevel * 8388608.0f);
                    out[2 * i] = w >= 8388607.0f ? 0x7fffff : w < -8388608.0f ? -0x800000 : int32_t(w);
                    out[2 * i + 1] = 0;
                }
                return;
            }
            dpro::FilterState st;
            for(int i = 0; i < 5; ++i) { st.x[size_t(i)] = r.x(0x32 + i); st.y[size_t(i)] = r.y(0x32 + i); }
            dpro::outputFilter(mem, st);
#ifdef FNA_DPRO_TRACE
            fna::mm::dproTraceLow(mem);
#endif
            for(int i = 0; i < 5; ++i) { r.x(0x32 + i) = st.x[size_t(i)]; r.y(0x32 + i) = st.y[size_t(i)]; }
            for(uint32_t i = 0; i < 16; ++i) { out[2 * i] = mem.Y(0x100 + 2 * i); out[2 * i + 1] = 0; }
        }

    private:
        // the float kernel of the product's tables (other environments, the gates', read the low memory)
        static const dpro::FloatKernel* kernelOf(const DdrwProductEnv& e) { return e.t.kernel != nullptr ? &e.t.kernel->floatKernel() : nullptr; }
        template<class Env> static const dpro::FloatKernel* kernelOf(const Env&) { return nullptr; }
        // the wave memory's words for the float stage's direct stream reads (null for the gates' environments)
        static const DproWaveMemory* wavesOf(const DdrwProductEnv& e) { return e.t.waves; }
        template<class Env> static const DproWaveMemory* wavesOf(const Env&) { return nullptr; }
        // 147be5..147bfa: the lane gain pair X/Y(+0x30), X/Y(+0x31) of the voice about to run, from the brightness word `bright` (y8 or ya).
        template<class Env, class XFn>
        static void laneGains(Record& r, const Env&, const XFn& xt, const uint32_t, const int32_t bright)
        {
            int64_t a = roundAcc(mulSS(bright, 0x6000));
            const int64_t b = asr(a, 11);
            a = andHigh(a, 0x7ff);
            const uint32_t r2 = uint32_t(hiWord(a)) & 0xffffff;
            a = wrap56(-a);
            const int32_t x0 = hiWord(b);
            const uint32_t n3 = uint32_t(hiWord(a)) & 0xffffff;
            a = fromWord(xt(0x140000 + r2));
            a = asr(a, 13);
            a = dpro::aslCount(a, x0);
            int64_t bb = fromWord(xt((0x1407ff + n3) & 0xffffff));
            bb = asr(bb, 8);
            bb = asr(bb, x0 & 0x3f);
            r.x(0x30) = hiWord(a); r.y(0x30) = wrap24(int64_t(loWord(a)));
            r.x(0x31) = hiWord(bb); r.y(0x31) = wrap24(int64_t(loWord(bb)));
        }

        // P:$147c3e: the cross-fade of two lanes (X:r0.. and X:r1..) into Y:r4.. by a weight from the pair `a`.
        static void crossfade(Record&, dpro::Low& mem, int64_t a, uint32_t r0, uint32_t r1, uint32_t r4)
        {
            int64_t b = fromWord(clb(a));
            a = normf(hiWord(b), a);
            a = addWord(a, -0x780000);
            if(a < 0) a = 0;
            a = asl(a, 4);
            b = fromWord(0x7fffff);
            int32_t x1 = limitWord(a);
            b = wrap56(b - a);
            a = fromWord(mem.Y(r4));
            int32_t x0 = mem.X(r0++);
            const int32_t y1 = limitWord(b);
            for(int i = 0; i < 16; ++i)
            {
                { const int64_t nb = mpy(x0, y1); x0 = mem.X(r1++); b = nb; }                                       // 4a
                { b = mac(b, x1, x0); x0 = mem.X(r0++); mem.putY(r4++, limitWord(a)); }                              // 4b
                { const int64_t na = mpy(x0, y1); x0 = mem.X(r1++); a = na; }                                       // 4c
                { a = mac(a, x1, x0); x0 = mem.X(r0++); mem.putY(r4++, limitWord(b)); }                              // 4d
            }
            mem.putY(r4++, limitWord(a));                                                                           // 4e
        }

        // P:$147c50..$147cc4: one voice. Two passes through the waveform stage (22 and 37 outputs into the lanes at out1 and out2), each from a pair of read
        // positions (+0xa/+0xb with the offsets +2 and +5 added), a shift (+1 and +4) and a mask (+3 and +6) of the voice, then the phase advance.
        template<class WaveFn, class XFn>
        static void voice(Record& r, dpro::Low& mem, const WaveFn& wave, const XFn&, const int v, const uint32_t n7, const uint32_t out1, const uint32_t out2, const bool floatPath, const dpro::FloatKernel* kernel = nullptr, const DproWaveMemory* waves = nullptr)
        {
            const auto pass = [&](const int offsetWord, const int shiftWord, const int maskWord, const uint32_t base0, const uint32_t out, const uint32_t length, const int32_t pairOffset, const bool second)
            {
                int64_t b = fromWord(r.y(v + 0xa));
                int64_t a = fromWord(r.y(v + 0xb));
                int32_t x0 = r.y(v + offsetWord);
                b = wrap56(b + fromWord(x0));
                a = wrap56(a + fromWord(x0));
                int32_t x1 = hiWord(b);
                b = withA0(fromWord(r.x(v + 9)), uint32_t(r.y(v + 9)));
                x0 = r.y(v + shiftWord);
                b = asr(b, x0 & 0x3f);
                x0 = r.y(v + maskWord);
                int32_t y1 = 0;
                b = wrap56(b + fromWord(x0));
                const int32_t y0m = second ? -0x780000 : -0x800000;               // `#$88` / `#$80`: left-justified
                b = wrap56(b - fromPair(y1, uint32_t(y0m) & 0xffffff));
                uint32_t r0 = n7;
                b = andHigh(b, uint32_t(x0) & 0xffffff);
                y1 = hiWord(a);
                b = wrap56(b + fromWord(x1));
                const uint32_t r4 = hiBits(b);
                b = wrap56(b - fromWord(x1));
                b = wrap56(b + fromWord(y1));
                if(second) ++r0;
                a = mem.L(r0);
                const uint32_t r5 = hiBits(b);
                b = withA1(b, 0x20);
                uint32_t r2 = 0;
                { const int64_t old = b; b = wrap56(b + a); mem.putL(r2, old); }
                a = asl(a, 1);
                y1 = hiWord(a);
                int32_t y0 = wrap24(int64_t(loWord(a)));
                a = mem.L(r2);
                const int64_t step = fromPair(y1, uint32_t(y0) & 0xffffff);
                for(int i = 0; i < 16; ++i)
                {
                    { const int64_t old = a; a = wrap56(a + step); mem.putL(r2++, old); }
                    { const int64_t old = b; b = wrap56(b + step); mem.putL(r2++, old); }
                }
                b = mem.L(r0);
                b = asl(b, 0x17);
                x0 = limitWord(b);
                if(floatPath) x0 = sext24(swave::divideWord(0x040000, x0));      // the 24 DIV steps as one division (`move #$4,a`: left-justified; bit-exact above the numerator)
                else
                {
                    a = fromWord(0x040000);                                        // `move #$4,a`: left-justified
                    bool carry = false;
                    for(int i = 0; i < 24; ++i) a = swave::divStep(a, x0, carry);
                    x0 = wrap24(int64_t(loWord(a)));
                }
                const uint32_t m = uint32_t(r.y(v + maskWord)) & 0xffffff;
                y1 = r.x(v + 0xf); y0 = r.y(v + 0xf);
                a = mul48(x0, y1, y0);
                b = fromWord(r.y(v + 0xc));
                dpro::Regs g;
                g.r[1] = out; g.r[4] = r4; g.r[5] = r5; g.m[4] = m; g.m[5] = m; g.m[0] = 0xffffff; g.n[2] = length;
                g.x1 = limitWord(a); g.b = b; g.floatResample = floatPath; g.kernel = kernel;
                if(waves != nullptr) { g.waveWords = waves->data(); g.waveBase = DproWaveMemory::base; g.waveCount = DproWaveMemory::count; }
                (void)base0; (void)pairOffset;
                dpro::ddrwStage(mem, g, r.x(0x31), r.x(0x30), wave);
            };
            pass(2, 1, 3, 0, out1, 0x25, 0, false);
            pass(5, 4, 6, 0, out2, 0x16, 1, true);
            // the fade accumulator and the phase advance
            int64_t b = fromWord(r.y(v + 0xc));
            int64_t a = withA0(fromWord(r.x(v + 0xf)), uint32_t(r.y(v + 0xf)));
            b = wrap56(b + a);
            a = fromPair(r.x(v), uint32_t(r.y(v)) & 0xffffff);
            a = asl(a, 5);
            r.y(v + 0xc) = limitWord(b);
            b = withA0(fromWord(r.x(v + 9)), uint32_t(r.y(v + 9)));
            b = wrap56(b + a);
            b = andHigh(b, 0x3ff);
            r.x(v + 9) = hiWord(b);
            r.y(v + 9) = wrap24(int64_t(loWord(b)));
        }
    };
}
