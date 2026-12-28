#pragma once
// The one shared fixed-point vocabulary of the Monomachine voice code (fnaMm*.h).
//
// The recovered Monomachine voices are integer algorithms on signed 24-bit words and a 56-bit signed accumulator
// (extension a2 : high word a1 : low word a0) held in an int64_t. Every function here is one tiny, named integer operation
// of the DSP data ALU, written from the documented 56300-family arithmetic and checked against the original routines run in
// the DSP56300 interpreter (the machine gates). Header-only, allocation-free, no locks, no ROM data.
//
// This header is the union of three vocabularies that grew independently (GND/SID, SWAVE/DPRO, FM+): where two spellings
// name the same operation they are kept as aliases so every machine file reads as it was recovered. Where the same name
// meant two different things the later meaning got a new name: limitPair (accumulator out) / limitPairWords (struct out) /
// limitLong (struct of two ints). The semantics of every shared name were compared and are identical.
#include <array>
#include <cstddef>
#include <cstdint>

namespace fna::mm
{
    using Acc = int64_t;   // signed 56-bit accumulator kept sign extended; the high word ("a1") starts at bit 24
    constexpr int32_t wordMin = -0x800000, wordMax = 0x7fffff;
    constexpr int32_t kWordMask = 0xffffff;

    // ---- words ----------------------------------------------------------------------------------------------------
    // 24-bit two's complement word <-> signed int.
    constexpr int32_t sext24(uint32_t w) { return int32_t(w << 8) >> 8; }
    constexpr int32_t wrap24(int64_t v) { return sext24(uint32_t(uint64_t(v) & 0xffffff)); }
    constexpr uint32_t u24(int64_t v) { return uint32_t(uint64_t(v)) & 0xffffffu; }
    // 56-bit signed accumulator, kept sign-extended in an int64.
    constexpr int64_t wrap56(int64_t v) { return int64_t(uint64_t(v) << 8) >> 8; }
    // A 24-bit unsigned view of a word (the low register of a pair).
    constexpr int64_t unsignedWord(int32_t w) { return int64_t(w) & 0xffffff; }

    // ---- accumulator views and loads ------------------------------------------------------------------------------
    // A word moved into an accumulator: high word = w, low word = 0 ("move w,a").
    constexpr int64_t fromWord(int32_t w) { return wrap56(int64_t(w) * (int64_t(1) << 24)); }
    constexpr int64_t atHigh(int32_t w) { return fromWord(w); }
    // 48-bit pair (hi, lo) with lo unsigned, as an accumulator value.
    constexpr int64_t fromPair(int32_t hi, uint32_t lo) { return wrap56(int64_t(hi) * (int64_t(1) << 24) + int64_t(lo & 0xffffff)); }
    constexpr int64_t pair(int32_t hi, int32_t lo) { return fromPair(hi, uint32_t(lo)); }
    // High word (a1) and low word (a0) of an accumulator, without limiting.
    constexpr int32_t hiWord(int64_t a) { return sext24(uint32_t((a >> 24) & 0xffffff)); }
    constexpr uint32_t loWord(int64_t a) { return uint32_t(a & 0xffffff); }
    constexpr int32_t a1(int64_t a) { return hiWord(a); }
    constexpr uint32_t a0(int64_t a) { return loWord(a); }
    constexpr int32_t a2(int64_t a) { return int32_t((a >> 48) & 0xff); }   // the extension (unsigned byte)
    constexpr int32_t high(int64_t a) { return hiWord(a); }
    constexpr int32_t low(int64_t a) { return int32_t(a & 0xffffff); }
    // Writing one register of the accumulator alone leaves the others (a2 is not sign-extended here).
    constexpr int64_t withHiWord(int64_t a, uint32_t w)
    {
        const uint64_t bits = (uint64_t(a) & ~(uint64_t(0xffffff) << 24)) | (uint64_t(w & 0xffffff) << 24);
        return wrap56(int64_t(bits));
    }
    constexpr int64_t withA1(int64_t a, int32_t w) { return withHiWord(a, uint32_t(w)); }
    constexpr int64_t withA0(int64_t a, uint32_t w) { return wrap56((a & ~int64_t(0xffffff)) | int64_t(w & 0xffffff)); }
    constexpr uint32_t hiBits(int64_t a) { return uint32_t((uint64_t(a) >> 24) & 0xffffff); }
    constexpr int64_t addWord(int64_t a, int32_t w) { return wrap56(a + int64_t(w) * (int64_t(1) << 24)); }
    constexpr int64_t abs56(int64_t a) { return wrap56(a < 0 ? -a : a); }
    // 56-bit unsigned value (for carry/borrow tests).
    constexpr uint64_t u56(int64_t a) { return uint64_t(a) & 0xffffffffffffffull; }

