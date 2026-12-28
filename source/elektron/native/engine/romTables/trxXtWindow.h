#pragma once
// An empty table slot: this project ships no data of the original machines. The engine runs its own
// laws and its own sounds instead (TableSource::Fna); see ../../PROVENANCE.md.
#include <array>
#include <cstddef>
#include <cstdint>

namespace fna::romTables
{
	inline constexpr size_t trxXtWindowCount = 64;
	inline constexpr int trxXtWindowFirstIndex = 0;
	inline constexpr std::array<int32_t, trxXtWindowCount> trxXtWindow{};
}
