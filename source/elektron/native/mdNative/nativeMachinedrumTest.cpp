// The native Machinedrum (nativeMachinedrum.h) without a ROM: every machine sounds, the protocol the editor speaks is
// answered, patterns, kits and songs change as measured on OS 1.63, and the state comes back.

#include "nativeMachinedrum.h"
#include "nativeMachines.h"

#include "nativeOriginalContent.h"
#include "nativeSounds.h"
#include "nativeStarterSets.h"

#include "fnaOriginalSamples.h"
#include "fnaRomTablesGate.h"

#include "elektronData/mdMachineStart.h"
#include "elektronData/mdCommands.h"
#include "elektronData/mdMachines.h"

#include <algorithm>
#include <map>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>

using namespace mdNative;
namespace ed = elektronData;

namespace
{
	const mdNative::OriginalContent g_noContent{};	// the starter content, whatever this build has
	int g_failures = 0;
	void check(const bool _ok, const std::string& _what)
	{
		if(_ok)
			return;
		++g_failures;
		std::printf("FAIL %s\n", _what.c_str());
	}

	struct Rig
	{
		Machinedrum md;
		std::vector<float> l, r;
		std::vector<std::vector<uint8_t>> out;

		Rig() { send(ed::mdSetTempo(120 * 24)); }	// the tests count at 120 BPM; the machine starts at 125
		void send(const std::vector<uint8_t>& _m) { md.receive(_m.data(), _m.size(), 0); }
		// renders _frames in blocks of _block; _each after each block
		double run(const size_t _frames, const std::function<void()>& _each = {}, const size_t _block = 256)
		{
			double energy = 0;
			l.assign(_block, 0);
			r.assign(_block, 0);
			for(size_t done = 0; done < _frames; done += _block)
			{
				float* o[Machinedrum::g_outputs]{l.data(), r.data()};
				md.render(nullptr, o, _block);
				for(size_t i = 0; i < _block; ++i)
				{
					check(std::isfinite(l[i]) && std::isfinite(r[i]), "finite audio");
					energy += l[i] * l[i] + r[i] * r[i];
				}
				for(auto& m : md.takeOutput())
					out.push_back(std::move(m.data));
				if(_each)
					_each();
			}
			return std::sqrt(energy / (2.0 * static_cast<double>(_frames)));
		}
		std::vector<uint8_t> ask(const std::vector<uint8_t>& _m)
		{
			out.clear();
			send(_m);
			run(256);
			return out.empty() ? std::vector<uint8_t>{} : out.front();
		}
		int statusOf(const ed::MdStatus _s)
		{
			const auto v = ed::parseMdStatusResponse(ask(ed::mdStatusRequest(_s)));
			return v ? v->value : -1;
		}
	};

	double db(const double _x) { return 20.0 * std::log10(std::max(_x, 1e-9)); }

	void machines()
	{
		Rig rig;
		rig.send(ed::mdLoadKit(20));
		size_t sounding = 0;
		double low = 1e9, high = -1e9;
		for(uint32_t model = 1; model < 128; ++model)
		{
			const auto name = ed::mdMachineName(model);
			if(name.empty() || name.rfind("INP-", 0) == 0 || name.rfind("MID-", 0) == 0 || name.rfind("CTR-", 0) == 0)
				continue;
			rig.send(ed::mdAssignMachine(0, model, ed::MdMachineInit::SynthesisEffectsRouting));
			rig.run(22050);
			rig.md.trig(0);
			const auto level = db(rig.run(22050));
			std::printf("  %-8s %6.1f dB\n", name.c_str(), level);
			low = std::min(low, level);
			high = std::max(high, level);
			check(level > -72.0, name + " sounds");
			++sounding;
			check(rig.md.workingKit().models[0] == model, name + " is in the working kit");
		}
		check(sounding == 49, "49 sound machines, " + std::to_string(sounding));
		std::printf("  from %.1f to %.1f dB\n", low, high);
	}

	void protocol()
	{
		Rig rig;
		check(rig.statusOf(ed::MdStatus::Pattern) == 0, "status pattern");
		check(rig.statusOf(ed::MdStatus::Kit) == 0, "status kit");
		const auto kit = ed::decodeMdKit(rig.ask(ed::mdKitRequest(2)));
		check(kit && kit->position == 2, "kit dump");
		const auto pattern = ed::decodeMdPattern(rig.ask(ed::mdPatternRequest(3)));
		check(pattern && pattern->position == 3 && pattern->kit == 3, "pattern dump");
		check(ed::decodeMdSong(rig.ask(ed::mdSongRequest(5))).has_value(), "song dump");
		check(ed::decodeMdGlobal(rig.ask(ed::mdGlobalRequest(7))).has_value(), "global dump");

		// a kit dump writes the slot, not the kit that plays
		auto k = *kit;
		k.position = 0;
		k.levels[3] = 33;
		rig.send(ed::encodeMdKit(k));
		rig.run(256);
		check(rig.md.workingKit().levels[3] != 33, "kit dump: the working kit stays");
		rig.send(ed::mdLoadKit(0));
		rig.run(256);
		check(rig.md.workingKit().levels[3] == 33, "LOAD KIT");

		// CCs: track 6's DEC and level, on the second of the four channels
		rig.send({0xb1, 41, 77});
		rig.send({0xb1, 9, 55});
		rig.run(256);
		check(rig.md.workingKit().params[5][1] == 77 && rig.md.workingKit().levels[5] == 55, "kit CCs");
		check(ed::decodeMdKit(rig.ask(ed::mdKitRequest(0)))->params[5][1] != 77, "the slot keeps its value until SAVE KIT");
		rig.send(ed::mdSaveKit(9));
		rig.run(256);
		check(rig.statusOf(ed::MdStatus::Kit) == 9 && ed::decodeMdKit(rig.ask(ed::mdKitRequest(9)))->params[5][1] == 77, "SAVE KIT");
		rig.send({0xb0, 14, 1});
		rig.run(256);
		check(rig.md.status().mutes == 4, "mute CC");
		rig.send(ed::mdSetLfo(4, 1, 12));
		rig.send(ed::mdSetMasterFx(ed::MdKit::Eq, 2, 99));
		rig.send(ed::mdSetKitName("HELLO"));
		rig.send(ed::mdSetTrigGroup(1, 6));
		rig.run(256);
		const auto& w = rig.md.workingKit();
		check(w.lfos[4].param == 12 && w.masterFx[ed::MdKit::Eq][2] == 99 && w.name[0] == 'H' && w.trigGroups[1] == 6, "kit commands");
	}

	// A pattern keeps its kit: LOAD KIT and SAVE KIT link it in EXTENDED mode, not in CLASSIC.
	void kitLinks()
	{
		Rig rig;
		const auto link = [&](const uint8_t _pattern) { return static_cast<int>(ed::decodeMdPattern(rig.ask(ed::mdPatternRequest(_pattern)))->kit); };
		const auto go = [&](const uint8_t _pattern) { rig.send(ed::mdLoadPattern(_pattern)); rig.run(256); return rig.statusOf(ed::MdStatus::Kit); };
		check(go(68) == link(68), "an empty pattern plays the kit it links");
		rig.send(ed::mdLoadKit(4));
		rig.run(256);
		check(link(68) == 4 && go(0) != 4 && go(68) == 4, "LOAD KIT: the pattern has that kit when it comes back");
		rig.send(ed::mdSaveKit(20));
		rig.run(256);
		check(link(68) == 20 && go(0) != 20 && go(68) == 20, "SAVE KIT to another slot: the new kit is the pattern's");
		std::vector<uint8_t> state;
		rig.md.getState(state);
		Rig other;
		check(other.md.setState(state.data(), state.size()) && ed::decodeMdPattern(other.ask(ed::mdPatternRequest(68)))->kit == 20, "a project keeps it");

		// a pattern waits for the end of the one that plays: a kit loaded meanwhile is not its own
		auto p = *ed::decodeMdPattern(rig.ask(ed::mdPatternRequest(69)));
		p.kit = 20;
		p.length = 16;
		rig.send(ed::encodeMdPattern(p));
		p.position = 68;
		rig.send(ed::encodeMdPattern(p));
		rig.run(256);
		rig.md.pressKey("play");
		rig.run(8192);
		rig.send(ed::mdLoadPattern(69));
		rig.run(256);
		rig.send(ed::mdLoadKit(7));
		rig.run(44100 * 3);
		check(rig.statusOf(ed::MdStatus::Pattern) == 69 && rig.statusOf(ed::MdStatus::Kit) == 20 && link(68) == 7 && link(69) == 20, "the pattern that waited plays its own kit");
		rig.md.pressKey("stop");

		// the pattern that plays, sent with another kit
		p.position = 69;
		p.kit = 9;
		rig.send(ed::encodeMdPattern(p));
		rig.run(256);
		check(rig.statusOf(ed::MdStatus::Kit) == 9, "a dump of the pattern that plays brings its kit");

		auto g = *ed::decodeMdGlobal(rig.ask(ed::mdGlobalRequest(0)));
		g.extendedMode = false;
		rig.send(ed::encodeMdGlobal(g));
		rig.send(ed::mdLoadKit(3));
		rig.run(256);
		check(rig.statusOf(ed::MdStatus::LockMode) == 0 && link(69) == 9 && rig.statusOf(ed::MdStatus::Kit) == 3, "CLASSIC: no link");
	}

