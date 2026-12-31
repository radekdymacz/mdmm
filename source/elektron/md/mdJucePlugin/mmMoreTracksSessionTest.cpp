// The Monomachine app on our own engine in a fresh data folder, no ROM: a note on track 12 is heard, saved with the app and
// there again, and heard, when it opens the next time. "load": the time the audio takes with tracks 1-6 alone and with
// their sounds and steps copied to 7-16.

#include "mdPluginProcessor.h"
#include "mdDeskHost.h"
#include "mdDeskSession.h"

#include "elektronData/json.h"

#include "juce_audio_utils/juce_audio_utils.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <map>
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

	constexpr int g_t12 = 17;	// track 12's number in a command (elektronData/mmLayers.h): T7 is 12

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
	bool until(const std::function<bool()>& _done, const int _ms = 10000)
	{
		for(int i = 0; i < _ms / 20 && !_done(); ++i)
			pump(20);
		return _done();
	}

	struct App
	{
		static constexpr int g_block = 128;
		static constexpr double g_rate = 44100;

		std::unique_ptr<mdJucePlugin::AudioPluginAudioProcessor> processor;
		mdJucePlugin::DeskSession* session = nullptr;
		std::map<std::pair<std::string, int>, Value> docs;	// the page's documents by kind and slot
		Value machine, result;
		std::atomic<bool> run{true};
		std::atomic<float> peak{0};
		std::atomic<double> busy{0}, worst{0};	// seconds in processBlock
		std::atomic<int> blocks{0};
		std::thread audio;

		App(const juce::File& _root, const juce::MemoryBlock* _saved)
		{
			mdJucePlugin::AudioPluginAudioProcessor::EphemeralConfig config;
			for(const auto* n : {"home", "memory"})
				_root.getChildFile(n).createDirectory();
			config.deviceHomePath = _root.getChildFile("home").getFullPathName().toStdString() + "/";
			config.machineMemoryFolder = _root.getChildFile("memory").getFullPathName().toStdString() + "/";
			config.standaloneState = true;
			processor = std::make_unique<mdJucePlugin::AudioPluginAudioProcessor>(md::MachineModel::Monomachine, config);
			if(_saved)
				host().setStateInformation(_saved->getData(), static_cast<int>(_saved->getSize()));
			host().prepareToPlay(g_rate, g_block);
			session = processor->getDeskHost()->session();
			session->attach([this](const Value& _m) { take(_m); });
			op(R"({"op":"ready"})");
			audio = std::thread([this] { play(); });
		}
		~App()
		{
			run = false;
			audio.join();
			session->detach();
			host().releaseResources();
		}
		juce::AudioProcessor& host() { return *processor; }

		void take(const Value& _m)
		{
			const auto* t = _m.find("type");
			if(!t || !t->isString())
				return;
			if(t->asString() == "doc" && _m.find("doc")->isObject())
				docs[{_m.find("kind")->asString(), static_cast<int>(_m.find("slot")->asNumber())}] = *_m.find("doc");
			else if(t->asString() == "machine")
				machine = *_m.find("doc");
			else if(t->asString() == "result")
				result = _m;
		}
		void play()
		{
			juce::AudioBuffer<float> buf(host().getTotalNumOutputChannels(), g_block);
			juce::MidiBuffer midi;
			const auto period = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(g_block / g_rate));
			auto next = Clock::now();
			while(run)
			{
				midi.clear();
				buf.clear();
				const auto at = Clock::now();
				host().processBlock(buf, midi);
				const auto took = std::chrono::duration<double>(Clock::now() - at).count();
				busy = busy + took;
				worst = std::max(worst.load(), took);
				++blocks;
				peak = std::max(peak.load(), buf.getMagnitude(0, 0, g_block));
				next = std::max(next + period, Clock::now() - std::chrono::milliseconds(50));
				std::this_thread::sleep_until(next);
			}
		}
		void op(const std::string& _json) { session->onPageMessage(*elektronData::json::parse(_json)); }
		bool done(const std::string& _json)
		{
			result = {};
			op(_json);
			const bool ok = until([&] { return result.isObject(); }) && result.find("ok")->asBool();
			if(!ok)
				std::printf("     %s\n     %s\n", _json.substr(0, 200).c_str(), elektronData::json::write(result).substr(0, 600).c_str());
			return ok;
		}
		bool ready() const
		{
			const auto* l = machine.isObject() ? machine.find("lifecycle") : nullptr;
			return l && l->isString() && l->asString() == "ready";
		}
		// the slot that plays: "pattern", "kit"
		int number(const char* _key) const
		{
			const auto* o = machine.isObject() ? machine.find(_key) : nullptr;
			const auto* v = o && o->isObject() ? o->find("current") : nullptr;
			return v && v->isNumber() ? static_cast<int>(v->asNumber()) : -1;
		}
		const Value* doc(const char* _kind, const int _slot) const
		{
			const auto it = docs.find({_kind, _slot});
			return it == docs.end() ? nullptr : &it->second;
		}
		// the loudest sample of a while of playing with only these tracks on
		float heard(const std::vector<int>& _tracks)
		{
			for(int t = 0; t < 22; ++t)
				if(t < 6 || t > 11)
					done("{\"op\":\"mute\",\"id\":7,\"t\":" + std::to_string(t) + ",\"on\":" + (std::count(_tracks.begin(), _tracks.end(), t) ? "false" : "true") + "}");
			pump(500);
			done(R"({"op":"play","id":8})");
			pump(1500);
			peak = 0;
			pump(3000);
			const float p = peak;
			done(R"({"op":"stop","id":9})");
			pump(1500);
			return p;
		}
		double load(const int _ms)
		{
			busy = worst = 0;
			blocks = 0;
			pump(_ms);
			return busy / (blocks * g_block / g_rate);
		}
	};

	std::string slot(const char* _name, const int _v) { return std::string(",\"") + _name + "\":" + std::to_string(_v); }
}

