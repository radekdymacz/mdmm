// Ableton Link and the ROM's Monomachine: PLAY at any time after LINK on starts it. The firmware stores a changed GLOBAL at once
// and runs on it only when it is made active again, which the editor does once it has left SYSEX RECV; a Start before that
// is lost. Then the Machinedrum beside it in one session: whoever is started, however soon after LINK on, both play the
// session's bar (each machine's step against Link's beat), not a beat or a bar apart. The whole standalone editors, blocks
// in real time, no sound card, about four minutes:
//   GEARMULATOR_MM_FIRMWARE_BIN=<ROM> GEARMULATOR_MD_FIRMWARE_BIN=<ROM> mdLinkFirmwareTest
//   (without the Machinedrum's ROM the first part only)
//   mdLinkFirmwareTest native        (our own engine; no ROM: the test itself)
// Exits 77 without the ROM, and with another Link app on the network (Live: it would be started and stopped). The config is
// isolated (EphemeralConfig), the device home an empty temp folder.

#include "mdDeskHost.h"
#include "mdDeskSession.h"
#include "mdLinkClock.h"
#include "mdNativeDevice.h"
#include "mdPluginProcessor.h"

#include "mdLib/mddeskdevice.h"

#include "elektronData/json.h"
#include "synthLib/plugin.h"
#include "synthLib/romLoader.h"

#include "juce_audio_utils/juce_audio_utils.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#if JUCE_MAC
#include <CoreFoundation/CoreFoundation.h>
#else
namespace juce::detail
{
	bool dispatchNextMessageOnSystemQueue(bool _returnIfNoPendingMessages);
}
#endif

namespace
{
	using Value = elektronData::json::Value;
	using Clock = std::chrono::steady_clock;

	int g_failures = 0;
	void check(const bool _ok, const std::string& _what)
	{
		std::printf("  %s: %s\n", _ok ? "ok" : "FAIL", _what.c_str());
		std::fflush(stdout);
		if(!_ok)
			++g_failures;
	}

