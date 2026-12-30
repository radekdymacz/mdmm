// A kit nobody edited is never called edited, and picking a pattern asks nothing about it: the plug-in's processor (its
// parameter layer, the desk session, the machine) on a saved state, no editor window. A real edit still asks.
//   GEARMULATOR_MM_FIRMWARE_BIN=<ROM> mdKitCleanFirmwareTest mm [state]
//   GEARMULATOR_MD_FIRMWARE_BIN=<ROM> mdKitCleanFirmwareTest md [state]
// state: a standalone's .settings file (its filterState), or the bytes of a plug-in state; without it factory memory.
// KITCLEAN_PICKS=0,21,...: the patterns to pick (default a few of banks A-D). Exits 77 without the ROM
// (KITCLEAN_NATIVE=1: our own engine, which needs none). For each kit
// called edited it prints the fields that differ from the stored slot.

#include "mdDeskHost.h"
#include "mdDeskSession.h"
#include "mdKitTrace.h"
#include "mdPluginProcessor.h"

#include "mdLib/mddeskdevice.h"

#include "elektronData/json.h"

#include "juce_audio_utils/juce_audio_utils.h"
#include "synthLib/romLoader.h"

#include <atomic>
#if JUCE_MAC
#include <CoreFoundation/CoreFoundation.h>
#endif
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#if !JUCE_MAC
namespace juce::detail
{
	// JUCE's own step of the message loop, as in mdSessionNoRomTest
	bool dispatchNextMessageOnSystemQueue(bool _returnIfNoPendingMessages);
}
#endif

namespace
{
	using Value = elektronData::json::Value;

	int g_failures = 0;

	void check(const bool _ok, const std::string& _what)
	{
		std::printf("  %s %s\n", _ok ? "ok  " : "FAIL", _what.c_str());
		std::fflush(stdout);
		g_failures += _ok ? 0 : 1;
	}

	int intAt(const Value& _v, const char* _a, const char* _b)
	{
		const auto* a = _v.find(_a);
		const auto* b = a ? a->find(_b) : nullptr;
		return b && b->isNumber() ? static_cast<int>(b->asNumber()) : -1;
	}

	std::string textAt(const Value& _v, const char* _key)
	{
		const auto* t = _v.find(_key);
		return t && t->isString() ? t->asString() : std::string();
	}

	juce::MemoryBlock stateOf(const juce::File& _file)
	{
		juce::MemoryBlock state;
		if(_file.hasFileExtension("settings"))
		{
			if(const auto xml = juce::parseXML(_file))
				for(const auto* e : xml->getChildIterator())
					if(e->getStringAttribute("name") == "filterState")
						state.fromBase64Encoding(e->getStringAttribute("val"));
		}
		else
			_file.loadFileAsData(state);
		return state;
	}

	struct Rig
	{
		std::unique_ptr<mdJucePlugin::AudioPluginAudioProcessor> processor;
		std::optional<Value> machine, working;
		std::map<int, Value> kits;
		std::vector<Value> asks;
		int id = 0;

		void onMessage(const Value& _m)
		{
			const auto type = textAt(_m, "type");
			if(type == "ask")
				asks.push_back(_m);
			else if(type == "machine")
				machine = *_m.find("doc");
			else if(type == "reset")
			{
				machine.reset();
				working.reset();
				kits.clear();
			}
			else if(type == "doc" && _m.find("doc"))
			{
				const auto kind = textAt(_m, "kind");
				if(kind == "workingKit")
					working = *_m.find("doc");
				else if(kind == "kit" && _m.find("slot") && _m.find("slot")->isNumber())
					kits[static_cast<int>(_m.find("slot")->asNumber())] = *_m.find("doc");
			}
		}

		// Never kept: a reboot replaces the session.
		void send(Value _command)
		{
			_command.set("id", ++id);
			processor->getDeskHost()->session()->onPageMessage(_command);
		}

		void send(const char* _op, const std::map<std::string, int>& _args = {})
		{
			Value m = Value::object();
			m.set("op", _op);
			for(const auto& [k, v] : _args)
				m.set(k.c_str(), v);
			send(std::move(m));
		}

		static void turn()
		{
#if JUCE_MAC
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, false);
#else
			if(!juce::detail::dispatchNextMessageOnSystemQueue(true))
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
#endif
		}

		static void run(const int _ms)
		{
			const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(_ms);
			while(std::chrono::steady_clock::now() < until)
				turn();
		}

		static bool until(const std::function<bool()>& _done, const int _ms)
		{
			const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(_ms);
			while(!_done())
			{
				if(std::chrono::steady_clock::now() > end)
					return false;
				turn();
			}
			return true;
		}

		int pattern() const { return machine ? intAt(*machine, "pattern", "current") : -1; }
		int kit() const { return machine ? intAt(*machine, "kit", "current") : -1; }
		std::string kitState() const { return machine && machine->find("kit") ? textAt(*machine->find("kit"), "working") : std::string(); }

