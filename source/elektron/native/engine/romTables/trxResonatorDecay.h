#pragma once
// A table slot: empty here, and the engine runs its own laws and its own sounds instead (TableSource::Fna). A build with
// the folder originalTables/ takes the original machine's data from there; see ../../PROVENANCE.md.
#include "../fnaRomTablesGate.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace fna::romTables
{
	inline constexpr size_t trxResonatorDecayCount = 4096;
	inline constexpr int trxResonatorDecayFirstIndex = -2048;
	inline FNA_TABLE std::array<int32_t, trxResonatorDecayCount> trxResonatorDecay
#if FNA_ROM_TABLES
	{{
#include "../../originalTables/trxResonatorDecay.inc"
	}};
#else
	{};
#endif
}
