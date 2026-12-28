#pragma once
// Monomachine DPRO-DENS (machine descriptor 33, P:$147d01 init, $147d1c trigger, $147d1d render; docs/MACHINES.md (DPRO machines (Monomachine DigiPRO): sample-asset audit and machine DSP review)): the DigiPRO ensemble. A centre
// oscillator and three detuned ones (PCH2..PCH4 pick the intervals from the SWAVE-ENS ratio table) read the machine's mip-mapped wave memory
// (DproWaves, 131,125 words) through an interpolating stage and a 16-output resampler, are mixed (the detuned three with weights that mute an oscillator at
// the octave), and leave through the four-section output filter; the chorus (the ensemble stage of SWAVE-ENS) is run by the chain afterwards. Only the
// left words of the 32-word block are written (the machine is mono: the chain skips the right channel), the rest of the block is not touched.
//
// Record words: y4..y6 PCH2..PCH4, y7 WAVE (a scaled wave offset in y15), y9/ya the chorus (CHRL, CHRW), voice i at +0x10 + 8 i: +0 the increment pair, +1 the
// first row constant (a shift count), +2 and +3 the second and third, +4 the phase pair, y+0x39..0x3b the mix weights, +0x3c..+0x40 the filter state.
#include "fnaMmDproCore.h"
#include "fnaMmDproRom.h"
#include "fnaMmDproKernel.h"
#include "fnaMmSwaveRom.h"
#include <algorithm>
#include <cstdint>

#ifdef FNA_DPRO_TRACE
namespace fna::mm { void dproRowRead(uint32_t); }
#endif
namespace fna::mm
{
    // The tables the machine reads besides the wave memory (`wave`, a function of the Y address): the pitch table, the SWAVE-ENS ratio row, the kernel
    // tables of the low X/Y memory (a template copied for every block) and the 60-word row table at X:$147ce0.
    struct DensTables
    {
        const PitchIncrementTable* increment = nullptr;
        const EnsRatioTable* ensRatio = nullptr;
        const dpro::Low* low = nullptr;
        const DproRows* rows = nullptr;
        const dpro::FloatKernel* floatKernel = nullptr;   // the float voice's resampler kernel (DproKernel::floatKernel)
        const DproWaveMemory* waveMemory = nullptr;        // the float voice's direct reads of the wave memory (the same words as `wave`)
        [[nodiscard]] int32_t row(const uint32_t address) const
        {
#ifdef FNA_DPRO_TRACE
            fna::mm::dproRowRead(address);
#endif
            return rows->word(address);
        }
    };

    struct DproDens
    {
        static constexpr uint32_t continuation = 0x145c48;
        // The float voice's output level relative to the original's word scale (one place for the later move to plug-in levels).
        static constexpr float kOutputLevel = 1.0f;
        static constexpr int voices = 4;

        static void init(Record& r, const int slot = 0)
        {
            for(const int o : {0x14, 0x1c, 0x24, 0x2c}) { r.x(o) = 0; r.y(o) = 0; }
            for(int o = 0x3c; o < 0x41; ++o) { r.x(o) = 0; r.y(o) = 0; }
            r.x(0x31) = 0; r.y(0x34) = 0; r.y(0x32) = 0;
            r.y(0x36) = wrap24(int64_t(0x114000) + int64_t(slot) * 0x4000);
            r.x(0x30) = -0x800000;                                                  // `move #$80,x0`: the byte left-justified
            for(size_t i = 0; i < 10; ++i) r.fs[i] = 0.0f;                         // the float voice's output filter state
        }
        static void trigger(Record&) {}

