// A MIDI keyboard on the selected track (mdKeyTrack.h) and what the processor tells the machine (mdOwnEngineFeed.h).
#include "mdKeyTrack.h"
#include "mdOwnEngineFeed.h"

#include <cstdio>
#include <string>
#include <utility>

namespace
{
	int g_failures = 0;
	void check(const std::string& _is, const std::string& _want, const char* const _what)
	{
		const bool ok = _is == _want;
		std::printf("  %s %s%s\n", ok ? "ok  " : "FAIL", _what, ok ? "" : (": " + _is + " instead of " + _want).c_str());
		if(!ok) ++g_failures;
	}

	struct Machine
	{
		std::string log;
		void byTrack(const int _t, const uint8_t _s, const uint8_t _a, const uint8_t _b) { add("T" + std::to_string(_t + 1), _s, _a, _b); }
		void byChannel(const uint8_t _s, const uint8_t _a, const uint8_t _b) { add("ch", _s, _a, _b); }
		void add(const std::string& _to, const uint8_t _s, const uint8_t _a, const uint8_t _b)
		{
			char text[48];
			std::snprintf(text, sizeof(text), " %02x %d %d", _s, _a, _b);
			log += (log.empty() ? "" : ", ") + _to + text;
		}
		std::string take() { return std::exchange(log, {}); }
	};

	struct Device
	{
		double load = -2;
		int track = -2, loads = 0, releases = 0;
		bool extras = false;
		void setLoad(const double _l) { load = _l; ++loads; }
		void setExtras(const bool _on) { extras = _on; }
		void setKeysTrack(const int _t) { track = _t; }
		void releaseKeys() { ++releases; }
	};
}

int main()
{
	mdJucePlugin::KeyTrack k;
	Machine m;
	const auto in = [&](const int _s, const int _a, const int _b)
	{
		k.take(m, static_cast<uint8_t>(_s), static_cast<uint8_t>(_a), static_cast<uint8_t>(_b));
		return m.take();
	};

	std::string first;		// two messages: one after the other
	check(in(0x92, 60, 100), "ch 92 60 100", "by channel a key goes as it came");
	k.select(2);
	check(in(0x82, 60, 0), "ch 82 60 0", "and ends by its channel after a track was selected");
	check(in(0x9f, 60, 100), "T3 90 60 100", "a key plays the selected track, whatever its channel");
	check(in(0x9f, 64, 90), "T3 90 64 90", "a second one too: a chord");
	k.select(11);
	check(in(0x9f, 60, 0), "T3 80 60 0", "a key ends on the track it began on");
	check(in(0x9f, 67, 80), "T12 90 67 80", "the next one plays the new track");
	k.select(-1);
	first = in(0x8f, 64, 0);
	check(first + "; " + in(0x8f, 67, 0), "T3 80 64 0; T12 80 67 0", "also when the channels say again");

	k.select(0);
	in(0x90, 60, 100);
	first = in(0xb0, 64, 127);
	check(first + in(0x80, 60, 0), "", "the pedal holds a key let go");
	check(in(0x90, 60, 80), "T1 80 60 0, T1 90 60 80", "the same key again: the old one ends first");
	first = in(0x80, 60, 0);
	check(first + in(0xb0, 64, 0), "T1 80 60 0", "the pedal up: it ends");
	first = in(0xe0, 0, 100);
	check(first + "; " + in(0xb3, 1, 50), "T1 e0 0 100; T1 b0 1 50", "bend and wheel are the track's joystick");
	first = in(0xb0, 74, 50);
	check(first + in(0xc0, 3, 0), "", "a controller's other knobs turn nothing");
	in(0x90, 60, 100);
	in(0x90, 62, 100);
	check(in(0xb0, 123, 0), "T1 80 60 0, T1 80 62 0", "all notes off ends every key");
	in(0x90, 60, 100);
	k.release(m);
	check(m.take(), "T1 80 60 0", "a keyboard that went away leaves no key");
	k.select(-1);
	check(in(0xb5, 64, 127), "ch b5 64 127", "the pedal by channel");
	k.select(0);
	check(in(0xb5, 64, 0), "ch b5 64 0", "comes up there too");

	mdJucePlugin::OwnEngineFeed feed;
	Device d;
	feed.tell(d);
	check(std::to_string(d.loads) + " " + std::to_string(d.track), "0 -1", "nothing measured: nothing told, the channels say");
	for(int i = 0; i < 8; ++i)
		feed.onBlock(8'000'000, 480, 48000, false);		// 10 ms each, 8 of them work
	feed.setKeysTrack(4);
	feed.letGo();
	feed.tell(d);
	feed.tell(d);
	check(std::to_string(d.loads) + " " + std::to_string(static_cast<int>(d.load * 100 + .5)) + " " + std::to_string(d.track) + " " + std::to_string(d.releases),
		"1 80 4 1", "a reading every 50 ms, told once");
	check(d.extras ? "all" : "plain", "all", "extra effects are on by themselves");
	feed.setExtras(false);
	feed.tell(d);
	check(d.extras ? "all" : "plain", "plain", "and off when the person wants the original");
	feed.onBlock(1, 480, 48000, true);
	feed.tell(d);
	check(d.load < 0 ? "all" : "guarded", "all", "a render to a file plays every voice");

	std::printf("%s\n", g_failures ? "FAILED" : "all ok");
	return g_failures ? 1 : 0;
}
