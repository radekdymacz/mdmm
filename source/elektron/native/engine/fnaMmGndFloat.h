#pragma once
// Monomachine GND-SIN and GND-NOIS in float (the product path since 2026-10-31, owner decision "as long as it sounds the same"; the integer
// transliteration fnaMmGnd.h stays as the test oracle).
//
// GND-SIN: the exact integer phase ramp of fnaMmGnd.h (the increment scaled by 0x17c6f9 and glided over the block), the 8192-word sine interpolated in
// float, a quarter of full scale. GND-NOIS: the exact integer Fibonacci noise (x[n] = x[n-1] + x[n-2] modulo 2^24, 32 words a block); two interleaved
// filter chains (even and odd samples: a 4-tap forward window on the noise and a 3-tap recursion on the chain's own output, times 4, clipped), two
// leaky integrators, the three-way mix by word +5 and the skew / swap stage of words +4 and +6, all in float. The noise's input history stays the
// record's exact words; the chains' output history and the integrators are the record's float words.
#include "fnaMmDecimatorFloat.h"
#include "fnaMmGnd.h"
#include <cmath>
#include <cstdint>

namespace fna::mm
{
    struct GndSinFloat
    {
        static constexpr float kOutputLevel = 1.0f;   // the machine's output level relative to the original's word scale
        static void init(Record& r) { GndSin::init(r); }
        static void trigger(Record&) {}
        static void render(Record& r, int64_t _inc, const SineTable& _sine, int32_t* _out)
        {
            const float* const table = _sine.floatPairs();
            if(table == nullptr) { GndSin::render(r, _inc, _sine, _out); return; }
            constexpr int32_t kScale = 0x17c6f9;
            int64_t scaled = mulSU(kScale, loWord(_inc));
            scaled = wrap56((scaled >> 24) + mulSS(kScale, hiWord(_inc)));
            const int64_t previous = fromPair(r.x(0x12), uint32_t(r.y(0x12)) & 0xffffff);
            r.x(0x12) = hiWord(scaled);
            r.y(0x12) = sext24(loWord(scaled));
            const int64_t stepFull = asr(wrap56(scaled - previous), 4);
            const int64_t step = fromPair(hiWord(stepFull), loWord(stepFull));
            int64_t ramp = previous;
            int64_t phase = fromPair(r.x(0x10), uint32_t(r.y(0x10)) & 0xffffff);
            uint32_t posHi[16], posLo[16];
            for(int i = 0; i < 16; ++i)   // the integer phase ramp of the oracle, statement for statement (exact pitch)
            {
                ramp = wrap56(ramp + step);
                const int64_t stored = limitPair(phase);
                posHi[i] = uint32_t(hiWord(stored)) & 0xffffff;
                posLo[i] = loWord(stored);
                phase = wrap56(phase + ramp);
                const uint64_t bits = uint64_t(phase);
                const uint64_t masked = (bits & ~(uint64_t(0xffffff) << 24)) | (uint64_t((bits >> 24) & 0x1fff) << 24);
                phase = addWord(wrap56(int64_t(masked << 8) >> 8), GndSin::kBaseAddress);
            }
            r.x(0x10) = hiWord(phase);
            r.y(0x10) = sext24(loWord(phase));
            for(int i = 0; i < 16; ++i)
            {
                const float* const e = table + 2 * (posHi[i] & 0x1fff);
                const int32_t v = floatToWord((e[0] + e[1] * float(posLo[i]) * (1.0f / 16777216.0f)) * (0.25f * kOutputLevel));
                _out[2 * i] = v;
                _out[2 * i + 1] = v;
            }
        }
    };