int main(const int _argc, char** _argv)
{
	const bool load = _argc > 1 && std::string(_argv[1]) == "load";
	const auto root = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("mmMoreTracks-" + juce::Uuid().toDashedString());
	root.createDirectory();
#if JUCE_WINDOWS
	_putenv_s("GEARMULATOR_DATA_ROOT", root.getFullPathName().toRawUTF8());
#else
	setenv("GEARMULATOR_DATA_ROOT", root.getFullPathName().toRawUTF8(), 1);
#endif
	{
		juce::ScopedJuceInitialiser_GUI juce;
		juce::MemoryBlock saved;
		int p = -1, k = -1;
		std::string pattern, kit, working;
		{
			App a(root, nullptr);
			check(until([&] { return a.ready() && a.number("pattern") >= 0 && a.number("kit") >= 0
				&& a.doc("pattern", a.number("pattern")) && a.doc("kit", a.number("kit")); }, 30000), "a fresh start on our own engine");
			p = a.number("pattern");
			k = a.number("kit");
			if(load)
			{
				const auto layered = [](Value _d)
				{
					auto& all = _d.asObject();
					all.erase(std::remove_if(all.begin(), all.end(), [](const auto& _m) { return _m.first == "more"; }), all.end());
					auto l = _d;
					if(l.find("locks"))
					{
						auto locks = Value::array();
						for(const auto& x : l.find("locks")->asArray())
							if(x.find("page")->asNumber() != 7)	// a MIDI track's
								locks.push(x);
						l.set("locks", locks);
						l.set("midiNotes", Value::array());
					}
					auto more = Value::array();
					more.push(l);
					more.push(l);
					_d.set("more", more);
					return _d;
				};
				check(a.done(R"({"op":"play","id":1})"), "PLAY");
				pump(2000);
				const auto six = a.load(8000);
				const double sixWorst = a.worst;
				for(const auto& [kind, at] : {std::pair<const char*, int>{"kit", k}, {"pattern", p}})
					check(a.done("{\"op\":\"set\",\"id\":2,\"force\":true,\"kind\":\"" + std::string(kind) + "\",\"doc\":" + elektronData::json::write(layered(*a.doc(kind, at))) + "}"),
						std::string("tracks 1-6 copied to 7-16: the ") + kind);
				pump(3000);
				const auto all = a.load(8000);
				check(a.doc("pattern", p)->find("more") && a.doc("kit", k)->find("more"), "the machine holds the copies");
				std::printf("     of one core, 44.1 kHz, blocks of 128: 6 tracks %.1f %% (longest block %.2f ms), 16 tracks %.1f %% (%.2f ms); a block lasts 2.90 ms\n",
					six * 100, sixWorst * 1000, all * 100, a.worst * 1000);
			}
			else
			{
				check(a.heard({g_t12}) < 0.001f, "track 12 alone, still empty: silence");
				check(a.done("{\"op\":\"machine\",\"id\":3,\"t\":17,\"model\":1" + slot("k", k) + "}"), "a machine on track 12");
				for(const int s : {0, 4, 8, 12})
					check(a.done("{\"op\":\"step\",\"id\":4,\"t\":17,\"s\":" + std::to_string(s) + ",\"v\":{\"n\":[60],\"a\":1,\"f\":1,\"l\":1}" + slot("p", p) + "}"), "a note on track 12, step " + std::to_string(s + 1));
				pump(1500);
				const auto loud = a.heard({g_t12});
				check(loud > 0.01f, "track 12 alone is heard: " + std::to_string(loud));
				check(a.done("{\"op\":\"saveKit\",\"id\":5" + slot("k", k) + "}"), "SAVE KIT");
				pump(2000);
				pattern = elektronData::json::write(*a.doc("pattern", p));
				kit = elektronData::json::write(*a.doc("kit", k));
				check(a.doc("pattern", p)->find("more") != nullptr, "the pattern has track 12");
				check(a.done("{\"op\":\"param\",\"id\":6,\"t\":0,\"page\":0,\"i\":0,\"v\":77" + slot("k", k) + "}"), "a value changed after it, not saved in the kit");
				pump(1500);
				working = elektronData::json::write(*a.doc("workingKit", 0));
				check(working != kit, "the kit that plays has it");
				a.host().getStateInformation(saved);	// what the app writes when it closes
			}
		}
		if(!load)
		{
			App b(root, &saved);
			check(until([&] { return b.ready() && b.number("pattern") == p && b.doc("pattern", p) && b.doc("kit", k); }, 30000), "opened again: the same pattern");
			check(elektronData::json::write(*b.doc("pattern", p)) == pattern, "with the same content, track 12 too");
			check(elektronData::json::write(*b.doc("kit", k)) == kit, "and the same kit");
			check(until([&] { const auto* w = b.doc("workingKit", 0); return w && elektronData::json::write(*w) == working; }, 5000), "the page shows the kit that plays, with the value that was not saved");
			const auto loud = b.heard({g_t12});
			check(loud > 0.01f, "track 12 alone is heard again: " + std::to_string(loud));
			check(b.heard({}) < 0.001f, "all muted: silence");
		}
	}
	root.deleteRecursively();
	std::printf(g_failures ? "%d failed\n" : "all ok\n", g_failures);
	return g_failures ? 1 : 0;
}
