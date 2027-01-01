// Where a package has its block of original data (mdOriginalSounds.h). Made-up bytes: none of the original machines' data is here.
#include "mdOriginalSounds.h"

#include <cstdio>

namespace
{
	int g_failed = 0;
	void check(const bool _ok, const char* _what)
	{
		std::printf("%s %s\n", _ok ? "ok" : "FAIL", _what);
		g_failed += !_ok;
	}

	juce::String text(const juce::MemoryBlock& _block) { return _block.toString(); }
}

int main()
{
	using mdJucePlugin::OriginalSounds;
	const auto dir = juce::File::createTempFile("mdmm-original");
	dir.createDirectory();

	const auto exe = dir.getChildFile("Editor ä.exe");
	exe.replaceWithText("MZ the program's own bytes");
	check(OriginalSounds::find(exe).isEmpty(), "a binary without a block has none");
	check(OriginalSounds::find(dir.getChildFile("missing")).isEmpty(), "nor has one that is not there");
	const auto with = [&](const juce::int64 _size)
	{
		juce::MemoryBlock all("MZ the program's own bytes", 26);
		all.append("the block", 9);
		all.append("MDMMTAIL", 8);
		const auto le = juce::ByteOrder::swapIfBigEndian(static_cast<juce::uint64>(_size));
		all.append(&le, 8);
		exe.replaceWithData(all.getData(), all.getSize());
		return OriginalSounds::find(exe);
	};
	check(text(with(9)) == "the block", "a block behind the binary is found");
	check(with(1000).isEmpty() && with(-1).isEmpty() && with(0).isEmpty(), "a size that cannot be is no block");

	const auto contents = dir.getChildFile("Editor.app/Contents");
	const auto binary = contents.getChildFile("MacOS/Editor");
	contents.getChildFile("MacOS").createDirectory();
	contents.getChildFile("Resources").createDirectory();
	binary.replaceWithText("a program");
	check(OriginalSounds::find(binary).isEmpty(), "a bundle without the file has none");
	contents.getChildFile("Resources").getChildFile(OriginalSounds::g_fileName).replaceWithText("in the bundle");
	check(text(OriginalSounds::find(binary)) == "in the bundle", "a bundle's file is found");

	check(juce::String(OriginalSounds::load()).startsWith("original sounds: "), "this program says what it has");
	std::printf("  %s\n", OriginalSounds::load().c_str());
	dir.deleteRecursively();
	return g_failed ? 1 : 0;
}
