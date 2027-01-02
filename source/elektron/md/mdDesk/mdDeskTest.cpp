#include <algorithm>
// MD Desk editing model without firmware: commands -> documents, validation,
// undo/redo, copy/paste, the live edits a kit change needs, and the Desk
// orchestrator against a scripted device. Firmware behaviour is covered by
// mdLibTest/mdDeskFirmwareTest.cpp (manual, needs the ROM).

#include "mdDesk.h"
#include "deskCore/deskSounds.h"
#include "deskCore/deskStarters.h"
#include "elektronData/mdNames.h"
#include "mdDeskLibrary.h"
#include "mdDeskKeys.h"
#include "mdDeskErase.h"
#include "mdDeskMachine.h"
#include "mdDeskTransport.h"
#include "mdIntentCases.h"

#include "deskCore/deskContract.h"
#include "deskCore/deskKinds.h"
#include "deskHost/deskHost.h"

#include "elektronData/jsonSchema.h"
#include "elektronData/mdCommands.h"
#include "elektronData/mdJson.h"
#include "elektronData/mdMachines.h"
#include "elektronData/mdMachineStart.h"
#include "elektronData/mdSamples.h"
#include "elektronData/mdValidate.h"
#include "elektronData/mdWorkingKit.h"

#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <cstdlib>
#include <fstream>
#include <iterator>

namespace
{
	namespace ed = elektronData;
	using ed::json::Value;
	using namespace mdDesk;

	int g_failures = 0;
	// Every message a desk published in these tests; main() checks them against the contract (P6).
	std::vector<Value> g_published;

	void check(const bool _condition, const char* _what)
	{
		if(_condition)
			return;
		std::fprintf(stderr, "FAIL: %s\n", _what);
		++g_failures;
	}
	void check(const bool _condition, const std::string& _what) { check(_condition, _what.c_str()); }

	// The machine document's kit.working, as the page reads it.
	std::string kitWorking(const Desk& _desk)
	{
		const auto doc = _desk.machine().state(_desk.documents());
		const auto* k = doc.find("kit");
		const auto* w = k ? k->find("working") : nullptr;
		return w && w->isString() ? w->asString() : std::string();
	}

	// apply is pure: the clipboard a copy leaves comes back in the result.
	EditResult run(const Documents& _docs, const Value& _cmd, Clipboard& _clip, const EditContext& _context = {})
	{
		auto r = apply(_docs, _cmd, _clip, _context);
		if(r.clipboard)
			_clip = *r.clipboard;
		return r;
	}


	std::vector<uint8_t> load(const char* _name)
	{
		std::ifstream s(std::string(MDDESK_TESTDATA_DIR) + "/" + _name, std::ios::binary);
		return {std::istreambuf_iterator<char>(s), std::istreambuf_iterator<char>()};
	}

	Value cmd(const std::string& _json)
	{
		auto v = ed::json::parse(_json);
		if(!v)
			std::fprintf(stderr, "bad test JSON: %s\n", _json.c_str());
		return v ? *v : Value();
	}

	Documents fixtureDocs()
	{
		Documents d;
		d.patterns[0] = *ed::decodeMdPattern(load("programmed_pattern_0.syx"));	// 64 locks
		d.patterns[1] = *ed::decodeMdPattern(load("programmed_pattern_1.syx"));	// no locks
		d.kits[0] = *ed::decodeMdKit(load("programmed_kit_0.syx"));
		d.songs[0] = *ed::decodeMdSong(load("programmed_song_0.syx"));
		d.songs[1] = *ed::decodeMdSong(load("programmed_song_1.syx"));
		d.global = *ed::decodeMdGlobal(load("programmed_global_0.syx"));
		return d;
	}

	const ed::MdPattern& pat(const EditResult& _r)
	{
		return std::get<ed::MdPattern>(_r.changes.at(0).after);
	}

	void testTrigsAndLocks()
	{
		auto docs = fixtureDocs();
		Clipboard clip;
		const auto& p1 = docs.patterns[1];
		const bool had = ed::hasTrig(p1, 2, 3);

		auto r = run(docs, cmd(R"({"op":"trig","p":1,"t":2,"s":3})"), clip);
		check(r.errors.empty() && r.changes.size() == 1, "trig toggle changes the pattern");
		check(ed::hasTrig(pat(r), 2, 3) != had, "trig toggle flips the step");
		docs.set(r.changes[0].after);

		// Locks live on trigs.
		r = run(docs, cmd(R"({"op":"trig","p":1,"t":2,"s":3,"on":true})"), clip);
		if(!r.changes.empty())
			docs.set(r.changes[0].after);
		r = run(docs, cmd(R"({"op":"lock","p":1,"t":2,"i":12,"s":3,"v":40})"), clip);
		check(r.errors.empty() && ed::lockValue(pat(r), 2, 12, 3) == uint8_t{40}, "lock on a trig");
		docs.set(r.changes[0].after);
		check(ed::usedLockRows(docs.patterns[1]) == 1, "one lock row in use");

		r = run(docs, cmd(R"({"op":"trig","p":1,"t":2,"s":3,"on":false})"), clip);
		check(r.errors.empty() && !ed::hasTrig(pat(r), 2, 3), "trig off");
		check(!ed::lockValue(pat(r), 2, 12, 3) && ed::usedLockRows(pat(r)) == 0,
			"removing a trig removes its locks and frees the row");
		docs.set(r.changes[0].after);

		r = run(docs, cmd(R"({"op":"lock","p":1,"t":2,"i":12,"s":3,"v":40})"), clip);
		check(!r.errors.empty() && r.changes.empty(), "a step without a trig cannot hold a lock");

		// The 64-lock budget: pattern 0 uses all 64 rows.
		const auto& full = docs.patterns[0];
		check(ed::usedLockRows(full) == 64, "fixture pattern 0 has a full lock pool");
		size_t t = 0, param = 0;
		while(t < 16 && (full.lockMasks[t] >> param & 1))
		{
			if(++param == 24)
			{
				param = 0;
				++t;
			}
		}
		size_t s = 0;
		while(s < ed::visibleSteps(full) && !ed::hasTrig(full, t, s))
			++s;
		if(s < ed::visibleSteps(full))
		{
			const auto c = "{\"op\":\"lock\",\"p\":0,\"t\":" + std::to_string(t) + ",\"i\":" + std::to_string(param)
				+ ",\"s\":" + std::to_string(s) + ",\"v\":1}";
			r = run(docs, cmd(c), clip);
			check(!r.errors.empty() && r.errors[0].find("64") != std::string::npos,
				"a 65th locked parameter is refused");
		}

		// Erasing a lock step keeps the row while other steps hold locks.
		for(size_t row = 0; row < 16 * 24; ++row)
		{
			const auto tt = row / 24, pp = row % 24;
			if(!(full.lockMasks[tt] >> pp & 1))
				continue;
			std::vector<size_t> steps;
			for(size_t ss = 0; ss < ed::visibleSteps(full); ++ss)
				if(ed::lockValue(full, tt, pp, ss))
					steps.push_back(ss);
			if(steps.size() < 2)
				continue;
			const auto erased = ed::withoutLock(full, tt, pp, steps[0]);
			check(ed::usedLockRows(erased) == 64 && !ed::lockValue(erased, tt, pp, steps[0])
				&& ed::lockValue(erased, tt, pp, steps[1]), "erasing one lock step keeps the row");
			const auto cleared = ed::withoutLockRow(full, tt, pp);
			check(ed::usedLockRows(cleared) == 63 && ed::validate(cleared).empty(), "clearing a lane frees its row");
			break;
		}
	}

	void testPatternSettingsAndValidation()
	{
		auto docs = fixtureDocs();
		Clipboard clip;
		auto r = run(docs, cmd(R"({"op":"totalLength","p":1,"v":48})"), clip);
		check(r.errors.empty() && pat(r).scale == 2 && pat(r).length == 48, "total length sets scale and length");
		{
			// B-103: from 48 steps the machine's repeat runs in 32-step blocks: steps 49-64 are steps 17-32 again
			auto d = fixtureDocs();
			auto& q = d.patterns.at(1);
			q.length = 48;
			q.scale = 2;
			q.trigs.fill(0);
			for(const size_t st : {0, 20, 40})
				q = ed::withTrig(q, 0, st, true);
			const auto r2 = run(d, cmd(R"({"op":"totalLength","p":1,"v":64})"), clip);
			check(r2.errors.empty() && pat(r2).trigs[0] == ((1ull << 0) | (1ull << 20) | (1ull << 40) | (1ull << 52))
				&& r2.note.find("steps 17 to 32 repeat into steps 49 to 64") != std::string::npos, "48 -> 64 steps: steps 17-32 repeat into 49-64 (" + r2.note + ")");
		}
		r = run(docs, cmd(R"({"op":"totalLength","p":1,"v":20})"), clip);
		check(!r.errors.empty() && r.changes.empty(), "total length 20 is refused");
		r = run(docs, cmd(R"({"op":"length","p":1,"v":0})"), clip);
		check(!r.errors.empty(), "length 0 is refused");
		r = run(docs, cmd(R"({"op":"swing","p":1,"v":65})"), clip);
		check(r.errors.empty() && ed::swingPercent(pat(r).swingAmount) == 65, "swing in percent");
		r = run(docs, cmd(R"({"op":"swing","p":1,"v":81})"), clip);
		check(!r.errors.empty(), "swing above 80 % is refused");
		r = run(docs, cmd(R"({"op":"speed","p":1,"v":"3/4X"})"), clip);
		check(r.errors.empty() && pat(r).tempoMultiplier == 2, "speed by name");
		r = run(docs, cmd(R"({"op":"accentAmount","p":1,"v":15})"), clip);
		check(r.errors.empty() && pat(r).accentAmount == 127, "accent 15 is 127");
		r = run(docs, cmd(R"({"op":"trig","p":9,"t":0,"s":0})"), clip);
		check(!r.errors.empty(), "an unloaded pattern is refused");
		r = run(docs, cmd(R"({"op":"nonsense","p":1})"), clip);
		check(!r.errors.empty(), "unknown commands are refused");
		r = run(docs, cmd(R"({"op":"trig","p":1,"t":16,"s":0})"), clip);
		check(!r.errors.empty(), "track 17 is refused");
	}

	void testCopyPaste()
	{
		auto docs = fixtureDocs();
		Clipboard clip;
		auto r = run(docs, cmd(R"({"op":"copySteps","p":0,"t":0,"from":0,"to":16})"), clip);
		check(r.errors.empty() && r.changes.empty() && clip.steps && clip.steps->length == 16,
			"copy fills the clipboard, changes nothing");
		const auto& src = docs.patterns[0];
		r = run(docs, cmd(R"({"op":"pasteSteps","p":1,"t":5,"from":0})"), clip);
		check(r.errors.empty() && r.changes.size() == 1, "paste into another pattern");
		bool same = true;
		for(size_t s = 0; s < docs.patterns[1].length; ++s)	// a paste stops at the pattern's length
		{
			same &= ed::hasTrig(src, 0, s) == ed::hasTrig(pat(r), 5, s);
			for(size_t param = 0; ed::hasTrig(src, 0, s) && param < 24; ++param)
				same &= ed::lockValue(src, 0, param, s) == ed::lockValue(pat(r), 5, param, s);
		}
		for(size_t s = docs.patterns[1].length; s < 16; ++s)
			same &= ed::hasTrig(pat(r), 5, s) == ed::hasTrig(docs.patterns[1], 5, s);
		check(same, "pasted trigs and locks match the copied page, up to the pattern's length");

		// Pasting into the full pool skips the locks that need new rows.
		r = run(docs, cmd(R"({"op":"copySteps","p":0,"t":0,"from":0,"to":16})"), clip);
		r = run(docs, cmd(R"({"op":"pasteSteps","p":0,"t":15,"from":0})"), clip);
		check(r.errors.empty() && ed::usedLockRows(pat(r)) <= 64 && ed::validate(pat(r)).empty(),
			"paste into a full pool stays within the budget");

		r = run(docs, cmd(R"({"op":"clearSteps","p":0,"t":0,"from":0,"to":16})"), clip);
		bool empty = true;
		for(size_t s = 0; s < 16; ++s)
			empty &= !ed::hasTrig(pat(r), 0, s);
		check(r.errors.empty() && empty, "clear empties the track page");

		// Alt + the lock lane's clear key: every lock of the track; Alt + CLR: the whole pattern. One edit each.
		const auto& before = docs.patterns[0];
		size_t lt = 0, other = 0;
		while(lt < 15 && before.lockMasks[lt] == 0) ++lt;
		other = lt + 1;
		while(other < 15 && before.lockMasks[other] == 0) ++other;
		check(before.lockMasks[lt] != 0 && before.lockMasks[other] != 0, "pattern A01 has locks on two tracks");
		r = run(docs, cmd(R"({"op":"clearLocks","p":0,"t":)" + std::to_string(lt) + "}"), clip);
		check(r.errors.empty() && r.changes.size() == 1 && pat(r).lockMasks[lt] == 0 && pat(r).trigs[lt] == before.trigs[lt]
			&& pat(r).lockMasks[other] == before.lockMasks[other] && ed::validate(pat(r)).empty(), "clearLocks: every lock of the track, its trigs and other tracks stay");
		r = run(docs, cmd(R"({"op":"clearPattern","p":0})"), clip);
		bool cleared = true;
		for(size_t t = 0; t < 16; ++t)
			cleared &= pat(r).trigs[t] == 0 && pat(r).lockMasks[t] == 0 && pat(r).trackAccent[t] == 0 && pat(r).trackSlide[t] == 0;
		check(r.errors.empty() && r.changes.size() == 1 && cleared && ed::usedLockRows(pat(r)) == 0 && pat(r).length == before.length
			&& pat(r).kit == before.kit && ed::validate(pat(r)).empty(), "clearPattern: no trigs, marks or locks on any track; length and kit stay");

		Clipboard none;
		r = run(docs, cmd(R"({"op":"pasteSteps","p":1,"t":0,"from":0})"), none);
		check(!r.errors.empty(), "paste without a copy is refused");
	}

	// A selection (DESIGN-step-selection.md): a block of steps x tracks copied, cut, pasted at another place,
	// pattern or track, and duplicated in place; the marks and locks go with it; it stops at the length and track 16.
	void testStepBlocks()
	{
		auto docs = fixtureDocs();
		const auto& src = docs.patterns[0];
		const auto sameStep = [](const ed::MdPattern& _a, size_t _ta, size_t _sa, const ed::MdPattern& _b, size_t _tb, size_t _sb)
		{
			const bool on = ed::hasTrig(_a, _ta, _sa);
			bool same = on == ed::hasTrig(_b, _tb, _sb);
			for(size_t param = 0; on && param < 24; ++param)	// a lock without a trig does nothing and is not pasted
				same &= ed::lockValue(_a, _ta, param, _sa) == ed::lockValue(_b, _tb, param, _sb);
			return same;
		};
		// a block of three tracks of A01 with locks
		size_t lt = 0;
		while(lt < 13 && src.lockMasks[lt] == 0) ++lt;
		Clipboard clip;
		auto r = run(docs, cmd(R"({"op":"copySteps","p":0,"t":)" + std::to_string(lt) + R"(,"n":3,"from":2,"to":6})"), clip);
		check(r.errors.empty() && r.changes.empty() && clip.steps && clip.steps->rows.size() == 3 && clip.steps->length == 4,
			"copySteps with n: a block of 3 tracks x 4 steps in the clipboard, nothing changed");
		const auto size = MdModel::clipboardDocument(clip);
		check(size && size->find("stepsSize") && size->find("stepsSize")->find("tracks")->asNumber() == 3
			&& size->find("stepsSize")->find("length")->asNumber() == 4, "the clipboard document says the block's size");

		// pasted into another pattern, on other tracks, at another step: one change, the block lands there
		r = run(docs, cmd(R"({"op":"pasteSteps","p":1,"t":5,"from":8})"), clip);
		bool same = r.errors.empty() && r.changes.size() == 1;
		for(size_t row = 0; same && row < 3; ++row)
			for(size_t s = 0; s < 4; ++s)
				same &= sameStep(src, lt + row, 2 + s, pat(r), 5 + row, 8 + s);
		check(same, "pasteSteps puts the block's trigs and locks on tracks 6-8 from step 9 of another pattern");
		bool around = true;
		for(size_t s : {size_t(7), size_t(12)})
			around &= ed::hasTrig(pat(r), 5, s) == ed::hasTrig(docs.patterns[1], 5, s);
		around &= pat(r).trigs[4] == docs.patterns[1].trigs[4] && pat(r).trigs[8] == docs.patterns[1].trigs[8];
		check(around, "the steps and tracks around the pasted block stay");

		// at track 15 only two of the three rows fit
		r = run(docs, cmd(R"({"op":"pasteSteps","p":1,"t":14,"from":0})"), clip);
		check(r.errors.empty() && r.note.find("1 track(s) below track 16 left out") != std::string::npos
			&& sameStep(src, lt + 1, 2, pat(r), 15, 0), "a block pasted at track 15 stops at track 16 and says so: " + r.note);

		// the pattern's length: what reaches past it is left out; a paste that starts past it is refused
		auto shorter = docs;
		shorter.patterns[1].length = 10;
		r = run(shorter, cmd(R"({"op":"pasteSteps","p":1,"t":0,"from":8})"), clip);
		bool kept = r.errors.empty();
		for(size_t s = 10; kept && s < 12; ++s)
			kept &= ed::hasTrig(pat(r), 0, s) == ed::hasTrig(shorter.patterns[1], 0, s);
		check(kept && sameStep(src, lt, 3, pat(r), 0, 9) && r.note.find("2 step(s) past the pattern's length (10) left out") != std::string::npos,
			"a paste stops at the pattern's length and says so: " + r.note);
		r = run(shorter, cmd(R"({"op":"pasteSteps","p":1,"t":0,"from":11})"), clip);
		check(!r.errors.empty() && r.changes.empty(), "a paste that starts past the pattern's length is refused");

		// duplicate: the block copied right after itself, the clipboard untouched
		Clipboard empty;
		r = run(docs, cmd(R"({"op":"copyStepsTo","p":0,"t":)" + std::to_string(lt) + R"(,"n":2,"from":0,"to":4,"at":4})"), empty);
		same = r.errors.empty() && r.changes.size() == 1 && !empty.steps;
		for(size_t row = 0; same && row < 2; ++row)
			for(size_t s = 0; s < 4; ++s)
				same &= ed::hasTrig(pat(r), lt + row, 4 + s) == ed::hasTrig(src, lt + row, s);
		check(same && ed::validate(pat(r)).empty(), "copyStepsTo at = to duplicates the block to its right; the clipboard stays empty");
		// to another track (the Alt-drag of a selection); overlapping its source is fine (the block is read first)
		r = run(docs, cmd(R"({"op":"copyStepsTo","p":1,"t":0,"n":2,"from":0,"to":8,"at":2,"dt":1})"), empty);
		same = r.errors.empty();
		for(size_t row = 0; same && row < 2; ++row)
			for(size_t s = 0; s < 8; ++s)
				same &= ed::hasTrig(pat(r), 1 + row, 2 + s) == ed::hasTrig(docs.patterns[1], row, s);
		check(same, "copyStepsTo with dt copies the block down a track and two steps on, over its own source");

		// cut is a copy and a clear: the clear takes every track of the block, and nothing else
		r = run(docs, cmd(R"({"op":"clearSteps","p":0,"t":)" + std::to_string(lt) + R"(,"n":2,"from":0,"to":8})"), clip);
		bool cleared = r.errors.empty();
		for(size_t row = 0; cleared && row < 2; ++row)
			for(size_t s = 0; s < 8; ++s)
				cleared &= !ed::hasTrig(pat(r), lt + row, s) && !ed::lockValue(pat(r), lt + row, 0, s);
		check(cleared && pat(r).trigs[lt + 2] == src.trigs[lt + 2] && ed::validate(pat(r)).empty(), "clearSteps with n clears the block's tracks only");
		check(!run(docs, cmd(R"({"op":"clearSteps","p":0,"t":15,"n":2,"from":0,"to":4})"), clip).errors.empty(), "a block below track 16 is refused");

		// accents, slides and swings go with the steps (per-track marks: EDIT ALL off)
		auto marks = docs;
		auto& m = marks.patterns[1];
		m.accentEditAll = m.slideEditAll = m.swingEditAll = 0;
		m = ed::withTrig(m, 0, 1, true);
		m = ed::withTrig(m, 0, 2, true);
		m.trackAccent[0] = uint64_t{1} << 1;
		m.trackSlide[0] = uint64_t{1} << 2;
		m.trackSwing[0] = uint64_t{1} << 1 | uint64_t{1} << 2;
		Clipboard mc;
		run(marks, cmd(R"({"op":"copySteps","p":1,"t":0,"from":0,"to":4})"), mc);
		r = run(marks, cmd(R"({"op":"pasteSteps","p":1,"t":3,"from":4})"), mc);
		const auto at4 = [](const uint64_t _bits) { return (_bits >> 4) & 0xf; };
		check(r.errors.empty() && at4(pat(r).trackAccent[3]) == 0b0010 && at4(pat(r).trackSlide[3]) == 0b0100
			&& at4(pat(r).trackSwing[3]) == 0b0110, "accents, slides and swings are pasted with their steps");
	}

	void testKitEditsAndDelivery()
	{
		auto docs = fixtureDocs();
		Clipboard clip;
		const auto& k = docs.kits[0];
		// Live kit edits change the working kit of the kit that plays, and nothing else.
		const EditContext plays{uint8_t{0}};
		check(!run(docs, cmd(R"({"op":"param","k":0,"t":3,"i":16,"v":99})"), clip, plays).errors.empty(),
			"a kit edit without a working kit is refused");
		docs.working = WorkingKit{k};
		check(!run(docs, cmd(R"({"op":"param","k":0,"t":3,"i":16,"v":99})"), clip).errors.empty(),
			"a kit edit for a kit that does not play is refused");
		check(!run(docs, cmd(R"({"op":"kitRename","k":0,"name":"DUB ROOM"})"), clip, plays).errors.empty(),
			"kitRename of the kit that plays is refused (kitName renames it)");
		auto r = run(docs, cmd(R"({"op":"param","k":0,"t":3,"i":16,"v":99})"), clip, plays);
		check(r.errors.empty() && r.changes.size() == 1, "kit param edit");
		auto d = kitDelivery(k, std::get<WorkingKit>(r.changes[0].after).kit);
		check(d.edits.size() == 1 && d.edits[0].kind == LiveEdit::Kind::Param && d.edits[0].track == 3
			&& d.edits[0].index == 16 && d.edits[0].value == 99, "a param edit is one CC");
		check(liveEditSysex(d.edits[0]).empty(), "params travel as CCs, not SysEx");

		const auto sd = *ed::mdMachineModel("EFM-SD");
		r = run(docs, cmd("{\"op\":\"machine\",\"k\":0,\"t\":2,\"model\":" + std::to_string(sd) + "}"), clip, plays);
		check(r.errors.empty(), "machine change");
		d = kitDelivery(k, std::get<WorkingKit>(r.changes[0].after).kit);
		check(!d.edits.empty() && d.edits[0].kind == LiveEdit::Kind::Machine && d.edits[0].model == sd,
			"machine change comes first");
		size_t synthResent = 0;
		for(const auto& e : d.edits)
			synthResent += e.kind == LiveEdit::Kind::Param && e.track == 2 && e.index < 8;
		check(synthResent == 8, "all eight synthesis values follow a machine change");
		{
			const auto start = ed::mdMachineStart(sd);
			const auto& after = std::get<WorkingKit>(r.changes[0].after).kit.params[2];
			check(std::equal(after.begin(), after.begin() + 8, start.begin()) && std::equal(after.begin() + 8, after.end(), k.params[2].begin() + 8),
				"a new machine starts with its own synthesis values and keeps the track's effects and routing");
			auto midi = docs;
			midi.working->kit.models[2] = *ed::mdMachineModel("MID-01");
			midi.working->kit.params[2].fill(0);
			const auto back = run(midi, cmd("{\"op\":\"machine\",\"k\":0,\"t\":2,\"model\":" + std::to_string(sd) + "}"), clip, plays);
			check(back.errors.empty() && std::get<WorkingKit>(back.changes.at(0).after).kit.params[2] == start,
				"after a MIDI machine the effects and routing start afresh too");
			// to a MID or CTR machine: the other two pages stay as they are, nothing is sent there
			for(const char* name : {"MID-01", "CTR-AL", "CTR-RE"})
			{
				const auto to = run(docs, cmd("{\"op\":\"machine\",\"k\":0,\"t\":2,\"model\":" + std::to_string(*ed::mdMachineModel(name)) + "}"), clip, plays);
				const auto& kit = std::get<WorkingKit>(to.changes.at(0).after).kit;
				size_t others = 0;
				for(const auto& e : kitDelivery(k, kit).edits)
					others += e.kind == LiveEdit::Kind::Param && e.index >= 8;
				check(to.errors.empty() && !others && std::equal(kit.params[2].begin() + 8, kit.params[2].end(), k.params[2].begin() + 8),
					std::string(name) + " keeps the track's other two pages");
			}
			// the firmware's own 255 (a CC value that is off): every other edit of the kit goes on, and no CC carries it
			for(const size_t i : {9, 11, 13, 15, 19})
				midi.working->kit.params[2][i] = ed::g_mdOffValue;
			const auto& off = midi.working->kit;
			check(ed::validate(off).empty(), "a MIDI machine's CC values may be off");
			auto wrong = off;
			wrong.params[2][8] = ed::g_mdOffValue;
			check(!ed::validate(wrong).empty(), "a CC number may not");
			wrong = off;
			wrong.models[2] = sd;
			check(!ed::validate(wrong).empty(), "another machine's values may not");
			for(const std::string c : {R"("op":"level","t":2,"v":90)", R"("op":"level","t":4,"v":90)", R"("op":"param","t":4,"i":0,"v":44)", R"("op":"param","t":2,"i":9,"v":44)",
				R"("op":"kitName","name":"ABC")", R"("op":"machine","t":4,"model":)" "" })
			{
				const auto full = c.back() == ':' ? c + std::to_string(sd) : c;
				const auto e = run(midi, cmd("{\"k\":0," + full + "}"), clip, plays);
				check(e.errors.empty(), "with a MIDI machine's CC values off: " + full);
			}
			for(const char* name : {"MID-02", "CTR-AL", "CTR-DX", "TRX-SD", "ROM-01"})
			{
				const auto e = run(midi, cmd("{\"op\":\"machine\",\"k\":0,\"t\":2,\"model\":" + std::to_string(*ed::mdMachineModel(name)) + "}"), clip, plays);
				bool seven = e.errors.empty();
				if(seven)
					for(const auto& x : kitDelivery(off, std::get<WorkingKit>(e.changes.at(0).after).kit).edits)
						seven &= x.kind != LiveEdit::Kind::Param || x.value <= 127;
				check(seven, std::string("from CC values that are off to ") + name);
			}
			auto before = off;
			before.params[2].fill(5);
			for(const auto& x : kitDelivery(before, off).edits)
				check(x.kind != LiveEdit::Kind::Param || x.value <= 127, "off is never sent");
			const auto dump = ed::encodeMdKit(off);
			check(std::all_of(dump.begin() + 1, dump.end() - 1, [](const uint8_t b) { return b < 0x80; }), "a dump has seven bits");
			const auto read = ed::decodeMdKit(dump);
			check(read && read->params[2][9] == 127 && ed::mdSameKitSound(*read, off), "a CC value that is off is 127 in the dump, as in the machine's own, and the kit is the same");
		}
		const auto bytes = liveEditSysex(d.edits[0]);
		check(bytes.size() == 12 && bytes[6] == 0x5b && bytes[7] == 2 && bytes[8] == (sd & 0x7f) && bytes[9] == 0
			&& bytes[10] == 0 && bytes[11] == 0xf7, "assign machine message (manual Appendix C)");

		const auto rom = *ed::mdMachineModel("ROM-05");
		const auto romBytes = ed::mdAssignMachine(0, rom, ed::MdMachineInit::Synthesis);
		check(romBytes[8] == 4 && romBytes[9] == 1, "UW machines set c = 1");

		r = run(docs, cmd(R"({"op":"machine","k":0,"t":2,"model":5})"), clip, plays);
		check(!r.errors.empty(), "an undefined machine id is refused");

		r = run(docs, cmd(R"({"op":"lfo","k":0,"t":1,"field":"shape2","v":4})"), clip, plays);
		d = kitDelivery(k, std::get<WorkingKit>(r.changes.at(0).after).kit);
		check(d.edits.size() == 1 && d.edits[0].kind == LiveEdit::Kind::Lfo, "LFO shape is one live edit");
		const auto lfo = liveEditSysex(d.edits[0]);
		check(lfo.size() == 10 && lfo[6] == 0x62 && lfo[7] == ((1 << 3) | 3) && lfo[8] == 4, "set LFO message");
		r = run(docs, cmd(R"({"op":"lfo","k":0,"t":1,"field":"shape2","v":6})"), clip, plays);
		check(!r.errors.empty(), "LFO shape 6 is refused");

		r = run(docs, cmd(R"({"op":"masterFx","k":0,"fx":"rhythmEcho","i":3,"v":10})"), clip, plays);
		d = kitDelivery(k, std::get<WorkingKit>(r.changes.at(0).after).kit);
		const auto fx = liveEditSysex(d.edits.at(0));
		check(fx[6] == 0x5d && fx[7] == 3 && fx[8] == 10, "rhythm echo parameter is 0x5d");

		r = run(docs, cmd(R"({"op":"group","k":0,"t":4,"kind":"mute","target":5})"), clip, plays);
		check(r.errors.empty() && std::get<WorkingKit>(r.changes[0].after).kit.muteGroups[4] == 5, "mute group");
		r = run(docs, cmd(R"({"op":"group","k":0,"t":4,"kind":"mute","target":4})"), clip, plays);
		check(!r.errors.empty(), "a track cannot group with itself");

		r = run(docs, cmd(R"({"op":"kitName","k":0,"name":"DUB ROOM"})"), clip, plays);
		d = kitDelivery(k, std::get<WorkingKit>(r.changes.at(0).after).kit);
		check(d.edits.size() == 1 && d.edits[0].kind == LiveEdit::Kind::KitName
			&& liveEditSysex(d.edits[0]).size() == 24, "kit name is 0x55 with 16 bytes");

		// Copy / paste a sound between tracks.
		r = run(docs, cmd(R"({"op":"copySound","k":0,"t":0})"), clip, plays);
		check(clip.sound && r.changes.empty(), "copy sound");
		r = run(docs, cmd(R"({"op":"pasteSound","k":0,"t":9})"), clip, plays);
		const auto& pasted = std::get<WorkingKit>(r.changes.at(0).after).kit;
		check(pasted.models[9] == k.models[0] && pasted.params[9] == k.params[0] && pasted.lfos[9].track == 9,
			"paste sound copies machine and values, the LFO targets its new track");

		// A finished sound of the host's onto a track (deskSounds.h).
		using Sounds = deskCore::Sounds<ed::MdKit>;
		check(!MdModel::catalogue().find("sounds") && !run(docs, cmd(R"({"op":"soundPut","k":0,"t":9,"n":0})"), clip, plays).errors.empty(), "no sounds without a host that gives them");
		auto from = k;
		from.models[4] = k.models[1];
		for(size_t i = 0; i < 24; ++i)
			from.params[4][i] = uint8_t(100 - i);
		from.levels[4] = uint8_t(k.levels[9] ^ 1);
		from.lfos[4].track = 4;
		Sounds::provide([from] { Sounds::List l; l.kits = {from}; l.sounds = {{"FM snare drum", "snare", "EFM UW", "EFM-SD", 0, 4, 70}}; return l; });
		const auto catalogue = MdModel::catalogue();
		const auto* sounds = catalogue.find("sounds");
		check(sounds && sounds->asArray().size() == 1 && sounds->asArray()[0].find("name")->asString() == "FM snare drum" && sounds->asArray()[0].find("kind")->asString() == "snare",
			"the catalogue names the sounds and their kinds");
		const auto hex = sounds->asArray()[0].find("values")->asString();
		check(hex.size() == 48 && hex.substr(0, 4) == "6463" && hex.substr(34, 2) == "46" && hex.substr(46) == "4d", "and their values, with the list's VOL: " + hex);
		r = run(docs, cmd(R"({"op":"soundPut","k":0,"t":9,"n":0})"), clip, plays);
		check(r.changes.size() == 1 && r.note.rfind("Put FM snare drum (EFM UW) onto ", 0) == 0, "a sound goes onto a track in one change");
		const auto& put = std::get<WorkingKit>(r.changes.at(0).after).kit;
		check(put.models[9] == from.models[4] && put.params[9][0] == 100 && put.params[9][23] == 77 && put.params[9][17] == 70 && put.lfos[9].track == 9,
			"with its machine and every value, the VOL from the list, the LFO on its own track");
		check(put.levels[9] == k.levels[9] && put.muteGroups == k.muteGroups && put.models[8] == k.models[8] && put.params[8] == k.params[8],
			"the track keeps its LEVEL and its groups, the others stay");
		check(!run(docs, cmd(R"({"op":"soundPut","k":0,"t":9,"n":1})"), clip, plays).errors.empty(), "a sound that is not there is refused");
		Sounds::provide({});
	}

	// revertTrack: a track of the kit that plays goes back to how the kit's slot stores it, in one change.
	void testRevertTrack()
	{
		auto docs = fixtureDocs();
		Clipboard clip;
		const EditContext plays{uint8_t{0}};
		const auto stored = docs.kits[0];
		docs.working = WorkingKit{stored};
		check(run(docs, cmd(R"({"op":"revertTrack","k":0,"t":3})"), clip, plays).changes.empty(), "a track as stored: nothing to revert, no step");
		// edit track 3 in every way revertTrack names, and track 5 once
		auto k = stored;
		k.params[3][2] = static_cast<uint8_t>(k.params[3][2] ^ 0x15);
		k.params[3][12] = static_cast<uint8_t>(k.params[3][12] ^ 0x21);
		k.params[3][17] = static_cast<uint8_t>(k.params[3][17] ^ 0x31);
		k.levels[3] = static_cast<uint8_t>(k.levels[3] ^ 0x11);
		k.models[3] = *ed::mdMachineModel("EFM-SD") == k.models[3] ? *ed::mdMachineModel("TRX-BD") : *ed::mdMachineModel("EFM-SD");
		k.lfos[3].shape1 = static_cast<uint8_t>((k.lfos[3].shape1 + 1) % 6);
		k.lfos[3].state[0] = static_cast<uint8_t>(k.lfos[3].state[0] ^ 1);
		k.muteGroups[3] = k.muteGroups[3] == 5 ? 6 : 5;
		k.params[5][1] = static_cast<uint8_t>(k.params[5][1] ^ 0x0f);
		docs.working = WorkingKit{k};
		auto r = run(docs, cmd(R"({"op":"revertTrack","k":0,"t":3})"), clip, plays);
		check(r.errors.empty() && r.changes.size() == 1 && !r.note.empty(), "revertTrack: one change of the working kit");
		const auto& after = std::get<WorkingKit>(r.changes[0].after).kit;
		check(std::get<WorkingKit>(r.changes[0].before).kit == k, "its before is the kit as it was edited");
		check(after.models[3] == stored.models[3] && after.params[3] == stored.params[3] && after.levels[3] == stored.levels[3]
			&& after.lfos[3].shape1 == stored.lfos[3].shape1 && after.lfos[3].track == stored.lfos[3].track
			&& after.lfos[3].param == stored.lfos[3].param && after.muteGroups[3] == stored.muteGroups[3], "the track's values are the slot's");
		check(after.lfos[3].state == k.lfos[3].state, "the LFO's running state stays the machine's");
		check(after.params[5] == k.params[5] && after.params[2] == k.params[2] && after.masterFx == k.masterFx && after.name == k.name,
			"no other track, no master effect and not the name moved");
		check(after.position == 0 && docs.kits[0] == stored, "the slot is not touched");
		docs.kits.erase(0);
		check(!run(docs, cmd(R"({"op":"revertTrack","k":0,"t":3})"), clip, plays).errors.empty(), "a slot not read yet is refused");
		check(!run(fixtureDocs(), cmd(R"({"op":"revertTrack","k":0,"t":16})"), clip, plays).errors.empty(), "track 17 is refused");
	}

