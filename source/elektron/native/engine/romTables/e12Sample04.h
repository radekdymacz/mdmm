#pragma once
// A table slot: empty here, and the engine runs its own laws and its own sounds instead (TableSource::Fna). A build with
// the folder originalTables/ takes the original machine's data from there; see ../../PROVENANCE.md.
#include "../fnaRomTablesGate.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace fna::romTables
{
	inline constexpr size_t e12Sample04Count = 6104;
	inline constexpr int e12Sample04FirstIndex = 0;
	inline FNA_TABLE std::array<int32_t, e12Sample04Count> e12Sample04
#if FNA_ROM_TABLES
	{{
#include "../../originalTables/e12Sample04.inc"
	}};
#else
	{};
#endif
}
