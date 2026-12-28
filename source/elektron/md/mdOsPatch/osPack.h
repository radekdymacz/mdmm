#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace mdOsPatch
{
	// The packed sections of the Machinedrum's and the Monomachine's OS (an NRV2-like byte code: literals, matches with
	// a repeated offset, an end mark). Pure, no firmware in here.

	// What the stream at _data holds, up to _maxSize bytes; _used gets the stream's length. Nothing if it is damaged.
	std::optional<std::vector<uint8_t>> unpack(const uint8_t* _data, size_t _size, size_t _maxSize, size_t* _used = nullptr);

	// A short stream for _data: the same bytes in give the same stream on every computer.
	std::vector<uint8_t> pack(const std::vector<uint8_t>& _data);
}
