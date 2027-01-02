// The Monomachine editor's desk and our own engine together, as the browser version connects them (webDesk, webMachine), but
// compiled for this computer: what the page says on one side, what the page is told and what is heard on the other. For T7-T16
// (elektronData/mmLayers.h), which only this pair has.
#include "webDesk.h"
#include "webMachine.h"

#include "elektronData/json.h"
#include "elektronData/mdClick.h"
#include "elektronData/mdJson.h"
#include "elektronData/mdKit.h"
#include "elektronData/mdMachines.h"
#include "elektronData/mdPattern.h"
#include "elektronData/mmJson.h"
#include "elektronData/mmLayers.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <map>

using namespace mdmmWeb;
namespace ed = elektronData;
using ed::json::Value;

namespace
{
	int g_failures = 0;
	void check(const bool _ok, const std::string& _what)
	{
		std::printf("  %s %s\n", _ok ? "ok  " : "FAIL", _what.c_str());
		g_failures += !_ok;
	}

	class Rig
	{
	public:
		explicit Rig(const bool _mono = true) : m_machine(Machine::create(_mono)), m_desk(DeskHost::create(_mono)) { page(R"([{"op":"ready"}])"); }

		void page(const std::string& _batch) { m_desk->fromPage(_batch); }
		// One command, then the time it needs; its errors, empty when it was taken.
		std::string say(const std::string& _command, const double _ms = 400)
		{
			m_errors.clear();
			page("[" + _command + "]");
			run(_ms);
			return m_errors;
		}
		void run(const double _ms)
		{
			for(double t = 0; t < _ms; t += 128 * 1000.0 / 44100)
			{
				std::array<std::array<float, 128>, Machine::g_outputs> out{};
				std::array<float*, Machine::g_outputs> o{};
				for(size_t i = 0; i < out.size(); ++i)
					o[i] = out[i].data();
				const std::array<const float*, 2> in{};
				m_machine->render(in.data(), o.data(), 128);
				for(const auto& c : out)
					for(const float s : c)
						m_peak = std::max(m_peak, std::fabs(s));
				m_now += 128 * 1000.0 / 44100;
				if(++m_block % 4)
					continue;
				for(const auto& p : m_machine->take(true))
					m_desk->fromMachine(p.data(), p.size());
				m_desk->step(m_now);
				for(const auto& m : m_desk->take())
				{
					if(m[0] == DeskHost::g_machine)
						m_machine->receive(m.data() + 1, m.size() - 1);
					else if(m[0] == DeskHost::g_page)
						hear(std::string(m.begin() + 1, m.end()));
					else if(m[0] == DeskHost::g_file)
						m_file = m;
				}
			}
		}
		void fromElsewhere(Bytes _message)
		{
			_message.insert(_message.begin(), toMachine::Midi);
			m_machine->receive(_message.data(), _message.size());
		}
		void packet(const Bytes& _p) { m_machine->receive(_p.data(), _p.size()); }
		float peak(const double _ms)
		{
			m_peak = 0;
			run(_ms);
			return m_peak;
		}
		const Value* doc(const std::string& _type, const int _slot = -1) const
		{
			const auto it = m_docs.find({_type, _slot});
			return it == m_docs.end() ? nullptr : &it->second;
		}
		std::string types() const
		{
			std::string t;
			for(const auto& [k, v] : m_docs)
				t += k.first + " " + std::to_string(k.second) + ", ";
			return t;
		}
		void sample(const int _slot, const std::string& _name, const Bytes& _wav) { m_desk->openFile("sample", _slot, _name, _wav); }
		Bytes m_file;
		std::string m_note;		// what the last command's result said

	private:
		void hear(const std::string& _text)
		{
			const auto list = ed::json::parse(_text);
			if(!list)
				return;
			for(const auto& m : list->asArray())
			{
				const auto* type = m.find("type");
				const auto* slot = m.find("slot");
				if(!type || !type->isString())
					continue;
				if(const auto* e = m.find("errors"); e && e->isArray())
					for(const auto& x : e->asArray())
						m_errors += x.asString() + "; ";
				if(const auto* n = m.find("note"); n && n->isString())
					m_note = n->asString();
				const auto* kind = m.find("kind");
				m_docs[{kind && kind->isString() ? kind->asString() : type->asString(), slot && slot->isNumber() ? static_cast<int>(slot->asNumber()) : -1}] = m;
			}
		}

		std::unique_ptr<Machine> m_machine;
		std::unique_ptr<DeskHost> m_desk;
		std::map<std::pair<std::string, int>, Value> m_docs;
		std::string m_errors;
		double m_now = 0;
		uint32_t m_block = 0;
		float m_peak = 0;
	};
}

namespace
{
	// The documents the page holds, read back as documents
	template<typename Doc, typename Read> Doc held(const Rig& _rig, const char* _kind, const int _slot, const Read& _read)
	{
		const auto* m = _rig.doc(_kind, _slot);
		const auto* d = m ? m->find("doc") : nullptr;
		std::vector<std::string> errors;
		auto doc = d ? _read(*d, errors) : std::nullopt;
		return doc ? *doc : Doc{};
	}
	ed::MmPattern pattern(const Rig& _rig) { return held<ed::MmPattern>(_rig, "pattern", 0, [](const Value& _v, auto& _e) { return ed::mmPatternFromJson(_v, _e); }); }
	ed::MmSong song(const Rig& _rig) { return held<ed::MmSong>(_rig, "song", 0, [](const Value& _v, auto& _e) { return ed::mmSongFromJson(_v, _e); }); }
	ed::MmKit working(const Rig& _rig) { return held<ed::MmKit>(_rig, "workingKit", 0, [](const Value& _v, auto& _e) { return ed::mmKitFromJson(_v, _e); }); }
	ed::MmKit kit(const Rig& _rig, const int _slot) { return held<ed::MmKit>(_rig, "kit", _slot, [](const Value& _v, auto& _e) { return ed::mmKitFromJson(_v, _e); }); }

	const Value* member(const Value* _v, std::initializer_list<const char*> _path)
	{
		for(const auto* k : _path)
			_v = _v ? _v->find(k) : nullptr;
		return _v;
	}
	int number(const Value* _v) { return _v && _v->isNumber() ? static_cast<int>(_v->asNumber()) : -1; }

