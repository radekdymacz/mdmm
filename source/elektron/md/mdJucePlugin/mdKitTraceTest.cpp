// The log line that says why a kit is called edited (mdKitTrace.h).
#include "mdKitTrace.h"

#include <cstdio>

namespace
{
	int g_failures = 0;
	void check(const bool _ok, const char* _what)
	{
		std::printf("  %s %s\n", _ok ? "ok  " : "FAIL", _what);
		g_failures += _ok ? 0 : 1;
	}
}

int main()
{
	const auto parse = [](const char* _s) { return *elektronData::json::parse(_s); };
	mdJucePlugin::KitTrace t;
	check(!t.look("clean", 5, 100) && !t.look("unknown", 5, 110), "clean or not known: nothing to say");
	t.command(parse(R"({"op":"play"})"), 1000);
	t.command(parse(R"({"op":"param","v":1})"), 2000);
	t.command(parse(R"({"op":"param","v":2})"), 2500);
	check(t.look("edited", 5, 103) && !t.look("edited", 5, 120), "said once");
	const auto s = t.line(parse(R"({"name":"A","t":[{"p":[1,2]},{"p":[3,4]}]})"), parse(R"({"name":"A","t":[{"p":[1,2]},{"p":[3,9]}]})"), 3000, 103);
	std::printf("       %s\n", s.c_str());
	check(s.find("kit 6 is edited: t[1].p[1]: working 4, stored 9 |") == 0, "the field, both values");
	check(s.find("saved: 3 |") != std::string::npos, "the MIDI that came since it was clean");
	check(s.find(R"({"op":"play"} 2000 ms ago; {"op":"param","v":2} x2 500 ms ago)") != std::string::npos, "the commands, a run of one op as one");
	check(!t.look("clean", 5, 130) && t.look("edited", 5, 130), "said again after it was clean");
	check(t.look("edited", 6, 130), "another kit is said for itself");
	std::printf("mdKitTraceTest: %s\n", g_failures ? "FAIL" : "PASS");
	return g_failures ? 1 : 0;
}