	void testSongEdits()
	{
		auto docs = fixtureDocs();
		Clipboard clip;
		// Song 1 is END only: insert a pattern row before it.
		auto r = run(docs, cmd(R"({"op":"rowInsert","s":1,"i":0,
			"row":{"kind":"pattern","pattern":3,"repeats":1,"start":0,"end":16,"tempo":null,"mutes":[]}})"), clip);
		check(r.errors.empty() && r.changes.size() == 1, "insert a row");
		auto song = std::get<ed::MdSong>(r.changes[0].after);
		check(song.rows.size() == 2 && song.rows[0].pattern == 3 && song.rows[0].repeats == 1, "row landed first");
		docs.set(song);

		r = run(docs, cmd(R"({"op":"rowInsert","s":1,"i":1,"row":{"kind":"pattern","pattern":4,"repeats":0,
			"start":0,"end":16,"tempo":120,"mutes":[2]}})"), clip);
		docs.set(r.changes.at(0).after);
		// A loop back to row 0 after two rows.
		r = run(docs, cmd(R"({"op":"rowInsert","s":1,"i":2,"row":{"kind":"loop","target":0,"repeats":1}})"), clip);
		check(r.errors.empty(), "insert a loop");
		docs.set(r.changes.at(0).after);
		// Inserting before the loop's target moves the target with its row.
		r = run(docs, cmd(R"({"op":"rowInsert","s":1,"i":0,"row":{"kind":"pattern","pattern":7,"repeats":0,
			"start":0,"end":16,"tempo":null,"mutes":[]}})"), clip);
		check(r.errors.empty(), "insert at the top");
		song = std::get<ed::MdSong>(r.changes.at(0).after);
		check(song.rows[3].target == 1 && ed::songRowKind(song.rows[3], 3) == ed::MdSongRowKind::Loop,
			"loop target follows its row");
		docs.set(song);

		r = run(docs, cmd(R"({"op":"rowDelete","s":1,"i":4})"), clip);
		check(!r.errors.empty(), "END cannot be deleted");
		r = run(docs, cmd(R"({"op":"rowSet","s":1,"i":1,"row":{"kind":"pattern","pattern":200,"repeats":0,
			"start":0,"end":16,"tempo":null,"mutes":[]}})"), clip);
		check(!r.errors.empty() && r.changes.empty(), "pattern 200 is refused with the contract's path");
		// Rows now: A08, A04, A05, LOOP -> 1, END. Move A08 behind A05.
		r = run(docs, cmd(R"({"op":"rowMove","s":1,"from":0,"to":2})"), clip);
		check(r.errors.empty(), "move a row");
		song = std::get<ed::MdSong>(r.changes.at(0).after);
		check(song.rows[2].pattern == 7 && song.rows[0].pattern == 3 && song.rows[3].target == 0,
			"moved row lands, the loop still targets A04");
		r = run(docs, cmd(R"({"op":"copyRow","s":1,"i":1})"), clip);
		r = run(docs, cmd(R"({"op":"pasteRow","s":1,"i":1})"), clip);
		check(r.errors.empty() && std::get<ed::MdSong>(r.changes.at(0).after).rows.size() == 6, "paste a row");

		// The rows a loop repeats, one after the other: the loop stays one, and goes with the last of them.
		const auto kinds = [](const ed::MdSong& _s)
		{
			std::string out;
			for(size_t i = 0; i < _s.rows.size(); ++i)
				switch(ed::songRowKind(_s.rows[i], i))
				{
				case ed::MdSongRowKind::Pattern: out += "P "; break;
				case ed::MdSongRowKind::Loop: out += "L" + std::to_string(_s.rows[i].target) + " "; break;
				case ed::MdSongRowKind::Jump: out += "J "; break;
				case ed::MdSongRowKind::Halt: out += "H "; break;
				default: out += "E"; break;
				}
			return out;
		};
		const auto edit = [&](const ed::json::Value& _c)
		{
			r = run(docs, _c, clip);
			if(!r.errors.empty() || r.changes.empty())
				return r.errors.empty() ? std::string("nothing") : "refused: " + r.errors[0];
			docs.set(r.changes[0].after);
			return kinds(std::get<ed::MdSong>(r.changes[0].after));
		};
		const auto is = [](const std::string& _got, const std::string& _want, const char* _what) { check(_got == _want, std::string(_what) + ": " + _got); };
		is(kinds(docs.songs.at(1)), "P P P L1 E", "the song before");
		is(edit(cmd(R"({"op":"rowMove","s":1,"from":3,"to":2})")), "P P L1 P E", "the loop one row up");
		is(edit(cmd(R"({"op":"rowMove","s":1,"from":2,"to":1})")), "P L0 P P E", "over its first row: it repeats the row above it");
		is(edit(cmd(R"({"op":"rowMove","s":1,"from":1,"to":0})")), "refused: A loop needs a row above it to go back to", "to the top");
		is(edit(cmd(R"({"op":"rowMove","s":1,"from":0,"to":1})")), "refused: A loop needs a row above it to go back to", "its only row below it");
		is(edit(cmd(R"({"op":"copyRow","s":1,"i":1})")), "nothing", "copy the loop");
		is(edit(cmd(R"({"op":"pasteRow","s":1,"i":0})")), "refused: A loop needs a row above it to go back to", "paste it at the top");
		is(edit(cmd(R"({"op":"rowDelete","s":1,"i":0})")), "P P E", "a loop goes with the only row it repeats");

		// A dump whose last row is no END: it is refused, and nothing is read behind it.
		auto endless = docs.songs.at(1);
		endless.rows.pop_back();
		docs.set(endless);
		is(kinds(docs.songs.at(1)), "P P ", "a song without END");
		is(edit(cmd(R"({"op":"rowDelete","s":1,"i":1})")), "refused: $: the last row must be END", "its last row stays, and nothing behind it is read");

		// The 256-row song is full.
		r = run(docs, cmd(R"({"op":"rowInsert","s":0,"i":0,"row":{"kind":"halt"}})"), clip);
		check(!r.errors.empty(), "a 257th row is refused");
	}

	void testGlobal()
	{
		auto docs = fixtureDocs();
		Clipboard clip;
		auto r = run(docs, cmd(R"({"op":"route","t":0,"out":"MAIN"})"), clip);
		const auto before = *docs.global;
		if(!r.changes.empty())
		{
			const auto d = globalDelivery(before, std::get<ed::MdGlobal>(r.changes[0].after));
			check(d.edits.size() == 1 && liveEditSysex(d.edits[0])[6] == 0x5c, "routing is 0x5c");
		}
		r = run(docs, cmd(R"({"op":"tempo","bpm":126.5})"), clip);
		check(r.errors.empty() && std::get<ed::MdGlobal>(r.changes.at(0).after).tempo == 3036, "tempo x 24");
		const auto d = globalDelivery(before, std::get<ed::MdGlobal>(r.changes.at(0).after));
		const auto t = liveEditSysex(d.edits.at(0));
		check(t[6] == 0x61 && ((t[7] << 7) | t[8]) == 3036, "set tempo message");
		r = run(docs, cmd(R"({"op":"tempo","bpm":301})"), clip);
		check(!r.errors.empty(), "301 BPM is refused");
	}

	void testHistory()
	{
		auto docs = fixtureDocs();
		Clipboard clip;
		History h;
		const auto original = docs.patterns[1];
		for(int s = 0; s < 3; ++s)
		{
			auto r = run(docs, cmd("{\"op\":\"trig\",\"p\":1,\"t\":0,\"s\":" + std::to_string(s) + "}"), clip);
			docs.set(r.changes.at(0).after);
			h.record(r.changes, 0);
		}
		check(h.size() == 3, "three commands, three steps");
		// Undo and redo are next() then done() with what was delivered (all of it here).
		const auto undo = [&h] { auto c = h.next(History::Direction::Undo); if(c) h.done(History::Direction::Undo, *c); return c; };
		const auto redo = [&h] { auto c = h.next(History::Direction::Redo); if(c) h.done(History::Direction::Redo, *c); return c; };
		auto u = undo();
		check(u && u->size() == 1, "undo returns the step");
		docs.set(u->at(0).after);
		u = undo();
		docs.set(u->at(0).after);
		u = undo();
		docs.set(u->at(0).after);
		check(docs.patterns[1] == original && !h.canUndo() && h.canRedo(), "three undos restore the pattern");
		auto re = redo();
		docs.set(re->at(0).after);
		check(ed::hasTrig(docs.patterns[1], 0, 0) != ed::hasTrig(original, 0, 0), "redo re-applies");

		// A drag: one gesture, one undo step, first before + last after.
		History g;
		const auto start = docs.patterns[1];
		for(int v = 10; v < 20; ++v)
		{
			auto r = run(docs, cmd("{\"op\":\"trig\",\"p\":1,\"t\":1,\"s\":" + std::to_string(v) + "}"), clip);
			docs.set(r.changes.at(0).after);
			g.record(r.changes, 77);
		}
		check(g.size() == 1, "a gesture is one undo step");
		// P6: only delivered changes are recorded: an undo that delivers nothing leaves no redo step.
		{
			History d;
			const auto r = run(docs, cmd(R"({"op":"trig","p":1,"t":2,"s":0})"), clip);
			d.record(r.changes, 0);
			d.done(History::Direction::Undo, {});
			check(!d.canUndo() && !d.canRedo(), "an undo nothing of which was delivered is not redoable");
		}
		const auto step = g.next(History::Direction::Undo);
		check(step && std::get<ed::MdPattern>(step->at(0).after) == start, "undoing the gesture restores its start");
	}

	// DESIGN-generators.md §4.3: the two plain edits the generators and the mutation hand their values to.
	// steps: rows of {t, on, acc?} in a range, one pattern change; params: many kit values, one working-kit change.
	void testStepsAndParams()
	{
		auto docs = fixtureDocs();
		Clipboard clip;
		const auto steps = [](const std::string& _rows, const std::string& _extra = "") { return cmd(R"({"op":"steps","p":0,"rows":)" + _rows + _extra + "}"); };
		const auto& full = docs.patterns[0];	// 64 locks
		// A track with a locked trig: turning that step off drops its locks, a kept step keeps them.
		size_t lt = 16, ls = 0, lp = 0;
		[&]
		{
			for(size_t t = 0; t < 16; ++t)
				for(size_t s = 0; s < ed::visibleSteps(full); ++s)
					for(size_t i = 0; i < 24; ++i)
						if(ed::hasTrig(full, t, s) && ed::lockValue(full, t, i, s))
						{
							lt = t; ls = s; lp = i;
							return;
						}
		}();
		check(lt < 16, "pattern A01 has a locked trig");
		if(lt == 16)
			return;
		std::string on, keepOn;
		uint64_t want = 0;
		for(size_t s = 0; s < ed::visibleSteps(full); ++s)
		{
			if(ed::hasTrig(full, lt, s) && s != ls)
			{
				on += (on.empty() ? "" : ",") + std::to_string(s);
				want |= uint64_t{1} << s;
			}
		}
		const auto rowsOf = [&](const std::string& _on) { return "[{\"t\":" + std::to_string(lt) + ",\"on\":[" + _on + "]}]"; };
		auto r = run(docs, steps(rowsOf(on)), clip);
		check(r.errors.empty() && r.changes.size() == 1 && pat(r).trigs[lt] == want && !ed::lockValue(pat(r), lt, lp, ls)
			&& ed::validate(pat(r)).empty(), "steps: the step turned off loses its locks");
		bool kept = true;
		for(size_t s = 0; s < ed::visibleSteps(full); ++s)
			for(size_t i = 0; i < 24; ++i)
				if(s != ls)
					kept &= ed::lockValue(pat(r), lt, i, s) == ed::lockValue(full, lt, i, s);
		check(kept, "steps: every step kept on keeps its locks");
		for(size_t t = 0; t < 16; ++t)
			kept &= t == lt || (pat(r).trigs[t] == full.trigs[t] && pat(r).lockMasks[t] == full.lockMasks[t]);
		check(kept, "steps: tracks without a row stay");
		keepOn = on + (on.empty() ? "" : ",") + std::to_string(ls);
		r = run(docs, steps(rowsOf(keepOn)), clip);
		check(r.errors.empty() && r.changes.empty(), "steps: the same steps change nothing");

		// A range: only [from, to) moves; one change for 16 rows (one dump, one undo step).
		const auto& p1 = docs.patterns[1];
		std::string all = "[";
		for(int t = 0; t < 16; ++t)
			all += std::string(t ? "," : "") + "{\"t\":" + std::to_string(t) + ",\"on\":[" + std::to_string(16 + t % 4) + ",20,28]}";
		all += "]";
		r = run(docs, cmd(R"({"op":"steps","p":1,"from":16,"to":32,"rows":)" + all + "}"), clip);
		bool range = r.errors.empty() && r.changes.size() == 1;
		for(size_t t = 0; range && t < 16; ++t)
			for(size_t s = 0; s < 64; ++s)
			{
				const bool in = s >= 16 && s < 32;
				const bool on2 = s == 16 + t % 4 || s == 20 || s == 28;
				range &= ed::hasTrig(pat(r), t, s) == (in ? on2 : ed::hasTrig(p1, t, s));
			}
		check(range, "steps: 16 rows in steps 17-32, one change, the steps outside the range stay");

		// Accents: exactly acc in the range; EDIT ALL leaves them and says so.
		r = run(docs, cmd(R"({"op":"steps","p":1,"from":0,"to":16,"rows":[{"t":2,"on":[0,4,8,12],"acc":[4,12]}]})"), clip);
		check(r.errors.empty() && (pat(r).trackAccent[2] & 0xffff) == ((1u << 4) | (1u << 12)) && (pat(r).trigs[2] & 0xffff) == 0x1111,
			"steps: acc sets the track's accents in the range");
		{
			auto d2 = docs;
			d2.patterns[1].accentEditAll = 1;
			d2.patterns[1].trackAccent[2] = 0;
			const auto before = d2.patterns[1].accentPattern;
			r = run(d2, cmd(R"({"op":"steps","p":1,"from":0,"to":16,"rows":[{"t":2,"on":[0,4,8,12],"acc":[4,12]}]})"), clip);
			check(r.errors.empty() && r.changes.size() == 1 && pat(r).accentPattern == before && pat(r).trackAccent[2] == 0
				&& (pat(r).trigs[2] & 0xffff) == 0x1111 && r.note.find("All tracks") != std::string::npos, "steps: with EDIT ALL on, acc is refused with a note (accent is pattern-wide)");
		}
		check(!run(docs, cmd(R"({"op":"steps","p":1,"from":0,"to":16,"rows":[{"t":2,"on":[16]}]})"), clip).errors.empty(), "steps: a step outside the range is refused");
		check(!run(docs, cmd(R"({"op":"steps","p":1,"rows":[{"t":2,"on":[1]},{"t":2,"on":[2]}]})"), clip).errors.empty(), "steps: a track in two rows is refused");
		check(!run(docs, cmd(R"({"op":"steps","p":1,"rows":[{"t":2,"on":[1],"acc":[2]}]})"), clip).errors.empty(), "steps: an accent without a trig is refused");
		check(!run(docs, cmd(R"({"op":"steps","p":1,"rows":[]})"), clip).errors.empty(), "steps: no rows is refused");

		// Wave 3, the trig types: swingStep, markMode, accent / slide with on (a paint sets, it does not toggle).
		{
			auto d3 = docs;
			auto& q = d3.patterns[1];
			q.trigs[2] |= 1u << 4;
			q.trigs[2] &= ~(uint64_t{1} << 5);
			q.accentEditAll = q.slideEditAll = q.swingEditAll = 0;
			q.trackSwing[2] = q.trackAccent[2] = q.swingPattern = 0;
			r = run(d3, cmd(R"({"op":"swingStep","p":1,"t":2,"s":4,"on":true})"), clip);
			check(r.errors.empty() && pat(r).trackSwing[2] == (1u << 4) && pat(r).swingPattern == 0, "swingStep: the track's own swing row (EDIT ALL off)");
			r = run(d3, cmd(R"({"op":"swingStep","p":1,"t":2,"s":5,"on":true})"), clip);
			check(!r.errors.empty() && r.errors[0].find("no trig") != std::string::npos, "swingStep: a step without a trig is refused, as accent and slide");
			q.trackAccent[2] = 1u << 4;
			r = run(d3, cmd(R"({"op":"accent","p":1,"t":2,"s":4,"on":true})"), clip);
			check(r.errors.empty() && (r.changes.empty() || pat(r).trackAccent[2] == (1u << 4)), "accent on: true keeps an accent that is on (a paint, not a toggle)");
			r = run(d3, cmd(R"({"op":"accent","p":1,"t":2,"s":4,"on":false})"), clip);
			check(r.errors.empty() && pat(r).trackAccent[2] == 0, "accent on: false clears it");
			r = run(d3, cmd(R"({"op":"accent","p":1,"t":2,"s":4})"), clip);
			check(r.errors.empty() && pat(r).trackAccent[2] == 0, "accent without on toggles");
			r = run(d3, cmd(R"({"op":"markMode","p":1,"mark":"swing","all":true})"), clip);
			check(r.errors.empty() && pat(r).swingEditAll == 1 && pat(r).accentEditAll == 0 && pat(r).trackSwing == q.trackSwing, "markMode: swing EDIT ALL on, the tracks' own rows kept");
			q.swingEditAll = 1;
			r = run(d3, cmd(R"({"op":"swingStep","p":1,"t":2,"s":4,"on":true})"), clip);
			check(r.errors.empty() && pat(r).swingPattern == (1u << 4) && pat(r).trackSwing[2] == 0 && r.note.find("All tracks") != std::string::npos,
				"swingStep with EDIT ALL: the pattern-wide row, said in the note");
			r = run(d3, cmd(R"({"op":"markMode","p":1,"mark":"slide","all":true})"), clip);
			check(r.errors.empty() && pat(r).slideEditAll == 1 && pat(r).accentEditAll == 0, "markMode: slide for all tracks, accent untouched");
			check(run(d3, cmd(R"({"op":"markMode","p":1,"mark":"slide","all":false})"), clip).changes.empty(), "markMode: the flag it has already is no change");
			check(!run(d3, cmd(R"({"op":"markMode","p":1,"mark":"trig","all":true})"), clip).errors.empty(), "markMode: only accent, slide or swing");
		}
		check(!run(docs, cmd(R"({"op":"steps","p":1,"rows":[{"t":16,"on":[]}]})"), clip).errors.empty(), "steps: track 17 is refused");

		// params: one working-kit change, a CC for each value that changed and nothing else.
		const EditContext plays{uint8_t{0}};
		const auto& k = docs.kits[0];
		docs.working = WorkingKit{k};
		const int v1 = (k.params[1][2] + 9) & 127, v2 = (k.params[5][9] + 40) & 127;
		r = run(docs, cmd("{\"op\":\"params\",\"k\":0,\"values\":[[1,2," + std::to_string(v1) + "],[5,9," + std::to_string(v2) + "],[3,4,"
			+ std::to_string(k.params[3][4]) + "]]}"), clip, plays);
		check(r.errors.empty() && r.changes.size() == 1, "params: one working-kit change");
		auto d = kitDelivery(k, std::get<WorkingKit>(r.changes[0].after).kit);
		check(d.edits.size() == 2 && d.edits[0].kind == LiveEdit::Kind::Param && d.edits[1].kind == LiveEdit::Kind::Param
			&& d.edits[0].track == 1 && d.edits[0].index == 2 && d.edits[0].value == v1 && d.edits[1].track == 5 && d.edits[1].value == v2,
			"params: two CCs for the two changed values, none for the unchanged one");
		check(!run(docs, cmd(R"({"op":"params","k":0,"values":[[1,24,3]]})"), clip, plays).errors.empty(), "params: parameter 25 is refused");
		check(!run(docs, cmd(R"({"op":"params","k":0,"values":[[1,2,128]]})"), clip, plays).errors.empty(), "params: 128 is refused");
		check(!run(docs, cmd(R"({"op":"params","k":0,"values":[[1,2]]})"), clip, plays).errors.empty(), "params: a pair is refused");
		check(!run(docs, cmd(R"({"op":"params","k":1,"values":[[1,2,3]]})"), clip, plays).errors.empty(), "params: a kit that does not play is refused");

		// A mutation trial: three applies from the base with one gesture are one undo step back to the base.
		History h;
		auto trial = docs;
		for(int n = 0; n < 3; ++n)
		{
			r = run(trial, cmd("{\"op\":\"params\",\"k\":0,\"values\":[[0,0," + std::to_string(10 + n) + "],[0,1," + std::to_string(20 + n) + "]]}"), clip, plays);
			trial.set(r.changes.at(0).after);
			h.record(r.changes, 42);
		}
		const auto undo = h.next(History::Direction::Undo);
		check(h.size() == 1 && undo && std::get<WorkingKit>(undo->at(0).after).kit == k, "params: a three-apply trial with one g is one undo step, back to the base");

		// A live GEN run (DESIGN-generators.md §4.6): every change of the GEN bar sends steps at once, each from
		// the pattern the last one made, all with the run's g: one undo step back to the pattern before the run.
		// The next run (another g) is its own step.
		{
			History hg;
			auto live = docs;
			const auto before = live.patterns[1];
			for(int n = 0; n < 4; ++n)
			{
				const auto rows = "[{\"t\":3,\"on\":[" + std::to_string(n) + "," + std::to_string(n + 4) + ",12]}" + (n == 3 ? ",{\"t\":5,\"on\":[1,9]}" : "") + "]";
				r = run(live, cmd(R"({"op":"steps","p":1,"from":0,"to":16,"rows":)" + rows + "}"), clip);
				check(r.errors.empty() && r.changes.size() == 1, "steps: a live GEN change is one pattern change");
				if(r.changes.empty())
					return;
				live.set(r.changes.at(0).after);
				hg.record(r.changes, 77);
			}
			const auto u = hg.next(History::Direction::Undo);
			check(hg.size() == 1 && u && std::get<ed::MdPattern>(u->at(0).after) == before, "steps: a four-change GEN run with one g (one change on two tracks) is one undo step, back to the pattern before the run");
			r = run(live, cmd(R"({"op":"steps","p":1,"from":0,"to":16,"rows":[{"t":3,"on":[2]}]})"), clip);
			hg.record(r.changes, 78);
			check(hg.size() == 2, "steps: the next run (another g) is its own undo step");
		}
	}

	// Through the Desk: a whole-pattern generator (16 rows) is one pattern dump and one undo step; a
	// mutation trial (three params with one g) is CCs only and one undo step back to the base.
	// DESIGN-generators.md §7: rotate a track (Alt + arrows) and double the pattern, one pattern change each.
	void testRotateAndDouble()
	{
		auto docs = fixtureDocs();
		Clipboard clip;
		const auto& full = docs.patterns[0];
		size_t lt = 0;
		while(lt < 15 && full.lockMasks[lt] == 0)
			++lt;
		const size_t len = std::min<size_t>(full.length, ed::visibleSteps(full));
		const auto rot = [&](const Documents& _d, const int _by) { return run(_d, cmd("{\"op\":\"rotate\",\"p\":0,\"t\":" + std::to_string(lt) + ",\"by\":" + std::to_string(_by) + "}"), clip); };
		auto r = rot(docs, 1);
		bool moved = r.errors.empty() && r.changes.size() == 1 && full.lockMasks[lt] != 0;
		for(size_t s = 0; moved && s < len; ++s)
		{
			const auto to = (s + 1) % len;
			moved &= ed::hasTrig(pat(r), lt, to) == ed::hasTrig(full, lt, s) && ((pat(r).trackAccent[lt] >> to & 1) == (full.trackAccent[lt] >> s & 1));
			for(size_t i = 0; i < 24; ++i)
				moved &= ed::lockValue(pat(r), lt, i, to) == ed::lockValue(full, lt, i, s);
		}
		for(size_t t = 0; t < 16; ++t)
			moved &= t == lt || (pat(r).trigs[t] == full.trigs[t] && pat(r).lockMasks[t] == full.lockMasks[t]);
		check(moved && ed::usedLockRows(pat(r)) == ed::usedLockRows(full) && ed::validate(pat(r)).empty(),
			"rotate: the track's trigs, accents and locks move one step later, wrapping at the length; other tracks stay");
		auto later = docs;
		later.set(r.changes.at(0).after);
		r = rot(later, -1);
		check(r.errors.empty() && pat(r) == full, "rotate: one step later then one earlier is the pattern again");
		check(rot(docs, int(len)).changes.empty(), "rotate: by the length changes nothing");
		{
			History h;
			auto d = docs;
			for(int n = 0; n < 3; ++n)
			{
				r = rot(d, 1);
				d.set(r.changes.at(0).after);
				h.record(r.changes, 77);
			}
			const auto undo = h.next(History::Direction::Undo);
			check(h.size() == 1 && undo && std::get<ed::MdPattern>(undo->at(0).after) == full, "rotate: a train of presses with one g is one undo step");
		}

		// Double: 16 steps (total 16) become 32 (total 32), the new half a copy of the first.
		auto d2 = docs;
		auto& q = d2.patterns[0];
		q.length = 16;
		q.scale = 0;
		r = run(d2, cmd(R"({"op":"doublePattern","p":0})"), clip);
		bool copied = r.errors.empty() && r.changes.size() == 1 && pat(r).length == 32 && ed::visibleSteps(pat(r)) == 32;
		for(size_t t = 0; copied && t < 16; ++t)
			for(size_t s = 0; s < 16; ++s)
			{
				copied &= ed::hasTrig(pat(r), t, s) == ed::hasTrig(q, t, s) && ed::hasTrig(pat(r), t, s + 16) == ed::hasTrig(q, t, s);
				copied &= accentOn(pat(r), t, s + 16) == accentOn(q, t, s) && slideOn(pat(r), t, s + 16) == slideOn(q, t, s);
				for(size_t i = 0; i < 24; ++i)
					copied &= ed::lockValue(pat(r), t, i, s + 16) == ed::lockValue(q, t, i, s) && ed::lockValue(pat(r), t, i, s) == ed::lockValue(q, t, i, s);
			}
		check(copied && ed::validate(pat(r)).empty(), "doublePattern: length and total 16 -> 32, every track's trigs, marks and locks copied into the new half");
		check(r.note.find("16 to 32") != std::string::npos, "doublePattern: the note says what it did");
		q.length = 48;
		q.scale = 3;
		check(!run(d2, cmd(R"({"op":"doublePattern","p":0})"), clip).errors.empty(), "doublePattern: 48 steps cannot double (64 is the longest)");
		q.extended = false;
		q.length = 32;
		q.scale = 1;
		check(!run(d2, cmd(R"({"op":"doublePattern","p":0})"), clip).errors.empty(), "doublePattern: above 32 steps needs EXTENDED");
	}

	void testStepsAndParamsDesk()
	{
		std::vector<std::vector<uint8_t>> wire;
		std::vector<Value> page;
		std::vector<std::array<uint8_t, 3>> params;
		double now = 0;
		Desk::Port port;
		port.device.sendSysex = [&](const std::vector<uint8_t>& _b) { wire.push_back(_b); };
		port.device.sendKitParam = [&](uint8_t _t, uint8_t _i, uint8_t _v) { params.push_back({_t, _i, _v}); };
		port.toPage = [&](const Value& _m) { page.push_back(_m); g_published.push_back(_m); };
		port.device.nowMs = [&] { return now; };
		Desk desk(port);
		desk.onTelemetry(Telemetry{});
		const auto status = [](const ed::MdStatus _p, const uint8_t _v)
		{
			return std::vector<uint8_t>{0xf0, 0x00, 0x20, 0x3c, 0x02, 0x00, 0x72, static_cast<uint8_t>(_p), _v, 0xf7};
		};
		const auto undoCount = [&]
		{
			for(auto it = page.rbegin(); it != page.rend(); ++it)
				if(const auto* t = it->find("type"); t && t->asString() == "machine")
					return static_cast<int>(it->find("doc")->find("history")->find("undoCount")->asNumber());
			return -1;
		};
		desk.onPageMessage(cmd(R"({"op":"ready"})"));
		auto pattern = *ed::decodeMdPattern(load("programmed_pattern_1.syx"));
		const auto kit = *ed::decodeMdKit(load("programmed_kit_0.syx"));
		pattern.kit = kit.position;
		desk.onDeviceSysex(status(ed::MdStatus::Pattern, pattern.position));
		desk.onDeviceSysex(status(ed::MdStatus::Kit, kit.position));
		desk.onDeviceSysex(status(ed::MdStatus::LockMode, 1));
		desk.onDeviceSysex(ed::encodeMdPattern(pattern));
		desk.onDeviceSysex(ed::encodeMdKit(kit));
		now = 100;
		wire.clear();
		const int undo0 = undoCount();
		std::string rows = "[";
		for(int t = 0; t < 16; ++t)
			rows += std::string(t ? "," : "") + "{\"t\":" + std::to_string(t) + ",\"on\":[0," + std::to_string(4 + t % 8) + "]}";
		desk.onPageMessage(cmd("{\"op\":\"steps\",\"p\":1,\"from\":0,\"to\":16,\"rows\":" + rows + "],\"g\":300,\"id\":1}"));
		size_t dumps = 0;
		for(const auto& w : wire)
			dumps += ed::mdDumpCommand(w) == ed::g_mdPatternDump;
		check(dumps == 1 && undoCount() == undo0 + 1, "steps through the desk: 16 rows are one pattern dump and one undo step");
		const auto sent = *ed::decodeMdPattern(wire.at(0));
		check(ed::hasTrig(sent, 15, 11) && ed::hasTrig(sent, 0, 0), "the dump carries every row");
		// B-025: the dump reloads the kit that plays; what follows waits until the machine has applied it
		now = 3000;
		desk.tick();
		params.clear();
		wire.clear();
		const int undo1 = undoCount();
		for(int n = 0; n < 3; ++n)
			desk.onPageMessage(cmd("{\"op\":\"params\",\"k\":0,\"values\":[[2,0," + std::to_string(30 + n) + "],[2,1," + std::to_string(kit.params[2][1])
				+ "]],\"g\":301,\"id\":" + std::to_string(10 + n) + "}"));
		bool ccOnly = true;
		for(const auto& w : wire)
			ccOnly &= ed::mdDumpCommand(w) != ed::g_mdKitDump;
		check(ccOnly && params.size() == 3 && params[2] == std::array<uint8_t, 3>{2, 0, 32} && undoCount() == undo1 + 1,
			"a params trial: one CC per changed value per apply, no kit dump, one undo step");
		params.clear();
		desk.onPageMessage(cmd(R"({"op":"undo","id":20})"));
		check(params.size() == 1 && params[0] == std::array<uint8_t, 3>{2, 0, kit.params[2][0]} && desk.documents().working->kit.params[2] == kit.params[2],
			"undo returns the trial to the base in one step");
		// 0.3.5: the Song page's PATTERN | SONG switch: SET STATUS 0x10, then the status asked for (the page shows the answer)
		now = 6000;
		desk.tick();
		wire.clear();
		desk.onPageMessage(cmd(R"({"op":"seqMode","song":false,"id":30})"));
		now = 9000;
		desk.tick();
		const auto has = [&](const std::vector<uint8_t>& _m) { return std::find(wire.begin(), wire.end(), _m) != wire.end(); };
		check(has(ed::mdSetStatus(ed::MdStatus::SequencerMode, 0)) && has(ed::mdStatusRequest(ed::MdStatus::SequencerMode)),
			"seqMode: SET STATUS sequencer mode, then the status asked for");
	}

	// DESIGN-edit-flow.md: paced, latest wins, one read-back at quiet.
	void testPushSlot()
	{
		PushSlot<int> slot;
		using R = PushSlot<int>::ReadBack;
		using D = PushSlot<int>::Due;
		const deskCore::PushPolicy p{200, 150};
		check(slot.onReadBack(1) == R::NotWaiting, "a refresh while idle");
		check(slot.want(1, 0, p), "first edit goes out at once");
		check(!slot.want(2, 16, p) && !slot.want(3, 33, p) && slot.next() == 3, "later edits wait, the latest wins");
		check(slot.due(100, p) == D::Nothing, "no dump before the interval, no read-back mid-gesture");
		check(slot.due(200, p) == D::Send && slot.takeNext(200) == 3 && !slot.next(), "the waiting value goes after 200 ms");
		check(slot.onReadBack(1) == R::Other, "an older value does not confirm");
		check(!slot.want(4, 250, p) && slot.due(399, p) == D::Nothing && slot.due(400, p) == D::Send, "the next dump 200 ms after the last");
		slot.takeNext(400);
		check(slot.due(399 + 1, p) == D::ReadBack, "the read-back once the gesture is quiet (150 ms since the last edit)");
		check(slot.inFlight() == 4, "the last value is the one in flight");
		slot.askedBack(350);
		check(slot.due(400, p) == D::Nothing, "asked once");
		check(!slot.timedOut(2000, 2000) && slot.timedOut(2351, 2000), "the timeout counts from the ask");
		check(slot.onReadBack(3) == R::Other && slot.onReadBack(4) == R::Confirmed && !slot.busy(), "the last value confirms: idle");
		// 60 edits a second for 2 s: at most 5 dumps a second, one read-back.
		int dumps = 0, asks = 0;
		for(int ms = 1000; ms < 3500; ms += 2)
		{
			if(ms < 3000 && ms % 16 == 0 && slot.want(ms, ms, p)) ++dumps;
			switch(slot.due(ms, p))
			{
			case D::Send: slot.takeNext(ms); ++dumps; break;
			case D::ReadBack: slot.askedBack(ms); ++asks; break;
			case D::Nothing: break;
			}
		}
		check(dumps <= 11 && dumps >= 9 && asks == 1 && slot.inFlight() && *slot.inFlight() == 2992, "a 2 s draw: "
			+ std::to_string(dumps) + " dumps, 1 read-back, the last value");
	}

	// The Desk against a scripted device: the page's view of one edit.
	// Release review A2: a load with no reply is resent a bounded number of times, then reported (once) for
	// the pattern that plays, and asked for again at the next status; once the machine answers it is read.
	void testLoadGivenUp()
	{
		std::vector<std::vector<uint8_t>> wire;
		std::vector<Value> page;
		double now = 0;
		Desk::Port port;
		port.device.sendSysex = [&](const std::vector<uint8_t>& _b) { wire.push_back(_b); };
		port.toPage = [&](const Value& _m) { page.push_back(_m); g_published.push_back(_m); };
		port.device.nowMs = [&] { return now; };
		Desk desk(port);
		desk.onTelemetry(Telemetry{});
		const auto status = [](const ed::MdStatus _p, const uint8_t _v)
		{
			return std::vector<uint8_t>{0xf0, 0x00, 0x20, 0x3c, 0x02, 0x00, 0x72, static_cast<uint8_t>(_p), _v, 0xf7};
		};
		const auto errors = [&]
		{
			size_t n = 0;
			for(const auto& v : page)
				n += v.find("type")->asString() == "error" && v.find("message")->asString().find("did not answer the request for pattern") != std::string::npos;
			return n;
		};
		const auto patternShown = [&](const int _slot)
		{
			for(const auto& v : page)
				if(v.find("type")->asString() == "doc" && v.find("kind")->asString() == "pattern" && v.find("slot")->asNumber() == _slot)
					return true;
			return false;
		};
		auto pattern = *ed::decodeMdPattern(load("programmed_pattern_1.syx"));
		auto kit = *ed::decodeMdKit(load("programmed_kit_0.syx"));
		pattern.kit = kit.position;
		desk.onPageMessage(cmd(R"({"op":"ready"})"));
		bool answer = false;
		size_t seen = 0;
		int asked = 0;
		int cut = 0;	// answers cut short, still to come
		bool cutShown = false;
		const auto run = [&](const double _ms)
		{
			for(double t = 0; t < _ms; t += 100)
			{
				now += 100;
				desk.onDeviceSysex(status(ed::MdStatus::Pattern, pattern.position));
				desk.onDeviceSysex(status(ed::MdStatus::Kit, kit.position));
				desk.tick();
				for(; seen < wire.size(); ++seen)
				{
					const auto& m = wire[seen];
					if(m.size() > 7 && m[6] == 0x53 && m[7] == kit.position)
						desk.onDeviceSysex(ed::encodeMdKit(kit));
					if(m.size() <= 7 || m[6] != 0x68 || m[7] != pattern.position)
						continue;
					++asked;
					if(!answer)
						continue;
					auto reply = ed::encodeMdPattern(pattern);
					if(cut)
					{
						reply.resize(--cut ? 92 : reply.size() - 40);
						reply.back() = 0xf7;
					}
					desk.onDeviceSysex(reply);
					cutShown = cutShown || (reply.size() < ed::encodeMdPattern(pattern).size() && patternShown(pattern.position));
				}
			}
		};
		double waited = 0;
		for(; waited < 60000 && !errors(); waited += 100)
			run(100);
		check(errors() == 1 && asked > 1 && asked <= 6 && waited < 20000,
			"A2: a pattern request with no reply is resent a bounded number of times, then reported");
		check(!patternShown(pattern.position), "A2: the pattern is still unknown");
		bool says = false;
		for(const auto& v : page)
			says = says || (v.find("type")->asString() == "error" && v.find("message")->asString().find("cannot be edited until it is read") != std::string::npos);
		check(says, "A2: the error says it cannot be edited until it is read");
		// A machine that answers status but never this request: asked again with a growing backoff, not a
		// round every few seconds (panel and tweak keys wait while a load is in flight).
		const int before = asked;
		run(120000);
		check(asked > before && asked - before <= 30, "A2: asked again at status replies, with a backoff (at most one round a minute in the end)");
		check(errors() == 1, "A2: still reported once");
		answer = true;
		cut = 2;	// 92 bytes, then all but the last 40: each ends in F7, as a dump another message ran into
		run(70000);
		check(patternShown(pattern.position), "A2: the next status asks again; once the machine answers it is read");
		check(!cut && !cutShown, "an answer cut short is no answer: asked again, never shown");
		check(errors() == 1, "A2: reported once, not every round");
	}

	void testDesk()
	{
		std::vector<std::vector<uint8_t>> wire;
		std::vector<Value> page;
		std::vector<std::array<uint8_t, 3>> params;
		double now = 0;
		Desk::Port port;
		port.device.sendSysex = [&](const std::vector<uint8_t>& _b) { wire.push_back(_b); };
		port.device.sendKitParam = [&](uint8_t _t, uint8_t _i, uint8_t _v) { params.push_back({_t, _i, _v}); };
		port.toPage = [&](const Value& _m) { page.push_back(_m); g_published.push_back(_m); };
		port.device.nowMs = [&] { return now; };
		Desk desk(port);
		desk.onTelemetry(Telemetry{});	// a host without sequencer telemetry says so
		const auto status = [](const ed::MdStatus _p, const uint8_t _v)
		{
			return std::vector<uint8_t>{0xf0, 0x00, 0x20, 0x3c, 0x02, 0x00, 0x72, static_cast<uint8_t>(_p), _v, 0xf7};
		};
		const auto lastOf = [&](const char* _type) -> const Value*
		{
			for(auto it = page.rbegin(); it != page.rend(); ++it)
				if(const auto* t = it->find("type"); t && t->asString() == _type)
					return &*it;
			return nullptr;
		};

		desk.onPageMessage(cmd(R"({"op":"ready"})"));
		check(lastOf("catalogue") != nullptr, "the page gets the machine catalogue");
		if(const auto* cat = lastOf("catalogue"))
		{
			// MD-033: each machine's clips, as the LCD draws them (gapProbesFirmwareTest w12clip)
			std::string bd, rom;
			for(const auto& m : cat->find("doc")->find("machines")->asArray())
			{
				std::string c;
				for(const auto& i : m.find("clips")->asArray())
					c += std::to_string(static_cast<int>(i.asNumber())) + " ";
				if(m.find("machine")->asString() == "TRX-BD") bd = c;
				if(m.find("machine")->asString() == "ROM-01") rom = c;
			}
			check(bd == "2 8 10 12 13 21 22 " && rom == "8 10 12 13 21 22 ", "the catalogue's clips: TRX-BD RAMP-RDEC and the effects and LFO pairs (" + bd + "/ " + rom + ")");
		}
		desk.onPageMessage(cmd(R"({"op":"trig","p":1,"t":0,"s":0,"id":1})"));
		const auto* busy = lastOf("result");
		check(busy && !busy->find("ok")->asBool(), "edits wait until the machine answers (device busy)");

		auto pattern = *ed::decodeMdPattern(load("programmed_pattern_1.syx"));
		auto kit = *ed::decodeMdKit(load("programmed_kit_0.syx"));
		pattern.kit = kit.position;
		desk.onDeviceSysex(status(ed::MdStatus::Pattern, pattern.position));
		desk.onDeviceSysex(status(ed::MdStatus::Kit, kit.position));
		desk.onDeviceSysex(status(ed::MdStatus::LockMode, 1));
		check(desk.isReady(), "the first status reply means ready");
		desk.onDeviceSysex(ed::encodeMdPattern(pattern));
		desk.onDeviceSysex(ed::encodeMdKit(kit));

		wire.clear();
		now = 100;
		desk.onPageMessage(cmd(R"({"op":"trig","p":1,"t":0,"s":1,"id":2})"));
		const auto* ok = lastOf("result");
		check(ok && ok->find("ok")->asBool(), "trig command accepted");
		check(!wire.empty() && ed::mdDumpCommand(wire[0]) == ed::g_mdPatternDump, "a pattern dump went out");
		const auto sent = *ed::decodeMdPattern(wire[0]);
		check(ed::hasTrig(sent, 0, 1) != ed::hasTrig(pattern, 0, 1), "the dump carries the edit");
		const auto* doc = lastOf("doc");
		check(doc && doc->find("pending")->asBool(), "the page sees the edit as pending");
		check(desk.isBusy(), "TX: busy while the read-back is due");

		check(wire.size() == 1, "the dump alone: no read-back while the gesture may go on (DESIGN-edit-flow.md)");
		// B-014: the next dump waits for the first one's time on the stream (a MIDI cable, 3125 B/s: about
		// 1.7 s), latest wins meanwhile; one read-back once the gesture is quiet and the last dump applied.
		const auto& stream = emulatorProfile().stream;
		const double gap = stream.wireMs(wire[0].size());
		check(gap > 1000 && gap < 2000, "a pattern dump has its MIDI cable time on the stream (" + std::to_string(gap) + " ms)");
		// (the status polls go on meanwhile: only pattern dumps and requests count here)
		const auto patternTraffic = [&]
		{
			std::vector<std::vector<uint8_t>> v;
			for(const auto& m : wire)
				if(m.size() > 6 && (m[6] == ed::g_mdPatternDump || m[6] == 0x68))
					v.push_back(m);
			return v;
		};
		wire.clear();
		desk.onPageMessage(cmd(R"({"op":"trig","p":1,"t":0,"s":2,"id":3,"g":5})"));
		check(patternTraffic().empty(), "no second dump while the first is on the stream");
		now = 100 + gap - 20;
		desk.tick();
		check(patternTraffic().empty(), "still waiting its turn just before the first dump's time is over");
		now = 100 + gap + 10;
		desk.tick();
		auto t = patternTraffic();
		check(t.size() == 1 && ed::mdDumpCommand(t[0]) == ed::g_mdPatternDump
			&& ed::hasTrig(*ed::decodeMdPattern(t[0]), 0, 2) != ed::hasTrig(pattern, 0, 2), "the waiting edit goes out once the first dump's time is over");
		const auto second = t.empty() ? std::vector<uint8_t>{} : t[0];
		const double secondAt = now;
		now = secondAt + 20;
		desk.tick();
		check(patternTraffic().size() == 1, "no read-back while the machine applies the dump (B-014: never over a dump)");
		now = secondAt + stream.ingestMs(second.size()) + stream.settleMs + 10;
		desk.tick();
		t = patternTraffic();
		check(t.size() == 2 && t[1][6] == 0x68, "one read-back request once the gesture is quiet and the dump applied");
		const double askedAt = secondAt + 20;
		now += 48;
		desk.onDeviceSysex(ed::encodeMdPattern(sent));
		check(desk.isBusy(), "the older value does not confirm");
		desk.onDeviceSysex(second);
		check(std::abs(desk.lastRoundTripMs() - (now - askedAt)) < 0.5, "round trip measured from asking for the read-back");
		desk.tick();
		check(!desk.isBusy(), "idle after the read-back of the last dump");

		// A live kit edit is a CC, marks the kit edited, never a dump.
		wire.clear();
		desk.onPageMessage(cmd(R"({"op":"param","k":0,"t":1,"i":4,"v":77,"id":4})"));
		check(params.size() == 1 && params[0] == std::array<uint8_t, 3>{1, 4, 77}, "kit param goes to the CC path");
		check(wire.empty(), "no kit dump for a live edit");
		check(kitWorking(desk) == "edited", "kit is edited");
		// LOAD KIT over the edits asks: load without saving (the command with force), or save and load.
		desk.onPageMessage(cmd(R"({"op":"kitLoad","k":3,"id":40})"));
		const auto* la = lastOf("ask");
		const auto* alts = la ? la->find("alternatives") : nullptr;
		check(la && la->find("ask")->asString() == "loadKit" && la->find("confirm")->asString() == "Load without saving" && wire.empty()
			&& alts && alts->asArray().size() == 1 && alts->asArray()[0].find("label")->asString() == "Save and load"
			&& alts->asArray()[0].find("first")->asArray()[0].find("op")->asString() == "saveKit"
			&& la->find("message")->asString().find("unsaved changes") != std::string::npos,
			"LOAD KIT over unsaved edits asks: Save and load (saveKit first) or Load without saving");
		// A stored-slot dump does not overwrite the working copy.
		desk.onDeviceSysex(ed::encodeMdKit(kit));
		check(desk.documents().working && desk.documents().working->kit.params[1][4] == 77 && desk.documents().kits.at(0).params[1][4] == kit.params[1][4],
			"the working kit survives a stored-slot dump, which is the stored slot only");

		// Editing another kit than the one playing is refused.
		desk.onPageMessage(cmd(R"({"op":"param","k":3,"t":1,"i":4,"v":1,"id":5})"));
		check(!lastOf("result")->find("ok")->asBool(), "a kit that is not loaded or not playing is refused");

		// Undo reverses the kit edit through the same live path.
		params.clear();
		desk.onPageMessage(cmd(R"({"op":"undo","id":6})"));
		check(params.size() == 1 && params[0][2] == kit.params[1][4], "undo sends the old value as a CC");

		// Selecting a pattern linked to another kit while the kit is edited asks first.
		desk.onPageMessage(cmd(R"({"op":"param","k":0,"t":1,"i":4,"v":90,"id":7})"));
		auto other = pattern;
		other.position = 9;
		other.kit = 5;
		desk.onDeviceSysex(ed::encodeMdPattern(other));
		wire.clear();
		desk.onPageMessage(cmd(R"({"op":"select","p":9,"id":8})"));
		const auto* ask = lastOf("ask");
		check(ask && ask->find("target")->asNumber() == 5 && wire.empty(), "switching away from edits asks first");
		desk.onPageMessage(cmd(R"({"op":"select","p":9,"force":true,"id":9})"));
		check(!wire.empty() && wire[0][6] == 0x57, "forced select sends LOAD PATTERN");

		// A push without a read-back is reported, not silently lost.
		page.clear();
		wire.clear();
		desk.onPageMessage(cmd(R"({"op":"trig","p":1,"t":3,"s":3,"id":10})"));
		for(int i = 0; i < 100; ++i) { now += 10; desk.tick(); }
		check(lastOf("error") == nullptr, "the read-back is asked for at quiet");
		for(int i = 0; i < 1000; ++i) { now += 10; desk.tick(); }
		check(lastOf("error") != nullptr, "a push without a read-back is reported");
	}

	// The working kit read from memory is the truth for the current kit: edits the
	// desk never saw (panel, DAW restore) show, edited/clean follows the stored slot.
	void testWorkingKitMemory()
	{
		std::vector<std::vector<uint8_t>> wire;
		std::vector<Value> page;
		double now = 0;
		Desk::Port port;
		port.device.sendSysex = [&](const std::vector<uint8_t>& _b) { wire.push_back(_b); };
		port.device.sendKitParam = [&](uint8_t, uint8_t, uint8_t) {};
		port.toPage = [&](const Value& _m) { page.push_back(_m); g_published.push_back(_m); };
		port.device.nowMs = [&] { return now; };
		Desk desk(port);
		desk.onTelemetry(Telemetry{});	// a host without sequencer telemetry says so
		const auto status = [](const ed::MdStatus _p, const uint8_t _v)
		{
			return std::vector<uint8_t>{0xf0, 0x00, 0x20, 0x3c, 0x02, 0x00, 0x72, static_cast<uint8_t>(_p), _v, 0xf7};
		};
		const auto region = [](const ed::MdKit& _k)
		{
			auto image = ed::mdWorkingKitImage(_k);
			std::vector<uint8_t> r{_k.position, 0};
			r.insert(r.end(), image.begin(), image.end());
			return r;
		};
		const auto machine = [&]() -> const Value*
		{
			for(auto it = page.rbegin(); it != page.rend(); ++it)
				if(it->find("type")->asString() == "machine")
					return it->find("doc");
			return nullptr;
		};
		auto kit = *ed::decodeMdKit(load("programmed_kit_0.syx"));
		kit.position = 3;
		desk.onPageMessage(cmd(R"({"op":"ready"})"));
		desk.onDeviceSysex(status(ed::MdStatus::Kit, 3));
		desk.onDeviceSysex(ed::encodeMdKit(kit));
		check(kitWorking(desk) != "edited", "stored kit loaded");

		// A value changed on the machine's panel, never seen by the desk.
		auto panel = kit;
		panel.params[2][5] = static_cast<uint8_t>(kit.params[2][5] ^ 0x11);
		desk.onWorkingKitMemory(region(panel));
		check(desk.documents().working->kit.params[2][5] == panel.params[2][5], "memory edit shows in the working kit");
		check(kitWorking(desk) == "edited", "memory differs: edited");
		const Value* wdoc = nullptr;
		for(auto it = page.rbegin(); it != page.rend() && !wdoc; ++it)
			if(it->find("type")->asString() == "doc" && it->find("kind")->asString() == "workingKit")
				wdoc = &*it;
		check(wdoc && wdoc->find("source")->asString() == "memory" && wdoc->find("slot")->asNumber() == 3,
			"the page is told: the working kit of K04, from memory");
		// A stored-slot dump keeps the memory copy.
		desk.onDeviceSysex(ed::encodeMdKit(kit));
		check(desk.documents().working->kit.params[2][5] == panel.params[2][5], "a stored dump does not undo memory");
		// Back to the stored values: clean without SAVE KIT.
		desk.onWorkingKitMemory(region(kit));
		check(kitWorking(desk) == "clean", "memory equals slot: clean");

		// Right after the desk's own live edit, an image is held (it may predate the CC).
		now = 1000;
		desk.onPageMessage(cmd(R"({"op":"param","k":3,"t":0,"i":1,"v":5,"id":1})"));
		desk.onWorkingKitMemory(region(kit));
		check(desk.documents().working->kit.params[0][1] == 5 && desk.coreState().state({DocKind::WorkingKit, 0})->pending,
			"held: the edit is pending until memory shows it");
		auto after = kit;
		after.params[0][1] = 5;
		desk.onWorkingKitMemory(region(after));
		now = 1200;
		desk.tick();
		check(desk.documents().working->kit.params[0][1] == 5 && !desk.coreState().state({DocKind::WorkingKit, 0})->pending,
			"settled by the image that shows the edit");

		// Host automation twice within one image: the second builds on the first.
		desk.onHostKitParam(1, 2, 40);
		desk.onHostKitParam(1, 3, 41);
		check(desk.documents().working->kit.params[1][2] == 40 && desk.documents().working->kit.params[1][3] == 41,
			"two automated parameters within one memory image both hold");
		// SAVE KIT right after a live edit, before memory shows it: the slot holds the edit.
		now = 1300;
		desk.onPageMessage(cmd(R"({"op":"param","k":3,"t":0,"i":2,"v":77,"id":2})"));
		desk.onPageMessage(cmd(R"({"op":"saveKit","id":3})"));
		desk.tick();
		const auto saved = desk.documents().kits.find(3);
		check(saved != desk.documents().kits.end() && saved->second.params[0][2] == 77 && saved->second.params[1][2] == 40,
			"SAVE KIT right after an edit stores the edit and the automation");
		after = desk.documents().working->kit;
		desk.onWorkingKitMemory(region(after));
		now = 1500;
		desk.tick();

		// Memory names another kit than status: ask status, apply once it agrees.
		auto next = kit;
		next.position = 7;
		wire.clear();
		desk.onWorkingKitMemory(region(next));
		bool asked = false;
		for(const auto& w : wire)
			asked |= w.size() == 9 && w[6] == 0x70 && w[7] == static_cast<uint8_t>(ed::MdStatus::Kit);
		check(asked && desk.documents().working->kit.position == 3, "a kit switch seen in memory asks for status first");
		desk.onDeviceSysex(status(ed::MdStatus::Kit, 7));
		desk.tick();
		check(desk.documents().working && desk.documents().working->kit == next, "then the new kit comes from memory");
		// A kit put into the slot that plays: the machine lost LOAD KIT (it was still loading), memory shows the old one
		const auto loads = [&] { return std::count_if(wire.begin(), wire.end(), [](const auto& _w) { return _w.size() > 7 && _w == ed::mdLoadKit(7); }); };
		const auto clearKit = [&]
		{
			wire.clear();
			desk.onPageMessage(cmd(R"({"op":"kitClear","k":7,"name":"A01","force":true,"id":9})"));
			for(int i = 0; i < 40 && !loads(); ++i) { now += 25; desk.tick(); }	// its dump first, in the stream
		};
		desk.onDeviceSysex(ed::encodeMdKit(next));
		now = 3000;
		clearKit();
		check(loads() == 1, "a kit put into the slot that plays is loaded: " + std::to_string(loads()));
		desk.onWorkingKitMemory(region(next));
		now += 300;
		desk.tick();
		check(loads() == 1, "the machine gets its time to load it");
		for(int i = 0; i < 12; ++i) { now += 50; desk.tick(); }
		check(loads() == 2, "the old kit plays on: LOAD KIT goes again, once: " + std::to_string(loads()));
		const auto empty = desk.documents().kits.at(7);
		desk.onWorkingKitMemory(region(empty));
		now = 6000;
		desk.tick();
		check(loads() == 2 && kitWorking(desk) == "clean", "loaded: nothing more goes");
		// An edit right after it is not lost to a second load
		desk.onPageMessage(cmd(R"({"op":"undo","id":10})"));
		desk.onWorkingKitMemory(region(next));
		now = 9000;
		desk.tick();
		clearKit();
		desk.onPageMessage(cmd(R"({"op":"param","k":7,"t":0,"i":2,"v":9,"id":11})"));
		now = 10000;
		desk.tick();
		check(loads() == 1, "an edit after it: the kit is not loaded again");
		check(!ed::mdWorkingKitFromMemory(std::vector<uint8_t>(10, 0)), "a short region is refused");

		// P6: the desk outlives the machine: a reboot (a restored project) starts over.
		ed::MdSampleBank bank;
		for(uint8_t s = 0; s < 48; ++s) { ed::MdSampleSlot x; x.slot = s; bank.rom.push_back(x); }
		for(uint8_t s = 0; s < 4; ++s) { ed::MdSampleSlot x; x.ram = true; x.slot = s; bank.ram.push_back(x); }
		desk.onSampleBank(bank);
		check(desk.hasSamples(), "the samples are held");
		desk.setProbe(Desk::Probe::Loading);
		check(!desk.isInputReady(), "restoring: no input");
		page.clear();
		desk.setProbe(Desk::Probe::Running);
		bool reset = false;
		for(const auto& m : page)
			reset |= m.find("type")->asString() == "reset";
		check(reset && desk.documents().kits.empty() && !desk.documents().working && !desk.coreState().history().canUndo(), "a reboot: the page starts over, nothing old is kept");
		// B-012: the page dropped the samples with the rest; the same bank after the reboot reaches it again.
		check(!desk.hasSamples(), "a reboot forgets the samples");
		page.clear();
		desk.onSampleBank(bank);
		size_t samples = 0;
		for(const auto& m : page)
			samples += m.find("type")->asString() == "samples";
		check(samples == 1 && desk.hasSamples(), "the same bank after a reboot is published again");

		// Another memory in the same machine (a +Drive snapshot): the page starts over and the machine is asked for its
		// documents again, also when the snapshot plays the same pattern and kit slots as before.
		desk.onTelemetry(Telemetry{});	// the start is over
		ed::MdPattern pattern;
		pattern.position = 2;
		const auto says = [&]
		{
			desk.onDeviceSysex(status(ed::MdStatus::Pattern, 2));
			desk.onDeviceSysex(status(ed::MdStatus::Kit, 7));
			desk.tick();
			desk.onDeviceSysex(ed::encodeMdKit(next));	// one read at a time: the kit is asked for first
			for(int i = 0; i < 20; ++i)
			{
				now += 10;
				desk.tick();
			}
		};
		const auto patternAsked = [&]
		{
			return std::any_of(wire.begin(), wire.end(), [](const auto& _w) { return _w.size() > 7 && _w[6] == 0x68 && _w[7] == 2; });
		};
		says();
		desk.onDeviceSysex(ed::encodeMdPattern(pattern));
		desk.onWorkingKitMemory(region(next));
		desk.tick();
		check(desk.documents().patterns.count(2) == 1 && desk.documents().working, "the pattern and the kit that play are known");
		page.clear();
		wire.clear();
		desk.memoryReplaced();
		size_t resets = 0;
		for(const auto& m : page)
			resets += m.find("type")->asString() == "reset";
		check(resets == 1 && desk.documents().patterns.empty() && !desk.documents().working, "another memory: the page starts over once");
		check(desk.isInputReady(), "another memory: the machine still takes input");
		says();
		check(patternAsked(), "another memory: the pattern that plays is asked for again");
		desk.onWorkingKitMemory(region(next));
		desk.tick();
		check(desk.documents().working && desk.documents().working->kit == next, "another memory: the kit that plays comes from it again");
	}

	// Knob moves while live recording become panel steps: select, page, turn.
	void testKnobRecorder()
	{
		ed::MdKit memory;
		memory.params[3][12] = 40;
		KnobRecorder k;
		k.want(3, 12, 99);
		auto s = k.next(0, 0, &memory);
		check(s && s->kind == KnobStep::Kind::SelectTrack && s->track == 3, "first: select the track");
		check(!k.next(10, 0, &memory), "then wait for the SET STATUS to land");
		s = k.next(50, 0, &memory);
		check(s && s->kind == KnobStep::Kind::PageKey, "then the page key (param 12 is on the effects page)");
		check(!k.next(100, 0, &memory), "a page key needs time before the next");
		s = k.next(300, 1, &memory);
		check(s && s->kind == KnobStep::Kind::Turn && s->encoder == 4 && s->steps == 32, "turn knob E by at most 32");
		check(!k.next(320, 1, &memory), "wait for memory to show the turn");
		memory.params[3][12] = 72;
		s = k.next(400, 1, &memory);
		check(s && s->kind == KnobStep::Kind::Turn && s->steps == 27, "turn the rest");
		memory.params[3][12] = 99;
		check(!k.next(500, 1, &memory) && !k.pending(), "done when memory shows the value");
		k.want(3, 1, 10);
		memory.params[3][1] = 12;
		s = k.next(600, 1, &memory);
		check(s && s->kind == KnobStep::Kind::PageKey, "same track, other page: no second select");
		s = k.next(800, 0, &memory);
		check(s && s->kind == KnobStep::Kind::Turn && s->encoder == 1 && s->steps == -2, "turns down too");
		check(!k.next(900, 0, nullptr), "nothing without memory");
		k.reset();
		check(!k.pending(), "reset forgets pending moves");
	}

	// The desk's REC key and what it refuses while the firmware records.
	void testDeskRecording()
	{
		std::vector<std::vector<uint8_t>> wire;
		std::vector<std::string> keys;
		std::vector<std::pair<uint8_t, int>> turns;
		std::vector<std::array<uint8_t, 3>> params;
		std::vector<Value> page;
		double now = 0;
		Desk::Port port;
		port.device.sendSysex = [&](const std::vector<uint8_t>& _b) { wire.push_back(_b); };
		port.device.sendKitParam = [&](uint8_t _t, uint8_t _i, uint8_t _v) { params.push_back({_t, _i, _v}); };
		port.device.pressKey = [&](const std::string& _k) { keys.push_back(_k); return true; };
		port.device.turnKnob = [&](uint8_t _e, int _s) { turns.emplace_back(_e, _s); return true; };
		port.toPage = [&](const Value& _m) { page.push_back(_m); g_published.push_back(_m); };
		port.device.nowMs = [&] { return now; };
		Desk desk(port);
		desk.onTelemetry(Telemetry{});	// a host without sequencer telemetry says so
		const auto status = [](const ed::MdStatus _p, const uint8_t _v)
		{
			return std::vector<uint8_t>{0xf0, 0x00, 0x20, 0x3c, 0x02, 0x00, 0x72, static_cast<uint8_t>(_p), _v, 0xf7};
		};
		const auto ok = [&]
		{
			for(auto it = page.rbegin(); it != page.rend(); ++it)
				if(it->find("type")->asString() == "result")
					return it->find("ok")->asBool();
			return false;
		};
		auto pattern = *ed::decodeMdPattern(load("programmed_pattern_1.syx"));
		auto kit = *ed::decodeMdKit(load("programmed_kit_0.syx"));
		pattern.kit = kit.position;
		desk.onPageMessage(cmd(R"({"op":"ready"})"));
		desk.onDeviceSysex(status(ed::MdStatus::Pattern, pattern.position));
		desk.onDeviceSysex(status(ed::MdStatus::Kit, kit.position));
		desk.onDeviceSysex(ed::encodeMdPattern(pattern));
		desk.onDeviceSysex(ed::encodeMdKit(kit));
		auto image = ed::mdWorkingKitImage(kit);
		std::vector<uint8_t> region{kit.position, 0};
		region.insert(region.end(), image.begin(), image.end());
		desk.onWorkingKitMemory(region);
		Telemetry t;
		t.valid = true;
		t.bootAnimation = 0;
		desk.onTelemetry(t);

		desk.onPageMessage(cmd(R"({"op":"record","id":1})"));
		check(ok() && keys == std::vector<std::string>{"recordPlay"}, "REC from STOP holds RECORD and presses PLAY");
		keys.clear();
		desk.onPageMessage(cmd(R"({"op":"record","t":3,"vel":100,"pitch":0,"id":1})"));
		check(ok() && keys == std::vector<std::string>{"recordPlay", "trig4"}, "First hit starts: the played track's TRIG key right behind REC");
		t.playing = t.recording = true;
		t.knobPage = 0;
		desk.onTelemetry(t);
		desk.onPageMessage(cmd(R"({"op":"recTrig","t":4,"id":2})"));
		check(ok() && keys.back() == "trig5", "a track played while recording is its TRIG key");
		desk.onPageMessage(cmd("{\"op\":\"trig\",\"p\":" + std::to_string(pattern.position) + R"(,"t":0,"s":2,"id":3})"));
		check(!ok(), "grid edits of the recording pattern wait");
		params.clear();
		desk.onPageMessage(cmd("{\"op\":\"param\",\"k\":" + std::to_string(kit.position) + R"(,"t":2,"i":3,"v":5,"id":4})"));
		check(ok() && params.empty(), "a knob move while recording is not a CC");
		for(int i = 0; i < 10; ++i)
		{
			now += 60;
			desk.tick();
		}
		check(!turns.empty() && turns.back().first == 3, "it becomes DATA ENTRY turns of knob D");
		check(desk.documents().working && desk.documents().working->kit.params[2][3] == 5, "the view keeps the wanted value meanwhile");
		// Automation (or an app modulator) while the knob turns are on their way: it moves its one
		// value and leaves the knob's wanted value pending.
		// Automation (or an app modulator) while the knob turns are on their way: it moves its one
		// value; an image with only the automation does not settle the knob's edit, one with both does.
		desk.onHostKitParam(4, 7, 99);
		const auto imageOf = [](ed::MdKit _k)
		{
			const auto img = ed::mdWorkingKitImage(_k);
			std::vector<uint8_t> r{_k.position, 0};
			r.insert(r.end(), img.begin(), img.end());
			return r;
		};
		auto onlyAuto = kit;
		onlyAuto.params[4][7] = 99;
		desk.onWorkingKitMemory(imageOf(onlyAuto));
		desk.tick();
		check(desk.coreState().state({DocKind::WorkingKit, 0})->pending && desk.documents().working->kit.params[2][3] == 5,
			"automation during knob turns: an image without the knob's value does not settle it");
		auto both = onlyAuto;
		both.params[2][3] = 5;
		for(int i = 0; i < 3; ++i)	// the knob recorder sees its value land, the next image settles
		{
			now += 40;
			desk.onWorkingKitMemory(imageOf(both));
			desk.tick();
		}
		check(!desk.coreState().state({DocKind::WorkingKit, 0})->pending && desk.documents().working->kit.params[2][3] == 5
			&& desk.documents().working->kit.params[4][7] == 99, "and the image that shows both settles with both");
		// 0.6 wave 7: erase while live recording (manual p.40): EXIT/NO and the track's TRIG key held, let go at off.
		keys.clear();
		desk.onPageMessage(cmd(R"({"op":"liveErase","t":2,"on":true,"id":51})"));
		check(ok() && keys == std::vector<std::string>{"hold:exit", "hold:trig3"}, "liveErase on: EXIT/NO down, then TRIG 3");
		desk.onPageMessage(cmd(R"({"op":"liveErase","t":2,"on":true,"id":52})"));
		check(ok() && keys.size() == 2, "again for the same track: nothing more pressed");
		desk.onPageMessage(cmd(R"({"op":"liveErase","t":5,"on":true,"id":53})"));
		// B-101: a TRIG key let go while EXIT/NO is down sets a trig on the machine's selected track: EXIT/NO always goes up first
		check(ok() && keys == std::vector<std::string>{"hold:exit", "hold:trig3", "release:exit", "release:trig3", "hold:exit", "hold:trig6"},
			"another track: both let go (EXIT/NO first), then EXIT/NO and its TRIG key down");
		desk.onPageMessage(cmd(R"({"op":"liveErase","t":5,"on":false,"id":54})"));
		check(ok() && keys.size() == 8 && keys[6] == "release:exit" && keys[7] == "release:trig6", "off: both let go, EXIT/NO first");
		desk.onPageMessage(cmd(R"({"op":"liveErase","t":5,"on":false,"id":55})"));
		check(ok() && keys.size() == 8, "off again: nothing pressed");
		// the page says every 250 ms that Delete is still held; a page that goes quiet (closed, reloaded) lets the keys go
		desk.onPageMessage(cmd(R"({"op":"liveErase","t":3,"on":true,"id":58})"));
		for(int i = 0; i < 6; ++i)
		{
			now += 250;
			desk.tick();
			desk.onPageMessage(cmd(R"({"op":"liveErase","t":3,"on":true,"id":59})"));
		}
		check(keys.size() == 10, "held with the page's word every 250 ms: nothing let go, nothing pressed again");
		now += 1100;
		desk.tick();
		check(keys.size() == 12 && keys[10] == "release:exit" && keys[11] == "release:trig4", "no word for over a second: both let go");
		// MD-140 (manual p.48): with i, EXIT/NO and the parameter's knob switch; first the track selected and its knob page shown
		{
			using Keys = std::vector<std::string>;
			t.knobPage = 0;
			desk.onTelemetry(t);
			keys.clear();
			wire.clear();
			desk.onPageMessage(cmd(R"({"op":"liveErase","t":4,"on":true,"i":10,"id":61})"));
			check(ok() && keys.empty() && !wire.empty() && wire.back() == ed::mdSetStatus(ed::MdStatus::Track, 4),
				"liveErase with i: track 5 selected first, no key yet");
			now += 50;
			desk.tick();
			check(keys == Keys{"page"}, "parameter 10 is on the EFFECTS page: the page key");
			t.knobPage = 1;
			desk.onTelemetry(t);
			now += 50;
			desk.tick();
			check(keys == Keys{"page", "hold:exit", "hold:knobC"}, "the page shows: EXIT/NO and knob C down");
			now += 50;
			desk.onPageMessage(cmd(R"({"op":"liveErase","t":4,"on":true,"i":10,"id":62})"));
			desk.tick();
			check(ok() && keys.size() == 3, "the page's word again: nothing more pressed");
			desk.onPageMessage(cmd(R"({"op":"liveErase","t":4,"on":true,"id":63})"));
			check(ok() && keys == Keys{"page", "hold:exit", "hold:knobC", "release:knobC", "release:exit", "hold:exit", "hold:trig5"},
				"the trigs instead (no i): the knob let go, TRIG 5 held");
			keys.clear();
			desk.onPageMessage(cmd(R"({"op":"liveErase","t":4,"on":false,"id":64})"));
			check(ok() && keys == Keys{"release:exit", "release:trig5"}, "off: EXIT/NO and TRIG 5 let go");
			// a knob page that never shows: a few page presses, then nothing held
			keys.clear();
			desk.onPageMessage(cmd(R"({"op":"liveErase","t":4,"on":true,"i":2,"id":65})"));
			for(int i = 0; i < 8; ++i)
			{
				now += 200;
				desk.onPageMessage(cmd(R"({"op":"liveErase","t":4,"on":true,"i":2,"id":66})"));
				desk.tick();
			}
			check(keys == Keys{"page", "page", "page", "page"}, "a knob page that never shows: four page presses, then it gives up (the page's word does not start it again)");
			const auto eraseState = [&]() -> std::string
			{
				for(auto it = page.rbegin(); it != page.rend(); ++it)
					if(it->find("type")->asString() == "machine" && it->find("doc")->find("desk"))
					{
						const auto* e = it->find("doc")->find("desk")->find("liveErase");
						return e && e->isObject() ? e->find("state")->asString() : "none";
					}
				return "no machine document";
			};
			check(eraseState() == "gaveUp", "the page is told it gave up (desk.liveErase.state gaveUp): " + eraseState());
			keys.clear();
			desk.onPageMessage(cmd(R"({"op":"liveErase","t":4,"on":false,"id":67})"));
			check(keys.empty(), "off after that: nothing to let go");
			desk.tick();
			check(eraseState() == "none", "and then no erase in the desk document: " + eraseState());
			t.knobPage = -1;
			desk.onTelemetry(t);
			wire.clear();
			desk.onPageMessage(cmd(R"({"op":"liveErase","t":4,"on":true,"i":2,"id":68})"));
			check(!ok() && keys.empty() && wire.empty(), "no knob page known: refused at once, nothing selected or pressed");
		}
		desk.onPageMessage(cmd(R"({"op":"liveErase","t":3,"on":true,"id":60})"));
		keys.clear();
		desk.onPageMessage(cmd(R"({"op":"ready"})"));
		check(keys == std::vector<std::string>{"release:exit", "release:trig4"}, "the page (re)attached: both let go");
		keys.resize(6);
		desk.onPageMessage(cmd(R"({"op":"liveErase","t":1,"on":true,"id":56})"));
		keys.clear();
		desk.onPageMessage(cmd(R"({"op":"record","id":5})"));
		check(ok() && keys == std::vector<std::string>{"play"}, "REC while recording presses PLAY: keep playing");
		t.recording = false;
		desk.onTelemetry(t);
		check(keys.size() == 3 && keys[1] == "release:exit" && keys[2] == "release:trig2", "recording over: held erase keys let go");
		desk.onPageMessage(cmd(R"({"op":"liveErase","t":1,"on":true,"id":57})"));
		check(!ok(), "liveErase refused when not recording");
		keys.clear();
		desk.onPageMessage(cmd(R"({"op":"record","id":6})"));
		check(keys == std::vector<std::string>{"stop"}, "REC while playing stops first");
		t.playing = false;
		desk.onTelemetry(t);
		now += 40;
		desk.tick();
		check(keys.size() == 2 && keys[1] == "recordPlay", "then starts live recording once stopped");

		// A take is an undo step of its own: what the machine recorded, read back while it records and once after it, also
		// with a knob turned in between; undo gives back the pattern before it, and leaves the edit before the take alone.
		{
			const auto slot = std::to_string(pattern.position);
			const auto count = [&] { return desk.coreState().history().size(); };
			const auto shown = [&] { return *desk.coreState().state({DocKind::Pattern, pattern.position})->view(); };
			const auto readBack = [&](const ed::MdPattern& _p) { desk.onDeviceSysex(ed::encodeMdPattern(_p)); desk.tick(); };
			const auto before = count();
			t.playing = t.recording = true;
			desk.onTelemetry(t);
			readBack(pattern);
			check(count() == before, "a take without a hit yet: no undo step");
			auto hit = pattern;
			hit.trigs[4] ^= 1u << 3;
			readBack(hit);
			check(count() == before + 1, "the first recorded hit: an undo step");
			desk.onPageMessage(cmd("{\"op\":\"param\",\"k\":" + std::to_string(kit.position) + R"(,"t":3,"i":3,"v":7,"g":77,"id":70})"));
			check(count() == before + 2, "a knob turned meanwhile: its own step");
			hit.trigs[4] ^= 1u << 7;
			readBack(hit);
			check(count() == before + 2, "more hits of the same take: no more steps");
			t.recording = false;
			desk.onTelemetry(t);
			hit.trigs[5] ^= 1u << 9;
			readBack(hit);
			check(count() == before + 2, "the last hits, read after REC is off: still the same step");
			desk.onPageMessage(cmd(R"({"op":"undo","id":71})"));
			check(count() == before + 1 && std::get<ed::MdPattern>(shown()) == hit, "undo: the knob, the take stays");
			desk.onPageMessage(cmd(R"({"op":"undo","id":72})"));
			check(ok() && count() == before && std::get<ed::MdPattern>(shown()) == pattern, "undo again: the whole take, and nothing before it");
			desk.onPageMessage(cmd(R"({"op":"redo","id":73})"));
			check(ok() && std::get<ed::MdPattern>(shown()) == hit, "redo: the take is back");
			readBack(hit);
			// undo is refused while the machine records the pattern: the step is not lost
			now += 5000;
			t.recording = true;
			desk.onTelemetry(t);
			auto second = hit;
			second.trigs[6] ^= 1u << 1;
			readBack(second);
			check(count() == before + 2, "the next recording is another step");
			desk.onPageMessage(cmd(R"({"op":"undo","id":74})"));
			const auto note = std::find_if(page.rbegin(), page.rend(), [](const auto& _m) { return _m.find("type")->asString() == "result"; });
			check(ok() && note != page.rend() && note->find("note")->asString() == "Stop recording, then Undo" && count() == before + 2 && std::get<ed::MdPattern>(shown()) == second,
				"undo while recording: said in a few words, the step stays");
			t.recording = false;
			desk.onTelemetry(t);
			readBack(second);
			desk.onPageMessage(cmd(R"({"op":"undo","id":75})"));
			check(ok() && std::get<ed::MdPattern>(shown()) == hit, "and works once REC is off");
			readBack(hit);
			now += 5000;
			auto panel = hit;
			panel.trigs[7] ^= 1u;
			readBack(panel);
			check(count() == before + 1, "a pattern changed on the machine without recording: no step, as before");
			readBack(pattern);
			t.playing = false;
			desk.onTelemetry(t);
			for(int i = 0; i < 100; ++i)
			{
				now += 100;
				desk.tick();
			}
			readBack(pattern);
		}

		// Song selection: LOAD SONG when stopped, refused while playing.
		t.playing = true;
		desk.onTelemetry(t);
		desk.onPageMessage(cmd(R"({"op":"selectSong","s":3,"id":7})"));
		check(!ok(), "no song change while playing");
		t.playing = false;
		desk.onTelemetry(t);
		wire.clear();
		desk.onPageMessage(cmd(R"({"op":"selectSong","s":3,"id":8})"));
		check(ok() && !wire.empty() && wire[0] == ed::mdLoadSong(3) && desk.linkState().song == 3, "LOAD SONG 4 when stopped");

		// 0.6 song slots: SAVE SONG (0x6D) into the current song's slot, or the slot named.
		check(ed::mdSaveSong(5) == std::vector<uint8_t>{0xf0, 0x00, 0x20, 0x3c, 0x02, 0x00, 0x6d, 0x05, 0xf7}, "SAVE SONG 6 is F0 00 20 3C 02 00 6D 05 F7");
		wire.clear();
		desk.onPageMessage(cmd(R"({"op":"saveSong","id":9})"));
		check(ok() && !wire.empty() && wire[0] == ed::mdSaveSong(3), "saveSong without s: SAVE SONG into the current song's slot");
		wire.clear();
		desk.onPageMessage(cmd(R"({"op":"saveSong","s":7,"id":10})"));
		check(ok() && !wire.empty() && wire[0] == ed::mdSaveSong(7) && desk.linkState().song == 7, "saveSong s: SAVE SONG into that slot, which becomes the current song");
	}

	// Codex review 2026-12: a slot not read yet may hold a kit, or a pattern that links another kit. SAVE KIT over it and
	// a pick that may lose the kit's edits wait for the read, then ask as they do for a slot that was read.
	void testUnreadSlotsAsk()
	{
		std::vector<std::vector<uint8_t>> wire;
		std::vector<Value> page;
		double now = 0;
		Desk::Port port;
		port.device.sendSysex = [&](const std::vector<uint8_t>& _b) { wire.push_back(_b); };
		port.device.sendKitParam = [](uint8_t, uint8_t, uint8_t) {};
		port.toPage = [&](const Value& _m) { page.push_back(_m); g_published.push_back(_m); };
		port.device.nowMs = [&] { return now; };
		Desk desk(port);
		const auto status = [](const ed::MdStatus _p, const uint8_t _v)
		{
			return std::vector<uint8_t>{0xf0, 0x00, 0x20, 0x3c, 0x02, 0x00, 0x72, static_cast<uint8_t>(_p), _v, 0xf7};
		};
		const auto lastOf = [&](const char* _type) -> const Value*
		{
			for(auto it = page.rbegin(); it != page.rend(); ++it)
				if(const auto* t = it->find("type"); t && t->asString() == _type)
					return &*it;
			return nullptr;
		};
		const auto send = [&](const char* _json)
		{
			page.clear();
			wire.clear();
			desk.onPageMessage(cmd(_json));
			for(int i = 0; i < 40; ++i)
			{
				now += 50;
				desk.tick();
			}
		};
		const auto refused = [&]
		{
			const auto* r = lastOf("result");
			return r && !r->find("ok")->asBool() && !lastOf("ask")
				&& r->find("errors")->asArray()[0].asString().find("still being read") != std::string::npos;
		};
		const auto asked = [&](const char* _what) { const auto* a = lastOf("ask"); return a && a->find("ask")->asString() == _what; };
		const auto sent = [&](const std::vector<uint8_t>& _b) { return std::find(wire.begin(), wire.end(), _b) != wire.end(); };
		const auto requested = [&](const uint8_t _command, const uint8_t _slot)
		{
			return std::any_of(wire.begin(), wire.end(), [&](const auto& _b) { return _b.size() > 7 && _b[6] == _command && _b[7] == _slot; });
		};

		auto pattern = *ed::decodeMdPattern(load("programmed_pattern_1.syx"));
		auto kit = *ed::decodeMdKit(load("programmed_kit_0.syx"));
		pattern.kit = kit.position;
		Telemetry t;
		t.valid = true;
		t.bootAnimation = 0;	// the start-up animation is over: input is taken
		desk.onTelemetry(t);
		desk.onPageMessage(cmd(R"({"op":"ready"})"));
		desk.onDeviceSysex(status(ed::MdStatus::Pattern, pattern.position));
		desk.onDeviceSysex(status(ed::MdStatus::Kit, kit.position));
		desk.onDeviceSysex(status(ed::MdStatus::LockMode, 1));
		desk.onDeviceSysex(ed::encodeMdPattern(pattern));
		desk.onDeviceSysex(ed::encodeMdKit(kit));

		send(R"({"op":"kitSaveAs","k":9,"id":1})");
		check(refused() && !sent(ed::mdSaveKit(9)), "SAVE KIT 10 before its slot is read: refused, nothing saved");
		check(requested(0x53, 9), "and the slot is read now");
		auto other = kit;
		other.position = 9;
		desk.onDeviceSysex(ed::encodeMdKit(other));
		send(R"({"op":"kitSaveAs","k":9,"id":2})");
		check(asked("overwriteSlot") && !sent(ed::mdSaveKit(9)), "read, it holds a kit: the overwrite question");
		send(R"({"op":"kitRename","k":9,"name":"SIXTH","id":22})");
		check(lastOf("result")->find("ok")->asBool() && !asked("overwriteSlot"), "a kit that does not play renamed: only its name changes, no question");

		// no edits: nothing to lose, a pattern not read yet plays at once
		send(R"({"op":"select","p":19,"id":3})");
		check(lastOf("result")->find("ok")->asBool() && sent(ed::mdLoadPattern(19)), "a pattern not read yet with the kit saved: picked");
		desk.onDeviceSysex(status(ed::MdStatus::Pattern, pattern.position));

		send(R"({"op":"param","k":0,"t":1,"i":4,"v":77,"id":4})");
		check(kitWorking(desk) == "edited", "the kit is edited");
		send(R"({"op":"select","p":20,"id":5})");
		check(refused() && !sent(ed::mdLoadPattern(20)), "a pattern not read yet with the kit edited: refused, the edits stay");
		check(requested(0x68, 20), "and the pattern is read now");
		auto links = pattern;
		links.position = 20;
		links.kit = 9;
		desk.onDeviceSysex(ed::encodeMdPattern(links));
		send(R"({"op":"select","p":20,"id":6})");
		check(asked("discardKit") && !sent(ed::mdLoadPattern(20)), "read, it links another kit: the question about the edits");
		check(lastOf("ask")->find("message")->asString().find("Changed since it was saved: the sound of track 2.") != std::string::npos,
			"and says what was changed");
		{
			const auto* alts = lastOf("ask")->find("alternatives");
			const auto* first = alts && !alts->asArray().empty() ? alts->asArray()[0].find("first") : nullptr;
			check(first && first->asArray().size() == 1 && first->asArray()[0].find("op")->asString() == "saveKit", "and offers to save the kit first");
		}

		send(R"({"op":"chain","patterns":[20,20],"id":61})");
		check(asked("discardKit") && lastOf("ask")->find("command")->find("op")->asString() == "chain", "a chain with a pattern of another kit asks as well");

		// a song that starts brings the kits of its rows
		{
			ed::MdSong song;
			song.position = 3;
			song.rows.assign(3, {});
			song.rows[0].pattern = pattern.position;
			song.rows[1].pattern = 20;
			desk.onDeviceSysex(status(ed::MdStatus::Song, 3));
			desk.onDeviceSysex(ed::encodeMdSong(song));
			send(R"({"op":"play","id":62})");
			check(!asked("discardKit"), "PLAY in PATTERN mode asks nothing");
			send(R"({"op":"seqMode","song":true,"id":63})");
			check(!asked("discardKit"), "SONG mode while stopped asks nothing");
			desk.onDeviceSysex(status(ed::MdStatus::SequencerMode, 1));
			send(R"({"op":"play","id":64})");
			check(asked("discardKit") && lastOf("ask")->find("command")->find("op")->asString() == "play", "PLAY in SONG mode with a row of another kit asks");
			send(R"({"op":"playFrom","i":0,"id":65})");
			check(asked("discardKit"), "play from a row asks");
			desk.onDeviceSysex(status(ed::MdStatus::SequencerMode, 0));
			t.playing = true;
			desk.onTelemetry(t);
			send(R"({"op":"seqMode","song":true,"id":66})");
			check(asked("discardKit"), "SONG mode while the pattern plays asks");
			send(R"({"op":"seqMode","song":false,"id":67})");
			check(!asked("discardKit"), "PATTERN mode asks nothing");
			t.playing = false;
			desk.onTelemetry(t);
			song.rows[1].pattern = pattern.position;
			desk.onDeviceSysex(ed::encodeMdSong(song));
			desk.onDeviceSysex(status(ed::MdStatus::SequencerMode, 1));
			send(R"({"op":"play","id":68})");
			check(!asked("discardKit"), "a song of the same kit asks nothing");
			desk.onDeviceSysex(status(ed::MdStatus::SequencerMode, 0));
		}

		// CLASSIC: a pattern loads no kit
		desk.onDeviceSysex(status(ed::MdStatus::LockMode, 0));
		send(R"({"op":"select","p":21,"id":7})");
		check(lastOf("result")->find("ok")->asBool() && sent(ed::mdLoadPattern(21)), "CLASSIC: a pattern not read yet is picked at once");
	}

	// DESIGN-edit-flow.md: a lock lane drawn at 60 edits a second: at most 5 dumps a second, one read-back.
	void testPacedLockDraw()
	{
		std::vector<std::vector<uint8_t>> wire;
		double now = 0;
		Desk::Port port;
		port.device.sendSysex = [&](const std::vector<uint8_t>& _b) { wire.push_back(_b); };
		port.device.sendKitParam = [](uint8_t, uint8_t, uint8_t) {};
		port.toPage = [&](const Value& _m) { g_published.push_back(_m); };
		port.device.nowMs = [&] { return now; };
		Desk desk(port);
		desk.onTelemetry(Telemetry{});
		const auto status = [](const ed::MdStatus _p, const uint8_t _v)
		{
			return std::vector<uint8_t>{0xf0, 0x00, 0x20, 0x3c, 0x02, 0x00, 0x72, static_cast<uint8_t>(_p), _v, 0xf7};
		};
		auto pattern = *ed::decodeMdPattern(load("programmed_pattern_1.syx"));
		auto kit = *ed::decodeMdKit(load("programmed_kit_0.syx"));
		pattern.kit = kit.position;
		for(size_t s = 0; s < 16; ++s)
			pattern = ed::withTrig(pattern, 0, s, true);
		desk.onPageMessage(cmd(R"({"op":"ready"})"));
		desk.onDeviceSysex(status(ed::MdStatus::Pattern, pattern.position));
		desk.onDeviceSysex(status(ed::MdStatus::Kit, kit.position));
		desk.onDeviceSysex(ed::encodeMdPattern(pattern));
		desk.onDeviceSysex(ed::encodeMdKit(kit));
		wire.clear();
		int dumps = 0, requests = 0;
		const auto count = [&]
		{
			for(const auto& m : wire)
			{
				if(m.size() > 6 && m[6] == ed::g_mdPatternDump) ++dumps;
				if(m.size() > 6 && m[6] == 0x68) ++requests;
			}
			wire.clear();
		};
		const double start = 1000;
		for(int n = 0; n < 120; ++n)	// 2 s at 60 edits a second, the session ticking every 8 ms
		{
			const double at = start + n * 1000.0 / 60;
			while(now + 8 < at) { now += 8; desk.tick(); }
			now = at;
			desk.onPageMessage(cmd("{\"op\":\"lock\",\"p\":" + std::to_string(pattern.position) + ",\"t\":0,\"i\":1,\"s\":"
				+ std::to_string(n % 16) + ",\"v\":" + std::to_string(n) + ",\"g\":9}"));
		}
		count();
		// B-014: a dump at most every 1.7 s (the stream at MIDI cable speed), latest wins
		check(dumps == 2 && requests == 0, "a 2 s draw: two dumps (the first at once, the next after the first one's cable time) (" + std::to_string(dumps) + "), no read-back mid-gesture");
		for(int i = 0; i < 300; ++i) { now += 8; desk.tick(); }
		count();
		check(dumps == 3 && requests == 1, "then the last value and exactly one read-back (" + std::to_string(dumps) + " dumps, " + std::to_string(requests) + " read-backs)");
		check(desk.coreState().history().size() == 1, "one undo step");
		const auto* st = desk.coreState().state({DocKind::Pattern, pattern.position});
		check(st && st->pending && std::holds_alternative<ed::MdPattern>(*st->pending) && ed::usedLockRows(std::get<ed::MdPattern>(*st->pending)) > 0, "the page shows the last value, pending");
	}

	// OS X.14: its machines, TONAL and LFO shapes in the kit that plays; a kit of OS 1.63 refuses them.
	void testKitEditsX14()
	{
		constexpr uint32_t sw = 4;
		auto kit = *ed::decodeMdKit(load("programmed_kit_0.syx"));
		const auto edits = [&](const std::string& _command)
		{
			Documents docs;
			docs.working = WorkingKit{kit};
			Clipboard clip;
			return apply(docs, cmd(_command), clip, {kit.position});
		};
		const auto k = "\"k\":" + std::to_string(kit.position);
		const auto machine = "{\"op\":\"machine\"," + k + ",\"t\":2,\"model\":4}";
		const auto tonal = "{\"op\":\"tonal\"," + k + ",\"t\":2,\"on\":true}";
		const auto shape = "{\"op\":\"lfo\"," + k + ",\"t\":2,\"field\":\"shape1\",\"v\":10}";
		for(const auto& c : {machine, tonal, shape})
			check(!edits(c).errors.empty() && edits(c).changes.empty(), "OS 1.63 refuses X.14's edits");

		kit.version = ed::MdKit::g_versionX14;
		kit.revision = ed::MdKit::g_revisionX14;
		kit.models[2] |= ed::g_mdTonalFlag;
		auto r = edits(machine);
		check(r.errors.empty() && r.changes.size() == 1, "X.14 takes its machine");
		if(r.changes.size() == 1)
		{
			const auto& after = std::get<WorkingKit>(r.changes[0].after).kit;
			check(after.models[2] == (sw | ed::g_mdTonalFlag), "a new machine keeps the track's TONAL");
			const auto d = kitDelivery(kit, after);
			check(!d.edits.empty() && liveEditSysex(d.edits[0]) == ed::mdAssignMachine(2, sw, ed::MdMachineInit::Synthesis), "sent as on OS 1.63");
		}
		r = edits("{\"op\":\"tonal\"," + k + ",\"t\":2,\"on\":false}");
		check(r.errors.empty() && r.changes.size() == 1, "TONAL off");
		if(r.changes.size() == 1)
		{
			const auto& after = std::get<WorkingKit>(r.changes[0].after).kit;
			const auto d = kitDelivery(kit, after);
			check(after.models[2] == (kit.models[2] & ~ed::g_mdTonalFlag) && d.edits.size() == 9
				&& liveEditSysex(d.edits[0]) == ed::mdAssignMachineX14(2, after.models[2]), "TONAL goes with the machine, its values behind it");
		}
		check(edits(shape).errors.empty() && edits(shape).changes.size() == 1, "X.14 takes its LFO shapes");
	}

	// Pattern edits straight into the emulated machine's memory (upstream #125): a drag follows at 25 a second with no
	// dump, a read-back confirms at quiet, and what the machine did not take goes as a dump.
	void testDirectPatternEdits()
	{
		using PE = ed::PatternEdit;
		std::vector<std::vector<uint8_t>> wire;
		std::vector<size_t> batches;
		double now = 0;
		bool takes = true, keeps = true;	// the port says yes; the machine's memory really changes
		auto pattern = *ed::decodeMdPattern(load("programmed_pattern_1.syx"));
		auto kit = *ed::decodeMdKit(load("programmed_kit_0.syx"));
		pattern.kit = kit.position;
		for(size_t s = 0; s < 16; ++s)
			pattern = ed::withTrig(pattern, 0, s, true);
		auto machine = pattern;
		Desk::Port port;
		port.device.sendSysex = [&](const std::vector<uint8_t>& _b) { wire.push_back(_b); };
		port.device.sendKitParam = [](uint8_t, uint8_t, uint8_t) {};
		port.device.editPattern = [&](const uint8_t _p, const std::vector<PE>& _edits)
		{
			check(_p == pattern.position && !_edits.empty(), "the edits name their pattern");
			if(!takes)
				return false;
			batches.push_back(_edits.size());
			for(const auto& e : _edits)
				if(keeps && e.kind == PE::Kind::Lock)
					machine = *ed::withLock(machine, e.track, e.param, e.step, e.value);
			// the firmware's way: an unused row is 0xff (the editor's dump has zeros)
			if(keeps && ed::usedLockRows(machine) < machine.lockRows.size())
				machine.lockRows.back().fill(0xff);
			return true;
		};
		port.toPage = [&](const Value& _m) { g_published.push_back(_m); };
		port.device.nowMs = [&] { return now; };
		Desk desk(port);
		Telemetry t;
		t.valid = true;
		t.patternEdits = true;
		t.bootAnimation = 0;
		t.playing = true;
		t.step = 0;
		t.pattern = pattern.position;
		desk.onTelemetry(t);
		const auto status = [](const ed::MdStatus _p, const uint8_t _v)
		{
			return std::vector<uint8_t>{0xf0, 0x00, 0x20, 0x3c, 0x02, 0x00, 0x72, static_cast<uint8_t>(_p), _v, 0xf7};
		};
		desk.onPageMessage(cmd(R"({"op":"ready"})"));
		desk.onDeviceSysex(status(ed::MdStatus::Pattern, pattern.position));
		desk.onDeviceSysex(status(ed::MdStatus::Kit, kit.position));
		desk.onDeviceSysex(ed::encodeMdPattern(pattern));
		desk.onDeviceSysex(ed::encodeMdKit(kit));
		int dumps = 0, requests = 0;
		// what the machine does with the wire: takes a dump, answers a request
		const auto run = [&](const double _ms)
		{
			for(const double end = now + _ms; now < end;)
			{
				now += 8;
				desk.tick();
				const auto out = std::exchange(wire, {});
				for(const auto& m : out)
				{
					if(m.size() > 9 && m[6] == ed::g_mdPatternDump)
					{
						++dumps;
						machine = *ed::decodeMdPattern(m);
					}
					if(m.size() > 7 && m[6] == 0x68 && m[7] == pattern.position)
					{
						++requests;
						desk.onDeviceSysex(ed::encodeMdPattern(machine));
					}
				}
			}
		};
		const auto lock = [&](const int _step, const int _value, const int _gesture)
		{
			desk.onPageMessage(cmd("{\"op\":\"lock\",\"p\":" + std::to_string(pattern.position) + ",\"t\":0,\"i\":1,\"s\":"
				+ std::to_string(_step) + ",\"v\":" + std::to_string(_value) + ",\"g\":" + std::to_string(_gesture) + "}"));
		};
		const auto pending = [&]
		{
			const auto* st = desk.coreState().state({DocKind::Pattern, pattern.position});
			return st && st->pending.has_value();
		};
		run(3000);
		dumps = requests = 0;
		batches.clear();
		for(int n = 0; n < 120; ++n)
		{
			lock(n % 16, n, 9);
			run(16);
		}
		check(dumps == 0 && requests == 0 && batches.size() > 40, "a 2 s draw while playing: no dump, the machine follows 25 times a second ("
			+ std::to_string(batches.size()) + " batches, " + std::to_string(dumps) + " dumps)");
		run(50);
		check(ed::lockValue(machine, 0, 1, 119 % 16) == 119, "the last value is in the machine at once");
		run(2000);
		check(dumps == 0 && requests == 1 && !pending(), "one read-back at quiet confirms it (" + std::to_string(requests) + " read-backs)");

		// what no edit covers goes as a dump, and an edit right after it waits for it
		batches.clear();
		desk.onPageMessage(cmd("{\"op\":\"length\",\"p\":" + std::to_string(pattern.position) + ",\"v\":13,\"g\":10}"));
		lock(3, 77, 11);
		run(200);
		check(batches.empty(), "nothing is written under a dump on its way");
		run(6000);
		check(ed::lockValue(machine, 0, 1, 3) == 77 && !pending(), "both arrive");

		// a firmware that takes none (X.14): dumps, at a dump's own pace
		dumps = 0;
		batches.clear();
		t.patternEdits = false;
		desk.onTelemetry(t);
		for(int n = 0; n < 60; ++n)
		{
			lock(6, n, 14);
			run(16);
		}
		const int drawn = dumps;
		run(6000);
		check(batches.empty() && drawn > 0 && drawn <= 8 && ed::lockValue(machine, 0, 1, 6) == 59 && !pending(),
			"a firmware without direct edits gets dumps at their own pace (" + std::to_string(drawn) + " in a second)");
		t.patternEdits = true;
		desk.onTelemetry(t);

		// refused by the port: a dump
		dumps = 0;
		takes = false;
		lock(4, 55, 12);
		run(4000);
		check(dumps == 1 && ed::lockValue(machine, 0, 1, 4) == 55 && !pending(), "edits not possible now: the pattern goes as a dump");
		takes = true;

		// said yes, but the memory did not change (the firmware was starting): the read-back shows it, the dump follows
		dumps = 0;
		keeps = false;
		batches.clear();
		lock(5, 66, 13);
		run(6000);
		check(batches.size() == 1 && dumps == 1 && ed::lockValue(machine, 0, 1, 5) == 66 && !pending(), "edits the machine did not keep go as one dump ("
			+ std::to_string(batches.size()) + " batches, " + std::to_string(dumps) + " dumps)");
	}

	// Control All (manual p.37, DESIGN-edit-flow.md): one tweak intent, the machine's own gesture on the
	// emulator (FUNCTION held, the knob turned by each tick's net steps, released at quiet), coalesced CCs
	// over MIDI; one undo step per gesture; the firmware's skips.
	void testControlAll()
	{
		const auto modelOf = [](const char* _name)
		{
			for(uint32_t m = 0; m < 256; ++m)
				if(ed::mdMachineName(m) == _name)
					return static_cast<uint8_t>(m);
			return static_cast<uint8_t>(0);
		};
		auto kit = *ed::decodeMdKit(load("programmed_kit_0.syx"));
		for(size_t t = 0; t < 16; ++t)
		{
			kit.models[t] = modelOf("TRX-BD");
			kit.params[t][1] = static_cast<uint8_t>(10 + t);
			kit.params[t][9] = static_cast<uint8_t>(10 + t);
		}
		kit.models[0] = modelOf("RAM-R1");
		kit.models[1] = modelOf("CTR-AL");
		kit.models[2] = modelOf("MID-01");
		kit.models[3] = modelOf("GND-SIN");	// no synthesis parameter 5
		kit.params[4][1] = 125;
		check(!controlAllReaches(kit.models[0], 1) && controlAllReaches(kit.models[0], 9) && !controlAllReaches(kit.models[1], 9)
			&& !controlAllReaches(kit.models[2], 20) && controlAllReaches(kit.models[3], 4) && controlAllReaches(kit.models[5], 4)
			&& !controlAllLeads(kit.models[0]) && !controlAllLeads(kit.models[1]) && !controlAllLeads(kit.models[2]) && controlAllLeads(kit.models[3]),
			"Control All as the firmware: not CTR or MIDI, a RAM recorder not on synthesis; they cannot lead either");
		{
			const auto f = [&](const char* _m) { return ed::mdMachineFacts(modelOf(_m)); };
			const auto rom = f("ROM-05"), rp = f("RAM-P2"), rr = f("RAM-R3"), ctr = f("CTR-EQ"), mid = f("MID-01"), pi = f("P-I-BD"), gnd = f("GND-EMPTY");
			check(rom.sampler && rom.family == "ROM" && rp.sampler && !rp.recorder && rr.recorder && !rr.sampler && rr.audio && !ctr.audio && !mid.audio
				&& pi.family == "P-I" && pi.audio && !pi.sampler && gnd.empty && !f("GND-SIN").empty && ed::mdMachineFacts(9999).family.empty(),
				"a machine's facts, from its name in one place: sample players, recorders, no sound of their own (MID, CTR), the empty track");
		}
		{
			Documents docs;
			docs.working = WorkingKit{kit};
			Clipboard clip;
			const auto r = apply(docs, cmd("{\"op\":\"tweak\",\"k\":" + std::to_string(kit.position) + R"(,"group":"syn","knob":1,"d":5})"), clip,
				{kit.position});
			check(r.errors.empty() && r.changes.size() == 1, "a tweak is one change of the working kit");
			if(r.changes.size() == 1)
			{
				const auto& k = std::get<WorkingKit>(r.changes[0].after).kit;
				check(k.params[0][1] == 10 && k.params[1][1] == 11 && k.params[2][1] == 12, "RAM, CTR, MIDI tracks stay");
				check(k.params[3][1] == 18 && k.params[4][1] == 127 && k.params[15][1] == 30, "the others move by 5, held at 127");
			}
		}

		std::vector<std::vector<uint8_t>> wire;
		std::vector<std::string> keys;
		std::vector<std::pair<uint8_t, int>> turns;
		std::vector<std::array<uint8_t, 3>> params;
		double now = 0;
		Desk::Port port;
		port.device.sendSysex = [&](const std::vector<uint8_t>& _b) { wire.push_back(_b); };
		port.device.sendKitParam = [&](uint8_t _t, uint8_t _i, uint8_t _v) { params.push_back({_t, _i, _v}); };
		port.device.pressKey = [&](const std::string& _k) { keys.push_back(_k); return true; };
		port.device.turnKnob = [&](uint8_t _e, int _s) { turns.emplace_back(_e, _s); return true; };
		port.toPage = [&](const Value& _m) { g_published.push_back(_m); };
		port.device.nowMs = [&] { return now; };
		const auto status = [](const ed::MdStatus _p, const uint8_t _v)
		{
			return std::vector<uint8_t>{0xf0, 0x00, 0x20, 0x3c, 0x02, 0x00, 0x72, static_cast<uint8_t>(_p), _v, 0xf7};
		};
		auto pattern = *ed::decodeMdPattern(load("programmed_pattern_1.syx"));
		pattern.kit = kit.position;
		const auto tweak = [&](Desk& _d, const char* _group, const int _knob, const int _delta)
		{
			_d.onPageMessage(cmd("{\"op\":\"tweak\",\"k\":" + std::to_string(kit.position) + ",\"group\":\"" + _group + "\",\"knob\":"
				+ std::to_string(_knob) + ",\"d\":" + std::to_string(_delta) + ",\"g\":42}"));
		};
		const auto imageOf = [](const ed::MdKit& _k)
		{
			const auto img = ed::mdWorkingKitImage(_k);
			std::vector<uint8_t> r{_k.position, 0};
			r.insert(r.end(), img.begin(), img.end());
			return r;
		};
		{
			Desk desk(port);
			desk.onPageMessage(cmd(R"({"op":"ready"})"));
			desk.onDeviceSysex(status(ed::MdStatus::Pattern, pattern.position));
			desk.onDeviceSysex(status(ed::MdStatus::Kit, kit.position));
			desk.onDeviceSysex(ed::encodeMdPattern(pattern));
			desk.onDeviceSysex(ed::encodeMdKit(kit));
			desk.onWorkingKitMemory(imageOf(kit));
			Telemetry t;
			t.valid = true;
			t.bootAnimation = 0;
			t.knobPage = 0;
			t.panelPending = 0;
			desk.onTelemetry(t);
			desk.tick();
			keys.clear(); turns.clear(); params.clear(); wire.clear();
			tweak(desk, "syn", 1, 2);
			tweak(desk, "syn", 1, 3);
			tweak(desk, "syn", 1, -1);
			check(desk.documents().working && desk.documents().working->kit.params[5][1] == 19 && desk.documents().working->kit.params[0][1] == 10,
				"the page sees every track at once (pending)");
			// The machine reports its gesture's steps as CCs (the plug-in's parameters): they are its way to the
			// values, not new edits (0.2.1: folded in, a Sound page drag ended part way).
			desk.onHostKitParam(5, 1, 16);
			desk.onHostKitParam(7, 1, 18);
			check(desk.documents().working->kit.params[5][1] == 19 && desk.documents().working->kit.params[7][1] == 21,
				"the machine's own steps while Control All is on its way do not replace its values");
			// The keys wait for a dump request in flight (the library's background read here; this fake never answers);
			// the first track that can lead (T4, GND-SIN) is selected first, and the machine's status says so.
			// The machine answers the track status (T1 selected until the SET STATUS to T4).
			uint8_t selected = 0;
			const auto machineTicks = [&](const int _n, const bool _untilTurn)
			{
				for(int i = 0; i < _n && !(_untilTurn && !turns.empty()); ++i)
				{
					now += 8;
					desk.tick();
					for(const auto& m : wire)
						if(m == ed::mdSetStatus(ed::MdStatus::Track, 3))
							selected = 3;
					for(const auto& m : wire)
						if(m == ed::mdStatusRequest(ed::MdStatus::Track))
							desk.onDeviceSysex(status(ed::MdStatus::Track, selected));
					wire.erase(std::remove(wire.begin(), wire.end(), ed::mdStatusRequest(ed::MdStatus::Track)), wire.end());
				}
			};
			machineTicks(400, true);
			check(std::find(wire.begin(), wire.end(), ed::mdSetStatus(ed::MdStatus::Track, 3)) != wire.end(), "the leading track is selected first");
			check(keys == std::vector<std::string>{"hold:function"} && turns.size() == 1 && turns[0] == std::make_pair(uint8_t(1), 4),
				"the emulator: FUNCTION held, knob B turned once by the tick's net steps (+4)");
			check(params.empty() && std::none_of(wire.begin(), wire.end(), [](const std::vector<uint8_t>& _m) { return _m.size() > 6 && (_m[6] == 0x52 || _m[6] == 0x67 || _m[6] == 0x5b); }),
				"no CCs, no dump");
			for(int i = 0; i < 25; ++i) { now += 8; desk.tick(); }
			check(keys.size() == 2 && keys[1] == "release:function", "FUNCTION let go at quiet");
			auto moved = desk.documents().working->kit;
			desk.onWorkingKitMemory(imageOf(moved));
			desk.tick();
			check(!desk.coreState().state({DocKind::WorkingKit, 0})->pending, "settled when memory shows every track");
			check(desk.coreState().history().size() == 1, "one undo step per gesture");
			// Another page: the knob page first, with FUNCTION up.
			keys.clear(); turns.clear();
			tweak(desk, "fx", 1, 1);
			now += 8;
			desk.tick();
			check(keys == std::vector<std::string>{"page"} && turns.empty(), "the effects knob: the page key first");
			t.knobPage = 1;
			desk.onTelemetry(t);
			machineTicks(50, false);
			check(keys.size() == 3 && keys[1] == "hold:function" && keys[2] == "release:function" && turns.size() == 1
				&& turns[0] == std::make_pair(uint8_t(1), 1), "then FUNCTION held, knob B of the effects page turned, FUNCTION let go");

			// The Sound workspace's regression (0.2.1): the machine's gesture is a fact to check. A knob page the
			// machine never reaches (its page key does nothing where it is), or a FUNCTION it lost (only the
			// selected track moved): once the gesture is over, every value memory does not show goes as a CC.
			const auto wantedCcs = [&](const uint8_t _index, const std::optional<uint8_t> _except)
			{
				const auto& want = desk.documents().working->kit;
				int missing = 0, extra = 0;
				for(uint8_t tr = 0; tr < 16; ++tr)
				{
					const bool reached = controlAllReaches(want.models[tr], _index) && (!_except || tr != *_except);
					const bool got = std::any_of(params.begin(), params.end(), [&](const std::array<uint8_t, 3>& _p)
						{ return _p[0] == tr && _p[1] == _index && _p[2] == want.params[tr][_index]; });
					missing += reached && !got;
					extra += !reached && got;
				}
				return missing == 0 && extra == 0;
			};
			desk.onWorkingKitMemory(imageOf(desk.documents().working->kit));
			machineTicks(20, false);
			t.knobPage = 2;
			desk.onTelemetry(t);
			keys.clear(); turns.clear(); params.clear();
			tweak(desk, "syn", 2, 3);
			machineTicks(200, false);
			const auto pageKeys = std::count(keys.begin(), keys.end(), std::string("page"));
			check(turns.empty() && pageKeys >= 1 && pageKeys <= 5 && wantedCcs(2, std::nullopt),
				"Sound, a synthesis knob the machine's page key never reaches: given up after " + std::to_string(pageKeys) + " page keys, the values as CCs");
			desk.onWorkingKitMemory(imageOf(desk.documents().working->kit));
			machineTicks(5, false);
			check(!desk.coreState().state({DocKind::WorkingKit, 0})->pending, "Sound: and memory showing them settles the edit");
			// FUNCTION lost: the knob turned the selected track (T4) alone.
			t.knobPage = 0;
			desk.onTelemetry(t);
			keys.clear(); turns.clear(); params.clear();
			const auto start = desk.documents().working->kit;
			tweak(desk, "syn", 3, 2);
			machineTicks(400, true);	// after the library's request in flight (this fake never answers)
			auto lone = start;
			lone.params[3][3] = desk.documents().working->kit.params[3][3];
			desk.onWorkingKitMemory(imageOf(lone));
			machineTicks(80, false);
			check(turns.size() == 1 && wantedCcs(3, uint8_t(3)), "Sound: FUNCTION lost, only the lead moved: the other tracks' values as CCs");
		}
		{
			// HW MIDI (no panel): coalesced CCs, at most one per track per tick.
			Desk desk(port);
			desk.setEngine(Desk::defaultAdapter(wireProfile(), port.device));
			desk.onTelemetry(Telemetry{});
			desk.onPageMessage(cmd(R"({"op":"ready"})"));
			desk.onDeviceSysex(status(ed::MdStatus::Pattern, pattern.position));
			desk.onDeviceSysex(status(ed::MdStatus::Kit, kit.position));
			desk.onDeviceSysex(ed::encodeMdPattern(pattern));
			desk.onDeviceSysex(ed::encodeMdKit(kit));
			now += 100;
			desk.tick();
			params.clear(); keys.clear(); turns.clear();
			size_t most = 0;
			for(int n = 0; n < 60; ++n)	// 1 s at 60 moves a second
			{
				tweak(desk, "fx", 1, n % 2 ? 1 : 2);
				params.clear();
				now += 1000.0 / 60;
				desk.tick();
				most = std::max(most, params.size());
				std::map<uint8_t, int> perTrack;
				for(const auto& p : params)
					++perTrack[p[0]];
				for(const auto& [tr, c] : perTrack)
					check(c <= 1, "HW: at most one CC per track per tick");
			}
			check(keys.empty() && turns.empty() && most > 0 && most <= 14, "HW: CCs only, at most 14 a tick here (14 tracks reached)");
			check(desk.coreState().history().size() == 1, "HW: one undo step");
		}
	}

	// P4: the start-up animation holds input; chaining, mutes from memory.
	void testLive()
	{
		check(validateChain({1, 3}).empty() && !validateChain({1}).empty() && !validateChain({1, 17}).empty()
			&& !validateChain({2, 2}).empty(), "chains: two or more, one bank, each once");
		check(chainKeys({3, 1, 4}, 0) == std::vector<std::string>{"chain:0:3,1,4"}, "chain A04 A02 A05: BANK A/E + TRIGs 4 2 5");
		check(chainKeys({65, 64}, 0) == std::vector<std::string>{"bankGroup", "chain:0:1,0"}, "bank E from A-D: BANK GROUP first");
		check(chainKeys({65, 64}, 1) == std::vector<std::string>{"chain:0:1,0"}, "bank E in E-H: no BANK GROUP");
		check(chainKeys({35, 36}, -1).empty(), "unknown BANK GROUP: no keys");

		std::vector<std::vector<uint8_t>> wire;
		std::vector<std::string> keys;
		std::vector<Value> page;
		double now = 0;
		Desk::Port port;
		port.device.sendSysex = [&](const std::vector<uint8_t>& _b) { wire.push_back(_b); };
		port.device.pressKey = [&](const std::string& _k) { keys.push_back(_k); return true; };
		port.device.sendMute = [](uint8_t, bool) {};
		port.toPage = [&](const Value& _m) { page.push_back(_m); g_published.push_back(_m); };
		port.device.nowMs = [&] { return now; };
		Desk desk(port);
		const auto last = [&](const char* _type) -> const Value*
		{
			for(auto it = page.rbegin(); it != page.rend(); ++it)
				if(it->find("type")->asString() == _type)
					return &*it;
			return nullptr;
		};
		const auto ok = [&] { const auto* r = last("result"); return r && r->find("ok")->asBool(); };
		const auto firmware = [&] { const auto* m = last("machine"); return m ? m->find("doc")->find("lifecycle")->asString() : std::string(); };
		Telemetry t;
		t.valid = true;
		t.bootAnimation = 1;
		t.bankGroup = 0;
		t.chainKnown = true;
		desk.onTelemetry(t);
		desk.onPageMessage(cmd(R"({"op":"ready"})"));
		desk.onDeviceSysex({0xf0, 0x00, 0x20, 0x3c, 0x02, 0x00, 0x72, 0x04, 0x02, 0xf7});
		desk.onDeviceSysex({0xf0, 0x00, 0x20, 0x3c, 0x02, 0x00, 0x72, 0x02, 0x05, 0xf7});
		desk.tick();
		check(desk.isReady() && !desk.isInputReady() && firmware() == "animating", "status answered, animation running: BOOTING OS");
		desk.showLcd(std::vector<uint8_t>(1024, 0x0f));
		check(last("lcd") && last("lcd")->find("bits")->asString().size() == 1368, "while it starts the machine's own LCD goes to the page");
		desk.onPageMessage(cmd(R"({"op":"play","id":1})"));
		check(!ok() && keys.empty(), "PLAY is held back during the animation");
		t.bootAnimation = 0;
		desk.onTelemetry(t);
		desk.tick();
		check(desk.isInputReady() && firmware() == "ready", "animation over: ready");
		// A pick still waiting for the pattern end (queued), then a chain: the chain is what plays.
		desk.onPageMessage(cmd(R"({"op":"select","p":7,"id":20})"));
		desk.tick();
		const auto queued = [&]
		{
			const auto* q = last("machine")->find("doc")->find("pattern")->find("queued");
			return q && q->isNumber() ? static_cast<int>(q->asNumber()) : -1;
		};
		check(queued() == 7, "A08 picked: queued");
		wire.clear();
		desk.onPageMessage(cmd(R"({"op":"chain","patterns":[3,1,4],"id":2})"));
		check(ok() && keys.back() == "chain:0:3,1,4", "chain command: the machine's keys");
		check(!wire.empty() && wire.front() == ed::mdSetStatus(ed::MdStatus::SequencerMode, 0), "pattern mode first: SONG mode gives way to the chain");
		t.chain.active = true;
		t.chain.patterns = {3, 1, 4};
		t.chain.next = 1;
		t.mutes = 0x0005;
		desk.onTelemetry(t);
		desk.tick();
		check(queued() == -1, "the firmware holds the chain: the queued A08 is dropped (the chain plays next)");
		const auto* m = last("machine");
		const auto& d = *m->find("doc")->find("desk");
		check(d.find("chain")->find("active")->asBool() && d.find("chain")->find("patterns")->asArray().size() == 3,
			"the page sees the firmware's chain");
		check(d.find("mutes")->asArray().size() == 2 && d.find("mutesSource")->asString() == "memory", "mutes 1 and 3 from memory");
		wire.clear();
		desk.onPageMessage(cmd(R"({"op":"select","p":9,"id":3})"));
		const auto* ask = last("ask");
		check(ask && ask->find("ask")->asString() == "breakChain" && wire.empty(), "select while chained asks first");
		desk.onPageMessage(cmd(R"({"op":"select","p":9,"force":true,"id":4})"));
		check(!wire.empty() && wire.front() == ed::mdLoadPattern(9), "the ask answered with force: LOAD PATTERN");
		wire.clear();
		desk.onPageMessage(cmd(R"({"op":"chainClear","id":5})"));
		check(ok() && !wire.empty() && wire.front() == ed::mdLoadPattern(2), "CLEAR = LOAD PATTERN of the current pattern");
		desk.onPageMessage(cmd(R"({"op":"chain","patterns":[1,17],"id":6})"));
		check(!ok(), "a chain across banks is refused");

		// The page sends the chain again at every pad: while the keys of one are on their way the
		// next waits, and only the latest is pressed (the device reports its keys pending, then none).
		const auto workOff = [&](const int _bankGroup)
		{
			t.panelPending = 2;
			desk.onTelemetry(t);
			desk.tick();
			t.panelPending = 0;
			t.bankGroup = _bankGroup;
			desk.onTelemetry(t);
			desk.tick();
		};
		// Keys wait while a dump request is in flight: answer the background loads first.
		for(int round = 0; round < 4000; ++round)
		{
			auto sent = std::move(wire);
			wire.clear();
			for(const auto& m : sent)
			{
				if(m.size() != 9)
					continue;
				const auto s = m[7];
				if(m == ed::mdKitRequest(s)) { ed::MdKit k; k.position = s; desk.onDeviceSysex(ed::encodeMdKit(k)); }
				else if(m == ed::mdPatternRequest(s)) { ed::MdPattern p; p.position = s; desk.onDeviceSysex(ed::encodeMdPattern(p)); }
				else if(m == ed::mdSongRequest(s)) { ed::MdSong g; g.position = s; desk.onDeviceSysex(ed::encodeMdSong(g)); }
				else if(m == ed::mdGlobalRequest(s)) { ed::MdGlobal g; g.position = s; desk.onDeviceSysex(ed::encodeMdGlobal(g)); }
			}
			now += 20;
			desk.tick();
			if(!desk.isBusy() && desk.documents().kits.size() == 64 && desk.documents().patterns.size() == 128 && wire.empty())
				break;
		}
		check(desk.documents().kits.size() == 64, "the background loads answered");
		t.panelPending = 0;
		desk.onTelemetry(t);
		now += 5000;
		desk.tick();
		wire.clear();
		keys.clear();
		desk.onPageMessage(cmd(R"({"op":"chain","patterns":[65,64],"id":7})"));
		check(ok() && keys == std::vector<std::string>{"bankGroup", "chain:0:1,0"}, "chain E02 E01 from A-D: BANK GROUP, then the chain");
		desk.onPageMessage(cmd(R"({"op":"chain","patterns":[65,64,66],"id":8})"));
		desk.onPageMessage(cmd(R"({"op":"chain","patterns":[65,64,66,67],"id":9})"));
		desk.tick();
		check(ok() && keys.size() == 2, "chains sent while the keys before are on their way wait");
		workOff(1);
		check(keys.size() == 3 && keys.back() == "chain:0:1,0,2,3", "then only the latest is pressed, from the group the machine is in now (no second BANK GROUP)");
		wire.clear();
		desk.onPageMessage(cmd(R"({"op":"chainClear","id":10})"));
		check(ok() && std::none_of(wire.begin(), wire.end(), [](const std::vector<uint8_t>& _b) { return _b == ed::mdLoadPattern(2); }),
			"CLEAR while the chain keys are on their way waits for them");
		workOff(1);
		check(std::any_of(wire.begin(), wire.end(), [](const std::vector<uint8_t>& _b) { return _b == ed::mdLoadPattern(2); }) && keys.size() == 3,
			"then LOAD PATTERN ends the chain");
		now += 2000;
		desk.onPageMessage(cmd(R"({"op":"chain","patterns":[65,64],"id":11})"));
		desk.onPageMessage(cmd(R"({"op":"chain","patterns":[65,66],"id":12})"));
		desk.onPageMessage(cmd(R"({"op":"select","p":5,"force":true,"id":13})"));
		workOff(1);
		check(keys.size() == 4, "a pick drops a chain still waiting for its keys");

		// a SAVE KIT just before: the keys could pass it, and the chain's first kit would be saved over the changed one
		now += 5000;
		workOff(1);
		keys.clear();
		desk.onPageMessage(cmd(R"({"op":"saveKit","id":14})"));
		desk.onPageMessage(cmd(R"({"op":"chain","patterns":[65,64],"id":15})"));
		check(ok() && keys.empty(), "a chain right after SAVE KIT waits for the save");
		now += 600;
		for(int round = 0; round < 20; ++round)
		{
			auto sent = std::move(wire);
			wire.clear();
			for(const auto& m : sent)
			{
				if(m.size() != 9)
					continue;
				const auto s = m[7];
				if(m == ed::mdKitRequest(s)) { ed::MdKit k; k.position = s; desk.onDeviceSysex(ed::encodeMdKit(k)); }
				else if(m == ed::mdPatternRequest(s)) { ed::MdPattern p; p.position = s; desk.onDeviceSysex(ed::encodeMdPattern(p)); }
				else if(m == ed::mdSongRequest(s)) { ed::MdSong g; g.position = s; desk.onDeviceSysex(ed::encodeMdSong(g)); }
				else if(m == ed::mdGlobalRequest(s)) { ed::MdGlobal g; g.position = s; desk.onDeviceSysex(ed::encodeMdGlobal(g)); }
			}
			now += 50;
			workOff(1);
		}
		check(!keys.empty() && keys.back() == "chain:0:1,0", "then it goes out");
	}

	// P4: the editor's setup (modulators, knob CCs) is saved with the project.
	void testSetup()
	{
		DeskSetup a;
		a.knobCcs = {30, 31, 32, 33, 34, 35, 36, 37};
		ModSource src;
		src.id = "lfo1";
		src.label = "LFO A";
		a.modulators.sources.push_back(src);
		std::vector<std::string> errors;
		const auto b = deskSetupFromJson(deskSetupToJson(a), errors);
		check(b == a && errors.empty(), "md-desk/setup: value -> JSON -> value");
		const auto bad = cmd(R"({"schema":"md-desk/setup","version":1,"knobCcs":[40,41,42,40,44,45,46,47],"solo":{"tracks":[2]}})");
		errors.clear();
		const auto c = deskSetupFromJson(bad, errors);
		check(c.knobCcs == DeskSetup::g_defaultKnobCcs && c.solo.tracks == std::vector<int>{2} && !errors.empty()
			&& errors[0].find("knobCcs[3]") != std::string::npos, "two knob rows on one CC: the default rows, the rest kept, the path said");

		// 1.0 promises to read a newer editor's setup (FOUNDATION.md, "What 1.0 promises to read"): a newer minor
		// version, members it does not know (ignored), values it does not know (the default) and items it cannot use
		// (left out alone)
		errors.clear();
		const auto future = deskSetupFromJson(cmd(R"({"schema":"md-desk/setup","version":1.3,"plates":{"a":1},
			"modulators":{"schema":"md-desk/modulators","version":1,"swing":3,
				"sources":[{"id":"l1","kind":"lfo","rate":"1/32","shape":9,"depth":50,"phase":0.5},{"id":"e1","kind":"envelope"},{"id":"r1","kind":"random"}],
				"links":[{"source":"l1","track":2,"param":12,"curve":"s"},{"source":"e1","track":1,"param":1},{"source":"r1","track":3,"param":40},
					{"source":"r1","track":4,"param":5,"bend":2}]},
			"knobCcs":[30,31,32,33,34,35,36,37,38,39],"solo":{"tracks":[3],"mutes":[1],"groups":[1]}})"), errors);
		const auto& fm = future.modulators;
		check(fm.sources.size() == 2 && fm.sources[0].id == "l1" && fm.sources[0].rate == ModSource{}.rate && fm.sources[0].shape == 0
			&& fm.sources[0].depth == 50 && fm.sources[1].id == "r1", "a newer setup: an unknown kind of source is left out, unknown values are the default");
		check(fm.links.size() == 2 && fm.links[0].curve == ModLink::Curve::Lin && fm.links[1].track == 4 && fm.links[1].param == 5,
			"its links to a source left out or to no such parameter are left out alone");
		check(future.knobCcs[0] == 30 && future.knobCcs[7] == 37 && future.solo.tracks == std::vector<int>{3} && future.solo.mutes == std::vector<int>{1},
			"its knob rows (the first eight) and solo load");
		check(errors.size() == 6, "and each thing left out or reset is an error");
		errors.clear();
		check(deskSetupFromJson(cmd(R"({"schema":"md-desk/setup","version":2,"knobCcs":[30,31,32,33,34,35,36,37]})"), errors) == DeskSetup{}
			&& errors.size() == 1 && errors[0].find("version") != std::string::npos, "a newer major version: the default setup, and said");
		errors.clear();
		check(deskSetupFromJson(cmd(R"({"schema":"xx-desk/setup","version":1})"), errors) == DeskSetup{} && errors.size() == 1,
			"another schema: the default setup, and said");

		std::vector<Value> saved, page;
		Desk::Port port;
		port.toPage = [&](const Value& _m) { page.push_back(_m); g_published.push_back(_m); };
		port.saveSetup = [&](const Value& _s) { saved.push_back(_s); };
		port.device.nowMs = [] { return 0.0; };
		Desk desk(port);
		desk.onTelemetry(Telemetry{});
		desk.onPageMessage(cmd(R"({"op":"ready"})"));
		desk.onDeviceSysex({0xf0, 0x00, 0x20, 0x3c, 0x02, 0x00, 0x72, 0x04, 0x00, 0xf7});
		check(desk.loadSetup(deskSetupToJson(a)).empty() && desk.setup() == a, "a project's setup loads");
		check(!desk.loadSetup(cmd(R"({"schema":"md-desk/setup","version":2})")).empty() && desk.setup() == DeskSetup{},
			"a setup it cannot read is the default, never the previous project's, and the errors come back");
		check(desk.loadSetup(deskSetupToJson(a)).empty() && desk.setup() == a, "the project's setup again");
		bool published = false;
		for(const auto& m : page)
			published |= m.find("type")->asString() == "setup";
		check(published, "and goes to the page");
		desk.onPageMessage(cmd(R"({"op":"knobs","ccs":[1,2,3,4,5,6,7,8],"id":1})"));
		check(!saved.empty() && saved.back().find("knobCcs")->asArray()[0].asNumber() == 1 && desk.setup().knobCcs[7] == 8,
			"new knob CCs are saved with the project");
		desk.onPageMessage(cmd(R"({"op":"modSet","id":2,"doc":{"schema":"md-desk/modulators","version":1,"sources":[],"links":[]}})"));
		check(saved.back().find("modulators")->find("sources")->asArray().empty(), "a modulator change is saved too");
		const auto before = saved.size();
		desk.onPageMessage(cmd(R"({"op":"knobs","ccs":[1,1,3,4,5,6,7,8],"id":3})"));
		check(saved.size() == before && desk.setup().knobCcs[1] == 2, "invalid knob CCs change nothing");

		// 0.8, MIDI Learn: the learned CCs are part of the setup: kept with the project, restored from it, and a knob row's
		// new CC takes its any-channel mappings with it (one command)
		{
			deskCore::LearnMapping any, onCh;
			any.ch = deskCore::g_learnAnyChannel; any.cc = 1; any.at = {0, -1, 3};
			onCh.ch = 2; onCh.cc = 1; onCh.at = {1, -1, 4}; onCh.mode = deskCore::LearnMode::RelativeSigned; onCh.invert = true;
			const auto n0 = saved.size();
			desk.setMappings({any, onCh});
			check(saved.size() == n0 + 1 && desk.mappings().size() == 2 && saved.back().find("mappings")->asArray().size() == 2,
				"setMappings: kept with the project");
			desk.setMappings({any, onCh});
			check(saved.size() == n0 + 1, "the same list again saves nothing");
			page.clear();
			desk.onPageMessage(cmd(R"({"op":"knobs","ccs":[41,2,3,4,5,6,7,8],"id":20})"));
			check(desk.mappings().size() == 2 && desk.mappings()[0].cc == 41 && desk.mappings()[0].ch == deskCore::g_learnAnyChannel
				&& desk.mappings()[1].cc == 1 && desk.mappings()[1].ch == 2, "knobs: the any-channel mapping follows the knob row's CC, the channel-specific one stays");
			check(saved.back().find("mappings")->asArray()[0].find("cc")->asNumber() == 41 && saved.back().find("knobCcs")->asArray()[0].asNumber() == 41,
				"and both are saved in the same step");
			const auto project = saved.back();
			desk.loadSetup(deskSetupToJson({}));
			check(desk.mappings().empty(), "a project without mappings: none");
			check(desk.loadSetup(project).empty() && desk.mappings().size() == 2 && desk.mappings()[1].invert
				&& desk.mappings()[1].mode == deskCore::LearnMode::RelativeSigned, "a project's mappings load");
			desk.tick();
			bool told = false;
			for(const auto& m : page)
				if(m.find("type")->asString() == "setup" && m.find("doc")->find("mappings") && m.find("doc")->find("mappings")->asArray().size() == 2)
					told = true;
			check(told, "and the setup document the page gets has them");
			std::vector<std::string> bad;
			const auto parsed = deskSetupFromJson(*elektronData::json::parse(R"({"schema":"md-desk/setup","version":1,"mappings":[
				{"ch":0,"cc":5,"t":2,"i":7},{"ch":0,"cc":6,"t":16,"i":0},{"ch":0,"cc":7,"t":0,"i":25}]})"), bad);
			check(parsed.mappings.size() == 1 && bad.size() == 2 && bad[0].find("$.mappings[1]") == 0 && bad[1].find("$.mappings[2]") == 0,
				"a mapping outside the learn limits (track 16, parameter 25) is left out alone, with its path");
			desk.loadSetup(deskSetupToJson({}));
			check(deskCore::g_learnMaxMappings == 128 && mdDesk::g_mdSetupSpec.learn.tracks == 16 && mdDesk::g_mdSetupSpec.learn.pages == 0
				&& mdDesk::g_mdSetupSpec.learn.params == 25, "the Machinedrum's learn limits: 16 tracks, no pages, 25 parameters (24 kit values and the level)");
		}

		// B-123: the page's solo and the mutes the person had before it are kept with the project
		const auto last = [&page](const char* _type) -> const Value*
		{
			for(auto it = page.rbegin(); it != page.rend(); ++it)
				if(it->find("type")->asString() == _type)
					return &*it;
			return nullptr;
		};
		const auto list = [](const Value* _m, const char* _key)
		{
			std::vector<int> out;
			if(_m)
				for(const auto& v : _m->find(_key)->asArray())
					out.push_back(static_cast<int>(v.asNumber()));
			return out;
		};
		const auto n = saved.size();
		desk.onPageMessage(cmd(R"({"op":"soloSet","id":4,"tracks":[5,2],"mutes":[1,9]})"));
		check(saved.size() == n + 1 && desk.setup().solo.tracks == std::vector<int>{2, 5} && desk.setup().solo.mutes == std::vector<int>{1, 9},
			"soloSet: the solo and the person's mutes are kept (sorted)");
		check(list(saved.back().find("solo"), "tracks") == std::vector<int>{2, 5}, "and saved with the project");
		desk.onPageMessage(cmd(R"({"op":"soloSet","id":5,"tracks":[2,5],"mutes":[1,9]})"));
		check(saved.size() == n + 1, "the same solo again saves nothing");
		desk.onPageMessage(cmd(R"({"op":"soloSet","id":6,"tracks":[2,16],"mutes":[]})"));
		desk.onPageMessage(cmd(R"({"op":"soloSet","id":7,"tracks":[3,3]})"));
		check(saved.size() == n + 1 && desk.setup().solo.tracks == std::vector<int>{2, 5}, "a track out of range or listed twice changes nothing");
		// the project comes back: the solo is said to the page, after a reset too, and a project without one clears it
		const auto saved1 = saved.back();
		page.clear();
		desk.loadSetup(deskSetupToJson({}));
		desk.tick();
		check(desk.setup().solo.empty() && last("solo") && list(last("solo"), "tracks").empty(), "a project without a solo: none, and the page is told");
		page.clear();
		check(desk.loadSetup(saved1).empty() && desk.setup().solo.tracks == std::vector<int>{2, 5} && desk.setup().solo.mutes == std::vector<int>{1, 9}, "a project's solo loads");
		desk.tick();
		check(list(last("solo"), "tracks") == std::vector<int>{2, 5} && list(last("solo"), "mutes") == std::vector<int>{1, 9}, "and is said to the page");
		page.clear();
		desk.onPageMessage(cmd(R"({"op":"ready"})"));
		desk.tick();
		check(list(last("solo"), "tracks") == std::vector<int>{2, 5}, "a page made again gets the solo");
		desk.onPageMessage(cmd(R"({"op":"soloSet","id":8,"tracks":[],"mutes":[4]})"));
		check(desk.setup().solo.empty() && desk.setup().solo.mutes.empty() && saved.back().find("solo") == nullptr,
			"no solo: no mutes of the person's kept, and the setup says no solo");

		// I-003: FOLLOW PLAYED TRACK is kept with the project (followPlayed), off by default and read leniently
		check(!desk.setup().followPlayed && saved.back().find("followPlayed") == nullptr, "follow: off by default, and not written while off");
		const auto m = saved.size();
		desk.onPageMessage(cmd(R"({"op":"followSet","id":9,"on":true})"));
		check(desk.setup().followPlayed && saved.size() == m + 1 && saved.back().find("followPlayed") && saved.back().find("followPlayed")->asBool(), "followSet on: kept with the project");
		desk.onPageMessage(cmd(R"({"op":"followSet","id":10,"on":true})"));
		check(saved.size() == m + 1, "the same value again saves nothing");
		const auto savedOn = saved.back();
		page.clear();
		check(desk.loadSetup(deskSetupToJson({})).empty() && !desk.setup().followPlayed, "a project without it: off");
		desk.tick();
		check(last("setup") && last("setup")->find("doc")->find("followPlayed") == nullptr, "and the page is told");
		check(desk.loadSetup(savedOn).empty() && desk.setup().followPlayed, "a project that has it: on");
		desk.tick();
		check(last("setup")->find("doc")->find("followPlayed")->asBool(), "and the page is told");
		check(desk.loadSetup(*elektronData::json::parse(R"({"schema":"md-desk/setup","version":1.1,"followPlayed":"yes","future":{"a":1}})")).size() == 1 && !desk.setup().followPlayed,
			"a value that is not a boolean is off, said, and a member it does not know is ignored");
		desk.onPageMessage(cmd(R"({"op":"followSet","id":11,"on":false})"));
		check(!desk.setup().followPlayed, "followSet off");
	}

	// P4: which trig a knob turn locks while live recording.
	void testLockStep()
	{
		ed::MdPattern p;
		p.length = 16;
		p = ed::withTrig(p, 14, 8, true);
		p = ed::withTrig(p, 14, 12, true);
		check(nextLockStep(p, 14, 7) == 8, "turn in step 8: locks the trig on step 9");
		check(nextLockStep(p, 14, 8) == 12, "turn in step 9 (its trig already started): the next trig, step 13");
		check(nextLockStep(p, 14, 13) == 8, "past the last trig: wraps to step 9");
		check(nextLockStep(p, 14, -1) == 8, "stopped: the first trig");
		check(!nextLockStep(p, 3, 5), "a track without trigs: none");
	}

	void testSongSlots();

	// P4: the kit library and pattern chooser as pure slot edits.
	void testLibrary()
	{
		Documents docs;
		auto kit = *ed::decodeMdKit(load("programmed_kit_0.syx"));
		auto other = kit;
		other.position = 9;
		docs.kits[kit.position] = kit;
		docs.kits[9] = other;
		auto pat = *ed::decodeMdPattern(load("programmed_pattern_1.syx"));
		docs.patterns[pat.position] = pat;
		auto p2 = pat;
		p2.position = 20;
		docs.patterns[20] = p2;
		Clipboard clip;
		check(!run(docs, cmd(R"({"op":"kitPaste","k":9})"), clip).errors.empty(), "paste needs a copy first");
		run(docs, cmd("{\"op\":\"kitCopy\",\"k\":" + std::to_string(kit.position) + "}"), clip);
		docs.kits[9].name[0] = 'Q';
		auto r = run(docs, cmd(R"({"op":"kitPaste","k":9})"), clip);
		check(r.errors.empty() && r.changes.size() == 1 && r.changes[0].ref().kind == DocKind::Kit && std::get<ed::MdKit>(r.changes[0].after).position == 9,
			"kit paste: a slot write into K10");
		r = run(docs, cmd(R"({"op":"kitClear","k":9})"), clip);
		check(r.changes.size() == 1 && isEmptyKit(std::get<ed::MdKit>(r.changes[0].after)), "kit clear: an empty kit");
		r = run(docs, cmd(R"({"op":"kitClear","k":9,"name":"A05"})"), clip);
		check(r.changes.size() == 1 && std::get<ed::MdKit>(r.changes[0].after).name[0] == 'A' && std::get<ed::MdKit>(r.changes[0].after).name[2] == '5', "kit clear with a name: the empty kit has it");
		{
			// A slot never written (OS 1.63, a fresh machine's K41): DEL bytes, every track GND-EMPTY.
			ed::MdKit unused;
			unused.name = {0x7f, 0x7f, 0x7f, 0x7f, 0x00, 0x10, 0x7f, 0, 0, 0, 0x7f, 0x7f, 0x7f, 0x7f, 0x00, 0x10};
			auto leftover = unused;
			leftover.name = {0x7f, 'M', 'X', ' ', 'K', 'I', 'T', ' ', '1', 0, 0, 0x7f, 0x17, 0x18, 0x7f, 0x19};
			auto named = unused;
			named.name = {'T', 'R', 'X', ' ', 'U', 'W', 0, 'B', 'E', 'T', 0, 0x7f, 0x17, 0x18, 0x7f, 0x19};
			check(kitNameText(unused).empty() && isEmptyKit(unused) && kitNameText(leftover).empty() && isEmptyKit(leftover),
				"an unwritten slot's bytes are no name: the slot is empty");
			check(kitNameText(named) == "TRX UW" && !isEmptyKit(named), "a name ends at its NUL (the bytes after it are not the name)");
		}
		r = run(docs, cmd(R"({"op":"kitRename","k":9,"name":"new kit"})"), clip);
		check(r.changes.size() == 1 && std::get<ed::MdKit>(r.changes[0].after).name[0] == 'N', "rename: upper case, 16 characters");
		check(!run(docs, cmd(R"({"op":"kitCopyTo","from":9,"to":9})"), clip).errors.empty(), "same slot refused");
		r = run(docs, cmd("{\"op\":\"kitCopyTo\",\"from\":" + std::to_string(kit.position) + ",\"to\":9,\"name\":\"e02 club\"}"), clip);
		check(r.changes.size() == 1 && kitNameText(std::get<ed::MdKit>(r.changes[0].after)) == "E02 CLUB", "a copy with a name of its own");
		{
			// the sound sets of a new beat: the host's kits, by number
			using Starters = deskCore::Starters<ed::MdKit>;
			check(!run(docs, cmd(R"({"op":"kitStarter","k":9,"set":0})"), clip).errors.empty(), "no sound set without a host that gives them");
			check(!MdModel::catalogue().find("starters"), "and none in the catalogue");
			auto club = kit;
			club.position = 0;
			club.levels[3] = 77;
			Starters::provide([club] { return Starters::Sets{{"Warm", club}, {"Club", club}}; });
			const auto list = Starters::list();
			check(MdModel::catalogue().find("starters") && list.asArray().at(1).find("name")->asString() == "Club" && list.asArray().at(1).find("kit")->asString() == kitNameText(kit),
				"the catalogue names the sets and their kits");
			r = run(docs, cmd(R"({"op":"kitStarter","k":9,"set":1})"), clip);
			const auto* put = r.changes.size() == 1 ? &std::get<ed::MdKit>(r.changes[0].after) : nullptr;
			check(put && put->position == 9 && put->levels[3] == 77 && kitNameText(*put) == "CLUB" && r.note == "Put CLUB into K10",
				"a sound set's kit goes into the slot under the set's name");
			r = run(docs, cmd(R"({"op":"kitStarter","k":9,"set":1,"name":"E01 Club"})"), clip);
			check(r.changes.size() == 1 && kitNameText(std::get<ed::MdKit>(r.changes[0].after)) == "E01 CLUB", "or under the name given");
			check(!run(docs, cmd(R"({"op":"kitStarter","k":9,"set":2})"), clip).errors.empty(), "a set that is not there is refused");
			Starters::provide({});
		}
		r = run(docs, cmd(R"({"op":"patClear","p":20})"), clip);
		const auto& cleared = std::get<ed::MdPattern>(r.changes.at(0).after);
		check(cleared.length == pat.length && cleared.kit == pat.kit
			&& std::all_of(cleared.trigs.begin(), cleared.trigs.end(), [](const uint64_t _t) { return !_t; }), "pattern clear: no trigs, length and kit link kept");
		r = run(docs, cmd("{\"op\":\"patCopyTo\",\"from\":" + std::to_string(pat.position) + ",\"to\":20}"), clip);
		check(r.errors.empty() && r.changes.empty(), "copying an identical pattern changes nothing");
		testSongSlots();
	}

	// 0.6 wave 1: the song slots (the library's actions over the songs shelf).
	void testSongSlots()
	{
		Documents docs;
		ed::MdSong first;
		first.position = 0;
		first.name = {'F', 'I', 'R', 'S', 'T'};
		first.rows = {ed::MdSongRow{3, 0, 1, 0, 0x0005, ed::MdSongRow::g_noTempo, 0, 16}, ed::MdSongRow{}};
		auto second = emptySong(first, 1);
		docs.songs[0] = first;
		docs.songs[1] = second;
		docs.songs[2] = emptySong(first, 2);
		docs.songs[2].name = {'O', 'L', 'D'};
		Clipboard clip;
		check(isEmptySong(second) && !isEmptySong(first) && !isEmptySong(docs.songs[2]), "a song is empty with no name and no row but END");
		check(!run(docs, cmd(R"({"op":"songPaste","s":1})"), clip).errors.empty(), "song paste needs a copy first");
		auto r = run(docs, cmd(R"({"op":"songCopy","s":0})"), clip);
		check(r.errors.empty() && r.clipboard && r.clipboard->song && r.clipboard->song->name[0] == 'F', "song copy: the clipboard holds the song");
		clip = *r.clipboard;
		r = run(docs, cmd(R"({"op":"songPaste","s":1})"), clip);
		check(r.errors.empty() && r.changes.size() == 1 && r.changes[0].ref().kind == DocKind::Song && r.changes[0].ref().slot == 1
				&& std::get<ed::MdSong>(r.changes[0].after).position == 1 && std::get<ed::MdSong>(r.changes[0].after).rows == first.rows,
			"song paste: the rows and name written into S02");
		r = run(docs, cmd(R"({"op":"songCopyTo","from":0,"to":2})"), clip);
		check(r.errors.empty() && r.changes.size() == 1 && std::get<ed::MdSong>(r.changes[0].after).position == 2, "song drag-copy: a slot write");
		r = run(docs, cmd(R"({"op":"songCopyTo","from":0,"to":1,"name":"saved as"})"), clip);
		check(r.errors.empty() && r.changes.size() == 1 && songNameText(std::get<ed::MdSong>(r.changes[0].after)) == "SAVED AS"
				&& std::get<ed::MdSong>(r.changes[0].after).rows == first.rows,
			"Save to...: the song, named, written into another slot (upper case)");
		check(!run(docs, cmd(R"({"op":"songCopyTo","from":0,"to":0})"), clip).errors.empty(), "song copy onto itself refused");
		check(!run(docs, cmd(R"({"op":"songCopyTo","from":0,"to":1,"name":"seventeen chars !!"})"), clip).errors.empty(), "a name of more than 16 characters is refused");
		r = run(docs, cmd(R"({"op":"songClear","s":2})"), clip);
		check(r.changes.size() == 1 && isEmptySong(std::get<ed::MdSong>(r.changes[0].after)) && std::get<ed::MdSong>(r.changes[0].after).position == 2,
			"song clear: no name, the END row alone");
		r = run(docs, cmd(R"({"op":"songRename","s":0,"name":"dub set"})"), clip);
		check(r.changes.size() == 1 && songNameText(std::get<ed::MdSong>(r.changes[0].after)) == "DUB SET"
				&& std::get<ed::MdSong>(r.changes[0].after).rows == first.rows,
			"song rename: the dump written back with the new name, the rows as they were");
		check(run(docs, cmd(R"({"op":"songRename","s":0,"name":"FIRST"})"), clip).changes.empty(), "renaming to the same name changes nothing");
		check(!run(docs, cmd(R"({"op":"songClear","s":9})"), clip).errors.empty(), "a song that is not loaded is refused");
	}

	// P4: HW MIDI link states.
	// Wave 2: pause, resume, play from a song row, panic, the tempo nudge (doc/modern-ux/PROBES-manual-gaps.md P1, P5).
	// B-171 (md-mix-heads-trigs step 7): a mute, then PLAY at once. The plug-in's parameter says the mute back before the
	// machine has it; the telemetry of PLAY still has the old mutes and must not undo it.
	void testMuteThenPlay()
	{
		double now = 0;
		int sent = 0;
		Desk::Port port;
		port.device.sendSysex = [](const std::vector<uint8_t>&) {};
		port.device.sendMute = [&](uint8_t, bool) { ++sent; };
		Value machine;
		std::string said;
		port.toPage = [&](const Value& _m) { if(_m.find("type")->asString() == "machine") machine = _m; if(_m.find("type")->asString() == "result") said = ed::json::write(_m); g_published.push_back(_m); };
		port.device.nowMs = [&] { return now; };
		Desk d(port);
		mdDesk::Telemetry t;
		t.valid = true;
		t.mutes = 0;
		t.bootAnimation = 0;
		const auto tell = [&](const bool _playing, const int _step, const int _mutes)
		{
			now += 20;
			t.playing = _playing;
			t.step = _step;
			t.mutes = _mutes;
			d.onTelemetry(t);
			d.tick();
		};
		const auto muted = [&] { return machine.find("doc")->find("desk")->find("mutes")->asArray().size(); };
		d.onPageMessage(*ed::json::parse(R"({"op":"ready"})"));
		d.setProbe(Desk::Probe::Running);
		d.onDeviceSysex({0xf0, 0x00, 0x20, 0x3c, 0x02, 0x00, 0x72, 0x04, 0, 0xf7});
		d.onDeviceSysex({0xf0, 0x00, 0x20, 0x3c, 0x02, 0x00, 0x72, 0x02, 0, 0xf7});
		for(int i = 0; i < 50; ++i)
			tell(false, 0, 0);
		d.onPageMessage(*ed::json::parse(R"({"op":"mute","id":1,"t":0,"on":true})"));
		for(int i = 0; i < 5 && !sent; ++i)
			tell(false, 0, 0);
		check(sent == 1 && muted() == 1, "a mute: sent, and the page shows it " + std::to_string(sent) + " " + std::to_string(muted()) + " " + said);
		d.onHostMute(0, true);	// the plug-in's own parameter, not the machine
		tell(true, 0, 0);
		check(muted() == 1, "PLAY before the machine has the mute: it stays shown");
		tell(true, 1, 1);
		check(muted() == 1, "the machine has it");
		tell(true, 2, 0);
		check(muted() == 0, "and what the machine changes after that is shown");

		// EXTRA EFFECTS off: the app modulators rest, and the setup keeps them
		int turned = 0;
		port.toPage = [&](const Value& _m) { turned += _m.find("type")->asString() == "mod"; g_published.push_back(_m); };
		Desk e(port);
		const auto play = [&]
		{
			turned = 0;
			for(int i = 0; i < 16; ++i)
			{
				now += 120;
				t.playing = true;
				t.step = i;
				e.onTelemetry(t);
				e.tick();
			}
			return turned;
		};
		e.onPageMessage(*ed::json::parse(R"({"op":"ready"})"));
		e.setProbe(Desk::Probe::Running);
		t.mutes = 0;
		e.onPageMessage(*ed::json::parse(R"({"op":"modSet","id":2,"doc":{"schema":"md-desk/modulators","version":1,"sources":[{"id":"l1","kind":"lfo"}],"links":[{"source":"l1","track":1,"param":9}]}})"));
		const int with = play();
		e.setExtras(false);
		const int without = play();
		e.setExtras(true);
		check(with > 0 && !without && play() > 0, "extra effects off: the app LFO rests until they are on again, " + std::to_string(with) + " " + std::to_string(without));
	}

	void testTransport()
	{
		const auto row = [](const uint8_t _pattern, const uint8_t _repeats, const uint8_t _start, const uint8_t _end, const uint8_t _target = 0)
		{
			ed::MdSongRow r;
			r.pattern = _pattern;
			r.repeats = _repeats;
			r.start = _start;
			r.end = _end;
			r.target = _target;
			return r;
		};
		ed::MdSong song;
		song.rows = {row(1, 0, 0, 8), row(2, 1, 0, 4), row(3, 0, 2, 10), row(ed::MdSongRow::g_loopRow, 1, 0, 16, 1), row(4, 0, 0, 16),
			row(ed::MdSongRow::g_endRow, 0, 0, 16)};
		check(songPositionOf(song, 0).sixteenths == 0 && songPositionOf(song, 0).refused.empty(), "song position: row 1 is 0");
		check(songPositionOf(song, 1).sixteenths == 8, "row 2: the 8 steps of row 1");
		check(songPositionOf(song, 2).sixteenths == 16, "row 3: 8, then row 2's 4 steps played twice");
		check(!songPositionOf(song, 3).refused.empty(), "a LOOP row is no place to start");
		check(songPositionOf(song, 4).refused.find("LOOP") != std::string::npos, "a row after a LOOP: refused, the LOOP named");
		check(!songPositionOf(song, 5).refused.empty() && !songPositionOf(song, 40).refused.empty(), "END and past the song: refused");

		std::vector<std::vector<uint8_t>> wire, midi;
		std::vector<std::string> keys;
		std::vector<Value> page;
		double now = 0;
		Desk::Port port;
		port.device.sendSysex = [&](const std::vector<uint8_t>& _b) { wire.push_back(_b); };
		port.device.pressKey = [&](const std::string& _k) { keys.push_back(_k); return true; };
		port.device.sendMidi = [&](const std::vector<uint8_t>& _b) { midi.push_back(_b); };
		port.device.sendMute = [](uint8_t, bool) {};
		port.toPage = [&](const Value& _m) { page.push_back(_m); g_published.push_back(_m); };
		port.device.nowMs = [&] { return now; };
		const auto last = [&](const char* _type) -> const Value*
		{
			for(auto it = page.rbegin(); it != page.rend(); ++it)
				if(it->find("type")->asString() == _type)
					return &*it;
			return nullptr;
		};
		const auto ok = [&] { const auto* r = last("result"); return r && r->find("ok")->asBool(); };
		const auto error = [&] { const auto* r = last("result"); const auto* e = r ? r->find("errors") : nullptr;
			return e && e->isArray() && !e->asArray().empty() ? e->asArray()[0].asString() : std::string(); };
		const auto can = [&](const char* _name)
		{
			const auto* m = last("machine");
			return m && m->find("doc")->find("capabilities")->find("can")->find(_name)->asBool();
		};
		ed::MdGlobal global;
		const auto serve = [&](Desk& _desk)
		{
			for(int round = 0; round < 4000; ++round)
			{
				auto sent = std::move(wire);
				wire.clear();
				for(const auto& m : sent)
				{
					if(m.size() != 9)
						continue;
					const auto s = m[7];
					if(m == ed::mdKitRequest(s)) { ed::MdKit k; k.position = s; _desk.onDeviceSysex(ed::encodeMdKit(k)); }
					else if(m == ed::mdPatternRequest(s)) { ed::MdPattern p; p.position = s; _desk.onDeviceSysex(ed::encodeMdPattern(p)); }
					else if(m == ed::mdSongRequest(s)) { auto g = song; g.position = s; _desk.onDeviceSysex(ed::encodeMdSong(g)); }
					else if(m == ed::mdGlobalRequest(s)) { auto g = global; g.position = s; _desk.onDeviceSysex(ed::encodeMdGlobal(g)); }
				}
				now += 20;
				_desk.tick();
				if(!_desk.isBusy() && _desk.documents().songs.size() == 32 && _desk.documents().global && wire.empty())
					break;
			}
		};
		const auto status = [&](Desk& _desk, const uint8_t _param, const uint8_t _value)
		{
			_desk.onDeviceSysex({0xf0, 0x00, 0x20, 0x3c, 0x02, 0x00, 0x72, _param, _value, 0xf7});
		};

		// The emulator: the panel's PLAY pauses and goes on; panic is STOP twice; play from a row is MIDI.
		{
			Desk desk(port);
			Telemetry t;
			t.valid = true;
			t.bootAnimation = 0;
			t.playing = true;
			t.step = 5;
			desk.onTelemetry(t);
			desk.onPageMessage(cmd(R"({"op":"ready"})"));
			status(desk, 0x04, 0);
			status(desk, 0x02, 0);
			status(desk, 0x08, 0);
			status(desk, 0x01, 0);
			status(desk, 0x10, 0);
			desk.tick();
			serve(desk);
			check(desk.isInputReady() && desk.documents().songs.count(0) && desk.documents().global, "the emulator: ready, the song and global known");
			check(can("panic") && can("playFrom"), "the emulator can panic and play from a row");
			keys.clear();
			midi.clear();
			desk.onPageMessage(cmd(R"({"op":"pause","id":1})"));
			check(ok() && keys.empty() && midi == std::vector<std::vector<uint8_t>>{{0xfc}}, "pause while playing: MIDI Stop (the panel's PLAY is no pause)");
			t.playing = false;
			desk.onTelemetry(t);
			desk.onPageMessage(cmd(R"({"op":"pause","id":2})"));
			check(!ok() && error().find("Nothing plays") != std::string::npos, "pause while stopped: refused");
			desk.onPageMessage(cmd(R"({"op":"resume","id":3})"));
			check(ok() && midi.size() == 2 && midi.back() == std::vector<uint8_t>{0xfb}, "resume: MIDI Continue");
			keys.clear();
			desk.onPageMessage(cmd(R"({"op":"panic","id":4})"));
			check(ok() && keys == std::vector<std::string>{"stop", "stop"}, "panic: STOP twice (P5)");
			// MD-043: the UNDO KIT through the panel: KIT, ENTER, UP to the list's first entry from the current kit (3), ENTER
			status(desk, 0x02, 2);
			desk.tick();
			keys.clear();
			desk.onPageMessage(cmd(R"({"op":"loadUndoKit","id":40,"force":true})"));
			check(ok() && keys == std::vector<std::string>{"kit", "enter", "up", "up", "up", "enter"}, "UNDO KIT: KIT, ENTER, UP three times from K03, ENTER");
			status(desk, 0x02, 0);
			desk.tick();

			// play from row 3 while playing in PATTERN mode: MIDI Stop, then SONG mode, then the position and Continue
			t.playing = true;
			desk.onTelemetry(t);
			desk.tick();
			midi.clear();
			wire.clear();
			desk.onPageMessage(cmd(R"({"op":"playFrom","i":2,"id":5})"));
			check(ok() && midi == std::vector<std::vector<uint8_t>>{{0xfc}}, "play from row 3 while playing: MIDI Stop first");
			now += 20;
			desk.tick();
			check(midi.size() == 1, "nothing more while it still plays");
			t.playing = false;
			desk.onTelemetry(t);
			now += 20;
			desk.tick();
			check(std::any_of(wire.begin(), wire.end(), [](const std::vector<uint8_t>& _b) { return _b == ed::mdSetStatus(ed::MdStatus::SequencerMode, 1); }),
				"stopped: SONG mode (SET STATUS)");
			check(midi.size() == 1, "the position waits for the machine to say SONG");
			status(desk, 0x01, 0);
			now += 20;
			desk.tick();
			check(midi.size() == 1, "another status reply is no sign: it still waits");
			status(desk, 0x10, 1);
			now += 20;
			desk.tick();
			check(midi.size() == 3 && midi[1] == std::vector<uint8_t>{0xf2, 16, 0} && midi[2] == std::vector<uint8_t>{0xfb},
				"then the song position of row 3 (16 steps) and Continue");
			desk.onPageMessage(cmd(R"({"op":"playFrom","i":4,"id":6})"));
			check(!ok() && error().find("LOOP") != std::string::npos, "a row after a LOOP is refused with the reason");

			// the nudge: 10 % faster while held, then back; nothing stored
			wire.clear();
			const auto tempo = desk.documents().global->tempo;
			desk.onPageMessage(cmd(R"({"op":"nudge","pct":10,"id":7})"));
			now += 50;
			desk.tick();
			const auto faster = ed::mdSetTempo(static_cast<uint16_t>(std::lround(tempo * 1.1)));
			check(ok() && std::any_of(wire.begin(), wire.end(), [&](const std::vector<uint8_t>& _b) { return _b == faster; }), "nudge +10 %: the tempo 10 % up");
			desk.onPageMessage(cmd(R"({"op":"nudge","pct":10,"id":8})"));
			desk.onPageMessage(cmd(R"({"op":"nudge","pct":0,"id":9})"));
			now += 50;
			desk.tick();
			check(ok() && std::any_of(wire.begin(), wire.end(), [&](const std::vector<uint8_t>& _b) { return _b == ed::mdSetTempo(tempo); })
				&& desk.documents().global->tempo == tempo, "let go: back to the stored tempo, the global document unchanged");

			// B-200: the tempo changed while a read of the global asked before it (the nudge's at the release) is still on
			// its way: that reply holds the old tempo and is not the read-back; the global keeps the tempo sent until its own
			serve(desk);
			desk.onPageMessage(cmd(R"({"op":"tempo","bpm":137,"id":11})"));
			const auto sentTempo = desk.documents().global->tempo;
			check(sentTempo != tempo, "a new tempo");
			now += 200;
			desk.tick();
			{
				auto older = *desk.documents().global;
				older.tempo = tempo;
				desk.onDeviceSysex(ed::encodeMdGlobal(older));
			}
			check(desk.documents().global->tempo == sentTempo, "an older reply with the old tempo: the global keeps the tempo sent");
			const auto global0 = global;
			global = *desk.documents().global;
			serve(desk);
			check(desk.documents().global->tempo == sentTempo && !desk.isBusy(), "its own read-back confirms it");
			global = global0;
		}

		// A wire: Stop and Continue; no panic (no MIDI message silences the MD); CTRL IN off refuses.
		{
			Desk desk(port);
			desk.setEngine(Desk::defaultAdapter(wireProfile(), port.device));
			desk.onTelemetry(Telemetry{});
			desk.onPageMessage(cmd(R"({"op":"ready"})"));
			status(desk, 0x04, 0);
			status(desk, 0x08, 0);
			status(desk, 0x01, 0);
			desk.tick();
			serve(desk);
			check(desk.isInputReady() && !can("panic") && can("playFrom"), "HW: no panic, play from a row");
			midi.clear();
			keys.clear();
			desk.onPageMessage(cmd(R"({"op":"pause","id":10})"));
			desk.onPageMessage(cmd(R"({"op":"resume","id":11})"));
			check(ok() && keys.empty() && midi == std::vector<std::vector<uint8_t>>{{0xfc}, {0xfb}}, "HW: pause is MIDI Stop, resume MIDI Continue");
			desk.onPageMessage(cmd(R"({"op":"panic","id":12})"));
			check(!ok() && error().find("STOP twice") != std::string::npos, "HW: panic refused with the reason");
			global.syncFlags = ed::mdGlobalBits::g_ctrlInOff;
			desk.onDeviceSysex(ed::encodeMdGlobal(global));
			desk.tick();
			desk.onPageMessage(cmd(R"({"op":"pause","id":13})"));
			check(!ok() && error().find("CTRL IN") != std::string::npos, "HW, CTRL IN off: pause refused, CTRL IN named");
			global = {};
		}
	}

	void testHardwareLink()
	{
		std::vector<Value> page;
		double now = 0;
		Desk::Port port;
		port.device.sendSysex = [](const std::vector<uint8_t>&) {};
		port.toPage = [&](const Value& _m) { page.push_back(_m); g_published.push_back(_m); };
		port.device.nowMs = [&] { return now; };
		Desk desk(port);
		desk.setEngine(Desk::defaultAdapter(wireProfile(), port.device));
		desk.onTelemetry(Telemetry{});
		const auto link = [&]
		{
			for(auto it = page.rbegin(); it != page.rend(); ++it)
				if(it->find("type")->asString() == "machine")
					return it->find("doc")->find("lifecycle")->asString();
			return std::string();
		};
		desk.onPageMessage(cmd(R"({"op":"ready"})"));
		check(link() == "hwConnecting", "HW: connect until the machine answers");
		now += 6000;
		desk.tick();
		check(link() == "hwLost", "HW: nothing answers for 5 s: HW NO MIDI");
		desk.onDeviceSysex({0xf0, 0x00, 0x20, 0x3c, 0x02, 0x00, 0x72, 0x04, 0x00, 0xf7});
		desk.tick();
		check(link() == "ready" && desk.isInputReady(), "HW: the first status reply: HW MIDI, input taken");
		now += 4000;
		desk.tick();
		check(link() == "hwLost", "HW: no reply for 3.5 s: lost");
	}

	// P5: GLOBAL settings by name.
	void testGlobalSet()
	{
		Documents docs;
		docs.global = ed::MdGlobal{};
		docs.global->keymap.fill(ed::MdGlobal::g_unmapped);
		docs.global->keymap[36] = 0;
		Clipboard clip;
		const auto run = [&](const std::string& _c)
		{
			auto r = apply(docs, cmd(_c), clip);
			if(!r.changes.empty())
				docs.global = std::get<ed::MdGlobal>(r.changes[0].after);
			return r;
		};
		run(R"({"op":"globalSet","field":"tempoIn","on":true})");
		run(R"({"op":"globalSet","field":"ctrlIn","on":false})");
		run(R"({"op":"globalSet","field":"tempoOut","on":true})");
		check(docs.global->syncFlags == 0x31, "sync: TEMPO IN ext 0x01, CTRL IN off 0x10, TEMPO OUT 0x20");
		run(R"({"op":"globalSet","field":"programChangeOut","on":true})");
		run(R"({"op":"globalSet","field":"programChangeChannel","v":8})");
		check(docs.global->programChange == 0x22, "program change: OUT 0x02, channel 8 in bits 2-6");
		check(!run(R"({"op":"globalSet","field":"baseChannel","v":13})").errors.empty(), "base channel 13 (14-17) refused");
		run(R"({"op":"globalSet","field":"keymap","note":40,"target":0})");
		check(docs.global->keymap[40] == 0 && docs.global->keymap[36] == ed::MdGlobal::g_unmapped, "a track mapped to another key frees its old key");
		// 0.3.5: the MAP EDITOR's whole range (patterns A01-H16, START, STOP), as the firmware takes it
		run(R"({"op":"globalSet","field":"keymap","note":90,"target":47})");
		run(R"({"op":"globalSet","field":"keymap","note":91,"target":145})");
		check(docs.global->keymap[90] == 47 && docs.global->keymap[91] == ed::MdGlobal::g_keymapStop, "a note maps to B16 and to STOP");
		check(!run(R"({"op":"globalSet","field":"keymap","note":92,"target":146})").errors.empty(), "a target past STOP is refused");
		auto backup = *docs.global;
		backup.keymap[93] = 200;	// a byte the firmware keeps as sent
		std::vector<std::string> jsonErrors;
		const auto back = ed::globalFromJson(ed::globalToJson(backup), jsonErrors);
		check(ed::validate(backup).empty() && back && back->keymap[93] == 200 && jsonErrors.empty(), "a global holding any target byte is valid and reads back");
		const auto j = ed::globalToJson(*docs.global);
		check(j.find("control")->find("tempoIn")->asString() == "external" && !j.find("control")->find("ctrlIn")->asBool()
			&& j.find("control")->find("programChangeChannel")->asNumber() == 8, "the contract's derived control view");
	}

	void testSampleName()
	{
		const auto m = ed::mdSetSampleName(5, "KIK");
		check(m == std::vector<uint8_t>{0xf0, 0x00, 0x20, 0x3c, 0x02, 0x00, 0x73, 5, 'K', 'I', 'K', ' ', 0xf7},
			"0x73: slot, 4 characters space padded");
		check(ed::mdSetSampleName(48, "A").empty() && ed::mdSetSampleName(0, "").empty()
			&& ed::mdSetSampleName(0, "TOOLONG").empty() && ed::mdSetSampleName(0, "\x01").empty(), "bad names refused");
	}

	// ---- P9: UW samples (pure parts, and the SDS transfer against a scripted machine) ----

	ed::AudioClip toneClip(const uint32_t _rate, const size_t _frames, const size_t _channels)
	{
		ed::AudioClip c;
		c.rate = _rate;
		c.channels.assign(_channels, std::vector<float>(_frames));
		for(size_t i = 0; i < _frames; ++i)
			for(size_t ch = 0; ch < _channels; ++ch)
				c.channels[ch][i] = static_cast<float>(0.5 * std::sin(i * 0.05) * (1.0 - double(i) / _frames));
		return c;
	}

	void testSampleFiles()
	{
		std::string error;
		const auto wav = ed::encodeWav16(toneClip(48000, 4800, 2));
		const auto clip = ed::decodeAudioFile(wav, error);
		check(clip && clip->rate == 48000 && clip->channels.size() == 2 && clip->frames() == 4800, "WAV 16-bit stereo decodes");
		check(clip && std::fabs(clip->channels[1][100] - 0.5f * float(std::sin(5.0)) * (1.0f - 100.0f / 4800)) < 1e-3f, "and its values");
		const auto up = clip ? ed::prepareMdSample(*clip, "/x/kick 01.wav", 1000000, error) : std::nullopt;
		check(up && up->rate == 44100 && up->name == "KICK" && up->samples.size() == 4410 && up->notes.size() == 2,
			"prepared: mono, 48 kHz to 44.1 kHz, the name from the file");
		const auto cut = clip ? ed::prepareMdSample(*clip, "snare.wav", 1000, error) : std::nullopt;
		check(cut && cut->samples.size() == 1000 && cut->notes.back().find("Cut to") == 0, "cut to the memory left, said so");
		check(!ed::prepareMdSample(*clip, "a.wav", 0, error) && error.find("full") != std::string::npos, "no memory left: refused");
		check(ed::mdSampleNameFrom("-x.aif") == "X" && ed::mdSampleNameFrom("??.wav") == "SMPL" && ed::mdSampleNameFrom("bd-1 long") == "BD-1",
			"names: 1-4 of A-Z 0-9 -");

		// AIFF 16-bit big-endian mono at 22050 Hz.
		std::vector<uint8_t> aiff;
		const auto be32 = [&](const uint32_t _v) { for(int i = 3; i >= 0; --i) aiff.push_back(uint8_t(_v >> (8 * i))); };
		const auto be16 = [&](const uint32_t _v) { aiff.push_back(uint8_t(_v >> 8)); aiff.push_back(uint8_t(_v)); };
		const auto text = [&](const char* _t) { aiff.insert(aiff.end(), _t, _t + 4); };
		const int16_t values[] = {0, 16384, -16384, 32767};
		text("FORM"); be32(4 + 26 + 16 + 8); text("AIFF");
		text("COMM"); be32(18); be16(1); be32(4); be16(16);
		// 22050 as an 80-bit extended: exponent 16383 + 14, mantissa 22050 << 49
		be16(16383 + 14); be32(uint32_t((uint64_t(22050) << 49) >> 32)); be32(0);
		text("SSND"); be32(8 + 8); be32(0); be32(0);
		for(const auto v : values)
			be16(uint16_t(v));
		const auto a = ed::decodeAudioFile(aiff, error);
		check(a && a->rate == 22050 && a->frames() == 4 && std::fabs(a->channels[0][1] - 0.5f) < 1e-6f && a->channels[0][2] == -0.5f,
			"AIFF 16-bit decodes (rate from the 80-bit float)");
		check(!ed::decodeAudioFile({1, 2, 3}, error) && error.find("not a WAV") != std::string::npos, "not audio: refused with the reason");

		// SDS: the header, the name, 40 samples a packet, unsigned left-justified, XOR checksum.
		const std::vector<int16_t> samples{-32768, 0, 32767, 1234, -1};
		const auto d = ed::mdSdsDump(7, samples, 44100, "KICK");
		check(d && d->header.size() == 21 && d->header[4] == 7 && d->header[6] == 16 && d->header[19] == 0x7f, "SDS header: slot, 16 bits, no loop");
		const auto period = d ? uint32_t(d->header[7] | (d->header[8] << 7) | (d->header[9] << 14)) : 0;
		check(period == 22676 && d->name == ed::mdSetSampleName(7, "KICK") && d->packets.size() == 1 && d->packets[0].size() == 127, "period, name, one packet");
		const auto word = [&](const size_t _i)
		{
			const auto* b = &d->packets[0][5 + 3 * _i];
			return int(((b[0] << 14) | (b[1] << 7) | b[2]) >> 5) - 0x8000;
		};
		check(word(0) == -32768 && word(1) == 0 && word(2) == 32767 && word(3) == 1234 && word(4) == -1, "SDS packet words");
		uint8_t sum = 0;
		for(size_t i = 1; i < 125; ++i)
			sum ^= d->packets[0][i];
		check(sum == d->packets[0][125], "SDS packet checksum");
		check(!ed::mdSdsDump(48, samples, 44100, "A"), "no SDS into slot 49 (RAM)");
	}

	// A synthetic UW memory: two ROM records (one over two sectors), names, the DSP table and expander.
	void testSampleMemory()
	{
		std::vector<uint8_t> flash(ed::g_mdSampleFlashEnd, 0xff);
		std::vector<uint8_t> patch(0x100000, 0);
		std::map<uint32_t, uint32_t> dsp;
		const auto putRecord = [&](const uint32_t _at, const uint8_t _slot, const uint32_t _len, const uint32_t _periodNs, const std::function<int16_t(uint32_t)>& _v)
		{
			uint8_t* h = &flash[_at];
			const auto w32 = [](uint8_t* _p, const uint32_t _x) { _p[0] = uint8_t(_x >> 8); _p[1] = uint8_t(_x); _p[2] = uint8_t(_x >> 24); _p[3] = uint8_t(_x >> 16); };
			h[0] = 0x18; h[1] = _slot; h[2] = 0; h[3] = 16;
			w32(h + 4, _periodNs); w32(h + 8, _len); w32(h + 12, 0); w32(h + 16, _len - 1); h[20] = 0; h[21] = 0x7f;
			uint32_t pos = _at + 24, sector = _at;
			for(uint32_t i = 0; i < _len; ++i)
			{
				if(pos + 2 > sector + ed::g_mdSampleSectorSize)
				{
					sector += ed::g_mdSampleSectorSize;
					flash[sector] = 0x1a; flash[sector + 1] = _slot; flash[sector + 2] = 0xff; flash[sector + 3] = 0xff;
					pos = sector + 4;
				}
				const auto v = static_cast<uint16_t>(_v(i));
				flash[pos++] = uint8_t(v >> 8);
				flash[pos++] = uint8_t(v);
			}
		};
		putRecord(0x300000, 2, 1000, 22676, [](uint32_t _i) { return int16_t(_i < 500 ? 16384 : -32768); });
		putRecord(0x400000, 9, 40000, 31250, [](uint32_t _i) { return int16_t(_i >= 39000 ? 32767 : 0); });
		const char* name = "KIK ";
		uint32_t sum = 0;
		for(int i = 0; i < 4; ++i) { patch[ed::g_mdSampleNamesAddress + 10 + i] = uint8_t(name[i]); sum += uint8_t(name[i]); }
		patch[ed::g_mdSampleNamesAddress + 14] = uint8_t(sum);
		for(uint32_t i = 0; i < 4096; ++i)
			dsp[ed::g_mdDspExpander + i] = uint32_t((int32_t(i) - 0x800) * 4096) & 0xffffff;
		const auto entry = [&](const uint32_t _r, const uint32_t _start, const uint32_t _len)
		{
			const auto at = ed::g_mdDspSampleTable + 4 * (ed::g_mdDspRamEntry + _r);
			dsp[at] = _start; dsp[at + 1] = _len; dsp[at + 2] = 0xffffff; dsp[at + 3] = 0x40000;
		};
		for(uint32_t r = 0; r < 4; ++r)
			entry(r, 0x1a0000 + r * 0x10000, r == 1 ? 6 : 0);
		dsp[0x1b0000] = 0x800fff; dsp[0x1b0001] = 0x000800; dsp[0x1b0002] = 0x800800;
		ed::MdSampleMemory m;
		m.flash = [&](const uint32_t _o, const size_t _n, uint8_t* _out) { if(_o + _n > flash.size()) return false; std::copy_n(&flash[_o], _n, _out); return true; };
		m.patch = [&](const uint32_t _o) { return patch[_o]; };
		m.dspX = [&](const uint32_t _a) { const auto it = dsp.find(_a); return it == dsp.end() ? 0u : it->second; };
		const auto bank = ed::readMdSampleBank(m, 4);
		const auto& a = bank.rom[2];
		check(!a.empty && a.length == 1000 && a.rate == 44100 && a.name == "KIK" && !a.loop, "ROM slot 3: length, rate, name (patch RAM, checked by its sum)");
		check(a.peaks == std::vector<int8_t>{64, 64, 64, 64, -127, -127, -127, -127}, "ROM peaks: min, max per bin");
		const auto& b = bank.rom[9];
		check(!b.empty && b.length == 40000 && b.rate == 32000 && b.name.empty() && b.peaks.back() == 127 && b.peaks[5] == 0,
			"ROM slot 10 over two sectors (the next sector's 4-byte head skipped)");
		check(bank.rom[0].empty && bank.rom[0].peaks.empty(), "an empty ROM slot");
		check(bank.ramReadable && bank.ram[0].empty && !bank.ram[1].empty && bank.ram[1].length == 6 && bank.ram[1].rate == 44100,
			"RAM 2 from the DSP table");
		check(bank.ram[1].peaks == std::vector<int8_t>{0, 0, -127, 0, -127, 0, 0, 0} || bank.ram[1].peaks.size() == 8, "RAM peaks through the expander");
		check(bank.used() == 41000, "memory in use: the ROM slots' samples");
		const auto sig = ed::mdSampleSignature(m);
		flash[0x300000 + 24] ^= 1;
		check(ed::mdSampleSignature(m) == sig, "the signature follows heads, names and RAM entries, not every sample");
		patch[ed::g_mdSampleNamesAddress + 10] = 'X';
		check(ed::mdSampleSignature(m) != sig, "a new name changes it");
		{
			// B-204: a RAM take changes the signature, not its flash part (the RAM copy does not wait for the flash to be quiet)
			const auto all0 = ed::mdSampleSignature(m), flash0 = ed::mdSampleFlashSignature(m);
			dsp[ed::g_mdDspSampleTable + 4 * ed::g_mdDspRamEntry + 1] += 2;
			check(ed::mdSampleSignature(m) != all0 && ed::mdSampleFlashSignature(m) == flash0, "a RAM entry: the signature changes, its flash part does not");
			dsp[ed::g_mdDspSampleTable + 4 * ed::g_mdDspRamEntry + 1] -= 2;
			patch[ed::g_mdSampleNamesAddress + 11] = 'Y';
			check(ed::mdSampleFlashSignature(m) != flash0, "a name: the flash part changes");
		}
		dsp[ed::g_mdDspExpander + 5] = 0;
		check(!ed::indexMdSamples(m).ramReadable, "an expander that is not the firmware's: RAM not read");
		const auto j = ed::mdSampleBankToJson(bank);
		check(j.find("schema")->asString() == "md-desk/samples" && j.find("rom")->asArray().size() == 48 && j.find("ram")->asArray().size() == 4,
			"md-desk/samples: 48 ROM and 4 RAM slots");
	}

	void testSampleLoad()
	{
		std::vector<std::vector<uint8_t>> wire;
		std::vector<Value> page;
		double now = 0;
		Desk::Port port;
		port.device.sendSysex = [&](const std::vector<uint8_t>& _b) { wire.push_back(_b); };
		port.toPage = [&](const Value& _m) { page.push_back(_m); g_published.push_back(_m); };
		port.device.nowMs = [&] { return now; };
		Desk desk(port);
		desk.setEngine(Desk::defaultAdapter(wireProfile(), port.device));
		desk.onTelemetry(Telemetry{});
		desk.onPageMessage(cmd(R"({"op":"ready"})"));
		desk.onDeviceSysex({0xf0, 0x00, 0x20, 0x3c, 0x02, 0x00, 0x72, 0x04, 0x00, 0xf7});
		desk.tick();
		const auto last = [&]() -> const Value*
		{
			for(auto it = page.rbegin(); it != page.rend(); ++it)
				if(it->find("type")->asString() == "sampleLoad")
					return &*it;
			return nullptr;
		};
		const auto state = [&] { const auto* l = last(); return l ? l->find("state")->asString() : std::string(); };
		const auto ack = [&](const uint8_t _n) { desk.onDeviceSysex({0xf0, 0x7e, 0x00, 0x7f, _n, 0xf7}); };
		const auto wav = ed::encodeWav16(toneClip(44100, 200, 1));	// 5 packets
		check(desk.loadSample(48, "a.wav", wav).find("RAM") != std::string::npos && state() == "failed", "a RAM slot: refused, measured reason");
		check(!desk.loadSample(4, "a.txt", {1, 2, 3}).empty() && state() == "failed", "not audio: refused, the page told");
		wire.clear();
		check(desk.loadSample(4, "tom.wav", wav).empty() && state() == "sending", "a WAV into ROM-05: sending");
		check(wire.size() == 1 && wire[0].size() == 21 && wire[0][3] == 0x01 && wire[0][4] == 4, "the header first, alone");
		now += 500;
		desk.tick();
		check(wire.size() == 1, "nothing else on the wire while it waits for the ACK (no status poll)");
		ack(0);
		check(wire.size() == 3 && wire[1] == ed::mdSetSampleName(4, "TOM") && wire[2].size() == 127 && wire[2][4] == 0, "ACK: the name, then packet 0");
		desk.onDeviceSysex({0xf0, 0x7e, 0x00, 0x7e, 0x00, 0xf7});
		check(wire.size() == 4 && wire[3] == wire[2], "NAK: packet 0 again");
		ack(0);
		check(wire.size() == 5 && wire[4][4] == 1, "ACK: packet 1");
		desk.onDeviceSysex({0xf0, 0x7e, 0x00, 0x7c, 0x01, 0xf7});
		now += 5000;
		desk.tick();
		check(wire.size() == 5 && state() == "sending", "WAIT holds it past the 2 s reply time");
		ack(1);
		ack(2);
		ack(3);
		check(wire.size() == 8 && state() == "sending", "packets 2-4");
		desk.onPageMessage(cmd(R"({"op":"kitLoad","k":0,"force":true})"));
		check(wire.size() == 8, "a command meanwhile: its SysEx waits");
		ack(4);
		desk.onTelemetry(Telemetry{});
		const auto* done = last();
		check(state() == "done" && done->find("sent")->asNumber() == 5 && done->find("text")->asString().find("ROM-05") != std::string::npos,
			"the last ACK: done, the page told");
		desk.tick();
		check(wire.size() > 8, "then the wire is the editor's again");

		// No answer to the header: open loop (SDS), a packet every 60 ms.
		wire.clear();
		check(desk.loadSample(5, "x.wav", wav).empty(), "another");
		now += 2100;
		desk.tick();
		check(wire.size() == 3, "2 s without an answer: the name and packet 0 without a handshake");
		now += 400;
		desk.tick();
		desk.onTelemetry(Telemetry{});
		check(state() == "done" && !last()->find("handshake")->asBool()
			&& std::count_if(wire.begin(), wire.end(), [](const std::vector<uint8_t>& _m) { return _m.size() == 127; }) == 5, "open loop: done");

		// Cancel.
		check(desk.loadSample(6, "y.wav", wav).empty(), "a third");
		ack(0);
		wire.clear();
		desk.onPageMessage(cmd(R"({"op":"sampleCancel","id":9})"));
		desk.onTelemetry(Telemetry{});
		check(!wire.empty() && wire[0] == std::vector<uint8_t>{0xf0, 0x7e, 0x00, 0x7d, 0x00, 0xf7} && state() == "cancelled", "sampleCancel: CANCEL, cancelled");

		// The bank (from an emulated machine's memory) is a message of its own.
		ed::MdSampleBank bank;
		for(uint8_t s = 0; s < 48; ++s) { ed::MdSampleSlot x; x.slot = s; bank.rom.push_back(x); }
		for(uint8_t s = 0; s < 4; ++s) { ed::MdSampleSlot x; x.ram = true; x.slot = s; bank.ram.push_back(x); }
		bank.rom[3].empty = false; bank.rom[3].length = 10; bank.rom[3].rate = 44100; bank.rom[3].peaks = {-5, 5}; bank.rom[3].name = "SNR";
		page.clear();
		desk.onSampleBank(bank);
		desk.onSampleBank(bank);
		size_t samples = 0;
		for(const auto& m : page)
			samples += m.find("type")->asString() == "samples";
		check(samples == 1, "samples: published once, when it changed");
		const auto caps = desk.machine().capabilities().toJson();
		check(!caps.find("can")->find("sampleAudio")->asBool() && caps.find("can")->find("sampleLoad")->asBool(),
			"HW: samples can be sent, not read (capabilities)");
	}

	// P9: the audition mixer (pure): lock-free hand-off, resampling, one at a time, a fade on a switch.
	void testAuditionMixer()
	{
		const auto clip = [](const std::vector<int16_t>& _pcm, const uint32_t _rate)
		{
			return ed::AuditionClip{std::make_shared<const std::vector<int16_t>>(_pcm), _rate};
		};
		const auto near = [](const float _a, const float _b) { return std::fabs(_a - _b) < 1e-4f; };
		ed::AuditionMixer mix;
		std::vector<float> l(256, 0.0f), r(256, 0.0f);
		mix.mix(l.data(), r.data(), 64, 44100);
		check(std::all_of(l.begin(), l.end(), [](const float _v) { return _v == 0.0f; }) && mix.status().id == 0, "audition: nothing asked, nothing heard");

		// At its own rate: 100 samples at 22050 Hz are 200 frames at 44100, linearly between them.
		std::vector<int16_t> ramp(100);
		for(int i = 0; i < 100; ++i)
			ramp[size_t(i)] = int16_t(i * 256);
		const auto id = mix.play(clip(ramp, 22050));
		check(id > 0 && mix.status().id == id && mix.status().playing && mix.status().position == 0, "audition: playing once asked, before the audio thread took it");
		l.assign(256, 0.25f); r.assign(256, 0.0f);
		mix.mix(l.data(), r.data(), 64, 44100);
		check(near(l[0], 0.25f) && near(l[1] - 0.25f, 128 / 32768.0f) && near(l[2] - 0.25f, 256 / 32768.0f) && near(r[3], 384 / 32768.0f),
			"audition: added to the output, resampled 22050 -> 44100 (linear)");
		check(mix.status().playing && mix.status().position == 32, "audition: position in the clip's samples");
		l.assign(256, 0.0f);
		mix.mix(l.data(), nullptr, 256, 44100);
		check(!mix.status().playing && mix.status().position == 100 && l[200] == 0.0f && l[135] != 0.0f, "audition: plays once, then the status says it ended");
		l.assign(64, 0.0f);
		mix.mix(l.data(), nullptr, 64, 44100);
		check(std::all_of(l.begin(), l.end(), [](const float _v) { return _v == 0.0f; }), "audition: silent after the end");

		// At the output's rate: the samples as they are.
		mix.play(clip({1000, -2000, 3000}, 44100));
		l.assign(4, 0.0f);
		mix.mix(l.data(), nullptr, 4, 44100);
		check(near(l[0], 1000 / 32768.0f) && near(l[1], -2000 / 32768.0f) && near(l[2], 3000 / 32768.0f) && l[3] == 0.0f, "audition: 44100 -> 44100 is the samples");

		// One at a time: another replaces it, the first fades out over g_fadeFrames.
		const std::vector<int16_t> loud(20000, 16384);
		mix.play(clip(loud, 44100));
		mix.mix(l.data(), nullptr, 4, 44100);
		const auto second = mix.play(clip(std::vector<int16_t>(20000, 0), 44100));
		std::vector<float> f(128, 0.0f);
		mix.mix(f.data(), nullptr, 128, 44100);
		check(f[0] > 0.4f && f[32] > 0.1f && f[32] < 0.4f && f[ed::AuditionMixer::g_fadeFrames] == 0.0f && mix.status().id == second && mix.status().playing,
			"audition: a new one replaces it, the old one fades out (no click)");
		const auto stopped = mix.stop();
		f.assign(128, 0.0f);
		mix.mix(f.data(), nullptr, 128, 44100);
		check(mix.status().id == stopped && !mix.status().playing, "audition: stop");
		mix.mix(f.data(), nullptr, 128, 44100);
		mix.play(clip(loud, 44100));
		check(mix.held() <= 2, "audition: requests the audio thread no longer reads are freed (by the control thread)");
		// Without an audio thread nothing the audio thread may read is freed.
		ed::AuditionMixer idle;
		for(int i = 0; i < 5; ++i)
			idle.play(clip(loud, 44100));
		check(idle.held() == 5, "audition: nothing freed the audio thread may still read");
	}

	// 0.9, the sample manager through the desk (doc/release/0.9/md-sample-manager.md): copy, paste, RAM to ROM, undo and
	// export over a bank the test gives (the emulated machine's memory would), the SDS on the wire as a machine would
	// answer it.
	void testSampleManager()
	{
		std::vector<std::vector<uint8_t>> wire;
		std::vector<Value> page;
		double now = 0;
		Desk::Port port;
		port.device.sendSysex = [&](const std::vector<uint8_t>& _b) { wire.push_back(_b); };
		port.toPage = [&](const Value& _m) { page.push_back(_m); g_published.push_back(_m); };
		port.device.nowMs = [&] { return now; };
		auto profile = wireProfile();
		profile.memory = true;	// the bank is the test's, as the emulated machine's memory would give it
		Desk desk(port);
		desk.setEngine(Desk::defaultAdapter(profile, port.device));
		desk.onTelemetry(Telemetry{});
		desk.onPageMessage(cmd(R"({"op":"ready"})"));
		desk.onDeviceSysex({0xf0, 0x00, 0x20, 0x3c, 0x02, 0x00, 0x72, 0x04, 0x00, 0xf7});
		desk.tick();
		const auto last = [&](const std::string& _type) -> const Value*
		{
			for(auto it = page.rbegin(); it != page.rend(); ++it)
				if(it->find("type")->asString() == _type)
					return &*it;
			return nullptr;
		};
		const auto ok = [&](const int _id)
		{
			for(auto it = page.rbegin(); it != page.rend(); ++it)
				if(it->find("type")->asString() == "result" && it->find("id") && it->find("id")->asNumber() == _id)
					return it->find("ok")->asBool();
			return false;
		};
		const auto loadState = [&] { const auto* l = last("sampleLoad"); return l ? l->find("state")->asString() : std::string(); };
		const auto undoOf = [&]() -> const Value* { const auto* h = last("sampleHistory"); return h ? h->find("undo") : nullptr; };
		const auto ack = [&](const uint8_t _n) { desk.onDeviceSysex({0xf0, 0x7e, 0x00, 0x7f, _n, 0xf7}); };
		// The machine takes a sample of _packets packets: the header's ACK, then each packet's.
		const auto finish = [&](const size_t _packets)
		{
			ack(0);
			for(size_t i = 0; i < _packets; ++i)
				ack(static_cast<uint8_t>(i & 0x7f));
			desk.onTelemetry(Telemetry{});
		};
		const auto words = [](const std::vector<uint8_t>& _header) { return _header[10] | (_header[11] << 7) | (_header[12] << 14); };

		desk.onPageMessage(cmd(R"({"op":"sampleCopy","bank":"rom","slot":3,"id":1})"));
		check(!ok(1), "copy before the samples are read: refused");

		const auto fill = [](ed::MdSampleBank& _bank, const bool _ram, const uint8_t _slot, const std::string& _name, const size_t _length, const uint32_t _rate)
		{
			auto& s = _ram ? _bank.ram[_slot] : _bank.rom[_slot];
			std::vector<int16_t> pcm(_length);
			for(size_t i = 0; i < _length; ++i)
				pcm[i] = static_cast<int16_t>((i * 7 + _slot) % 20000);
			s.empty = false;
			s.length = static_cast<uint32_t>(_length);
			s.rate = _rate;
			s.name = _name;
			s.pcm = std::make_shared<const std::vector<int16_t>>(std::move(pcm));
		};
		ed::MdSampleBank bank;
		for(uint8_t s = 0; s < 48; ++s) { ed::MdSampleSlot x; x.slot = s; bank.rom.push_back(x); }
		for(uint8_t s = 0; s < 4; ++s) { ed::MdSampleSlot x; x.ram = true; x.slot = s; bank.ram.push_back(x); }
		bank.ramReadable = true;
		fill(bank, false, 3, "SNR", 3000, 22050);
		fill(bank, false, 9, "KICK", 2000, 44100);
		fill(bank, true, 0, "", 1500, 44100);
		desk.onSampleBank(bank);

		desk.onPageMessage(cmd(R"({"op":"sampleCopy","bank":"rom","slot":4,"id":2})"));
		check(!ok(2), "copy of an empty slot: refused");
		desk.onPageMessage(cmd(R"({"op":"samplePaste","slot":9,"id":3})"));
		check(!ok(3), "paste with nothing copied: refused");
		desk.onPageMessage(cmd(R"({"op":"sampleUndo","id":4})"));
		check(!ok(4), "undo with nothing to undo: refused");
		desk.onPageMessage(cmd(R"({"op":"sampleCopy","bank":"rom","slot":3,"id":5})"));
		const auto* clip = last("sampleHistory") ? last("sampleHistory")->find("clip") : nullptr;
		check(ok(5) && clip && clip->isObject() && clip->find("name")->asString() == "SNR" && clip->find("length")->asNumber() == 3000
			&& clip->find("bank")->asString() == "rom" && undoOf() && undoOf()->isNull(), "copy ROM-04: the clipboard says SNR, 3000 samples; nothing to undo yet");

		// paste over a slot that holds a sample: SDS to that slot, a step to undo it
		wire.clear();
		desk.onPageMessage(cmd(R"({"op":"samplePaste","slot":9,"id":6})"));
		check(ok(6) && loadState() == "sending" && last("sampleLoad")->find("file")->asString() == "Paste", "paste into ROM-10: sending");
		check(!wire.empty() && wire[0][3] == 0x01 && wire[0][4] == 9 && words(wire[0]) == 3000, "the header names slot 9 and 3000 samples");
		finish(75);
		check(loadState() == "done", "the machine took it: done");
		check(undoOf() && undoOf()->isObject() && undoOf()->find("slot")->asNumber() == 9
			&& undoOf()->find("what")->asString() == "Paste into ROM-10" && undoOf()->find("depth")->asNumber() == 1, "the paste can be undone");

		// undo: what the slot held (KICK, 2000 samples) goes back; the step is gone once the machine has it
		wire.clear();
		desk.onPageMessage(cmd(R"({"op":"sampleUndo","id":7})"));
		check(ok(7) && !wire.empty() && wire[0][4] == 9 && words(wire[0]) == 2000, "undo: the header of the sample the paste replaced");
		check(undoOf() && undoOf()->isObject(), "the step stays while the sample is on its way");
		ack(0);
		check(wire.size() >= 3 && wire[1] == ed::mdSetSampleName(9, "KICK"), "undo: its name goes with it");
		for(size_t i = 0; i < 50; ++i)
			ack(static_cast<uint8_t>(i & 0x7f));
		desk.onTelemetry(Telemetry{});
		check(loadState() == "done" && undoOf() && undoOf()->isNull(), "undone: no step left, and no redo");

		// RAM to ROM into an empty slot: the take as it is, named RAM1; an empty slot cannot be undone
		wire.clear();
		desk.onPageMessage(cmd(R"({"op":"ramToRom","ram":0,"slot":20,"id":8})"));
		check(ok(8) && !wire.empty() && wire[0][4] == 20 && words(wire[0]) == 1500, "RAM to ROM: RAM 1's 1500 samples to slot 20");
		ack(0);
		check(wire.size() >= 2 && wire[1] == ed::mdSetSampleName(20, "RAM1"), "named RAM1");
		for(size_t i = 0; i < 38; ++i)
			ack(static_cast<uint8_t>(i & 0x7f));
		desk.onTelemetry(Telemetry{});
		check(loadState() == "done" && undoOf() && undoOf()->isNull(), "done; the slot was empty, so there is no step");
		desk.onPageMessage(cmd(R"({"op":"ramToRom","ram":1,"slot":20,"id":9})"));
		check(!ok(9), "RAM to ROM from an empty RAM slot: refused");

		// a step is kept only when the machine takes the sample: a cancelled paste leaves none
		desk.onPageMessage(cmd(R"({"op":"samplePaste","slot":9,"id":10})"));
		ack(0);
		wire.clear();
		desk.onPageMessage(cmd(R"({"op":"sampleCancel","id":11})"));
		desk.onTelemetry(Telemetry{});
		check(loadState() == "cancelled" && undoOf() && undoOf()->isNull(), "a cancelled paste: no step");

		// a sample that does not fit the memory left is refused, with the numbers
		{
			ed::MdSampleBank big = bank;
			fill(big, false, 30, "BIG", 1300000, 44100);
			desk.onSampleBank(big);
			desk.onPageMessage(cmd(R"({"op":"sampleCopy","bank":"rom","slot":30,"id":12})"));
			desk.onPageMessage(cmd(R"({"op":"samplePaste","slot":31,"id":13})"));
			bool doesNotFit = false;
			for(const auto& m : page)
				if(m.find("type")->asString() == "result" && m.find("id") && m.find("id")->asNumber() == 13 && !m.find("ok")->asBool())
					doesNotFit = m.find("errors")->asArray()[0].asString().find("does not fit") != std::string::npos;
			check(ok(12) && doesNotFit, "a sample the other slots leave no room for: refused as not fitting");
			desk.onSampleBank(bank);
		}

		// export: the samples as the bank holds them, a file a slot
		std::string why;
		auto files = desk.exportSamples("rom", 3, false, "wav", why);
		check(files.size() == 1 && files[0].name == "ROM-04 SNR.wav" && files[0].data.size() == 44 + 3000 * 2
			&& std::string(files[0].data.begin(), files[0].data.begin() + 4) == "RIFF", "export one: ROM-04 SNR.wav, 3000 samples");
		const auto decoded = [&]
		{
			std::string e;
			return ed::decodeAudioFile(files[0].data, e);
		}();
		check(decoded && decoded->rate == 22050 && decoded->frames() == 3000 && decoded->channels.size() == 1, "the file reads back as 3000 samples at 22050 Hz, mono");
		files = desk.exportSamples("rom", 0, true, "wav", why);
		check(files.size() == 2 && files[0].name == "ROM-04 SNR.wav" && files[1].name == "ROM-10 KICK.wav",
			"export all ROM: a file for each slot that holds a sample");
		files = desk.exportSamples("ram", 0, true, "wav", why);
		check(files.size() == 1 && files[0].name == "RAM-1.wav", "export all RAM: RAM-1.wav");
		files = desk.exportSamples("rom", 3, false, "syx", why);
		const auto sds = ed::mdSdsDump(3, *bank.rom[3].pcm, 22050, "SNR");
		check(files.size() == 1 && files[0].name == "ROM-04 SNR.syx" && sds && files[0].data == sds->bytes() && files[0].data[4] == 3,
			"export one as SysEx: the SDS dump the machine's SEND makes, slot 3 in its header");
		files = desk.exportSamples("ram", 0, true, "syx", why);
		check(files.empty() && !why.empty(), "a RAM take has no SysEx file: refused, and why");
		files = desk.exportSamples("rom", 5, false, "wav", why);
		check(files.empty() && !why.empty(), "export an empty slot: nothing, and why");

		// a real Machinedrum cannot send its samples: every new key is refused with that reason
		page.clear();
		Desk::Port hwPort;
		hwPort.device.sendSysex = [](const std::vector<uint8_t>&) {};
		hwPort.toPage = [&](const Value& _m) { page.push_back(_m); g_published.push_back(_m); };
		hwPort.device.nowMs = [] { return 0.0; };
		Desk hw(hwPort);
		hw.setEngine(Desk::defaultAdapter(wireProfile(), hwPort.device));
		hw.onPageMessage(cmd(R"({"op":"ready"})"));
		hw.onPageMessage(cmd(R"({"op":"sampleCopy","bank":"rom","slot":3,"id":1})"));
		hw.onPageMessage(cmd(R"({"op":"ramToRom","ram":0,"slot":3,"id":2})"));
		check(!ok(1) && !ok(2), "HW MIDI: copy and RAM to ROM refused (the machine cannot send its samples)");
		files = hw.exportSamples("rom", 3, false, "wav", why);
		check(files.empty() && why.find("real Machinedrum") != std::string::npos, "HW MIDI: export refused with the sampleAudio reason");
	}

	// 0.9, Erase (mdDeskErase.h): the key script and its stop on a wrong screen (the job alone), then the desk's refusals and its
	// stop with the menu left by EXIT. The success path needs the firmware's own screens: the journey md-sampler-erase and
	// mdSampleManagerProbeFirmwareTest prove it.
	void testSampleErase()
	{
		namespace er = mdDesk::erase;
		// A machine that shows what a script expects after each key (_wrongAt: a step that shows a menu column nobody expects). A repeat
		// step reaches its screen at the _upsToAll-th press (0: never); _remember changes what a step shows (a machine that kept its cursors).
		using Remember = std::function<void(size_t _step, er::Screen& _shown)>;
		const auto run = [](const std::vector<er::Step>& _script, const int _wrongAt, std::vector<std::string>& _keys, const int _upsToAll = 1,
			const Remember& _remember = {})
		{
			er::Job job(_script);
			er::Screen shown;
			shown.valid = true;
			uint64_t unique = 1000;
			int ups = 0;
			const er::Job::Press press = [&](const std::string& _key)
			{
				const size_t at = job.position();	// the step being pressed
				_keys.push_back(_key);
				if(job.why().empty() && at < _script.size())
				{
					const auto& step = _script[at];
					const auto& e = step.expect;
					shown.full = e.full ? e.full : ++unique;
					shown.header = e.header ? e.header : 7;
					shown.mode = e.mode ? e.mode : 9;
					shown.window = e.window ? e.window : 11;
					shown.lastLine = 13;
					if(step.repeat > 0 && ++ups == _upsToAll)
						shown.lastLine = step.until.lastLine;
					shown.prompt = e.prompt == er::Expect::Prompt::Asked ? 200 : 0;
					if(static_cast<int>(at) == _wrongAt)
						{ shown.mode = 12345; shown.full = 1; shown.window = 1; }
					if(_remember)
						_remember(at, shown);
				}
				return true;
			};
			double now = 0;
			er::Job::State state = er::Job::State::Running;
			for(int i = 0; i < 100000 && state == er::Job::State::Running; ++i, now += 20)
				state = job.step(now, shown, press);
			return std::make_pair(state, job.why());
		};

		// GLOBAL SLOT is a window over the main screen (CI run 41336239454): its keys look at the window, not the whole picture,
		// so the kit, pattern and knobs around it do not matter; a pixel inside the window does
		{
			const auto route = er::routeToList();
			check(route[4].key == "patternSong" && route[4].expect.window == er::g_globalSlot && !route[4].expect.full
				&& route[5].key == "release:function" && route[5].expect.window == er::g_globalSlot, "GLOBAL SLOT: the window is looked at, not the whole screen");
			std::vector<uint8_t> lcd(er::g_lcdBytes, 0);
			const auto a = er::screenOf(lcd);
			lcd[60 * 16 + 1] = 0xff;	// the main screen below the window (y 60)
			lcd[3 * 16 + 14] = 0x0f;	// and right of it (x 116..119)
			const auto b = er::screenOf(lcd);
			lcd[30 * 16 + 6] = 0x10;	// inside the window (x 51, y 30)
			const auto c = er::screenOf(lcd);
			check(a.full != b.full && a.window == b.window && b.window != c.window, "the window's hash: the main screen around it is not in it");
			const auto rows = er::textOf(lcd);
			check(rows.size() == 32 && rows[30].size() == 16 && rows[30].substr(8) == std::string(8, '\'') && rows[15][51] == '\'' && rows[1].size() == 120,
				"the screen as text: two pixel rows to a character, trailing blanks cut");
		}

		const auto one = er::scriptOne(5);
		check(one.size() == er::routeToList().size() + 1 + 5 + 2 && one[er::routeToList().size() - 1].repeat > 0 && one[er::routeToList().size()].key == "down",
			"erase one: the route (ending on ALL), DOWN round to ROM-01, DOWN to the slot, ENTER, ENTER");
		check(one[one.size() - 1].key == "enter" && one[one.size() - 2].key == "enter" && one[one.size() - 3].key == "down", "erase one: ends with the two ENTERs");
		std::vector<std::string> keys;
		auto outcome = run(one, -1, keys);
		check(outcome.first == er::Job::State::Finished && outcome.second.empty(), "erase one: the script runs to its end when every screen is the expected one");
		check(keys.size() == one.size() + size_t(er::g_leaveExits) && keys[0] == "exit" && keys[3] == "hold:function" && keys[4] == "patternSong"
			&& keys[5] == "release:function" && keys[one.size() - 1] == "enter" && keys.back() == "exit", "erase one: the keys, then EXIT out of the menu");

		// a wrong screen after the first DOWN of the list: the job stops, leaves with EXIT and presses no ENTER after the route's own
		keys.clear();
		const size_t wrong = er::routeToList().size() + 1;
		outcome = run(one, int(wrong), keys);
		size_t enters = 0;
		for(const auto& k : keys)
			enters += k == "enter";
		check(outcome.first == er::Job::State::Stopped && !outcome.second.empty() && outcome.second.find("down") != std::string::npos, "erase one: a wrong screen stops the script, and says at which key");
		check(keys.size() == wrong + 1 + size_t(er::g_leaveExits) && keys.back() == "exit" && enters == 2,
			"erase one: after the stop only EXIT is pressed (the route's two ENTERs, none of the erase)");

		// stopped while FUNCTION is held: it is let go first
		keys.clear();
		outcome = run(one, 4, keys);
		check(outcome.first == er::Job::State::Stopped && keys.size() == 5 + 1 + size_t(er::g_leaveExits) && keys[5] == "release:function" && keys[6] == "exit",
			"erase one: stopped with FUNCTION held, it is released before the EXITs");

		// the screen cannot be read
		{
			er::Job job(one);
			er::Screen none;
			std::vector<std::string> pressed;
			const er::Job::Press press = [&](const std::string& _k) { pressed.push_back(_k); return true; };
			double now = 0;
			er::Job::State st = er::Job::State::Running;
			for(int i = 0; i < 1000 && st == er::Job::State::Running; ++i, now += 20)
				st = job.step(now, none, press);
			check(st == er::Job::State::Stopped && pressed.size() == size_t(er::g_leaveExits) && !job.erasing(), "an unreadable screen stops before any key");
		}
		check(er::scriptAll().size() == er::routeToList().size() + 2 && er::routeToList().back().key == "up" && er::routeToList().back().until.lastLine == er::g_allLine,
			"erase all: the route ends with UP until the ALL line, then ENTER, ENTER");

		// CI run 41351441000: after an erase the machine kept its cursors. ENTER on GLOBAL SLOT shows SAMPLE MGR picked in the third icon's
		// list, LEFT in SAMPLE MGR shows the MODE column on ERASE, and the list's cursor is on ROM-11. The job skips what is shown and
		// brings the list's cursor up to ALL before anything else
		{
			const auto all = er::scriptAll();
			std::vector<size_t> enters;
			size_t left = 0;
			for(size_t i = 0; i < all.size(); ++i)
			{
				if(all[i].key == "enter")
					enters.push_back(i);
				if(all[i].key == "left" && !left)
					left = i;
			}
			check(left == enters[1] + 1 && all[enters[1]].timeoutMs == er::g_sampleMgrMs && !all[enters[1]].expect.notMode.empty(),
				"SAMPLE MGR: its body is waited for (not the blank one), then LEFT into the MODE column");
			const Remember remember = [&](const size_t _step, er::Screen& _shown)
			{
				if(_step == enters[0])
					_shown.full = 0xb035a8f846ff3715ull;	// SAMPLE MGR in the third icon's list
				else if(_step == left)
					_shown.mode = er::g_modeErase;
			};
			keys.clear();
			outcome = run(all, -1, keys, 11, remember);
			const auto first = std::find(keys.begin(), keys.end(), "enter");
			const auto second = std::find(first + 1, keys.end(), "enter");
			const auto third = second == keys.end() ? keys.end() : std::find(second + 1, keys.end(), "enter");
			check(outcome.first == er::Job::State::Finished && second == first + 1 && third != keys.end() && *(second + 1) == "left"
				&& *(second + 2) == "right" && std::count(second + 3, third, std::string("up")) == 11 && third - second == 14,
				"kept cursors: the GLOBAL list's and MODE's keys are skipped, UP x11 to ALL, then the ENTERs");
		}
		// the list never shows ALL: the job stops after a list's worth of UP, and no ENTER of the erase is pressed
		{
			keys.clear();
			outcome = run(er::scriptAll(), -1, keys, 0);
			check(outcome.first == er::Job::State::Stopped && std::count(keys.begin(), keys.end(), std::string("up")) == er::g_listLines
				&& std::count(keys.begin(), keys.end(), std::string("enter")) == 2 && outcome.second.find("up") != std::string::npos,
				"no ALL line: stopped after 53 UPs, the route's two ENTERs only");
		}

		// through the desk
		std::vector<std::string> pressed;
		std::vector<Value> page;
		double now = 0;
		bool lcdOn = true;
		Desk::Port port;
		port.device.sendSysex = [&](const std::vector<uint8_t>&) {};
		port.device.pressKey = [&](const std::string& _k) { pressed.push_back(_k); return true; };
		port.device.lcd = [&](std::vector<uint8_t>& _bits) { _bits.assign(er::g_lcdBytes, 0); return lcdOn; };
		port.toPage = [&](const Value& _m) { page.push_back(_m); g_published.push_back(_m); };
		port.device.nowMs = [&] { return now; };
		auto profile = wireProfile();
		profile.memory = true;
		profile.panel = true;
		Desk desk(port);
		desk.setEngine(Desk::defaultAdapter(profile, port.device));
		desk.onTelemetry(Telemetry{});
		desk.onPageMessage(cmd(R"({"op":"ready"})"));
		desk.onDeviceSysex({0xf0, 0x00, 0x20, 0x3c, 0x02, 0x00, 0x72, 0x04, 0x00, 0xf7});
		desk.tick();
		const auto ok = [&](const int _id)
		{
			for(auto it = page.rbegin(); it != page.rend(); ++it)
				if(it->find("type")->asString() == "result" && it->find("id") && it->find("id")->asNumber() == _id)
					return it->find("ok")->asBool();
			return false;
		};
		const auto erased = [&]() -> const Value*
		{
			for(auto it = page.rbegin(); it != page.rend(); ++it)
				if(it->find("type")->asString() == "sampleErase")
					return &*it;
			return nullptr;
		};
		desk.onPageMessage(cmd(R"({"op":"sampleErase","slot":3,"id":1})"));
		check(!ok(1), "erase before the samples are read: refused");
		ed::MdSampleBank bank;
		for(uint8_t s = 0; s < 48; ++s) { ed::MdSampleSlot x; x.slot = s; bank.rom.push_back(x); }
		for(uint8_t s = 0; s < 4; ++s) { ed::MdSampleSlot x; x.ram = true; x.slot = s; bank.ram.push_back(x); }
		bank.ramReadable = true;
		auto& s3 = bank.rom[3];
		s3.empty = false;
		s3.length = 1000;
		s3.rate = 44100;
		s3.name = "SNR";
		s3.pcm = std::make_shared<const std::vector<int16_t>>(std::vector<int16_t>(1000, 100));
		desk.onSampleBank(bank);
		desk.onPageMessage(cmd(R"({"op":"sampleErase","slot":4,"id":2})"));
		check(!ok(2) && pressed.empty(), "erase of an empty slot: refused, no key pressed");
		desk.onPageMessage(cmd(R"({"op":"sampleErase","slot":3,"id":3})"));
		check(ok(3) && erased() && erased()->find("state")->asString() == "running", "erase of ROM-04: started");
		desk.onPageMessage(cmd(R"({"op":"sampleErase","slot":3,"id":4})"));
		check(!ok(4), "a second erase while one runs: refused");
		desk.onPageMessage(cmd(R"({"op":"samplePaste","slot":3,"id":5})"));
		check(!ok(5), "paste: refused");
		// the screen never shows GLOBAL SLOT: the script stops there, FUNCTION is let go, EXIT out, nothing else
		for(int i = 0; i < 2000 && (!erased() || erased()->find("state")->asString() == "running"); ++i)
		{
			now += 20;
			desk.tick();
		}
		check(erased() && erased()->find("state")->asString() == "stopped", "a wrong screen: the page hears it stopped");
		check(erased()->find("text")->asString().find("Nothing was erased") != std::string::npos, "the text says nothing was erased");
		check(erased()->find("seen") && erased()->find("seen")->asString().find("patternSong") != std::string::npos
			&& erased()->find("seen")->asString().find("window") != std::string::npos && erased()->find("lcd") && erased()->find("lcd")->asArray().size() == 32,
			"the stop says what the screen was (hashes and the picture, for the log)");
		for(int i = 0; i < 100; ++i)
		{
			now += 20;
			desk.tick();
		}
		check(!pressed.empty() && std::count(pressed.begin(), pressed.end(), "enter") == 0 && pressed.back() == "exit"
			&& std::find(pressed.begin(), pressed.end(), "release:function") != pressed.end(), "only EXIT, no ENTER, and FUNCTION let go");
		desk.onPageMessage(cmd(R"({"op":"sampleErase","slot":3,"id":7})"));
		check(ok(7), "after the stop a new erase can start");
		lcdOn = false;
		for(int i = 0; i < 400; ++i)
		{
			now += 20;
			desk.tick();
		}
		check(erased()->find("state")->asString() == "stopped", "an unreadable screen stops the erase too");
	}

	// P9: a slot's detail and its audition through the desk.
	void testSampleWaveAndAudition()
	{
		std::vector<Value> page;
		Desk::Port port;
		ed::AuditionMixer mixer;
		port.device.sendSysex = [](const std::vector<uint8_t>&) {};
		port.device.nowMs = [] { return 0.0; };
		port.device.audition = [&](const ed::AuditionClip& _c) { return mixer.play(_c); };
		port.device.auditionStatus = [&] { return mixer.status(); };
		port.toPage = [&](const Value& _m) { page.push_back(_m); g_published.push_back(_m); };
		Desk desk(port);
		desk.onPageMessage(cmd(R"({"op":"ready"})"));
		const auto last = [&](const std::string& _type) -> const Value*
		{
			for(auto it = page.rbegin(); it != page.rend(); ++it)
				if(it->find("type")->asString() == _type)
					return &*it;
			return nullptr;
		};
		const auto ok = [&](const int _id)
		{
			for(auto it = page.rbegin(); it != page.rend(); ++it)
				if(it->find("type")->asString() == "result" && it->find("id") && it->find("id")->asNumber() == _id)
					return it->find("ok")->asBool();
			return false;
		};
		desk.onPageMessage(cmd(R"({"op":"sampleWave","bank":"rom","slot":3,"bins":512,"id":1})"));
		check(!ok(1) && !last("sampleWave"), "sampleWave before the samples are read: refused");

		ed::MdSampleBank bank;
		for(uint8_t s = 0; s < 48; ++s) { ed::MdSampleSlot x; x.slot = s; bank.rom.push_back(x); }
		for(uint8_t s = 0; s < 4; ++s) { ed::MdSampleSlot x; x.ram = true; x.slot = s; bank.ram.push_back(x); }
		bank.ramReadable = true;
		std::vector<int16_t> pcm(3000);
		for(size_t i = 0; i < pcm.size(); ++i)
			pcm[i] = int16_t(i < 1500 ? 20000 : -32768);
		auto& snr = bank.rom[3];
		snr.empty = false; snr.length = 3000; snr.rate = 22050; snr.name = "SNR"; snr.pcm = std::make_shared<const std::vector<int16_t>>(pcm);
		snr.peaks = ed::mdPeaks(3000, ed::g_mdSampleBins, [&](const uint32_t _i) { return pcm[_i] / 32768.0f; });
		desk.onSampleBank(bank);
		const auto* doc = last("samples");
		check(doc && doc->find("doc")->find("rom")->asArray()[3].find("peaks")->asArray().size() == 2 * ed::g_mdSampleBins && !doc->find("doc")->find("rom")->asArray()[3].find("pcm"),
			"the overview stays light: 128 bins a slot, no samples");

		desk.onPageMessage(cmd(R"({"op":"sampleWave","bank":"rom","slot":3,"bins":2400,"id":2})"));
		const auto* w = last("sampleWave");
		check(ok(2) && w && w->find("bins")->asNumber() == 2400 && w->find("peaks")->asArray().size() == 4800 && w->find("scale")->asNumber() == 32767
			&& w->find("bank")->asString() == "rom" && w->find("slot")->asNumber() == 3 && w->find("length")->asNumber() == 3000,
			"sampleWave: the slot at the bins asked for (the canvas' device pixels)");
		const auto& wp = w->find("peaks")->asArray();
		check(wp[0].asNumber() == 20000 && wp[1].asNumber() == 20000 && wp[4798].asNumber() == -32767 && wp[4799].asNumber() == -32767,
			"sampleWave: min, max of the samples themselves, 16-bit (held at -32767)");
		desk.onPageMessage(cmd(R"({"op":"sampleWave","bank":"rom","slot":3,"bins":8192,"id":3})"));
		check(last("sampleWave")->find("bins")->asNumber() == 3000, "sampleWave: at most a bin a sample");
		desk.onPageMessage(cmd(R"({"op":"sampleWave","bank":"rom","slot":4,"bins":100,"id":4})"));
		check(ok(4) && last("sampleWave")->find("bins")->asNumber() == 0 && last("sampleWave")->find("peaks")->asArray().empty(), "sampleWave: an empty slot has no peaks");
		desk.onPageMessage(cmd(R"({"op":"sampleWave","bank":"ram","slot":7,"bins":100,"id":5})"));
		check(!ok(5), "sampleWave: RAM slots are 0-3");
		desk.onPageMessage(cmd(R"({"op":"sampleWave","bank":"rom","slot":3,"bins":9000,"id":6})"));
		check(!ok(6), "sampleWave: at most 8192 bins (the table's range)");
		check(ed::mdWavePeaks(snr, 2) == std::vector<int16_t>{20000, 20000, -32767, -32767}, "mdWavePeaks: two bins");

		// The audition: playing, then stopped when it played out.
		page.clear();
		desk.onPageMessage(cmd(R"({"op":"audition","bank":"rom","slot":3,"id":7})"));
		const auto* a = last("audition");
		check(ok(7) && a && a->find("state")->asString() == "playing" && a->find("rate")->asNumber() == 22050 && a->find("length")->asNumber() == 3000
			&& mixer.status().playing, "audition: playing, the slot's own rate and length");
		std::vector<float> out(4096, 0.0f);
		mixer.mix(out.data(), out.data(), 4096, 44100);
		desk.tick();
		check(last("audition")->find("state")->asString() == "playing" && out[10] > 0.5f, "audition: the sample's audio, still playing");
		const auto messages = page.size();
		desk.tick();
		desk.tick();
		check(page.size() == messages, "audition: nothing while it plays (event-driven, no position stream)");
		mixer.mix(out.data(), out.data(), 4096, 44100);
		desk.tick();
		check(last("audition")->find("state")->asString() == "stopped", "audition: stopped once it played out");

		desk.onPageMessage(cmd(R"({"op":"audition","bank":"rom","slot":3,"id":8})"));
		desk.onPageMessage(cmd(R"({"op":"auditionStop","id":9})"));
		check(ok(9) && last("audition")->find("state")->asString() == "stopped" && !mixer.status().playing, "auditionStop: stopped");
		desk.onPageMessage(cmd(R"({"op":"audition","bank":"rom","slot":4,"id":10})"));
		check(!ok(10), "audition: an empty slot is refused");

		// Stopped by someone else (the status' latest id is not ours): stopped too.
		desk.onPageMessage(cmd(R"({"op":"audition","bank":"rom","slot":3,"id":11})"));
		mixer.stop();
		desk.tick();
		check(last("audition")->find("state")->asString() == "stopped", "audition: the device's own stop is heard too");

		// HW MIDI: no sound of its own; refused with the capability's reason.
		std::vector<Value> hwPage;
		Desk::Port hw;
		hw.device.sendSysex = [](const std::vector<uint8_t>&) {};
		hw.device.nowMs = [] { return 0.0; };
		hw.toPage = [&](const Value& _m) { hwPage.push_back(_m); g_published.push_back(_m); };
		Desk hwDesk(hw, wireProfile());
		hwDesk.onPageMessage(cmd(R"({"op":"ready"})"));
		hwDesk.onSampleBank(bank);
		hwDesk.onPageMessage(cmd(R"({"op":"audition","bank":"rom","slot":3,"id":12})"));
		hwDesk.onPageMessage(cmd(R"({"op":"sampleWave","bank":"rom","slot":3,"bins":64,"id":13})"));
		size_t refused = 0;
		for(const auto& m : hwPage)
			if(m.find("type")->asString() == "result" && !m.find("ok")->asBool() && m.find("errors")->asArray()[0].asString().find("real Machinedrum") != std::string::npos)
				++refused;
		check(refused == 2, "HW MIDI: audition and sampleWave refused with the sampleAudio reason");
	}

	void testModulators()
	{
		std::vector<std::string> errors;
		const auto setup = modSetupFromJson(cmd(R"({"schema":"md-desk/modulators","version":1,
			"sources":[{"id":"lfoA","kind":"lfo","shape":1,"rate":"1/4","depth":100},{"id":"rndA","kind":"random","rate":"1/16","smooth":0}],
			"links":[{"source":"lfoA","track":2,"param":12,"min":20,"max":100},{"source":"lfoA","track":3,"param":0,"min":0,"max":127,"curve":"exp","invert":true},
			{"source":"rndA","track":4,"param":16}]})"), errors);
		check(setup && errors.empty(), "a modulator setup parses");
		check(setup && modSetupFromJson(modSetupToJson(*setup), errors) && errors.empty(), "and round-trips");
		const auto bad = modSetupFromJson(cmd(R"({"schema":"md-desk/modulators","version":1,"sources":[{"id":"a","kind":"lfo","rate":"3"}],
			"links":[{"source":"b","track":16,"param":24}]})"), errors);
		check(!bad && errors.size() >= 4, "bad rate, source, track and param are refused with paths");
		deskCore::Modulators m;
		m.setSetup(*setup);
		// A saw over 4 steps on link 1: 20 + 80 * (lfo / 127), lfo 1, 33, 64, 96.
		std::vector<int> link1;
		for(int s = 0; s < 8; ++s)
			for(const auto& o : m.step())
				if(o.track == 2)
					link1.push_back(o.value);
		check(link1 == std::vector<int>{21, 41, 60, 80, 21, 41, 60, 80}, "the saw LFO moves link 1 per step within min..max");
		const auto first = m.step();
		m.reset();
		check(!m.step().empty(), "after a stop the next step sends again");
		deskCore::CcBudget budget;
		int taken = 0;
		for(int i = 0; i < 400; ++i)
			taken += budget.take(100 + i);
		check(taken == g_modCcPerSecond, "the CC budget allows 300 a second");
		check(budget.take(1200), "and refills after a second");
		(void)first;
	}
	// The executable spec: every published message validates against the contract's
	// JSON Schema ($defs/message). GEARMULATOR_DUMP_MESSAGES=1 prints one of each type.
	// The executable spec (deskCore::contract): every published message against the contract and the
	// contract's machine document against what was published; $defs/command generated from the
	// tables (mdDeskTest --write-schema rewrites it); the adapter's functions against the table.
	// The note intent's MD mapping (mdDeskKeys.h, moved from the page's keyPlan): PTCH semitones, the kinds.
	void testKeyMapping()
	{
		using namespace keys;
		check(heldPtch(64, 0) == 64 && heldPtch(64, 2) == 70 && heldPtch(64, 12) == 100 && heldPtch(64, -12) == 28,
			"keys: C D, the C an octave up and down are PTCH 64 70 100 28 (3 steps a semitone)");
		check(heldPtch(70, 7) == 91, "keys: pitch 0 is the sound as tuned (PTCH 70), 7 semitones (21 steps) above it is 91");
		check(heldPtch(64, 24) == 127 && heldPtch(64, -24) == 0, "keys: two octaves are the ends of PTCH");
		check(heldPtch(64, 26) == 127 && heldPtch(10, -24) == 0, "keys: beyond the scale, the ends");
		check(semisPtch(ptchSemis(110)) == 110 && semisPtch(ptchSemis(15)) == 15, "keys: ptchSemis and semisPtch invert each other in the second octave");
		const auto kind = [](const char* _m) { return kindOf(*ed::mdMachineModel(_m)); };
		check(kind("ROM-12") == Kind::Pitch && kind("RAM-P2") == Kind::Pitch, "keys: the sample machines are pitched");
		check(kind("TRX-BD") == Kind::Trig && kind("MID-01") == Kind::Trig && kind("CTR-AL") == Kind::Trig,
			"keys: synthesis, MIDI and control machines are played at their own pitch");
		check(kind("GND-EMPTY") == Kind::None && kind("RAM-R1") == Kind::None, "keys: GND-EMPTY and the recorders are left alone");
		ed::MdGlobal g;
		g.keymap.fill(0x7f);
		g.keymap[70] = 3;
		g.keymap[72] = 3;
		check(trackNote(nullptr, 4) == 43 && trackNote(&g, 3) == 70 && !trackNote(&g, 4), "keys: the MAP EDITOR's lowest note, the manual's map without a global");
	}

	// P10, the page's keyboard as the note intent (noteOn / noteOff, deskCore/deskNotes.h): a key is the
	// track's MAP EDITOR note on the base channel; on ROM and RAM-P a held PTCH goes before it (sendHeldParam,
	// not the plug-in's parameter) as the working copy's held layer: never an edit, masked out of memory
	// images, and put back from the document when the key is let go.
	void testNotes()
	{
		std::vector<std::array<uint8_t, 3>> params, heldParams, notes;
		std::vector<Value> page;
		double now = 0;
		Desk::Port port;
		std::vector<std::string> order;
		port.device.sendSysex = [](const std::vector<uint8_t>&) {};
		port.device.sendKitParam = [&](uint8_t _t, uint8_t _i, uint8_t _v) { params.push_back({_t, _i, _v}); order.push_back("cc"); };
		port.device.sendHeldParam = [&](uint8_t _t, uint8_t _i, uint8_t _v) { heldParams.push_back({_t, _i, _v}); order.push_back("held"); };
		port.toPage = [&](const Value& _m) { page.push_back(_m); g_published.push_back(_m); };
		port.device.nowMs = [&] { return now; };
		const auto lastResult = [&]() -> const Value*
		{
			for(auto it = page.rbegin(); it != page.rend(); ++it)
				if(it->find("type") && it->find("type")->asString() == "result")
					return &*it;
			return nullptr;
		};
		const auto ok = [&] { const auto* r = lastResult(); return r && r->find("ok")->asBool(); };
		const auto note = [&]() -> std::string { const auto* r = lastResult(); const auto* n = r ? r->find("note") : nullptr; return n && n->isString() ? n->asString() : ""; };
		const auto error = [&]() -> std::string
		{
			const auto* r = lastResult();
			const auto* e = r ? r->find("errors") : nullptr;
			return e && e->isArray() && !e->asArray().empty() ? e->asArray()[0].asString() : "";
		};
		{
			Desk none(port);
			none.onPageMessage(cmd(R"({"op":"ready"})"));
			Telemetry tel;
			tel.valid = true;
			tel.bootAnimation = 0;
			none.onTelemetry(tel);
			none.onPageMessage(cmd(R"({"op":"noteOn","t":0,"vel":100,"pitch":0,"id":1})"));
			check(!ok(), "noteOn: an engine without notes refuses");
		}
		port.device.sendNote = [&](uint8_t _c, uint8_t _n, uint8_t _v) { notes.push_back({_c, _n, _v}); order.push_back("note"); };
		Desk desk(port);
		const auto status = [](const ed::MdStatus _p, const uint8_t _v)
		{
			return std::vector<uint8_t>{0xf0, 0x00, 0x20, 0x3c, 0x02, 0x00, 0x72, static_cast<uint8_t>(_p), _v, 0xf7};
		};
		const auto region = [](const ed::MdKit& _k)
		{
			auto image = ed::mdWorkingKitImage(_k);
			std::vector<uint8_t> r{_k.position, 0};
			r.insert(r.end(), image.begin(), image.end());
			return r;
		};
		const auto working = [&]() { return desk.documents().working ? &desk.documents().working->kit : nullptr; };
		auto kit = *ed::decodeMdKit(load("programmed_kit_0.syx"));
		kit.models[4] = *ed::mdMachineModel("ROM-01");
		kit.models[5] = *ed::mdMachineModel("TRX-BD");
		kit.models[6] = *ed::mdMachineModel("GND-EMPTY");
		kit.models[7] = *ed::mdMachineModel("RAM-R1");
		kit.params[4][0] = 64;
		desk.onPageMessage(cmd(R"({"op":"ready"})"));
		desk.onDeviceSysex(status(ed::MdStatus::Kit, kit.position));
		desk.onDeviceSysex(ed::encodeMdKit(kit));
		Telemetry tel;
		tel.valid = true;
		tel.bootAnimation = 0;
		desk.onTelemetry(tel);
		desk.onWorkingKitMemory(region(kit));
		check(kitWorking(desk) == "clean", "notes: the kit that plays is its slot");

		desk.onPageMessage(cmd(R"({"op":"noteOn","t":4,"vel":100,"pitch":0,"id":2})"));
		check(ok() && notes.size() == 1 && notes[0] == std::array<uint8_t, 3>{0, 43, 100} && params.empty() && heldParams.empty(),
			"noteOn: track 5 is G2 (43, the manual's default map) on the base channel; pitch 0 holds no kit value");
		desk.onPageMessage(cmd(R"({"op":"noteOff","t":4,"pitch":0,"id":3})"));
		check(ok() && notes.size() == 2 && notes[1] == std::array<uint8_t, 3>{0, 43, 0}, "noteOff: the note off");

		desk.onPageMessage(cmd(R"({"op":"noteOn","t":5,"vel":90,"pitch":7,"id":4})"));
		check(ok() && notes.back() == std::array<uint8_t, 3>{0, 45, 90} && heldParams.empty() && note() == "TRX-BD has no semitone scale for PTCH: the keys play it at its own pitch.",
			"noteOn: a synthesis machine plays at its own pitch, and the result says so");
		desk.onPageMessage(cmd(R"({"op":"noteOff","t":5,"id":5})"));
		check(ok() && notes.back() == std::array<uint8_t, 3>{0, 45, 0}, "noteOff without pitch: the track's note");
		const auto sent = notes.size();
		desk.onPageMessage(cmd(R"({"op":"noteOn","t":6,"vel":90,"pitch":0,"id":6})"));
		check(!ok() && error() == "GND-EMPTY is not played from the keyboard (it has no sound)." && notes.size() == sent, "noteOn: GND-EMPTY is refused");
		desk.onPageMessage(cmd(R"({"op":"noteOn","t":7,"vel":90,"pitch":0,"id":7})"));
		check(!ok() && error() == "RAM-R1 is not played from the keyboard (a recorder records on its trigs)." && notes.size() == sent, "noteOn: a recorder is refused");

		// A pitched key: the held PTCH goes before the note, past the plug-in's parameter.
		order.clear();
		const auto held = keys::heldPtch(64, 7);
		desk.onPageMessage(cmd(R"({"op":"noteOn","t":4,"vel":127,"pitch":7,"id":8})"));
		check(ok() && heldParams.size() == 1 && heldParams[0] == std::array<uint8_t, 3>{4, 0, held} && params.empty()
			&& order == std::vector<std::string>{"held", "note"} && note().empty(),
			"noteOn: ROM-01's held PTCH (pitch 7 = 85) goes before the note, as sendHeldParam");
		check(working() && working()->params[4][0] == 64, "noteOn: the kit document keeps its PTCH (not an edit)");
		// Memory while the key is held shows the held PTCH: masked, it is no kit change.
		auto during = kit;
		during.params[4][0] = held;
		desk.onWorkingKitMemory(region(during));
		check(working() && working()->params[4][0] == 64 && kitWorking(desk) == "clean",
			"held layer: a memory image taken while the key is held reports no kit edit");
		desk.onHostKitParam(4, 0, held);
		check(working()->params[4][0] == 64 && kitWorking(desk) == "clean", "held layer: the held value reported back is no change either");
		desk.onPageMessage(cmd(R"({"op":"undo","id":9})"));
		check(working()->params[4][0] == 64 && heldParams.size() == 1, "held layer: no undo step");
		// A later key on the track replaces the first; only its own noteOff lets it go.
		desk.onPageMessage(cmd(R"({"op":"noteOn","t":4,"vel":127,"pitch":12,"id":10})"));
		check(ok() && heldParams.size() == 3 && heldParams[1] == std::array<uint8_t, 3>{4, 0, 64} && heldParams[2] == std::array<uint8_t, 3>{4, 0, 100}
			&& notes[notes.size() - 2][2] == 0, "noteOn: a second key ends the first note, puts its PTCH back, holds its own");
		desk.onPageMessage(cmd(R"({"op":"noteOff","t":4,"pitch":7,"id":11})"));
		check(ok() && heldParams.size() == 3 && notes.back()[2] == 127, "noteOff: the first key let go while the second sounds: nothing");
		// The person moves PTCH while the key is held: that edit is the document's, and the release restores it.
		desk.onPageMessage(cmd("{\"op\":\"param\",\"k\":" + std::to_string(kit.position) + R"(,"t":4,"i":0,"v":50,"id":12})"));
		// a live edit goes through the parameter and as the machine's CC past it (MdMachine::sendLive)
		check(working()->params[4][0] == 50 && !params.empty() && params.back() == std::array<uint8_t, 3>{4, 0, 50}
			&& heldParams.size() == 4 && heldParams[3] == std::array<uint8_t, 3>{4, 0, 50}, "an edit meanwhile is an edit");
		desk.onPageMessage(cmd(R"({"op":"noteOff","t":4,"pitch":12,"id":13})"));
		check(ok() && heldParams.size() == 5 && heldParams[4] == std::array<uint8_t, 3>{4, 0, 50} && notes.back() == std::array<uint8_t, 3>{0, 43, 0},
			"noteOff: the release restores the document's value (the edit made meanwhile), not the one the key replaced");
		desk.onPageMessage(cmd(R"({"op":"noteOff","t":4,"pitch":12,"id":14})"));
		check(ok() && heldParams.size() == 5, "noteOff: a second let go sends nothing");
		// SAVE KIT while a key holds PTCH: the machine gets the document's value back first.
		desk.onPageMessage(cmd(R"({"op":"noteOn","t":4,"vel":100,"pitch":-12,"id":15})"));
		check(heldParams.size() == 6 && heldParams[5][2] == keys::heldPtch(50, -12), "noteOn: pitched from the sound as it is now (PTCH 50)");
		desk.onPageMessage(cmd(R"({"op":"saveKit","id":16})"));
		check(heldParams.size() == 7 && heldParams[6] == std::array<uint8_t, 3>{4, 0, 50}, "saveKit: a held value is put back before the kit is saved");
		desk.onPageMessage(cmd(R"({"op":"noteOff","t":4,"id":17})"));
		check(ok() && heldParams.size() == 7 && notes.back()[2] == 0, "noteOff after saveKit: the note off, nothing held any more");
	}

	// B-169: MIDI Learn's global targets reach the desk as the page's own commands (masterFx, swing, ...), folded per target,
	// one undo step for a turn of a knob.
	void testLearnGlobals()
	{
		check(Desk::learnGlobals().size() == static_cast<size_t>(g_mdLearnGlobals), "the learn globals are as many as the setup spec says");
		check(Desk::learnGlobals()[0].name == "RHYTHM ECHO TIME" && Desk::learnGlobals()[31].name == "DYNAMIX MIX"
			&& Desk::learnGlobals()[32].name == "TEMPO" && Desk::learnGlobals()[34].name == "ACCENT", "their names are the page's");
		auto kit = *ed::decodeMdKit(load("programmed_kit_0.syx"));
		auto pattern = *ed::decodeMdPattern(load("programmed_pattern_1.syx"));
		pattern.kit = kit.position;
		std::vector<std::vector<uint8_t>> wire;
		double now = 0;
		Desk::Port port;
		port.device.sendSysex = [&](const std::vector<uint8_t>& _b) { wire.push_back(_b); };
		port.device.sendKitParam = [&](uint8_t, uint8_t, uint8_t) {};
		port.device.pressKey = [&](const std::string&) { return true; };
		port.device.turnKnob = [&](uint8_t, int) { return true; };
		port.toPage = [&](const Value& _m) { g_published.push_back(_m); };
		port.device.nowMs = [&] { return now; };
		const auto status = [](const ed::MdStatus _p, const uint8_t _v)
		{
			return std::vector<uint8_t>{0xf0, 0x00, 0x20, 0x3c, 0x02, 0x00, 0x72, static_cast<uint8_t>(_p), _v, 0xf7};
		};
		const auto imageOf = [](const ed::MdKit& _k)
		{
			const auto img = ed::mdWorkingKitImage(_k);
			std::vector<uint8_t> r{_k.position, 0};
			r.insert(r.end(), img.begin(), img.end());
			return r;
		};
		Desk desk(port);
		desk.onPageMessage(cmd(R"({"op":"ready"})"));
		desk.onDeviceSysex(status(ed::MdStatus::Pattern, pattern.position));
		desk.onDeviceSysex(status(ed::MdStatus::Kit, kit.position));
		desk.onDeviceSysex(ed::encodeMdPattern(pattern));
		desk.onDeviceSysex(ed::encodeMdKit(kit));
		desk.onWorkingKitMemory(imageOf(kit));
		Telemetry t;
		t.valid = true;
		t.bootAnimation = 0;
		t.knobPage = 0;
		t.panelPending = 0;
		desk.onTelemetry(t);
		desk.tick();
		const auto echo = [&](const size_t _i)
		{
			for(size_t f = 0; f < ed::g_mdMasterFx.size(); ++f)
				if(std::string(ed::g_mdMasterFx[f]) == "rhythmEcho")
					return static_cast<int>(desk.documents().working->kit.masterFx[f][_i]);
			return -1;
		};
		const auto absolute = static_cast<uint8_t>(deskCore::LearnMode::Absolute);
		const auto signedMode = static_cast<uint8_t>(deskCore::LearnMode::RelativeSigned);
		const auto steps = desk.coreState().history().size();
		wire.clear();
		// absolute: the CC's 0-127 is the value; two events in one turn, the last one stands, one command
		desk.applyLearnGlobals({{1, absolute, false, 10}, {1, absolute, false, 99}});
		check(echo(1) == 99, "a learned CC moves a master effect through the page's own masterFx command");
		now += 50;
		const auto before = echo(1);
		desk.applyLearnGlobals({{1, signedMode, false, 1}, {1, signedMode, false, 1}, {1, signedMode, false, 1}});
		check(echo(1) == before + 3, "a relative knob turned fast adds up");
		now += 50;
		desk.applyLearnGlobals({{1, signedMode, true, 1}});
		check(echo(1) == before + 2, "an inverted relative knob steps the other way");
		check(desk.coreState().history().size() == steps + 1, "a turn of a knob is one undo step");
		now += 1000;
		desk.applyLearnGlobals({{1, absolute, false, 0}});
		check(echo(1) == 0 && desk.coreState().history().size() == steps + 2, "after a pause the next turn is its own step");
		check(std::any_of(wire.begin(), wire.end(), [](const std::vector<uint8_t>& _m) { return _m.size() > 8 && _m[6] == 0x5d && _m[7] == 1; }),
			"the machine heard the live master-effect command (0x5d)");
		// the pattern's swing and accent: 50-80 % and 0-15
		desk.applyLearnGlobals({{33, absolute, false, 127}, {34, absolute, false, 127}});
		const auto* p = desk.documents().patterns.empty() ? nullptr : &desk.documents().patterns.begin()->second;
		check(p && ed::swingPercent(p->swingAmount) == 80 && ed::accentDisplay(p->accentAmount) == 15, "swing and accent amount follow the CC over their ranges");
		// part 2: the LFO page of every track: the five settings through the lfo command; a choice takes the CC range across its entries
		check(Desk::learnGlobals()[35].name == "T1 LFO TRCK" && Desk::learnGlobals()[37].name == "T1 LFO SHP1" && Desk::learnGlobals()[114].name == "T16 LFO UPDTE",
			"the LFO targets are named as the page");
		now += 1000;
		desk.applyLearnGlobals({{37, absolute, false, 127}, {39, absolute, false, 64}, {35 + 5 * 3 + 1, absolute, false, 127}});
		const auto& lfos = desk.documents().working->kit.lfos;
		check(lfos[0].shape1 == 5 && lfos[0].update == 1 && lfos[3].param == 23, "a learned CC sets an LFO shape, UPDTE and a target parameter over their lists");
		// an id past the list, and a machine that takes no input, do nothing
		const auto stepsNow = desk.coreState().history().size();
		desk.applyLearnGlobals({{200, absolute, false, 5}});
		check(desk.coreState().history().size() == stepsNow, "an unknown global is ignored");

		// the actions (deskCore::addLearnActions): a press is the page's own command
		const auto& list = Desk::learnGlobals();
		check(list[115].name == "PLAY" && list[118].name == "RECORD" && list[121].name == "PATTERN 1" && list[137].name == "T1 MUTE" && list[168].name == "T16 SELECT",
			"the actions follow the values, their ids fixed");
		const auto mutes = [&]
		{
			now += 500;
			desk.onTelemetry(t);
			desk.tick();
			Value s;
			for(const auto& m : g_published)
				if(m.find("type")->asString() == "machine")
					s = *m.find("doc");
			return s.find("desk")->find("mutes")->asArray().size();
		};
		const auto press = [&](const uint16_t _id) { desk.applyLearnGlobals({{_id, absolute, false, 100, true}}); };
		const auto muted = mutes();
		auto from = static_cast<std::ptrdiff_t>(g_published.size());
		press(155);
		check(std::any_of(g_published.begin() + from, g_published.end(), [](const Value& _m)
			{ return _m.find("type") && _m.find("type")->asString() == "selectTrack" && _m.find("t")->asNumber() == 2; }), "a track key asks the page to select the track");
		from = static_cast<std::ptrdiff_t>(g_published.size());
		for(uint16_t id = 115; id < 137; ++id)
			press(id);
		check(std::none_of(g_published.begin() + from, g_published.end(), [](const Value& _m)
			{ return _m.find("type") && _m.find("type")->asString() == "result" && !_m.find("ok")->asBool(); }), "no transport or pattern key is refused");
		check(std::any_of(g_published.begin() + from, g_published.end(), [](const Value& _m)
			{ return _m.find("type")->asString() == "result" && _m.find("op")->asString() == "select"; }), "and the pattern keys arrive");
		press(139);
		check(mutes() == muted + 1, "a pad mutes track 3");
		desk.applyLearnGlobals({{139, absolute, false, 100, true}, {140, absolute, false, 100, true}});
		check(mutes() == muted + 1, "pressed again it is unmuted, and track 4's pad in the same step mutes that one");
		press(140);
		check(mutes() == muted, "and back");
	}

	void checkContract(const bool _write)
	{
		namespace contract = deskCore::contract;
		std::ifstream in(MDDESK_SCHEMA);
		const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
		auto root = ed::json::parse(text);
		check(root.has_value(), "the contract schema loads");
		if(!root)
			return;
		const auto generated = deskHost::contractCommands(commandTable().schema());
	std::vector<std::string> kinds;
	for(const auto* n : deskCore::kindNames<mdDesk::MdModel>())
		kinds.push_back(n);
		if(_write)
		{
			std::ofstream out(MDDESK_SCHEMA);
			auto written = contract::withAsks(contract::withDocKinds(contract::withGenerated(*root, generated), kinds), mdDesk::MdModel::asks());
			written = contract::withContractVersion(contract::withOpenDocuments(std::move(written)), mdDesk::MdModel::contractVersion);
			out << ed::json::write(written, 2) << "\n";
			return;
		}
		check(contract::sameCommands(*root, generated), "the schema's $defs/command is generated from the command tables (--write-schema)");
		check(contract::sameLifecycle(*root), "the schema's lifecycle enum is the lifecycle rows (--write-schema)");
	check(contract::sameAsks(*root, mdDesk::MdModel::asks()), "the schema's ask enum is the model's questions (--write-schema)");
	check(contract::sameContractVersion(*root, mdDesk::MdModel::contractVersion), "the machine document's contract is the model's contractVersion (--write-schema)");
	for(const auto& closed : contract::closedDocuments(*root))
		check(false, ("what the plug-in writes is open for readers, " + closed + " is closed (--write-schema)").c_str());
	for(const auto& gap : contract::docKindGaps(*root, kinds))
		check(false, gap.c_str());
		// The plug-in's host sends these; this test has no host.
		const auto r = contract::checkMessages(*root, g_published, {"learn", "audio", "audioLevel", "openAudio", "files", "fileMenu",
			"romInstall", "romInfo", "notice", "syxPreview", "syxProgress", "syxExport", "syxExportInfo", "syxReset", "host", "link", "audioRun", "cpuLoad", "outputLevel", "machineMemory", "plusDrive", "midiIn", "midiHeld", "midiStats", "mixLevels",
			"editorMenu", "zoom", "drop", "dragFiles", "sampleExport"});
		for(const auto& p : r.off)
			std::printf("    %s\n", p.c_str());
		for(const auto& u : r.unseen)
			std::printf("    declared, never published: %s\n", u.c_str());
		std::printf("  %zu published messages of %zu types, %zu off the contract\n", r.messages, r.types, r.offCount);
		check(r.offCount == 0 && r.messages > 0, "every published message is on the contract");
		check(r.unseen.empty(), "every message type and machine member the contract declares is published");
		auto gaps = contract::handlerGaps(commandTable(), deskCore::Owner::Machine, MdMachine::commandsHandled());
		for(const auto& g : contract::handlerGaps(commandTable(), deskCore::Owner::Setup, Desk::setupOps()))
			gaps.push_back(g);
		for(const auto& g : contract::editGaps(commandTable(), editOps()))
			gaps.push_back(g);
		for(const auto& g : contract::unknownOps(commandTable(), MdMachine::commandsAsking()))
			gaps.push_back(g);
		for(const auto& g : gaps)
			std::printf("    %s\n", g.c_str());
		check(gaps.empty(), "every machine command of the table has its adapter function, and no other; every ask is a command");
	}

	// The Machinedrum's edit intents as data (doc/modern-ux/intent-cases.json, "md"; mdIntentCases.h): each case's
	// commands through apply on the base documents, the documents after compared whole with the base plus the case's
	// "after" values; a refused case names a part of the error. The firmware runs the same cases (DEV-CYCLE.md).
	void testIntentCases()
	{
		namespace ic = mdDesk::intentCases;
		std::string problem;
		const auto cases = ic::load(MDDESK_INTENT_CASES, problem);
		check(cases.has_value(), problem.empty() ? "the Machinedrum's intent cases load" : problem);
		if(!cases)
			return;
		std::vector<std::string> errors;
		const auto docs = ic::documents(cases->base, errors);
		check(docs.has_value(), errors.empty() ? "the base documents read" : "the base documents read: " + errors.front());
		if(!docs)
			return;
		size_t ran = 0;
		for(const auto& c : cases->cases)
		{
			const auto name = c.find("name")->asString();
			auto d = *docs;
			Clipboard clip;
			std::vector<std::string> refusedWith;
			for(const auto& command : ic::commandsOf(c))
			{
				const auto r = apply(d, command, clip, cases->context);
				if(r.clipboard)
					clip = *r.clipboard;
				if(!r.errors.empty())
				{
					refusedWith = r.errors;
					break;
				}
				for(const auto& ch : r.changes)
					d.set(ch.after);
			}
			++ran;
			if(const auto* want = c.find("refused"))
			{
				bool named = false;
				for(const auto& e : refusedWith)
					named = named || e.find(want->asString()) != std::string::npos;
				check(named, "md intent refused: " + name + (refusedWith.empty() ? " (taken)" : " (" + refusedWith.front() + ")"));
				continue;
			}
			if(!refusedWith.empty())
			{
				check(false, "md intent " + name + ": refused, " + refusedWith.front());
				continue;
			}
			const auto want = ic::expected(*cases, c, problem);
			if(!want)
			{
				check(false, "md intent " + name + ": " + problem);
				continue;
			}
			const auto diff = ic::differences(ic::written(d), ic::written(*want));
			check(diff.empty(), "md intent " + name + diff);
		}
		check(ran >= 20, "every Machinedrum intent case ran (" + std::to_string(ran) + ")");
	}

	// The desk holds whichever adapter the engine gives it (P6): a fake with no protocol at all
	// gets the page's documents, its edits and its machine commands through the same core.
	class FakeMdAdapter final : public deskCore::AdapterBase<MdModel, MdAdapter>
	{
	public:
		std::vector<Change> submitted;
		std::vector<std::string> commands;
		std::optional<Probe> probe;

		void hold(const Document& _doc) { observe(_doc, deskCore::Source::Dump); }

		Review review(const Value&, const std::vector<Change>&, const Documents&) override { return {}; }
		deskCore::Outcome submit(const Change& _change, const Intent&, const Documents&) override
		{
			submitted.push_back(_change);
			settle(_change.after, deskCore::Source::Tracked);
			return {};
		}
		deskCore::Outcome command(const Value& _command, const Documents&) override
		{
			commands.push_back(deskCore::opOf(_command));
			return {};
		}
		void onSysex(const Bytes&) override {}
		void tick(double, const Documents&) override {}
		Value state(const Documents&) const override { return Value::object(); }
		deskCore::Capabilities capabilities() const override
		{
			deskCore::Capabilities c;
			c.engine = "fake";
			c.label = "FAKE";
			return c;
		}
		deskCore::Lifecycle lifecycle() const override { return deskCore::Lifecycle::Ready; }
		Context context() const override { return {std::optional<uint8_t>(0)}; }
		bool busy() const override { return false; }

		void setProbe(const Probe _probe) override { probe = _probe; }
		TelemetryEvents onTelemetry(const Telemetry& _t) override { m_telemetry = _t; return {}; }
		void onWorkingKitMemory(const Bytes&, const Documents&) override {}
		void onHostKitParam(uint8_t, uint8_t, uint8_t, const Documents&) override {}
		void onHostMute(uint8_t, bool) override {}
		void sendModulation(uint8_t, uint8_t, uint8_t, const Documents&) override {}
		const Telemetry& telemetry() const override { return m_telemetry; }
		std::string sendSample(uint8_t, const elektronData::MdSampleUpload&) override { return "no samples here"; }
		void cancelSample() override {}
		const mdDesk::SdsSender::Progress& sampleProgress() const override { return m_sample; }

	private:
		Telemetry m_telemetry;
		mdDesk::SdsSender::Progress m_sample;
	};

	void testFakeAdapter()
	{
		std::vector<Value> page;
		double now = 0;
		Desk::Port port;
		port.toPage = [&](const Value& _m) { page.push_back(_m); };
		port.device.nowMs = [&] { return now; };
		int readies = 0;
		port.ready = [&] { ++readies; };
		auto fake = std::make_unique<FakeMdAdapter>();
		auto& f = *fake;
		Desk desk(std::move(fake), port);
		const auto count = [&](const char* _type)
		{
			return std::count_if(page.begin(), page.end(), [&](const Value& _m) { return _m.find("type")->asString() == _type; });
		};
		desk.onPageMessage(cmd(R"({"op":"ready","id":1})"));
		desk.tick();
		check(count("catalogue") == 1 && count("machine") >= 1 && readies == 1, "fake adapter: ready, the catalogue and the machine document, then the ready hook");
		ed::MdPattern p;
		p.position = 3;
		f.hold(p);
		desk.tick();
		desk.onPageMessage(cmd(R"({"op":"trig","p":3,"t":0,"s":2,"id":2})"));
		desk.tick();
		check(f.submitted.size() == 1 && std::holds_alternative<ed::MdPattern>(f.submitted[0].after)
			&& ed::hasTrig(std::get<ed::MdPattern>(f.submitted[0].after), 0, 2), "fake adapter: a page edit arrives as one change");
		desk.onPageMessage(cmd(R"({"op":"play","id":3})"));
		check(f.commands == std::vector<std::string>{"play"}, "fake adapter: a machine command reaches it");
		desk.setProbe(deskCore::LifeFacts::Probe::Running);
		check(f.probe == deskCore::LifeFacts::Probe::Running, "fake adapter: the device's facts reach it");
	}
}

