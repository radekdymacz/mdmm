#pragma once
// The Monomachine decimating filter of the oscillator machines (SID-6581; DPRO-WAVE and DPRO-BBOX run the same routine with other constants,
// docs/MACHINES.md (SID-6581 (Monomachine) machine DSP review)): a cascade of coupled sections over three state pairs, fed by a stream of samples at 2 + innerLoops times the output
// rate and producing one frame per outer iteration. The structure is the original's software pipeline (the loads for the next instruction are
// issued with the current one), so every statement below is one instruction and all its sources are read before any of its results is written.
// The comments carry the instruction offsets of the SID-6581 copy of the routine (P:$146431..$146460).
#include "fnaMmDsp.h"
#include <cstddef>
#include <cstdint>

namespace fna::mm
{
    struct DecimatorSpec
    {
        int innerLoops;        // SID-6581: 10 (12 input samples per frame); DPRO: 2 (4 per frame)
        int outputShift;       // SID-6581: 6; DPRO: 5
        size_t frames;         // outer iterations: 16
    };

    // The five state words (the original keeps them in two X pairs and one X word at $f0..$f4) and the ten coefficient words, input gain x1.
    struct DecimatorState { int32_t w[5]; };

    // Reads `Y` (modulo `inputSize`) and writes every frame twice to `out` (left, right).
    inline void runDecimator(DecimatorState& state, const int32_t* const coefficients, const int32_t inputGain, const DecimatorSpec& spec,
                             const int32_t* const Y, const size_t inputSize, int32_t* const out)
    {
        int32_t X[16] = {};                         // the five state words live at X[4..8] (address $f0..$f4 minus $ec)
        constexpr int base = 4;
        int r1 = base + 0, r2 = base + 2, r3 = base + 4;
        X[r1] = state.w[0]; X[r1 + 1] = state.w[1];
        X[r2] = state.w[2]; X[r2 + 1] = state.w[3];
        X[r3] = state.w[4];
        size_t r5 = 0, r4 = 0;
        const auto adv = [&](const size_t n) { r5 = (r5 + n) % 10; };
        const int32_t x1 = inputGain;
        int32_t x0 = 0, y0 = 0, y1 = 0;
        int64_t a = 0, b = 0;
        size_t o = 0;
        const auto neg = [](const int32_t p, const int32_t q) { return wrap56(-mulSS(p, q)); };
        for(size_t outer = 0; outer < spec.frames; ++outer)
        {
            x0 = X[r1++]; y0 = coefficients[r5]; adv(2);                                                         // 431
            a = neg(y0, x0); x0 = X[r1--]; y0 = coefficients[r5]; adv(2);                                         // 432
            a = wrap56(a + neg(y0, x0)); X[r1++] = x0; y1 = Y[r4]; r4 = (r4 + 1) % inputSize;               // 433
            a = asl(a, 1);                                                                             // 434
            a = roundAcc(wrap56(a + mulSS(y1, x1))); x0 = X[r2++]; y0 = coefficients[r5]; adv(2);                 // 435
            for(int k = 0; k < spec.innerLoops; ++k)
            {
                b = neg(y0, x0); x0 = X[r2--]; y0 = coefficients[r5]; adv(2);                                      // 438
                b = wrap56(b + neg(y0, x0)); X[r2++] = x0;                                              // 439
                b = asl(b, 1); X[r1--] = limitWord(a);                                                  // 43a
                b = roundAcc(wrap56(b + mulSS(y1, x1))); x0 = X[r3]; y0 = coefficients[r5]; adv(2);                // 43b
                { const int32_t t = limitWord(b); b = neg(y0, x0); X[r2--] = t; }                       // 43d
                b = asl(b, 1);                                                                          // 43e
                b = roundAcc(wrap56(b + mulSS(y1, x1))); x0 = X[r1++]; y0 = coefficients[r5]; adv(2);              // 43f
                a = neg(y0, x0); x0 = X[r1--]; y0 = coefficients[r5]; adv(2);                                      // 440
                a = wrap56(a + neg(y0, x0)); X[r1++] = x0; y1 = Y[r4]; r4 = (r4 + 1) % inputSize;            // 441
                a = asl(a, 1); X[r3] = limitWord(b);                                                    // 442
                a = roundAcc(wrap56(a + mulSS(y1, x1))); x0 = X[r2++]; y0 = coefficients[r5]; adv(2);              // 443
            }
            b = neg(y0, x0); x0 = X[r2--]; y0 = coefficients[r5]; adv(2);                                          // 444
            b = wrap56(b + neg(y0, x0)); X[r2++] = x0;                                                  // 445
            b = asl(b, 1); X[r1--] = limitWord(a);                                                      // 446
            b = roundAcc(wrap56(b + mulSS(y1, x1))); x0 = X[r3]; y0 = coefficients[r5]; adv(2);                    // 447
            { const int32_t t = limitWord(b); b = neg(y0, x0); X[r2--] = t; }                           // 449
            b = asl(b, 1);                                                                              // 44a
            b = roundAcc(wrap56(b + mulSS(y1, x1))); x0 = X[r1++]; y0 = coefficients[r5]; adv(1);                  // 44b
            { const int32_t t = limitWord(b); a = neg(y0, x0); X[r3] = t; y0 = coefficients[r5]; adv(1); }         // 44d
            b = mulSS(y0, x0); x0 = X[r1--]; y0 = coefficients[r5]; adv(1);                                        // 44e
            a = wrap56(a + neg(y0, x0)); X[r1++] = x0; y0 = coefficients[r5]; adv(1);                              // 44f
            a = asl(a, 1); y1 = Y[r4]; r4 = (r4 + 1) % inputSize;                                            // 450
            a = roundAcc(wrap56(a + mulSS(y1, x1)));                                                    // 451
            b = wrap56(b + mulSS(y0, x0)); x0 = X[r2++]; y0 = coefficients[r5]; adv(1);                            // 452
            { const int32_t t = limitWord(a); a = neg(y0, x0); X[r1--] = t; y0 = coefficients[r5]; adv(1); }       // 453
            b = wrap56(b + mulSS(y0, x0)); x0 = X[r2--]; y0 = coefficients[r5]; adv(1);                            // 454
            a = wrap56(a + neg(y0, x0)); X[r2++] = x0; y0 = coefficients[r5]; adv(1);                              // 455
            a = asl(a, 1);                                                                              // 456
            a = roundAcc(wrap56(a + mulSS(y1, x1)));                                                    // 457
            b = wrap56(b + mulSS(y0, x0)); x0 = X[r3]; y0 = coefficients[r5]; adv(1);                              // 458
            { const int32_t t = limitWord(a); a = neg(y0, x0); X[r2--] = t; y0 = coefficients[r5]; adv(1); }       // 459
            a = asl(a, 1);                                                                              // 45a
            a = roundAcc(wrap56(a + mulSS(y1, x1)));                                                    // 45b
            b = wrap56(b + mulSS(y0, x0));                                                              // 45c
            b = asl(b, spec.outputShift);                                                                              // 45d
            X[r3] = limitWord(a); out[o++] = limitWord(b);                                              // 45f
            out[o++] = limitWord(b);                                                                    // 460
        }
        state.w[0] = X[r1]; state.w[1] = X[r1 + 1];
        state.w[2] = X[r2]; state.w[3] = X[r2 + 1];
        state.w[4] = X[r3];
    }
}
