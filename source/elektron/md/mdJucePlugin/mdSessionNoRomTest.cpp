// A machine without its ROM is not an error: the processor plays our own engine (no alert, no
// exception), the desk session publishes lifecycle "ready" (not "loading" for ever), and installing
// the user's ROM starts the machine without reopening the plug-in. The data root is an empty temp folder; the ROM (the user's own, from the environment) is
// only read, and its copy lives in that folder until the test ends.
//   mdSessionNoRomTest <md|mm>            no ROM: the state the page sees
//   mdSessionNoRomTest <md|mm> silent     no ROM and no sound device: no audio block comes, the page still gets "ready";
//                                         then the audio starts and the machine's documents are read
//   mdSessionNoRomTest <md|mm> choice     the same, then the engine menu: our own engine and the ROM's machine in turn, each
//                                         with its own content, and projects that open on the engine they were saved with
//   mdSessionNoRomTest <md|mm> manage     the same, then LOAD ROM: romInfo, ADD another copy, USE one, REMOVE (nothing
//                                         is deleted; with no image left our own engine plays again and the folder is empty), the
//                                         ROM again (starts without a second preparation)
//   mdSessionNoRomTest <md|mm> install    then the ROM (GEARMULATOR_MD_FIRMWARE_BIN / _MM_): exits 77 without it. A
//                                         Machinedrum's first start in the empty folder is "loading" while it formats
//                                         its sample flash (B-003), then starts once and keeps its factory cache
#include <algorithm>
#include "mdPluginProcessor.h"
#include "mdDeskHost.h"
#include "mdDeskSession.h"
#include "mdRomInstall.h"
#include "mdNativeDevice.h"

#include "mdLib/mddeskdevice.h"

#include "elektronData/mmWave.h"
#include "elektronData/json.h"

#include "juce_audio_utils/juce_audio_utils.h"
#include "synthLib/plugin.h"

#include <atomic>
#if JUCE_MAC
#include <CoreFoundation/CoreFoundation.h>
#endif
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#if !JUCE_MAC
namespace juce::detail
{
	// JUCE's own step of the message loop (juce_Messaging_linux.cpp, _windows.cpp); runDispatchLoopUntil
	// needs JUCE_MODAL_LOOPS_PERMITTED, which the plug-ins do not set.
	bool dispatchNextMessageOnSystemQueue(bool _returnIfNoPendingMessages);
}
#endif

namespace
{
	using Value = elektronData::json::Value;

	int g_failures = 0;

	void check(const bool _ok, const std::string& _what)
	{
		std::printf("  %s: %s\n", _ok ? "ok" : "FAIL", _what.c_str());
		if(!_ok)
			++g_failures;
	}

