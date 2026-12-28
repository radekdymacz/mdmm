// Replacements for the Elements sample data (docs/MACHINES.md (Mutable Instruments machines ...) 1.3): the upstream recordings (smp_sample_data,
// smp_noise_sample, smp_boundaries) are NOT vendored, their origin is not documented. The vendored exciter.cc links against these three symbols, so
// this translation unit defines them with our own data:
//   smp_noise_sample   65544 samples of white noise from a fixed-seed generator (the "flow"/blow exciter plays it back slowed, which filters it)
//   smp_sample_data    all zero (the sample strike exciter is never selected: fnaMiPhysElements.cc keeps the strike meta above its range)
//   smp_boundaries     ten harmless boundaries over smp_sample_data (a stray read stays inside the array)
// The symbols are constants with the same type as the `extern const` declarations in the vendored resources.h (MSVC and clang-cl mangle the
// const into the symbol, so a non-const definition does not link on Windows). The noise table is generated data, fnaMiPhysElementsNoise.inc:
// the same fixed-seed generator as before (s = s * 1664525 + 1013904223 from 0x9E3779B9, the high 16 bits as a signed sample).
#include <cstddef>
#include <cstdint>

namespace elements
{
    extern const int16_t smp_noise_sample[65544];
    extern const int16_t smp_sample_data[64];
    extern const size_t smp_boundaries[10];

    const int16_t smp_noise_sample[65544] = {
#include "fnaMiPhysElementsNoise.inc"
    };
    const int16_t smp_sample_data[64] = {};
    const size_t smp_boundaries[10] = {0, 4, 8, 12, 16, 20, 24, 28, 32, 36};
}
