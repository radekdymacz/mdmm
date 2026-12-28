#pragma once
// An empty table slot: this project ships no data of the original machines. The engine runs its own
// laws and its own sounds instead (TableSource::Fna); see ../../PROVENANCE.md.
#include <array>
#include <cstddef>
#include <cstdint>

namespace fna::romTables
{
	inline constexpr size_t mmDproSampleCount = 63049;
	inline constexpr uint32_t mmDproSampleBase = 0x103e7b;
	inline constexpr std::array<int32_t, mmDproSampleCount> mmDproSample{};
}