	void pump(const int _ms)
	{
		const auto end = Clock::now() + std::chrono::milliseconds(_ms);
		while(Clock::now() < end)
		{
#if JUCE_MAC
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.008, false);
#else
			if(!juce::detail::dispatchNextMessageOnSystemQueue(true))
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
#endif
		}
	}

	// How long it took (ms), -1: not in that time
	int until(const std::function<bool()>& _done, const int _ms)
	{
		const auto from = Clock::now();
		const auto passed = [&] { return static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - from).count()); };
		while(!_done())
		{
			if(passed() > _ms)
				return -1;
			pump(20);
		}
		return passed();
	}

	struct Editor
	{
		static constexpr int g_block = 128;
		static constexpr double g_rate = 48000;

		// a new step, and what is heard: at which beat of the session
		struct At
		{
			double beat;
			int step;		// -1: the first sound after silence
		};

		std::string name;
		mdJucePlugin::LinkClock* beats = nullptr;	// a peer that only looks
		std::mutex lock;
		std::vector<At> seen;
		std::unique_ptr<mdJucePlugin::AudioPluginAudioProcessor> processor;
		mdJucePlugin::DeskSession* session = nullptr;
		Value link;
		std::atomic<bool> run{true}, playing{false}, rom{false};
		std::atomic<int> steps{0};
		std::thread audio;

		Editor(const md::MachineModel _model, const juce::File& _root, mdJucePlugin::LinkClock* _beats) : name(_model == md::MachineModel::Monomachine ? "MM" : "MD"), beats(_beats)
		{
			mdJucePlugin::AudioPluginAudioProcessor::EphemeralConfig config;
			const auto home = _root.getChildFile(juce::String(name));
			home.createDirectory();
			config.deviceHomePath = home.getFullPathName().toStdString() + "/";
			config.standaloneState = true;
			processor = std::make_unique<mdJucePlugin::AudioPluginAudioProcessor>(_model, config);
			host().prepareToPlay(g_rate, g_block);
			audio = std::thread([this] { play(); });
		}
		~Editor()
		{
			run = false;
			audio.join();
			if(session)
				session->detach();
			host().releaseResources();
		}
		juce::AudioProcessor& host() { return *processor; }

		void play()
		{
			juce::AudioBuffer<float> buf(host().getTotalNumOutputChannels(), g_block);
			juce::MidiBuffer midi;
			const auto period = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(g_block / g_rate));
			auto next = Clock::now();
			int last = -1;
			bool sounds = false;
			const bool mm = name == "MM";
			while(run)
			{
				midi.clear();
				buf.clear();
				host().processBlock(buf, midi);
				int step = -1;
				bool on = false;
				processor->getPlugin().withDeviceLocked([&](synthLib::Device* _d)
				{
					const auto read = [&](const auto& _t) { if(_t) { step = _t->step; on = _t->running == 1; } };
					const auto readMd = [&](const auto& _t) { if(_t) { step = _t->step; on = _t->playing == 1; } };
					if(auto* const n = dynamic_cast<mdJucePlugin::NativeDevice*>(_d))
					{
						if(mm) read(n->mmTelemetry());
						else readMd(n->telemetry());
					}
					else if(auto* const d = dynamic_cast<md::DeskDevice*>(_d))
					{
						rom = true;
						if(mm) read(d->getMmTelemetry());
						else readMd(d->getSequencerTelemetry());
					}
				});
				if(on && step != last)
				{
					++steps;
					note(step);
				}
				if(!on)
					sounds = false;
				else if(!sounds && buf.getMagnitude(0, 0, g_block) > 0.01f)
				{
					sounds = true;
					note(-1);
				}
				last = on ? step : -1;
				playing = on;
				next += period;
				if(const auto now = Clock::now(); now - next > std::chrono::milliseconds(100))
					next = now;		// late: not made up with a burst
				std::this_thread::sleep_until(next);
			}
		}

		void note(const int _step)
		{
			if(!beats)
				return;
			const std::lock_guard l(lock);
			seen.push_back({beats->beat(), _step});
		}
		std::vector<At> take()
		{
			const std::lock_guard l(lock);
			return std::exchange(seen, {});
		}

		// A reboot replaces the session: the page is attached to the new one
		mdJucePlugin::DeskSession& now()
		{
			auto* const s = processor->getDeskHost()->session();
			if(s != session)
			{
				session = s;
				s->setLog([this](const std::string& _l)
				{
					if(_l.rfind("link: ", 0) == 0 || _l.rfind("host stop", 0) == 0)
						std::printf("       %s %8.2f %s\n", name.c_str(), beats ? beats->beat() : 0.0, _l.c_str());
				});
				s->attach([this](const Value& _m) { if(const auto* t = _m.find("type"); t && t->isString() && t->asString() == "link") link = _m; });
				s->onPageMessage(*elektronData::json::parse(R"({"op":"ready"})"));
			}
			return *s;
		}
		void op(const std::string& _json) { now().onPageMessage(*elektronData::json::parse(_json)); }
		bool says(const char* _status) { return now().status().find(_status) != std::string::npos; }
		bool linkSays(const char* _key) const { const auto* v = link.find(_key); return v && v->isBool() && v->asBool(); }
		// nothing on its way to the machine
		bool quiet() { return says("\"recv\":\"idle\"") && says("\"recvQueued\":0") && !says("\"globalApplied\":false"); }

		// PLAY, a few steps, STOP. How long the start took.
		void playNow(const std::string& _when)
		{
			steps = 0;
			op(R"({"op":"play"})");
			const int ms = until([&] { return steps >= 8; }, 15000);
			check(ms >= 0, _when + (ms >= 0 ? ": it plays, 8 steps after " + std::to_string(ms) + " ms" : ": it stands; " + session->status()));
			op(R"({"op":"stop"})");
			check(until([&] { return !playing; }, 4000) >= 0, "  and STOP stops it");
		}
	};

	// Where a machine plays against the session's bar, in steps (16 a bar): 0 on it, 4 a beat ahead, -4 a beat behind. The
	// median of its steps, and how far they are from it.
	struct Place
	{
		double steps = 0, spread = 99;
		size_t n = 0;
		double sound = -99;		// the beat of its bar the first sound came at (-0.5 to 3.5)
	};
	Place placeOf(const std::vector<Editor::At>& _seen)
	{
		Place p;
		std::vector<double> off;
		for(const auto& a : _seen)
		{
			if(a.step < 0)
			{
				if(p.sound < -9)
					p.sound = a.beat - std::floor((a.beat + 0.5) / 4) * 4;
				continue;
			}
			double d = std::fmod(a.step - a.beat * 4, 16);
			if(d < -8) d += 16;
			if(d >= 8) d -= 16;
			off.push_back(d);
		}
		p.n = off.size();
		if(off.empty())
			return p;
		std::sort(off.begin(), off.end());
		p.steps = off[off.size() / 2];
		p.spread = off[off.size() * 9 / 10] - off[off.size() / 10];
		return p;
	}

	void bothTest(Editor& _md, Editor& _mm)
	{
		std::puts("both machines in one session: where each plays, in steps from the session's bar");
		const auto both = [&](const char* _op) { _md.op(_op); _mm.op(_op); };
		int round = 0;
		// LINK on anew before each, or left on; how long after it; who presses PLAY
		struct Case { bool anew; int gap; bool mm; };
		for(const auto c : {Case{true, 8000, true}, {false, 1500, true}, {true, 8000, false}, {false, 700, true}, {true, 3000, true}, {false, 1100, false},
			{true, 8000, true}, {false, 1900, true}, {true, 500, false}, {false, 1300, true}, {true, 8000, true}, {false, 900, false}})
		{
			++round;
			if(c.anew)
			{
				both(R"({"op":"link","on":false})");
				pump(2500);
				until([&] { return _mm.quiet(); }, 20000);
				_md.op(R"({"op":"link","on":true,"bpm":132.5})");
				pump(600);
				_mm.op(R"({"op":"link","on":true,"bpm":120})");
			}
			pump(c.gap);
			_md.take();
			_mm.take();
			(c.mm ? _mm : _md).op(R"({"op":"play"})");
			const bool on = until([&] { return _md.playing && _mm.playing; }, 15000) >= 0;
			pump(3000);
			const auto a = placeOf(_md.take()), b = placeOf(_mm.take());
			(c.mm ? _md : _mm).op(R"({"op":"stop"})");
			const bool off = until([&] { return !_md.playing && !_mm.playing; }, 4000) >= 0;
			char line[400];
			std::snprintf(line, sizeof line, "%2d: PLAY on the %s %d ms after %s: MD %+.2f (%zu, spread %.2f), first sound at beat %.2f; MM %+.2f (%zu, spread %.2f), first sound at beat %.2f",
				round, c.mm ? "MM" : "MD", c.gap, c.anew ? "LINK on" : "STOP", a.steps, a.n, a.spread, a.sound, b.steps, b.n, b.spread, b.sound);
			check(on && off && a.n > 8 && b.n > 8 && std::abs(a.steps) < 1.5 && std::abs(b.steps) < 1.5 && std::abs(a.steps - b.steps) < 0.5, line);
		}
		both(R"({"op":"link","on":false})");
		pump(2500);
	}

	bool othersOnTheNetwork()
	{
		mdJucePlugin::LinkClock probe;
		probe.setStartStopSync(false);
		probe.enable(true, 120);
		for(int i = 0; i < 15 && !probe.peers(); ++i)
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
		return probe.peers() > 0;
	}
}

