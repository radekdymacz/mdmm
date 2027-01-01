#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace mdNative
{
	// The original machines' tables, samples and factory content as one block, for a build that has none of them compiled in
	// but places for them (MDMM_ORIGINAL_SLOTS): the browser's pages and the packages of a release. The block is made on the
	// computer that has the folders (scripts/mdmm-web-original.mjs, scripts/mdmm-app-original.mjs):
	//   "MDMMORIG", u32 version, u32 size of all, u32 checksum (FNV-1a of what follows), u32 entries, then per entry
	//   u32 size and text of the name (the .inc file's: "t/" a table, "s/" a sample, "c/" content), u32 bytes a value
	//   (1, 2, 4), u32 values, u32 rate and u32 size and text of the label (a ROM slot's), the values. Little endian.
	// Once, before the first machine is made. Returns what is wrong with it; empty: all is in place. After an error, and
	// without a call, the machines play this project's own sounds.
	std::string loadOriginalData(const uint8_t* _data, size_t _size);
	// Whether this build has the places.
	bool originalDataPlace();
	// What the machines still play stand-ins for, by name; empty: nothing. However the data came, compiled in or loaded.
	std::string originalDataMissing();
}