	void moreTracks(Rig& _r)
	{
		const auto took = [&](const std::string& _command, const std::string& _what, const double _ms = 400)
		{
			const auto e = _r.say(_command, _ms);
			check(e.empty(), _what + (e.empty() ? "" : ": " + e));
		};
		check(pattern(_r).more.size() == ed::g_mmLayers && working(_r).more.size() == ed::g_mmKitLayers && kit(_r, 0).more.size() == ed::g_mmKitLayers,
			"the page's documents have T7-T16");
		took(R"({"op":"clearPattern","p":0})", "the pattern is cleared");
		took(R"({"op":"length","p":0,"v":16})", "16 steps");
		took(R"({"op":"step","p":0,"t":12,"s":0,"v":{"n":[60],"a":true,"f":true,"l":true}})", "a step on T7");
		took(R"({"op":"step","p":0,"t":21,"s":4,"v":{"n":[48,52,55],"a":true,"f":true,"l":true}})", "a chord on T16", 1500);
		auto p = pattern(_r);
		check(p.more[0].notes[0][0] == 60 && p.more[1].notes[3][4] == 48 && p.more[1].chordNoteCount == 2, "the machine read both back");
		took(R"({"op":"machine","k":0,"t":21,"model":4,"keepFx":false})", "T16 gets a machine");
		took(R"({"op":"param","k":0,"t":21,"page":1,"i":6,"v":101})", "a value of T16");
		took(R"({"op":"level","k":0,"t":12,"v":77})", "T7's level");
		took(R"({"op":"route","k":0,"t":12,"out":2})", "T7's outputs");
		took(R"({"op":"assign","k":0,"t":12,"src":4,"row":0,"page":1,"dest":2,"add":5})", "an ASSIGN row of T7 (by a dump)", 1500);
		_r.run(1500);
		const auto k = working(_r);
		check(k.more[1].machines[3] == 4 && k.more[1].tracks[3].pages[1][6] == 101 && k.more[0].levels[0] == 77
			&& ed::mmRoutingOutputs(k.more[0].routing[0]) == 2 && k.more[0].assignAdd[0][8] == 5, "the kit that plays has them all, from the machine");
		took(R"({"op":"play"})", "PLAY", 100);
		check(_r.peak(1500) > 0.01f, "T7 and T16 are heard");
		for(const char* t : {"12", "21"})
			took(std::string(R"({"op":"mute","t":)") + t + R"(,"on":true})", std::string("mute ") + t);
		_r.run(2500);
		check(number(member(_r.doc("machine"), {"doc", "mutes", "more"})) == 0x201, "the page is told both mutes");
		check(_r.peak(1000) < 0.01f, "muted, the pattern is silent: " + std::to_string(_r.peak(500)));
		took(R"({"op":"mute","t":21,"on":false})", "T16 back");
		check(_r.peak(1500) > 0.01f, "and heard");
		took(R"({"op":"stop"})", "STOP");
		took(R"({"op":"stop"})", "STOP");
		_r.run(1500);
		took(R"({"op":"noteOn","t":14,"vel":100,"pitch":0})", "a key of T9", 0);
		check(_r.peak(400) > 0.001f, "T9 sounds");
		took(R"({"op":"noteOff","t":14})", "let go", 1500);
		took(R"({"op":"lock","p":0,"t":21,"page":2,"i":0,"s":4,"v":33})", "a lock on T16");
		took(R"({"op":"copySteps","p":0,"t":21,"from":0,"to":8})", "copy T16's steps");
		took(R"({"op":"pasteSteps","p":0,"t":13,"from":8})", "paste them on T8", 1500);
		p = pattern(_r);
		check(p.more[0].notes[1][12] == 48 && ed::mmLockParams(p.more[0]).size() == 1, "with the chord's first note and the lock");
		took(R"({"op":"trackCopy","p":0,"k":0,"t":21,"what":["notes","locks","sound"]})", "copy the track T16");
		took(R"({"op":"trackPaste","p":0,"k":0,"to":[0,12],"what":["notes","locks","sound"]})", "paste it on T1 and T7", 1500);
		check(working(_r).machines[0] == 4 && working(_r).more[0].machines[0] == 4 && pattern(_r).notes[0][4] == 48, "both have its sound and steps");
		took(R"({"op":"undo"})", "undo", 1500);
		check(working(_r).more[0].machines[0] != 4 && pattern(_r).notes[0][4] != 48, "undone");
		took(R"({"op":"rotate","p":0,"t":12,"by":2})", "rotate T7", 1500);
		check(pattern(_r).more[0].notes[0][2] == 60, "rotated");
		took(R"({"op":"doublePattern","p":0})", "double the pattern", 1500);
		p = pattern(_r);
		check(p.length == 32 && p.more[0].notes[0][18] == 60, "T7's steps doubled too");
		auto row = ed::json::write(member(_r.doc("song", 0), {"doc", "rows"})->asArray()[0]);
		const std::string end = R"("kind":"end","pattern":255)";
		row.replace(row.find(end), end.size(), R"("kind":"pattern","pattern":0)");
		row.replace(row.find(R"("length":0)"), 10, R"("length":16)");
		took(R"({"op":"rowInsert","s":0,"i":0,"row":)" + row + "}", "a song row", 2000);
		row.back() = ',';
		took(R"({"op":"rowSet","s":0,"i":0,"row":)" + row + R"("more":[{"mutes":1,"trackTranspose":[3,0,0,0,0,0]},{"mutes":8,"trackTranspose":[0,0,0,-5,0,0]}]}})",
			"its mutes and transposes of T7-T16", 2000);
		row.back() = '}';
		took(R"({"op":"rowSet","s":0,"i":0,"row":)" + row + "}", "the row again, without a word about them", 2000);
		const auto sg = song(_r);
		check(sg.more.size() == 2 && sg.more[0].rows[0].bytes[ed::mmSongRow::g_mutes] == 1 && static_cast<int8_t>(sg.more[1].rows[0].bytes[ed::mmSongRow::g_trackTranspose + 3]) == -5,
			"the machine has the row");
		took(R"({"op":"saveKit"})", "SAVE KIT", 1500);
		check(kit(_r, 0).more[1].machines[3] == 4 && kit(_r, 0).more[0].levels[0] == 77, "the stored kit has T7-T16");
		took(R"({"op":"kitCopy","k":0})", "copy the kit");
		took(R"({"op":"kitPaste","k":90,"force":true})", "paste it", 1500);
		check(kit(_r, 90).more.size() == ed::g_mmKitLayers && kit(_r, 90).more[1].machines[3] == 4, "the other slot has them");
		// the machine's own dumps, asked for by an import or the plug-in's parameters, don't make the page forget T7-T16
		_r.fromElsewhere({0xf0, 0, 0x20, 0x3c, 3, 0, 0x53, 0, 0xf7});
		_r.run(500);
		check(kit(_r, 0).more[1].machines[3] == 4, "a dump of the six tracks for somebody else changes nothing");
		auto six = kit(_r, 91);
		six.levels[2] = 99;
		_r.fromElsewhere(ed::encodeMmKit(six));
		_r.fromElsewhere({0xf0, 0, 0x20, 0x3c, 3, 0, 0x53, 91, 0xf7});
		_r.run(1500);
		check(kit(_r, 91).levels[2] == 99, "an import's kit, read back as the machine has it: the page shows what the slot holds now");
		took(R"({"op":"syxExport"})", "export a .syx");
		const auto* left = member(_r.doc("syxExport"), {"leftOut"});
		check(left && left->asString().find("7-16") != std::string::npos, "the page is told what it leaves out: " + (left ? left->asString() : ""));
		took(R"({"op":"patClear","p":0,"force":true})", "clear the pattern slot", 1500);
		check(!ed::mmUsesLayers(pattern(_r)), "nothing is left on T7-T16");
		check(!_r.say(R"({"op":"level","k":0,"t":7,"v":1})").empty(), "a MIDI track has no level");
	}
}

