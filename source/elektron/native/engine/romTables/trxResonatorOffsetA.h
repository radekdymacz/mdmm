#pragma once
// An empty table slot: this project ships no data of the original machines. The engine runs its own
// laws and its own sounds instead (TableSource::Fna); see ../../PROVENANCE.md.
#include <array>
#include <cstddef>
#include <cstdint>

namespace fna::romTables
{
	inline constexpr size_t trxResonatorOffsetACount = 128;
	inline constexpr int trxResonatorOffsetAFirstIndex = 0;
	inline constexpr std::array<int32_t, trxResonatorOffsetACount> trxResonatorOffsetA{};
}
