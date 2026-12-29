#pragma once
// A table slot: empty here, and the engine runs its own laws and its own sounds instead (TableSource::Fna). A build with
// the folder originalTables/ takes the original machine's data from there; see ../../PROVENANCE.md.
#include "../fnaRomTablesGate.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace fna::romTables
{
	inline constexpr size_t e12Sample02Count = 2916;
	inline constexpr int e12Sample02FirstIndex = 0;
	inline constexpr std::array<int32_t, e12Sample02Count> e12Sample02
#if FNA_ROM_TABLES
	{{
#include "../../originalTables/e12Sample02.inc"
	}};
#else
	{};
#endif
}