namespace
{
	// An edit right before or after LOAD KIT and SAVE KIT, also while the edit still waits for its turn: both stay, and the
	// pattern keeps the new kit when it comes back.
	// PLAY plays the song the page shows: a new one, and one whose row changed 0.2 s before
	void songs(Rig& _r)
	{
		const auto took = [&](const std::string& _command, const double _ms = 400)
		{
			const auto e = _r.say(_command, _ms);
			check(e.empty(), "taken: " + _command.substr(0, 60) + " " + e);
		};
		const auto field = [&](std::initializer_list<const char*> _path) { return number(member(_r.doc("machine"), _path)); };
		took(R"({"op":"stop"})");
		took(R"({"op":"stop"})", 1500);
		for(const int p : {40, 41})
		{
			took(R"({"op":"clearPattern","p":)" + std::to_string(p) + "}");
			took(R"({"op":"length","p":)" + std::to_string(p) + R"(,"v":16})", 1500);
		}
		took(R"({"op":"step","p":40,"t":0,"s":0,"v":{"n":[60],"a":true,"f":true,"l":true}})", 1500);
		took(R"({"op":"loadSong","s":7})", 1500);
		took(R"({"op":"seqMode","song":true})", 1000);
		const auto end = ed::json::write(member(_r.doc("song", 7), {"doc", "rows"})->asArray()[0]);
		const auto row = [&](const int _pattern)
		{
			auto r = end;
			const std::string kind = R"("kind":"end","pattern":255)";
			r.replace(r.find(kind), kind.size(), R"("kind":"pattern","pattern":)" + std::to_string(_pattern));
			return r.replace(r.find(R"("length":0)"), 10, R"("length":16)");
		};
		took(R"({"op":"rowInsert","s":7,"i":0,"row":)" + row(41) + "}", 0);
		took(R"({"op":"play"})", 1000);
		check(field({"doc", "pattern", "current"}) == 41, "a new song plays at the first PLAY, pattern "
			+ std::to_string(field({"doc", "pattern", "current"})));
		took(R"({"op":"stop"})", 200);
		took(R"({"op":"stop"})", 1500);
		took(R"({"op":"rowSet","s":7,"i":0,"row":)" + row(40) + "}", 200);
		took(R"({"op":"play"})", 60);
		_r.run(300);
		check(field({"doc", "pattern", "current"}) == 40, "the changed row plays 0.2 s after the change");
		took(R"({"op":"rowInsert","s":7,"i":1,"row":)" + row(41) + "}", 3000);	// the desk hears of the pattern up to 1 s after the row began
		check(field({"doc", "pattern", "current"}) == 41, "a row added while it plays follows");
		took(R"({"op":"playFrom","i":0})", 600);
		check(!_r.doc("ask") && field({"doc", "pattern", "current"}) == 40, "play from the first row, while it plays, without a question");
		took(R"({"op":"stop"})");
		took(R"({"op":"playFrom","i":1})", 600);
		check(!_r.doc("ask") && field({"doc", "pattern", "current"}) == 41, "and from the second, stopped");
		took(R"({"op":"stop"})");
		took(R"({"op":"stop"})");
		took(R"({"op":"seqMode","song":false})", 1000);
	}

	// Chords on the tracks that are free (mmVoices.h): the count before POLY, and the others play on
	void chords(Rig& _r)
	{
		const auto took = [&](const std::string& _command, const double _ms = 400)
		{
			const auto e = _r.say(_command, _ms);
			check(e.empty(), "taken: " + _command.substr(0, 60) + " " + e);
		};
		const auto field = [&](const char* _what) { return number(member(_r.doc("machine"), {"doc", _what})); };
		const auto step = [&](const int _t) { took(R"({"op":"step","p":44,"t":)" + std::to_string(_t) + R"(,"s":0,"v":{"n":[60],"a":true,"f":true,"l":true}})"); };
		took(R"({"op":"clearPattern","p":44})");
		took(R"({"op":"length","p":44,"v":16})", 1500);
		took(R"({"op":"select","p":44})", 2000);
		step(1);
		took(R"({"op":"poly","on":true,"t":0})", 1500);
		check(field("polyVoices") == 6, "six notes on an empty pattern, " + std::to_string(field("polyVoices")));
		const auto before = ed::json::write(ed::mmKitToJson(working(_r)));
		took(R"({"op":"play"})", 500);
		check(_r.peak(2500) > 0.01f, "with chords on, T2 plays on");
		took(R"({"op":"mixMeters","on":true})", 100);
		std::vector<double> most(16, -96);
		for(int i = 0; i < 100; ++i)
		{
			_r.run(40);
			const auto* m = _r.doc("mixLevels");
			const auto* tracks = m ? m->find("tracks") : nullptr;
			for(size_t t = 0; tracks && t < tracks->asArray().size(); ++t)
				most[t] = std::max(most[t], tracks->asArray()[t].asNumber());
		}
		check(most[1] > -40 && most[0] < -60 && most[7] < -60, "Mix has a level for T2 alone, " + std::to_string(most[1]) + " dB");
		took(R"({"op":"mixMeters","on":false})");
		took(R"({"op":"stop"})");
		took(R"({"op":"stop"})", 1500);
		took(R"({"op":"noteOn","t":0,"vel":100,"pitch":0})", 0);
		took(R"({"op":"noteOn","t":0,"vel":100,"pitch":4})", 0);
		took(R"({"op":"noteOn","t":0,"vel":100,"pitch":7})", 0);
		check(_r.peak(400) > 0.001f, "a chord sounds");
		for(const char* n : {"0", "4", "7"})
			took(std::string(R"({"op":"noteOff","t":0,"pitch":)") + n + "}", 0);
		_r.run(2000);
		check(ed::json::write(ed::mmKitToJson(working(_r))) == before, "the borrowed tracks keep their sounds in the kit");
		for(const int t : {2, 3, 4, 5, 12, 13, 14, 15, 16, 17, 18, 19})
			step(t);
		_r.run(1500);
		check(field("polyVoices") == 3, "three notes with two free tracks, " + std::to_string(field("polyVoices")));
		step(20);
		step(21);
		_r.run(1500);
		check(field("polyVoices") == 1, "one with none, " + std::to_string(field("polyVoices")));
		took(R"({"op":"poly","on":false})", 1000);
	}