	// Mix's meters: each track's own peak, after its level
	void trackPeaks()
	{
		Rig rig;
		rig.run(4096);
		const auto hit = [&](const uint8_t _level)
		{
			rig.send({0xb0, 8, _level});	// T1's level
			rig.run(4096);
			rig.md.takeTrackPeaks();
			rig.md.trig(0);
			std::array<float, Machinedrum::g_tracks> most{};
			float out = 0;
			rig.run(22050, [&]
			{
				const auto now = rig.md.takeTrackPeaks();
				for(size_t t = 0; t < most.size(); ++t)
					most[t] = std::max(most[t], now[t]);
				for(const auto* c : {&rig.l, &rig.r})
					for(const float s : *c)
						out = std::max(out, std::fabs(s));
			});
			std::printf("  level %d: out %.3f, T1 %.3f\n", _level, out, most[0]);
			for(size_t t = 1; t < most.size(); ++t)
				check(most[t] < 0.001f, "only T1 has a level");
			return most[0];
		};
		const auto loud = hit(120), quiet = hit(40);
		check(loud > 0.05f && quiet < 0.6f * loud, "the level counts");
	}

	// A new pattern plays the kit that played, as a copy in its own slot; looking at it leaves nothing behind.
	void lentKits()
	{
		const auto empty = [](const ed::MdKit& _k) { return std::all_of(_k.models.begin(), _k.models.end(), [](const auto _m) { return !_m; }); };
		const auto prepared = [&](Rig& _rig)
		{
			for(const uint8_t s : {40, 41, 42, 43})
			{
				ed::MdKit k;
				k.position = s;
				_rig.send(ed::encodeMdKit(k));
				auto p = *ed::decodeMdPattern(_rig.ask(ed::mdPatternRequest(static_cast<uint8_t>(s + 40))));
				p.kit = s;
				p.trigs.fill(0);
				_rig.send(ed::encodeMdPattern(p));
			}
			_rig.run(256);
		};
		const auto stored = [&](Rig& _rig, const uint8_t _slot) { return !empty(*ed::decodeMdKit(_rig.ask(ed::mdKitRequest(_slot)))); };
		const auto go = [&](Rig& _rig, const uint8_t _pattern) { _rig.send(ed::mdLoadPattern(_pattern)); _rig.run(256); };
		const auto withStep = [&](Rig& _rig, const uint8_t _pattern)
		{
			auto p = *ed::decodeMdPattern(_rig.ask(ed::mdPatternRequest(_pattern)));
			p.trigs[0] = 1;
			_rig.send(ed::encodeMdPattern(p));
			_rig.run(256);
		};

		Rig rig;
		prepared(rig);
		go(rig, 80);
		check(stored(rig, 40) && !empty(rig.md.workingKit()), "a new pattern has the kit that played");
		go(rig, 81);
		check(!stored(rig, 40) && stored(rig, 41), "only looked at: its slot is empty again, the next one has it");
		withStep(rig, 81);
		go(rig, 0);
		check(stored(rig, 41), "a step: the kit stays");
		go(rig, 82);
		rig.send({0xb0, 16, 3});
		rig.run(256);
		go(rig, 0);
		check(stored(rig, 42), "a value: the kit stays");
		go(rig, 83);
		rig.send(ed::mdSaveKit(43));
		rig.run(256);
		go(rig, 0);
		check(stored(rig, 43), "SAVE KIT: the kit stays");
		go(rig, 80);
		go(rig, 0);
		check(!stored(rig, 40), "looked at again");
		withStep(rig, 80);
		check(stored(rig, 40), "a step that comes after the pattern was left brings its kit back");

		// a project saved while a new pattern is looked at
		Rig saved;
		prepared(saved);
		go(saved, 80);
		std::vector<uint8_t> state;
		saved.md.getState(state);
		Rig again;
		check(again.md.setState(state.data(), state.size()) && !empty(again.md.workingKit()) && stored(again, 40), "a project opened there plays on");
		go(again, 0);
		check(!stored(again, 40), "and leaves nothing behind either");

		// while it plays
		Rig live;
		prepared(live);
		live.md.pressKey("play");
		live.run(4096);
		go(live, 80);
		live.run(44100 * 9);
		check(live.statusOf(ed::MdStatus::Pattern) == 80 && !empty(live.md.workingKit()), "while it plays: the new pattern has the kit");
		go(live, 81);
		live.run(44100 * 9);
		check(live.statusOf(ed::MdStatus::Pattern) == 81 && !stored(live, 40) && !empty(live.md.workingKit()), "and gives it back when the next one plays");
	}

	void trigs()
	{
		// the first hit of a new machine has the attack of a later one
		{
			Rig fresh, later;
			later.run(44100);
			fresh.md.trig(0);
			later.md.trig(0);
			const auto a = db(fresh.run(1024)), b = db(later.run(1024));
			check(std::abs(a - b) < 1, "a new machine's first hit: " + std::to_string(a) + ", a later one: " + std::to_string(b));
		}

		// a hit by hand after STOP has the track's own values, not the locks of the last step that played
		{
			Rig rig;
			auto p = *ed::decodeMdPattern(rig.ask(ed::mdPatternRequest(70)));
			for(auto& t : p.trigs)
				t = 0;
			p.kit = 0;
			p.length = 16;
			p.trigs[0] = 1;
			p.lockMasks.fill(0);
			p.lockMasks[0] = 1u << 17;	// VOL
			for(auto& row : p.lockRows)
				row.fill(ed::MdPattern::g_noLock);
			p.lockRows[0][0] = 0;
			rig.send(ed::encodeMdPattern(p));
			rig.send(ed::mdLoadPattern(70));
			rig.run(44100);
			rig.md.trig(0);
			const auto before = db(rig.run(8192));
			rig.run(44100);
			rig.md.pressKey("play");
			const auto locked = db(rig.run(8192));
			rig.md.pressKey("stop");
			rig.run(44100);
			rig.md.trig(0);
			const auto after = db(rig.run(8192));
			rig.send(ed::mdOwnHit({0, {{17, 0}, {21, 40}}}));
			rig.run(44100);
			rig.md.trig(0);
			const auto quiet = db(rig.run(8192));
			rig.run(44100);
			rig.md.trig(0);
			const auto again = db(rig.run(8192));
			check(quiet < before - 30 && std::abs(again - before) < 1, "a hit with values of its own, then the track's again: " + std::to_string(quiet) + ", " + std::to_string(again));
			check(ed::decodeMdKit(rig.ask(ed::mdKitRequest(0)))->params[0][17] != 0, "the kit keeps its own");
			check(locked < before - 30, "a lock of VOL 0 silences its step, " + std::to_string(locked));
			check(std::abs(after - before) < 1, "a hit after STOP is as loud as before, " + std::to_string(before) + ", " + std::to_string(after));
		}

		// a hit that comes one second after the last sound has died away (when a track goes to rest) is heard as the others
		{
			Rig rig;
			rig.send(ed::mdLoadKit(20));
			rig.send(ed::mdAssignMachine(0, *ed::mdMachineModel("TRX-BD"), ed::MdMachineInit::SynthesisEffectsRouting));
			rig.send({0xb0, 16, 60});	// PTCH
			rig.run(88200);
			const auto peak = [&] { float p = 0; for(const auto x : rig.l) p = std::max(p, std::abs(x)); return p; };
			size_t frames = 0, quiet = 0;
			float loud = 0;
			rig.md.trig(0);
			rig.run(132300, [&] { frames += rig.l.size(); loud = std::max(loud, peak()); if(peak() > 1e-6f) quiet = frames; }, 16);
			check(loud > 0.01f && quiet < 88200, "the drum sounds and dies away, " + std::to_string(loud) + " " + std::to_string(quiet));
			int lost = 0;
			for(size_t gap = quiet + 44100 - 304; gap <= quiet + 44100 + 96; gap += 16)
			{
				rig.run(88200);
				rig.md.trig(0);
				rig.run(gap, {}, 16);
				rig.md.trig(0);
				float heard = 0;
				rig.run(4096, [&] { heard = std::max(heard, peak()); }, 16);
				lost += heard < loud / 10;
			}
			check(lost == 0, std::to_string(lost) + " hits lost a second after the last sound");
		}

		// the first hit after an edit takes the LFO's value like the later ones: the kit's END would stop this sample at once
		{
			Rig rig;
			std::vector<int16_t> pcm(22050);
			for(size_t i = 0; i < pcm.size(); ++i)
				pcm[i] = static_cast<int16_t>(12000 * std::sin(static_cast<double>(i) * 0.1));
			const auto dump = ed::mdSdsDump(4, pcm, 22050, "TONE");
			rig.send(dump->header);
			rig.send(dump->name);
			for(const auto& p : dump->packets)
				rig.send(p);
			rig.run(4096);
			rig.send(ed::mdAssignMachine(0, *ed::mdMachineModel("ROM-05"), ed::MdMachineInit::SynthesisEffectsRouting));
			const uint8_t lfo[]{0, 5, 2, 0, 1};	// this track's END, retriggered
			for(uint8_t i = 0; i < 5; ++i)
				rig.send(ed::mdSetLfo(0, i, lfo[i]));
			for(const auto& [param, value] : {std::pair<int, int>{4, 63}, {5, 64}, {21, 10}, {22, 127}, {23, 0}})
				rig.send({0xb0, static_cast<uint8_t>(16 + param), static_cast<uint8_t>(value)});
			rig.run(22050);
			double level[2];
			for(auto& l : level)
			{
				rig.md.trig(0);
				rig.run(4410);
				l = db(rig.run(4410));
				rig.run(66150);
			}
			check(level[1] > -60 && std::abs(level[0] - level[1]) < 3,
				"a sample's END from an LFO, first hit " + std::to_string(level[0]) + ", second " + std::to_string(level[1]));
		}

		// every trig sounds, from a pad, a note and a second one a while later; a softer one is softer
		Rig rig;
		double first = 0;
		for(int i = 0; i < 4; ++i)
		{
			if(i & 1)
				rig.send({0x90, 36, 127});
			else
				rig.md.trig(0);
			const auto level = db(rig.run(11025));
			if(!i)
				first = level;
			check(std::abs(level - first) < 3, "trig " + std::to_string(i + 1) + " sounds like the first, " + std::to_string(level));
			rig.run(66150);
		}
		rig.md.trig(0, 40);
		check(db(rig.run(11025)) < first - 3, "velocity");
	}

