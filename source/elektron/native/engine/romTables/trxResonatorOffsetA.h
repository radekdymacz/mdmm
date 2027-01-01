#pragma once
// A table slot: empty here, and the engine runs its own laws and its own sounds instead (TableSource::Fna). A build with
// the folder originalTables/ takes the original machine's data from there; see ../../PROVENANCE.md.
#include "../fnaRomTablesGate.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace fna::romTables
{
	inline constexpr size_t trxResonatorOffsetACount = 128;
	inline constexpr int trxResonatorOffsetAFirstIndex = 0;
	inline FNA_TABLE std::array<int32_t, trxResonatorOffsetACount> trxResonatorOffsetA
#if FNA_ROM_TABLES
	{{
#include "../../originalTables/trxResonatorOffsetA.inc"
	}};
#else
	{};
#endif
}
