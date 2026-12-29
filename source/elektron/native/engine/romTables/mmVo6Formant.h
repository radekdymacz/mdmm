#pragma once
// A table slot: empty here, and the engine runs its own laws and its own sounds instead (TableSource::Fna). A build with
// the folder originalTables/ takes the original machine's data from there; see ../../PROVENANCE.md.
#include "../fnaRomTablesGate.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace fna::romTables
{
	inline constexpr size_t mmVo6FormantCount = 6272;
	inline constexpr uint32_t mmVo6FormantBase = 0x1001d1;
	inline constexpr std::array<int32_t, mmVo6FormantCount> mmVo6Formant
#if FNA_ROM_TABLES
	{{
#include "../../originalTables/mmVo6Formant.inc"
	}};
#else
	{};
#endif
}