	void pump(const int _ms)
	{
		const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(_ms);
		while(std::chrono::steady_clock::now() < end)
		{
#if JUCE_MAC
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.008, false);
#else
			// The session's timers and callAsync run on the message thread: dispatch them, or nothing moves.
			if(!juce::detail::dispatchNextMessageOnSystemQueue(true))
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
#endif
		}
	}

	std::string str(const Value& _v, const char* _key)
	{
		const auto* f = _v.find(_key);
		return f && f->isString() ? f->asString() : std::string();
	}

	// The lifecycle in the last "machine" message, empty if none came.
	std::string lifecycleOf(const std::vector<Value>& _published)
	{
		for(auto it = _published.rbegin(); it != _published.rend(); ++it)
			if(str(*it, "type") == "machine")
				if(const auto* doc = it->find("doc"))
					return str(*doc, "lifecycle");
		return {};
	}

	// The machine documents' lifecycles in order, repeats collapsed ("missing > loading > booting > ready").
	std::string lifecycleSequence(const std::vector<Value>& _published)
	{
		std::string seq, last;
		for(const auto& m : _published)
			if(str(m, "type") == "machine")
				if(const auto* doc = m.find("doc"))
					if(const auto l = str(*doc, "lifecycle"); !l.empty() && l != last)
					{
						seq += (seq.empty() ? "" : " > ") + l;
						last = l;
					}
		return seq;
	}

	// The machine the page shows has started: past the preparation ("loading") and no machine ("missing").
	bool started(const std::string& _lifecycle)
	{
		return _lifecycle == "booting" || _lifecycle == "animating" || _lifecycle == "ready";
	}

	// kit.working ("clean", "edited", "unknown") in the last machine document, empty if none came.
	std::string kitWorkingOf(const std::vector<Value>& _published)
	{
		for(auto it = _published.rbegin(); it != _published.rend(); ++it)
			if(str(*it, "type") == "machine")
				if(const auto* doc = it->find("doc"))
					if(const auto* kit = doc->find("kit"))
						return str(*kit, "working");
		return {};
	}

	int count(const std::vector<Value>& _published, const char* _type)
	{
		int n = 0;
		for(const auto& m : _published)
			n += str(m, "type") == _type;
		return n;
	}

	bool hasDoc(const std::vector<Value>& _published, const char* _kind)
	{
		return std::any_of(_published.begin(), _published.end(), [&](const Value& _m) { return str(_m, "type") == "doc" && str(_m, "kind") == _kind; });
	}

	const Value* docOf(const std::vector<Value>& _published)
	{
		for(auto it = _published.rbegin(); it != _published.rend(); ++it)
			if(str(*it, "type") == "machine")
				return it->find("doc");
		return nullptr;
	}

	// The engine menu's entry _id in the last machine document
	const Value* engineEntry(const std::vector<Value>& _published, const std::string& _id)
	{
		const auto* const d = docOf(_published);
		const auto* const list = d ? d->find("engines") : nullptr;
		if(list && list->isArray())
			for(const auto& e : list->asArray())
				if(str(e, "id") == _id)
					return &e;
		return nullptr;
	}

	std::string engineOf(const std::vector<Value>& _published)
	{
		const auto* const d = docOf(_published);
		const auto* const c = d ? d->find("capabilities") : nullptr;
		return c ? str(*c, "engine") : std::string();
	}

	// The answer to command _id: "ok", "refused", or "" when none came
	std::string answerOf(const std::vector<Value>& _published, const int _id)
	{
		for(const auto& m : _published)
			if(const auto* id = str(m, "type") == "result" ? m.find("id") : nullptr; id && id->isNumber() && id->asNumber() == _id)
				return m.find("ok")->asBool() ? "ok" : "refused";
		return {};
	}

	// The engine menu without a ROM: our own engine plays, the ROM's entry says what it needs, and HW MIDI and back.
	void enginesWithoutRom(mdJucePlugin::AudioPluginAudioProcessor& _processor, mdJucePlugin::DeskSession& _session, std::vector<Value>& _published)
	{
		const auto pick = [&](const char* _kind, const int _id)
		{
			_session.onPageMessage(*elektronData::json::parse(std::string(R"({"op":"engine","kind":")") + _kind + R"(","id":)" + std::to_string(_id) + "}"));
			for(int i = 0; i < 400 && answerOf(_published, _id).empty(); ++i)
				pump(50);
			pump(300);
			return answerOf(_published, _id);
		};
		const auto* const own = engineEntry(_published, "own");
		const auto* const rom = engineEntry(_published, "emu");
		check(own && own->find("available")->asBool(), "the engine menu offers our own engine");
		check(rom && !rom->find("available")->asBool() && !str(*rom, "reason").empty(), "and the ROM's machine, not available, with the reason");
		check(pick("emu", 741) == "refused" && engineOf(_published) == "own", "choosing the ROM's machine without a ROM is refused and our own engine plays on");
		check(pick("own", 742) == "ok" && !_processor.ownEngineChosen(), "choosing the engine that plays anyway changes nothing");
		if(const auto* const hw = engineEntry(_published, "hw"); hw && hw->find("available")->asBool())
		{
			check(pick("hw", 743) == "ok" && engineOf(_published) == "hw", "HW MIDI");
			_published.clear();
			check(pick("own", 744) == "ok" && engineOf(_published) == "own", "and back to our own engine");
			// the page has read the machine again: its pattern and kit are known
			for(int i = 0; i < 200 && !(hasDoc(_published, "kit") && hasDoc(_published, "pattern")); ++i)
				pump(50);
			check(hasDoc(_published, "kit") && hasDoc(_published, "pattern"), "whose kit and pattern the page reads again");
			pump(1500);
		}
	}

	// A project saved with our own engine chosen says so, and one without it does not.
	void choiceInProject(mdJucePlugin::AudioPluginAudioProcessor& _processor)
	{
		juce::AudioProcessor& ap = _processor;
		auto& desk = *_processor.getDeskHost();
		std::vector<uint8_t> held;
		_processor.chooseOwnEngine(true);
		juce::MemoryBlock chosen, again;
		ap.getStateInformation(chosen);
		const auto parsed = [](const juce::MemoryBlock& _b)
		{
			const auto* const d = static_cast<const uint8_t*>(_b.getData());
			return pluginLib::parseProject({d, d + _b.getSize()});
		};
		check(parsed(chosen) && mdJucePlugin::DeskHost::playsOwnEngine(*parsed(chosen)), "a project saved with our own engine chosen says so");
		_processor.chooseOwnEngine(false);
		ap.setStateInformation(chosen.getData(), static_cast<int>(chosen.getSize()));
		check(_processor.ownEngineChosen(), "and it is chosen again when the project is opened");
		ap.getStateInformation(again);
		check(again == chosen, "that project is handed back byte for byte");
		_processor.chooseOwnEngine(false);
		juce::MemoryBlock without;
		ap.getStateInformation(without);
		check(parsed(without) && !mdJucePlugin::DeskHost::playsOwnEngine(*parsed(without)), "chosen no more: the project does not say so");
		_processor.chooseOwnEngine(true);
		ap.setStateInformation(without.getData(), static_cast<int>(without.getSize()));
		check(!_processor.ownEngineChosen(), "opening a project without the choice takes it back");
		(void)desk.takeHeldState(held);
		desk.setNativeContent({});
	}

	// With a ROM: the engine menu changes between the ROM's machine and our own engine. Each keeps its kits and patterns,
	// the choice is saved with the project, and a project opens on the engine it was saved with.
	void engineChoice(mdJucePlugin::AudioPluginAudioProcessor& _processor, mdJucePlugin::DeskSession& _session, std::vector<Value>& _published, const bool _mm)
	{
		juce::AudioProcessor& ap = _processor;
		auto& desk = *_processor.getDeskHost();
		const auto until = [](const std::function<bool()>& _done)
		{
			for(int i = 0; i < 1800 && !_done(); ++i)
				pump(50);
			return _done();
		};
		const auto kind = [&] { return _processor.machineFacts().kind; };
		using Kind = mdJucePlugin::MachineFacts::Kind;
		const auto ready = [&](const char* _engine) { return until([&] { return engineOf(_published) == _engine && lifecycleOf(_published) == "ready"
			&& hasDoc(_published, "kit") && hasDoc(_published, "pattern"); }); };
		int id = 760;
		const auto pick = [&](const char* _kind)
		{
			_published.clear();
			_session.onPageMessage(*elektronData::json::parse(std::string(R"({"op":"engine","kind":")") + _kind + R"(","id":)" + std::to_string(++id) + "}"));
			(void)until([&] { return !answerOf(_published, id).empty(); });
			for(const auto& m : _published)
				if(str(m, "type") == "result" && answerOf(_published, id) == "refused")
					std::printf("  %s\n", elektronData::json::write(m).c_str());
			return answerOf(_published, id) == "ok" && ready(_kind);
		};
		// a step of the pattern that plays, as each page writes it; and that pattern as the page last got it
		int edits = 780;
		const auto edit = [&](const int _step)
		{
			const auto at = std::to_string(_step), n = std::to_string(++edits);
			const auto from = _published.size();
			_session.onPageMessage(*elektronData::json::parse(_mm
				? R"({"op":"step","id":)" + n + R"(,"g":)" + at + R"(,"p":0,"t":0,"s":)" + at + R"(,"v":{"n":[61],"a":1,"f":1,"l":1}})"
				: R"({"op":"trig","id":)" + n + R"(,"g":)" + at + R"(,"p":0,"t":0,"s":)" + at + R"(,"on":true})"));
			// the edit's dump and its read-back
			const auto inMachine = [&]
			{
				for(auto i = from; i < _published.size(); ++i)
				{
					const auto& m = _published[i];
					const auto *const slot = m.find("slot"), *const pending = m.find("pending");
					if(str(m, "type") == "doc" && str(m, "kind") == "pattern" && slot && slot->isNumber() && slot->asNumber() == 0
						&& pending && pending->isBool() && !pending->asBool())
						return true;
				}
				return false;
			};
			const bool in = until([&] { return inMachine(); });
			pump(3000);
			if(in && answerOf(_published, edits) == "ok")
				return;
			std::printf("  the edit of step %d: '%s', %s\n", _step, answerOf(_published, edits).c_str(), in ? "read back" : "never read back");
			for(auto i = from; i < _published.size(); ++i)
				if(const auto type = str(_published[i], "type"); type == "result" || type == "machine" || (type == "doc" && str(_published[i], "kind") == "pattern"))
					std::printf("    %s\n", elektronData::json::write(_published[i]).substr(0, 400).c_str());
		};
		const auto pattern = [&]
		{
			std::string found;
			for(const auto& m : _published)
				if(str(m, "type") == "doc" && str(m, "kind") == "pattern")
					if(const auto* const slot = m.find("slot"); !slot || !slot->isNumber() || slot->asNumber() == 0)
						if(const auto* const doc = m.find("doc"))
							found = elektronData::json::write(*doc);
			return found;
		};
		check(ready("emu"), "the ROM's machine plays");
		check(engineEntry(_published, "own") && engineEntry(_published, "own")->find("available")->asBool(), "with a ROM loaded the menu offers our own engine");
		_published.clear();
		edit(3);
		const auto romPattern = pattern();
		check(!romPattern.empty(), "a step is edited on the ROM's machine");
		const auto rom = _processor.runningRomName();

		check(pick("own"), "our own engine is chosen and plays");
		check(kind() == Kind::Native && _processor.ownEngineChosen(), "the processor runs it, the ROM stays in its folder");
		check(engineEntry(_published, "emu") && engineEntry(_published, "emu")->find("available")->asBool(), "the menu offers the ROM's machine");
		edit(5);
		const auto ownContent = desk.nativeContent();
		check(!ownContent.empty(), "a step is edited on our own engine");
		juce::MemoryBlock ownProject;
		ap.getStateInformation(ownProject);

		check(pick("emu"), "the ROM's machine is chosen again and plays");
		check(kind() == Kind::Machine && !_processor.ownEngineChosen() && _processor.runningRomName() == rom, "with the image it had");
		check(until([&] { return pattern() == romPattern; }), "its pattern is as it was left");
		check(desk.nativeContent() == ownContent, "our own engine's content is kept beside it");
		pump(3000);
		juce::MemoryBlock romProject;
		ap.getStateInformation(romProject);

		check(pick("own") && desk.nativeContent() == ownContent, "our own engine again, as it was left");

		// projects: each opens on the engine it was saved with, whichever plays
		_published.clear();
		ap.setStateInformation(romProject.getData(), static_cast<int>(romProject.getSize()));
		check(ready("emu") && kind() == Kind::Machine, "a project saved on the ROM's machine opens on it");
		check(until([&] { return pattern() == romPattern; }), "with its pattern");
		check(desk.nativeContent() == ownContent, "and our own engine's content");
		pump(3000);
		_published.clear();
		ap.setStateInformation(ownProject.getData(), static_cast<int>(ownProject.getSize()));
		check(ready("own") && kind() == Kind::Native && desk.nativeContent() == ownContent, "a project saved on our own engine opens on it");
		juce::MemoryBlock back;
		ap.getStateInformation(back);
		check(back == ownProject, "and is handed back byte for byte");
		check(pick("emu"), "the ROM project it holds plays when the ROM's machine is chosen");
		check(until([&] { return pattern() == romPattern; }), "with its pattern as it was left");
		check(!mdJucePlugin::romsInFolder(_processor.getModel(), juce::File(juce::String::fromUTF8(_processor.getPublicRomFolder().c_str()))).empty(), "the ROM is still in its folder");
	}

	// Without a ROM the page works on our own engine: it reads the documents, plays, edits and keeps the
	// content with the project.
	void nativePlays(mdJucePlugin::AudioPluginAudioProcessor& _processor, mdJucePlugin::DeskSession& _session, std::vector<Value>& _published,
		std::atomic<float>& _peak)
	{
		const auto op = [&](const std::string& _json) { _session.onPageMessage(*elektronData::json::parse(_json)); };
		const auto until = [](const std::function<bool()>& _done, const int _ms = 20000)
		{
			for(int i = 0; i < _ms / 50 && !_done(); ++i)
				pump(50);
			return _done();
		};
		const auto caps = [&](const char* _key) -> std::string
		{
			const auto* d = docOf(_published);
			const auto* c = d ? d->find("capabilities") : nullptr;
			return c ? str(*c, _key) : std::string();
		};
		check(caps("label") == "NATIVE ENGINE" && caps("engine") == "own", "the engine says what it is ('" + caps("label") + "')");
		check(until([&] { return hasDoc(_published, "kit") && hasDoc(_published, "pattern"); }), "the page gets its kit and pattern");
		_peak = 0;
		pump(300);
		check(_peak < 0.001f, "it is silent until PLAY");
		op(R"({"op":"play","id":701})");
		const bool heard = until([&] { return _peak > 0.01f; });
		check(heard, "PLAY is heard (peak " + std::to_string(_peak.load()) + ")");
		for(const auto& m : _published)
			if(str(m, "type") == "result")
				if(const auto* ok = m.find("ok"); ok && ok->isBool() && !ok->asBool())
					std::printf("  refused: %s\n", elektronData::json::write(m).c_str());
		// a solo goes through the plug-in to the engine: on the other machine, it silences this one
		op(R"({"op":"soloSet","id":703,"tracks":[],"elsewhere":true})");
		const bool silent = until([&]
		{
			_peak = 0;
			pump(1500);
			return _peak < 0.003f;
		});
		op(R"({"op":"soloSet","id":704,"tracks":[]})");
		_peak = 0;
		check(silent && until([&] { return _peak > 0.01f; }), "a solo elsewhere: silent, and heard again without it");
		// the page and the desk hear the pattern that plays from the telemetry, not from a poll
		const auto told = std::find_if(_published.rbegin(), _published.rend(), [](const Value& _m) { return str(_m, "type") == "telemetry"; });
		check(told != _published.rend() && told->find("pattern") && told->find("pattern")->isNumber(), "the telemetry has the pattern that plays");
		op(R"({"op":"stop","id":702})");
		pump(2500);
		// the last sounds ring out on the machine's own time: wait for a silent 300 ms, up to 20 s on a slow runner
		for(int i = 0; i < 60; ++i)
		{
			_peak = 0;
			pump(300);
			if(_peak < 0.003f)
				break;
		}
		check(_peak < 0.003f, "STOP stops it (" + std::to_string(_peak.load()) + ")");
	}

	// The Machinedrum's desk on our own engine: a chain, live recording with its trigs, knobs and erase; what needs a menu of the
	// real machine is refused with its reason.
	void nativeRecording(mdJucePlugin::AudioPluginAudioProcessor& _processor, mdJucePlugin::DeskSession& _session, std::vector<Value>& _published)
	{
		const auto op = [&](const std::string& _json) { _session.onPageMessage(*elektronData::json::parse(_json)); };
		const auto until = [](const std::function<bool()>& _done)
		{
			for(int i = 0; i < 400 && !_done(); ++i)
				pump(20);
			return _done();
		};
		const auto telemetry = _processor.getPlugin().withDeviceLocked([](synthLib::Device* _d) { return dynamic_cast<mdJucePlugin::NativeDevice*>(_d)->telemetry(); });
		const auto is = [](const std::atomic<int>& _fact, const int _value) { return _fact.load() == _value; };
		const auto pattern = [&](const size_t _slot)
		{
			return _processor.getPlugin().withDeviceLocked([&](synthLib::Device* _d)
			{
				std::optional<elektronData::MdPattern> found;
				const auto content = dynamic_cast<mdJucePlugin::NativeDevice*>(_d)->content();
				for(size_t at = 4; at + 5 <= content.size();)
				{
					const size_t size = content[at + 1] | (content[at + 2] << 8) | (content[at + 3] << 16) | (size_t{content[at + 4]} << 24);
					if(auto p = elektronData::decodeMdPattern({content.begin() + static_cast<std::ptrdiff_t>(at + 5), content.begin() + static_cast<std::ptrdiff_t>(at + 5 + size)}); p && p->position == _slot)
						found = p;
					at += 5 + size;
				}
				return found;
			});
		};
		op(R"({"op":"chain","id":721,"patterns":[65,64]})");
		check(until([&] { return is(telemetry->chainLength, 2) && telemetry->chain[0] == 65 && telemetry->chain[1] == 64; }), "a chain in the other bank group");
		check(until([&] { return is(telemetry->pattern, 65); }), "it starts with its first pattern");
		op(R"({"op":"chainClear","id":722})");
		check(until([&] { return is(telemetry->chainActive, 0); }), "CLEAR ends it");
		pump(500);

		op(R"({"op":"record","id":723})");
		check(until([&] { return is(telemetry->recording, 1) && is(telemetry->playing, 1); }), "RECORD: live recording plays");
		// The desk reads the machine's state on its own clock and refuses the key until it has seen the recording.
		check(until([&]
		{
			op(R"({"op":"recTrig","id":724,"t":3})");
			for(auto m = _published.rbegin(); m != _published.rend(); ++m)
				if(const auto* id = str(*m, "type") == "result" ? m->find("id") : nullptr; id && id->isNumber() && id->asNumber() == 724)
					return m->find("ok")->asBool();
			return false;
		}), "the desk takes the TRIG key");
		check(until([&] { const auto p = pattern(65); return p && p->trigs[3]; }), "a track played is a trig in the pattern");
		pump(300);
		const auto kit = _processor.getPlugin().withDeviceLocked([](synthLib::Device* _d) { return static_cast<int>(dynamic_cast<mdJucePlugin::NativeDevice*>(_d)->kitSlot()); });
		op("{\"op\":\"param\",\"id\":725,\"k\":" + std::to_string(kit) + ",\"t\":3,\"i\":12,\"v\":33}");
		check(until([&] { const auto p = pattern(65); return p && elektronData::usedLockRows(*p) == 1 && elektronData::lockRowIndex(*p, 3, 12); }), "a knob turned is a lock on its next trig");
		check(until([&]
		{
			op(R"({"op":"liveErase","id":726,"t":3,"on":true})");	// the page says it again while the key is down
			const auto p = pattern(65);
			return !p || !p->trigs[3];
		}), "Delete held takes the track's trigs away");
		op(R"({"op":"liveErase","id":727,"t":3,"on":false})");
		op(R"({"op":"record","id":728})");
		check(until([&] { return is(telemetry->recording, 0); }) && is(telemetry->playing, 1), "RECORD again: it plays on");
		op(R"({"op":"stop","id":729})");
		check(until([&] { return is(telemetry->playing, 0); }), "STOP");
		for(const auto& m : _published)
			if(const auto* ok = str(m, "type") == "result" ? m.find("ok") : nullptr; ok && ok->isBool() && !ok->asBool())
				std::printf("  refused: %s\n", elektronData::json::write(m).c_str());
		_processor.getDeskHost()->setNativeContent({});
		pump(2500);
	}

	// What the Monomachine's desk reaches over the machine's panel works on our own engine: a pattern goes in over SYSEX
	// RECV and is read back, the MIDI tracks' mutes, a chain, POLY; what the engine lacks is refused with its reason.
	// The count-in: a live recording sent after it starts when its four beats are over; given up, nothing starts.
	void countIn(mdJucePlugin::AudioPluginAudioProcessor& _processor, mdJucePlugin::DeskSession& _session, const std::vector<Value>& _published, const bool _mm)
	{
		const auto op = [&](const std::string& _json) { _session.onPageMessage(*elektronData::json::parse(_json)); };
		const auto native = [&](const auto& _what) { return _processor.getPlugin().withDeviceLocked([&](synthLib::Device* _d) { return _what(*dynamic_cast<mdJucePlugin::NativeDevice*>(_d)); }); };
		const auto playing = [&]
		{
			return native([&](mdJucePlugin::NativeDevice& _d) { return _mm ? _d.mmTelemetry()->running.load() == 1 : _d.telemetry()->playing.load() == 1; });
		};
		const auto frames = [&] { return native([](mdJucePlugin::NativeDevice& _d) { return _d.frames(); }); };
		const auto until = [&](const bool _playing, const int _ms)
		{
			for(int i = 0; i < _ms && playing() != _playing; i += 5)
				pump(5);
			return playing() == _playing;
		};
		const std::string record = _mm ? R"({"op":"record","id":732,"mode":"live"})" : R"({"op":"record","id":732})";
		op(R"({"op":"stop","id":730})");
		check(until(false, 3000), "stopped, for the count-in");
		pump(500);
		op(R"({"op":"click","id":731,"on":true,"ticks":6})");
		check(answerOf(_published, 731) == "ok", "the click is taken");
		const auto from = frames();
		op(R"({"op":"click","id":733,"count":4,"bpm":120})");
		op(record);
		const bool plays = until(true, 8000);
		const auto after = static_cast<double>(frames() - from) / 44100.0;
		check(plays && after > 1.9 && after < 2.4, "four beats at 120 BPM, then the recording plays (" + std::to_string(after) + " s)");
		op(R"({"op":"stop","id":734})");
		check(until(false, 3000), "stopped again");
		pump(500);
		op(R"({"op":"click","id":735,"count":4,"bpm":120})");
		op(record);
		pump(200);
		op(R"({"op":"click","id":736,"count":0})");
		check(!until(true, 2500), "a count-in given up: nothing starts");
		op(R"({"op":"click","id":737,"on":false})");
	}

	// The first step after a count-in is heard where the fifth click is, at every block size.
	void countInMeetsTheSound(const bool _mm)
	{
		using Device = mdJucePlugin::NativeDevice;
		for(const size_t block : {64, 441, 1024})
		{
			const auto heard = [&](const bool _clicks)
			{
				const auto d = Device::create(_mm ? md::MachineModel::Monomachine : md::MachineModel::Machinedrum);
				std::vector<float> all;
				const auto run = [&](const size_t _frames, const bool _keep)
				{
					for(size_t done = 0; done < _frames; done += block)
					{
						std::array<std::vector<float>, 12> buffers;
						for(auto& b : buffers)
							b.assign(block, 0.0f);
						synthLib::TAudioInputs in{};
						synthLib::TAudioOutputs out{};
						for(size_t i = 0; i < in.size(); ++i)
							in[i] = nullptr;
						for(size_t i = 0; i < out.size(); ++i)
							out[i] = i < buffers.size() ? buffers[i].data() : nullptr;
						std::vector<synthLib::SMidiEvent> midiOut;
						d->process(in, out, block, {}, midiOut);
						if(_keep)
							all.insert(all.end(), buffers[0].begin(), buffers[0].end());
					}
				};
				run(30000, false);
				d->applyCommand(md::DeskDevice::clickCommand(_clicks, 6));
				d->applyCommand(md::DeskDevice::countInCommand(4, 125.0, _clicks));
				d->applyCommand(Device::keyCommand(Device::Play));
				run(6 * 21168, true);
				return all;
			};
			auto c = heard(true);
			const auto s = heard(false);
			std::vector<int> clicks;
			for(size_t i = 0, last = 0; i < c.size(); ++i)
				if(std::fabs(c[i] - s[i]) > 1e-3f)
				{
					if(clicks.empty() || i - last > 4000)
						clicks.push_back(static_cast<int>(i));
					last = i;
				}
			const auto sound = static_cast<int>(std::find_if(s.begin(), s.end(), [](const float _s) { return std::fabs(_s) > 1e-3f; }) - s.begin());
			const std::string at = "blocks of " + std::to_string(block);
			const int off = clicks.empty() ? 1 << 20 : sound - clicks[0] - 4 * 21168;
			const int fifth = clicks.size() < 5 ? 1 << 20 : clicks[4] - clicks[0] - 4 * 21168;
			check(std::abs(off) <= (_mm ? 24 : 1), at + ": the first step after the count-in is on the beat (" + std::to_string(off) + " frames)");
			check(clicks.size() >= 5 && std::abs(fifth) <= 16, at + ": and so is the click that goes on (" + std::to_string(fifth) + " frames, " + std::to_string(clicks.size()) + " clicks)");
		}
	}

	void nativePanel(mdJucePlugin::AudioPluginAudioProcessor& _processor, mdJucePlugin::DeskSession& _session, std::vector<Value>& _published)
	{
		const auto op = [&](const std::string& _json) { _session.onPageMessage(*elektronData::json::parse(_json)); };
		const auto until = [](const std::function<bool()>& _done)
		{
			for(int i = 0; i < 160 && !_done(); ++i)
				pump(50);
			return _done();
		};
		const auto member = [&](const std::vector<const char*>& _path) -> const Value*
		{
			const auto* v = docOf(_published);
			for(const auto* key : _path)
				v = v ? v->find(key) : nullptr;
			return v;
		};
		const auto reply = [&](const int _id) -> const Value*
		{
			for(const auto& m : _published)
				if(const auto* id = str(m, "type") == "result" ? m.find("id") : nullptr; id && id->isNumber() && id->asNumber() == _id)
					return &m;
			return nullptr;
		};
		const auto accepted = [&](const int _id) { return until([&] { return reply(_id) != nullptr; }) && reply(_id)->find("ok")->asBool(); };
		const auto mmTelemetry = _processor.getPlugin().withDeviceLocked([](synthLib::Device* _d) { return dynamic_cast<mdJucePlugin::NativeDevice*>(_d)->mmTelemetry(); });
		auto& desk = *_processor.getDeskHost();
		const auto before = desk.nativeContent();
		op(R"({"op":"step","id":711,"g":1,"p":0,"t":0,"s":2,"v":{"n":[61],"a":1,"f":1,"l":1}})");
		check(until([&] { return desk.nativeContent() != before; }), "an edited step reaches the engine's pattern");
		pump(1500);
		const auto edited = desk.nativeContent();
		const int errors = count(_published, "error");
		pump(5000);
		check(desk.nativeContent() == edited && count(_published, "error") == errors, "and its read-back agrees: nothing is sent again");
		op(R"({"op":"muteMidi","id":712,"t":2,"on":true})");
		check(until([&] { const auto* v = member({"mutes", "midi"}); return v && v->isNumber() && v->asNumber() == 4; }), "a MIDI track is muted");
		pump(2000);
		check(member({"mutes", "midi"})->asNumber() == 4, "and stays muted in the machine");
		op(R"({"op":"muteMidi","id":713,"t":2,"on":false})");
		op(R"({"op":"chain","id":714,"patterns":[64,65]})");
		check(until([&] { const auto* v = member({"desk", "chain", "patterns"}); return v && v->isArray() && v->asArray().size() == 2 && v->asArray()[1].asNumber() == 65; }),
			"a chain in the other bank group");
		op(R"({"op":"poly","id":715,"t":3,"on":true})");
		check(until([&] { const auto* p = member({"poly"}); const auto* f = member({"focus"}); return p && p->isBool() && p->asBool() && f && f->isNumber() && f->asNumber() == 3; }),
			"POLY on track 4");
		op(R"({"op":"record","id":716,"mode":"grid"})");
		check(accepted(716), "GRID RECORDING");
		pump(500);
		op(R"({"op":"record","id":717,"mode":"step","t":1})");
		check(until([&] { return mmTelemetry->recording == 3 && mmTelemetry->stepCursor == 0; }), "STEP RECORDING on track 2");
		pump(500);	// the desk sees the mode a step after the engine has it; the page's next key comes after that (run 52823970479)
		op(R"({"op":"stepKey","id":718,"key":"right"})");
		check(until([&] { return mmTelemetry->stepCursor == 1; }), "a rest");
		const auto silent = desk.nativeContent();
		_processor.addMidiEvent(synthLib::SMidiEvent(synthLib::MidiEventSource::Editor, 0x91, 64, 100));
		_processor.addMidiEvent(synthLib::SMidiEvent(synthLib::MidiEventSource::Editor, 0x81, 64, 0));
		check(until([&] { return mmTelemetry->stepCursor == 2; }) && desk.nativeContent() != silent, "a note is written to its step");
		op(R"({"op":"record","id":719,"mode":"live"})");
		check(until([&] { return mmTelemetry->recording == 2 && mmTelemetry->running == 1; }), "LIVE RECORDING plays");
		pump(500);
		op(R"({"op":"record","id":720,"mode":"off"})");
		check(until([&] { return mmTelemetry->recording == 0; }) && mmTelemetry->running == 1, "off: it plays on");
		op(R"({"op":"stop","id":721})");
		check(until([&] { return mmTelemetry->running == 0; }), "STOP");

		// the DigiPRO card: a user waveform is read, copied (over DIGIPRO MGR > RECEIVE) and erased (over its ERASE)
		std::vector<float> cycle(1024);
		for(size_t i = 0; i < cycle.size(); ++i)
			cycle[i] = static_cast<float>(i) / 512.0f - 1.0f;
		std::string why;
		const auto wave = elektronData::encodeMmWave(*elektronData::mmWaveFromCycle(cycle, 5, "SAW", why));
		const auto kept = [&](const uint8_t _position)
		{
			const auto content = desk.nativeContent();
			const auto dump = elektronData::mmWavePlaced(wave, _position);
			return std::search(content.begin(), content.end(), dump.begin(), dump.end()) != content.end();
		};
		synthLib::SMidiEvent dump(synthLib::MidiEventSource::Editor);
		dump.sysex.assign(wave.begin(), wave.end());
		_processor.addMidiEvent(dump);
		check(until([&] { return kept(5); }), "a waveform's dump is taken");
		const auto quiet = [&]	// the card has read, written and read back
		{
			for(int i = 0; i < 1200; ++i)
			{
				pump(50);
				for(auto it = _published.rbegin(); it != _published.rend(); ++it)
					if(str(*it, "type") == "waveList")
					{
						if(!it->find("running")->asBool())
							return true;
						break;
					}
			}
			return false;
		};
		op(R"({"op":"waveList","id":722})");
		check(quiet(), "the card reads the 64 positions");
		op(R"({"op":"waveCopy","id":723,"from":5,"to":6})");
		check(accepted(723) && until([&] { return kept(6); }), "the card copies it");
		check(quiet(), "and is done");
		op(R"({"op":"waveErase","id":724,"wave":5})");
		check(accepted(724) && until([&] { return !kept(5); }) && kept(6), "and erases it");
		check(quiet(), "the card is done");
		desk.setNativeContent({});
		check(until([&] { const auto* p = member({"poly"}); return p && p->isBool() && !p->asBool(); }), "a new content is read by the page");
		pump(1500);
	}
}

int main(const int _argc, char** const _argv)
{
	const bool mm = _argc > 1 && std::strcmp(_argv[1], "mm") == 0;
	const bool manage = _argc > 2 && std::strcmp(_argv[2], "manage") == 0;
	const bool choice = _argc > 2 && std::strcmp(_argv[2], "choice") == 0;
	const bool silent = _argc > 2 && std::strcmp(_argv[2], "silent") == 0;
	const bool install = manage || choice || (_argc > 2 && std::strcmp(_argv[2], "install") == 0);
	const auto model = mm ? md::MachineModel::Monomachine : md::MachineModel::Machinedrum;
	const char* rom = std::getenv(mm ? "GEARMULATOR_MM_FIRMWARE_BIN" : "GEARMULATOR_MD_FIRMWARE_BIN");
	if(install && (!rom || !juce::File(rom).existsAsFile()))
	{
		std::puts("mdSessionNoRomTest: SKIP (the firmware variable is not set)");
		return 77;
	}

	// An empty data root: no ROM anywhere the processor looks. Set before anything reads it.
	// One folder per run (ctest -j runs the plain, install and manage runs side by side; a shared name raced).
	const auto root = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile(juce::String(mm ? "mdNoRomMm-" : "mdNoRomMd-") + juce::Uuid().toDashedString());
	root.createDirectory();
	setenv("GEARMULATOR_DATA_ROOT", root.getFullPathName().toRawUTF8(), 1);

	juce::ScopedJuceInitialiser_GUI juce;
	mdJucePlugin::AudioPluginAudioProcessor::EphemeralConfig config;
	const auto home = root.getChildFile("home");
	home.createDirectory();
	config.deviceHomePath = home.getFullPathName().toStdString() + "/";
	auto processor = std::make_unique<mdJucePlugin::AudioPluginAudioProcessor>(model, config);
	juce::AudioProcessor& ap = *processor;
	ap.prepareToPlay(44100.0, 128);
	// B-030: a DAW whose transport is stopped at 72 BPM (its playhead reports the tempo then too)
	struct StoppedHost : juce::AudioPlayHead
	{
		juce::Optional<PositionInfo> getPosition() const override
		{
			PositionInfo p;
			p.setBpm(72.0);
			p.setIsPlaying(false);
			p.setPpqPosition(0.0);
			return p;
		}
	} host;
	ap.setPlayHead(&host);
	std::atomic<bool> run{true};
	std::atomic<bool> sounding{!silent};
	std::atomic<float> peak{0};	// the main output's, since it was last read
	std::thread audio([&]
	{
		juce::AudioBuffer<float> buf(ap.getTotalNumOutputChannels(), 128);
		juce::MidiBuffer midi;
		// Paced by the clock, not by a sleep after each block: on a virtual runner a sleep of 1.5 ms can take many times
		// that, and the machine's time would then stand far behind the test's (run 52594869652): one block
		// every 1.5 ms where the machine can do it, and after a stall no more than 50 ms are caught up.
		constexpr auto period = std::chrono::microseconds(1500);
		auto next = std::chrono::steady_clock::now();
		while(run)
		{
			if(!sounding)
			{
				std::this_thread::sleep_for(std::chrono::milliseconds(5));
				next = std::chrono::steady_clock::now();
				continue;
			}
			midi.clear();
			buf.clear();
			ap.processBlock(buf, midi);
			peak = std::max(peak.load(), buf.getMagnitude(0, 0, buf.getNumSamples()));
			next = std::max(next + period, std::chrono::steady_clock::now() - std::chrono::milliseconds(50));
			std::this_thread::sleep_until(next);
		}
	});

	auto* session = processor->getDeskHost()->session();
	check(session != nullptr, "the desk session exists");
	std::vector<Value> published;
	if(session)
	{
		session->attach([&](const Value& _m) { published.push_back(_m); });
		auto ready = elektronData::json::parse(R"({"op":"ready"})");
		session->onPageMessage(*ready);
	}
	const auto stand = [&] { return processor->getPlugin().withDeviceLocked([](synthLib::Device* _d) { return dynamic_cast<mdJucePlugin::NativeDevice*>(_d) != nullptr; }); };
	const auto running = [&]
	{
		return processor->getPlugin().withDeviceLocked([](synthLib::Device* _d)
		{
			auto* d = dynamic_cast<md::DeskDevice*>(_d);
			return d && d->isValid() && d->getHardware().isFirmwareMidiReady();
		});
	};
	// The running machine is the first start's preparation run (no factory cache in the data folder yet):
	// the processor replaces it once its sample flash is formatted (B-003).
	const auto preparing = [&]
	{
		return processor->getPlugin().withDeviceLocked([](synthLib::Device* _d)
		{
			auto* d = dynamic_cast<md::DeskDevice*>(_d);
			return d && d->isValid() && d->getHardware().isFactoryFlashInitializationExpected();
		});
	};
	const auto factoryCache = home.getChildFile("nvram/md-uw-1.63-factory-v2.cache");

	// No ROM: this project's own engine plays (mdNativeDevice.h), and within a couple of seconds the page is "ready".
	const std::string without = "ready";
	for(int i = 0; i < 80 && lifecycleOf(published) != without; ++i)
		pump(100);
	check(stand(), "no ROM: the processor runs our own engine (no exception, so no alert)");
	check(lifecycleOf(published) == without, "without a ROM the page's lifecycle is '" + lifecycleOf(published) + "', not left loading");
	if(silent)
	{
		check(!hasDoc(published, "pattern"), "no audio block came: nothing was read from the machine yet");
		sounding = true;
		for(int i = 0; i < 100 && !(hasDoc(published, "pattern") && hasDoc(published, "kit")); ++i)
			pump(100);
		check(hasDoc(published, "pattern") && hasDoc(published, "kit") && lifecycleOf(published) == without, "the audio starts: the pattern and the kit are read, the page stays '" + lifecycleOf(published) + "'");
		run = false;
		audio.join();
		session->detach();
		ap.releaseResources();
		processor.reset();
		root.deleteRecursively();
		std::printf("mdSessionNoRomTest %s silent: %s\n", mm ? "mm" : "md", g_failures ? "FAIL" : "PASS");
		return g_failures ? 1 : 0;
	}
	nativePlays(*processor, *session, published, peak);
	enginesWithoutRom(*processor, *session, published);
	if(mm)
		nativePanel(*processor, *session, published);
	else
		nativeRecording(*processor, *session, published);
	countIn(*processor, *session, published, mm);
	countInMeetsTheSound(mm);
	// 0.6 (LEARN, I-002): a note on that reaches the processor from the host goes through addMidiEvent to the page as
	// midiIn (channel 0-15, note, velocity); one from the device or the editor does not, nor does a note off
	{
		const auto before = count(published, "midiIn");
		processor->addMidiEvent(synthLib::SMidiEvent(synthLib::MidiEventSource::Device, 0x90, 60, 100));
		processor->addMidiEvent(synthLib::SMidiEvent(synthLib::MidiEventSource::Editor, 0x90, 61, 100));
		processor->addMidiEvent(synthLib::SMidiEvent(synthLib::MidiEventSource::Host, 0x81, 63, 64));
		processor->addMidiEvent(synthLib::SMidiEvent(synthLib::MidiEventSource::Host, 0x91, 62, 90));
		for(int i = 0; i < 20 && count(published, "midiIn") == before; ++i)
			pump(50);
		pump(300);
		check(count(published, "midiIn") == before + 1, "one midiIn reached the page: the host's note on only (" + std::to_string(count(published, "midiIn") - before) + ")");
		for(const auto& m : published)
			if(str(m, "type") == "midiIn")
			{
				const auto* ch = m.find("ch");
				const auto* note = m.find("note");
				const auto* vel = m.find("vel");
				check(ch && note && vel && ch->asNumber() == 1 && note->asNumber() == 62 && vel->asNumber() == 90, "its channel, note and velocity are the host's (1, 62, 90)");
			}
		// a flood: the queue holds 64 and drops the rest, so far fewer than 5000 reach the page
		const auto flooded = count(published, "midiIn");
		for(int i = 0; i < 5000; ++i)
			processor->addMidiEvent(synthLib::SMidiEvent(synthLib::MidiEventSource::Host, 0x90, static_cast<uint8_t>(i % 100), 100));
		pump(600);
		const auto got = count(published, "midiIn") - flooded;
		check(got > 0 && got < 1000, "a flood of 5000 notes: the queue drops what does not fit (" + std::to_string(got) + " reached the page)");
		// I-002, B-062: the notes held reach the page as a state (midiHeld), at most one message per 32 ms however many
		// notes come; a note off is never lost, so all notes off leaves no key lit
		const auto heldNow = [&]() -> std::string
		{
			for(auto it = published.rbegin(); it != published.rend(); ++it)
				if(str(*it, "type") == "midiHeld")
					if(const auto* n = it->find("notes"))
						return elektronData::json::write(*n);
			return "none";
		};
		check(heldNow().find("\"ch\":1,\"note\":62") != std::string::npos, "midiHeld names the host's held note 62 on its channel 2 (" + heldNow() + ")");
		const auto heldBefore = count(published, "midiHeld");
		processor->addMidiEvent(synthLib::SMidiEvent(synthLib::MidiEventSource::Host, 0xb0, 123, 0));
		processor->addMidiEvent(synthLib::SMidiEvent(synthLib::MidiEventSource::Host, 0x81, 62, 0));
		for(int i = 0; i < 20 && heldNow() != "[]"; ++i)
			pump(50);
		check(heldNow() == "[]", "after all notes off and the note off of 62 no note is held (" + heldNow() + ")");
		check(count(published, "midiHeld") > heldBefore && count(published, "midiHeld") - heldBefore < 40, "a few midiHeld messages, not one per note");
		// a note off that never comes: a MIDI input changed, the host released the plug-in: every key let go
		const auto holdThen = [&](const std::function<void()>& _what, const std::string& _say)
		{
			processor->addMidiEvent(synthLib::SMidiEvent(synthLib::MidiEventSource::Host, 0x92, 70, 100));
			for(int i = 0; i < 20 && heldNow() == "[]"; ++i)
				pump(50);
			check(heldNow().find("70") != std::string::npos, _say + ": held first (" + heldNow() + ")");
			_what();
			for(int i = 0; i < 20 && heldNow() != "[]"; ++i)
				pump(50);
			check(heldNow() == "[]", _say + ": no note held after (" + heldNow() + ")");
		};
		holdThen([&] { processor->midiInputsChanged(); }, "a MIDI input changed");
		holdThen([&] { processor->releaseResources(); }, "the host released the plug-in");
		holdThen([&] { processor->processBlockStarted(64, true); }, "the host bypassed the plug-in");
		// HW MIDI: what comes in is the real machine's own MIDI OUT, never held by a player
		processor->getExternalMidi().set(true);
		processor->addMidiEvent(synthLib::SMidiEvent(synthLib::MidiEventSource::Host, 0x90, 72, 100));
		processor->addMidiEvent(synthLib::SMidiEvent(synthLib::MidiEventSource::Physical, 0x90, 73, 100));
		pump(300);
		check(heldNow() == "[]", "HW MIDI: the machine's own notes (host or port) are not held (" + heldNow() + ")");
		processor->getExternalMidi().set(false);
	}
	// 0.8 (WP3): the MIDI monitor counts what the notes above did, logs its line (at most every 10 s, here asked for
	// with a late clock), and the page gets the counts as midiStats
	{
		using namespace mdJucePlugin::midiMonitor;
		processor->addMidiEvent(synthLib::SMidiEvent(synthLib::MidiEventSource::Host, 0xb3, 7, 100));
		const auto c = processor->midiMonitorCounts();
		check(c.count(Direction::InHost, Type::Note) >= 5000 && c.count(Direction::InHost, Type::Cc) >= 2 && c.channel[0][3] >= 1,
			"the monitor counted the host's notes and CCs (" + std::to_string(c.count(Direction::InHost, Type::Note)) + " notes in)");
		check(c.total(Direction::InFirmware) > 0, "and what went on to the firmware (" + std::to_string(c.total(Direction::InFirmware)) + ")");
		processor->logMidiMonitor(1e12);
		const auto& line = processor->lastMidiLogLine();
		std::printf("  %s\n", line.c_str());
		check(line.rfind("midi: in host=", 0) == 0 && line.find(" out machine=") != std::string::npos && line.find(" dropped sched=") != std::string::npos,
			"the log line says in, out and dropped");
		for(int i = 0; i < 30 && count(published, "midiStats") == 0; ++i)
			pump(100);
		check(count(published, "midiStats") > 0, "the page is sent the counts (midiStats)");
	}
	// I-032 (0.8, WP9): the Mix page's meters: nothing is measured or sent until the page says mixMeters on; then mixLevels
	// comes (three pairs, the main one enabled by the host's buffer) about 25 times a second; off, it stops; a page that
	// starts again (ready) must say it again
	{
		check(!processor->mixMeterWanted() && count(published, "mixLevels") == 0, "before the page asks: the audio thread does not measure, no mixLevels");
		session->onPageMessage(*elektronData::json::parse(R"({"op":"mixMeters","id":31,"on":true})"));
		check(processor->mixMeterWanted(), "mixMeters on: the audio thread measures");
		for(int i = 0; i < 30 && count(published, "mixLevels") < 3; ++i)
			pump(50);
		check(count(published, "mixLevels") >= 3, "mixLevels flows (" + std::to_string(count(published, "mixLevels")) + " in the wait)");
		const Value* last = nullptr;
		for(auto it = published.rbegin(); it != published.rend() && !last; ++it)
			if(str(*it, "type") == "mixLevels")
				last = &*it;
		const auto* pairs = last ? last->find("pairs") : nullptr;
		const auto& arr = pairs && pairs->isArray() ? pairs->asArray() : std::vector<Value>{};
		bool shape = arr.size() == 3;
		for(const auto& p : arr)
		{
			const auto* on = p.find("on");
			const auto* clip = p.find("clip");
			const auto* peak = p.find("peak");
			const auto* rms = p.find("rms");
			shape = shape && on && on->isBool() && clip && clip->isBool() && peak && peak->isArray() && peak->asArray().size() == 2
				&& rms && rms->isArray() && rms->asArray().size() == 2 && peak->asArray()[0].asNumber() >= -96 && peak->asArray()[0].asNumber() <= 6;
		}
		check(shape, "each message: three pairs, each with on, clip, peak [L, R] and rms [L, R] in dBFS");
		check(shape && arr[0].find("on")->asBool(), "the main pair A/B is on (the host's buffer has it)");
		const auto* tracks = last ? last->find("tracks") : nullptr;
		if(processor->machineFacts().kind == mdJucePlugin::MachineFacts::Kind::Native)
			check(tracks && tracks->isArray() && tracks->asArray().size() == 16, "our own engine: a level for each of the 16 tracks");
		else
			check(!tracks, "no levels of tracks without our own engine");
		session->onPageMessage(*elektronData::json::parse(R"({"op":"mixMeters","id":32,"on":false})"));
		check(!processor->mixMeterWanted(), "mixMeters off: the audio thread stops measuring");
		pump(100);
		const auto after = count(published, "mixLevels");
		pump(300);
		check(count(published, "mixLevels") == after, "and no mixLevels follows");
		session->onPageMessage(*elektronData::json::parse(R"({"op":"mixMeters","id":33,"on":true})"));
		session->onPageMessage(*elektronData::json::parse(R"({"op":"ready"})"));
		check(!processor->mixMeterWanted(), "a page that starts again is not metered until it says so");
	}
	// B-030: the host's tempo reaches the page while the host is stopped (the LCD's TEMPO shows it)
	{
		double bpm = -1;
		for(int i = 0; i < 20 && bpm < 0; ++i)
		{
			for(const auto& m : published)
				if(str(m, "type") == "host")
					if(const auto* b = m.find("bpm"); b && b->isNumber())
						bpm = b->asNumber();
			if(bpm < 0)
				pump(100);
		}
		check(bpm == 72.0, "the host's tempo is published to the page while its transport is stopped (" + std::to_string(bpm) + ")");
	}
	// B-035: the host's audio calls reach the page (the start-up card) and the start-up log's line
	{
		double blocks = -1;
		for(int i = 0; i < 30 && blocks <= 0; ++i)
		{
			for(const auto& m : published)
				if(str(m, "type") == "audioRun")
					if(const auto* b = m.find("blocks"); b && b->isNumber())
						blocks = b->asNumber();
			if(blocks <= 0)
				pump(100);
		}
		check(blocks > 0, "the page is told the host runs the audio (audioRun, " + std::to_string(blocks) + " blocks)");
		const auto& boot = processor->bootDiagnostics();
		const auto line = mdJucePlugin::bootLine(boot.last(), boot.rate());
		std::printf("  %s\n", line.c_str());
		check(line.rfind("boot t=", 0) == 0 && line.find(" blocks=") != std::string::npos && line.find(" rom=none") != std::string::npos,
			"the start-up log's line says the blocks and that there is no ROM");
		mdJucePlugin::BootSample a, b;
		a.wallMs = 1000; a.blocks = 10; a.cycles = 0;
		b.wallMs = 2000; b.blocks = 182; b.cycles = md::g_ucClockHz / 2;
		const auto r = mdJucePlugin::BootRate::between(a, b);
		check(r.known && r.blocksPerSecond == 172 && r.realtime == 0.5, "a second's rates: 172 blocks, the machine at 0.5x real time");
	}
	// I-018: the CPU meter's reading reaches the page while the host runs the audio
	{
		std::string state;
		double load = -1;
		for(int i = 0; i < 20 && load < 0; ++i)
		{
			for(const auto& m : published)
				if(str(m, "type") == "cpuLoad")
				{
					state = str(m, "state");
					if(const auto* l = m.find("load"); l && l->isNumber())
						load = l->asNumber();
				}
			if(load < 0)
				pump(100);
		}
		check(state == "running" && load >= 0, "the page gets the CPU meter's reading (cpuLoad " + state + ", load " + std::to_string(load) + ")");
	}

	// The project the app was opened with is kept while there is no ROM (saving must not overwrite it
	// with our own engine's) and nothing is saved when there was none.
	const char kept[] = "the saved project, as the host gave it";
	{
		// Our own engine took the notes and the CCs above: what it keeps is saved with the project, comes back with it, and
		// leaves nothing in a project once it is as it starts new.
		{
			auto& desk = *processor->getDeskHost();
			// The notes above may only have queued a pattern (it waits for the end of a long factory one): a knob is an edit at once.
			if(!mm)
			{
				processor->addMidiEvent(synthLib::SMidiEvent(synthLib::MidiEventSource::Host, 0xb0, 8, 33));	// track 1's LEVEL
				pump(300);
			}
			const auto edited = desk.nativeContent();
			check(!edited.empty(), "the engine keeps what was played into it (" + std::to_string(edited.size()) + " bytes)");
			juce::MemoryBlock project;
			ap.getStateInformation(project);
			desk.setNativeContent({});
			check(desk.nativeContent().empty(), "a new engine has nothing to save");
			ap.setStateInformation(project.getData(), static_cast<int>(project.getSize()));
			check(desk.nativeContent() == edited, "the project brings the engine's content back");
			desk.setNativeContent({});
			std::vector<uint8_t> held;
			(void)desk.takeHeldState(held);
		}
		juce::MemoryBlock none;
		ap.getStateInformation(none);
		check(none.getSize() == 0, "no ROM and no project given: nothing to save");

		// The DAW's automation parameters are saved and restored without a ROM too (the pluginTester's
		// -automation-smoke in CI, which has no ROM): moved parameters make a project, a project given back
		// restores them, an unmoved session hands the same bytes back, and a later move rewrites only them.
		// Only in the plain run: moved parameters are edits the machine gets when its ROM arrives, and the
		// install run checks that a first boot leaves the kit clean.
		if(!install)
		{
			choiceInProject(*processor);
			std::vector<juce::AudioProcessorParameter*> params;
			for(auto* p : ap.getParameters())
				if(p->isAutomatable() && p->getNumSteps() >= 3 && params.size() < 8)
					params.push_back(p);
			check(params.size() == 8, "the plug-in exposes automatable parameters");
			const auto step = [](const juce::AudioProcessorParameter* _p, const int _n) { return static_cast<float>(_n) / static_cast<float>(_p->getNumSteps() - 1); };
			std::vector<float> expected;
			// our own engine keeps a moved parameter in its kit, once the audio has taken it there; and a value a project
			// load set is the parameter's own only after the message loop ran
			const auto taken = [&] { pump(600); };
			taken();
			for(size_t i = 0; i < params.size(); ++i)
			{
				params[i]->setValue(step(params[i], static_cast<int>(i) + 1));
				expected.push_back(params[i]->getValue());
			}
			taken();
			juce::MemoryBlock project;
			ap.getStateInformation(project);
			check(project.getSize() > 0, "no ROM, moved parameters: the plug-in's own state is saved");
			const auto restores = [&](const juce::MemoryBlock& _state, const std::vector<float>& _values)
			{
				for(auto* p : params)
					p->setValue(0.0f);
				taken();
				ap.setStateInformation(_state.getData(), static_cast<int>(_state.getSize()));
				const auto there = [&]
				{
					for(size_t i = 0; i < params.size(); ++i)
						if(std::abs(params[i]->getValue() - _values[i]) > 0.0001f)
							return false;
					return true;
				};
				// our own engine's values are in its content: the parameters follow its kit once it is read
				for(int i = 0; i < 60 && !there(); ++i)
					pump(50);
				if(!there())
					for(size_t i = 0; i < params.size(); ++i)
						std::printf("  %s: %.4f, wanted %.4f\n", params[i]->getName(40).toRawUTF8(), params[i]->getValue(), _values[i]);
				return there();
			};
			check(restores(project, expected), "no ROM: the project restores the automation parameters");
			{
				juce::MemoryBlock again;
				ap.getStateInformation(again);
				check(again == project, "no ROM, nothing moved: the held project is handed back byte for byte");
			}
			taken();
			params[0]->setValue(step(params[0], 2));
			expected[0] = params[0]->getValue();
			taken();
			juce::MemoryBlock moved;
			ap.getStateInformation(moved);
			check(moved.getSize() == project.getSize() && moved != project, "no ROM, a parameter moved: the held project with its automation rewritten");
			check(restores(moved, expected), "and that project restores the moved parameter");
			// Moved and saved at once, no audio in between (a host with its transport suspended, the pluginTester's smoke): the
			// engine has not taken them yet, the project has them all the same, and the engine takes them after the load.
			{
				std::vector<float> atOnce;
				for(size_t i = 0; i < params.size(); ++i)
				{
					params[i]->setValue(step(params[i], static_cast<int>(params.size() - i)));
					atOnce.push_back(params[i]->getValue());
				}
				juce::MemoryBlock quick;
				ap.getStateInformation(quick);
				for(auto* p : params)
					p->setValue(0.0f);
				ap.setStateInformation(quick.getData(), static_cast<int>(quick.getSize()));
				bool same = true;
				for(size_t i = 0; i < params.size(); ++i)
					same &= std::abs(params[i]->getValue() - atOnce[i]) <= 0.0001f;
				check(same, "moved and saved with no audio in between: the project restores the parameters at once");
				taken();
				juce::MemoryBlock later;
				ap.getStateInformation(later);
				const auto parsed = pluginLib::parseProject({static_cast<const uint8_t*>(later.getData()), static_cast<const uint8_t*>(later.getData()) + later.getSize()});
				check(parsed && !pluginLib::findChunk(parsed->chunks, pluginLib::fourCC("NATP")), "and the engine has them in its kit once the audio ran");
				check(restores(later, atOnce), "which the next project restores");
				ap.setStateInformation(moved.getData(), static_cast<int>(moved.getSize()));
				taken();
			}
			// The editor's setup ("MDSK") lives without a machine too.
			const std::string setupText = R"({"schema":"md-desk/setup","version":1,"knobCcs":[30,31,32,33,34,35,36,37]})";
			processor->getDeskHost()->setSetup(setupText);
			juce::MemoryBlock withSetup;
			ap.getStateInformation(withSetup);
			processor->getDeskHost()->setSetup({});
			ap.setStateInformation(withSetup.getData(), static_cast<int>(withSetup.getSize()));
			check(processor->getDeskHost()->setup() == setupText, "no ROM: the editor's setup is saved and restored with the held project");
			ap.setStateInformation(moved.getData(), static_cast<int>(moved.getSize()));
			check(processor->getDeskHost()->setup().empty(), "and a project without one starts from the default setup");
			// The plug-in's own settings too: the master volume and the sample rate conversion were lost with our own engine.
			{
				const auto mode = processor->getResamplerMode();
				const auto other = mode == synthLib::Resampler::Mode::Legacy ? synthLib::Resampler::Mode::MameHq : synthLib::Resampler::Mode::Legacy;
				processor->setOutputGain(0.25f);
				processor->setResamplerMode(other);
				juce::MemoryBlock quiet;
				ap.getStateInformation(quiet);
				processor->setOutputGain(1.0f);
				processor->setResamplerMode(mode);
				ap.setStateInformation(quiet.getData(), static_cast<int>(quiet.getSize()));
				check(std::abs(processor->getOutputGain() - 0.25f) < 0.0001f, "no ROM: the master volume is saved and restored with the project");
				check(processor->getResamplerMode() == other, "and the sample rate conversion");
				juce::MemoryBlock same;
				ap.getStateInformation(same);
				check(same == quiet, "and that project is handed back byte for byte");
				processor->setOutputGain(1.0f);
				processor->setResamplerMode(mode);
			}
		}

		ap.setStateInformation(kept, sizeof(kept));
		juce::MemoryBlock back;
		ap.getStateInformation(back);
		check(back.getSize() == sizeof(kept) && std::memcmp(back.getData(), kept, sizeof(kept)) == 0, "no ROM: saving hands back the project it was given");
	}

	if(install && session)
	{
		published.clear();
		// The preparations themselves, from the machine: the page also says "loading" while the processor changes our own
		// engine for the ROM machine, when a step of the desk falls into that moment.
		int preparations = 0;
		bool wasPreparing = false;
		const auto watch = [&](const int _ms)
		{
			pump(_ms);
			const bool is = preparing();
			preparations += is && !wasPreparing;
			wasPreparing = is;
		};
		session->installRom(juce::File(rom));
		check(count(published, "romInstall") >= 1, "the session answers the ROM with a romInstall message");
		bool okText = false;
		for(const auto& m : published)
			if(str(m, "type") == "romInstall")
			{
				const auto* ok = m.find("ok");
				okText = ok && ok->isBool() && ok->asBool();
			}
		check(okText, "the ROM is accepted");
		// The machine starts in place, without reopening the plug-in.
		for(int i = 0; i < 1500 && !running(); ++i)
			watch(40);
		check(!stand() && running(), "the machine boots with the installed ROM and takes MIDI");
		watch(500);
		{
			juce::MemoryBlock now;
			ap.getStateInformation(now);
			check(now.getSize() > sizeof(kept) && std::memcmp(now.getData(), kept, sizeof(kept)) != 0, "with the ROM the machine's own state is saved");
		}
		// Our own engine gives no machine state: the new machine must not try to restore one (the "state restore"
		// alert on a first run came from a stand-in's bare header being applied to the real device).
		std::string restoreError;
		bool restoreFailed = true;
		processor->getPlugin().withDeviceLocked([&](synthLib::Device* _d)
		{
			if(auto* d = dynamic_cast<md::Device*>(_d))
			{
				restoreError = d->projectStateRestoreError();
				restoreFailed = d->projectStateRestoreStatus() == md::Device::ProjectStateRestoreStatus::Failed;
			}
		});
		check(!restoreFailed && restoreError.empty(), "no state restore failed after the install ('" + restoreError + "')");
		// The first start in an empty data folder: a Machinedrum formats its sample flash and is started
		// again (B-003). The page sees that run as "loading" ("Preparing the Machinedrum…"), then one start.
		// The preparation ends: the machine moves on, and the factory cache is kept so the next start skips it.
		{
			const auto began = std::chrono::steady_clock::now();
			for(int i = 0; i < 1200 && !started(lifecycleOf(published)); ++i)
				watch(100);
			const auto life = lifecycleOf(published);
			const auto seq = lifecycleSequence(published);
			std::printf("  lifecycle after the install: %s (%.1f s after the machine took MIDI)\n", seq.c_str(),
				std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count());
			check(started(life), "the page's lifecycle moves on from the preparation ('" + life + "')");
			check(!preparing(), "the machine that runs is the started one, not the one being prepared");
			if(model == md::MachineModel::Machinedrum)
			{
				check(preparations == 1, "one preparation, not two (" + std::to_string(preparations) + ", '" + seq + "')");
				check(factoryCache.existsAsFile(), "the factory cache is kept, so the next start has no preparation");
			}
		}
		// The preparation machine can briefly report a clean kit before it is replaced. Wait for the
		// final machine to finish booting and read both kits before checking that they stay clean.
		std::string working;
		for(int i = 0; i < 1200
			&& (lifecycleOf(published) != "ready" || kitWorkingOf(published) != "clean"); ++i)
			pump(100);
		check(lifecycleOf(published) == "ready", "the final machine finishes booting before its kit is checked");
		pump(15000);
		working = kitWorkingOf(published);
		{
			std::string seq, last;
			for(const auto& m : published)
				if(str(m, "type") == "machine")
					if(const auto* doc = m.find("doc"))
						if(const auto* kit = doc->find("kit"))
						{
							const auto w = str(*kit, "working");
							if(w != last)
								seq += (seq.empty() ? "" : " > ") + w;
							last = w;
						}
			std::printf("  kit.working over time: %s\n", seq.c_str());
		}
		check(working == "clean", "the playing kit is not edited after the first boot (kit.working '" + working + "')");
		const auto life = lifecycleOf(published);
		check(life != "missing" && life != "loading" && !life.empty(), "the page's lifecycle moved on ('" + life + "')");
	}
	if(choice && session)
		engineChoice(*processor, *session, published, mm);
	if(manage && session)
	{
		const juce::File romFolder(juce::String::fromUTF8(processor->getPublicRomFolder().c_str()));
		const auto model2 = model;
		const auto lastOf = [&](const char* _type) -> const Value*
		{
			for(auto it = published.rbegin(); it != published.rend(); ++it)
				if(str(*it, "type") == _type)
					return &*it;
			return nullptr;
		};
		// LOAD ROM: which firmware runs
		published.clear();
		session->onPageMessage(*elektronData::json::parse(R"({"op":"romInfo","id":21})"));
		const auto* info = lastOf("romInfo");
		check(info && info->find("installed") && info->find("installed")->asBool() && info->find("inFolder") && info->find("inFolder")->asBool()
			&& !str(*info, "name").empty(), "romInfo names the installed image, in the editor's ROM folder");
		// ADD another copy of the image under a new name: it joins the first (nothing is deleted) and this instance runs it
		const auto origName = str(*info, "name");
		const auto origFile = romFolder.getChildFile(juce::String::fromUTF8(origName.c_str()));
		const auto other = juce::File::getSpecialLocation(juce::File::tempDirectory).getNonexistentChildFile("replacement-rom", ".bin");
		juce::File(rom).copyFileTo(other);
		published.clear();
		session->installRom(other);
		pump(300);
		other.deleteFile();
		const auto after = mdJucePlugin::romsInFolder(model2, romFolder);
		check(after.size() == 2 && origFile.existsAsFile(), "ADD keeps the earlier image and adds the new one (no file is deleted)");
		for(int i = 0; i < 1500 && !running(); ++i)
			pump(40);
		check(!stand() && running(), "the machine runs on the added image");
		check(processor->runningRomName().rfind("replacement-rom", 0) == 0 && processor->romChoice() == processor->runningRomName(), "this instance runs the image it was given");
		check(!preparing(), "the same firmware under a new name reuses the factory cache (no second preparation)");
		const auto addedName = processor->runningRomName();
		// the choice is saved with the project and a fresh instance's state names it
		{
			juce::MemoryBlock state;
			processor->getStateInformation(state);
			const auto* p = static_cast<const char*>(state.getData());
			check(state.getSize() > 0 && std::search(p, p + state.getSize(), addedName.begin(), addedName.end()) != p + state.getSize(),
				"the project state names the chosen image (chunk ROMC)");
		}
		// romInfo lists both images
		published.clear();
		session->onPageMessage(*elektronData::json::parse(R"({"op":"romInfo","id":25})"));
		const auto* both = lastOf("romInfo");
		check(both && both->find("roms") && both->find("roms")->asArray().size() == 2 && str(*both, "name") == addedName, "romInfo lists both images and names the one that runs");
		// USE the first image again
		published.clear();
		session->onPageMessage(*elektronData::json::parse(std::string(R"({"op":"useRom","id":26,"name":")") + origName + "\"}"));
		for(int i = 0; i < 1500 && (!running() || processor->runningRomName() != origName); ++i)
			pump(40);
		check(processor->runningRomName() == origName && processor->romChoice() == origName && !stand() && running(), "USE restarts the machine on the chosen image");
		published.clear();
		session->onPageMessage(*elektronData::json::parse(R"({"op":"useRom","id":27,"name":"no-such-file.bin"})"));
		bool useRefused = false;
		for(const auto& m : published)
			if(str(m, "type") == "result" && str(m, "op") == "useRom")
				useRefused = m.find("ok") && !m.find("ok")->asBool();
		check(useRefused && processor->runningRomName() == origName && origFile.existsAsFile(), "USE of a name that is not in the folder is refused and changes nothing");
		// REMOVE the added image: it moves to "removed", the machine goes on with the other one
		published.clear();
		session->onPageMessage(*elektronData::json::parse(std::string(R"({"op":"removeRom","id":28,"name":")") + addedName + "\"}"));
		for(int i = 0; i < 1500 && !running(); ++i)
			pump(40);
		const auto removedDir = romFolder.getChildFile(mdJucePlugin::g_removedFolder);
		check(mdJucePlugin::romsInFolder(model2, romFolder).size() == 1 && removedDir.getChildFile(juce::String::fromUTF8(addedName.c_str())).existsAsFile(),
			"REMOVE moves the image to the removed folder, it is not deleted");
		check(!stand() && running(), "and the machine goes on with the other image");
		// REMOVE the last one: the machine stops, our own engine plays
		published.clear();
		session->onPageMessage(*elektronData::json::parse(R"({"op":"removeRom","id":22})"));
		check(mdJucePlugin::romsInFolder(model2, romFolder).empty() && !origFile.existsAsFile(), "REMOVE of the last image takes it out of the ROM folder");
		check(juce::File(removedDir).findChildFiles(juce::File::findFiles, false, "*.bin").size() == 2, "and both images are still on the disk, in the removed folder");
		check(stand(), "and the machine stops: our own engine plays");
		bool okReply = false;
		for(const auto& m : published)
			if(str(m, "type") == "result" && str(m, "op") == "removeRom")
			{
				const auto* ok = m.find("ok");
				okReply = ok && ok->isBool() && ok->asBool();
			}
		check(okReply, "the page gets an ok result");
		for(int i = 0; i < 60 && lifecycleOf(published) != "ready"; ++i)
			pump(100);
		check(lifecycleOf(published) == "ready" && docOf(published)->find("capabilities") && str(*docOf(published)->find("capabilities"), "label") == "NATIVE ENGINE",
			"the page works on it again");
		published.clear();
		session->onPageMessage(*elektronData::json::parse(R"({"op":"romInfo","id":23})"));
		const auto* none = lastOf("romInfo");
		check(none && none->find("installed") && !none->find("installed")->asBool(), "romInfo says nothing is installed");
		published.clear();
		session->onPageMessage(*elektronData::json::parse(R"({"op":"removeRom","id":24})"));
		bool refused = false;
		for(const auto& m : published)
			if(str(m, "type") == "result" && str(m, "op") == "removeRom")
			{
				const auto* ok = m.find("ok");
				refused = ok && ok->isBool() && !ok->asBool();
			}
		check(refused, "REMOVE with nothing installed is refused with a text");

		// The ROM again from the start-up card after a REMOVE: the machine starts in place, without a
		// preparation (the factory cache from the first start is still in the data folder), and the page
		// leaves the card.
		published.clear();
		session->installRom(juce::File(rom));
		for(int i = 0; i < 1500 && !running(); ++i)
			pump(40);
		check(!stand() && running(), "REMOVE, then the ROM again: the machine runs");
		check(!preparing(), "and it is not prepared again");
		for(int i = 0; i < 300 && !started(lifecycleOf(published)); ++i)
			pump(100);
		check(started(lifecycleOf(published)), "and the page leaves the start-up card ('" + lifecycleSequence(published) + "')");
	}
	else if(!install)
	{
		// A wrong file: refused inside the page's card (a romInstall message with ok false), nothing installed.
		published.clear();
		const auto bad = juce::File::createTempFile(".bin");
		bad.replaceWithData("abc", 3);
		if(session)
			session->installRom(bad);
		bad.deleteFile();
		bool refused = false;
		for(const auto& m : published)
			if(str(m, "type") == "romInstall")
			{
				const auto* ok = m.find("ok");
				refused = ok && ok->isBool() && !ok->asBool() && !str(m, "text").empty();
			}
		check(refused, "a wrong file is refused with a text for the card");
		check(stand(), "and our own engine plays on");
	}

	run = false;
	audio.join();
	if(session)
		session->detach();
	ap.releaseResources();
	processor.reset();
	root.deleteRecursively();
	std::printf("mdSessionNoRomTest %s%s: %s\n", mm ? "mm" : "md", manage ? " manage" : choice ? " choice" : install ? " install" : "", g_failures ? "FAIL" : "PASS");
	return g_failures ? 1 : 0;
}
