#pragma once

// The Monomachine track chain's lookup tables as one switchable set (docs/ROM-TABLES.md): the three envelope tables, the delay ROM and the filter ROM,
// either the original words (engine/romTables/, TableSource::Original) or the independent alternatives of fnaRomAlternatives.h (TableSource::Fna).
// A set is immutable; the chain stages read through a pointer to one, so a source change is a pointer swap. The generated set is built once, on the
// first request (call get(Fna) on the control thread before the audio callback, MmSharedTables::prepare does).
#include "fnaMmDproRom.h"
#include "fnaRomAlternatives.h"
#include "fnaTableSourceKind.h"
#include "romTables/mmDelayRom.h"
#include "romTables/mmEnvAttack.h"
#include "romTables/mmEnvDecay.h"
#include "romTables/mmEnvFall.h"
#include "romTables/mmFilterRom.h"
#include "romTables/mmPitchIncrement.h"
#include "romTables/mmReverbRom.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    struct MmRomSet
    {
        const int32_t* envAttack = nullptr;    // 128 words: attack increment per 16-frame block, by (word >> 16)
        const int32_t* envDecay = nullptr;     // 128 words: decay multiplier (negative)
        const int32_t* envFall = nullptr;      // 128 words: filter-envelope linear decrement
        const int32_t* delay = nullptr;        // 514 words: mmDelayRom
        const int32_t* filter = nullptr;       // 11,822 words from X:$141a98: mmFilterRom
        size_t filterWords = 0;
        const mm::DproSet* dpro = nullptr;     // the DPRO machines' wave, sample, kernel and row tables (fnaMmDproRom.h)
        const int32_t* reverb = nullptr;       // 790 words from X:$14561c: mmReverbRom (FX-REVERB)
        size_t reverbWords = 0;
        const int32_t* pitch = nullptr;        // 2048 words from X:$140000: mmPitchIncrement (the FX machines read it, FX-DYNAMIX as its gain table)
        size_t pitchWords = 0;

        // The original words in an "original" build; in the independent variant "Original" is not selectable and answers with the alternatives.
        static const MmRomSet& get(const TableSource source)
        {
            return effectiveTableSource(source) == TableSource::Original ? original() : generated();
        }
        static const MmRomSet& standard() { return get(defaultTableSource()); }

        // The DPRO tables of a source, built on first request (control thread, MmSharedTables::prepare).
        static const mm::DproSet& dproSet(const TableSource source)
        {
            if(effectiveTableSource(source) == TableSource::Original) { static const mm::DproSet original(TableSource::Original); return original; }
            static const mm::DproSet generated(TableSource::Fna);
            return generated;
        }
        static const MmRomSet& original()
        {
            static const MmRomSet set{romTables::mmEnvAttack.data(), romTables::mmEnvDecay.data(), romTables::mmEnvFall.data(),
                                      romTables::mmDelayRom.data(), romTables::mmFilterRom.data(), romTables::mmFilterRom.size(), &dproSet(TableSource::Original),
                                      romTables::mmReverbRom.data(), romTables::mmReverbRom.size(),
                                      romTables::mmPitchIncrement.data(), romTables::mmPitchIncrement.size()};
            return set;
        }
        static const MmRomSet& generated()
        {
            struct Storage
            {
                romAlt::MmEnvelopeWords env;
                romAlt::MmDelayRomWords delay;
                romAlt::MmFilterRomWords filter;
                romAlt::MmReverbRomWords reverb;
                std::array<int32_t, 2048> pitch{};   // round((2^22 - 1/2) 2^(i/2048)), as mm::PitchIncrementTable::fnaWord
                MmRomSet set;
                Storage()
                {
                    env.generate();
                    delay.generate();
                    filter.generate();
                    reverb.generate();
                    for(size_t i = 0; i < pitch.size(); ++i) pitch[i] = int32_t(std::floor(4194303.5 * std::exp2(double(i) / 2048.0) + 0.5));
                    set = MmRomSet{env.attack.data(), env.decay.data(), env.fall.data(), delay.words.data(), filter.words.data(), filter.words.size(), &dproSet(TableSource::Fna),
                                   reverb.words.data(), reverb.words.size(), pitch.data(), pitch.size()};
                }
            };
            static const Storage storage;
            return storage.set;
        }
    };
}