namespace
{
	// B-014: the editor's one stream to the machine (SysexOut + StreamPolicy).
	void testSysexStream()
	{
		std::vector<std::vector<uint8_t>> wire;
		StreamPolicy policy;
		policy.bytesPerSecond = 3125;
		policy.ingestBytesPerSecond = 125000;
		policy.settleMs = 250;
		SysexOut out([&](const std::vector<uint8_t>& _b) { wire.push_back(_b); }, policy);
		const auto dump = [](const uint8_t _slot, const uint8_t _fill)
		{
			std::vector<uint8_t> m(5410, _fill);
			m[0] = 0xf0; m[1] = 0x00; m[2] = 0x20; m[3] = 0x3c; m[4] = 0x02; m[5] = 0x00; m[6] = 0x67; m[9] = _slot; m.back() = 0xf7;
			return m;
		};
		const std::vector<uint8_t> request{0xf0, 0x00, 0x20, 0x3c, 0x02, 0x00, 0x68, 0x01, 0xf7};

		out.send(dump(1, 1), false, 0);
		check(wire.size() == 1 && out.sending(0), "a dump on a free stream goes at once, and the stream is sending");
		out.send(request, false, 10);
		check(wire.size() == 1 && out.waiting() == 1, "a request waits while the machine applies the dump (never over it)");
		out.pump(43 + 250 + 1);
		check(wire.size() == 2 && wire[1] == request, "the request goes once the dump is read and applied");
		out.send(dump(1, 2), false, 400);
		out.send(dump(1, 3), false, 500);
		out.send(dump(2, 4), false, 600);
		check(wire.size() == 2 && out.waiting() == 2 && out.coalesced() == 1, "dumps wait for the cable time; a newer dump of the same pattern replaces the waiting one");
		bool after = false;
		out.after([&] { after = true; }, 600);
		check(!after, "work queued after a waiting dump waits with it");
		out.pump(1731);
		check(wire.size() == 2, "the next dump waits for the first one's 1.73 s");
		out.pump(1732);
		check(wire.size() == 3 && wire[2][10] == 3 && !after, "then the newest value of pattern 1 goes (latest wins)");
		out.pump(1732 + 1731 + 1);
		check(wire.size() == 4 && wire[3][9] == 2 && !after, "then pattern 2's dump");
		out.pump(1732 + 1731 + 1 + 43 + 250 + 1);
		check(after, "then the work after it, once the machine has read and applied it (B-025: a kit reload)");
		check(out.delayMs(3500) > 0 && out.delayMs(1e6) == 0, "a message sent while a dump is applied waits; later none waits");
		out.clear();
		check(!out.sending(1e6) && out.waiting() == 0, "the machine started over: nothing waits");

		// Values (CCs) share a budget at cable speed with a burst; the newest value of a parameter wins while it
		// waits; notes pass waiting values; a value-setting SysEx goes at most every latestIntervalMs.
		{
			std::vector<std::string> sent;
			StreamPolicy v = policy;
			v.valueBytesPerSecond = 3125;
			v.valueBurstBytes = 30;	// 10 CCs at once
			v.latestIntervalMs = 100;
			SysexOut s([&](const std::vector<uint8_t>& _b) { sent.push_back("sysex" + std::to_string(_b[6])); }, v);
			for(int i = 0; i < 20; ++i)
				s.value(i, 3, [&sent, i] { sent.push_back("cc" + std::to_string(i)); }, 0);
			check(sent.size() == 10 && s.waiting() == 10, "a burst of 20 CCs: 10 go at once (the burst), 10 wait for the budget");
			s.value(15, 3, [&sent] { sent.push_back("cc15new"); }, 0);
			check(s.waiting() == 10, "a newer value of a waiting parameter replaces it");
			s.priority([&sent] { sent.push_back("note"); }, 0);
			check(sent.back() == "note", "a note passes the waiting values");
			s.pump(3);
			check(sent.size() == 11 + 3 && sent.back() == "cc12", "the budget refills at cable speed (about one CC a ms)");
			s.pump(100);
			check(s.waiting() == 0 && std::find(sent.begin(), sent.end(), "cc15new") != sent.end()
				&& std::find(sent.begin(), sent.end(), "cc15") == sent.end(), "then the rest, the newest value of each");
			sent.clear();
			const std::vector<uint8_t> tempo1{0xf0, 0x00, 0x20, 0x3c, 0x02, 0x00, 0x61, 0x01, 0x10, 0xf7};
			auto tempo2 = tempo1;
			tempo2[8] = 0x20;
			s.sendLatest(7, tempo1, false, 200);
			s.sendLatest(7, tempo2, false, 220);
			s.sendLatest(7, tempo1, false, 240);
			check(sent.size() == 1 && s.waiting() == 1, "a value SysEx goes at once, then the newest waits for the interval");
			s.pump(300);
			check(sent.size() == 2, "and goes 100 ms after the one before");
		}

		// 0.3.4: the cable's pace only while the machine plays. Stopped: dumps as fast as the machine reads them
		// (a pattern in 43 ms), still nothing over a dump it applies and the newest dump of a document wins;
		// values and value SysEx at once. Play starting mid-transfer slows the rest; play stopping speeds it up.
		{
			std::vector<std::vector<uint8_t>> sent;
			StreamPolicy v = policy;
			v.valueBytesPerSecond = 3125;
			v.valueBurstBytes = 30;
			v.latestIntervalMs = 100;
			SysexOut s([&](const std::vector<uint8_t>& _b) { sent.push_back(_b); }, v);
			check(s.playing() && s.policy().bytesPerSecond == 3125, "a new stream starts at the cable's pace (the safe one)");
			s.setPlaying(false, 0);
			check(!s.playing() && s.policy().bytesPerSecond == 125000 && s.policy().settleMs == 250, "stopped: the machine's read speed, the same settle");
			int values = 0;
			for(int i = 0; i < 40; ++i)
				s.value(i, 3, [&values] { ++values; }, 0);
			s.sendLatest(7, request, false, 0);
			s.sendLatest(7, request, false, 0);
			check(values == 40 && sent.size() == 2 && s.waiting() == 0, "stopped: values and value SysEx go at once (no budget, no interval)");
			sent.clear();
			for(uint8_t p = 0; p < 4; ++p)
				s.send(dump(p, 1), false, 0);
			s.send(dump(3, 9), false, 0);
			check(sent.size() == 1 && s.waiting() == 3 && s.coalesced() == 1, "stopped: one dump at a time, the newest of a waiting document wins");
			s.send(request, false, 1);
			s.pump(43);
			check(sent.size() == 1, "stopped: the next dump waits until the machine has read the one before");
			s.pump(44.3);
			check(sent.size() == 2, "stopped: then it goes, back to back (43 ms a pattern, not the cable's 1.73 s)");
			// play starts while dumps wait: the rest goes at cable speed, each after the one before is applied
			s.setPlaying(true, 50);
			check(s.policy().bytesPerSecond == 3125 && s.policy().settleBetweenDumps && sent.size() == 2, "play starts: the cable's pace");
			s.pump(337);
			check(sent.size() == 2, "playing: the next dump waits until the one before is read and applied");
			s.pump(338.6);
			check(sent.size() == 3 && sent[2][9] == 2, "then it goes");
			s.pump(1338.6);
			check(sent.size() == 3, "playing: the dump after it waits for the cable's 1.73 s");
			s.setPlaying(false, 1400);
			check(sent.size() == 4 && sent[3][9] == 3 && sent[3][10] == 9, "play stops: the queue speeds up at once (the newest dump of pattern 4)");
			s.pump(1400 + 43.3 + 249);
			check(sent.size() == 4, "the request still waits for the read and the settle after the last dump");
			s.pump(1e6);
			check(sent.size() == 5 && sent[4] == request && !s.sending(1e6), "then it goes");
		}

		// B-031: a request already waiting is not queued again; the waiting one moves to the newest place. Behind a
		// long backlog the status polls (seven requests a second) piled up and then reached OS 1.63 in one burst, which
		// it loses input to while it builds a dump reply: a LOAD PATTERN among them never arrived.
		{
			std::vector<std::vector<uint8_t>> sent;
			SysexOut s([&](const std::vector<uint8_t>& _b) { sent.push_back(_b); }, policy);
			const auto status = [](const uint8_t _param) { return std::vector<uint8_t>{0xf0, 0x00, 0x20, 0x3c, 0x02,
				0x00, 0x70, _param, 0xf7}; };
			const std::vector<uint8_t> load9{0xf0, 0x00, 0x20, 0x3c, 0x02, 0x00, 0x57, 0x09, 0xf7};
			for(uint8_t p = 0; p < 4; ++p)
				s.send(dump(p, 1), false, 0);
			for(int poll = 0; poll < 20; ++poll)
				for(const uint8_t param : {uint8_t{0x01}, uint8_t{0x04}})
					s.ask(status(param), false, 10.0 + poll);
			s.send(load9, false, 40);
			s.ask(status(0x04), false, 50);
			s.ask(request, false, 60);
			s.ask(request, false, 70);
			check(sent.size() == 1 && s.waiting() == 3 + 2 + 1 + 1,
				"behind dumps, 20 polls of two requests wait as two, the same dump request as one");
			s.send(load9, false, 80);
			check(s.waiting() == 3 + 2 + 2 + 1, "a command is no request: sent twice, it goes twice");
			for(double t = 100; t < 20000; t += 10)
				s.pump(t);
			std::vector<int> ids;
			for(size_t i = 1; i < sent.size(); ++i)
				ids.push_back(sent[i].size() > 9 ? -sent[i][9] : sent[i][6] * 256 + sent[i][7]);
			check(ids == std::vector<int>{-1, -2, -3, 0x7001, 0x5709, 0x7004, 0x6801, 0x5709},
				"in order, a request at its newest place: the status of pattern after the LOAD PATTERN sent before it");
		}

		// No pacing (bytesPerSecond 0): at once, in order, as before.
		std::vector<std::vector<uint8_t>> direct;
		SysexOut at([&](const std::vector<uint8_t>& _b) { direct.push_back(_b); });
		at.send(dump(1, 1), false, 0);
		at.send(dump(1, 2), false, 0);
		at.send(request, false, 0);
		check(direct.size() == 3, "without a stream policy everything goes at once");
	}
}

