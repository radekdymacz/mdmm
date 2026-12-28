#pragma once
// An empty table slot: this project ships no data of the original machines. The engine runs its own
// laws and its own sounds instead (TableSource::Fna); see ../../PROVENANCE.md.
#include <array>
#include <cstddef>
#include <cstdint>

namespace fna::romTables
{
	inline constexpr size_t mmDproWaveCount = 8448;
	inline constexpr uint32_t mmDproWaveBase = 0x101d7b;
	inline constexpr std::array<int32_t, mmDproWaveCount> mmDproWave{};
}
