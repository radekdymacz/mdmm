#pragma once
// A table slot: empty here, and the engine runs its own laws and its own sounds instead (TableSource::Fna). A build with
// the folder originalTables/ takes the original machine's data from there; see ../../PROVENANCE.md.
#include "../fnaRomTablesGate.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace fna::romTables
{
	inline constexpr size_t trxB2HoldTableCount = 256;
	inline constexpr int trxB2HoldTableFirstIndex = 0;
	inline FNA_TABLE std::array<int32_t, trxB2HoldTableCount> trxB2HoldTable
#if FNA_ROM_TABLES
	{{
#include "../../originalTables/trxB2HoldTable.inc"
	}};
#else
	{};
#endif
}