	void plays()
	{
		{
			std::vector<elektronData::MdKit> kits;
			std::vector<elektronData::MdPattern> patterns;
			mdNative::starterContent(kits, patterns);
			for(size_t k = 0; k < 4; ++k)
				for(const auto model : kits[k].models)
					check(model != 0, "a starter kit has a machine on every track");
		}
		Rig rig;
		check(db(rig.run(8192)) < -80, "silent until PLAY");
		rig.md.pressKey("play");
		int steps = 0, last = -1, wraps = 0;
		const auto level = db(rig.run(44100 * 4, [&]
		{
			const auto s = rig.md.status();
			check(s.playing, "plays");
			if(s.step != last)
			{
				check(last < 0 || s.step == (last + 1) % 16, "steps follow each other");
				wraps += s.step < last;
				++steps;
				last = s.step;
			}
		}));
		check(level > -40, "the first pattern is heard, " + std::to_string(level));
		check(steps >= 31 && steps <= 34 && wraps == 1 + (steps > 32), "4 s at 120 BPM are 32 steps, " + std::to_string(steps));
		rig.md.pressKey("stop");
		rig.run(44100 * 4);
		check(!rig.md.status().playing && db(rig.run(4096)) < -60, "stops");

		// a pattern with another kit: heard at the wrap, reported about two steps before; unsaved edits go
		rig.send({0xb0, 17, 3});
		rig.md.pressKey("play");
		rig.run(44100);
		rig.send(ed::mdLoadPattern(1));
		int reported = -1, kitAt = -1, kitBefore = -1;
		rig.run(44100 * 2, [&]
		{
			const auto s = rig.md.status();
			if(reported < 0 && s.pattern == 1)
				reported = s.step;
			if(kitAt < 0 && s.kit == 1)
				kitAt = kitBefore;
			kitBefore = s.step;
		});
		check(reported == 14, "the status shows the next pattern at step 15, " + std::to_string(reported + 1));
		check(kitAt == 15, "its kit comes just before the pattern, " + std::to_string(kitAt + 1));
		check(rig.md.workingKit() == [&] { auto k = *ed::decodeMdKit(rig.ask(ed::mdKitRequest(1))); return k; }(), "the linked kit plays");
		rig.md.pressKey("stop");

		// a dump of the pattern that plays is heard in the pass that plays
		rig.send(ed::mdLoadPattern(40));
		rig.send(ed::mdAssignMachine(0, 16, ed::MdMachineInit::SynthesisEffectsRouting));
		rig.run(44100 * 3);
		rig.md.pressKey("play");
		check(db(rig.run(11025)) < -60, "an empty pattern is silent");
		auto p = rig.md.pattern(40);
		for(size_t i = 0; i < 16; ++i)
			p = ed::withTrig(p, 0, i, true);
		rig.send(ed::encodeMdPattern(p));
		check(db(rig.run(22050)) > -50, "live pattern edit");

		// a lock: the level of a locked VOL 0 step
		for(size_t i = 0; i < 16; ++i)
			p = *ed::withLock(p, 0, 17, i, 0);
		rig.send(ed::encodeMdPattern(p));
		rig.run(44100);
		check(db(rig.run(22050)) < -60, "a VOL lock is heard");
	}

	// FLTF locked to 100 on the second of four notes. The original moves the filter with the note, not before it: the locked note is heard for a moment
	// (OS 1.63: 8 dB under the first) and the one after it, whose filter comes back while it sounds, is a thump (21 dB over the first; 9 dB after a 30).
	void lockedFilter()
	{
		Rig rig;
		rig.send(ed::mdLoadPattern(40));
		rig.send(ed::mdAssignMachine(0, 1, ed::MdMachineInit::SynthesisEffectsRouting));	// GND-SIN
		rig.run(11008);
		auto p = mdNative::blankPattern(40);
		p.length = 16;
		p.trigs[0] = 0x1111;
		p = *ed::withLock(*ed::withLock(p, 0, 12, 4, 100), 0, 12, 12, 30);
		rig.send(ed::encodeMdPattern(p));
		rig.run(44032);
		std::vector<float> heard;
		rig.md.play();
		rig.run(44100 / 2 * 5 / 64 * 64, [&] { heard.insert(heard.end(), rig.l.begin(), rig.l.end()); }, 64);
		std::array<double, 5> peak{};
		for(size_t i = 0; i < heard.size(); ++i)
			peak[std::min<size_t>(i / 22050, 4)] = std::max(peak[std::min<size_t>(i / 22050, 4)], double{std::abs(heard[i])});
		for(auto& x : peak)
			x = db(x);
		std::printf("  the locked note %.1f dB, the one after it %.1f dB, after a lower lock %.1f dB\n", peak[1] - peak[0], peak[2] - peak[0], peak[4] - peak[0]);
		check(peak[1] - peak[0] > -14 && peak[1] - peak[0] < -3, "a locked filter closes with its note");
		check(peak[2] - peak[0] > 14, "the filter comes back while the next note sounds");
		check(peak[4] - peak[0] > 3, "after a lower lock as well");
	}

	// A pattern stopped in the middle of a pitch slide: the next note, played or of a pattern, has the kit's pitch again
	void slideCutOff()
	{
		Rig rig;
		rig.send(ed::mdLoadPattern(40));
		rig.send(ed::mdAssignMachine(0, 1, ed::MdMachineInit::SynthesisEffectsRouting));	// GND-SIN
		rig.run(11008);
		const auto crossings = [&]
		{
			std::vector<float> heard;
			rig.run(4416, {}, 64);
			rig.run(4416, [&] { heard.insert(heard.end(), rig.l.begin(), rig.l.end()); }, 64);
			int n = 0;
			for(size_t i = 1; i < heard.size(); ++i)
				n += heard[i - 1] < 0 && heard[i] >= 0;
			return n;
		};
		auto plain = mdNative::blankPattern(40);
		plain.length = 16;
		plain.trigs[0] = 0x1111;
		auto p = *ed::withLock(*ed::withLock(plain, 0, 0, 4, 100), 0, 0, 12, 30);
		p.slideEditAll = 1;
		p.slidePattern = 0xffff;
		p.position = p.kit = 41;	// with a kit of its own, the same one
		auto k = rig.md.workingKit();
		for(const uint8_t slot : {40, 41})
		{
			k.position = slot;
			rig.send(ed::encodeMdKit(k));
		}
		plain.kit = 40;
		rig.send(ed::encodeMdPattern(plain));
		rig.send(ed::encodeMdPattern(p));
		rig.md.play();
		const auto before = crossings();
		rig.md.stop();
		rig.run(44032);
		rig.send(ed::mdLoadPattern(41));
		rig.run(256);
		rig.md.play();
		rig.run(5512 * 5 / 64 * 64, {}, 64);	// from step 4 to 8 the pitch falls
		rig.md.stop();
		rig.run(44032);
		rig.send(ed::mdLoadPattern(40));
		rig.run(256);
		rig.md.play();
		const auto after = crossings();
		std::printf("  periods in 100 ms: %d, after the slide %d\n", before, after);
		check(before > 5 && std::abs(after - before) <= 1, "a slide that was cut off leaves the pitch alone");
	}

	// Live recording and chains as measured on OS 1.63 (P3-RESULT.md)
	void recording()
	{
		Rig rig;
		constexpr size_t step = 44100 / 8;	// a step at 120 BPM
		const auto pattern = [&]() -> const ed::MdPattern& { return rig.md.pattern(40); };
		const auto until = [&](const int _step, const size_t _more)
		{
			for(int i = 0; i < 4000 && rig.md.status().step == _step; ++i)
				rig.run(64, {}, 64);
			for(int i = 0; i < 4000 && rig.md.status().step != _step; ++i)
				rig.run(64, {}, 64);
			rig.run(_more / 64 * 64, {}, 64);
		};
		rig.send(ed::mdLoadPattern(40));
		rig.send(ed::mdAssignMachine(0, 16, ed::MdMachineInit::SynthesisEffectsRouting));
		rig.send(ed::mdAssignMachine(1, 16, ed::MdMachineInit::SynthesisEffectsRouting));
		rig.run(256);
		check(rig.md.pressKey("recordPlay"), "RECORD + PLAY");
		rig.run(64, {}, 64);
		check(rig.md.status().recording && rig.md.status().playing, "live recording plays");

		until(3, step / 4);
		rig.md.pressKey("trig1");
		check(pattern().trigs[0] == 1u << 3, "just after a step: that step");
		until(5, step * 3 / 4);
		rig.md.pressKey("trig1");
		check(pattern().trigs[0] == ((1u << 3) | (1u << 6)), "just before a step: the next one");
		until(9, step / 4);
		rig.send({0x90, 36, 100});	// the note of track 1
		rig.run(64, {}, 64);
		check(ed::hasTrig(pattern(), 0, 9), "a MIDI note is recorded");
		until(15, step * 3 / 4);
		rig.md.pressKey("trig2");
		check(pattern().trigs[1] == 1, "before the end: the first step");
		check(db(rig.run(step * 2)) > -50, "what is played is heard");

		// knobs: the lock lands on the track's next trig, not on one that has begun; CCs are not recorded
		rig.send(ed::mdSetStatus(ed::MdStatus::Track, 0));
		until(3, step / 2);
		const auto pitch = rig.md.workingKit().params[0][0];
		rig.md.turnKnob(0, 5);
		rig.send({0xb0, 17, 9});
		until(6, step / 4);
		check(rig.md.workingKit().params[0][0] == pitch + 5, "a knob turns the kit's value");
		check(!ed::lockValue(pattern(), 0, 0, 3) && ed::lockValue(pattern(), 0, 0, 6) == pitch + 5, "the lock is on the next trig");
		check(ed::usedLockRows(pattern()) == 1, "a CC is not recorded");
		rig.md.pressKey("page");
		check(rig.md.status().knobPage == 1, "the knobs' page");
		rig.md.turnKnob(4, -3);
		until(3, step / 4);
		check(ed::lockValue(pattern(), 0, 12, 9).has_value(), "a lock of the second page");

		// EXIT and a knob: that parameter's locks of the selected track
		rig.md.pressKey("page");
		rig.md.pressKey("page");
		check(rig.md.pressKey("hold:exit") && rig.md.pressKey("hold:knobA"), "keys are held");
		until(8, 0);
		rig.md.pressKey("release:knobA");
		rig.md.pressKey("release:exit");
		check(!ed::lockValue(pattern(), 0, 0, 6) && ed::lockValue(pattern(), 0, 12, 9) && ed::hasTrig(pattern(), 0, 6), "only that parameter's locks go");

		// EXIT and a TRIG key: the track's trigs, on the steps that play meanwhile
		until(4, 0);
		rig.md.pressKey("hold:exit");
		rig.md.pressKey("hold:trig1");
		until(8, 0);
		rig.md.pressKey("release:exit");
		rig.md.pressKey("release:trig1");
		until(4, 0);
		check(!ed::hasTrig(pattern(), 0, 6) && ed::hasTrig(pattern(), 0, 3) && pattern().trigs[1] == 1, "erase while playing");

		rig.md.pressKey("play");
		check(rig.md.status().playing && !rig.md.status().recording, "PLAY ends the recording, the pattern plays on");
		const auto before = pattern();
		rig.md.pressKey("trig3");
		check(pattern() == before, "not recording: a trig is only heard");
		rig.md.pressKey("recordPlay");
		rig.md.pressKey("stop");
		check(!rig.md.status().recording && !rig.md.status().playing, "STOP ends the recording");
	}