int main(const int _argc, char** _argv)
{
	if(_argc > 1 && std::string(_argv[1]) == "--write-schema")
	{
		checkContract(true);
		std::puts("mdDeskTest: wrote $defs/command");
		return 0;
	}
	testTrigsAndLocks();
	testPatternSettingsAndValidation();
	testCopyPaste();
	testStepBlocks();
	testKitEditsAndDelivery();
	testKitEditsX14();
	testRevertTrack();
	testSongEdits();
	testGlobal();
	testHistory();
	testStepsAndParams();
	testRotateAndDouble();
	testStepsAndParamsDesk();
	testPushSlot();
	testDesk();
	testUnreadSlotsAsk();
	testLoadGivenUp();
	testLive();
	testSetup();
	testLockStep();
	testLibrary();
	testHardwareLink();
	testTransport();
	testMuteThenPlay();
	testGlobalSet();
	testWorkingKitMemory();
	testKnobRecorder();
	testDeskRecording();
	testPacedLockDraw();
	testDirectPatternEdits();
	testSysexStream();
	testControlAll();
	testSampleName();
	testSampleFiles();
	testSampleMemory();
	testSampleLoad();
	testAuditionMixer();
	testSampleWaveAndAudition();
	testSampleManager();
	testSampleErase();
	testModulators();
	testKeyMapping();
	testNotes();
	testLearnGlobals();
	testFakeAdapter();
	testIntentCases();
	checkContract(false);
	if(g_failures)
	{
		std::fprintf(stderr, "mdDeskTest: %d failure(s)\n", g_failures);
		return 1;
	}
	std::puts("mdDeskTest: PASS");
	return 0;
}