	// EXTRA EFFECTS off: the editor shows a Monomachine, hears one, says what the kit has more, and changes nothing in it
	void extras(Rig& _r)
	{
		const auto took = [&](const std::string& _command, const double _ms = 400)
		{
			const auto e = _r.say(_command, _ms);
			check(e.empty(), "taken: " + _command.substr(0, 60) + " " + e);
		};
		const auto value = [&](const char* _what)
		{
			const auto* v = member(_r.doc("machine"), {"doc", "capabilities", "values", _what});
			return v && v->isString() ? v->asString() : std::string();
		};
		const auto kit = [&] { return ed::json::write(ed::mmKitToJson(working(_r))); };
		const auto levels = [&]
		{
			took(R"({"op":"mixMeters","on":true})", 100);
			took(R"({"op":"play"})", 0);
			std::vector<double> most(16, -96);
			for(int i = 0; i < 60; ++i)
			{
				_r.run(40);
				const auto* m = _r.doc("mixLevels");
				const auto* tracks = m ? m->find("tracks") : nullptr;
				for(size_t t = 0; tracks && t < tracks->asArray().size(); ++t)
					most[t] = std::max(most[t], tracks->asArray()[t].asNumber());
			}
			took(R"({"op":"stop"})");
			took(R"({"op":"stop"})", 1500);
			took(R"({"op":"mixMeters","on":false})");
			return most;
		};
		const auto k = std::to_string(number(member(_r.doc("machine"), {"doc", "kit", "current"})));
		took(R"({"op":"clearPattern","p":44})", 1000);
		for(const int t : {0, 12})
			took(R"({"op":"step","p":44,"t":)" + std::to_string(t) + R"(,"s":0,"v":{"n":[60],"a":true,"f":true,"l":true}})");
		took(R"({"op":"param","k":)" + k + R"(,"t":24,"page":7,"i":0,"v":1})");
		took(R"({"op":"param","k":)" + k + R"(,"t":26,"page":7,"i":6,"v":50})");
		took(R"({"op":"modSet","doc":{"schema":"mm-desk/modulators","version":1,"sources":[{"id":"l1","kind":"lfo"}],"links":[{"source":"l1","track":1,"param":9}]}})", 1000);
		check(value("extras") == "on" && value("tracks") == "16" && value("extrasUsed").empty(), "extra effects are on by themselves");
		const auto lfo = [&] { const auto* const m = _r.doc("mod"); return m ? ed::json::write(*m) : std::string(); };
		auto was = lfo();
		auto most = levels();
		check(most[6] > -60, "T7 plays, " + std::to_string(most[6]) + " dB");
		check(lfo() != was, "the app LFO runs");
		const auto mine = kit();
		took(R"({"op":"extras","on":false})", 1000);
		was = lfo();
		check(value("extras") == "off" && value("tracks") == "6", "off: a Monomachine's six tracks");
		check(value("extrasUsed") == "sound B or effects on T1, T3; notes on T7", "it says what is in use: " + value("extrasUsed"));
		most = levels();
		check(most[0] > -60 && most[6] < -90, "T1 plays, T7 does not, " + std::to_string(most[0]) + ", " + std::to_string(most[6]) + " dB");
		check(kit() == mine && lfo() == was, "nothing in the kit has changed, and the app LFO rested");
		took(R"({"op":"extras","on":true})", 1000);
		most = levels();
		check(value("tracks") == "16" && value("extrasUsed").empty() && most[6] > -60, "on again: everything is back");
		took(R"({"op":"modSet","doc":{"schema":"mm-desk/modulators","version":1,"sources":[],"links":[]}})");
	}

	void kitAndEdits(Rig& _r)
	{
		const auto at = [&](const uint8_t _p) { return held<ed::MmPattern>(_r, "pattern", _p, [](const Value& _v, auto& _e) { return ed::mmPatternFromJson(_v, _e); }); };
		const auto now = [&](const char* _what) { return number(member(_r.doc("machine"), {"doc", _what, "current"})); };
		const auto say = [&](const std::string& _command, const double _ms)
		{
			const auto e = _r.say(_command, _ms);
			check(e.empty(), "taken: " + _command.substr(0, 40) + " " + e);
		};
		int p = 70;
		for(const double gap : {0.0, 60.0, 300.0, 900.0})
		{
			const auto slot = std::to_string(++p);
			const auto step = [&](const int _s) { say(R"({"op":"step","p":)" + slot + R"(,"t":0,"s":)" + std::to_string(_s) + R"(,"v":{"n":[60],"a":true,"f":true,"l":true}})", gap); };
			const auto good = [&](const int _kit, const uint64_t _steps, const std::string& _what)
			{
				bool kept = true;
				for(int i = 0; i < 20; ++i)
				{
					_r.run(100);
					kept = kept && at(static_cast<uint8_t>(p)).amp[0] == _steps && at(static_cast<uint8_t>(p)).kit == _kit;
				}
				check(kept, _what + " " + std::to_string(static_cast<int>(gap)) + " ms: the page keeps both");
				say(R"({"op":"select","p":0})", 800);
				say(R"({"op":"select","p":)" + slot + "}", 800);
				const auto d = at(static_cast<uint8_t>(p));
				check(d.kit == _kit && d.amp[0] == _steps && now("kit") == _kit && now("pattern") == p, _what + ": the pattern comes back with its kit and its steps");
			};
			say(R"({"op":"select","p":)" + slot + "}", 800);
			step(1);
			say(R"({"op":"loadKit","k":30,"force":true})", gap);
			step(5);
			good(30, 0x22, "LOAD KIT");
			step(9);
			say(R"({"op":"saveKit","k":)" + std::to_string(100 + p - 70) + R"(,"force":true})", gap);
			good(100 + p - 70, 0x222, "SAVE KIT");
		}
	}
}

namespace
{
	Bytes wav(const size_t _frames)
	{
		const auto put = [](Bytes& _b, const uint32_t _v, const size_t _n) { for(size_t i = 0; i < _n; ++i) _b.push_back(static_cast<uint8_t>(_v >> (8 * i))); };
		const auto text = [](Bytes& _b, const char* _t) { _b.insert(_b.end(), _t, _t + 4); };
		Bytes b;
		text(b, "RIFF"); put(b, static_cast<uint32_t>(36 + _frames * 2), 4); text(b, "WAVE");
		text(b, "fmt "); put(b, 16, 4); put(b, 1, 2); put(b, 1, 2); put(b, 44100, 4); put(b, 88200, 4); put(b, 2, 2); put(b, 16, 2);
		text(b, "data"); put(b, static_cast<uint32_t>(_frames * 2), 4);
		for(size_t i = 0; i < _frames; ++i)
			put(b, static_cast<uint16_t>(static_cast<int16_t>(12000 * std::sin(static_cast<double>(i) * 0.06))), 2);
		return b;
	}