    // ---- the data limiter -----------------------------------------------------------------------------------------
    // Whole-accumulator store to a word ("move a,y:"): saturates when the value does not fit 48 bits.
    constexpr int32_t limitWord(int64_t a)
    {
        const int64_t top = a >> 24; // a2:a1 as a signed quantity
        if(top > 0x7fffff) return 0x7fffff;
        if(top < -0x800000) return -0x800000;
        return int32_t(top);
    }
    constexpr int32_t limit(int64_t a) { return limitWord(a); }
    // Whole-accumulator store to a word pair ("move a,l:"): saturates both words when the value does not fit 48 bits.
    // limitPair returns the pair re-assembled as a 48-bit accumulator value; limitPairWords / limitLong return the words.
    constexpr int64_t limitPair(int64_t a)
    {
        const int64_t top = a >> 24;
        if(top > 0x7fffff) return fromPair(0x7fffff, 0xffffff);
        if(top < -0x800000) return fromPair(-0x800000, 0);
        return fromPair(int32_t(top), uint32_t(a & 0xffffff));
    }
    struct Pair { int32_t high; uint32_t low; };
    constexpr Pair limitPairWords(int64_t a)
    {
        const int64_t top = a >> 24;
        if(top > 0x7fffff) return {0x7fffff, 0xffffff};
        if(top < -0x800000) return {-0x800000, 0};
        return {int32_t(top), uint32_t(a & 0xffffff)};
    }
    struct Long { int32_t high, low; };
    constexpr Long limitLong(int64_t a)
    {
        const Pair p = limitPairWords(a);
        return {p.high, int32_t(p.low)};
    }

    // ---- multiplier ------------------------------------------------------------------------------------------------
    // Fractional multiplies: 2xy. SS signed x signed, SU signed x unsigned (a 24-bit low word), UU unsigned x unsigned.
    constexpr int64_t mpy(int64_t x, int64_t y) { return wrap56(2 * x * y); }
    constexpr int64_t mpysu(int64_t x, int32_t yUnsigned) { return wrap56(2 * x * unsignedWord(yUnsigned)); }
    constexpr int64_t mulSS(int32_t x, int32_t y) { return wrap56((int64_t(x) * int64_t(y)) * 2); }
    constexpr int64_t mulSU(int32_t x, uint32_t y) { return wrap56((int64_t(x) * int64_t(y & 0xffffff)) * 2); }
    constexpr int64_t mulUU(uint32_t x, uint32_t y) { return wrap56(int64_t((uint64_t(x & 0xffffff) * uint64_t(y & 0xffffff)) << 1)); }
    constexpr int64_t mac(int64_t d, int64_t x, int64_t y) { return wrap56(d + 2 * x * y); }
    constexpr int64_t macsu(int64_t d, int64_t x, int32_t yUnsigned) { return wrap56(d + 2 * x * unsignedWord(yUnsigned)); }
    // Double-precision accumulate: the accumulator is first shifted right 24 bits.
    constexpr int64_t dmac(int64_t a, int64_t x, int64_t y) { return wrap56((a >> 24) + 2 * x * y); }
    constexpr int64_t dmacSS(int64_t a, int64_t x, int64_t y) { return dmac(a, x, y); }
    constexpr int64_t dmacSU(int64_t a, int64_t x, int32_t yUnsigned) { return wrap56((a >> 24) + 2 * x * unsignedWord(yUnsigned)); }
    // x * (y1:y0) with y1 signed and y0 unsigned: "mpysu x0,y0,a ; dmac ss x0,y1,a" (48-bit times 24-bit).
    constexpr int64_t mul48(int64_t x, int32_t y1, int32_t y0) { return dmac(mpysu(x, y0), x, y1); }
    // Convergent rounding of an accumulator to its high word (macr / mpyr with RM clear).
    constexpr int64_t roundAcc(int64_t a)
    {
        uint64_t v = uint64_t(a) + 0x800000u;
        if((v & 0xffffff) == 0) v &= ~(uint64_t(1) << 24);
        v &= ~uint64_t(0xffffff);
        return wrap56(int64_t(v));
    }
    constexpr int64_t round(int64_t a) { return roundAcc(a); }
    constexpr int64_t rnd(int64_t a) { return roundAcc(a); }

