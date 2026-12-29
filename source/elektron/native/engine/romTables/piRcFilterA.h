#pragma once
// A table slot: empty here, and the engine runs its own laws and its own sounds instead (TableSource::Fna). A build with
// the folder originalTables/ takes the original machine's data from there; see ../../PROVENANCE.md.
#include "../fnaRomTablesGate.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace fna::romTables
{
	inline constexpr size_t piRcFilterACount = 512;
	inline constexpr int piRcFilterAFirstIndex = 0;
	inline constexpr std::array<int32_t, piRcFilterACount> piRcFilterA
#if FNA_ROM_TABLES
	{{
#include "../../originalTables/piRcFilterA.inc"
	}};
#else
	{};
#endif
}
