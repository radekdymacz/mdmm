#pragma once

#include <cmath>
#include <cstdint>

namespace fna
{
    // Inferred analytical diffusion law, independently authored without original
    // tables. Five observed lengths/signs and all 64 DEC indices are compared in
    // docs/DSP-MD.md (Gate Box diffusion gain candidate). Other accepted lengths are unmeasured extensions.
    // Prepare coefficients outside rendering; this does not select a topology.
    class ReverbDiffusionCandidate
    {
    public:
        static bool baseGain(uint32_t length, bool negative, int32_t& output)
        {
            if(length == 0 || length > 256) return false;
            constexpr double scale = 8388608.0;
            const double decimal = std::floor(std::pow(.9992, double(length)) * 100000.0 + .5) / 100000.0;
            const auto magnitude = int32_t(std::floor(decimal * scale + .5));
            output = negative ? -magnitude : magnitude;
            return true;
        }

        static bool effectiveGain(uint32_t length, bool negative, uint32_t decayIndex, int32_t& output)
        {
            if(decayIndex > 63) return false;
            int32_t base = 0;
            if(!baseGain(length, negative, base)) return false;
            constexpr int64_t scale = 8388608;
            constexpr int64_t initial = int64_t(.7 * double(scale) + .5);
            constexpr int64_t slope = int64_t(.05 * double(scale) + .5);
            const int64_t factor = initial + slope * decayIndex / 64;
            const int64_t product = int64_t(base) * factor;
            // The original stored signed product floors, including negatives.
            output = int32_t(product / scale - (product < 0 && product % scale != 0));
            return true;
        }
    };
}
