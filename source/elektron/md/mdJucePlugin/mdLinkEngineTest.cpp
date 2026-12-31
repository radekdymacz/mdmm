// Ableton Link through the whole of both standalone editors, without a ROM: a Machinedrum and a Monomachine on our own
// engine, each with its page's commands and its audio in real time, in one Link session on this computer. LINK on, tempo
// and PLAY on one, STOP on the other; the steps both play are timed. Uses a temporary data folder. 77 (skipped) where the
// two do not find each other.
// "firmware": the same with the real firmware in both (GEARMULATOR_MD_FIRMWARE_BIN, GEARMULATOR_MM_FIRMWARE_BIN), and
// every GLOBAL is after LINK off as it was before LINK on.

#include "mdPluginProcessor.h"
#include "mdDeskHost.h"
#include "mdDeskSession.h"
#include "mdNativeDevice.h"

#include "elektronData/json.h"
#include "mdLib/mddeskdevice.h"
#include "synthLib/romLoader.h"
#include "synthLib/plugin.h"

#include "juce_audio_utils/juce_audio_utils.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <tuple>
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
	bool until(const std::function<bool()>& _done, const int _ms = 10000)
	{
		for(int i = 0; i < _ms / 20 && !_done(); ++i)
			pump(20);
		return _done();
	}

	struct Step
	{
		double first;	// when (ms), by the wall clock
		int second;		// which
		double played;	// when (ms), by the audio played: a busy computer plays late and catches up
	};

	// The mean length of a step: the line through all of them. A counter is seen some 10 ms early or late; the first and the
	// last step alone put that on the whole length (GitHub run 52823970479: 0.4 ms).
	double stepLength(const std::vector<Step>& _s, double Step::* _time)
	{
		double x = 0, y = 0, xy = 0, xx = 0;
		const auto n = static_cast<double>(_s.size());
		if(n < 2)
			return 0;
		for(size_t i = 0; i < _s.size(); ++i)
		{
			x += static_cast<double>(i) / n;
			y += _s[i].*_time / n;
		}
		for(size_t i = 0; i < _s.size(); ++i)
		{
			const auto dx = static_cast<double>(i) - x;
			xy += dx * (_s[i].*_time - y);
			xx += dx * dx;
		}
		return xy / xx;
	}

	struct Editor
	{
		static constexpr int g_block = 128;
		static constexpr double g_rate = 48000;
		static constexpr double g_dropOut = 50;	// ms

		std::string name;
		std::unique_ptr<mdJucePlugin::AudioPluginAudioProcessor> processor;
		mdJucePlugin::DeskSession* session = nullptr;
		std::vector<Value> published;
		std::atomic<bool> run{true};
		std::atomic<bool> playing{false};
		std::atomic<float> peak{0};
		std::atomic<bool> firmware{false};
		std::atomic<double> heardAt{0};	// ms; the first sound since it was set to 0
		// How late the audio blocks began (ms), since they were set to 0. A sound card's come on time; here a computer that
		// is too slow for two emulations plays late, and so do the machines, whatever tempo they were told.
		std::atomic<double> worstLate{0};
		std::atomic<int> lateBlocks{0};
		std::mutex lock;
		std::vector<Step> steps;
		std::thread audio;

		Editor(const md::MachineModel _model, const juce::File& _root, std::string _name) : name(std::move(_name))
		{
			mdJucePlugin::AudioPluginAudioProcessor::EphemeralConfig config;
			const auto home = _root.getChildFile(juce::String(name));
			home.createDirectory();
			config.deviceHomePath = home.getFullPathName().toStdString() + "/";
			config.standaloneState = true;
			processor = std::make_unique<mdJucePlugin::AudioPluginAudioProcessor>(_model, config);
			host().prepareToPlay(g_rate, g_block);
			session = processor->getDeskHost()->session();
			session->attach([this](const Value& _m) { published.push_back(_m); });
			op(R"({"op":"ready"})");
			audio = std::thread([this, mm = _model == md::MachineModel::Monomachine] { play(mm); });
		}
		~Editor()
		{
			run = false;
			audio.join();
			session->detach();
			host().releaseResources();
		}

		juce::AudioProcessor& host() { return *processor; }

		void play(const bool _mm)
		{
			juce::AudioBuffer<float> buf(host().getTotalNumOutputChannels(), g_block);
			juce::MidiBuffer midi;
			const auto period = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(g_block / g_rate));
			auto next = Clock::now();
			int last = -1;
			double played = 0;
			while(run)
			{
				midi.clear();
				buf.clear();
				const auto begins = Clock::now();
				const auto at = std::chrono::duration<double, std::milli>(begins.time_since_epoch()).count();
				const auto late = std::chrono::duration<double, std::milli>(begins - next).count();
				worstLate = std::max(worstLate.load(), late);
				lateBlocks += late > 1000 * g_block / g_rate;
				if(late > g_dropOut)
					next = begins;	// a sound card drops out and goes on; it does not play what it missed faster
				host().processBlock(buf, midi);
				peak = std::max(peak.load(), buf.getMagnitude(0, 0, g_block));
				if(!heardAt && buf.getMagnitude(0, 0, g_block) > 0.01f)
					heardAt = at;
				int step = -1;
				bool on = false;
				processor->getPlugin().withDeviceLocked([&](synthLib::Device* _d)
				{
					auto* const d = dynamic_cast<mdJucePlugin::NativeDevice*>(_d);
					if(!d)
					{
						auto* const m = dynamic_cast<md::DeskDevice*>(_d);	// the firmware
						if(!m)
							return;
						if(_mm)
						{
							const auto t = m->getMmTelemetry();
							step = t->step;
							on = t->running == 1;
						}
						else
						{
							const auto t = m->getSequencerTelemetry();
							step = t->step;
							on = t->playing == 1;
						}
						firmware = true;
						return;
					}
					if(_mm)
					{
						const auto t = d->mmTelemetry();
						step = t->step;
						on = t->running == 1;
					}
					else
					{
						const auto t = d->telemetry();
						step = t->step;
						on = t->playing == 1;
					}
				});
				playing = on;
				if(on && step != last)
				{
					const std::lock_guard l(lock);
					steps.push_back({at, step, played});
				}
				last = on ? step : -1;
				next += period;
				played += 1000 * g_block / g_rate;
				std::this_thread::sleep_until(next);
			}
		}

		void op(const std::string& _json) { session->onPageMessage(*elektronData::json::parse(_json)); }
		const Value* last(const char* _type) const
		{
			for(auto it = published.rbegin(); it != published.rend(); ++it)
				if(const auto* t = it->find("type"); t && t->asString() == _type)
					return &*it;
			return nullptr;
		}
		bool link(const char* _key) const { const auto* l = last("link"); return l && l->find(_key)->asBool(); }
		double linkNumber(const char* _key) const { const auto* l = last("link"); return l ? l->find(_key)->asNumber() : -1; }
		bool ready() const
		{
			const auto* m = last("machine");
			const auto* d = m ? m->find("doc") : nullptr;
			const auto* l = d ? d->find("lifecycle") : nullptr;
			return l && l->isString() && l->asString() == "ready";
		}
		std::string answer(const int _id) const
		{
			for(const auto& m : published)
				if(const auto* t = m.find("type"); t && t->asString() == "result")
					if(const auto* id = m.find("id"); id && id->isNumber() && id->asNumber() == _id)
						return m.find("ok")->asBool() ? "ok" : elektronData::json::write(m);
			return "none";
		}
		// every GLOBAL the page was told last, by slot, without its tempo
		std::map<int, std::string> globals() const
		{
			std::map<int, std::string> g;
			for(const auto& m : published)
				if(const auto* k = m.find("kind"); k && k->isString() && k->asString() == "global")
					if(const auto* d = m.find("doc"); d && d->isObject())
						if(const auto* p = m.find("slot"); p && p->isNumber())
						{
							auto doc = *d;
							doc.set("tempo", 0);	// the session's last tempo stays, on purpose
							g[static_cast<int>(p->asNumber())] = elektronData::json::write(doc);
						}
			return g;
		}
		std::vector<Step> takeSteps()
		{
			const std::lock_guard l(lock);
			auto s = std::move(steps);
			steps.clear();
			return s;
		}
	};

	// Live or another Link app on this network: the test would play and stop it, and be played by it
	bool othersOnTheNetwork()
	{
		mdJucePlugin::LinkClock probe;
		probe.setStartStopSync(false);
		probe.enable(true, 120);
		for(int i = 0; i < 15 && !probe.peers(); ++i)
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
		if(!probe.peers())
			return false;
		std::printf("skip: %d other Link app(s) on this network\n", static_cast<int>(probe.peers()));
		return true;
	}

	double median(std::vector<double> _v)
	{
		std::sort(_v.begin(), _v.end());
		return _v.empty() ? 1e9 : _v[_v.size() / 2];
	}
}

