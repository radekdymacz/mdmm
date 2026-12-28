#pragma once
// The SWAVE family's lane in float (SWAVE-SAW, SWAVE-PULS, SWAVE-ENS and VO-6's glottal steps; the product path since 2026-10-31, owner decision "as long as
// it sounds the same"; the integer core fnaMmSwaveCore.h stays as the test oracle).
//
// What the stages are, in DSP terms (read from the transliteration's instruction order):
//  * a band-limited step (BLEP) synthesis: every step of an oscillator (its time from the exact integer event list, collectSteps) adds a 32-tap step
//    response into a 64-sample ring; the response is one of 32 polyphase rows chosen by the step's fractional position, linearly interpolated between
//    two neighbouring rows by the remainder (x1 = amplitude x remainder, y0 = amplitude - x1). The 32 x 2 rows are laid out once as float taps here
//    (the original reads them with two pointers walking the step table in strides of 32), so an event is 32 independent multiply-adds into the ring.
//  * a one-pole smoother over the ring window (gain g, coefficient c of the previous block): y[n+1] = y[n] + g x[n] - c y[n], output y[n];
//  * a DC blocker with its output one sample behind and a fixed gain (8 or 4): a[n+1] = (1 - p) a[n] + k (x[n] - x[n-1]), output clip(G a[n]);
//  * two sine sub-oscillators: exact integer phase ramps, the 8192-word sine interpolated on the even samples; the odd samples add the table word after
//    the phase's own (no interpolation), as the original's register order does (kept: it is the machine's sound).
// The ring, the smoother and the DC blocker live in the record's float words (kRing.. below); the event times, the periods and every control word stay
// the original's integer arithmetic.
#include "fnaMmDecimatorFloat.h"
#include "fnaMmRecord.h"
#include <array>
#include <cstdint>
#include <vector>

namespace fna::mm::swave
{
    // Float words of the record used by the float lane: the ring, then the smoother, the DC blocker's state and its last input.
    constexpr size_t kRing = 0, kSmooth = 64, kDc = 65, kDcLast = 66, kLaneFloats = 67;
    constexpr float kWordF = 1.0f / 8388608.0f;

    inline float clampLane(const float v) { constexpr float m = 8388607.0f / 8388608.0f; return v < -1.0f ? -1.0f : (v > m ? m : v); }
    inline float flushLane(const float v) { return (v > -1.0e-20f && v < 1.0e-20f) ? 0.0f : v; }

    // The tables the float lane reads, built once from the family's ROM view (x / y in the original's flat address space).
    struct SwaveFloatTables
    {
        // taps[f][0][j]: the remainder's row (times x1), taps[f][1][j]: the other row (times y0); j 0..15 the head (ring positions p..p+15), 16..31 the tail.
        std::vector<float> taps;                 // 32 x 2 x 32
        std::vector<float> sine;                 // 8192 (value, next - value) pairs of the 0x14a000 sine
        template<class Rom> void build(const Rom& rom)
        {
            taps.assign(32 * 2 * 32, 0.0f);
            for(int f = 0; f < 32; ++f)
                for(int j = 0; j < 32; ++j)
                {
                    const uint32_t a0 = j < 16 ? uint32_t(0x152 - f + 32 * j) : uint32_t(f + 0x312 - 32 * (j - 16));
                    const uint32_t a1 = j < 16 ? a0 + 1 : a0 - 1;
                    taps[size_t((f * 2 + 0) * 32 + j)] = float(rom.y(a0)) * kWordF;
                    taps[size_t((f * 2 + 1) * 32 + j)] = float(rom.y(a1)) * kWordF;
                }
            sine.assign(2 * 8192, 0.0f);
            for(uint32_t i = 0; i < 8192; ++i)
            {
                const double v = double(rom.x(0x14a000 + i)) / 8388608.0, next = double(rom.x(0x14a000 + ((i + 1) & 8191))) / 8388608.0;
                sine[2 * i] = float(v); sine[2 * i + 1] = float(next - v);
            }
        }
    };

    // accumulateSteps in float: the event list of the scratch into the float ring (the record's fs[kRing..]).
    template<class ScratchT>
    inline void accumulateStepsFloat(Record& r, const ScratchT& s, const SwaveFloatTables& t, const int writePointer, int& ampIndex, const int ampCell = 0x80)
    {
        FNA_MM_FLOAT_FAST
        float* const ring = &r.fs[kRing];
        const int events = s.eventWords >> 1;
        int ev = 0;
        int n0 = s.x[size_t(ev++)];
        for(int k = 0; k < events; ++k)
        {
            const int f = s.x[size_t(ev)] & 31;
            const uint32_t low = uint32_t(s.y[size_t(ev)]) & 0xffffff;
            ++ev;
            const int p = (writePointer + n0) & 63;
            const float amp = float(s.y[size_t(ampCell + ampIndex)]) * kWordF;
            ampIndex ^= 1;
            const float x1 = amp * float(low) * (1.0f / 16777216.0f), y0 = amp - x1;
            const float* const t0 = &t.taps[size_t(f * 64)];
            const float* const t1 = t0 + 32;
            if(p <= 32) { float* const w = ring + p; for(int j = 0; j < 32; ++j) w[j] += x1 * t0[j] + y0 * t1[j]; }
            else for(int j = 0; j < 32; ++j) ring[(p + j) & 63] += x1 * t0[j] + y0 * t1[j];
            n0 = s.x[size_t(ev++)];
        }
    }

