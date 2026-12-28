#pragma once
// The shared routines of the Monomachine DPRO-DDRW and DPRO-DENS machines (docs/MACHINES.md (DPRO machines (Monomachine DigiPRO): sample-asset audit and machine DSP review) section 7): the 16-output resampler that reads a
// short lane of waveform samples at fractional positions through two kernel tables, and the four-section output filter. Both machines hand their
// work to these routines of the firmware (`P:$421..$457` and `P:$458..$4a7`); like the decimating filter of SID-6581 (fnaMmDecimator.h) the loops
// keep the original's software pipeline, one statement per instruction, because the order in which the loads of the next instruction are issued
// decides which sample pairs with which coefficient. Registers are the DSP's (x0 x1 y0 y1, accumulators a b, address registers r n m); a statement
// reads every source before any result of the same instruction is written. Memory is the low X and Y memory of the DSP (a few hundred words of
// lanes and pointer lists plus the kernel tables the boot code leaves at X/Y:$240..$5f3).
#include "fnaMmDecimatorFloat.h"
#include "fnaMmDsp.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna::mm::dpro
{
    constexpr uint32_t lowWords = 0x600;

    // The low memory the routines work in. Nothing outside it is addressed (the model checks the bound in debug builds only).
    struct Low
    {
        // No member initialiser: `Low{}` (the kernel template, DproKernel::m_low) is still all zero, while a block's working copy is built with initScratch() below.
        std::array<int32_t, lowWords> x, y;
        // A block's working copy of the template (review 2026-10-31: the whole 12 KB template was copied for every 32-frame block). Words below 0x100 are the scratch of the
        // routines (lanes, pointer lists, the machine's own words; the template holds zeros there and the trace build checks every read of them is preceded by a write of the
        // block), and the kernel tables sit in three fixed ranges (Y:$334..$433, X:$394..$3b3, X:$3f4..$413), read-only for the routines. Every other word is written before it
        // is read (the resampler's pointer list at $47f..$49f is built first; FNA_DPRO_POISON fills the rest with 0x5a5a5a to prove it: the render hashes must not change).
        void initScratch(const Low& tpl)
        {
            std::copy_n(tpl.x.data(), 0x100, x.data());
            std::copy_n(tpl.y.data(), 0x100, y.data());
            std::copy_n(tpl.y.data() + 0x334, 0x100, y.data() + 0x334);
            std::copy_n(tpl.x.data() + 0x394, 0x20, x.data() + 0x394);
            std::copy_n(tpl.x.data() + 0x3f4, 0x20, x.data() + 0x3f4);
#ifdef FNA_DPRO_POISON
            for(uint32_t i = 0x100; i < lowWords; ++i)
            {
                if(!((i >= 0x394 && i < 0x3b4) || (i >= 0x3f4 && i < 0x414))) x[i] = 0x5a5a5a;
                if(!(i >= 0x334 && i < 0x434)) y[i] = 0x5a5a5a;
            }
#endif
        }
#ifdef FNA_DPRO_TRACE
        std::array<uint8_t, lowWords> wx{}, wy{};   // trace only: which scratch words this block has written
        void stale(const char* mem, const uint32_t a) const;
        void table(const char* mem, const uint32_t a) const;
        [[nodiscard]] int32_t X(const uint32_t a) const { if(a < 0x100 && !wx[a]) stale("x", a); else if(a >= 0x100 && a < lowWords && !wx[a]) table("x", a); return a < lowWords ? x[a] : 0; }
        [[nodiscard]] int32_t Y(const uint32_t a) const { if(a < 0x100 && !wy[a]) stale("y", a); else if(a >= 0x100 && a < lowWords && !wy[a]) table("y", a); return a < lowWords ? y[a] : 0; }
        void putX(const uint32_t a, const int32_t w) { if(a < lowWords) { x[a] = wrap24(w); wx[a] = 1; } }
        void putY(const uint32_t a, const int32_t w) { if(a < lowWords) { y[a] = wrap24(w); wy[a] = 1; } }
#else
        [[nodiscard]] int32_t X(const uint32_t a) const { return a < lowWords ? x[a] : 0; }
        [[nodiscard]] int32_t Y(const uint32_t a) const { return a < lowWords ? y[a] : 0; }
        void putX(const uint32_t a, const int32_t w) { if(a < lowWords) x[a] = wrap24(w); }
        void putY(const uint32_t a, const int32_t w) { if(a < lowWords) y[a] = wrap24(w); }
#endif
        // `l:` access: x is the high word, y the low word of a 48-bit pair (a limited accumulator store).
        void putL(const uint32_t a, const int64_t acc) { const Pair p = limitPairWords(acc); putX(a, p.high); putY(a, wrap24(int64_t(p.low))); }
        [[nodiscard]] int64_t L(const uint32_t a) const { return fromPair(X(a), uint32_t(Y(a)) & 0xffffff); }
    };

    // a + b with no fused multiply-add into the caller's product (defined outside every fast-math scope)
    inline float sumUnfused(const float a, const float b) { return a + b; }
    struct FloatKernel;
    struct Regs
    {
        int32_t x0 = 0, x1 = 0, y0 = 0, y1 = 0;
        int64_t a = 0, b = 0;
        std::array<uint32_t, 8> r{}, n{}, m{};
        bool floatResample = false;   // the product path: resampleFloat (the same outputs from the kernel's meaning, in float)
        const FloatKernel* kernel = nullptr;   // resampleFloat's kernel as floats (the template's words; null: read the low memory)
        const int32_t* waveWords = nullptr;    // the wave memory's words (base .. base + waveCount), for the float DDRW stage's direct stream reads; null: through the wave function
        uint32_t waveBase = 0, waveCount = 0;
    };

    constexpr uint32_t addr(const int64_t v) { return uint32_t(uint64_t(v)) & 0xffffffu; }
    inline int32_t wordOf(const int64_t acc) { return limitWord(acc); }

    // P:$421..$457. In: r1 the output pointer, n6 the caller's r6 (given back in r6), r7 (given back), X:0.. the 33 integer positions in the lane and Y:0..
    // the 32 fractions, the lane at X:$20.., the kernel tables at X/Y:$344.. . Out: 33 words at X:r1.. (32 samples and the pipeline's last value),
    // the pointer list at X/Y:$47f..$49f.
    // The resampler's kernel as floats (fractions), per phase 0..31 (= the phase -16..15 of the fraction word): the base kernel B (rows Y1, X3, Y4, Y6, Y7) and
    // the difference kernel D (rows Y0, Y2, Y3, Y5, X6) of resampleFloat. Built once from the kernel template (DproKernel), read by the float voices.
    struct FloatKernel
    {
        alignas(16) float b[32][5] = {}, d[32][5] = {};
        FloatKernel() = default;
        explicit FloatKernel(const Low& t)
        {
            constexpr float s = 1.0f / 8388608.0f;
            for(uint32_t ph = 0; ph < 32; ++ph)
            {
                const uint32_t k = 0x334 + ph;
                const int32_t bw[5] = {t.y[k + 32], t.x[k + 96], t.y[k + 128], t.y[k + 192], t.y[k + 224]};
                const int32_t dw[5] = {t.y[k], t.y[k + 64], t.y[k + 96], t.y[k + 160], t.x[k + 192]};
                for(int j = 0; j < 5; ++j) { b[ph][j] = float(bw[j]) * s; d[ph][j] = float(dw[j]) * s; }
            }
        }
    };

    // The resampler's 32 outputs as floats (fractions) for the float voices: lane words at X (the oscillator's lane), positions X:0..31, fractions Y:0..31.
    inline void resampleToFloat(const Low& mem, const FloatKernel& fk, float* const __restrict out)
    {
        FNA_MM_FLOAT_FAST
        constexpr float s23 = 1.0f / 8388608.0f;
        const int32_t* const __restrict X = mem.x.data();
        const int32_t* const __restrict Y = mem.y.data();
        alignas(16) float lane[0x60];
        for(uint32_t i = 0; i < 0x60; ++i) lane[i] = float(X[i]) * s23;
        for(uint32_t i = 0; i < 32; ++i)
        {
            const int32_t frac = sext24(uint32_t(Y[i]));
            const uint32_t ph = uint32_t((frac >> 19) + 16);
            const float fine = float(uint32_t(frac << 5) & 0xffffffu) * s23;   // a signed x unsigned multiply reads the unsigned word as u / 2^23 (0..2)
            const uint32_t p = addr(X[i]);
            float L[5];
            if(p + 4 < 0x60) for(uint32_t j = 0; j < 5; ++j) L[j] = lane[p + j];
            else for(uint32_t j = 0; j < 5; ++j) L[j] = p + j < lowWords ? float(X[p + j]) * s23 : 0.0f;
            const float* const B = fk.b[ph];
            const float* const D = fk.d[ph];
            const float b = L[0] * B[0] + L[1] * B[1] + L[2] * B[2] + L[3] * B[3] + L[4] * B[4];
            const float d = std::clamp(L[0] * D[0] + L[1] * D[1] + L[2] * D[2] + L[3] * D[3] + L[4] * D[4], -1.0f, 1.0f);
            out[i] = b + d * fine;
        }
    }

    // The output filter (outputFilter below, P:$458..$4a7) in float, statement for statement on float registers: three sections of two first-order all-pass
    // branches at half the rate (a polyphase half-band IIR), a fourth all-pass on one branch, and the half sum of the branches (32 in, 16 out). The state is the
    // record's five word pairs as ten floats (x0..x4, y0..y4). No limiter inside (the original's only acts on an overload); the output words are clamped.
    inline void outputFilterFloat(const float* const __restrict in, float* const __restrict st, float* const __restrict out16)
    {
        FNA_MM_FLOAT_FAST
        constexpr float s = 1.0f / 8388608.0f;
        float* const sx = st;
        float* const sy = st + 5;
        float Y[0x24], X[0x24];   // the scratch at $1e.. (index 0 = $1e)
        // ---- section 1: Y:$20 in (with the history Y:$1e, $1f), X:$1e out; state pairs 0 and 1
        Y[0] = sx[0]; Y[1] = sy[0];
        for(int i = 0; i < 32; ++i) Y[2 + i] = in[i];
        Y[34] = 0.0f; Y[35] = 0.0f;
        const auto section13 = [&](const float y1c, const float x0c, float x1, float b) {
            int r0 = 0, r4 = 0, r5 = 2;
            float y0 = Y[r5++];
            float a = Y[r4++];
            for(int i = 0; i < 16; ++i)
            {
                a = a + y0 * x0c; X[r0++] = x1; y0 = Y[r5++];
                { const float t = b; a = a - x1 * x0c; x1 = t; b = Y[r4++]; }
                b = b + y1c * y0; X[r0++] = x1; y0 = Y[r5++];
                { const float t = a; b = b - y1c * x1; x1 = t; a = Y[r4++]; }
            }
            struct R { float a, b, x1; int r0, r4; } res{a, b, x1, r0, r4};
            return res;
        };
        {
            const auto res = section13(float(0x5da6b) * s, float(0x1583e8) * s, sx[1], sy[1]);
            int r0 = res.r0;
            X[r0++] = res.x1;
            X[r0++] = res.b;
            sx[0] = res.a; sy[0] = Y[res.r4];
            sx[1] = res.x1; sy[1] = res.b;
        }
        // ---- section 2: X:$20 and X:$1e in, Y:$1e out; state pair 2
        {
            int r0 = 0, r1 = 2, r4 = 0;
            float y1 = sx[2], b = sy[2];
            const float x1c = float(0x2a8f65) * s, y0c = float(0x4092ff) * s;
            float x0 = X[r1++];
            float a = X[r0++];
            for(int i = 0; i < 16; ++i)
            {
                a = a + y0c * x0; x0 = X[r1++]; Y[r4++] = y1;
                { const float t = b; a = a - y1 * y0c; b = X[r0++]; y1 = t; }
                b = b + x1c * x0; x0 = X[r1++]; Y[r4++] = y1;
                { const float t = a; b = b - y1 * x1c; a = X[r0++]; y1 = t; }
            }
            Y[r4++] = y1;
            Y[r4++] = b;
            sx[2] = y1; sy[2] = b;
        }
        // ---- section 3: Y:$20 in (Y:$1e, $1f from section 2), X:$1e out; state pair 3
        {
            const auto res = section13(float(0x54e3ce) * s, float(0x66e24c) * s, sx[3], sy[3]);
            int r0 = res.r0;
            sx[3] = res.x1;
            X[r0++] = res.x1; sy[3] = res.b;
            X[r0++] = res.b;
        }
        // ---- section 4 and the half sum: X:$1f in; the first output of the loop is the pipeline's stale value (Y:$fe), the 16 outputs follow
        {
            int r0 = 0, r1 = 1;
            const float x1 = float(0x778898) * s;
            float y1 = sx[4], b = sy[4], a = 0.0f;
            float x0 = X[r1++];
            int o = -1;
            for(int i = 0; i < 16; ++i)
            {
                b = b + x1 * x0; x0 = X[r1++];
                { const float store = a; b = b - y1 * x1; a = X[r0++]; if(o >= 0) out16[o] = store; ++o; }
                a = a + b; x0 = X[r1++];
                { const float t = b; a = a * 0.5f; b = X[r0++]; y1 = t; }
            }
            sx[4] = y1; sy[4] = b;
            out16[15] = a;
        }
        // tiny-tail flush (WebAssembly has no flush-to-zero)
        for(int i = 0; i < 10; ++i) if(st[i] > -1.0e-20f && st[i] < 1.0e-20f) st[i] = 0.0f;
    }

    // The resampler in float (the product path since 2026-10-31, owner decision "as long as it sounds the same"; `resample` below stays as the oracle).
    // What P:$421..$457 computes, read from its instruction order: output i reads the five lane words at the address X:i (from the oscillator's position list)
    // and a 32-phase kernel: phase = the fraction word Y:i >> 19 (-16..15), fine = its low 19 bits as an unsigned word (0..2 as the signed x unsigned multiply reads it). The kernel memory holds, per phase,
    // a base kernel B (rows Y1, X3, Y4, Y6, Y7) and a difference kernel D (rows Y0, Y2, Y3, Y5, X6) at 0x344 + phase + 32 row; the output is
    // sum(L B) + lim(sum(L D)) x fine: a five-tap interpolator whose kernel is linearly interpolated between the 32 phases. The words written are the same
    // ones: X:r1 gets the pipeline's stale value (the last pointer built), then the 32 outputs. The pointer list at $47f..$49f, which nothing reads afterwards, is not built.
    inline void resampleFloat(Low& mem, Regs& g)
    {
        FNA_MM_FLOAT_FAST
        constexpr float s46 = 1.0f / 70368744177664.0f, s23 = 1.0f / 8388608.0f;
        uint32_t out = g.r[1];
        mem.putX(out++, 0x344 + (sext24(uint32_t(mem.Y(31))) >> 19));   // the pipeline's stale word: the pointer of the last pointer-list entry
        const int32_t* const __restrict X = mem.x.data();
        const int32_t* const __restrict Y = mem.y.data();
        if(g.kernel != nullptr)
        {
            // the same sums with the kernel as floats (FloatKernel: the template's words; the low memory's kernel words are never written) and the lane
            // converted once: power-of-two scalings only, so every product and sum rounds as below
            const FloatKernel& fk = *g.kernel;
            alignas(16) float lane[0x60];
            for(uint32_t i = 0; i < 0x60; ++i) lane[i] = float(X[i]) * s23;
            for(uint32_t i = 0; i < 32; ++i)
            {
                const int32_t frac = sext24(uint32_t(Y[i]));
                const uint32_t ph = uint32_t((frac >> 19) + 16);
                const float fine = float(uint32_t(frac << 5) & 0xffffffu) * s23;
                const uint32_t p = addr(X[i]);
                float L[5];
                if(p + 4 < 0x60) for(uint32_t j = 0; j < 5; ++j) L[j] = lane[p + j];
                else for(uint32_t j = 0; j < 5; ++j) L[j] = p + j < lowWords ? float(X[p + j]) * s23 : 0.0f;
                const float* const B = fk.b[ph & 31];
                const float* const D = fk.d[ph & 31];
                float d = L[0] * D[0] + L[1] * D[1] + L[2] * D[2] + L[3] * D[3] + L[4] * D[4];
                const float b = L[0] * B[0] + L[1] * B[1] + L[2] * B[2] + L[3] * B[3] + L[4] * B[4];
                d = std::clamp(d, -1.0f, 1.0f);
                const float o = sumUnfused(b, d * fine);   // as the word path rounds it: the product, then the sum (no fused multiply-add here)
                const float w = o * 8388608.0f;
                mem.putX(out++, w >= 8388607.0f ? 0x7fffff : w < -8388608.0f ? -0x800000 : int32_t(w));
            }
            g.r[1] = out;
            return;
        }
        for(uint32_t i = 0; i < 32; ++i)
        {
            const int32_t frac = sext24(uint32_t(Y[i]));
            const uint32_t k = uint32_t(0x344 + (frac >> 19));
            const float fine = float(uint32_t(frac << 5) & 0xffffffu) * s23;   // a signed x unsigned multiply reads the unsigned word as u / 2^23 (0..2)
            const uint32_t p = addr(X[i]);
            float L[5];
            for(uint32_t j = 0; j < 5; ++j) L[j] = p + j < lowWords ? float(X[p + j]) : 0.0f;
            float d = L[0] * float(Y[k]) + L[1] * float(Y[k + 64]) + L[2] * float(Y[k + 96]) + L[3] * float(Y[k + 160]) + L[4] * float(X[k + 192]);
            const float b = L[0] * float(Y[k + 32]) + L[1] * float(X[k + 96]) + L[2] * float(Y[k + 128]) + L[3] * float(Y[k + 192]) + L[4] * float(Y[k + 224]);
            d = std::clamp(d * s46, -1.0f, 1.0f);
            const float o = b * s46 + d * fine;
            const float w = o * 8388608.0f;
            mem.putX(out++, w >= 8388607.0f ? 0x7fffff : w < -8388608.0f ? -0x800000 : int32_t(w));
        }
        g.r[1] = out;
    }

    inline void resample(Low& mem, Regs& g)
    {
        if(g.floatResample) { resampleFloat(mem, g); return; }
        uint32_t r0, r2, r3, r4, r5, r6 = 0, r7;
        // the pointer list: pair i holds (0x344 + the fraction's top bits, the fraction scaled by 32)
        r4 = 0; r2 = 0x47f;
        g.x1 = 0x344; g.x0 = 0x10;
        for(int i = 0; i < 16; ++i)
        {
            g.a = fromWord(g.x1); g.y1 = mem.Y(r4++);                                              // 42b
            g.a = mac(g.a, g.x0, g.y1); mem.putL(r2++, g.b);                                       // 42c
            g.b = fromWord(g.x1); g.y1 = mem.Y(r4++);                                              // 42d
            g.b = mac(g.b, g.x0, g.y1); mem.putL(r2++, g.a);                                       // 42e
        }
        r0 = 0x480;
        g.n[0] = g.r[7]; r7 = r0;
        r3 = addr(mem.X(r6++));
        r4 = addr(mem.X(r0++));
        g.n[4] = 0x20;
        r5 = addr(mem.X(r0++));
        g.n[5] = g.n[4];
        mem.putL(r2++, g.b);                                                                      // 438
        const uint32_t n4 = g.n[4], n5 = g.n[5];
        g.x0 = mem.X(r3++); g.y1 = mem.Y(r4); r4 += n4;                                           // 439
        uint32_t out = g.r[1];
        for(int it = 0; it < 16; ++it)
        {
            int32_t t;
            // 43c
            { const int64_t a = mpy(g.x0, g.y1); const int32_t nx1 = mem.X(r3++); const int32_t ny1 = mem.Y(r4); r4 += n4; g.a = a; g.x1 = nx1; g.y1 = ny1; }
            // 43d
            { const int64_t b = mpy(g.x0, g.y1); mem.putX(out++, wordOf(g.b)); const int32_t ny1 = mem.Y(r4); r4 += n4; g.b = b; g.y1 = ny1; }
            // 43e
            { const int64_t a = mac(g.a, g.y1, g.x1); const int32_t ny1 = mem.X(r4), ny0 = mem.Y(r4); r4 += n4; g.a = a; g.y1 = ny1; g.y0 = ny0; }
            // 43f
            { const int64_t b = mac(g.b, g.y1, g.x1); const int32_t nx0 = mem.X(r3++); const int32_t ny1 = mem.Y(r4); r4 += n4; g.b = b; g.x0 = nx0; g.y1 = ny1; }
            // 440
            { const int64_t a = mac(g.a, g.y0, g.x0); r2 = addr(mem.X(r6++)); g.a = a; }
            // 441
            { const int64_t b = mac(g.b, g.x0, g.y1); const int32_t nx0 = mem.X(r3++); const int32_t ny1 = mem.Y(r4); r4 += n4; g.b = b; g.x0 = nx0; g.y1 = ny1; }
            // 442
            { const int64_t a = mac(g.a, g.x0, g.y1); const int32_t ny1 = mem.X(r4), ny0 = mem.Y(r4); r4 += n4; g.a = a; g.y1 = ny1; g.y0 = ny0; }
            // 443
            { const int64_t b = mac(g.b, g.y0, g.x0); const int32_t nx1 = mem.X(r3++); const int32_t ny0 = mem.Y(r4); r4 += n4; g.b = b; g.x1 = nx1; g.y0 = ny0; }
            // 444
            { const int64_t a = mac(g.a, g.y1, g.x1); r4 = addr(mem.X(r0++)); g.a = a; }
            // 445
            { const int32_t nx0 = mem.X(r2++); const int32_t ny1 = mem.Y(r5); r5 += n5; g.x0 = nx0; g.y1 = ny1; }
            // 446
            { const int64_t b = mac(g.b, g.x1, g.y0); const int32_t nx1 = limitWord(g.a); const int32_t ny0 = mem.Y(r7++); g.b = b; g.x1 = nx1; g.y0 = ny0; }
            // 447
            g.b = macsu(g.b, g.x1, g.y0);
            // 448
            { const int64_t a = mpy(g.x0, g.y1); const int32_t nx1 = mem.X(r2++); const int32_t ny1 = mem.Y(r5); r5 += n5; g.a = a; g.x1 = nx1; g.y1 = ny1; }
            // 449
            { const int64_t b = mpy(g.x0, g.y1); mem.putX(out++, wordOf(g.b)); const int32_t ny1 = mem.Y(r5); r5 += n5; g.b = b; g.y1 = ny1; }
            // 44a
            { const int64_t a = mac(g.a, g.y1, g.x1); const int32_t ny1 = mem.X(r5), ny0 = mem.Y(r5); r5 += n5; g.a = a; g.y1 = ny1; g.y0 = ny0; }
            // 44b
            { const int64_t b = mac(g.b, g.y1, g.x1); const int32_t nx0 = mem.X(r2++); const int32_t ny1 = mem.Y(r5); r5 += n5; g.b = b; g.x0 = nx0; g.y1 = ny1; }
            // 44c
            { const int64_t a = mac(g.a, g.y0, g.x0); r3 = addr(mem.X(r6++)); g.a = a; }
            // 44d
            { const int64_t b = mac(g.b, g.x0, g.y1); const int32_t nx0 = mem.X(r2++); const int32_t ny1 = mem.Y(r5); r5 += n5; g.b = b; g.x0 = nx0; g.y1 = ny1; }
            // 44e
            { const int64_t a = mac(g.a, g.x0, g.y1); const int32_t ny1 = mem.X(r5), ny0 = mem.Y(r5); r5 += n5; g.a = a; g.y1 = ny1; g.y0 = ny0; }
            // 44f
            { const int64_t b = mac(g.b, g.y0, g.x0); const int32_t nx1 = mem.X(r2++); const int32_t ny0 = mem.Y(r5); r5 += n5; g.b = b; g.x1 = nx1; g.y0 = ny0; }
            // 450
            { const int64_t a = mac(g.a, g.y1, g.x1); r5 = addr(mem.X(r0++)); g.a = a; }
            // 451
            { const int32_t nx0 = mem.X(r3++); const int32_t ny1 = mem.Y(r4); r4 += n4; g.x0 = nx0; g.y1 = ny1; }
            // 452
            { const int64_t b = mac(g.b, g.x1, g.y0); const int32_t nx1 = limitWord(g.a); const int32_t ny0 = mem.Y(r7++); g.b = b; g.x1 = nx1; g.y0 = ny0; }
            // 453
            g.b = macsu(g.b, g.x1, g.y0);
            (void)t;
        }
        g.r[6] = g.n[6];
        mem.putX(out++, wordOf(g.b));                                                             // 455
        g.r[7] = g.n[0];
        g.r[1] = out;
        g.r[0] = r0; g.r[2] = r2; g.r[3] = r3; g.r[4] = r4; g.r[5] = r5;
        (void)r7;
    }

    // P:$458..$4a7: the output filter, a cascade of four all-pass sections over 32 input samples (Y:$20..$3f) that halves the rate: 16 output
    // words at Y:$100, $102 .. $11e (the left channel only; the original also writes the pipeline's first value to Y:$fe), state in five word
    // pairs (x, y) at the record (r6 .. r6+4, `state`). Scratch: Y:$1e.. and X:$1e.. . Works on the low memory `mem`.
    struct FilterState { std::array<int32_t, 5> x{}, y{}; };
    inline void outputFilter(Low& mem, FilterState& st)
    {
        int32_t x0, x1, y0, y1;
        int64_t a, b;
        uint32_t r0, r1, r4, r5, r7;
        // ---- section 1: Y:$20 in, X:$1e out; state pair 0 and 1 ----------------------------------------------------------------------------
        r4 = 0x1e; r5 = 0x20; r0 = r4;
        x1 = st.x[0]; x0 = st.y[0];                                                               // 45b
        mem.putY(r4++, x1);                                                                       // 45c
        mem.putY(r4--, x0);                                                                       // 45d
        x1 = st.x[1]; x0 = st.y[1];                                                               // 45e
        b = fromWord(x0); y0 = mem.Y(r5++);                                                       // 45f
        a = fromWord(mem.Y(r4++));                                                                // 460
        y1 = 0x5da6b; x0 = 0x1583e8;                                                              // 461, 463
        const auto allPass1 = [&](const bool lastWrites) {
            for(int i = 0; i < 16; ++i)
            {
                { const int64_t na = mac(a, y0, x0); mem.putX(r0++, x1); y0 = mem.Y(r5++); a = na; }                                            // 467 / 48f
                { const int64_t na = mac(a, -int64_t(x1), x0); const int32_t nx1 = limitWord(b); b = fromWord(mem.Y(r4++)); x1 = nx1; a = na; }       // 468 / 490
                { const int64_t nb = mac(b, y1, y0); mem.putX(r0++, x1); y0 = mem.Y(r5++); b = nb; }                                            // 469 / 491
                { const int64_t nb = mac(b, -int64_t(y1), x1); const int32_t nx1 = limitWord(a); a = fromWord(mem.Y(r4++)); x1 = nx1; b = nb; }       // 46a / 492
            }
            (void)lastWrites;
        };
        allPass1(false);
        mem.putX(r0++, x1);                                                                       // 46b
        mem.putX(r0++, limitWord(b)); y0 = mem.Y(r4++);                                           // 46c
        st.x[0] = limitWord(a);                                                                   // 46d
        { const int32_t store = y0; a = fromWord(x1); st.y[0] = store; }                          // 46e
        r1 = 0x20;                                                                                // 46f
        st.x[1] = limitWord(a); st.y[1] = limitWord(b);                                           // 470
        // ---- section 2: X:$20 and X:$1e in, Y:$1e out; state pair 2 ---------------------------------------------------------------------
        r0 = 0x1e; r4 = r0;
        y1 = st.x[2]; y0 = st.y[2];                                                               // 473
        b = fromWord(y0); x0 = mem.X(r1++);                                                       // 474
        a = fromWord(mem.X(r0++));                                                                // 475
        x1 = 0x2a8f65; y0 = 0x4092ff;                                                             // 476, 478
        for(int i = 0; i < 16; ++i)
        {
            { const int64_t na = mac(a, y0, x0); const int32_t nx0 = mem.X(r1++); mem.putY(r4++, y1); a = na; x0 = nx0; }                      // 47c
            { const int64_t na = mac(a, -int64_t(y1), y0); const int64_t nb = fromWord(mem.X(r0++)); const int32_t ny1 = limitWord(b); a = na; b = nb; y1 = ny1; }   // 47d
            { const int64_t nb = mac(b, x1, x0); const int32_t nx0 = mem.X(r1++); mem.putY(r4++, y1); b = nb; x0 = nx0; }                      // 47e
            { const int64_t nb = mac(b, -int64_t(y1), x1); const int64_t na = fromWord(mem.X(r0++)); const int32_t ny1 = limitWord(a); b = nb; a = na; y1 = ny1; }   // 47f
        }
        mem.putY(r4++, y1);                                                                       // 480
        { const int32_t store = limitWord(b); a = fromWord(y1); mem.putY(r4++, store); }          // 481
        r5 = 0x20;                                                                                // 482
        st.x[2] = limitWord(a); st.y[2] = limitWord(b);                                           // 483
        // ---- section 3: Y:$20 in, X:$1e out; state pair 3 --------------------------------------------------------------------------------
        r4 = 0x1e; r0 = r4;
        x1 = st.x[3]; x0 = st.y[3];                                                               // 486
        b = fromWord(x0); y0 = mem.Y(r5++);                                                       // 487
        a = fromWord(mem.Y(r4++));                                                                // 488
        y1 = 0x54e3ce; x0 = 0x66e24c;                                                             // 489, 48b
        allPass1(false);
        st.x[3] = x1;                                                                             // 493
        { mem.putX(r0++, x1); st.y[3] = limitWord(b); }                                           // 494
        mem.putX(r0++, limitWord(b));                                                             // 495
        // ---- section 4 and the output: X:$1f in, writes Y:$fe, $100 .. $11e ---------------------------------------------------------------
        r0 = 0x1e; r1 = 0x1f; r7 = 0xfe;
        x1 = 0x778898;                                                                            // 49a
        y1 = st.x[4]; y0 = st.y[4];                                                               // 49c
        b = fromWord(y0); x0 = mem.X(r1++);                                                       // 49d
        for(int i = 0; i < 16; ++i)
        {
            { const int64_t nb = mac(b, x1, x0); const int32_t nx0 = mem.X(r1++); b = nb; x0 = nx0; }                                          // 4a0
            { const int64_t nb = mac(b, -int64_t(y1), x1); const int32_t store = limitWord(a); const int64_t na = fromWord(mem.X(r0++)); mem.putY(r7, store); r7 += 2; b = nb; a = na; }  // 4a1
            { const int64_t na = wrap56(a + b); const int32_t nx0 = mem.X(r1++); a = na; x0 = nx0; }                                           // 4a2
            { const int64_t na = asr(a, 1); const int64_t nb = fromWord(mem.X(r0++)); const int32_t ny1 = limitWord(b); a = na; b = nb; y1 = ny1; }   // 4a3
        }
        st.x[4] = y1;                                                                             // 4a4
        st.y[4] = limitWord(b);                                                                   // 4a5
        mem.putY(r7, limitWord(a));                                                               // 4a6
        (void)r4; (void)r1; (void)r5;
    }

    // INSERT: `width` low bits of src go into the accumulator at bit `offset` (control word co: width = bits 17:12, offset = bits 5:0 of the 56-bit register).
    inline int64_t insertField(const int32_t co, const int32_t src, const int64_t acc)
    {
        const int width = (co >> 12) & 0x3f, offset = co & 0x3f;
        const uint64_t mask = (uint64_t(1) << width) - 1;
        uint64_t d = uint64_t(acc) & 0xffffffffffffffull;
        d &= ~(mask << offset);
        d |= (uint64_t(uint32_t(src) & 0xffffffu) & mask) << offset;
        return wrap56(int64_t(d));
    }

    // The wave memory the DDRW and DENS oscillators read: Y:$14ffcb..$16ffff (the same words are X memory), see DproWaves in fnaMmDproRom.h.
    template<class WaveFn>
    inline int32_t memY(const Low& mem, const WaveFn& wave, const uint32_t a) { return a < lowWords ? mem.Y(a) : wave(a); }

    // P:$408..$420: the DPRO-DENS waveform stage. Reads two interleaved Y streams (pointers r4 and r5, modulo m4 and m5) through the control word at X:$fc,
    // interpolates with the weight in x0 (and the gain in y1) and writes n2 + 2 words to X:$1f.. . Falls into the resampler (P:$421, `resample`).
    template<class WaveFn>
    inline void densStage(Low& mem, Regs& g, const WaveFn& wave)
    {
        uint32_t r0, r2;
        uint32_t r4 = g.r[4], r5 = g.r[5];
        const uint32_t m4 = g.m[4], m5 = g.m[5];
        r2 = 0xfc; r0 = 0x1f;
        g.x1 = 0x8000; g.y0 = 0x8008;
        mem.putX(r2, g.y0); r2 = (r2 + 1) & 0xffffff;                                              // 40e
        mem.putX(r2, g.x0); r2 = (r2 - 1) & 0xffffff;                                              // 40f
        g.b = fromWord(mem.X(r0)); g.y0 = memY(mem, wave, r5); r5 = advance(r5, 1, m5);              // 410
        { const int64_t a = mpy(g.x1, g.y0); const int32_t nx0 = mem.X(r2); r2 = (r2 + 1) & 0xffffff; const int32_t ny0 = memY(mem, wave, r5); r5 = advance(r5, 1, m5); g.a = a; g.x0 = nx0; g.y0 = ny0; }  // 411
        g.a = insertField(g.x0, g.y0, g.a);                                                        // 412
        for(uint32_t i = 0; i < g.n[2]; ++i)
        {
            mem.putX(r0++, limitWord(g.b)); g.y0 = memY(mem, wave, r5); r5 = advance(r5, 1, m5);   // 415
            { const int64_t a = mpy(g.x1, g.y0); g.x0 = wrap24(int64_t(loWord(g.a))); g.a = a; }  // 416
            { const int64_t b = mpy(g.x0, g.y1); const int32_t nx0 = mem.X(r2); r2 = (r2 - 1) & 0xffffff; const int32_t ny0 = memY(mem, wave, r4); r4 = advance(r4, 1, m4); g.b = b; g.x0 = nx0; g.y0 = ny0; }   // 417
            { const int64_t b = mac(g.b, g.y0, g.x0); const int32_t nx0 = mem.X(r2); r2 = (r2 + 1) & 0xffffff; const int32_t ny0 = memY(mem, wave, r5); r5 = advance(r5, 1, m5); g.b = b; g.x0 = nx0; g.y0 = ny0; }   // 418
            g.a = insertField(g.x0, g.y0, g.a);                                                    // 419
        }
        mem.putX(r0++, limitWord(g.b));                                                            // 41a
        g.x0 = wrap24(int64_t(loWord(g.a)));                                                       // 41b
        { const int64_t b = mpy(g.x0, g.y1); const int32_t nx0 = mem.X(r2); r2 = (r2 - 1) & 0xffffff; const int32_t ny0 = memY(mem, wave, r4); r4 = advance(r4, 1, m4); g.b = b; g.x0 = nx0; g.y0 = ny0; }   // 41c
        g.b = mac(g.b, g.y0, g.x0); g.n[6] = g.r[6];                                               // 41d
        g.m[4] = g.m[0]; g.m[5] = g.m[4];                                                          // 41e
        mem.putX(r0++, limitWord(g.b));                                                            // 420
        g.r[0] = r0; g.r[2] = r2; g.r[4] = r4; g.r[5] = r5;
        resample(mem, g);
    }

    // The DPRO-DENS waveform stage for the product path (g.floatResample): the same lane words as densStage, read for meaning instead of instruction by
    // instruction. Lane X:$20 + i (i = 0..36) = the 16-bit sample made of the low bytes of the stream-5 words 2i and 2i + 1, times the gain y1, plus the
    // stream-4 word i times the weight x0 (integer, the same products and the same limiter: bit-exact); X:$1f keeps its word.
    // `words` / `base` / `count`: the wave memory (DproWaveMemory::data) read directly; addresses below lowWords read the low Y memory.
    inline void densLane(Low& mem, Regs& g, const int32_t* const __restrict words, const uint32_t base, const uint32_t count)
    {
        const int32_t* const __restrict lowY = mem.y.data();
        const auto read = [&](const uint32_t a) { return a < lowWords ? lowY[a] : (a - base < count ? words[a - base] : 0); };
        const auto stream = [&](uint32_t r, const uint32_t m, int32_t* const __restrict dst, const size_t n) {
            // the common case: the whole window inside the wave words, no wrap (a straight copy; the same words as the general path)
            const uint32_t lastLinear = r + uint32_t(n) - 1;
            const bool noWrap = m == 0xffffff ? lastLinear <= 0xffffff : lastLinear <= (r & ~moduloMask(m)) + m;
            if(noWrap && r >= lowWords && r >= base && lastLinear - base < count) { const int32_t* const src = words + (r - base); for(size_t k = 0; k < n; ++k) dst[k] = src[k]; return; }
            if(m == 0xffffff) { for(size_t k = 0; k < n; ++k) { dst[k] = read(r); r = (r + 1) & 0xffffff; } return; }
            const uint32_t mask = moduloMask(m), lower = r & ~mask, upper = lower + m, step = (1u & mask) != 0 ? m + 1 : 0;
            for(size_t k = 0; k < n; ++k)
            {
                dst[k] = read(r);
                uint32_t v = r + 1;
                if(v > upper) v -= step;
                r = v & 0xffffff;
            }
        };
        int32_t s5[74], s4[37];
        stream(g.r[5], g.m[5], s5, 74);
        stream(g.r[4], g.m[4], s4, 37);
        const int64_t gain = g.y1, weight = g.x0;
        mem.putX(0xfc, 0x8008); mem.putX(0xfd, g.x0);
        for(uint32_t i = 0; i < 37; ++i)
        {
            const int64_t sample = sext24((uint32_t(s5[2 * i] & 0xff) << 16) | (uint32_t(s5[2 * i + 1] & 0xff) << 8));
            mem.x[0x20 + i] = limitWord(wrap56(2 * sample * gain + 2 * int64_t(s4[i]) * weight));   // a limited word: putX's wrap is a no-op
        }
        g.n[6] = g.r[6];
        g.m[4] = g.m[0]; g.m[5] = g.m[4];
    }

    // P:$3ec..$407: the DPRO-DDRW waveform stage: two Y streams (pointers r4 and r5, modulo m4 and m5) morphed by a ramp (x1 per step, starting at b), the
    // lane scaled by the record's gain pair (X(+0x31) and X(+0x30)); falls into the resampler. n2 + 1 words are produced at X:$1f.. .
    template<class WaveFn>
    inline void ddrwStage(Low& mem, Regs& g, const int32_t gainX31, const int32_t gainX30, const WaveFn& wave)
    {
        uint32_t r4 = g.r[4], r5 = g.r[5], r0 = 0x1f;
        const uint32_t m4 = g.m[4], m5 = g.m[5];
        g.a = fromWord(mem.X(0x1f));
        if(g.floatResample && g.n[2] <= 64)
        {
            // the product path: the two streams gathered first (the modulo step with its mask computed once), then the same arithmetic on them;
            // word for word the loop below
            int32_t s4[64], s5[64];
            const auto gather = [&](uint32_t r, const uint32_t m, int32_t* const __restrict dst, const uint32_t n) {
                // the common case: the whole window inside the wave words and not wrapping (a straight copy of the same words)
                if(g.waveWords != nullptr && r >= g.waveBase && r + n <= g.waveBase + g.waveCount)
                {
                    const uint32_t last = r + n - 1;
                    if(m == 0xffffff ? last <= 0xffffff : last <= (r & ~moduloMask(m)) + m)
                    {
                        const int32_t* const src = g.waveWords + (r - g.waveBase);
                        for(uint32_t k = 0; k < n; ++k) dst[k] = src[k];
                        return (r + n) & 0xffffff;
                    }
                }
                if(m == 0xffffff) { for(uint32_t k = 0; k < n; ++k) { dst[k] = memY(mem, wave, r); r = (r + 1) & 0xffffff; } return r; }
                const uint32_t mask = moduloMask(m), upper = (r & ~mask) + m, step = (1u & mask) != 0 ? m + 1 : 0;
                for(uint32_t k = 0; k < n; ++k) { dst[k] = memY(mem, wave, r); uint32_t v = r + 1; if(v > upper) v -= step; r = v & 0xffffff; }
                return r;
            };
            const uint32_t n = g.n[2];
            r4 = gather(r4, m4, s4, n);
            r5 = gather(r5, m5, s5, n);
            // the morph in float (owner decision 2026-10-31, "as long as it sounds the same"): lane word i + 1 = floor(s4 w + s5 (1 - w)), the weight w = the
            // limited ramp word (b + i x1: 56-bit control arithmetic as the oracle), X:$1f kept. Then the gain stage (P:$3fa..$405) on the word, exactly: the
            // pair (X(+0x31), X(+0x30)) is a two-word gain (typically 13 and 1.2 million: about 13 / 2^23 x 1.2e6 / 2), and the product with the first word
            // is truncated to a whole word before the second multiply: the machine's coarse lane steps, which are its sound, so they stay. The 56-bit
            // accumulator's left shift by 22 wraps like the original's.
            {
                FNA_MM_FLOAT_FAST
                int64_t b = g.b;
                const int32_t x1 = g.x1;
                int32_t* const lane = mem.x.data() + 0x20;
                for(uint32_t i = 0; i < n; ++i)
                {
                    const float w = float(limitWord(b)) * (1.0f / 8388608.0f);
                    b = wrap56(b + fromWord(x1));
                    const float v = float(s5[i]) + w * float(s4[i] - s5[i]);
                    const int32_t m = v >= 8388607.0f ? 0x7fffff : v < -8388608.0f ? -0x800000 : int32_t(std::floor(v));
                    const int32_t y0 = limitWord(mpy(gainX31, m));
                    lane[i] = limitWord(asl(mpy(gainX30, y0), 0x16));
                }
                g.b = b;
            }
            g.m[4] = 0xffffff; g.m[5] = g.m[4];
            g.n[6] = g.r[6];
            g.r[0] = 0x23 + n; g.r[2] = 0x20 + n; g.r[4] = r4; g.r[5] = r5;
            resample(mem, g);
            return;
        }
        else
        for(uint32_t i = 0; i < g.n[2]; ++i)
        {
            { const int64_t b = wrap56(g.b + fromWord(g.x1)); const int32_t nx0 = limitWord(g.b); const int32_t ny0 = memY(mem, wave, r4); r4 = advance(r4, 1, m4); g.b = b; g.x0 = nx0; g.y0 = ny0; }                          // 3f0
            { const int64_t a = mpy(g.y0, g.x0); mem.putX(r0++, limitWord(g.a)); const int32_t ny0 = memY(mem, wave, r5); r5 = advance(r5, 1, m5); g.a = a; g.y0 = ny0; }                                    // 3f1
            g.a = wrap56(g.a + fromWord(g.y0));                                                                                                                                                           // 3f2
            g.a = mac(g.a, -int64_t(g.y0), g.x0);                                                                                                                                                         // 3f3
        }
        g.m[4] = 0xffffff; g.m[5] = g.m[4];
        mem.putX(r0++, limitWord(g.a));                                                                                                                                                                   // 3f7
        r0 = 0x20; uint32_t r2 = r0;
        g.x1 = gainX31;                                                                                                                                                                                   // 3fa
        g.x0 = mem.X(r0++);                                                                                                                                                                               // 3fb
        { const int64_t a = mpy(g.x1, g.x0); g.x0 = mem.X(r0++); g.a = a; }                                                                                                                              // 3fc
        g.y1 = gainX30;                                                                                                                                                                                   // 3fd
        { const int64_t a = mpy(g.x1, g.x0); g.x0 = mem.X(r0++); g.y0 = limitWord(g.a); g.a = a; }                                                                                                       // 3fe
        g.b = mpy(g.y1, g.y0);                                                                                                                                                                            // 3ff
        g.b = asl(g.b, 0x16);                                                                                                                                                                             // 400
        for(uint32_t i = 0; i < g.n[2]; ++i)
        {
            { const int64_t a = mpy(g.x1, g.x0); g.x0 = mem.X(r0++); g.y0 = limitWord(g.a); g.a = a; }                                                                                                   // 403
            { const int64_t b = mpy(g.y1, g.y0); mem.putX(r2++, limitWord(g.b)); g.b = b; }                                                                                                               // 404
            g.b = asl(g.b, 0x16);                                                                                                                                                                         // 405
        }
        g.n[6] = g.r[6];                                                                                                                                                                                  // 406
        g.r[0] = r0; g.r[2] = r2; g.r[4] = r4; g.r[5] = r5;
        resample(mem, g);
    }
}