    struct GndNoisFloat
    {
        static constexpr float kOutputLevel = 1.0f;
        // fs: the chains' output history (z[n-6] .. z[n-1], even / odd interleaved) 0..5, the two integrators 6..7
        static void init(Record& r) { GndNois::init(r); for(size_t i = 0; i < 8; ++i) r.fs[i] = 0.0f; }
        static void trigger(Record&) {}
        static void render(Record& r, int64_t, const SineTable&, const GndNois::Taps& tap, int32_t* _out)
        {
            FNA_MM_FLOAT_FAST
            constexpr float w = 1.0f / 8388608.0f;
            constexpr float hi = 8388607.0f / 8388608.0f;
            const auto clip = [=](const float v) { return v < -1.0f ? -1.0f : (v > hi ? hi : v); };
            r.x(-0x19) = 0;
            // 1. the noise (exact) with the six words of input history before it
            int32_t noise[38];
            noise[0] = r.x(0x14); noise[1] = r.y(0x14); noise[2] = r.x(0x13); noise[3] = r.y(0x13); noise[4] = r.x(0x12); noise[5] = r.y(0x12);
            int32_t older = r.y(0x10), newer = r.y(0x11);
            for(int i = 0; i < 16; ++i)
            {
                const int32_t first = wrap24(int64_t(older) + newer);
                const int32_t second = wrap24(int64_t(newer) + first);
                noise[6 + 2 * i] = first; noise[7 + 2 * i] = second;
                older = first; newer = second;
            }
            r.y(0x10) = newer; r.y(0x11) = older;
            r.x(0x14) = noise[32]; r.y(0x14) = noise[33]; r.x(0x13) = noise[34]; r.y(0x13) = noise[35]; r.x(0x12) = noise[36]; r.y(0x12) = noise[37];
            alignas(16) float x[38];
            for(int i = 0; i < 38; ++i) x[i] = float(noise[i]) * w;
            // 2. the two filter chains (z[j + 6] from z[j], z[j + 2], z[j + 4]: each chain recurs on its own parity)
            const float t0 = float(tap[0]) * w, t1 = float(tap[1]) * w, t2 = float(tap[2]) * w, t3 = float(tap[3]) * w;
            const float t4 = float(tap[4]) * w, t5 = float(tap[5]) * w, t6 = float(tap[6]) * w;
            alignas(16) float z[38];
            for(int i = 0; i < 6; ++i) z[i] = r.fs[size_t(i)];
            // the original rounds the chains' outputs down to words: the recursion has a high DC gain (a pink-noise filter), so the rounding's mean
            // half-LSB bias becomes a constant offset of about -70 dBFS; kept as that mean bias (half an LSB less a sample, no floor in the recursion)
            constexpr float bias = -0.5f * w;
            for(int j = 0; j < 32; ++j)
                z[j + 6] = clip(4.0f * (t0 * x[j] + t1 * x[j + 2] + t2 * x[j + 4] + t3 * x[j + 6] + t4 * z[j] + t5 * z[j + 2] + t6 * z[j + 4]) + bias);
            for(int i = 0; i < 6; ++i) r.fs[size_t(i)] = z[32 + i];
            // 3. two leaky integrators (even / odd noise), output the state before the update
            constexpr float kIn = float(0x020000) * w, kLeak = float(-0x347) * w;
            float ia = r.fs[6], ib = r.fs[7];
            alignas(16) float integ[32];
            for(int k = 0; k < 16; ++k)
            {
                integ[2 * k] = ia; ia += kIn * x[6 + 2 * k] + kLeak * ia;
                integ[2 * k + 1] = ib; ib += kIn * x[7 + 2 * k] + kLeak * ib;
            }
            // the original keeps only the integrators' words between blocks (the fraction dropped, rounding down); through the slow leak that is a
            // steady offset of the order of -70 dBFS, kept (one floor a block each) so the float voice stays on the oracle's level
            r.fs[6] = std::floor(ia * 8388608.0f) * w; r.fs[7] = std::floor(ib * 8388608.0f) * w;
            // 4. the mix weights from word +5 (the integer control path)
            const int64_t full = fromWord(0x7fffff);
            int32_t wRaw, wFilt, wInt;
            int64_t twice = wrap56(full - fromWord(r.y(5)));
            twice = wrap56(twice - fromWord(r.y(5)));
            if(twice >= 0) { wRaw = limitWord(asr(twice, 2)); wFilt = limitWord(asl(fromWord(r.y(5)), 1)); wInt = 0; }
            else
            {
                const int64_t over = asl(wrap56(fromWord(r.y(5)) - fromWord(0x400000)), 1);
                wRaw = 0; wInt = limitWord(over); wFilt = limitWord(wrap56(full - over));
            }
            const float gr = float(wRaw) * w, gf = float(wFilt) * w, gi = float(wInt) * w;
            alignas(16) float m[32];
            for(int j = 0; j < 32; ++j) m[j] = clip(gr * x[6 + j] + gf * z[6 + j] + gi * integ[j]);
            // 5. the skew of word +4 and the swapped (word +6 >= 0.5) or duplicated pair
            const float wp = float(limitWord(wrap56(fromWord(0x400000) + mulSS(r.y(4), 0x400000)))) * w * kOutputLevel;
            const float wm = float(limitWord(wrap56(fromWord(0x400000) + mulSS(-r.y(4), 0x400000)))) * w * kOutputLevel;
            const bool swapped = fromWord(r.y(6)) >= fromWord(0x400000);
            for(int k = 0; k < 16; ++k)
            {
                const float m0 = m[2 * k], m1 = m[2 * k + 1];
                const float a = wp * m0 + wm * m1;
                const float b = swapped ? wm * m0 + wp * m1 : a;
                _out[2 * k] = floatToWord(a);
                _out[2 * k + 1] = floatToWord(b);
            }
        }
    };
}