	// Every recorded trig sounds once: played before its step, it is not played again when the step begins.
	void recordedOnce()
	{
		Rig rig;
		rig.send(ed::mdLoadPattern(40));
		rig.send(ed::mdAssignMachine(0, 16, ed::MdMachineInit::SynthesisEffectsRouting));
		rig.send({0xb0, 17, 10});	// a short DEC
		rig.run(256);
		rig.md.pressKey("recordPlay");
		while(rig.md.status().step != 5)
			rig.run(64, {}, 64);
		rig.run(4096);
		rig.md.pressKey("trig1");
		check(ed::hasTrig(rig.md.pattern(40), 0, 6), "recorded on step 7");
		rig.run(2048);
		while(rig.md.status().step != 9)
			rig.run(64, {}, 64);
		// the second pass plays it from the pattern
		while(rig.md.status().step != 5)
			rig.run(64, {}, 64);
		const auto silent = db(rig.run(4096));
		const auto heard = db(rig.run(8192));
		check(heard > silent + 20, "the pattern plays it in the next pass, " + std::to_string(heard) + " after " + std::to_string(silent));
	}

	void chains()
	{
		Rig rig;
		for(const int i : {64, 65, 67, 3})
		{
			auto p = blankPattern(static_cast<uint8_t>(i));
			p.length = 4;
			rig.send(ed::encodeMdPattern(p));
		}
		rig.send(ed::mdLoadPattern(3));
		rig.run(256);
		std::string order;
		int last = -1;
		const auto watch = [&](const double _seconds)
		{
			rig.run(static_cast<size_t>(_seconds * 44100), [&]
			{
				const auto s = rig.md.status();
				if(s.step < 2 && s.pattern != last)
				{
					last = s.pattern;
					order += std::to_string(last) + " ";
				}
			}, 64);
		};
		rig.md.pressKey("play");
		watch(0.3);
		check(rig.md.pressKey("bankGroup") && rig.md.pressKey("chain:0:1,3,0"), "BANK and TRIG keys");
		check(rig.md.chain().length == 3, "a chain of three");
		watch(3.0);
		check(order == "3 65 67 64 65 67 64 ", "the chain plays from the pattern's end and loops: " + order);
		rig.md.pressKey("stop");
		check(rig.md.chain().length == 3, "STOP keeps the chain");
		// PLAY after a STOP goes on with the pattern behind the one that played
		for(const double seconds : {0.3, 0.7, 1.2, 0.1})
		{
			const auto stopped = rig.md.status().pattern;
			order.clear();
			last = -1;
			rig.md.pressKey("play");
			watch(1.4);
			const std::string round = "65 67 64 65 67 64 ";
			const auto want = round.substr(round.find(std::to_string(stopped)), 9);
			check(order.rfind(want, 0) == 0, "PLAY goes on in the chain from " + std::to_string(stopped) + ": " + order);
			rig.md.pressKey("stop");
			rig.md.pressKey("play");
			watch(seconds);
			rig.md.pressKey("stop");
		}
		rig.send(ed::mdLoadPattern(3));
		rig.run(256);
		check(rig.md.chain().length == 0 && rig.md.status().pattern == 3, "LOAD PATTERN ends it");
		rig.md.pressKey("chain:0:2");
		check(rig.md.chain().length == 0 && rig.md.status().pattern == 2, "one key is a pattern, banks A-D again");
	}

	// Asked for at any moment, a pattern change comes: at this end, or one pass later when the pattern's last tick has begun.
	// Until then the status names the pattern that plays, not the one that waits. Mutes meet the bar line too.
	void lastMoment()
	{
		constexpr double step = 44100.0 / 8;
		const auto kick = [](const uint8_t _slot, const std::vector<int>& _steps)
		{
			auto p = blankPattern(_slot);
			p.length = 16;
			for(const int s : _steps)
				p.trigs[0] |= 1ull << s;
			return ed::encodeMdPattern(p);
		};
		// plays pattern 3 until _before frames ahead of its second pass
		const auto played = [&](Rig& _rig, const std::vector<int>& _steps, const double _before)
		{
			_rig.send(kick(3, _steps));
			_rig.send(kick(4, _steps));
			_rig.send(ed::mdSetTempo(120 * 24));
			_rig.send(ed::mdLoadPattern(3));
			_rig.run(256);
			_rig.md.pressKey("play");
			for(size_t steps = 0; steps < 16; steps += _rig.md.status().step == 15 ? 16 : 0)
				_rig.run(64, {}, 64);
			_rig.run(static_cast<size_t>((step - _before) / 64) * 64, {}, 64);
		};
		for(const double before : {5000.0, 2500.0, 1300.0, 440.0, 200.0, 70.0})
		{
			Rig rig;
			played(rig, {}, before);
			rig.send(ed::mdLoadPattern(4));
			std::vector<int> shown;
			size_t frames = 0, changed = 0;
			rig.run(static_cast<size_t>(step * 40), [&]
			{
				frames += 64;
				if(const auto s = rig.md.status(); shown.empty() || shown.back() != s.pattern)
				{
					shown.push_back(s.pattern);
					changed = frames;
				}
			}, 64);
			const bool soon = changed < static_cast<size_t>(step * 2);
			check(shown.back() == 4 && shown.size() <= 2, "the change comes and is shown once, " + std::to_string(before));
			check(soon == (before > 1200), "in time for this end until its last tick, " + std::to_string(before));
		}
		for(const double before : {5000.0, 2500.0, 500.0})
		{
			Rig rig;
			played(rig, {0}, step);
			rig.send({0xb0, 12, 1});
			rig.run(static_cast<size_t>((step - before) / 64) * 64, {}, 64);
			rig.send({0xb0, 12, 0});
			rig.run(static_cast<size_t>(before), {}, 64);
			check(db(rig.run(4096)) > -50, "a track unmuted in the last step is heard on the one, " + std::to_string(before));
		}
		// a song row's mutes hold for its first step, and end before the next row's
		Rig rig;
		rig.send(ed::mdSetTempo(120 * 24));
		rig.send(kick(3, {0}));
		ed::MdSong s;
		s.position = 2;
		s.rows.clear();
		for(const int mutes : {0, 1, 0, -1})
		{
			ed::MdSongRow r;
			r.pattern = mutes < 0 ? ed::MdSongRow::g_endRow : uint8_t(3);
			r.end = mutes < 0 ? 0 : 16;
			r.mutes = static_cast<uint16_t>(std::max(mutes, 0));
			s.rows.push_back(r);
		}
		rig.send(ed::encodeMdSong(s));
		rig.send(ed::mdLoadSong(2));
		rig.send(ed::mdSetStatus(ed::MdStatus::SequencerMode, 1));
		rig.run(4096);
		rig.md.pressKey("play");
		std::string heard;
		size_t frames = 0;
		const auto until = [&](const double _step)
		{
			const auto count = static_cast<size_t>(_step * step / 64) * 64 - frames;
			frames += count;
			return db(rig.run(count, {}, 64));
		};
		for(int row = 0; row < 3; ++row)
		{
			until(row * 16 - (row ? 0.5 : 0));
			heard += until(row * 16 + 1.5) > -50 ? '1' : '0';
		}
		check(heard == "101", "a row's mutes are its own, from its first step: " + heard);
	}

