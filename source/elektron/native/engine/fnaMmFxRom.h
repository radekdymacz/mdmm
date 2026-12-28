#pragma once
// The X ROM words the FX machines read, by their DSP address (docs/ROM-TABLES.md, docs/MACHINES.md (Monomachine FX machines and the bus model (review record))). The blocks are the ones the track chain and the
// other machines already carry (engine/romTables/): the pitch increment table X:$140000..$1407ff, the filter / EQ / gain curves X:$141a98..$1448c5 and the
// delay constants X:$144ac7..$144cc8 and the reverb data X:$14561c..$145931. A read outside them returns 0 and is counted (the model's domain ends there).
#include "romTables/mmDelayRom.h"
#include "romTables/mmFilterRom.h"
#include "romTables/mmPitchIncrement.h"
#include "romTables/mmReverbRom.h"
#include <cstdint>

namespace fna::mm
{
    struct FxRomReader
    {
        // The words the FX machines read, by block: the original words, or the independent alternatives (MmRomSet::generated, romAlt::MmReverbRomWords) the engine passes in.
        const int32_t* pitch = romTables::mmPitchIncrement.data();
        size_t pitchWords = romTables::mmPitchIncrement.size();
        const int32_t* filter = romTables::mmFilterRom.data();
        size_t filterWords = romTables::mmFilterRom.size();
        const int32_t* delay = romTables::mmDelayRom.data();
        size_t delayWords = romTables::mmDelayRom.size();
        const int32_t* reverb = romTables::mmReverbRom.data();
        size_t reverbWords = romTables::mmReverbRom.size();
        mutable uint32_t misses = 0;
        [[nodiscard]] int32_t x(const uint32_t address) const
        {
            const uint32_t a = address & 0xffffff;
            if(a >= 0x140000 && a - 0x140000 < pitchWords) return pitch[a - 0x140000];
            if(a >= romTables::mmFilterRomBase && a - romTables::mmFilterRomBase < filterWords) return filter[a - romTables::mmFilterRomBase];
            if(a >= 0x144ac7 && a - 0x144ac7 < delayWords) return delay[a - 0x144ac7];
            if(a >= romTables::mmReverbRomBase && a - romTables::mmReverbRomBase < reverbWords) return reverb[a - romTables::mmReverbRomBase];
            ++misses;
            return 0;
        }
        // The original words (the gates and the known-answer tests).
        static const FxRomReader& original() { static const FxRomReader reader; return reader; }
    };

    // The phase increment the dispatcher forms from the pitch word before a render (a 56-bit accumulator value): the increment table word at the pitch's
    // 2048-step index, scaled by the octave, times $1d22a.
    inline int64_t fxPitchIncrement(const FxRomReader& rom, const int32_t pitch)
    {
        int64_t a = fromWord(pitch);
        const int octave = a1(asr(a, 11));
        const uint32_t index = uint32_t(a1(a)) & 0x7ff;
        a = fromWord(rom.x(0x140000 + index));
        a = asl(asr(a, 10), octave);
        const int32_t x0 = limit(a);
        return asr(mpy(0x1d22a, x0), 3);
    }
}
