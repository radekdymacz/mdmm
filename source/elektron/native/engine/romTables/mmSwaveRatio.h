#pragma once
// An empty table slot: this project ships no data of the original machines. The engine runs its own
// laws and its own sounds instead (TableSource::Fna); see ../../PROVENANCE.md.
#include <array>
#include <cstddef>
#include <cstdint>

namespace fna::romTables
{
	inline constexpr size_t mmSwaveRatioCount = 513;
	inline constexpr uint32_t mmSwaveRatioBase = 0x101b7b;
	inline constexpr std::array<int32_t, mmSwaveRatioCount> mmSwaveRatio{};
}