        // One block: the left words of `out` (32 words, the odd ones are not written) .
        template<class WaveFn>
        static void render(Record& r, const int64_t increment, const DensTables& t, const WaveFn& wave, int32_t* const out, const bool floatPath = false)
        {
            dpro::Low mem;
            mem.initScratch(*t.low);
            r.x(-0x1d) = 0x280000;                                                   // the machine scale (`move #$28,x0`)
            mem.putL(0, increment);                                                  // l:<0
            // ---- the three detuned increments at l:1..l:3 --------------------------------------------------------------------------------------------
            {
                const int32_t y1 = mem.X(0), y0 = mem.Y(0);
                for(uint32_t k = 0; k < 3; ++k)
                {
                    const int64_t scaled = mulSS(0x80, r.y(4 + int(k)));
                    const uint32_t n3 = uint32_t(hiWord(scaled)) & 0xffffff;
                    mem.putL(1 + k, asl(mul48((*t.ensRatio)[0x80 + n3], y1, y0), 2));
                }
            }
            // ---- mix weights y(0x39..0x3b): 0x510625, but 0 for a detuned increment at or above 0x4e20 or equal to the centre's (the octave) ----------------------------------
            {
                const int32_t x1 = mem.X(0);
                for(uint32_t k = 0; k < 3; ++k)
                {
                    int64_t a = fromWord(0x510625);
                    const int64_t b = fromWord(mem.X(1 + k));
                    if(swave::geAcc(b, fromWord(0x4e20))) a = 0;
                    if(b == fromWord(x1)) a = 0;
                    r.y(0x39 + int(k)) = limitWord(a);
                }
            }
            r.y(0x15) = hiWord(asr(andHigh(fromWord(r.y(7)), 0x7e0000), 6));
            // ---- each voice's increment pair, row constants and shifted increment (l:$f8..) ------------------------------------------------------------------------------
            {
                uint32_t r1 = 0xf8;
                for(uint32_t voice = 0; voice < 4; ++voice)
                {
                    const int base = 0x10 + 8 * int(voice);
                    const int64_t b = mul48(0x17c70, mem.X(voice), mem.Y(voice));
                    int64_t a = fromWord(clb(b));
                    a = wrap56(a + fromWord(0x147ce0));
                    r.putPair(base, b);
                    uint32_t rr = uint32_t(hiWord(a)) & 0xffffff;
                    const int32_t row0 = t.row(rr); rr += 0x14;
                    a = asr(b, row0 & 0x3f);
                    const int32_t row1 = t.row(rr); rr += 0x14;
                    r.y(base + 1) = row0;
                    mem.putL(r1++, a);
                    r.y(base + 2) = row1;
                    r.y(base + 3) = t.row(rr);
                }
            }
            alignas(16) float oscOut[4][32];
            oscillator(r, mem, wave, 0x10, 0xf8, 0x60, floatPath, t, t.floatKernel, oscOut[0]);
            oscillator(r, mem, wave, 0x18, 0xf9, 0x81, floatPath, t, t.floatKernel, oscOut[1]);
            oscillator(r, mem, wave, 0x20, 0xfa, 0xa2, floatPath, t, t.floatKernel, oscOut[2]);
            oscillator(r, mem, wave, 0x28, 0xfb, 0xc3, floatPath, t, t.floatKernel, oscOut[3]);
            // ---- the mix of the four lanes into Y:$20..$3f ------------------------------------------------------------------------------------------------------------------------
            if(floatPath)
            {
                // the float voice: the mix (0x510625 o0 + w1 o1 + w2 o2 + w3 o3, the original's weights) and the output filter in float, the words at the end
                constexpr float s = 1.0f / 8388608.0f;
                const float c = float(0x510625) * s, w1 = float(r.y(0x39)) * s, w2 = float(r.y(0x3a)) * s, w3 = float(r.y(0x3b)) * s;
                alignas(16) float mix[32], filtered[16];
                for(uint32_t i = 0; i < 32; ++i) mix[i] = std::clamp(c * oscOut[0][i] + w1 * oscOut[1][i] + w2 * oscOut[2][i] + w3 * oscOut[3][i], -1.0f, 1.0f);
                dpro::outputFilterFloat(mix, &r.fs[0], filtered);
                for(uint32_t i = 0; i < 16; ++i)
                {
                    const float w = filtered[i] * (kOutputLevel * 8388608.0f);
                    out[2 * i] = w >= 8388607.0f ? 0x7fffff : w < -8388608.0f ? -0x800000 : int32_t(w);
                    out[2 * i + 1] = 0;
                }
                r.x(-0x1c) = int32_t(continuation);
                return;
            }
            else
            {
                uint32_t r0 = 0x61, r1 = 0x82, r2 = 0xa3, r3 = 0xc4, r7 = 0x1f;
                int ry = 0;                                                         // the weight pointer r4 as an offset from 0x39
                const int32_t x1 = 0x510625;
                int32_t x0 = mem.X(r0++);
                int64_t b = fromWord(mem.Y(r7));
                int64_t a = 0;
                int32_t y0 = 0;
                const auto weight = [&](const bool last) { const int32_t w = r.y(0x39 + ry); ry = last ? 0 : ry + 1; return w; };
                for(int i = 0; i < 16; ++i)
                {
                    { const int64_t na = mpy(x1, x0); const int32_t nx = mem.X(r1++); const int32_t ny = weight(false); a = na; x0 = nx; y0 = ny; }      // 7d
                    { const int64_t na = mac(a, y0, x0); const int32_t nx = mem.X(r2++); const int32_t ny = weight(false); a = na; x0 = nx; y0 = ny; }    // 7e
                    { const int64_t na = mac(a, y0, x0); const int32_t nx = mem.X(r3++); const int32_t ny = weight(true); a = na; x0 = nx; y0 = ny; }     // 7f
                    { const int64_t na = mac(a, y0, x0); const int32_t nx = mem.X(r0++); mem.putY(r7++, limitWord(b)); a = na; x0 = nx; }                // 80
                    { const int64_t nb = mpy(x1, x0); const int32_t nx = mem.X(r1++); const int32_t ny = weight(false); b = nb; x0 = nx; y0 = ny; }      // 81
                    { const int64_t nb = mac(b, y0, x0); const int32_t nx = mem.X(r2++); const int32_t ny = weight(false); b = nb; x0 = nx; y0 = ny; }    // 82
                    { const int64_t nb = mac(b, y0, x0); const int32_t nx = mem.X(r3++); const int32_t ny = weight(true); b = nb; x0 = nx; y0 = ny; }     // 83
                    { const int64_t nb = mac(b, y0, x0); const int32_t nx = mem.X(r0++); mem.putY(r7++, limitWord(a)); b = nb; x0 = nx; }                // 84
                }
                r.x(-0x1c) = int32_t(continuation);                                  // 147d85..87: the chain runs the ensemble stage after this machine
                mem.putY(r7++, limitWord(b));                                         // 89
            }
            // ---- the output filter (state at +0x3c..+0x40) ---------------------------------------------------------------------------------------------------------------------------
            dpro::FilterState st;
            for(int i = 0; i < 5; ++i) { st.x[size_t(i)] = r.x(0x3c + i); st.y[size_t(i)] = r.y(0x3c + i); }
            dpro::outputFilter(mem, st);
            for(int i = 0; i < 5; ++i) { r.x(0x3c + i) = st.x[size_t(i)]; r.y(0x3c + i) = st.y[size_t(i)]; }
            for(uint32_t i = 0; i < 16; ++i) { out[2 * i] = mem.Y(0x100 + 2 * i); out[2 * i + 1] = 0; }
        }