	// The Machinedrum: an own sample loads soon and plays in full on a track that had another machine; a song's tempo
	// is on the page while and after it plays, and a tempo set by hand goes out also when it is the one from before.
	void machinedrum()
	{
		Rig r(false);
		r.run(14000);
		const auto took = [&](const std::string& _command, const double _ms = 400)
		{
			const auto e = r.say(_command, _ms);
			check(e.empty(), "taken: " + _command.substr(0, 50) + " " + e);
		};
		const auto current = [&](const char* _what) { return std::to_string(number(member(r.doc("machine"), {"doc", _what, "current"}))); };
		const auto kit = current("kit");
		// a new beat is heard: the empty pattern's empty kit gets the sounds that played, while it plays and stopped
		for(const int p : {20, 21})
		{
			if(p == 21)
				took(R"({"op":"play"})", 500);
			took(R"({"op":"select","p":)" + std::to_string(p) + "}", 12);
			bool edited = false;
			for(int i = 0; i < 250; ++i)
			{
				r.run(12);
				const auto* w = member(r.doc("machine"), {"doc", "kit", "working"});
				edited = edited || !w || w->asString() == "edited";
			}
			check(!edited, "a kit that just came is not called edited");
			took(R"({"op":"stop"})", 300);
			const auto* k = member(r.doc("kit", p), {"doc", "tracks"});
			check(current("pattern") == std::to_string(p) && current("kit") == std::to_string(p) && k && k->asArray()[0].find("machine")->asString() == "TRX-BD",
				"a new pattern has the kit that played, in its own slot, also on the page");
			took(R"({"op":"trig","p":)" + std::to_string(p) + R"(,"t":0,"s":0,"on":true})", 1500);
			took(R"({"op":"play"})", 100);
			check(r.peak(1500) > 0.01f, "and its first step is heard");
			took(R"({"op":"stop"})", 2000);
		}
		// and so do all empty patterns of a chain, not only the first
		const auto machineOf = [&](const int _kit)
		{
			const auto* k = member(r.doc("kit", _kit), {"doc", "tracks"});
			return k ? k->asArray()[0].find("machine")->asString() : std::string("none");
		};
		took(R"({"op":"chain","patterns":[24,25,26]})", 3000);
		took(R"({"op":"play"})", 9000);
		took(R"({"op":"stop"})", 300);
		took(R"({"op":"stop"})", 2000);
		for(const int k : {24, 25, 26})
			check(machineOf(k) == "TRX-BD", "a chain's new pattern " + std::to_string(k) + " has the kit that played: " + machineOf(k));
		took(R"({"op":"select","p":0,"force":true})", 1500);
		r.sample(47, "own.wav", wav(44100));
		double ms = 0;
		const auto empty = [&]
		{
			const auto* rom = member(r.doc("samples"), {"doc", "rom"});
			const auto* e = rom && rom->isArray() && rom->asArray().size() > 47 ? rom->asArray()[47].find("empty") : nullptr;
			return !e || e->asBool();
		};
		for(; ms < 20000 && empty(); ms += 50)
			r.run(50);
		check(ms < 1500, "a sample of one second is in its slot after " + std::to_string(static_cast<int>(ms)) + " ms");
		took(R"({"op":"param","k":)" + kit + R"(,"t":10,"i":1,"v":3})");
		took(R"({"op":"machine","k":)" + kit + R"(,"t":10,"model":)" + std::to_string(*ed::mdMachineModel("ROM-48")) + "}", 1000);
		took(R"({"op":"noteOn","t":10,"pitch":0,"vel":127})", 100);
		r.run(500);
		check(r.peak(200) > 0.01f, "the sample still sounds after 0.6 s");
		r.run(1500);

		const auto tempo = [&] { const auto* v = member(r.doc("global", 0), {"doc", "tempo"}); return v && v->isNumber() ? v->asNumber() : 0.0; };
		took(R"({"op":"tempo","bpm":125})", 1500);
		const auto s = current("song");
		took(R"({"op":"rowInsert","s":)" + s + R"(,"i":0,"row":{"kind":"pattern","pattern":0,"repeats":0,"start":0,"end":16,"tempo":100,"mutes":[]}})", 1500);
		took(R"({"op":"seqMode","song":true})", 1000);
		took(R"({"op":"play"})", 1000);
		check(tempo() == 100, "the song's tempo is on the page, " + std::to_string(tempo()));
		took(R"({"op":"stop"})", 500);
		took(R"({"op":"seqMode","song":false})", 1500);
		check(tempo() == 100, "and still in pattern mode, as the machine plays it, " + std::to_string(tempo()));
		took(R"({"op":"tempo","bpm":125})", 3000);
		check(tempo() == 125, "a tempo set by hand counts again, " + std::to_string(tempo()));
	}
}

namespace
{
	// Every pattern and kit is on the page soon after the start (a new beat needs to know which are free)
	void reads(const bool _mono)
	{
		Rig r(_mono);
		size_t missing = 1;
		double ms = 0;
		for(; ms < 20000 && missing; ms += 50)
		{
			r.run(50);
			missing = 0;
			for(int i = 0; i < 128; ++i)
				missing += !r.doc("pattern", i) + ((_mono || i < 64) && !r.doc("kit", i));
		}
		check(!missing && ms < 2000, std::string(_mono ? "Monomachine" : "Machinedrum") + ": all patterns and kits after " + std::to_string(static_cast<int>(ms)) + " ms");
	}

	// A solo is the engine's: the page says it once, the machine's mutes stay the person's
	void solos(const bool _mono)
	{
		std::printf("solo\n");
		Rig r(_mono);
		r.run(_mono ? 12000 : 14000);
		const auto took = [&](const std::string& _command)
		{
			const auto e = r.say(_command, 600);
			check(e.empty(), "taken: " + _command + " " + e);
		};
		const auto mutes = [&] { const auto* m = _mono ? member(r.doc("machine"), {"doc", "mutes"}) : member(r.doc("machine"), {"doc", "desk", "mutes"}); return m ? ed::json::write(*m) : std::string(); };
		const auto* byEngine = member(r.doc("solo"), {"byEngine"});
		check(byEngine && byEngine->isBool() && byEngine->asBool(), "the page is told that the engine keeps the solo");
		took(R"({"op":"mute","t":1,"on":true})");
		const auto before = mutes();
		took(R"({"op":"play"})");
		check(r.peak(2000) > 0.01f, "it plays");
		took(R"({"op":"soloSet","tracks":[],"elsewhere":true})");
		r.run(3000);	// what still sounds
		check(r.peak(2000) < 0.01f, "a solo on the other machine: silent");
		check(mutes() == before, "the mutes stay the person's");
		took(R"({"op":"soloSet","tracks":[]})");
		check(r.peak(2000) > 0.01f, "let go, it is heard");
		if(_mono)
			took(R"({"op":"soloSet","tracks":[13],"mutes":[1]})");	// T8
		else
			took(R"({"op":"soloSet","tracks":[2],"mutes":[1]})");
		check(mutes() == before, "a track alone: the mutes stay too, " + mutes());
		took(R"({"op":"stop"})");
	}

	// the metronome's beats, and a start that waits for the count-in
	// A chain goes on: the page is told the pattern that plays with the change, not up to a second later
	void chainOnTime(const bool _mono)
	{
		std::printf("a chain's patterns on time, %s\n", _mono ? "MM" : "MD");
		Rig r(_mono);
		r.run(20000);
		check(r.say(R"({"op":"chain","id":1,"patterns":[0,1,2]})", 1500).empty() && r.say(R"({"op":"play","id":2})").empty(), "a chain plays");
		const auto shown = [&]
		{
			const auto* d = r.doc("machine");
			const auto* m = d ? d->find("doc") : nullptr;
			const auto* p = m ? m->find("pattern") : nullptr;
			return p && p->isNumber() ? number(p) : p ? number(p->find("current")) : -1;
		};
		int last = -1, changes = 0;
		double changed = 0, latest = 0;
		for(double t = 0; t < 20000; t += 12)
		{
			r.run(12);
			const auto* m = r.doc("telemetry");
			const int plays = m ? number(m->find("pattern")) : -1;
			if(plays != last)
			{
				++changes;
				changed = t;
				last = plays;
			}
			if(shown() != plays && changes > 1)
				latest = std::max(latest, t - changed + 12);
		}
		check(changes > 3 && latest <= 60, "the page has the new pattern within 60 ms: " + std::to_string(changes) + " changes, at most "
			+ std::to_string(static_cast<int>(latest)) + " ms");
	}

