#pragma once
// Shared pieces of the Monomachine DPRO machines (docs/MACHINES.md (DPRO machines (Monomachine DigiPRO): sample-asset audit and machine DSP review)): the 12-bit packed-sample reader with linear interpolation,
// the decimating filter call, and the small DSP idioms (logical shifts, compare flags) that DPRO-WAVE and DPRO-BBOX have in common.
// All arithmetic is the integer arithmetic of the original (fnaMmDsp.h).
#include "fnaMmDecimator.h"
#include "fnaMmDproRom.h"
#include "fnaMmDsp.h"
#include "fnaMmRecord.h"
#include "fnaMmSwaveCore.h"
#include <cstddef>
#include <cstdint>

namespace fna::mm::dpro
{
    constexpr size_t lane = 64;                  // samples per block (4 per output frame)

    // `lsr #n,x`: logical shift right of the high word; bit n-1 is the carry.
    inline int64_t lsrHigh(const int64_t a, const int n) { return withHiWord(a, hiBits(a) >> n); }
    // `lsl count,x`: logical shift left of the high word by a register count (six bits); the other words are unchanged.
    inline int64_t lslHigh(const int64_t a, const int32_t count)
    {
        const int n = count & 0x3f;
        return withHiWord(a, n >= 24 ? 0u : (hiBits(a) << n) & 0xffffffu);
    }
    // `asl count,a,a`: arithmetic shift left of the whole accumulator by a register count.
    inline int64_t aslCount(const int64_t a, const int32_t count)
    {
        const int n = count & 0x3f;
        return n >= 56 ? 0 : asl(a, n);
    }

    // The interpolating reader shared by DPRO-WAVE (P:$14746a..$147475) and DPRO-BBOX (P:$1475af..$1475ba): two neighbouring 12-bit codes of
    // the packed words at base + n0 and base + n3 (a word holds the even sample in its high half; the code is brought to the top of the 24-bit
    // word by a left shift of 0 or 12, the two constants being code words of the firmware at $1473b4/5 and $147527/8) are weighted by
    // (0xffffff - fraction) and fraction (the fraction word as the original moves it: signed in the subtraction, unsigned in the
    // multiplies). `oddPosition` is the lowest bit of the sample position. Returns the accumulator before the store.
    template<class AudioFn>
    inline int64_t interpolate(const AudioFn& y, const uint32_t base, const uint32_t n0, const uint32_t n3, const bool oddPosition, const int32_t fraction)
    {
        const int32_t shiftA = oddPosition ? 0xc : 0;
        const int32_t shiftB = oddPosition ? 0 : 0xc;
        int64_t sampleA = lslHigh(fromWord(y((base + n0) & 0xffffff)), shiftA);
        const int32_t first = hiWord(sampleA);                              // move a1,x0
        const int64_t weight = wrap56(fromWord(-1) - fromWord(fraction));  // sub x1,b
        const int64_t sampleB = lslHigh(fromWord(y((base + n3) & 0xffffff)), shiftB);
        const int32_t second = hiWord(sampleB);                             // move a1,y0
        const int32_t weightLow = limitWord(weight);                        // move b,y1
        const int64_t out = mulSU(first, uint32_t(weightLow));
        return macsu(out, second, fraction);
    }

    // The output filter: the original's cascade (runDecimator) or, without the original constants, a mean of the four lane samples of each output
    // frame with the original's DC gain (0.095223 at shift 5, 0.380895 at shift 7, measured with the original constants in fnaMmDproTest).
    inline void decimate(const DproFilterTable& filter, DecimatorState& state, const int32_t* const laneY, const int shift, int32_t* const out);
    // The float voices (DPRO-WAVE, DPRO-BBOX): the same lane words through the filter in float (FloatDecimator, state in the record's float words fs[0..4]),
    // `level` the machine's output level. Without the original constants the integer mean above runs.
    inline void decimateFloat(const DproFilterTable& filter, float* const state, DecimatorState& words, const int32_t* const laneY, const int shift, int32_t* const out,
                              const float level)
    {
        if(!filter.original()) { decimate(filter, words, laneY, shift, out); return; }
        constexpr float s = 1.0f / 8388608.0f;
        alignas(16) float lane[dpro::lane];
        for(size_t i = 0; i < dpro::lane; ++i) lane[i] = float(laneY[i]) * (s * level);
        runFloatDecimator(state, filter.floatDecimator(shift), lane, 16, out);
    }
    inline void decimate(const DproFilterTable& filter, DecimatorState& state, const int32_t* const laneY, const int shift, int32_t* const out)
    {
        if(filter.original())
        {
            runDecimator(state, filter.coefficients(), filter.inputGain(), DecimatorSpec{2, shift, 16}, laneY, lane, out);
            return;
        }
        const int32_t weight = shift == 5 ? 199697 : 798795;     // DC gain / 4 in Q23
        for(size_t frame = 0; frame < 16; ++frame)
        {
            int64_t acc = 0;
            for(size_t j = 0; j < 4; ++j) acc = wrap56(acc + mulSS(laneY[4 * frame + j], weight));
            out[2 * frame] = out[2 * frame + 1] = limitWord(acc);
        }
    }
}
