// The Plaits wavetable bank is not vendored (licence rule, docs/MACHINES.md Mutable Instruments machines 1.3: the origin of waves.bin is unconfirmed).
// The two vendored engines that can read it (wave terrain, chord) get this silent stand-in of the same size (3 banks of 64 waves of 132 words) so they link;
// the machine adapters (fnaMiPlaitsSynth.h) keep their controls out of the range that reads it, so the table is never audible.
#include <cstdint>

namespace plaits
{
    extern const int16_t wav_integrated_waves[];
    const int16_t wav_integrated_waves[3 * 64 * 132] = {};
}