int main(const int _argc, char** _argv)
{
	const bool firmware = _argc > 1 && std::string(_argv[1]) == "firmware";
	const char* const roms[] = {std::getenv("GEARMULATOR_MD_FIRMWARE_BIN"), std::getenv("GEARMULATOR_MM_FIRMWARE_BIN")};
	if(firmware && (!roms[0] || !juce::File(roms[0]).existsAsFile() || !roms[1] || !juce::File(roms[1]).existsAsFile()))
	{
		std::puts("skip: the firmware variables are not set");
		return 77;
	}
	if(othersOnTheNetwork())
		return 77;
	const auto root = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("mdLinkEngine-" + juce::Uuid().toDashedString());
	root.createDirectory();
#if JUCE_WINDOWS
	_putenv_s("GEARMULATOR_DATA_ROOT", root.getFullPathName().toRawUTF8());
#else
	setenv("GEARMULATOR_DATA_ROOT", root.getFullPathName().toRawUTF8(), 1);
#endif
	if(firmware)
		for(const auto* rom : roms)
			synthLib::RomLoader::addSearchPath(juce::File(rom).getParentDirectory().getFullPathName().toStdString());
	bool ran = true;
	{
		juce::ScopedJuceInitialiser_GUI juce;
		Editor md(md::MachineModel::Machinedrum, root, "md");
		Editor mm(md::MachineModel::Monomachine, root, "mm");
		check(until([&] { return md.ready() && mm.ready(); }, firmware ? 240000 : 20000) && md.firmware == firmware && mm.firmware == firmware,
			firmware ? "both editors play the real firmware" : "both editors play our own engine");
		if(firmware)	// the active one of each at least
			until([&] { return md.globals().count(0) && mm.globals().count(0); }, 60000);
		const std::map<int, std::string> before[] = {md.globals(), mm.globals()};
		check(until([&] { return md.last("link") && mm.last("link"); }) && !md.link("on") && md.link("available"), "both pages are told LINK is there, and off");

		// on its own clock, as before
		md.op(R"({"op":"play","id":10})");
		check(until([&] { return md.playing.load(); }) && !mm.playing, "LINK off: PLAY is this machine's only");
		md.op(R"({"op":"stop","id":11})");
		until([&] { return !md.playing; });

		bool began = false, plays[2] = {};
		const auto linkOn = Clock::now();
		const auto watch = [&]
		{
			for(auto* e : {&md, &mm})
				if(const bool on = e->playing; on != plays[e == &mm])
				{
					plays[e == &mm] = on;
					began |= on;
					std::printf("     %s %s %d ms after the Machinedrum's LINK on; its page: %s\n", e->name.c_str(), on ? "plays" : "stands",
						static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - linkOn).count()), elektronData::json::write(*e->last("link")).c_str());
				}
		};
		{
			const auto* t = md.last("telemetry");
			std::printf("     at LINK on: the Machinedrum's counter says %s, its page %s\n", md.playing ? "plays" : "stands", t ? elektronData::json::write(*t).substr(0, 200).c_str() : "-");
		}
		md.op(R"({"op":"link","id":20,"on":true,"bpm":126})");
		check(md.answer(20) == "ok" && until([&] { return md.link("on"); }), "LINK on, the Machinedrum: " + md.answer(20));
		pump(600);
		mm.op(R"({"op":"link","id":20,"on":true,"bpm":97})");
		if(!until([&] { return md.linkNumber("peers") == 1 && mm.linkNumber("peers") == 1; }, 8000))
		{
			std::printf("  skip: the two editors do not find each other on this network\n");
			ran = false;
		}
		else
		{
			check(true, "the two editors find each other");
			check(until([&] { return mm.linkNumber("bpm") == 126; }), "the Monomachine takes the session's 126 BPM");
			mm.op(R"({"op":"tempo","id":21,"bpm":132.5})");
			check(until([&] { return md.linkNumber("bpm") == 132.5; }), "a tempo set on the Monomachine is the Machinedrum's");
			// followHost went out, and the globals say so. The Monomachine's firmware takes the changed GLOBAL as a dump and
			// loses a Start that comes within about 2 s after it (measured, 2026-12-30): the test waits longer.
			// Nobody pressed PLAY since LINK on: both stand until then.
			for(int i = 0; i < (firmware ? 400 : 125); ++i)
			{
				pump(20);
				watch();
			}
			check(!began, "nothing plays before PLAY");

			md.takeSteps();
			mm.takeSteps();
			md.heardAt = mm.heardAt = 0;
			md.worstLate = mm.worstLate = 0;
			md.lateBlocks = mm.lateBlocks = 0;
			mm.op(R"({"op":"play","id":22})");
			check(until([&] { return md.playing && mm.playing; }, 5000), "PLAY on the Monomachine starts both");
			for(auto* e : {&md, &mm})	// said when it fails
				if(!e->playing)
					std::printf("     %s: %s, %s, desk %s\n", e->name.c_str(), e->answer(22).c_str(), elektronData::json::write(*e->last("link")).c_str(), e->session->status().c_str());
			md.peak = mm.peak = 0;
			pump(6000);
			check(md.peak > 0.01f && mm.peak > 0.01f, "and both are heard");
			std::printf("     first sound: the Monomachine %.2f ms after the Machinedrum\n", mm.heardAt - md.heardAt);
			const auto a = md.takeSteps(), b = mm.takeSteps();
			// The exact limits hold where the audio came on time. Where it did not (GitHub's runners, with two emulations of
			// about a core each), only the tempo as such can be told: 2 ms a step are 1.8 %.
			const double late = std::max(md.worstLate.load(), mm.worstLate.load());
			const bool onTime = late < 5;
			std::printf("     audio: at most %.1f ms late; late blocks: Machinedrum %d, Monomachine %d of 2250; %s limits\n", late,
				md.lateBlocks.load(), mm.lateBlocks.load(), onTime ? "exact" : "a busy computer's");
			for(const auto& [who, steps, heard] : {std::tuple{"Machinedrum", &a, md.heardAt.load()}, {"Monomachine", &b, mm.heardAt.load()}})
			{	// the step each counter shows, by the time after the Machinedrum's first sound
				std::printf("     %s: sound at %.0f ms; steps", who, heard - md.heardAt);
				for(size_t i = 0; i < std::min<size_t>(steps->size(), 12); ++i)
					std::printf(" %d@%.0f", (*steps)[i].second, (*steps)[i].first - md.heardAt);
				std::printf("\n");
			}
			const double stepMs = 60000 / 132.5 / 4;
			const auto report = [&](const std::vector<Step>& _s, const std::string& _who)
			{
				const double length = stepLength(_s, &Step::first);
				// each step against an even row, by the clock and by the audio played: a jump and a wrong tempo look different
				std::printf("     %s: %.3f ms a step by the audio; steps against an even row", _who.c_str(), stepLength(_s, &Step::played));
				for(size_t i = 0; i < _s.size(); ++i)
					std::printf(" %.0f/%.0f", _s[i].first - _s[0].first - static_cast<double>(i) * stepMs, _s[i].played - _s[0].played - static_cast<double>(i) * stepMs);
				std::printf("\n");
				check(_s.size() > 40 && std::abs(length - stepMs) < (onTime ? 0.3 : 2.0), _who + ": " + std::to_string(_s.size()) + " steps, " + std::to_string(length) + " ms each (" + std::to_string(stepMs) + ")");
			};
			// the firmware's counters: the Monomachine shows its first step before the Machinedrum does
			const auto settled = [&](const std::vector<Step>& _s) { return firmware && _s.size() > 8 ? std::vector(_s.begin() + 8, _s.end()) : _s; };
			report(settled(a), "Machinedrum");
			report(settled(b), "Monomachine");
			std::vector<double> apart;
			for(size_t i = 0; i < std::min(a.size(), b.size()); ++i)
				apart.push_back(b[i].first - a[i].first);
			std::printf("     first steps %.2f ms apart, median %.2f ms (blocks of %.2f ms)\n", apart.empty() ? 1e9 : apart.front(), median(apart), 1000 * Editor::g_block / Editor::g_rate);
			if(firmware)	// by ear: its counters are not the sound's
				check(md.heardAt > 0 && mm.heardAt > 0 && std::abs(mm.heardAt - md.heardAt) < (onTime ? 8 : 20), "both start to sound at the same time");
			else
				check(std::abs(median(apart)) < 6, "the same step at the same time");

			md.op(R"({"op":"tempo","id":23,"bpm":100})");
			bool stopped = false;
			for(int i = 0; i < 100; ++i)
			{
				pump(20);
				stopped |= !md.playing || !mm.playing;
			}
			check(!stopped, "a tempo change while they play does not stop them");
			md.op(R"({"op":"pause","id":24})");
			check(md.answer(24) != "ok" && md.answer(24) != "none" && md.playing, "PAUSE is refused with its reason");
			md.op(R"({"op":"stop","id":25})");
			check(until([&] { return !md.playing && !mm.playing; }, 3000), "STOP on the Machinedrum stops both");

			mm.op(R"({"op":"link","id":26,"startStop":false})");
			md.op(R"({"op":"play","id":27})");
			check(until([&] { return md.playing.load(); }, 5000), "the Machinedrum starts alone");
			pump(1500);
			check(!mm.playing, "the Monomachine does not: start and stop not shared there");
			mm.op(R"({"op":"link","id":28,"startStop":true})");
			md.op(R"({"op":"stop","id":29})");
			until([&] { return !md.playing; });

			// LINK on in the same moment as STOP: the page still hears that the machine plays
			mm.op(R"({"op":"link","id":40,"on":false})");
			pump(4000);
			mm.op(R"({"op":"play","id":41})");
			check(until([&] { return mm.playing.load(); }, 5000), "the Monomachine plays on its own clock");
			pump(1000);
			mm.op(R"({"op":"stop","id":42})");
			mm.op(R"({"op":"link","id":43,"on":true})");
			until([&] { return !mm.playing; }, 3000);
			bool alone = false;
			for(int i = 0; i < 250; ++i)
			{
				pump(20);
				alone |= mm.playing || md.playing;
			}
			check(!alone, "STOP and LINK on at once: nothing starts by itself");

			// off: its own clock again, at the session's tempo
			md.op(R"({"op":"link","id":30,"on":false})");
			mm.op(R"({"op":"link","id":30,"on":false})");
			pump(5000);
			check(!md.link("on") && !mm.link("on"), "LINK off");
			if(firmware)
			{
				for(const auto* e : {&md, &mm})
				{
					const auto& was = before[e == &mm];
					const auto same = [&]
					{
						const auto now = e->globals();
						return std::all_of(was.begin(), was.end(), [&](const auto& _g) { const auto it = now.find(_g.first); return it != now.end() && it->second == _g.second; });
					};
					check(was.count(0) && until(same), e->name + ": its GLOBALs are as they were before LINK (" + std::to_string(was.size()) + " read)");
				}
			}
			// LINK on and off before the machine has written the global LINK asked for: that one arrives after LINK off, and is
			// set back too (GitHub run 52866089199: the Monomachine stayed on the outside clock)
			for(auto* e : {&md, &mm})
			{
				const auto syncs = [&]
				{
					std::vector<std::string> s;
					for(const auto& m : e->published)
						if(const auto* k = m.find("kind"); k && k->isString() && k->asString() == "global")
							if(const auto* d = m.find("doc"); d && d->isObject())
								if(auto g = *d; m.find("slot"))
								{
									g.set("tempo", 0);
									if(auto j = elektronData::json::write(g); s.empty() || s.back() != j)
										s.push_back(std::move(j));
								}
					return s;
				};
				const auto was = syncs();
				e->op(R"({"op":"link","id":50,"on":true})");
				pump(150);
				e->op(R"({"op":"link","id":51,"on":false})");
				pump(firmware ? 15000 : 5000);
				const auto now = syncs();
				check(!was.empty() && now.back() == was.back() && !e->link("on"), e->name + ": LINK on and off at once leaves its GLOBAL as it was (" + std::to_string(now.size() - was.size()) + " changes on the way)");
			}
			for(auto* e : {&md, &mm})
			{
				e->takeSteps();
				e->op(R"({"op":"play","id":31})");
				check(until([&] { return e->playing.load(); }, 5000), e->name + " plays on its own clock again (" + e->answer(31) + ")");
				pump(4000);
				const auto s = e->takeSteps();
				const double length = s.size() > 12 ? stepLength(s, &Step::played) : 0;	// its own clock: by its own audio
				if(!(length > 0))	// said when it fails
					for(auto it = e->published.rbegin(); it != e->published.rend(); ++it)
						if(const auto* k = it->find("kind"); k && k->isString() && k->asString() == "global")
						{
							std::printf("     %s\n     %s\n", e->session->status().c_str(), elektronData::json::write(*it).substr(0, 900).c_str());
							break;
						}
				check(std::abs(length - 150) < 2, "at the session's last tempo: " + std::to_string(length) + " ms a step (150)");
				e->op(R"({"op":"stop","id":32})");
				until([&] { return !e->playing; });
			}
		}
	}
	root.deleteRecursively();
	std::printf(g_failures ? "%d failed\n" : "all ok\n", g_failures);
	return g_failures ? 1 : ran ? 0 : 77;
}