    // ---- shifts ----------------------------------------------------------------------------------------------------
    constexpr int64_t asr(int64_t a, int n) { return a >> n; }
    constexpr int64_t asl(int64_t a, int n) { return wrap56(int64_t(uint64_t(a) << n)); }
    constexpr int64_t shiftLeft(int64_t a, int n) { return asl(a, n); }
    constexpr int64_t shiftRight(int64_t a, int n) { return asr(a, n); }
    // AND of the high word with an immediate; extension and low words are untouched.
    constexpr int64_t andHigh(int64_t a, uint32_t mask) { return withHiWord(a, hiBits(a) & mask); }

    // Count of leading bits (the shift amount that would normalise the accumulator): -47..8, 0 for zero.
    inline int32_t clb(int64_t a)
    {
        if(a == 0) return 0;
        const int64_t shifted = int64_t(uint64_t(a) << 8);
        uint64_t v = uint64_t(shifted < 0 ? ~shifted : shifted) | 0xff;
        int bit = 63;
        while(!((v >> bit) & 1)) --bit;
        return bit - 54;
    }
    // Normalise by a signed shift count: positive shifts right, negative shifts left.
    inline int64_t normf(int32_t s, int64_t a)
    {
        const int32_t count = wrap24(s);
        return count >= 0 ? asr(a, count) : asl(a, -count);
    }

    // ---- AGU modulo addressing -------------------------------------------------------------------------------------
    // r += n with modifier m (linear = 0xffffff, modulo size m + 1 otherwise); 24-bit address arithmetic.
    inline uint32_t moduloMask(uint32_t m) { m |= m >> 1; m |= m >> 2; m |= m >> 4; m |= m >> 8; m |= m >> 16; return m; }
    inline uint32_t advance(uint32_t r, int32_t n, uint32_t m)
    {
        if(m == 0xffffff) return (r + uint32_t(n)) & 0xffffff;
        const uint32_t mask = moduloMask(m), lower = r & ~mask, upper = lower + m, modulo = m + 1;
        int64_t v = int64_t(r) + n;
        const int64_t step = ((uint32_t(n) & mask) != 0) ? modulo : 0;
        if(v < int64_t(lower)) v += step;
        if(v > int64_t(upper)) v -= step;
        return uint32_t(v) & 0xffffff;
    }

    // ---- the FM+ routines' scratch and Y-only record ---------------------------------------------------------------
    // The scratch memory the FM+ routines use: the original's low X and Y words ($000..$11f). Not part of the voice
    // state: every location read is written first in the same block (verified with randomised scratch).
    struct Scratch
    {
        static constexpr size_t size = 0x120;
        std::array<int32_t, size> x{}, y{};
    };
    // The Y-word voice record of one FM+ track: Y words relative to r6, from r6-0x28 (the CPU block) up to r6+0x3f.
    struct YRecord
    {
        static constexpr int first = -0x28, last = 0x3f;
        static constexpr size_t size = size_t(last - first + 1);
        std::array<int32_t, size> w{};
        int32_t& operator[](const int offset) { return w[size_t(offset - first)]; }
        const int32_t& operator[](const int offset) const { return w[size_t(offset - first)]; }
        bool operator==(const YRecord& o) const { return w == o.w; }
    };
    // Pitch input of a render: the accumulator the dispatcher hands over (high:low words).
    struct Pitch { int32_t high = 0, low = 0; };
}