    // Clears the 16 ring words the integer path clears (the block written two blocks ago).
    inline void clearRingFloat(Record& r, const int oldWriteOffset)
    {
        float* const ring = &r.fs[kRing];
        const int p = oldWriteOffset - 0x58;
        for(int i = 0; i < 16; ++i) ring[(p + i) & 63] = 0.0f;
    }

    // The one-pole smoother over the ring window [pointer, pointer + 16): gain g, coefficient c; the output is the state before each update.
    inline void smootherFloat(Record& r, const int pointer, const float g, const float c, float* __restrict out)
    {
        FNA_MM_FLOAT_FAST
        const float* const x = &r.fs[kRing + size_t(pointer)];
        float y = r.fs[kSmooth];
        for(int i = 0; i < 16; ++i) { out[i] = y; y += g * x[i] - c * y; }
        r.fs[kSmooth] = flushLane(y);
    }

    // The DC blocker: pole word p, input gain word k ((1 - p + 1) / 2 in the original), output gain G (8: SAW, ENS; 4: PULS), output one sample behind.
    inline void dcBlockerFloat(Record& r, const int32_t poleWord, const int32_t gainWord, const float outGain, float* __restrict io)
    {
        FNA_MM_FLOAT_FAST
        const float p = float(poleWord) * kWordF, k = float(gainWord) * kWordF;
        float a = r.fs[kDc], last = r.fs[kDcLast];
        for(int i = 0; i < 16; ++i)
        {
            const float x = io[i];
            io[i] = clampLane(outGain * a);
            a += k * (x - last) - p * a;
            last = x;
        }
        r.fs[kDc] = flushLane(a); r.fs[kDcLast] = last;
    }

    // The two sine sub-oscillators added to the lane (frequency pair in the scratch at 0x40, record words from r5: frequency pair, phase pair, gain).
    template<class ScratchT>
    inline void subOscillatorsFloat(Record& r, ScratchT& s, const SwaveFloatTables& t, int r5, float* __restrict lane)
    {
        FNA_MM_FLOAT_FAST
        const float* const sine = t.sine.data();
        for(int it = 0; it < 2; ++it)
        {
            Acc a = asr(s.pairAt(0x40), 1);
            const Acc old = r.pair(r5);
            s.putPair(0x40, a);
            r.putPair(r5, a); ++r5;
            a = asr(wrap56(a - old), 4);
            const uint64_t step = uint64_t(fromPair(a1(a), a0(a)));
            const uint64_t f0 = uint64_t(old);
            // the exact phase of sample k: u0 + k f0 + step k (k + 1) / 2 modulo 2^37 (13 index bits, 24 fraction bits), as the original's per-sample accumulation
            constexpr uint64_t mask = (uint64_t(1) << 37) - 1;
            constexpr int64_t base = int64_t(0x14a000) << 24;
            const uint64_t u0 = uint64_t(r.pair(r5) - base);
            const uint64_t u16 = (u0 + 16 * f0 + step * 136) & mask;
            const Acc phase = Acc(u16) + base;
            r.x(r5) = a1(phase); r.y(r5) = wrap24(a0(phase)); ++r5;
            const float gain = float(r.y(r5)) * kWordF; ++r5;
            for(int j = 0; j < 16; j += 2)
            {
                const uint64_t ue = (u0 + uint64_t(j) * f0 + step * uint64_t(j * (j + 1) / 2)) & mask;
                const uint64_t uo = (u0 + uint64_t(j + 1) * f0 + step * uint64_t((j + 1) * (j + 2) / 2)) & mask;
                const float* const e = sine + 2 * (ue >> 24);
                const float even = e[0] + e[1] * float(ue & 0xffffff) * (1.0f / 16777216.0f);
                const float odd = sine[2 * (((uo >> 24) + 1) & 8191)];
                lane[j] = clampLane(lane[j] + gain * even);
                lane[j + 1] = clampLane(lane[j + 1] + gain * odd);
            }
        }
    }

    inline void laneToWords(const float* lane, WordBlock& out)
    {
        for(size_t i = 0; i < 16; ++i) { const int32_t w = floatToWord(lane[i]); out[2 * i] = w; out[2 * i + 1] = w; }
    }
}
