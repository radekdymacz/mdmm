#pragma once
// An empty table slot: this project ships no data of the original machines. The engine runs its own
// laws and its own sounds instead (TableSource::Fna); see ../../PROVENANCE.md.
#include <array>
#include <cstddef>
#include <cstdint>

namespace fna::romTables
{
	inline constexpr size_t masterEqPeakFrequencyCount = 128;
	inline constexpr int masterEqPeakFrequencyFirstIndex = 0;
	inline constexpr std::array<int32_t, masterEqPeakFrequencyCount> masterEqPeakFrequency{};
}