		void checkClean(const std::string& _when)
		{
			const auto state = kitState();
			check(state == "clean", _when + ": pattern " + std::to_string(pattern()) + ", kit " + std::to_string(kit() + 1) + " is " + state);
			const auto slot = kits.find(kit());
			if(state != "edited" || !working || slot == kits.end())
				return;
			std::vector<std::string> out;
			mdJucePlugin::KitTrace::differences(*working, slot->second, "kit", out, 24);
			for(const auto& d : out)
				std::printf("         %s\n", d.c_str());
		}

		// A pick as the page's; what it asks is answered with yes. How many questions came.
		size_t pick(const int _pattern)
		{
			asks.clear();
			send("select", {{"p", _pattern}});
			const auto n = asks.size();
			if(n)
			{
				std::printf("         asked: %s\n", textAt(asks.back(), "message").c_str());
				auto c = *asks.back().find("command");
				c.put("force", true);
				processor->getDeskHost()->session()->onPageMessage(c);
			}
			if(!until([&] { return pattern() == _pattern; }, 8000))
				check(false, "pattern " + std::to_string(_pattern) + " did not come");
			run(1500);
			return n;
		}
	};
}

int main(const int _argc, char** _argv)
{
	const bool mm = _argc < 2 || std::string(_argv[1]) != "md";
	const auto* rom = std::getenv(mm ? "GEARMULATOR_MM_FIRMWARE_BIN" : "GEARMULATOR_MD_FIRMWARE_BIN");
	const bool native = std::getenv("KITCLEAN_NATIVE");
	if(!native && (!rom || !*rom))
	{
		std::puts("mdKitCleanFirmwareTest: SKIP (no firmware in the environment)");
		return 77;
	}
	juce::ScopedJuceInitialiser_GUI juce;
	if(!native)
		synthLib::RomLoader::addSearchPath(juce::File(rom).getParentDirectory().getFullPathName().toStdString());
	mdJucePlugin::AudioPluginAudioProcessor::EphemeralConfig config;
	const auto home = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile(mm ? "mdKitCleanFirmwareTest-mm" : "mdKitCleanFirmwareTest-md");
	home.createDirectory();
	config.deviceHomePath = home.getFullPathName().toStdString() + "/";

	Rig r;
	r.processor = std::make_unique<mdJucePlugin::AudioPluginAudioProcessor>(mm ? md::MachineModel::Monomachine : md::MachineModel::Machinedrum, config);
	juce::AudioProcessor& ap = *r.processor;
	if(_argc > 2)
	{
		const auto state = stateOf(juce::File::getCurrentWorkingDirectory().getChildFile(juce::String::fromUTF8(_argv[2])));
		if(!state.getSize())
		{
			std::puts("mdKitCleanFirmwareTest: FAIL (no state in the file)");
			return 1;
		}
		ap.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
	}
	ap.prepareToPlay(48000.0, 256);
	std::atomic<bool> run{true};
	std::thread audio([&]
	{
		juce::AudioBuffer<float> buffer(ap.getTotalNumOutputChannels(), 256);
		juce::MidiBuffer midi;
		auto next = std::chrono::steady_clock::now();
		while(run)
		{
			midi.clear();
			buffer.clear();
			ap.processBlock(buffer, midi);
			next = std::max(next + std::chrono::microseconds(5333), std::chrono::steady_clock::now());
			std::this_thread::sleep_until(next);
		}
	});

	auto* session = r.processor->getDeskHost()->session();
	check(session != nullptr, "a desk session");
	if(session)
	{
		session->setLog([](const std::string& _line) { std::printf("       log: %s\n", _line.c_str()); });
		session->attach([&](const Value& _m) { r.onMessage(_m); });
		r.send("ready");
		const auto settled = [&]
		{
			if(!r.machine || textAt(*r.machine, "lifecycle") != "ready" || r.kitState().empty() || r.kitState() == "unknown")
				return false;
			const auto* desk = r.machine->find("desk");
			const auto* loading = desk ? desk->find("loading") : nullptr;
			return !loading || !loading->isNumber() || loading->asNumber() == 0;
		};
		check(r.until(settled, 240000), "the machine is ready and read");	// a cold start on a loaded runner: over 60 s (run 52594869652)
		r.run(3000);
		r.checkClean("after the start");

		std::vector<int> picks{0, 21, 2, 16, 40, 5};
		if(const auto* list = std::getenv("KITCLEAN_PICKS"))
		{
			picks.clear();
			std::stringstream in(list);
			for(std::string p; std::getline(in, p, ',');)
				picks.push_back(std::atoi(p.c_str()));
		}
		for(const auto p : picks)
		{
			const auto asked = r.pick(p);
			check(!asked, "picking pattern " + std::to_string(p) + " asks nothing");
			r.checkClean("picked");
			r.send("play");
			r.run(5000);
			r.checkClean("while it plays");
			r.send("stop");
			r.run(1000);
			r.checkClean("stopped again");
		}

		// an edit soon after a pick stays an edit: the plug-in's own read of the stored kit (its status poll, up to 5 s after
		// the pick) came after the edit, and the desk took the stored values for the kit that plays: "clean", the edit lost
		if(picks.size() > 1)
		{
			const auto value = [&](const Value& _kit, const bool _level) -> int
			{
				const auto at = [](const Value* _v, const size_t _i) { return _v && _v->isArray() && _v->asArray().size() > _i ? &_v->asArray()[_i] : nullptr; };
				const auto* track = at(_kit.find("tracks"), 0);
				if(!track)
					return -1;
				const auto* v = _level ? (mm ? at(_kit.find("levels"), 0) : track->find("level")) : mm ? at(at(track->find("pages"), 0), 0) : at(track->find("synth"), 0);
				return v && v->isNumber() ? static_cast<int>(v->asNumber()) : -1;
			};
			int round = 0;
			for(const bool level : {true, false})
				for(const int wait : {1500, 2500, 4000})
				{
					r.pick(picks[0]);
					r.run(4500);	// the poll after this pick is over
					r.pick(picks[1]);
					r.pick(picks[0]);	// 1.5 s are in the pick
					r.run(wait - 1500);
					const auto what = std::string(level ? "the level" : "a parameter") + " changed " + std::to_string(wait) + " ms after a pick";
					const int kit = r.kit(), was = r.working ? value(*r.working, level) : -1, now = was == 33 + round ? 90 : 33 + round;
					++round;
					const auto set = [&](const int _v)
					{
						std::map<std::string, int> args{{"k", kit}, {"t", 0}, {"v", _v}};
						if(!level)
							args["i"] = 0;
						if(!level && mm)
							args["page"] = 0;
						r.send(level ? "level" : "param", args);
					};
					check(was >= 0, what + ": it was " + std::to_string(was));
					set(now);
					r.run(6500);
					check(r.kitState() == "edited" && r.working && value(*r.working, level) == now,
						what + ": " + r.kitState() + ", " + std::to_string(r.working ? value(*r.working, level) : -1) + ", sent " + std::to_string(now));
					// back to the stored value (what the plug-in's parameter may still hold): it reaches the machine
					set(was);
					r.run(1500);
					r.send("saveKit");
					r.run(1500);
					r.kits.erase(kit);
					Value load = Value::object();
					load.set("op", "load");
					load.set("kind", "kit");
					load.set("slot", kit);
					load.set("force", true);
					r.send(std::move(load));
					r.until([&] { return r.kits.count(kit) != 0; }, 10000);
					check(r.kits.count(kit) && value(r.kits[kit], level) == was, what + ", then back: the machine has " + std::to_string(r.kits.count(kit) ? value(r.kits[kit], level) : -1));
				}
		}

		// a real edit: called edited, and the pick asks
		if(r.working && picks.size() > 1)
		{
			const int here = r.pattern(), kit = r.kit();
			r.send("play");
			r.run(300);
			r.send("stop");
			Value m = Value::object();
			m.set("op", "kitName");
			m.set("k", kit);
			m.set("name", "EDITED");
			r.send(std::move(m));
			check(r.until([&] { return r.kitState() == "edited"; }, 5000), "a renamed kit is edited");
			int other = -1;
			for(const auto p : picks)
				if(p != here)
					other = p;
			r.asks.clear();
			r.send("select", {{"p", other}});
			check(!r.asks.empty() && textAt(r.asks.back(), "ask") == "discardKit", "and a pick of a pattern with another kit asks");
		}
		// another machine on track 1 and a pick at once: the change goes with the kit it was made in, the next kit is clean
		if(picks.size() > 1)
			for(int round = 0; round < 3; ++round)
			{
				const int to = picks[round % 2 ? 0 : 1];
				const auto* tracks = r.working ? r.working->find("tracks") : nullptr;
				if(!tracks || !tracks->isArray())
					break;
				Value m = Value::object();
				m.set("op", "machine");
				m.set("k", r.kit());
				m.set("t", 0);
				m.set("model", mm ? 4 + round : 1 + round);
				r.send(std::move(m));
				r.run(round * 15);
				r.pick(to);
				r.checkClean("a machine changed, then picked at once");
			}
		session->detach();
		session->setLog({});
	}
	run = false;
	audio.join();
	ap.releaseResources();
	r.processor.reset();
	std::printf("mdKitCleanFirmwareTest: %s (%d failures)\n", g_failures ? "FAIL" : "PASS", g_failures);
	return g_failures ? 1 : 0;
}
