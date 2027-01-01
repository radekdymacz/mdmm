#pragma once
// A table slot: empty here, and the engine runs its own laws and its own sounds instead (TableSource::Fna). A build with
// the folder originalTables/ takes the original machine's data from there; see ../../PROVENANCE.md.
#include "../fnaRomTablesGate.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace fna::romTables
{
	inline constexpr size_t e12QOffsetS2Count = 128;
	inline constexpr int e12QOffsetS2FirstIndex = 0;
	inline FNA_TABLE std::array<int32_t, e12QOffsetS2Count> e12QOffsetS2
#if FNA_ROM_TABLES
	{{
#include "../../originalTables/e12QOffsetS2.inc"
	}};
#else
	{};
#endif
}
