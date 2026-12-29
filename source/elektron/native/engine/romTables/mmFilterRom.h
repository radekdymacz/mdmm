#pragma once
// A table slot: empty here, and the engine runs its own laws and its own sounds instead (TableSource::Fna). A build with
// the folder originalTables/ takes the original machine's data from there; see ../../PROVENANCE.md.
#include "../fnaRomTablesGate.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace fna::romTables
{
	inline constexpr uint32_t mmFilterRomBase = 0x141a98;
	inline constexpr std::array<int32_t, 11822> mmFilterRom
#if FNA_ROM_TABLES
	{{
#include "../../originalTables/mmFilterRom.inc"
	}};
#else
	{};
#endif
}
