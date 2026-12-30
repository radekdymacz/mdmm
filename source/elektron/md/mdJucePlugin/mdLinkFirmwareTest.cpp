// Ableton Link and the ROM's Monomachine: PLAY at any time after LINK on starts it. The firmware stores a changed GLOBAL at once
// and runs on it only when it is made active again, which the editor does once it has left SYSEX RECV; a Start before that
// is lost. The whole standalone editor, blocks in real time, no sound card, about two minutes:
//   GEARMULATOR_MM_FIRMWARE_BIN=<ROM> mdLinkFirmwareTest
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
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <thread>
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

		std::unique_ptr<mdJucePlugin::AudioPluginAudioProcessor> processor;
		mdJucePlugin::DeskSession* session = nullptr;
		Value link;
		std::atomic<bool> run{true}, playing{false}, rom{false};
		std::atomic<int> steps{0};
		std::thread audio;

		explicit Editor(const juce::File& _home)
		{
			mdJucePlugin::AudioPluginAudioProcessor::EphemeralConfig config;
			config.deviceHomePath = _home.getFullPathName().toStdString() + "/";
			config.standaloneState = true;
			processor = std::make_unique<mdJucePlugin::AudioPluginAudioProcessor>(md::MachineModel::Monomachine, config);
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
					if(auto* const n = dynamic_cast<mdJucePlugin::NativeDevice*>(_d))
						read(n->mmTelemetry());
					else if(auto* const d = dynamic_cast<md::DeskDevice*>(_d))
					{
						rom = true;
						read(d->getMmTelemetry());
					}
				});
				if(on && step != last)
					++steps;
				last = on ? step : -1;
				playing = on;
				next += period;
				if(const auto now = Clock::now(); now - next > std::chrono::milliseconds(100))
					next = now;		// late: not made up with a burst
				std::this_thread::sleep_until(next);
			}
		}

		// A reboot replaces the session: the page is attached to the new one
		mdJucePlugin::DeskSession& now()
		{
			auto* const s = processor->getDeskHost()->session();
			if(s != session)
			{
				session = s;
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
		Editor e(root);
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
		}
	}
	root.deleteRecursively();
	std::printf("mdLinkFirmwareTest: %s (%d failure(s))\n", g_failures ? "FAIL" : "PASS", g_failures);
	return g_failures ? 1 : 0;
}
