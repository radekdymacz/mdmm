// The file of the person's sounds (mdSoundsFile.h): two windows keep each other's, what one threw away goes, a broken file is put
// aside and never lost, nothing but sounds gets in.
#include "mdSoundsFile.h"

#include <cstdio>

namespace
{
	int g_failures = 0;
	void check(const bool _ok, const char* const _what)
	{
		std::printf("  %s %s\n", _ok ? "ok  " : "FAIL", _what);
		if(!_ok) ++g_failures;
	}
	std::string data(const char _c) { return std::string(256, _c); }
	std::string sound(const char* const _name, const char _c)
	{
		return std::string(R"({"name":")") + _name + R"(","group":"pads","data":")" + data(_c) + "\"}";
	}
}

int main()
{
	using namespace mdJucePlugin::soundsFile;
	const auto dir = juce::File::createTempFile("mdSoundsFileTest");
	const auto file = dir.getChildFile("sounds").getChildFile("Monomachine sounds.json");
	std::string error;
	const auto run = [&](const std::string& _json)
	{
		const auto message = elektronData::json::parse(_json);
		return message ? handle(file, *message, error) : Sounds{};
	};

	check(run(R"({"op":"sounds"})") == Sounds{} && error.empty() && !file.exists(), "nothing saved: nothing read, no file made");
	auto s = run(R"({"op":"sounds","user":[)" + sound("ONE", '1') + R"(],"fav":["SLOW HARBOUR"]})");
	check(error.empty() && s.user.size() == 1 && s.fav.size() == 1 && file.existsAsFile(), "the first sound makes the file");
	s = run(R"({"op":"sounds","user":[)" + sound("TWO", '2') + R"(],"fav":[]})");
	check(s.user.size() == 2 && s.user[0].name == "TWO" && s.fav.size() == 1, "a second window's sound comes beside the first's");
	check(run(R"({"op":"sounds"})") == s, "read again: the same");
	s = run(R"({"op":"sounds","user":[)" + sound("TWO B", '2') + R"(],"fav":[]})");
	check(s.user.size() == 2 && s.user[0].name == "TWO B", "the same sound under another name is that sound, renamed");
	s = run(R"({"op":"sounds","user":[],"fav":[],"gone":[")" + data('1') + R"("],"goneFav":["SLOW HARBOUR"]})");
	check(s.user.size() == 1 && s.user[0].name == "TWO B" && s.fav.empty(), "what was thrown away goes, the rest stays");
	s = run(R"({"op":"sounds","user":[{"name":"X","data":"12"},{"name":"","data":")" + data('3') + R"("},7,{"name":"Y","data":")" + data('G') + R"("}]})");
	check(s.user.size() == 1, "what is no sound stays out");

	file.replaceWithText("{ broken");
	check(run(R"({"op":"sounds"})").user.empty() && file.loadFileAsString() == "{ broken", "a broken file: nothing read, nothing written");
	s = run(R"({"op":"sounds","user":[)" + sound("NEW", '4') + "]}");
	const auto aside = file.getParentDirectory().findChildFiles(juce::File::findFiles, false, "*.broken");
	check(error.empty() && s.user.size() == 1 && aside.size() == 1 && aside[0].loadFileAsString() == "{ broken", "a new sound: the broken file is put aside");
	check(run(R"({"op":"sounds"})").user.size() == 1, "and the new file reads");

	dir.deleteRecursively();
	std::printf("%s\n", g_failures ? "FAILED" : "all ok");
	return g_failures ? 1 : 0;
}
