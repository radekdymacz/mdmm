#pragma once

#include <juce_core/juce_core.h>

#include <string>

namespace mdJucePlugin
{
	// The original machines' waves, drums, tables and kits for our own engine, when a package carries them: a block
	// (mdNative::loadOriginalData) that scripts/mdmm-app-original.mjs puts into a built package, so the builds and the
	// repository have none of it. It is
	//   in a macOS bundle: Contents/Resources/mdmm-original.dat (the signature covers it)
	//   elsewhere: behind the program's or plug-in's own binary, then "MDMMTAIL" and the block's size (u64, little endian),
	//   so that a copied .exe or .so still has it.
	struct OriginalSounds
	{
		static constexpr const char* g_fileName = "mdmm-original.dat";

		// The block of this binary; empty: it has none.
		static juce::MemoryBlock find(const juce::File& _binary);

		// Loads this program's or plug-in's own block, once a process and before the first machine. What happened, for the log.
		static const std::string& load();

		// Our own engine's entry in the engine menu: it says so when a sound of it is a stand-in, as in a build without the block.
		static const char* menuLabel();
	};
}
