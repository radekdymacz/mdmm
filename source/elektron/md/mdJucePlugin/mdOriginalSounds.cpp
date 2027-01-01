#include "mdOriginalSounds.h"

#include "nativeOriginalData.h"

#include <cstring>

namespace mdJucePlugin
{
	juce::MemoryBlock OriginalSounds::find(const juce::File& _binary)
	{
		juce::MemoryBlock block;
		// Contents/MacOS/<binary>
		const auto inBundle = _binary.getParentDirectory().getParentDirectory().getChildFile("Resources").getChildFile(g_fileName);
		if(_binary.getParentDirectory().getFileName() == "MacOS" && inBundle.existsAsFile())
		{
			inBundle.loadFileAsData(block);
			return block;
		}

		constexpr int tailSize = 16;
		constexpr juce::int64 maxSize = 64 * 1024 * 1024;
		juce::FileInputStream in(_binary);
		char tail[tailSize]{};
		if(in.failedToOpen() || in.getTotalLength() < tailSize || !in.setPosition(in.getTotalLength() - tailSize)
			|| in.read(tail, tailSize) != tailSize || std::memcmp(tail, "MDMMTAIL", 8) != 0)
			return block;
		const auto size = static_cast<juce::int64>(juce::ByteOrder::littleEndianInt64(tail + 8));
		if(size <= 0 || size > maxSize || size > in.getTotalLength() - tailSize || !in.setPosition(in.getTotalLength() - tailSize - size))
			return block;
		in.readIntoMemoryBlock(block, static_cast<juce::pointer_sized_int>(size));
		return block;
	}

	const char* OriginalSounds::menuLabel()
	{
		static const bool complete = mdNative::originalDataMissing().empty();
		return complete ? "NATIVE ENGINE (BUILT-IN)" : "NATIVE ENGINE (STAND-IN SOUNDS)";
	}

	const std::string& OriginalSounds::load()
	{
		static const std::string line = []() -> std::string
		{
			if(!mdNative::originalDataPlace())
				return "original sounds: as built";
			const auto block = find(juce::File::getSpecialLocation(juce::File::currentExecutableFile));
			if(block.isEmpty())
				return "original sounds: none in this package, our own instead";
			const auto error = mdNative::loadOriginalData(static_cast<const uint8_t*>(block.getData()), block.getSize());
			if(!error.empty())
				return "original sounds: our own instead, " + error;
			const auto missing = mdNative::originalDataMissing();
			return "original sounds: loaded, " + std::to_string(block.getSize()) + " bytes, " + (missing.empty() ? "complete" : "NOT complete: " + missing);
		}();
		return line;
	}
}
