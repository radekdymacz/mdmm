#pragma once

#include "fnaMmArith.h"
#include "fnaMmInterp.h"

#include <array>
#include <cstdint>

namespace fna
{
    // The sample-rate reduction of the Monomachine track chain (P:$912..$97a of OS 1.32b, docs/MACHINES.md (Monomachine track chain and effects (OS 1.32b)) S12b, docs/MACHINES.md (MM sample-rate reduction and delay (review record))).
    // The 17 words per channel left by the gain application (x:$0..$10 left, x:$11..$21 right; the first is the previous block's last)
    // are read at a reduced rate with linear interpolation (step `ratio` = 1.0 .. 15.9 input frames per output frame, from the SRR knob),
    // and the resulting stream is read back at the full rate, again with linear interpolation. A 48-bit phase and two held output
    // frames carry the position between blocks. Everything is fixed point exactly as the DSP: 24-bit words, 56-bit accumulators held
    // in int64, convergent rounding of the interpolators.
    struct MmSrr
    {
        // State words of the track block (X and Y word of three consecutive addresses; all 24-bit signed views).
        int32_t phaseHigh = 0, phaseLow = 0;          // 48-bit phase: X (integer, input frames) and Y (fraction)
        int32_t held1Left = 0, held1Right = 0;        // output-stream frame n   (X and Y of the second address)
        int32_t held2Left = 0, held2Right = 0;        // output-stream frame n+1 (third address)

        // Table law (verified against all 128 entries of Y:$144946 / Y:$1448c6): input frames per output frame, 16.16 fixed point,
        // and its reciprocal 2^22/ratio (rounded) as a 23-bit fraction.
        static constexpr int32_t stepWord(int index) { return 0x10000 + 0x1e00 * index; }
        static constexpr int32_t reciprocalWord(int index)
        {
            const int64_t t = stepWord(index);
            return int32_t(((int64_t(1) << 39) + t) / (2 * t));
        }

        // srrWord = Y(B+$12) (knob << 16). left/right: the 17 words each of the gain application. out: 16 frames each (x:$0..$f left and
        // x:$10..$1f right of the DSP).
        void step(int32_t srrWord, const std::array<int32_t, 17>& left, const std::array<int32_t, 17>& right,
                  std::array<int32_t, 16>& outLeft, std::array<int32_t, 16>& outRight)
        {
            using namespace mmArith;
            // mpyri #$80 (a multiply with convergent rounding): index = round(word / 65536), a tie rounds to even
            int64_t scaled = int64_t(srrWord) * 256 + 0x800000;
            if((scaled & 0xffffff) == 0) scaled &= ~int64_t(0x1000000);
            int index = int(scaled >> 24);
            index = index < 0 ? 0 : index > 127 ? 127 : index;
            const int32_t t2 = stepWord(index), t1 = reciprocalWord(index);

            int64_t phase = int64_t(phaseHigh) * 16777216 + (uint32_t(phaseLow) & 0xffffff);
            if(t1 == 0x400000)
            {
                phase >>= 1;                                      // asr a ifeq: ratio 1.0 halves the stored phase each block
                phaseHigh = wrap24(phase >> 24);
                phaseLow = wrap24(phase);
            }

            // working memory x:$0..$45 (input arrays, then the output stream: left at $22.., right at $34..); a read beyond it is a zero, as the
            // zero-filled 0x200-word scratch it was gave (the `at` lambdas below)
            std::array<int32_t, 0x48> x{};
            for(size_t k = 0; k < 17; ++k) { x[k] = left[k]; x[0x11 + k] = right[k]; }
            x[0x22] = held1Left;  x[0x34] = held1Right;
            x[0x23] = held2Left;  x[0x35] = held2Right;

            // ---- position table 1: 17 positions with step `ratio`
            const int64_t step48 = int64_t(t2 >> 16) * 16777216 + int64_t((t2 & 0xffff) << 8);
            std::array<int32_t, 17> posHigh{}, frac{};
            positions(phase, step48, int32_t((t2 & 0xffff) << 8) >> 1, uint32_t(phase) & 0xffffff, posHigh.data(), frac.data(), 17);

            // ---- first interpolation (jsr $397): 16 positions into the output stream, offset between channels = 17 + 1 words
            interpolate(x, posHigh, frac, 0x11, 0x23, 0x35);

            // ---- end of the block: first position at or beyond 16, the held frames, the new phase
            const int64_t toEnd = acc(16) - phase;
            const int32_t endHigh = int32_t(toEnd >> 24), endLow = int32_t(toEnd & 0xffffff);
            int64_t b = product(t1, endHigh, endLow) * 2;                  // asl b
            b += acc(0x22) + 0x7fffff;
            const int32_t r0 = lim(round(b));                              // x:$22 + n
            const auto at = [&](int32_t i) { return i >= 0 && size_t(i) < x.size() ? x[size_t(i)] : 0; };
            held1Left = at(r0); held2Left = at(r0 + 1);
            held1Right = at(r0 + 0x12); held2Right = at(r0 + 0x13);
            const int32_t nPos = r0 - 0x22;
            int64_t newPhase = (int64_t(posHigh[size_t(nPos) < 17 ? size_t(nPos) : 16] - 16) * 16777216)
                + (frac[size_t(nPos) < 17 ? size_t(nPos) : 16] & 0xffffff);
            if(newPhase > step48) newPhase = step48;
            phaseHigh = wrap24(newPhase >> 24);
            phaseLow = wrap24(newPhase);

            // ---- position table 2: 16 positions with step 1/ratio into the output stream, start = $23 - phase / ratio
            int64_t a = acc(0x23) - product(t1, phase >> 24, phase & 0xffffff) * 2;
            const int64_t step2 = int64_t(t1) * 4;                           // T1 * 2^-22 as an integer . 24-bit fraction
            const int32_t fracStep = int32_t((int64_t(t1) * 2) & 0xffffff);
            std::array<int32_t, 17> pos2{}, frac2{};
            positions(a, step2, fracStep, uint32_t(a) & 0xffffff, pos2.data(), frac2.data(), 16);

            // ---- second interpolation: the output stream back to the full rate, offset 18
            std::array<int32_t, 0x20> out{};
            interpolateOut(x, pos2, frac2, out);
            for(size_t k = 0; k < 16; ++k) { outLeft[k] = out[k]; outRight[k] = out[16 + k]; }
        }

