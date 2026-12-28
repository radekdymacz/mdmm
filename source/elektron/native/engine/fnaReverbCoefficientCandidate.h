#pragma once

#include <cmath>
#include <cstdint>

namespace fna
{
    // Independently inferred coefficient laws, not an original table/generator.
    // Damping matches all 384 observed entries; decay has two one-LSB residuals.
    // See MD-REVERB-COEFFICIENTS.md. The caller supplies effective delay length;
    // no protected topology or coefficient arrays are embedded here.
    class ReverbCoefficientCandidate
    {
    public:
        static constexpr double sampleRate = 44100.0;
        static constexpr double scale = 8388608.0;
        static constexpr unsigned positions = 64;

        // Decay time spans 0.4 to 4 seconds. Effective length is the feedback
        // travel distance in samples, which need not equal allocated ring size.
        // Design coefficients on control changes, outside per-sample rendering.
        static bool decay(unsigned index, uint32_t effectiveLength, int32_t& output)
        {
            if(index >= positions || effectiveLength == 0) return false;
            const double seconds = 0.4 * std::pow(10.0, double(index) / 63.0);
            const double value = scale / std::sqrt(2.0) *
                std::pow(10.0, -3.0 * double(effectiveLength) / (sampleRate * seconds));
            output = int32_t(std::floor(value + 0.5));
            return true;
        }

        static bool damping(unsigned index, uint32_t effectiveLength, int32_t& output)
        {
            if(index >= positions || effectiveLength == 0) return false;
            const double base = 1.0 - double(index) / 40000.0 - 1.0 / scale;
            output = int32_t(std::floor(scale * std::pow(base, double(effectiveLength)) + 0.5));
            return true;
        }
    };
}
