#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace mdmmWeb
{
	// The original machines' data for a page built without it (MDMM_WEB_SLOTS): mdNative::loadOriginalData.
	std::string loadOriginal(const uint8_t* _data, size_t _size);
}