    private:
        static int64_t round(int64_t v) { return mmInterp::round(v); }
        static int64_t product(int64_t g, int64_t h, int64_t l) { return mmInterp::product(g, h, l); }
        static void positions(int64_t a, int64_t s, int32_t fs, uint32_t sl, int32_t* h, int32_t* f, int c) { mmInterp::positions(a, s, fs, sl, h, f, c); }
        static int32_t lerp(int64_t s0, int64_t s1, int64_t f) { return mmInterp::lerp(s0, s1, f); }
        static int64_t acc(int64_t w) { return mmArith::acc(w); }
        static int32_t lim(int64_t v) { return mmArith::lim(v); }
        static int32_t wrap24(int64_t v) { return mmArith::wrap24(v); }

        template<size_t N> static void interpolate(std::array<int32_t, N>& x, const std::array<int32_t, 17>& pos, const std::array<int32_t, 17>& frac,
                                                  int32_t rightOffset, size_t leftBase, size_t rightBase)
        {
            for(size_t j = 0; j < 16; ++j)
            {
                const int32_t p = pos[j];
                auto at = [&](int32_t i) { return i >= 0 && size_t(i) < N ? int64_t(x[size_t(i)]) : int64_t(0); };
                const int32_t l = lerp(at(p), at(p + 1), frac[j]);
                const int32_t r = lerp(at(p + rightOffset), at(p + rightOffset + 1), frac[j]);
                x[leftBase + 1 + j] = l;
                x[rightBase + 1 + j] = r;
            }
        }
        template<size_t N> static void interpolateOut(const std::array<int32_t, N>& x, const std::array<int32_t, 17>& pos, const std::array<int32_t, 17>& frac,
                                                     std::array<int32_t, 0x20>& out)
        {
            for(size_t j = 0; j < 16; ++j)
            {
                const int32_t p = pos[j];
                auto at = [&](int32_t i) { return i >= 0 && size_t(i) < N ? int64_t(x[size_t(i)]) : int64_t(0); };
                out[j] = lerp(at(p), at(p + 1), frac[j]);
                out[16 + j] = lerp(at(p + 0x12), at(p + 0x13), frac[j]);
            }
        }
    };
}
