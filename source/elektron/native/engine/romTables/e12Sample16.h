#pragma once
// An empty table slot: this project ships no data of the original machines. The engine runs its own
// laws and its own sounds instead (TableSource::Fna); see ../../PROVENANCE.md.
#include <array>
#include <cstddef>
#include <cstdint>

namespace fna::romTables
{
	inline constexpr size_t e12Sample16Count = 3942;
	inline constexpr int e12Sample16FirstIndex = 0;
	inline constexpr std::array<int32_t, e12Sample16Count> e12Sample16{};
}
