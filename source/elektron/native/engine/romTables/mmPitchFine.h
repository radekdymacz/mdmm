#pragma once
// The SWAVE names of the pitch table slot (mmPitchIncrement.h).
#include "mmPitchIncrement.h"

namespace fna::romTables
{
    inline constexpr size_t mmPitchFineCount = mmPitchIncrementCount;
    inline constexpr uint32_t mmPitchFineBase = 0x140000;
    inline constexpr const auto& mmPitchFine = mmPitchIncrement;
}
