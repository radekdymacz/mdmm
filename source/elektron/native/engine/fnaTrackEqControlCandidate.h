#pragma once

#include "fnaTrackEqAudioCandidate.h"
#include <cstdint>

namespace fna
{
    // Independently written integer control arithmetic for the original-derived
    // track EQ (see docs/DSP-MD.md (MD track EQ control arithmetic gate)). Caller supplies four
    // signed PCM24 scalars; this produces the five raw coefficients in
    // TrackEqAudioCandidate order. Header-only, allocation-free, table-free and
    // exact 64-bit integer (no floating point, no __int128).
    //
    // NOT implemented here: the knob -> scalar mapping (frequency/gain offset
    // families are an unresolved producer gate), CPU smoothing or publication
    // timing. This is an opt-in scalar control plan, not a control mapping.
    //
    // Scalars outside signed PCM24 are rejected (output untouched). For in-range
    // scalars the denominator D = (v-u)^2 - u^2 + 2^46 is >= 0 and is exactly
    // zero only at u = v = -2^23. D <= 0 is rejected rather than guessed: the
    // original's behaviour there is unvalidated (all 56 observed D are positive).
    class TrackEqControlCandidate
    {
    public:
        struct Scalars { int32_t x = 0, y = 0, u = 0, v = 0; };

        static bool generate(const Scalars& s, TrackEqAudioCandidate::Coefficients& output)
        {
            for(auto w : {s.x, s.y, s.u, s.v}) if(w < -wordScale || w >= wordScale) return false;
            const int64_t x = s.x, y = s.y, u = s.u, v = s.v;
            const int64_t a = 2 * x * y - (int64_t(1) << 22) * scale;
            const int64_t b = -2 * y * y;
            const int64_t n = sat24(-floorShift(b, 1) - a);
            const int64_t first = v * v;
            const int64_t middle = -2 * u * v;
            const int64_t d = first + middle + (int64_t(1) << 22) * scale;
            if(d <= 0) return false;
            const int64_t q = ratio(n, d);
            output = {static_cast<int32_t>(sat24(b)), static_cast<int32_t>(sat24(a)),
                      static_cast<int32_t>(sat24(2 * q * sat24(first))),
                      static_cast<int32_t>(sat24(2 * q * sat24(middle))),
                      static_cast<int32_t>(sat24(2 * q * (int64_t(1) << 22)))};
            return true;
        }

    private:
        static constexpr int64_t scale = int64_t(1) << 24;
        static constexpr int64_t wordScale = int64_t(1) << 23;

        static int64_t floorShift(int64_t value, unsigned bits)
        {
            // Floor for negatives without relying on implementation-defined >>.
            return value >= 0 ? int64_t(uint64_t(value) >> bits)
                              : -int64_t((uint64_t(-(value + 1)) >> bits) + 1);
        }
        static int64_t sat24(int64_t wide)
        {
            const int64_t whole = floorShift(wide, 24);
            return whole < -wordScale ? -wordScale : whole >= wordScale ? wordScale - 1 : whole;
        }
        static int64_t wrap56(uint64_t value)
        {
            value &= (uint64_t(1) << 56) - 1;
            return value & (uint64_t(1) << 55) ? int64_t(value) - (int64_t(1) << 56) : int64_t(value);
        }
        static int64_t signed24(int64_t value)
        {
            const uint64_t low = uint64_t(value) & 0xffffffu;
            return low & 0x800000u ? int64_t(low) - (int64_t(1) << 24) : int64_t(low);
        }
        // floor right shift, or wrap56 left shift, as in the original normaliser.
        static int64_t normalize(int64_t value, int shift)
        {
            return shift >= 0 ? floorShift(value, unsigned(shift)) : wrap56(uint64_t(value) << unsigned(-shift));
        }
        // 24-step signed non-restoring division; denominator must be positive.
        static int64_t ratio(int64_t numerator, int64_t denominator)
        {
            const uint64_t probe = (uint64_t(denominator) << 8) | 255u;
            int top = 0;
            while((probe >> (top + 1)) != 0) ++top;
            const int shift = top - 54;
            const int64_t divisor = sat24(normalize(denominator, shift));
            int64_t remainder = floorShift(normalize(numerator * scale, shift), 3);
            int64_t carry = 0;
            for(int i = 0; i < 24; ++i)
            {
                const bool add = (remainder < 0) != (divisor < 0);
                remainder = wrap56(uint64_t(2 * remainder + carry + (add ? 1 : -1) * divisor * scale));
                carry = remainder >= 0 ? 1 : 0;
            }
            return sat24(2 * signed24(remainder) * scale);
        }
    };
}
