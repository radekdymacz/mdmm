#pragma once
// A table slot: empty here, and the engine runs its own laws and its own sounds instead (TableSource::Fna). A build with
// the folder originalTables/ takes the original machine's data from there; see ../../PROVENANCE.md.
#include "../fnaRomTablesGate.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace fna::romTables
{
	inline constexpr size_t mmVo6SetupCount = 357;
	inline constexpr size_t mmVo6FrameCount = 210;
	inline FNA_TABLE std::array<int32_t, mmVo6SetupCount> mmVo6Setup
#if FNA_ROM_TABLES
	{{
#include "../../originalTables/mmVo6Setup.inc"
	}};
#else
	{};
#endif
	inline FNA_TABLE std::array<int32_t, mmVo6FrameCount> mmVo6Frame
#if FNA_ROM_TABLES
	{{
#include "../../originalTables/mmVo6Frame.inc"
	}};
#else
	{};
#endif
}
