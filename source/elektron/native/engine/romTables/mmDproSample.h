#pragma once
// A table slot: empty here, and the engine runs its own laws and its own sounds instead (TableSource::Fna). A build with
// the folder originalTables/ takes the original machine's data from there; see ../../PROVENANCE.md.
#include "../fnaRomTablesGate.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace fna::romTables
{
	inline constexpr size_t mmDproSampleCount = 63049;
	inline constexpr uint32_t mmDproSampleBase = 0x103e7b;
	inline constexpr std::array<int32_t, mmDproSampleCount> mmDproSample
#if FNA_ROM_TABLES
	{{
#include "../../originalTables/mmDproSample.inc"
	}};
#else
	{};
#endif
}