    private:
        template<class WaveFn>
        static void oscillator(Record& r, dpro::Low& mem, const WaveFn& wave, const int v, const uint32_t pairAddress, const uint32_t out, const bool floatPath,
                               const DensTables& t, const dpro::FloatKernel* const fk, float* const outF)
        {
            int64_t a = fromWord(r.y(0x15));
            int32_t x0 = r.y(v + 2);
            a = wrap56(a + fromWord(x0));
            int64_t b = withA0(fromWord(r.x(v + 4)), uint32_t(r.y(v + 4)));
            x0 = r.y(v + 1);
            b = asr(b, x0 & 0x3f);
            x0 = r.y(v + 3);
            const int32_t y1a = 0;
            b = wrap56(b + fromWord(x0));
            const int32_t y0a = -0x800000;                                         // `#$80,y0`: left-justified
            const int32_t x1 = limitWord(a);
            b = wrap56(b - fromPair(y1a, uint32_t(y0a) & 0xffffff));
            b = andHigh(b, uint32_t(x0) & 0xffffff);
            a = fromWord(hiWord(b));
            a = wrap56(a - fromWord(x0));
            a = addWord(a, -1);
            a = asl(a, 1);
            a = wrap56(a + fromWord(x1));
            b = wrap56(b + fromWord(x1));
            const uint32_t r5 = uint32_t(hiWord(a)) & 0xffffff;
            a = mem.L(pairAddress);
            const uint32_t r4 = uint32_t(hiWord(b)) & 0xffffff;
            b = withA1(b, 0x20);
            { const int64_t old = b; b = wrap56(b + a); mem.putL(0, old); }
            a = asl(a, 1);
            const int32_t y1 = hiWord(a), y0 = wrap24(int64_t(loWord(a)));
            a = mem.L(0);
            uint32_t r2 = 0;
            const int64_t step = fromPair(y1, uint32_t(y0) & 0xffffff);
            if(floatPath)
            {
                // the same words, stored directly while they fit the 48-bit pair (always, for these positions); the limiter otherwise
                const auto put = [&](const uint32_t k, const int64_t v) {
                    const int64_t top = v >> 47;
                    if(top == 0 || top == -1) { mem.x[k] = hiWord(v); mem.y[k] = sext24(loWord(v)); } else mem.putL(k, v);
                };
                for(uint32_t i = 0; i < 16; ++i)
                {
                    put(2 * i, a); a = wrap56(a + step);
                    put(2 * i + 1, b); b = wrap56(b + step);
                }
            }
            else
                for(int i = 0; i < 16; ++i)
                {
                    { const int64_t old = a; a = wrap56(a + step); mem.putL(r2++, old); }
                    { const int64_t old = b; b = wrap56(b + step); mem.putL(r2++, old); }
                }
            const uint32_t m4 = uint32_t(r.y(v + 3)) & 0xffffff;
            b = fromWord(r.y(v + 3));
            a = mem.L(pairAddress);
            b = asl(b, 1);
            b = addWord(b, 1);
            const uint32_t m5 = uint32_t(hiWord(b)) & 0xffffff;
            b = fromWord(clb(a));
            a = normf(hiWord(b), a);
            b = fromWord(r.y(v + 1));
            if(b == 0) a = 0;
            a = addWord(a, -0x780000);
            if(a < 0) a = 0;
            a = asl(a, 4);
            b = fromWord(0x7fffff);
            const int32_t gain = limitWord(a);
            b = wrap56(b - a);
            if(b < 0) b = 0;
            dpro::Regs g;
            g.r[1] = out; g.r[4] = r4; g.r[5] = r5; g.m[4] = m4; g.m[5] = m5; g.m[0] = 0xffffff; g.n[2] = 0x24;
            g.x0 = limitWord(b); g.y1 = gain; g.floatResample = floatPath;
            if(floatPath) { dpro::densLane(mem, g, t.waveMemory->data(), DproWaveMemory::base, DproWaveMemory::count); dpro::resampleToFloat(mem, *fk, outF); }   // the float voice: the lane (exact words), the resampler in float
            else dpro::densStage(mem, g, wave);
            // the phase advances by the shifted increment (the pair at the voice's first word) times 32, wrapping at 1024
            b = withA0(fromWord(r.x(v + 4)), uint32_t(r.y(v + 4)));
            a = fromPair(r.x(v), uint32_t(r.y(v)) & 0xffffff);
            a = asl(a, 5);
            b = wrap56(b + a);
            b = andHigh(b, 0x3ff);
            r.x(v + 4) = hiWord(b);
            r.y(v + 4) = wrap24(int64_t(loWord(b)));
        }
    };
}
