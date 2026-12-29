#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace mdNative
{
	// The original machines' factory kits, patterns and songs, when a build has them: they come in a folder of their own
	// (originalContent/ beside this one, made from the user's own ROM by scripts/mdmm-original-content.py, with its own
	// licence notice), and the build compiles them in when that folder is there (MDMM_ORIGINAL_CONTENT). Without them the
	// machines start with this project's own (nativeStarter.cpp, nativeMonoStarter.cpp).
	struct OriginalContent
	{
		// SysEx dumps as the machine sends them, one after another
		const uint8_t* machinedrum = nullptr;
		size_t machinedrumSize = 0;
		const uint8_t* monomachine = nullptr;
		size_t monomachineSize = 0;
	};

	const OriginalContent& originalContent();
	// Tests: other content in its place, for the machines made after it. Null: the build's.
	void setOriginalContentForTest(const OriginalContent* _content);

	// The dumps of a block, each with its F0 and F7; what is between two dumps is left out.
	std::vector<std::vector<uint8_t>> splitDumps(const uint8_t* _data, size_t _size);
}