	// While it plays: a song that is edited plays on as it is now, and SONG mode begins at the pattern's end.
	void songChanges()
	{
		constexpr size_t step = 44100 / 8;
		Rig rig;
		rig.send(ed::mdSetTempo(120 * 24));
		for(uint8_t i = 0; i < 6; ++i)
			rig.send(ed::encodeMdPattern(blankPattern(static_cast<uint8_t>(60 + i))));
		const auto send = [&](const std::vector<std::vector<int>>& _rows)	// pattern, repeats, target
		{
			ed::MdSong s;
			s.position = 2;
			s.rows.clear();
			for(const auto& v : _rows)
			{
				ed::MdSongRow r;
				r.pattern = static_cast<uint8_t>(v[0]);
				r.repeats = static_cast<uint8_t>(v[1]);
				r.target = static_cast<uint8_t>(v[2]);
				r.end = 4;
				s.rows.push_back(r);
			}
			s.rows.push_back({});
			rig.send(ed::encodeMdSong(s));
		};
		std::string order;
		int last = -1, lastStep = -1;
		const auto play = [&](const double _steps)		// the patterns from their first step, a pass each
		{
			rig.run(static_cast<size_t>(_steps * step), [&]
			{
				const auto s = rig.md.status();
				if(!s.playing || (s.step == lastStep && s.pattern == last))
					return;
				if(s.step == 0)
					order += std::to_string(s.pattern - 60);
				last = s.pattern;
				lastStep = s.step;
			}, 64);
		};
		const auto start = [&](const std::vector<std::vector<int>>& _rows)
		{
			rig.md.pressKey("stop");
			rig.md.pressKey("stop");
			send(_rows);
			rig.send(ed::mdLoadSong(2));
			rig.send(ed::mdSetStatus(ed::MdStatus::SequencerMode, 1));
			rig.run(256);
			order.clear();
			last = lastStep = -1;
			rig.md.pressKey("play");
		};
		const auto is = [&](const std::string& _order, const std::string& _what) { check(order == _order, _what + ": " + order); };
		constexpr int loop = ed::MdSongRow::g_loopRow;
		start({{60, 0, 0}, {61, 0, 0}});
		play(6);
		send({{60, 0, 0}, {61, 0, 0}, {62, 0, 0}});
		play(10);
		is("012", "a row added behind the last one while that plays");
		check(!rig.md.status().playing, "then the song ends");
		start({{60, 0, 0}, {61, 0, 0}, {62, 0, 0}});
		play(6);
		send({{63, 0, 0}, {60, 0, 0}, {61, 0, 0}, {62, 0, 0}});
		play(10);
		is("012", "a row put in before the one that plays");
		start({{60, 0, 0}, {61, 0, 0}, {62, 0, 0}});
		play(2);
		send({{60, 0, 0}, {62, 0, 0}});
		play(10);
		is("02", "the next row taken out");
		start({{60, 0, 0}, {61, 0, 0}, {62, 0, 0}});
		play(6);
		send({{60, 0, 0}, {62, 0, 0}});
		play(8);
		is("012", "the row that plays taken out: it ends, the next one follows");
		start({{60, 0, 0}, {61, 0, 0}});
		play(2);
		send({{60, 2, 0}, {61, 0, 0}});
		play(16);
		is("0001", "more passes of the row that plays");
		start({{60, 0, 0}, {61, 0, 0}, {loop, 1, 1}, {62, 0, 0}});
		play(6);
		send({{63, 0, 0}, {60, 0, 0}, {61, 0, 0}, {loop, 1, 2}, {62, 0, 0}});
		play(16);
		is("0112", "a loop keeps its count");

		// SONG mode while a pattern plays
		rig.md.pressKey("stop");
		rig.md.pressKey("stop");
		send({{61, 0, 0}, {62, 0, 0}});
		rig.send(ed::mdSetStatus(ed::MdStatus::SequencerMode, 0));
		rig.send(ed::mdLoadPattern(65));
		rig.run(256);
		order.clear();
		last = lastStep = -1;
		rig.md.pressKey("play");
		play(10);
		rig.send(ed::mdSetStatus(ed::MdStatus::SequencerMode, 1));
		play(3);
		check(rig.md.status().pattern == 65 && rig.md.status().step > 10 && rig.statusOf(ed::MdStatus::SequencerMode) == 1, "the pattern plays to its end");
		play(4);
		is("51", "then the first row");
		rig.send(ed::mdSetStatus(ed::MdStatus::SequencerMode, 0));
		play(18);
		check(rig.md.status().playing && order.back() == '1', "off again: the pattern of the row plays on, " + order);
	}

	// A solo beside the mutes: a song row's mutes don't bring the other tracks back, not even for its first step
	void solos()
	{
		const auto prepare = [](Rig& _rig)
		{
			auto k = blankKit(9);
			for(const size_t t : {0, 1})
			{
				const auto start = ed::mdMachineStart(16);	// TRX-BD
				k.models[t] = 16;
				std::copy(start.begin(), start.end(), k.params[t].begin());
			}
			_rig.send(ed::encodeMdKit(k));
			ed::MdSong s;
			s.position = 2;
			s.rows.clear();
			for(uint8_t i = 0; i < 3; ++i)
			{
				auto p = blankPattern(static_cast<uint8_t>(60 + i));
				p.length = 16;
				p.kit = 9;
				p.trigs[0] = p.trigs[1] = 3;
				_rig.send(ed::encodeMdPattern(p));
				ed::MdSongRow r;
				r.pattern = static_cast<uint8_t>(60 + i);
				r.mutes = i == 1 ? 1 : i == 2 ? 4 : 0;	// the second row mutes the track that is soloed
				s.rows.push_back(r);
			}
			s.rows.emplace_back();	// END
			_rig.send(ed::encodeMdSong(s));
			_rig.send(ed::mdLoadKit(9));
			_rig.send(ed::mdLoadSong(2));
			_rig.send(ed::mdSetStatus(ed::MdStatus::SequencerMode, 1));
			_rig.run(44100);
		};
		using Heard = std::array<std::array<bool, 2>, 3>;	// in each row: T1, T2
		const auto play = [&](Rig& _rig, const std::function<void(int _row)>& _each = {})
		{
			Heard heard{};
			_rig.md.pressKey("play");
			_rig.run(64, {}, 64);
			_rig.md.takeTrackPeaks();
			_rig.run(44100 * 7, [&]
			{
				const auto s = _rig.md.status();
				const auto peaks = _rig.md.takeTrackPeaks();
				if(!s.playing || s.songRow < 0 || s.songRow > 2)
					return;
				if(s.step < 12)		// a block's peaks come one later, and the sounds of the row before are over by then
					for(size_t t = 0; t < 2; ++t)
						heard[static_cast<size_t>(s.songRow)][t] = heard[static_cast<size_t>(s.songRow)][t] || peaks[t] > 0.001f;
				if(_each)
					_each(s.songRow);
			}, 64);
			return heard;
		};
		{
			Rig rig;
			prepare(rig);
			check(play(rig) == Heard{{{true, true}, {false, true}, {true, true}}}, "without a solo each row has its own mutes");
			rig.send(ed::mdOwnSolo({true, 1, 0}));
			bool own = true;
			check(play(rig, [&](const int _row) { own = own && rig.md.status().mutes == (_row == 1 ? 1u : _row == 2 ? 4u : 0u); })
				== Heard{{{true, false}, {true, false}, {true, false}}}, "a solo of T1 stays from row to row");
			check(own, "the mutes stay the rows'");
			// let go while the next row is ready: that row has its own mutes
			bool letGo = false;
			check(play(rig, [&](const int _row)
			{
				if(_row != 0 || letGo || rig.md.status().step != 14)
					return;
				rig.send(ed::mdOwnSolo({false, 0, 0}));
				letGo = true;
			}) == Heard{{{true, false}, {false, true}, {true, true}}}, "let go, the next row has its own mutes");
			// and one that begins there
			bool begun = false;
			check(play(rig, [&](const int _row)
			{
				if(_row != 0 || begun || rig.md.status().step != 14)
					return;
				rig.send(ed::mdOwnSolo({true, 1, 0}));
				begun = true;
			}) == Heard{{{true, true}, {true, false}, {true, false}}}, "a solo that begins on a row's last steps");
			rig.send(ed::mdOwnSolo({true, 0, 0}));
			check(play(rig) == Heard{}, "a solo on the other machine: silent");
			rig.md.pressKey("stop");
			rig.md.pressKey("stop");
			// a project of an editor that muted for its solo: the person's mutes come back, then only the solo counts
			rig.send(ed::mdOwnSolo({false, 0, 0}));
			rig.send(ed::mdOwnSolo({true, 2, 8}));
			rig.run(256);
			check(rig.md.status().mutes == 8, "the mutes a solo begins with");
			rig.send(ed::mdOwnSolo({true, 3, 16}));
			rig.run(256);
			check(rig.md.status().mutes == 8, "and no others while it holds");
			std::vector<uint8_t> state;
			rig.md.getState(state);
			Rig opened;
			opened.md.setState(state.data(), state.size());
			opened.run(44100);
			check(play(opened)[1] == std::array<bool, 2>{true, true}, "a project keeps the solo");
			rig.send(ed::mdOwnSolo({false, 0, 0}));
			rig.run(256);
			state.clear();
			rig.md.getState(state);
			opened.md.setState(state.data(), state.size());
			opened.run(44100);
			check(play(opened)[1] == std::array<bool, 2>{false, true}, "one without a solo ends it");
		}
	}

