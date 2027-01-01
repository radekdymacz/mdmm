#pragma once
// A table slot: empty here, and the engine runs its own laws and its own sounds instead (TableSource::Fna). A build with
// the folder originalTables/ takes the original machine's data from there; see ../../PROVENANCE.md.
#include "../fnaRomTablesGate.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace fna::romTables
{
	inline constexpr size_t trxXcWindowCount = 32;
	inline constexpr int trxXcWindowFirstIndex = 0;
	inline FNA_TABLE std::array<int32_t, trxXcWindowCount> trxXcWindow
#if FNA_ROM_TABLES
	{{
#include "../../originalTables/trxXcWindow.inc"
	}};
#else
	{};
#endif
}