	void click()
	{
		std::printf("click\n");
		ed::Click c;
		// where it strikes: a block of 128 at a time, a step every ten blocks
		const auto struck = [&](const int _blocks, const auto& _step)
		{
			std::vector<int> at;
			for(int b = 0; b < _blocks; ++b)
			{
				std::array<float, 128> l{}, before{};
				c.mix(l.data(), nullptr, 128, _step(b), 44100);
				float peak = 0;
				for(const float s : l)
					peak = std::max(peak, std::fabs(s));
				if(peak > 0.2f && (at.empty() || b - at.back() > 6))
					at.push_back(b);
			}
			return at;
		};
		const auto playing = [](const int _b) { return _b / 10 % 16; };
		c.set(true, 6);
		check(struck(165, playing) == std::vector<int>{0, 40, 80, 120, 160}, "a click on every fourth step, also past the pattern's end");
		struck(40, [](int) { return -1; });
		c.set(true, 3);
		check(struck(165, playing) == std::vector<int>{0, 80, 160}, "at 2X on every eighth");
		struck(40, [](int) { return -1; });
		c.set(true, 6);
		check(struck(100, [](const int _b) { return _b / 10 % 6; }) == std::vector<int>{0, 40, 80}, "a pattern of six steps doesn't bend the beat");
		struck(40, [](int) { return -1; });
		c.set(false, 6);
		check(struck(100, playing).empty(), "off: silent");
		c.countIn(4, 20 * 128, true);
		check(struck(70, [](int) { return -1; }) == std::vector<int>{0, 20, 40, 60} && c.counting(), "a count-in of four, also with the click off");
		struck(10, [](int) { return -1; });
		check(!c.counting(), "and it is over after four beats");

		Rig rig(false);
		rig.run(3000);
		const auto playingNow = [&] { const auto* m = rig.doc("telemetry"); const auto* p = m ? m->find("playing") : nullptr; return p && p->asBool(); };
		const auto countIn = [](const uint8_t _beats) { return Writer(toMachine::CountIn).put(_beats).put(uint8_t{0}).put(uint32_t{4410}).take(); };
		rig.packet(countIn(4));
		rig.packet({toMachine::Later, toMachine::Midi, 0xfa});
		rig.run(300);
		check(!playingNow(), "a start sent for later waits for the count-in");
		rig.packet({toMachine::Later, toMachine::Midi, 0xfc});
		rig.packet(countIn(0));
		rig.run(300);
		check(!playingNow(), "a count-in that is stopped lets go in order: start, stop");
		rig.packet(countIn(4));
		rig.packet({toMachine::Later, toMachine::Midi, 0xfa});
		rig.run(700);
		check(playingNow(), "and after four beats it plays");
		// the same from the page: the desk holds the key back by itself
		check(rig.say(R"({"op":"stop"})").empty() && !playingNow(), "stopped");
		rig.page(R"([{"op":"click","on":true,"ticks":6},{"op":"click","count":4,"bpm":240},{"op":"record"}])");
		rig.run(600);
		check(!playingNow(), "the page's count-in: the recording waits");
		rig.run(1000);
		check(playingNow(), "and starts after it");
		rig.say(R"({"op":"stop"})");
		rig.page(R"([{"op":"click","count":4,"bpm":240},{"op":"record"}])");
		rig.run(200);
		rig.say(R"({"op":"click","count":0})", 1500);
		check(!playingNow(), "given up: nothing starts");
	}

	// What a count-in is for: the first step is heard where the fifth click would be. The machines take different times from a
	// step to its sound, the Machinedrum up to 8 ms, so each is asked (trigDelay) and starts that much earlier.
	void countInMeetsTheSound()
	{
		std::printf("count-in and sound\n");
		for(const bool mono : {false, true})
			for(const uint32_t beat : {21168u, 20000u, 14595u})	// 125, 132.3 and 181.3 BPM: on and off the block's edge
			{
				// once the clicks alone, once the machine alone
				const auto heard = [&](const bool _clicks)
				{
					auto m = Machine::create(mono);
					m->setGain(_clicks ? 0.0f : 1.0f);
					std::vector<float> all;
					const auto run = [&](const size_t _blocks, const bool _keep)
					{
						for(size_t b = 0; b < _blocks; ++b)
						{
							std::array<std::array<float, 128>, Machine::g_outputs> out{};
							std::array<float*, Machine::g_outputs> o{};
							for(size_t i = 0; i < out.size(); ++i)
								o[i] = out[i].data();
							m->render(nullptr, o.data(), 128);
							m->take(false);
							if(_keep)
								all.insert(all.end(), out[0].begin(), out[0].end());
						}
					};
					const auto packet = [&](const Bytes& _p) { m->receive(_p.data(), _p.size()); };
					run(200, false);
					if(_clicks)
						packet({toMachine::Click, 1, 6});
					packet(Writer(toMachine::CountIn).put(uint8_t{4}).put(static_cast<uint8_t>(_clicks)).put(beat).take());
					packet(mono ? Bytes{toMachine::Later, toMachine::MonoKeys, static_cast<uint8_t>(MonoKey::Play)} : Bytes{toMachine::Later, toMachine::Midi, 0xfa});
					run(beat * 4 / 128 + 20, true);
					return all;
				};
				std::vector<int> clicks;
				const auto c = heard(true), s = heard(false);
				for(size_t i = 0, last = 0; i < c.size(); ++i)
					if(std::fabs(c[i]) > 1e-3f)
					{
						if(clicks.empty() || i - last > 4000)
							clicks.push_back(static_cast<int>(i));
						last = i;
					}
				const auto sound = static_cast<int>(std::find_if(s.begin(), s.end(), [](const float _s) { return std::fabs(_s) > 1e-3f; }) - s.begin());
				const std::string at = std::string(mono ? "Monomachine" : "Machinedrum") + ", " + std::to_string(beat) + " frames a beat";
				check(clicks.size() == 5 && clicks[4] - clicks[3] >= static_cast<int>(beat) - 1 && clicks[4] - clicks[3] <= static_cast<int>(beat) + 16, at + ": five even clicks");
				// the Monomachine's tracks are up to 15 frames apart, and its envelope takes a few to rise
				check(!clicks.empty() && std::abs(sound - clicks[0] - static_cast<int>(4 * beat)) <= (mono ? 24 : 1), at + ": the first step is on the beat, "
					+ std::to_string(clicks.empty() ? 0 : sound - clicks[0] - static_cast<int>(4 * beat)));
			}
	}
}