	void song()
	{
		Rig rig;
		for(uint8_t i = 0; i < 3; ++i)
		{
			auto p = blankPattern(static_cast<uint8_t>(60 + i));
			p.kit = i;
			rig.send(ed::encodeMdPattern(p));
		}
		ed::MdSong s;
		s.position = 2;
		s.rows.clear();
		const auto row = [&](const uint8_t _pattern, const uint8_t _repeats, const uint8_t _start, const uint8_t _end, const uint8_t _target = 0)
		{
			ed::MdSongRow r;
			r.pattern = _pattern;
			r.repeats = _repeats;
			r.start = _start;
			r.end = _end;
			r.target = _target;
			s.rows.push_back(r);
		};
		row(60, 0, 0, 8);
		row(61, 1, 4, 8);
		s.rows.back().mutes = 5;
		s.rows.back().tempo = 150 * 24;
		row(ed::MdSongRow::g_loopRow, 1, 0, 0, 1);
		row(62, 0, 0, 16);
		row(ed::MdSongRow::g_endRow, 0, 0, 0);
		rig.send(ed::encodeMdSong(s));
		rig.send(ed::mdLoadSong(2));
		rig.send(ed::mdSetStatus(ed::MdStatus::SequencerMode, 1));
		rig.run(256);
		check(rig.statusOf(ed::MdStatus::SequencerMode) == 1 && rig.statusOf(ed::MdStatus::Song) == 2, "song mode");
		// the pattern played before the song: its passes are not the first row's
		rig.send(ed::mdSetStatus(ed::MdStatus::SequencerMode, 0));
		rig.run(256);
		rig.md.pressKey("play");
		rig.run(44100 * 10);
		rig.md.pressKey("stop");
		rig.run(4096);
		rig.md.pressKey("stop");
		rig.send(ed::mdSetStatus(ed::MdStatus::SequencerMode, 1));
		rig.run(4096);
		rig.md.pressKey("play");
		std::string rows;
		int last = -1;
		size_t count = 0;
		int previous = -1;
		rig.run(44100 * 10, [&]
		{
			const auto t = rig.md.status();
			if(!t.playing)
				return;
			if(t.step != previous)
			{
				++count;
				previous = t.step;
			}
			if(t.songRow != last)
			{
				rows += std::to_string(t.songRow);
				last = t.songRow;
			}
			if(t.songRow == 1)
				check(t.mutes == 5 && t.step >= 4 && t.step < 8, "row 2: its mutes and its steps, " + std::to_string(t.step));
		});
		check(rows == "013", "the rows play in order, " + rows);
		check(count == 8 + 4 * 4 + 16, "every pass plays, " + std::to_string(count));
		check(!rig.md.status().playing, "the song ends");

		// the song position: row 2, second play, step 3 of the four
		rig.send({0xf2, 14, 0});
		rig.send({0xfb});
		rig.run(1024);
		const auto t = rig.md.status();
		check(t.playing && t.songRow == 1 && t.step == 6, "song position, row " + std::to_string(t.songRow) + " step " + std::to_string(t.step));
	}

	void clock()
	{
		Rig rig;
		auto g = rig.md.global();
		g.syncFlags |= ed::mdGlobalBits::g_tempoInExternal;
		rig.send(ed::encodeMdGlobal(g));
		rig.send(ed::mdSetActiveGlobal(0));
		rig.send({0xfa});
		rig.run(4096);
		check(!rig.md.status().playing, "Start waits for the clock");
		// 137 BPM for 64 steps
		const double tick = 44100.0 * 60.0 / (137.0 * 24.0);
		double at = 0;
		uint64_t frame = 0;
		int steps = 0, last = -1;
		std::vector<float> l(256), r(256);
		float* o[Machinedrum::g_outputs]{l.data(), r.data()};
		const uint8_t f8 = 0xf8;
		int ticks = 0;
		double worst = 0;
		while(ticks < 64 * 6)
		{
			while(at < static_cast<double>(frame + 256))
			{
				rig.md.receive(&f8, 1, static_cast<uint32_t>(at - static_cast<double>(frame)));
				at += tick;
				++ticks;
			}
			rig.md.render(nullptr, o, 256);
			frame += 256;
			const auto s = rig.md.status();
			if(s.step != last)
			{
				++steps;
				last = s.step;
				if(steps > 17)
					worst = std::max(worst, std::abs(static_cast<double>(frame) - (steps - 1) * 6 * tick));
			}
		}
		check(std::abs(steps - 64) <= 1, "64 steps on the host's clock, " + std::to_string(steps));
		std::printf("  the step is at most %.0f frames from the clock's (blocks of 256)\n", worst);
		check(worst < 700, "the sequencer keeps to the clock");
	}

	void stateAndSamples()
	{
		Rig a;
		std::vector<int16_t> pcm(4000);
		for(size_t i = 0; i < pcm.size(); ++i)
			pcm[i] = static_cast<int16_t>(12000 * std::sin(static_cast<double>(i) * 0.05));
		const auto dump = ed::mdSdsDump(4, pcm, 22050, "TONE");
		a.send(dump->header);
		a.send(dump->name);
		for(const auto& p : dump->packets)
			a.send(p);
		a.run(4096);
		size_t acks = 0;
		for(const auto& m : a.out)
			if(const auto r = ed::parseSdsReply(m); r && r->first == ed::SdsReply::Ack)
				++acks;
		check(acks == dump->packets.size() + 1, "each SDS packet is acknowledged");
		const auto slot = a.md.samples()->rom[4];
		check(!slot.empty && slot.name == "TONE" && slot.pcm && *slot.pcm == pcm, "the sample is in its slot, sample for sample");

		a.send(ed::mdAssignMachine(2, *ed::mdMachineModel("ROM-05"), ed::MdMachineInit::SynthesisEffectsRouting));
		a.send(ed::mdSetTempo(140 * 24));
		a.run(44100);
		a.md.trig(2);
		check(db(a.run(8192)) > -50, "ROM-05 plays it");
		a.send(ed::mdLoadPattern(2));
		a.run(256);
		a.send({0xb0, 20, 9});
		a.run(256);

		std::vector<uint8_t> state{1, 2, 3};
		a.md.getState(state);
		std::printf("  the state is %zu bytes\n", state.size());
		{
			std::vector<uint8_t> parts{1, 2, 3};
			for(size_t i = 0; i < a.md.stateParts(); ++i)
				a.md.getStatePart(i, parts);
			check(parts == state, "the state in parts is the whole");
		}
		Rig b;
		check(!b.md.setState(state.data(), state.size()), "another block is refused");
		check(!b.md.setState(state.data() + 3, state.size() - 4), "a cut block is refused");
		check(b.md.setState(state.data() + 3, state.size() - 3), "the state is taken");
		check(b.md.workingKit() == a.md.workingKit() && b.md.status().pattern == 2, "the unsaved kit and the pattern come back");
		check(*b.md.samples()->rom[4].pcm == pcm, "the samples come back");
		std::vector<uint8_t> again;
		b.md.getState(again);
		check(std::equal(again.begin(), again.end(), state.begin() + 3, state.end()), "the state saved again is the same");
	}

	void ramTakes()
	{
		Rig a;
		const auto take = [&](const int _calls) { for(int i = 0; i < _calls; ++i) { a.run(735); a.md.readRam(); } };
		a.md.readRam();
		check(a.md.samples()->ramReadable && a.md.samples()->ram.size() == 4 && a.md.samples()->ram[0].empty, "RAM: readable, nothing recorded");
		a.send(ed::mdAssignMachine(0, *ed::mdMachineModel("TRX-BD"), ed::MdMachineInit::SynthesisEffectsRouting));
		a.send(ed::mdAssignMachine(1, *ed::mdMachineModel("RAM-R1"), ed::MdMachineInit::SynthesisEffectsRouting));
		a.send(ed::mdAssignMachine(2, *ed::mdMachineModel("RAM-P1"), ed::MdMachineInit::SynthesisEffectsRouting));
		for(const auto& [k, v] : {std::pair<uint8_t, uint8_t>{40, 64}, {46, 64}})	// MLEV, LEN
			a.send({0xb0, k, v});
		a.run(4096);
		a.md.trig(1);
		a.md.trig(0);
		take(3);
		check(a.md.samples()->ram[0].empty, "  not shown while it records");
		take(900);
		const auto one = a.md.samples();
		const auto& r = one->ram[0];
		int top = 0;
		if(r.pcm)
			for(const int v : *r.pcm)
				top = std::max(top, std::abs(v));
		std::printf("  %u samples at %u Hz, top %d\n", r.length, r.rate, top);
		check(!r.empty && r.pcm && r.pcm->size() == r.length && r.length > 4000 && r.rate > 4000 && r.rate <= 44100 && top > 500, "  a take is there, and it has the drum");
		take(30);
		check(a.md.samples() == one, "  the same take isn't brought again");
		a.md.trig(1);
		take(900);
		const auto two = a.md.samples();
		check(two != one && two->ram[0].pcm != one->ram[0].pcm && two->rom[0].pcm == one->rom[0].pcm, "  another take of that length is");
		check(two->ram[1].empty, "  the other buffers stay empty");
		// a loop recorded again and again: each take when the next one starts
		for(int i = 0; i < 3; ++i)
		{
			a.md.trig(0);
			a.md.trig(1);
			take(40);
		}
		const auto loop = a.md.samples()->ram[0];
		std::printf("  a loop of 30720 samples: %u\n", loop.length);
		check(loop.length > 30300 && loop.length <= 30720, "  a take that the next one cuts off is there, with its end");
		a.run(4096);
		a.md.trig(2);
		a.md.reset();
		take(20);
		check(a.md.samples()->ram[0].empty == !a.md.samples()->ram[0].pcm, "  after a reset the list and the memory agree");
		std::printf("  after a reset: %s\n", a.md.samples()->ram[0].empty ? "empty" : "still there");
	}

	// a sample on no track, with values: the same as a track plays
	void playedSample()
	{
		std::vector<int16_t> pcm(22050);
		for(size_t i = 0; i < pcm.size(); ++i)
			pcm[i] = static_cast<int16_t>(12000 * std::sin(static_cast<double>(i) * 0.05));
		const auto played = [&](const int _slot, const std::array<uint8_t, 8>& _v) { return mdNative::Machinedrum::samplePlayed(pcm, 44100, _slot, _v); };
		const auto top = [](const std::vector<int16_t>& _x) { int t = 0; for(const int v : _x) t = std::max(t, std::abs(v)); return t; };
		const auto whole = played(30, {64, 127, 127, 0, 0, 127, 0, 0});
		std::printf("  whole: %zu samples, top %d\n", whole.size(), top(whole));
		check(std::abs(static_cast<int>(whole.size()) - 22050) < 800 && std::abs(top(whole) - 12000) < 600, "the whole sample, as loud as it is");
		const auto up = played(30, {96, 127, 127, 0, 0, 127, 0, 0}), half = played(30, {64, 127, 127, 0, 0, 64, 0, 0}), quarter = played(3, {64, 127, 127, 0, 0, 64, 0, 0}), off = played(30, {64, 30, 0, 0, 0, 127, 0, 0}), again = played(30, {64, 127, 127, 0, 0, 20, 127, 40});
		std::printf("  an octave up %zu, END 64 %zu and in ROM-04 %zu, DEC 30 %zu, endless retrigs %zu\n", up.size(), half.size(), quarter.size(), off.size(), again.size());
		check(std::abs(static_cast<int>(up.size()) - 11025) < 1600, "  PTCH 96: half as long");
		check(std::abs(static_cast<int>(half.size()) - 11025) < 900 && std::abs(static_cast<int>(quarter.size()) - 5512) < 900, "  END 64: a half, a quarter in the first 24 slots");
		check(off.size() < 15000 && off.size() > 1000, "  DEC 30: fades");
		check(again.size() > 400000 && again.size() <= 441000, "  retrigs without an end: ten seconds");
		const auto some = played(30, {64, 127, 127, 0, 0, 127, 47, 53});
		std::printf("  47 retrigs %zu\n", some.size());
		check(some.size() > 60000, "  retrigs: longer than the sample");
		const auto round = mdNative::Machinedrum::samplePlayed(pcm, 44100, 30, {80, 127, 127, 0, 0, 127, 0, 0}, std::pair(4000u, 22000u));
		check(round.size() > 430000 && top({round.end() - 100000, round.end() - 50000}) > 11000, "  a loop goes on: ten seconds");
		check(mdNative::Machinedrum::samplePlayed({}, 44100, 3, {}).empty(), "  nothing: nothing");
	}

