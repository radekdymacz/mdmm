#pragma once
// A table slot: empty here, and the engine runs its own laws and its own sounds instead (TableSource::Fna). A build with
// the folder originalTables/ takes the original machine's data from there; see ../../PROVENANCE.md.
#include "../fnaRomTablesGate.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace fna::romTables
{
	inline constexpr size_t mmSwaveSmoothCount = 224;
	inline constexpr uint32_t mmSwaveSmoothBase = 0x143d06;
	inline FNA_TABLE std::array<int32_t, mmSwaveSmoothCount> mmSwaveSmooth
#if FNA_ROM_TABLES
	{{
#include "../../originalTables/mmSwaveSmooth.inc"
	}};
#else
	{};
#endif
}