namespace
{
	// Undo and Redo while a live recording runs: a round of the pattern each, the recording goes on.
	void undoWhileRecording(const bool _mono)
	{
		Rig r(_mono);
		r.run(12000);
		const std::string who = _mono ? "Monomachine: " : "Machinedrum: ";
		const auto history = [&](const char* _what) { return number(member(r.doc("machine"), {"doc", "history", _what})); };
		// the steps with a trig on track _t, as a mask
		const auto steps = [&](const int _t) -> uint64_t
		{
			if(_mono)
				return pattern(r).amp[static_cast<size_t>(_t)];
			return held<ed::MdPattern>(r, "pattern", 0, [](const Value& _v, auto& _e) { return ed::patternFromJson(_v, _e); }).trigs[static_cast<size_t>(_t)];
		};
		const auto to = [&](const int _step)
		{
			for(int i = 0; i < 2000 && number(member(r.doc("telemetry"), {"step"})) != _step; ++i)
				r.run(3);
		};
		const auto hit = [&](const int _t, const double _ms = 20)
		{
			const auto t = std::to_string(_t);
			r.say(_mono ? R"({"op":"noteOn","t":)" + t + R"(,"vel":100,"pitch":0},{"op":"noteOff","t":)" + t + "}" : R"({"op":"recTrig","t":)" + t + "}", _ms);
		};
		int before0 = 0;
		const auto undo = [&](const double _ms = 60) { return r.say(R"({"op":"undo"})", _ms); };
		const auto told = [&](const std::string& _what) { check(r.m_note == _what, who + "\"" + _what + "\"" + (r.m_note == _what ? "" : ", not \"" + r.m_note + "\"")); };
		const auto ran = [&] { return ": " + std::to_string(steps(0)) + " " + std::to_string(steps(1)) + " " + std::to_string(steps(2)) + ", take " + std::to_string(history("take")) + ", undo " + std::to_string(history("undoCount")) + " of " + std::to_string(before0) + ", " + r.m_note; };
		const std::string rec = _mono ? R"({"op":"record","mode":"live"})" : R"({"op":"record"})";
		const auto recording = [&]
		{
			const auto* m = member(r.doc("telemetry"), {_mono ? "record" : "recording"});
			return m && (m->isBool() ? m->asBool() : m->isString() && m->asString() == "live") && member(r.doc("telemetry"), {"playing"})->asBool();
		};
		r.say(R"({"op":"clearPattern","p":0})", 600);
		r.say(R"({"op":"length","p":0,"v":16})", 900);
		check(r.say(rec, 100).empty() && recording(), who + "it records");
		const auto before = before0 = history("undoCount");
		check(history("take") == 0, who + "nothing in the take yet");
		check(undo().empty() && history("undoCount") == before, who + "Undo then takes back nothing older");
		told("Nothing more in this take");

		// three rounds, a track each
		to(1);
		hit(0);
		to(9);
		hit(0);
		to(1);
		hit(1);
		to(10);
		hit(1);
		to(2);
		hit(2);
		to(6);
		const auto one = steps(0), two = steps(1);
		check(undo().empty() && steps(2) == 0 && steps(1) == two && steps(0) == one && one && two, who + "one Undo takes back the round that plays, " + std::to_string(history("take")));
		told("Undone: recording");
		check(recording() && history("take") == 2, who + "the recording goes on");
		check(undo().empty() && steps(1) == 0 && steps(0) == one, who + "the next one the round before");
		check(r.say(R"({"op":"redo"})", 60).empty() && steps(1) == two, who + "Redo brings it back");
		told("Done again: recording");
		undo();
		check(undo().empty() && steps(0) == 0 && history("take") == 0, who + "and the first round");
		undo();
		told("Nothing more in this take");
		r.run(2500);
		check(steps(0) == 0 && steps(1) == 0 && steps(2) == 0 && recording(), who + "all of it stays away, no read-back brings it again");

		// a hit in the same moment as Undo, before it and after it
		to(4);
		hit(0, 0);
		undo(15);	// not longer than the desk needs to read the hits and to answer
		hit(1, 0);
		r.run(120);
		check(steps(0) == 0 && steps(1) != 0, who + "a hit right before Undo goes, one right after it stays" + ran());
		r.run(1500);
		check(steps(0) == 0 && steps(1) != 0, who + "and so it is later on");
		check(r.say(R"({"op":"redo"})", 60).empty(), who + "Redo after a new hit is no fault");
		told("Nothing to redo in this take");
		check(steps(0) == 0, who + "and brings nothing");
		undo();
		check(history("take") == 0 && steps(1) == 0, who + "empty again");

		// a hit ahead of the next round's step 1
		to(12);
		hit(0);
		to(15);
		r.run(75);
		hit(1, 0);
		r.run(400);
		check(steps(1) == 1 && steps(0) != 0, who + "played a little early: on step 1");
		undo();
		check(steps(1) == 0 && steps(0) != 0, who + "it is of the round it is heard in");
		undo();
		check(steps(0) == 0, who + "the round before goes on its own");

		// a value turned
		to(2);
		hit(0);
		const std::string value = _mono ? R"({"op":"param","k":0,"t":0,"page":1,"i":0,"v":)" : R"({"op":"param","k":0,"t":0,"i":1,"v":)";
		const auto now = [&] { return _mono ? working(r).tracks[0].pages[1][0] : held<ed::MdKit>(r, "workingKit", 0, [](const Value& _v, auto& _e) { return ed::kitFromJson(_v, _e); }).params[0][1]; };
		const auto was = now();
		const auto locked = [&]
		{
			if(_mono)
				return ed::mmLockParams(pattern(r)).size();
			return ed::usedLockRows(held<ed::MdPattern>(r, "pattern", 0, [](const Value& _v, auto& _e) { return ed::patternFromJson(_v, _e); }));
		};
		to(5);
		check(r.say(value + std::to_string(was > 60 ? was - 9 : was + 9) + R"(,"g":77})", 900).empty() && now() != was, who + "a value turned");
		hit(0, 300);
		check(locked() == 1, who + "it is recorded as a lock");
		undo(300);
		check(steps(0) == 0 && now() == was && locked() == 0, who + "one Undo takes both back, " + std::to_string(now()) + " " + std::to_string(was) + ", locks " + std::to_string(locked()));
		to(3);
		hit(0, 900);
		check(now() == was && locked() == 0 && steps(0), who + "and makes no lock of the value it brings back");
		undo();

		// a rest of 2.5 s
		to(1);
		hit(0);
		r.run(3000);
		hit(1, 700);
		check(history("take") == 2, who + "a rest ends a step");
		undo();
		undo();

		// Erase
		to(1);
		hit(0);
		to(6);
		hit(0);
		to(14);
		const auto full = steps(0);
		r.say(R"({"op":"liveErase","t":0,"on":true})", 0);
		to(8);
		r.say(R"({"op":"liveErase","t":0,"on":false})", 0);
		hit(1, 500);
		check(steps(0) != full && steps(1), who + "erased, and a hit after it");
		undo(100);
		check(steps(1) == 0 && steps(0) != full, who + "Undo takes the hit");
		undo(100);
		check(steps(0) == full, who + "then brings back what was erased, on its own");
		const auto left = history("take");
		check(r.say(_mono ? R"({"op":"record","mode":"off"})" : R"({"op":"play"})", 700).empty() && !recording() && history("take") == -1, who + "Record off");
		check(left == 1 && history("undoCount") == before + 1, who + "the steps stay");
		undo(700);
		undo(700);
		check(history("undoCount") == before - 1, who + "and Undo goes past the take" + ran());
		r.say(R"({"op":"stop"})", 300);

		// four steps: four rounds of them are one; 64 steps
		r.say(R"({"op":"clearPattern","p":0})", 600);
		r.say(R"({"op":"length","p":0,"v":)" + std::string(_mono ? "4" : "16") + "}", 900);
		if(_mono)
		{
			r.say(rec, 100);
			to(1);
			hit(0);
			to(3);
			hit(1);
			to(1);
			hit(2, 1000);
			check(history("take") == 1, who + "rounds of 4 steps go together, " + std::to_string(history("take")));
			r.run(1500);
			to(1);
			hit(3, 500);
			check(history("take") == 2, who + "up to 16 steps, " + std::to_string(history("take")));
			undo();
			check(steps(3) == 0 && steps(2) && steps(0), who + "the newest 16 go");
			r.say(R"({"op":"stop"})", 700);
		}
		r.say(R"({"op":"totalLength","p":0,"v":64})", 300);
		r.say(R"({"op":"length","p":0,"v":64})", 900);
		r.say(R"({"op":"clearPattern","p":0})", 900);
		r.say(rec, 100);
		for(const int s : {3, 20, 38, 56})
		{
			to(s);
			hit(s / 20);
		}
		to(3);
		hit(3, 500);
		check(history("take") == 2, who + "64 steps, a round each, " + std::to_string(history("take")));
		undo();
		check(steps(3) == 0 && steps(1) && steps(0), who + "the last one goes");
		r.say(R"({"op":"stop"})", 700);

		// played wildly, with an Undo and a Redo now and then: whatever came together, it all goes and all comes back
		r.say(R"({"op":"length","p":0,"v":16})", 300);
		r.say(R"({"op":"totalLength","p":0,"v":16})", 900);
		r.say(R"({"op":"clearPattern","p":0})", 900);
		r.say(rec, 100);
		uint32_t dice = 7;
		const auto roll = [&dice](const uint32_t _n) { return (dice = dice * 1103515245 + 12345) / 65536 % _n; };
		std::string errors;
		for(int i = 0; i < 220; ++i)
		{
			const auto what = roll(12);
			if(what < 9)
				hit(static_cast<int>(roll(6)), roll(260));
			else
				errors += r.say(what == 11 ? R"({"op":"redo"})" : R"({"op":"undo"})", roll(90));
		}
		r.run(1500);
		std::array<uint64_t, 6> all{}, none{}, is{};
		const auto shown = [&] { for(size_t t = 0; t < 6; ++t) is[t] = steps(static_cast<int>(t)); return is; };
		all = shown();
		const auto rounds = history("take");
		for(int i = 0; i < rounds; ++i)
			undo(20);
		r.run(100);
		check(errors.empty() && rounds > 3 && all != none && shown() == none && history("take") == 0, who + "wild: all of it taken back, " + std::to_string(rounds) + " " + errors);
		for(int i = 0; i < rounds; ++i)
			r.say(R"({"op":"redo"})", 20);
		r.run(1500);
		check(shown() == all && history("take") == rounds, who + "and all of it is there again" + ran());
		r.say(R"({"op":"stop"})", 700);

		// a step of a pattern that does not play any more: the note says which one
		r.say(R"({"op":"swing","p":0,"v":60})", 900);
		r.say(R"({"op":"select","p":5})", 1500);
		undo(700);
		told("Undo in A01");
		r.say(R"({"op":"select","p":0})", 1500);
		r.say(R"({"op":"redo"})", 700);
		told("Redo");
	}
}