	void blockSizes()
	{
		// the same audio however the host cuts it
		std::vector<float> reference;
		for(const size_t block : {64, 160, 512})
		{
			Rig rig;
			rig.md.pressKey("play");
			std::vector<float> all;
			rig.run(44160 * 2, [&] { all.insert(all.end(), rig.l.begin(), rig.l.end()); }, block);
			if(reference.empty())
				reference = all;
			const auto n = std::min(all.size(), reference.size());
			check(std::equal(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(n), reference.begin()), "blocks of " + std::to_string(block));
		}
	}

	// Stand-ins for the original recordings: silence where the test asks whether the recording is what plays.
	// How loud a RAM machine plays the mix it recorded at MLEV 64. The figure is the engine's own once the factory patterns that
	// resample the mix (51 to 64) had the ROM's level (mdEngineCompareTool, 2026-12-29); it was 6 dB less before.
	void resampling()
	{
		Rig rig;
		const auto set = [&](const uint8_t _track, const std::vector<uint8_t>& _values)
		{
			constexpr uint8_t first[]{16, 40, 72, 96};
			for(size_t i = 0; i < _values.size(); ++i)
				rig.send({static_cast<uint8_t>(0xb0 | (_track / 4)), static_cast<uint8_t>(first[_track % 4] + i), _values[i]});
		};
		rig.send(ed::mdAssignMachine(0, *ed::mdMachineModel("GND-SIN"), ed::MdMachineInit::SynthesisEffectsRouting));
		rig.send(ed::mdAssignMachine(12, *ed::mdMachineModel("RAM-R1"), ed::MdMachineInit::SynthesisEffectsRouting));
		rig.send(ed::mdAssignMachine(14, *ed::mdMachineModel("RAM-P1"), ed::MdMachineInit::SynthesisEffectsRouting));
		set(0, {64, 90, 0, 0});
		set(12, {64, 64, 0, 64, 0, 0, 64, 127});
		set(14, {64, 127, 127, 0, 0, 127, 0, 0});
		rig.run(4410);
		rig.md.trig(0);
		rig.md.trig(12);
		rig.run(2205);
		const auto direct = db(rig.run(8820));
		rig.run(441000);	// it dies away
		const auto rest = db(rig.run(4410));
		rig.md.trig(14);
		rig.run(2205);
		const auto played = db(rig.run(8820));
		std::printf("  the mix %.1f dB, then %.1f dB, its recording %.1f dB\n", direct, rest, played);
		check(rest < direct - 40 && std::abs(played - direct + 9.5) < 1,
			"the recording is 9.5 dB below the mix: " + std::to_string(direct - played));
	}

	// A finished recording costs no more than a track that is at rest: it was copied onto itself in every block.
	void recordingAtRest()
	{
		Rig rig;
		rig.send(ed::mdAssignMachine(0, *ed::mdMachineModel("RAM-R1"), ed::MdMachineInit::SynthesisEffectsRouting));
		rig.run(4410);
		const auto least = [&]	// the shortest of 20, so that another program on the computer does not count
		{
			double best = 1e9;
			for(int i = 0; i < 20; ++i)
			{
				const auto from = std::chrono::steady_clock::now();
				rig.run(4410);
				best = std::min(best, std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count());
			}
			return best;
		};
		const auto before = least();
		rig.md.trig(0);
		rig.run(44100 * 4);
		const auto after = least();
		std::printf("  0.1 s takes %.2f ms, after a recording %.2f ms\n", before * 1000, after * 1000);
		check(after < before * 2, "a recorder costs nothing after its recording");
	}

	// SONG chosen in a pause, with a song without a pattern row: PLAY has nothing to play.
	void songInAPause()
	{
		Rig rig;
		rig.run(1000);
		rig.md.play();
		rig.run(20000);
		rig.md.play();
		check(!rig.md.status().playing, "a pause");
		rig.send(ed::mdSetStatus(ed::MdStatus::SequencerMode, 1));
		rig.run(3000);
		rig.md.play();
		rig.run(20000);
		check(!rig.md.status().playing, "an empty song does not play after a pause");
	}

	void originalSamples()
	{
		if(FNA_ROM_TABLES)
		{
			std::puts("  this build plays the original tables: their samples come first");
			return;
		}
		static const std::vector<int32_t> silence(30000);
		static std::vector<int32_t> kick(5500);
		for(size_t i = 0; i < kick.size(); ++i)
			kick[i] = i % 100 < 50 ? 0x7000 << 8 : -(0x7000 << 8);
		static std::vector<int16_t> tone(8000);
		for(size_t i = 0; i < tone.size(); ++i)
			tone[i] = static_cast<int16_t>(12000 * std::sin(static_cast<double>(i) * 0.05));
		static fna::OriginalSamples samples;
		samples.e12[7] = {kick.data(), kick.size()};		// BD
		samples.e12[17] = {silence.data(), 5940};			// HT
		samples.e12[18] = {silence.data(), 100};			// LT: not its length, so not taken
		samples.piBd = {silence.data(), 1480};
		samples.piMl = {silence.data(), 2681};
		samples.romSlots[0] = {tone.data(), tone.size(), 22050, "TONE"};
		samples.romSlots[47] = {tone.data(), 4000, 44100, "LAST"};
		samples.romSlots[46] = {tone.data(), 4000, 44100, "LOOP", 1000, 3000};
		fna::setOriginalSamplesForTest(&samples);

		Rig rig;
		rig.send(ed::mdLoadKit(20));
		const auto level = [&](const char* const _name)
		{
			rig.send(ed::mdAssignMachine(0, *ed::mdMachineModel(_name), ed::MdMachineInit::SynthesisEffectsRouting));
			rig.run(22050);
			rig.md.trig(0);
			const auto x = db(rig.run(22050));
			std::printf("  %-8s %6.1f dB\n", _name, x);
			return x;
		};
		check(level("E12-BD") > -50, "E12-BD plays its recording");
		check(level("E12-HT") < -90, "E12-HT plays its recording");
		check(level("E12-LT") > -72, "a recording of another length is not taken");
		check(level("E12-SD") > -72, "a machine without a recording keeps the engine's sound");
		check(level("P-I-BD") < -90, "P-I-BD is excited by its recording");
		check(level("P-I-ML") < -90, "P-I-ML is excited by its recording");
		check(level("P-I-MT") > -72, "P-I-MT keeps the engine's sound");
		check(level("ROM-01") > -60 && level("ROM-48") > -60, "the ROM slots hold the factory's samples");
		check(level("ROM-02") < -90, "a slot without one is empty");
		const auto late = [&](Rig& _rig, const char* const _name)	// 0.5 s after the sample's end
		{
			_rig.send(ed::mdAssignMachine(0, *ed::mdMachineModel(_name), ed::MdMachineInit::SynthesisEffectsRouting));
			_rig.run(22050);
			_rig.md.trig(0);
			_rig.run(26000);
			return db(_rig.run(8192));
		};
		check(late(rig, "ROM-47") > -50, "a sample with a loop goes on after its end");
		check(late(rig, "ROM-48") < -90, "one without ends");
		check(rig.md.samples()->rom[46].loop && rig.md.samples()->rom[46].loop == std::pair(1000u, 3000u) && !rig.md.samples()->rom[47].loop, "the loop is listed");
		const auto& first = rig.md.samples()->rom[0];
		check(first.name == "TONE" && first.rate == 22050 && first.pcm && *first.pcm == tone, "ROM-01 is listed");

		// a project names them, and keeps what the user put in their place
		const std::vector<int16_t> own(2000, 1000);
		const auto dump = ed::mdSdsDump(47, own, 22050, "MINE");
		rig.send(dump->header);
		rig.send(dump->name);
		for(const auto& p : dump->packets)
			rig.send(p);
		rig.run(4096);
		// one with a loop from 500 on, as its header says
		auto loops = *ed::mdSdsDump(30, own, 44100, "GOON");
		loops.header[13] = 500 & 0x7f;
		loops.header[14] = 500 >> 7;
		loops.header[16] = 1499 & 0x7f;		// the last one that plays
		loops.header[17] = 1499 >> 7;
		loops.header[19] = 0;
		rig.send(loops.header);
		for(const auto& p : loops.packets)
			rig.send(p);
		rig.run(4096);
		std::vector<uint8_t> state;
		rig.md.getState(state);
		Rig back;
		check(back.md.setState(state.data(), state.size()), "the state is taken");
		const auto& rom = back.md.samples()->rom;
		check(rom[0].pcm && *rom[0].pcm == tone && rom[0].name == "TONE" && rom[0].rate == 22050, "the factory's sample comes back");
		check(rom[47].pcm && *rom[47].pcm == own && rom[47].name == "MINE", "the user's sample comes back in its place");
		check(!rom[47].loop && rom[30].loop && rom[30].loop == std::pair(500u, 1500u) && rom[46].loop, "and so does what loops");
		const std::array<uint8_t, 4> needle{static_cast<uint8_t>(tone[100] & 0xff), static_cast<uint8_t>((tone[100] >> 8) & 0xff),
			static_cast<uint8_t>(tone[101] & 0xff), static_cast<uint8_t>((tone[101] >> 8) & 0xff)};
		check(std::search(state.begin(), state.end(), needle.begin(), needle.end()) == state.end(), "a project holds no copy of the factory's samples");
	}
	// The sound sets of a new beat (nativeStarterSets.h): a kit for each machine, from the start content
	void starterSets()
	{
		mdNative::setOriginalContentForTest(nullptr);
		const auto sets = mdNative::starterSets();
		check(sets.size() >= 4, "sound sets for both machines");
		for(const auto& s : sets)
		{
			bool md = false, mm = false;
			for(const auto model : s.machinedrum.models)
				md |= model != 0;
			for(const auto t : s.monomachine.machines)
				mm |= t > 1;
			check(md && mm && !s.name.empty() && s.name.size() <= 9, ("the set " + s.name + " has machines on both").c_str());
		}
		// the original's: only the pairs that are there
		auto md = mdNative::blankKit(6);
		md.levels[2] = 33;
		ed::MmKit mm;
		mm.position = 40;
		mm.levels[1] = 44;
		const auto a = ed::encodeMdKit(md), b = ed::encodeMmKit(mm);
		mdNative::OriginalContent content;
		content.machinedrum = a.data();
		content.machinedrumSize = a.size();
		content.monomachine = b.data();
		content.monomachineSize = b.size();
		mdNative::setOriginalContentForTest(&content);
		const auto original = mdNative::starterSets();
		check(original.size() == 1 && original[0].name == "Club" && original[0].machinedrum.levels[2] == 33 && original[0].monomachine.levels[1] == 44,
			"the original's K07 and K41 are the set Club");
		mdNative::setOriginalContentForTest(nullptr);
	}

