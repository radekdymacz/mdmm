#pragma once
// Monomachine SID-6581 in float (the product path since 2026-10-31, owner decision "as long as it sounds the same"; the integer transliteration
// fnaMmSid.h stays as the test oracle, docs/MACHINES.md "SID-6581 (Monomachine) machine DSP review").
//
// What the machine is, in DSP terms: two 24-bit phase accumulators at 12 times the output rate (the second hard-synchronised to the first, or free),
// one of five shapers on the phases (triangle, saw, pulse with a swept width, the measured combined-wave table, sampled noise) or the ring product
// |x y|, and a fifth-order IIR decimator (fnaMmDecimatorFloat.h) down to the output rate. The increments are computed once per block by the original's
// integer control path (Sid6581::increments: pitch exact, as the hardware); the phases stay exact 24-bit integers (a uint32 shifted left by 8 wraps for
// free); the shapers and the decimator are float. The noise registers run the original's integer shift registers (96 rotations a block).
#include "fnaMmDecimatorFloat.h"
#include "fnaMmSid.h"
#include <algorithm>
#include <cmath>
#include <cstdint>


namespace fna::mm
{
    struct Sid6581Float
    {
        // The machine's output level relative to the original's word scale (one place for the later move to plug-in levels).
        static constexpr float kOutputLevel = 1.0f;
        static constexpr size_t lane = Sid6581::lane;
        // Record float state: fs[0..4] the decimator's sections.
        static constexpr size_t kState = 0;

        static void init(Record& r)
        {
            Sid6581::init(r);
            for(size_t i = 0; i < 5; ++i) r.fs[kState + i] = 0.0f;
        }
        static void trigger(Record& r) { Sid6581::trigger(r); }

        static float waveAt(const SidWaveTable& T, const int32_t lx) { return float(T[(uint32_t(lx) & 0xffffff) >> 12]) * (1.0f / 8388608.0f); }
        // The decimator is built once, outside render (a function-local static in render, beside the lambdas, crashed MSVC).
        static const FloatDecimator& decimator(const SidTables& t)
        {
            static const FloatDecimator filter(t.filter->coefficients(), t.filter->inputGain(), 10, 6, double(kOutputLevel));
            return filter;
        }

        // Split in three functions (the one body made MSVC 14.44 fail with an internal compiler error, C1001, at its opening brace).
        // The two phase lanes
        static void lanes(Record& r, const int32_t first, const int32_t second, int32_t* const laneX, int32_t* const laneY)
        {
            FNA_MM_FLOAT_FAST
            // ---- the two phase lanes (exact: 24-bit phases as the top 24 bits of a uint32) ---------------------------------------------------------------
            uint32_t pa = uint32_t(r.y(Sid6581::kPhaseA)) << 8, pb = uint32_t(r.y(Sid6581::kPhaseB)) << 8;
            const uint32_t i1 = uint32_t(first) << 8, i2 = uint32_t(second) << 8;
            if(r.y(8) >= 0x400000)
            {
                // hard sync: lane Y advances by the first increment; when it wraps (an unsigned carry out of the 24-bit phase) lane X restarts
                // (written without a lambda: MSVC 14.44 hit an internal compiler error on this function)
                for(size_t k = 0; k < lane; ++k)
                {
                    const uint32_t nb = pb + i1; const bool carry = nb < pb && first > 0; pb = nb; pa += i2; if(carry) pa = 0;
                    laneY[k] = int32_t(pb) >> 8;
                    laneX[k] = int32_t(pa) >> 8;
                }
            }
            else
            {
                for(size_t k = 0; k < lane; ++k)   // the k-th phase directly (no recurrence: vectorisable)
                {
                    laneY[k] = int32_t(pb + uint32_t(k) * i2) >> 8;
                    laneX[k] = int32_t(pa + uint32_t(k) * i1) >> 8;
                }
                pb += uint32_t(lane) * i2; pa += uint32_t(lane) * i1;
            }
            r.y(Sid6581::kPhaseB) = int32_t(pb) >> 8;
            r.y(Sid6581::kPhaseA) = int32_t(pa) >> 8;
        }

        // The shaper: the lanes to the 192 float samples y
        static void shape(Record& r, const SidTables& t, int32_t* const laneX, int32_t* const laneY, float* const y)
        {
            FNA_MM_FLOAT_FAST
            // ---- the shaper: lanes -> 192 float samples ------------------------------------------------------------------------------------------------
            constexpr float s = 1.0f / 8388608.0f;
            if((r.y(8) & 0x200000) != 0)
            {
                // ring: |X[k] Y[k - 2]| (the original's pipelined loads pair a phase with the other lane two samples back; the first two with Y[0])
                y[0] = std::fabs(float(laneX[0]) * float(laneY[0])) * (s * s);
                y[1] = std::fabs(float(laneX[1]) * float(laneY[0])) * (s * s);
                for(size_t k = 2; k < lane; ++k) y[k] = std::fabs(float(laneX[k]) * float(laneY[k - 2])) * (s * s);
            }
            else
            {
                const uint32_t w = uint32_t(r.y(7)) & 0xffffff;   // unsigned, as the original's compare: a negative word sorts above every threshold (noise)
                if(w < 0x199999) for(size_t k = 0; k < lane; ++k) y[k] = 2.0f * std::fabs(float(laneX[k]) * s) - 1.0f;   // triangle
                else if(w < 0x333333) for(size_t k = 0; k < lane; ++k) y[k] = float(laneX[k]) * s;                       // saw
                else if(w < 0x4ccccc)
                {
                    // pulse: 128 (x - width), clipped; the width phase sweeps by word +5 and is offset by twice word +4 (integer, once per block)
                    int64_t a = asr(fromWord(r.y(5)), 9);
                    a = addWord(a, r.y(Sid6581::kWidthPhase));
                    r.y(Sid6581::kWidthPhase) = a1(a);
                    a = addWord(a, r.y(4));
                    a = addWord(a, r.y(4));
                    const float width = float(limitWord(abs56(fromWord(a1(a))))) * s;
                    for(size_t k = 0; k < lane; ++k) y[k] = std::clamp((float(laneX[k]) * s - width) * 128.0f, -1.0f, 1.0f);
                }
                else if(w < 0x666666)
                {
                    // combined: the measured table by the top 12 bits of every second phase; each word written twice, two pairs behind (the first two pairs
                    // repeat: the original's pipelined loads)
                    const SidWaveTable& T = *t.wave;
                    const float t0 = waveAt(T, laneX[0]), t2 = waveAt(T, laneX[2]);
                    y[0] = y[1] = t0; y[2] = y[3] = t2; y[4] = y[5] = t0; y[6] = y[7] = t2;
                    for(size_t p = 4; p < lane / 2; ++p) y[2 * p] = y[2 * p + 1] = waveAt(T, laneX[2 * (p - 2)]);
                }
                else
                {
                    Sid6581::noise(r, laneX, laneY);
                    for(size_t k = 0; k < lane; ++k) y[k] = float(laneY[k]) * s;
                }
            }
        }

        static void render(Record& r, const int64_t inc, const SidTables& t, int32_t* const out)
        {
            if(!t.filter->original()) { Sid6581::render(r, inc, t, out); return; }   // the independent build's designed filter: the double-precision path
            int32_t first = 0, second = 0;
            Sid6581::increments(r, inc, t, first, second);
            int32_t laneX[lane], laneY[lane];
            alignas(16) float y[lane];
            lanes(r, first, second, laneX, laneY);
            shape(r, t, laneX, laneY, y);
            runFloatDecimator(&r.fs[kState], decimator(t), y, 16, out);
        }
    };
}