namespace
{
	// A project that is damaged leaves the work as it is, and the page can ask before it is opened (webApi.cpp, mdmm_state_whole).
	void damagedProject(const bool _mono)
	{
		const auto machine = Machine::create(_mono);
		const auto state = [&]
		{
			machine->receive(&toMachine::GetState, 1);
			Bytes all;
			std::array<std::array<float, 128>, Machine::g_outputs> out{};
			std::array<float*, Machine::g_outputs> o{};
			for(size_t i = 0; i < out.size(); ++i)
				o[i] = out[i].data();
			const std::array<const float*, 2> in{};
			for(int i = 0; i < 4000 && all.empty(); ++i)
			{
				machine->render(in.data(), o.data(), 128);
				for(const auto& p : machine->take(true))
					if(p[0] == toDesk::State)
						all.assign(p.begin() + 1, p.end());
			}
			return all;
		};
		const auto set = [&](Bytes _s) { _s.insert(_s.begin(), toMachine::SetState); machine->receive(_s.data(), _s.size()); };
		const auto factory = state();
		check(Machine::stateWhole(_mono, factory.data(), factory.size()), "a state as it was made is whole");
		// other work than the factory's: without its kits, patterns and songs
		Bytes work(factory.begin(), factory.begin() + 4);
		const auto sizeAt = [&](const size_t _at) { return size_t{5} + factory[_at + 1] + (size_t{factory[_at + 2]} << 8) + (size_t{factory[_at + 3]} << 16); };
		size_t at = 4, n = 0;
		for(; at < factory.size(); at += sizeAt(at), ++n)
			if(n < 9 || factory[at] != 'D')
				work.insert(work.end(), factory.begin() + static_cast<std::ptrdiff_t>(at), factory.begin() + static_cast<std::ptrdiff_t>(at + sizeAt(at)));
		set(work);
		const auto mine = state();
		check(!mine.empty() && mine != factory, "another work");
		auto shorter = factory;
		shorter.resize(shorter.size() / 2);
		auto flipped = factory;
		flipped[4 + 5 + 40] ^= 1;
		check(!Machine::stateWhole(_mono, shorter.data(), shorter.size()) && !Machine::stateWhole(_mono, flipped.data(), flipped.size())
			&& !Machine::stateWhole(!_mono, factory.data(), factory.size()), "half a state, one with a changed byte, the other machine's: not whole");
		set(shorter);
		check(state() == mine, "half a state leaves the work as it is");
		set({});
		check(state() == factory, "none at all: a new project");
	}
}

int main(const int _argc, char** _argv)
{
	Rig rig;
	rig.run(12000);
	if(_argc == 2)
	{
		undoWhileRecording(_argv[1][0] == 'm');
		return g_failures;
	}
	if(_argc > 2)
	{
		const auto* d = rig.doc(_argv[1], std::atoi(_argv[2]));
		std::printf("%s\n%s\n", rig.types().c_str(), d ? ed::json::write(*d).substr(0, 6000).c_str() : "none");
		return 0;
	}
	damagedProject(true);
	damagedProject(false);
	reads(true);
	reads(false);
	moreTracks(rig);
	kitAndEdits(rig);
	songs(rig);
	chords(rig);
	extras(rig);
	machinedrum();
	solos(false);
	solos(true);
	chainOnTime(false);
	chainOnTime(true);
	undoWhileRecording(false);
	undoWhileRecording(true);
	click();
	countInMeetsTheSound();
	std::printf(g_failures ? "FAIL (%d)\n" : "PASS\n", g_failures);
	return g_failures ? 1 : 0;
}
