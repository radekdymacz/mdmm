#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace mdmmWeb
{
	// The original machines' tables, samples and factory content as one block, for a page built without them (MDMM_WEB_SLOTS).
	// scripts/mdmm-web-original.mjs makes the block on the computer that has the folders and puts it into the page:
	//   "MDMMORIG", u32 version, u32 size of all, u32 checksum (FNV-1a of what follows), u32 entries, then per entry
	//   u32 size and text of the name (the .inc file's: "t/" a table, "s/" a sample, "c/" content), u32 bytes a value
	//   (1, 2, 4), u32 values, u32 rate and u32 size and text of the label (a ROM slot's), the values. Little endian.
	// Before the first machine is made. Returns what is wrong with it; empty: all is in place.
	std::string loadOriginal(const uint8_t* _data, size_t _size);
}
