#pragma once
// An empty table slot: this project ships no data of the original machines. The engine runs its own
// laws and its own sounds instead (TableSource::Fna); see ../../PROVENANCE.md.
#include <array>
#include <cstddef>
#include <cstdint>

namespace fna::romTables
{
	inline constexpr size_t e12Sample08Count = 16249;
	inline constexpr int e12Sample08FirstIndex = 0;
	inline constexpr std::array<int32_t, e12Sample08Count> e12Sample08{};
}