int main(const int _argc, char** _argv)
{
	const bool native = _argc > 1 && std::string(_argv[1]) == "native";
	const auto* rom = std::getenv("GEARMULATOR_MM_FIRMWARE_BIN");
	if(!native && (!rom || !*rom))
	{
		std::puts("mdLinkFirmwareTest: SKIP (GEARMULATOR_MM_FIRMWARE_BIN not set)");
		return 77;
	}
	if(othersOnTheNetwork())
	{
		std::puts("mdLinkFirmwareTest: SKIP (another Link app on this network: close it)");
		return 77;
	}
	const auto root = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("mdLinkFirmware-" + juce::Uuid().toDashedString());
	root.createDirectory();
#if JUCE_WINDOWS
	_putenv_s("GEARMULATOR_DATA_ROOT", root.getFullPathName().toRawUTF8());
#else
	setenv("GEARMULATOR_DATA_ROOT", root.getFullPathName().toRawUTF8(), 1);
#endif
	if(!native)
		synthLib::RomLoader::addSearchPath(juce::File(rom).getParentDirectory().getFullPathName().toStdString());
	{
		juce::ScopedJuceInitialiser_GUI juce;
		mdJucePlugin::LinkClock beats;
		auto mono = std::make_unique<Editor>(md::MachineModel::Monomachine, root, &beats);
		auto& e = *mono;
		const bool ready = until([&] { return e.now().lifecycleName() == "ready" && e.quiet(); }, 240000) >= 0;
		check(ready && e.rom != native, native ? "our own engine is ready" : "the ROM's machine is ready");
		if(ready && e.rom != native)
		{
			pump(3000);
			// at once, while the global goes out, while SYSEX RECV is still open, after it
			for(const int gap : {0, 400, 800, 1200, 1600, 2000, 3000, 5000})
			{
				e.op(R"({"op":"link","on":true,"bpm":120})");
				check(e.linkSays("on"), "LINK on");
				pump(gap);
				e.playNow("PLAY " + std::to_string(gap) + " ms after LINK on");
				e.op(R"({"op":"link","on":false})");
				pump(2500);		// the global is set back
				check(until([&] { return e.quiet(); }, 20000) >= 0 && !e.linkSays("on"), "  LINK off, its own clock again");
			}

			// A new global that is only just stored: the case that was lost
			e.op(R"({"op":"link","on":true,"bpm":120})");
			if(until([&] { return e.says("\"globalApplied\":false") && e.says("\"recv\":\"parked\""); }, 6000) >= 0)
				e.playNow("PLAY while the global is stored and not in use");
			else
				std::puts("  (no SYSEX RECV on this engine)");
			check(until([&] { return e.quiet(); }, 20000) >= 0, "the global is in use");
			e.playNow("PLAY then");

			// SYSEX RECV open for a dump that is no global: the start does not wait for it, one that is lost comes again
			e.op(R"({"op":"songRename","s":20,"name":"LINK TEST"})");
			if(until([&] { return e.says("\"recv\":\"parked\""); }, 6000) >= 0)
			{
				pump(500);
				e.playNow("PLAY while SYSEX RECV is open for a song");
			}
			until([&] { return e.quiet(); }, 20000);

			// the tempo, while it plays
			e.op(R"({"op":"play"})");
			until([&] { return e.playing.load(); }, 15000);
			pump(500);
			e.steps = 0;
			pump(4000);
			const int slow = e.steps;
			e.op(R"({"op":"tempo","bpm":180})");
			pump(1500);
			e.steps = 0;
			pump(4000);
			const int fast = e.steps;
			check(slow > 4 && std::abs(static_cast<double>(fast) / slow - 1.5) < 0.12, "120 to 180 BPM while it plays: "
				+ std::to_string(slow) + ", then " + std::to_string(fast) + " steps in 4 s");
			e.op(R"({"op":"link","on":false})");
			pump(2500);
			check(until([&] { return e.quiet() && !e.playing; }, 20000) >= 0, "LINK off: it stops");
			e.playNow("PLAY on its own clock");

			const auto* mdRom = std::getenv("GEARMULATOR_MD_FIRMWARE_BIN");
			if(native || (mdRom && *mdRom))
			{
				if(!native)
					synthLib::RomLoader::addSearchPath(juce::File(mdRom).getParentDirectory().getFullPathName().toStdString());
				beats.setStartStopSync(false);
				Editor d(md::MachineModel::Machinedrum, root, &beats);
				const bool there = until([&] { return d.now().lifecycleName() == "ready"; }, 240000) >= 0 && d.rom != native;
				check(there, "the Machinedrum beside it is ready");
				if(there)
				{
					pump(3000);
					beats.enable(true, 132.5);
					bothTest(d, e);
				}
			}
			else
				std::puts("  (no Machinedrum ROM in the environment: the two together are not tested)");
		}
	}
	root.deleteRecursively();
	std::printf("mdLinkFirmwareTest: %s (%d failure(s))\n", g_failures ? "FAIL" : "PASS", g_failures);
	return g_failures ? 1 : 0;
}