	// The finished sounds a track can take (nativeSounds.h)
	void sounds()
	{
		const auto kinds = [](const auto& _l) { std::map<std::string, int> n; for(const auto& s : _l.sounds) ++n[s.kind]; return n; };
		mdNative::setOriginalContentForTest(nullptr);
		{
			const auto md = mdNative::machinedrumSounds();
			const auto mm = mdNative::monomachineSounds();
			check(md.sounds.size() >= 40 && mm.sounds.size() >= 10, "sounds of both machines");
			auto n = kinds(md);
			check(n["kick"] >= 3 && n["snare"] >= 3 && n["hat"] >= 3 && n["clap"] >= 3 && n["tom"] && n["cymbal"] && n["perc"], "every kind of drum");
			check(kinds(mm).size() >= 2, "and kinds of synth");
			for(const auto& s : md.sounds)
				check(!s.name.empty() && !s.from.empty() && s.volume && s.machine.rfind("GND-EMPTY", 0) && md.kits[s.kit].models[s.track], "each with its name and its kit");
		}
		// the original's: K02 has two tracks that differ, one twice, an empty one, an input; K12's track 13 makes no sound by itself
		const auto put = [](ed::MdKit& _k, const size_t _t, const char* _machine, const uint8_t _level)
		{
			_k.models[_t] = ed::mdMachineModel(_machine).value_or(0);
			_k.levels[_t] = _level;
			_k.params[_t][17] = 100;
			_k.lfos[_t].track = static_cast<uint8_t>(_t);
		};
		auto a = mdNative::blankKit(1), b = mdNative::blankKit(11);
		put(a, 0, "EFM-BD", 100);
		put(a, 1, "TRX-CP", 100);
		put(a, 2, "TRX-CP", 100);
		put(a, 3, "INP-GA", 100);
		put(a, 4, "ROM-01", 100);
		a.lfos[1].track = 9;
		a.params[1][22] = 50;
		a.params[2][22] = 0;
		put(b, 12, "TRX-SD", 100);
		put(b, 0, "TRX-SD", 1);
		std::vector<uint8_t> all;
		for(const auto& k : {a, b})
		{
			const auto dump = ed::encodeMdKit(k);
			all.insert(all.end(), dump.begin(), dump.end());
		}
		mdNative::OriginalContent content;
		content.machinedrum = all.data();
		content.machinedrumSize = all.size();
		mdNative::setOriginalContentForTest(&content);
		const auto md = mdNative::machinedrumSounds();
		auto n = kinds(md);
		check(md.sounds.size() == 4 && n["kick"] == 1 && n["clap"] == 1 && n["snare"] == 1, "one of each sound; no empty track, no input, no silent one");
		check(md.sounds.size() == 4 && md.sounds[0].name == "FM bass drum" && md.sounds[0].volume == 100, "a usual one keeps its VOL");
		check(md.sounds.size() == 4 && md.sounds[3].volume < 100, "a track that was only quiet by its LEVEL is brought down to the others");
		check(md.sounds.size() == 4 && !md.kits[md.sounds[1].kit].params[1][22], "an LFO that moved another track stays behind");
		mdNative::setOriginalContentForTest(nullptr);
	}

	// The original's kits, patterns and songs in place of the starter's (nativeOriginalContent.h)
	void originalContent()
	{
		mdNative::setOriginalContentForTest(nullptr);
		const auto built = mdNative::originalContent();
		if(!built.machinedrum)
		{
			auto kit = mdNative::blankKit(0);
			kit.levels[2] = 33;
			auto pattern = mdNative::blankPattern(0);
			pattern.kit = 40;
			auto second = kit;
			second.position = 40;
			second.levels[2] = 44;
			ed::MdSong song;
			song.position = 3;
			song.rows.resize(1);
			song.rows[0].pattern = 5;
			std::vector<uint8_t> dumps;
			for(const auto& d : {ed::encodeMdKit(kit), ed::encodeMdKit(second), ed::encodeMdPattern(pattern), ed::encodeMdSong(song)})
				dumps.insert(dumps.end(), d.begin(), d.end());
			dumps.insert(dumps.begin(), 0xf7);	// what is no dump is left out
			dumps.push_back(0xf0);
			mdNative::OriginalContent content;
			content.machinedrum = dumps.data();
			content.machinedrumSize = dumps.size();
			mdNative::setOriginalContentForTest(&content);
			Rig rig;
			check(rig.md.workingKit().levels[2] == 44 && rig.md.pattern(0).kit == 40, "it starts with the original's first pattern and its kit");
			rig.send(ed::mdLoadKit(0));
			rig.run(256);
			check(rig.md.workingKit().levels[2] == 33, "the original's kits");
			const auto back = ed::decodeMdSong(rig.ask(ed::mdSongRequest(3)));
			check(back && !back->rows.empty() && back->rows[0].pattern == 5, "the original's songs");
			std::vector<uint8_t> state;
			rig.md.getState(state);
			mdNative::setOriginalContentForTest(&g_noContent);
			Rig other;
			check(other.md.setState(state.data(), state.size()) && other.md.workingKit().levels[2] == 33, "a project holds them: a build without them plays the same");
			return;
		}
		// this build's: every pattern with a trig is heard
		mdNative::setOriginalContentForTest(nullptr);
		Rig rig;
		size_t played = 0;
		for(size_t p = 0; p < Machinedrum::g_patterns; ++p)
		{
			const auto& pattern = rig.md.pattern(static_cast<uint8_t>(p));
			bool any = false;
			for(const auto t : pattern.trigs)
				any = any || t;
			if(!any)
				continue;
			rig.send(ed::mdLoadPattern(static_cast<uint8_t>(p)));
			rig.run(256);
			rig.md.play();
			const auto level = db(rig.run(44032 * 4));
			rig.md.stop();
			rig.md.stop();
			rig.run(4096);
			std::printf("  %3zu %-16.16s %6.1f dB\n", p + 1, reinterpret_cast<const char*>(rig.md.workingKit().name.data()), level);
			check(level > -60 && level < -3, "pattern " + std::to_string(p + 1) + " of the original is heard");
			++played;
		}
		std::printf("  %zu patterns\n", played);
		check(played > 0, "the original has patterns");
	}
}

int main(const int _argc, char** _argv)
{
	const std::string only = _argc > 1 ? _argv[1] : "";
	const std::pair<const char*, void (*)()> tests[] = {{"machines", machines}, {"protocol", protocol}, {"kitLinks", kitLinks}, {"lentKits", lentKits}, {"trackPeaks", trackPeaks}, {"trigs", trigs}, {"plays", plays}, {"lockedFilter", lockedFilter}, {"slideCutOff", slideCutOff}, {"recording", recording}, {"recordedOnce", recordedOnce}, {"chains", chains}, {"lastMoment", lastMoment}, {"songChanges", songChanges}, {"song", song}, {"solos", solos},
		{"clock", clock}, {"state", stateAndSamples}, {"ram", ramTakes}, {"played", playedSample}, {"blocks", blockSizes},
		{"resampling", resampling}, {"recordingAtRest", recordingAtRest}, {"songInAPause", songInAPause}, {"samples", originalSamples}, {"content", originalContent}, {"sets", starterSets}, {"sounds", sounds}};
	mdNative::setOriginalContentForTest(&g_noContent);
	for(const auto& [name, test] : tests)
	{
		if(!only.empty() && only != name)
			continue;
		if(only.empty() && test == originalSamples)
			continue;	// in a process of its own: the engine reads the recordings once
		std::printf("%s\n", name);
		test();
	}
	std::printf("nativeMachinedrumTest: %s\n", g_failures ? "FAIL" : "PASS");
	return g_failures ? 1 : 0;
}
