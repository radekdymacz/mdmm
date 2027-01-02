// The native Monomachine (nativeMonomachine.h) without a ROM: every machine sounds, the protocol the editor speaks is
// answered, patterns, notes, kits, songs and the MIDI tracks play, and the state comes back.

#include "nativeMonomachine.h"
#include "nativePresets.h"
#include "nativeWaves.h"

#include "nativeOriginalContent.h"

#include "fnaRecordings.h"
#include "fnaOriginalSamples.h"
#include "fnaRomTablesGate.h"

#include "elektronData/mmCommands.h"
#include "elektronData/mmVoices.h"
#include "elektronData/mmDump.h"
#include "elektronData/mmLayers.h"
#include "elektronData/mmMachines.h"
#include "elektronData/mmValidate.h"
#include "elektronData/mmWave.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <string>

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

	using Bytes = std::vector<uint8_t>;

	struct Rig
	{
		Monomachine mm;
		std::array<std::vector<float>, Monomachine::g_outputs> buffers;
		std::array<double, Monomachine::g_outputs> level{};		// of the last run
		std::vector<float> left;								// the last run's output A
		std::vector<std::pair<size_t, Bytes>> out;
		size_t frame = 0;

		Rig() { send(ed::mmSetTempo(120)); }	// the tests count at 120 BPM; the machine starts at 125
		void send(const Bytes& _m, const uint32_t _offset = 0) { mm.receive(_m.data(), _m.size(), _offset); }
		double run(const size_t _frames, const std::function<void()>& _each = {}, const size_t _block = 256)
		{
			level.fill(0);
			left.clear();
			for(auto& b : buffers)
				b.assign(_block, 0);
			for(size_t done = 0; done < _frames; done += _block)
			{
				float* o[Monomachine::g_outputs];
				for(size_t i = 0; i < buffers.size(); ++i)
					o[i] = buffers[i].data();
				mm.render(nullptr, o, _block);
				for(size_t c = 0; c < buffers.size(); ++c)
					for(const auto v : buffers[c])
					{
						check(std::isfinite(v), "finite audio");
						level[c] += v * v;
					}
				left.insert(left.end(), buffers[0].begin(), buffers[0].end());
				for(auto& m : mm.takeOutput())
					out.emplace_back(frame + m.offset, std::move(m.data));
				frame += _block;
				if(_each)
					_each();
			}
			for(auto& l : level)
				l = std::sqrt(l / static_cast<double>(_frames));
			return std::max(level[0], level[1]);
		}
		Bytes ask(const Bytes& _m)
		{
			out.clear();
			send(_m);
			run(256);
			for(const auto& [at, m] : out)
				if(m[0] == 0xf0)
					return m;
			return {};
		}
		int statusOf(const ed::MmStatus _s)
		{
			const auto v = ed::parseMmStatusResponse(ask(ed::mmStatusRequest(_s)));
			return v ? v->value : -1;
		}
		// one plain sine track, the rest silent
		ed::MmKit sine(const uint8_t _slot)
		{
			auto k = blankMonoKit(_slot);
			k.name[0] = 'S';
			for(auto& t : k.tracks)
				t.pages[1] = {0, 0, 127, 0, 64, 60, 64, 0};
			ed::mmSyncLayers(k);
			return k;
		}
		size_t count(const std::function<bool(const Bytes&)>& _is) const
		{
			return static_cast<size_t>(std::count_if(out.begin(), out.end(), [&](const auto& _m) { return _is(_m.second); }));
		}
	};

	double db(const double _x) { return 20.0 * std::log10(std::max(_x, 1e-9)); }

	// The level of one frequency in the last run (Goertzel), of its loudest.
	double tone(const std::vector<float>& _x, const double _note, const size_t _from, const size_t _count)
	{
		const double w = 2.0 * 3.14159265358979 * 440.0 * std::exp2((_note - 69.0) / 12.0) / 44100.0;
		double re = 0, im = 0;
		for(size_t i = 0; i < _count && _from + i < _x.size(); ++i)
		{
			const double hann = 0.5 - 0.5 * std::cos(2.0 * 3.14159265358979 * static_cast<double>(i) / static_cast<double>(_count));
			re += _x[_from + i] * hann * std::cos(w * static_cast<double>(i));
			im += _x[_from + i] * hann * std::sin(w * static_cast<double>(i));
		}
		return 4.0 * std::sqrt(re * re + im * im) / static_cast<double>(_count);
	}

	void machines()
	{
		Rig rig;
		rig.send(ed::mmLoadKit(40));
		for(const auto& m : ed::mmMachines())
		{
			if(m.own)
				continue;	// not on T1: recordings()
			// an effect hears a noise on the track before it
			rig.send(ed::mmAssignMachine(0, m.fx ? 2 : m.id, 1));
			rig.send(ed::mmSetRouting(0, m.fx ? 0 : 1, 0));
			rig.send(ed::mmAssignMachine(1, m.fx ? m.id : 0, 1));
			rig.send(ed::mmSetRouting(1, 1, 0));
			rig.run(22016);
			rig.send({0x91, 60, 100});
			rig.send({0x90, 60, 100});
			const auto level = db(rig.run(22016));
			rig.send({0x80, 60, 0});
			rig.send({0x81, 60, 0});
			std::printf("  %-11s %6.1f dB\n", m.name, level);
			check(m.id == 0 ? level < -90 : level > -60 && level < -6, std::string(m.name) + " sounds");
			check(rig.mm.workingKit().machines[m.fx ? 1 : 0] == m.id, std::string(m.name) + " is in the working kit");
		}
	}

	void protocol()
	{
		Rig rig;
		check(rig.statusOf(ed::MmStatus::Pattern) == 0 && rig.statusOf(ed::MmStatus::Kit) == 0, "status pattern and kit");
		const auto kit = ed::decodeMmKit(rig.ask(ed::mmKitRequest(2)));
		check(kit && kit->position == 2, "kit dump");
		const auto pattern = ed::decodeMmPattern(rig.ask(ed::mmPatternRequest(3)));
		check(pattern && pattern->position == 3 && pattern->kit == 3, "pattern dump");
		check(ed::decodeMmSong(rig.ask(ed::mmSongRequest(5))).has_value(), "song dump");
		check(ed::decodeMmGlobal(rig.ask(ed::mmGlobalRequest(7))).has_value(), "global dump");

		auto k = *kit;
		k.position = 0;
		k.levels[3] = 33;
		rig.send(ed::encodeMmKit(k));
		rig.run(256);
		check(rig.mm.status().dumps == 1, "a dump counts");
		check(rig.mm.workingKit().levels[3] != 33, "kit dump: the working kit stays");
		rig.send(ed::mmLoadKit(0));
		rig.run(256);
		check(rig.mm.workingKit().levels[3] == 33, "LOAD KIT");

		// CCs on track 5's channel: SYN 3, EFX 2, LFO3 SPD, the level, the mute
		for(const auto& cc : {std::pair{ed::mmParamCc(0, 2), 11}, {ed::mmParamCc(3, 1), 12}, {ed::mmParamCc(6, 5), 13}, {ed::g_mmLevelCc, 14}, {ed::g_mmMuteCc, 1}})
			rig.send({0xb4, cc.first, static_cast<uint8_t>(cc.second)});
		rig.run(256);
		const auto& t = rig.mm.workingKit().tracks[4];
		check(t.pages[0][2] == 11 && t.pages[3][1] == 12 && t.pages[6][5] == 13 && rig.mm.workingKit().levels[4] == 14, "kit CCs");
		check(rig.mm.status().mutes == 16, "mute CC");
		// NRPN on the base channel: the MIDI page's VEL, the multi envelope's REL of track 3
		for(const auto& [param, value] : {std::pair{0x39, 77}, {0x43, 55}})
			for(const auto& m : {Bytes{0xb0, 99, 2}, Bytes{0xb0, 98, static_cast<uint8_t>(param)}, Bytes{0xb0, 6, static_cast<uint8_t>(value)}})
				rig.send(m);
		rig.run(256);
		check(rig.mm.workingKit().tracks[2].midi[1] == 77 && rig.mm.workingKit().tracks[2].multiEnv[3] == 55, "NRPN");
		rig.send(ed::mmSaveKit(9));
		rig.run(256);
		check(rig.statusOf(ed::MmStatus::Kit) == 9 && ed::decodeMmKit(rig.ask(ed::mmKitRequest(9)))->tracks[4].pages[0][2] == 11, "SAVE KIT");
		check(ed::decodeMmPattern(rig.ask(ed::mmPatternRequest(0)))->kit == 9, "SAVE KIT links the pattern to it");
		rig.send(ed::mmSetKitName("HELLO"));
		rig.send(ed::mmSetRouting(2, 6, 4));
		rig.run(256);
		check(rig.mm.workingKit().name[0] == 'H' && ed::mmRoutingOutputs(rig.mm.workingKit().routing[2]) == 6, "kit name and routing");
		rig.send(ed::mmSetTempo(98.5));
		rig.run(256);
		check(rig.mm.status().tempo == 2364, "tempo");
		rig.send(ed::mmSetStatus(ed::MmStatus::SongMode, 1));
		rig.send(ed::mmSetStatus(ed::MmStatus::Poly, 1));
		check(rig.statusOf(ed::MmStatus::SongMode) == 1 && rig.statusOf(ed::MmStatus::Poly) == 1, "SET STATUS");
		rig.send(ed::mmSetActiveGlobal(4));
		check(rig.statusOf(ed::MmStatus::Global) == 4, "active global");
		rig.run(256);
		rig.send({0xf0, 0x00, 0x20, 0x3c, 0x03, 0x00, 0x67, 0x01, 0xf7});
		rig.run(256);
		check(rig.mm.status().badDumps == 1, "a broken dump is refused");
	}

	void plays()
	{
		Rig rig;
		auto k = rig.sine(20);
		rig.send(ed::encodeMmKit(k));
		auto p = blankMonoPattern(20);
		p.length = 16;
		const auto trig = [&](const size_t _t, const size_t _step, const uint8_t _note)
		{
			p.amp[_t] |= ed::mmStepBit(_step);
			p.pitch[_t] |= ed::mmStepBit(_step);
			p.notes[_t][_step] = _note;
		};
		// C5, its NOTE OFF two steps on; a trig without a note plays it again; G5 with a lock of the level (AMP VOL)
		trig(0, 0, 72);
		p.noteOff[0] = ed::mmStepBit(2) | ed::mmStepBit(6) | ed::mmStepBit(10);
		trig(0, 4, 0xff);
		trig(0, 8, 79);
		p.lockMasks[0][1] = 1 << 5;
		p.lockRowCount = 1;
		p.lockRows[0][8] = 20;
		rig.send(ed::encodeMmPattern(p));
		rig.send(ed::mmLoadPattern(20));
		rig.run(256);
		check(rig.mm.status().kit == 20, "LOAD PATTERN loads its kit");
		rig.mm.play();
		std::vector<int> steps;
		rig.run(88064, [&]
		{
			if(const int s = rig.mm.status().step; steps.empty() || steps.back() != s)
				steps.push_back(s);
		});
		bool order = steps.size() == 16 || steps.size() == 17;
		for(size_t i = 1; i < steps.size(); ++i)
			order = order && steps[i] == (steps[i - 1] + 1) % 16;
		check(order, "the steps are shown in order, " + std::to_string(steps.size()));
		constexpr size_t step = 5512;
		const auto note = [&](const double _n, const size_t _step) { return tone(rig.left, _n, _step * step + 1200, 8192); };
		check(note(72, 0) > 0.02 && note(79, 0) < 0.1 * note(72, 0), "a trig plays its note");
		check(rig.left.size() > 4 * step && tone(rig.left, 72, 3 * step, 4096) < 0.05 * note(72, 0), "a NOTE OFF ends it");
		check(note(72, 4) > 0.7 * note(72, 0), "a trig without a note plays the one before");
		check(note(79, 8) > 4 * note(72, 8), "another note");
		check(note(79, 8) < 0.6 * note(72, 0) && note(79, 8) > 0.0005, "a lock of the AMP page");
		std::printf("  C5 %.4f, after its NOTE OFF %.5f, again %.4f, G5 locked %.4f\n", note(72, 0), tone(rig.left, 72, 3 * step, 4096), note(72, 4), note(79, 8));

		// a note by hand after STOP has the track's own level, not the lock of the last step that played
		{
			Rig hand;
			hand.send(ed::encodeMmKit(k));
			auto q = p;
			q.lockRows[0].fill(0xff);
			q.lockRows[0][0] = 0;
			hand.send(ed::encodeMmPattern(q));
			hand.send(ed::mmLoadPattern(20));
			hand.run(8192);
			const auto key = [&]
			{
				hand.send({0x90, 72, 127});
				const auto level = hand.run(8192);
				hand.send({0x80, 72, 0});
				hand.run(44100);
				return level;
			};
			const auto before = key();
			hand.mm.play();
			const auto locked = hand.run(8192);
			hand.mm.stop();
			hand.run(44100);
			const auto after = key();
			hand.send(ed::mmOwn(ed::MmOwn::Hit, {0, 1, 5, 0}));
			const auto quiet = key(), again = key();
			check(quiet < 0.1 * before && again > 0.8 * before, "a note with values of its own, then the track's again, " + std::to_string(quiet) + ", " + std::to_string(again));
			check(before > 0.01 && locked < 0.1 * before, "a lock of VOL 0 silences its step");
			check(after > 0.8 * before && after < 1.25 * before, "a note after STOP is as loud as before, " + std::to_string(before) + ", " + std::to_string(after));
		}

		// a transpose of the pattern and the track, held to C major
		rig.mm.stop();
		p.patternTranspose = 3;
		p.transpose.track[0] = 2;
		rig.send(ed::encodeMmPattern(p));
		rig.run(22016);
		rig.mm.play();
		rig.run(22016);
		check(note(77, 0) > 0.02 && note(72, 0) < 0.1 * note(77, 0), "the transposes");
		rig.mm.stop();
		p.patternTranspose = p.transpose.track[0] = 0;

		// an arpeggio UP over two octaves, a note every step
		p.amp[0] = p.pitch[0] = ed::mmStepBit(0);
		p.noteOff[0] = 0;
		p.arp.mode[0] = 1;
		p.arp.playOjmp[0] = 1;
		p.arp.range[0] = 1;
		p.arp.speed[0] = 5;
		p.arp.length[0] = 16;
		p.chord[0] = ed::mmStepBit(0);
		p.chordNoteCount = 1;
		p.chordNotes[0] = ed::mmNoteEntryWord({0, 0, 76});
		rig.send(ed::encodeMmPattern(p));
		rig.run(22016);
		rig.mm.play();
		rig.run(44032);
		std::string run;
		for(size_t n = 0; n < 5; ++n)
		{
			int best = 0;
			double level = 0;
			for(int c = 60; c < 100; ++c)
				if(const auto v = tone(rig.left, c, n * step + 1200, 4096); v > level)
				{
					level = v;
					best = c;
				}
			run += std::to_string(best) + " ";
		}
		check(run == "72 76 84 88 72 ", "the arpeggiator: " + run);
		rig.mm.stop();

		// POLY: the chord sounds
		p.arp.mode[0] = 0;
		rig.send(ed::encodeMmPattern(p));
		rig.send(ed::mmSetStatus(ed::MmStatus::Poly, 1));
		rig.run(22016);
		rig.mm.play();
		rig.run(22016);
		check(note(72, 0) > 0.02 && note(76, 0) > 0.02, "POLY plays the chord");
		rig.mm.stop();
		rig.send(ed::mmSetStatus(ed::MmStatus::Poly, 0));
		rig.run(22016);
		rig.mm.play();
		rig.run(22016);
		check(note(72, 0) > 0.02 && note(76, 0) < 0.1 * note(72, 0), "one voice plays the base note");
	}

	// The LFOs run on through a kit change: two equal tracks, of which only the first drew random numbers in the kit before, play different random pitches
	// (demo patterns 50, 57 and 59 played such tracks in unison, too loud)
	void lfosOverKits()
	{
		const auto play = [](const size_t _heard, const bool _kitBefore)
		{
			Rig rig;
			constexpr std::array<uint8_t, 8> randomPitch{0, 127, 37, 121, 1, 0, 0, 100};	// PTCH 16 octaves, TRIG, random, speed 0
			auto first = rig.sine(20);
			for(size_t t = 0; t < 2; ++t)	// another machine than the second kit's
				first.machines[t] = 4;	// SWAVE-SAW
			first.tracks[0].pages[4] = randomPitch;
			auto second = rig.sine(21);
			second.tracks[0].pages[4] = second.tracks[1].pages[4] = randomPitch;
			ed::mmSetKitOutputs(second, 1 - _heard, 0);
			for(const auto* k : {&first, &second})
				rig.send(ed::encodeMmKit(*k));
			for(const uint8_t n : {uint8_t{20}, uint8_t{21}})
			{
				auto p = blankMonoPattern(n);
				p.kit = n;
				p.length = 16;
				for(size_t t = 0; t < 2; ++t)
					for(size_t step = 0; step < 16; step += 2)
					{
						p.amp[t] |= ed::mmStepBit(step);
						p.lfo[t] |= ed::mmStepBit(step);
						p.pitch[t] |= ed::mmStepBit(step);
						p.notes[t][step] = 72;
					}
				rig.send(ed::encodeMmPattern(p));
			}
			std::string run;
			for(const uint8_t n : {uint8_t{20}, uint8_t{21}})
			{
				if(n == 20 && !_kitBefore)
					continue;
				rig.send(ed::mmLoadPattern(n));
				rig.run(256);
				rig.mm.play();
				rig.run(77168);
				rig.mm.stop();
				if(n == 21)
					for(size_t trig = 0; trig < 6; ++trig)
					{
						int best = 0;
						double level = 0;
						for(int c = 36; c < 110; ++c)
							if(const auto v = tone(rig.left, c, trig * 11025 + 3000, 6000); v > level)
							{
								level = v;
								best = c;
							}
						run += std::to_string(best) + " ";
					}
			}
			return run;
		};
		const auto a = play(0, true), b = play(1, true), fresh = play(0, false), freshOther = play(1, false);
		check(fresh == freshOther, "two equal tracks draw the same pitches from the start: " + fresh + "and " + freshOther);
		check(a != b, "after another kit they draw different ones: " + a + "and " + b);
	}

	// TRIG POS with arpeggiators, as demo pattern 26 has them: the track behind plays its own one with the step's note
	void linkedArps()
	{
		const auto play = [](const uint8_t _firstMode, const uint8_t _secondMode, const bool _second)
		{
			Rig rig;
			auto k = rig.sine(20);
			k.trigPos[0] = 1;	// track 1 plays track 2 too
			ed::mmSetKitOutputs(k, _second ? 0 : 1, 0);	// only the other one is heard
			rig.send(ed::encodeMmKit(k));
			auto p = blankMonoPattern(20);
			p.length = 16;
			p.amp[0] = p.pitch[0] = ed::mmStepBit(0);
			p.notes[0][0] = 72;
			for(size_t t = 0; t < 2; ++t)
			{
				p.arp.mode[t] = t ? _secondMode : _firstMode;
				p.arp.speed[t] = 5;	// a note every step
				p.arp.trigs[t] = 7;
				p.arp.length[t] = t ? 3 : 2;
				p.arp.steps[t].fill(0x40);
			}
			p.arp.steps[0][1] = 0x45;	// track 1: 0 +5
			p.arp.steps[1][1] = 0x47;	// track 2: 0 +7 +12
			p.arp.steps[1][2] = 0x4c;
			rig.send(ed::encodeMmPattern(p));
			rig.send(ed::mmLoadPattern(20));
			rig.run(256);
			rig.mm.play();
			rig.run(44032);
			std::string run;
			for(size_t n = 0; n < 6; ++n)
			{
				int best = 0;
				double level = 0;
				for(int c = 60; c < 100; ++c)
					if(const auto v = tone(rig.left, c, n * 5512 + 1200, 4096); v > level)
					{
						level = v;
						best = c;
					}
				run += std::to_string(best) + " ";
			}
			return run;
		};
		constexpr uint8_t off = 0, key = 1, sid = 2;
		const auto is = [&](const std::string& _run, const std::string& _wanted, const std::string& _what)
		{
			check(_run == _wanted, _what + ": " + _run);
		};
		is(play(key, key, false), "72 77 72 77 72 77 ", "the first track's own arpeggiator");
		is(play(key, key, true), "72 79 84 72 79 84 ", "the track behind runs its own");
		is(play(off, key, true), "72 79 84 72 79 84 ", "and without one on the first track");
		is(play(key, off, true), "72 72 72 72 72 72 ", "without its own it plays the trig alone");
		is(play(sid, off, false), "72 72 72 72 72 72 ", "SID leaves one note alone");
	}

	// What a note's first 2 to 4 ms hold besides its own steady sine, against the sine: the original's filters run on between the notes, so nothing
	double besidesTheSine(const std::vector<float>& _x)
	{
		const auto from = static_cast<size_t>(std::find_if(_x.begin(), _x.end(), [](const float _v) { return std::abs(_v) > 1e-3f; }) - _x.begin());
		if(from + 4000 > _x.size())
			return 1;
		// the sine through frames 1800 to 4000, and how far a stretch is from it
		const auto distance = [&](const double _hz, const size_t _begin, const size_t _end)
		{
			const auto w = 2 * 3.14159265358979 * _hz / 44100;
			double ss = 0, cc = 0, sc = 0, xs = 0, xc = 0;
			for(size_t i = 1800; i < 4000; ++i)
			{
				const auto s = std::sin(w * static_cast<double>(i)), c = std::cos(w * static_cast<double>(i));
				ss += s * s; cc += c * c; sc += s * c; xs += _x[from + i] * s; xc += _x[from + i] * c;
			}
			const auto d = ss * cc - sc * sc, a = (xs * cc - xc * sc) / d, b = (xc * ss - xs * sc) / d;
			double sum = 0;
			for(size_t i = _begin; i < _end; ++i)
				sum += std::pow(_x[from + i] - a * std::sin(w * static_cast<double>(i)) - b * std::cos(w * static_cast<double>(i)), 2);
			return std::sqrt(sum / static_cast<double>(_end - _begin) / ((a * a + b * b) / 2));
		};
		auto best = 128.0;
		for(const auto step : {0.1, 0.002})
			for(auto hz = best - 40 * step, at = best; hz < at + 40 * step; hz += step)
				if(distance(hz, 1800, 4000) < distance(best, 1800, 4000))
					best = hz;
		return distance(best, 88, 176);
	}

	void noteStarts()
	{
		Rig rig;
		auto k = rig.sine(20);
		k.tracks[0].pages[1] = {0, 127, 127, 0, 64, 40, 64, 0};
		rig.send(ed::encodeMmKit(k));
		rig.send(ed::mmLoadKit(20));
		rig.run(22050);
		double worst = 0;
		for(size_t i = 0; i < 12; ++i)	// the first one sets the pitch
		{
			rig.send({0x90, 48, 100});
			rig.run(8192);
			if(i)
				worst = std::max(worst, besidesTheSine(rig.left));
			rig.send({0x80, 48, 0});
			rig.run(22016 + i * 1792);
		}
		std::printf("  besides the sine: %.4f\n", worst);
		check(worst < 0.02, "a note after a rest starts with its sine alone, " + std::to_string(worst));
		// a value turned while nothing sounds is there from the next note's first frame on: DIST 0 is silence
		rig.send({0xb0, ed::mmParamCc(1, 4), 0});
		rig.run(44032);
		rig.send({0x90, 48, 100});
		rig.run(8192);
		const auto peak = std::abs(*std::max_element(rig.left.begin(), rig.left.end(), [](const float _a, const float _b) { return std::abs(_a) < std::abs(_b); }));
		check(peak < 1e-3, "DIST 0 is silent from the start, " + std::to_string(peak));
		// a high-pass above the sine, at a resonance that rings for longer than 23 ms: nothing of it at the start (0.018 from the last 23 ms alone)
		k.tracks[0].pages[2] = {40, 50, 127, 60, 30, 60, 84, 90};
		rig.send(ed::encodeMmKit(k));
		rig.send(ed::mmLoadKit(20));
		rig.run(44032);
		auto ring = 0.0f;
		for(size_t i = 0; i < 6; ++i)
		{
			rig.send({0x90, 48, 100});
			rig.run(4096);
			for(const auto f : rig.left)
				ring = std::max(ring, std::abs(f));
			rig.send({0x80, 48, 0});
			rig.run(22016 + i * 1792);
		}
		std::printf("  high HPQ: %.5f\n", ring);
		check(ring < 5e-3, "a high HPQ does not ring at a note, " + std::to_string(ring));
	}

	// What the original's machines do whether or not anything plays, and what its sequencer sends them
	void originalBehaviour()
	{
		const auto kit = [](const uint8_t _slot)
		{
			auto k = blankMonoKit(_slot);
			for(auto& t : k.tracks)
				t.pages[1] = {0, 0, 127, 0, 64, 60, 64, 0};
			k.assignPage[0][8] = 2;	// VELOCITY to VOL
			k.assignDest[0][8] = 5;
			k.assignAdd[0][8] = -30;
			return k;
		};
		// the sequencer's trigs are velocity 100 to the kit's VELOCITY assigns
		{
			Rig rig;
			rig.send(ed::encodeMmKit(kit(20)));
			auto p = blankMonoPattern(20);
			p.length = 16;
			p.amp[0] = p.filter[0] = p.lfo[0] = p.pitch[0] = ed::mmStepBit(0);
			p.notes[0][0] = 60;
			rig.send(ed::encodeMmPattern(p));
			rig.send(ed::mmLoadPattern(20));
			rig.run(22050);
			std::array<double, 2> played{};
			for(size_t i = 0; i < 2; ++i)
			{
				rig.send({0x90, 60, static_cast<uint8_t>(i ? 127 : 100)});
				rig.run(4410);
				played[i] = db(rig.run(4410));
				rig.send({0x80, 60, 0});
				rig.run(44100);
			}
			rig.mm.play();
			rig.run(4410);
			const auto sequenced = db(rig.run(4410));
			check(played[0] > played[1] + 1, "VELOCITY moves VOL, 100: " + std::to_string(played[0]) + ", 127: " + std::to_string(played[1]));
			check(std::abs(sequenced - played[0]) < 0.3, "a trig is velocity 100: " + std::to_string(sequenced) + ", a note " + std::to_string(played[0]));
		}
		// the oscillators run on while the track is silent: a note opens them where they are
		{
			std::array<std::vector<float>, 2> first;
			for(size_t i = 0; i < 2; ++i)
			{
				Rig rig;
				rig.send(ed::encodeMmKit(kit(20)));
				rig.send(ed::mmLoadKit(20));
				rig.run(22016, {}, 64);
				rig.send({0x90, 60, 100});	// the machine starts with its first note
				rig.run(4416, {}, 64);
				rig.send({0x80, 60, 0});
				rig.run(44096 + i * 64, {}, 64);
				rig.send({0x90, 60, 100});
				rig.run(1024, {}, 64);
				first[i] = rig.left;
			}
			double apart = 0, peak = 0;
			for(size_t i = 0; i < first[0].size(); ++i)
			{
				apart = std::max(apart, std::abs(static_cast<double>(first[0][i]) - first[1][i]));
				peak = std::max(peak, std::abs(static_cast<double>(first[0][i])));
			}
			check(peak > 0 && apart > peak * 0.05, "the oscillators run while silent, " + std::to_string(apart) + " of " + std::to_string(peak));
		}
		// a track reaches the outputs as its own chain leaves it: in stereo and with all its treble
		for(const uint8_t pan : {0, 64, 127})
		{
			Rig rig;
			auto k = kit(20);
			k.machines[0] = 2;	// GND-NOIS
			k.tracks[0].pages[1][6] = pan;
			rig.send(ed::encodeMmKit(k));
			rig.send(ed::mmLoadKit(20));
			rig.send({0x90, 60, 100});
			rig.run(4410);
			rig.run(22050);
			const auto l = db(rig.level[0]), r = db(rig.level[1]);
			check(pan == 64 ? std::abs(l - r) < 0.5 : pan ? r > l + 40 : l > r + 40,
				"PAN " + std::to_string(pan) + ": left " + std::to_string(l) + " dB, right " + std::to_string(r));
			if(pan != 64)
				continue;
			double all = 0, steps = 0;	// treble: the power of the step from sample to sample
			for(size_t i = 1; i < rig.left.size(); ++i)
			{
				all += std::pow(rig.left[i], 2);
				steps += std::pow(rig.left[i] - rig.left[i - 1], 2);
			}
			check(steps > 1.25 * all, "the noise keeps its treble: " + std::to_string(steps / all) + ", 1.38 in its own chain");
		}
		{
			Rig rig;
			auto k = kit(20);
			k.machines[0] = 14;	// SWAVE-ENS
			k.tracks[0].pages[0] = {64, 64, 64, 64, 64, 64, 64, 64};
			rig.send(ed::encodeMmKit(k));
			rig.send(ed::mmLoadKit(20));
			rig.send({0x90, 60, 100});
			rig.run(4410);
			double side = 0;
			const auto all = rig.run(22016, [&]
			{
				for(size_t i = 0; i < rig.buffers[0].size(); ++i)
					side += std::pow(rig.buffers[0][i] - rig.buffers[1][i], 2) / 4;
			});
			side = std::sqrt(side / 22016);
			check(side > all * 0.05, "SWAVE-ENS is stereo, sides " + std::to_string(db(side)) + " dB of " + std::to_string(db(all)));
		}
		// an effect machine hears its track at that track's LEVEL, from the kit and from the fader
		{
			std::array<double, 3> heard{};
			for(size_t i = 0; i < 3; ++i)
			{
				Rig rig;
				auto k = kit(20);
				k.machines[1] = 12;		// FX-THRU, on the track before it
				k.tracks[1].pages[0][7] = 64;
				k.levels[0] = i == 1 ? 64 : 127;
				ed::mmSetKitOutputs(k, 0, 0);
				ed::mmSetKitOutputs(k, 1, 1);
				ed::mmSetKitInput(k, 1, 0);
				rig.send(ed::encodeMmKit(k));
				rig.send(ed::mmLoadKit(20));
				if(i == 2)
					rig.send({0xb0, ed::g_mmLevelCc, 64});
				rig.send({0x91, 60, 100});
				rig.send({0x90, 60, 100});
				rig.run(8192);
				heard[i] = db(rig.run(22016));
			}
			for(size_t i = 1; i < 3; ++i)
				check(heard[0] > -60 && std::abs(heard[0] - heard[i] - 12.04) < 0.3, "the effect hears LEVEL 64 " + std::to_string(heard[0] - heard[i]) + " dB below 127");
		}
		// SID-6581, MSRC PRCH: the oscillator that syncs it has the pitch of the track before
		{
			std::array<std::vector<float>, 2> second;
			for(size_t i = 0; i < 2; ++i)
			{
				Rig rig;
				auto k = kit(20);
				k.tracks[0].pages[1][5] = 0;	// track 1 is not heard
				k.machines[1] = 3;
				k.tracks[1].pages[0] = {0, 0, 96, 0, 80, 96, 64, 64};
				rig.send(ed::encodeMmKit(k));
				rig.send(ed::mmLoadKit(20));
				rig.send({0x90, static_cast<uint8_t>(i ? 55 : 36), 100});
				rig.send({0x91, 60, 100});
				rig.run(8192);
				second[i] = rig.left;
			}
			double apart = 0, all = 0;
			for(size_t i = 0; i < second[0].size(); ++i)
			{
				apart += std::pow(second[0][i] - second[1][i], 2);
				all += std::pow(second[0][i], 2);
			}
			check(all > 0 && apart > all * 0.1, "track 1's note is in track 2's sound, " + std::to_string(apart / std::max(all, 1e-12)));
		}
	}

	void notes()
	{
		Rig rig;
		auto k = rig.sine(20);
		k.trigPos[1] = 2;	// track 2 plays track 3 too
		k.tracks[2].pages[0][7] = 64;
		rig.send(ed::encodeMmKit(k));
		rig.send(ed::mmLoadKit(20));
		rig.send({0x90, 69, 127});
		rig.run(22016);
		check(tone(rig.left, 69, 4000, 8192) > 0.02, "a note on track 1's channel, 440 Hz");
		rig.send({0xe0, 127, 127});
		rig.run(22016);
		check(tone(rig.left, 71, 4000, 8192) > 0.02, "pitch bend, two semitones");
		rig.send({0xe0, 0, 64});
		rig.send({0x80, 69, 0});
		rig.run(22016);
		check(db(rig.run(4096)) < -50, "a note off");
		// CC 123 lets go, CC 120 does not
		rig.send({0x90, 60, 127});
		rig.run(8192);
		rig.send({0xb0, 120, 0});
		check(rig.run(8192) > 0.01, "CC 120 changes nothing");
		rig.send({0xb0, 123, 0});
		rig.run(16384);
		check(db(rig.run(4096)) < -50, "CC 123 lets the notes go");
		rig.run(16384);
		// the AUTO channel plays the track in focus
		rig.mm.selectTrack(3);
		rig.send({0xb3, 3, 1});
		rig.run(2048);
		rig.send({0x98, 60, 127});
		const auto muted = db(rig.run(8192));
		std::printf("  muted %.1f dB\n", muted);
		check(muted < -50, "AUTO: the track in focus, muted");
		rig.send({0x88, 60, 0});
		rig.send({0xb3, 3, 0});
		// MULTI TRIG plays all six and lets them go (a machine of its own: the sines start in phase)
		{
			Rig all;
			all.send(ed::encodeMmKit(all.sine(20)));
			all.send(ed::mmLoadKit(20));
			all.run(4096);
			all.send({0x91, 60, 127});
			const auto one = all.run(8192);
			all.send({0x81, 60, 0});
			all.run(30000);
			all.send({0x96, 60, 127});
			const auto six = all.run(8192);
			std::printf("  track 2 %.1f dB, MULTI TRIG %.1f dB\n", db(one), db(six));
			check(six > 3 * one && six < 7 * one, "MULTI TRIG plays every track");
			all.send({0x86, 60, 0});
			all.run(30000);
			check(db(all.run(4096)) < -50, "and lets them go");
		}

		// the outputs: AB, CD alone, EF with the mix
		auto g = rig.mm.global();
		g.routingMode = 1;
		rig.send(ed::encodeMmGlobal(g));
		rig.send(ed::mmSetActiveGlobal(0));
		rig.send(ed::mmSetRouting(0, 2, 0));
		rig.run(1024);
		rig.send({0x90, 60, 127});
		rig.run(8192);
		check(rig.level[2] > 0.01 && rig.level[0] < 1e-4, "3xSTEREO: CD alone");
		g.routingMode = 0;
		rig.send(ed::encodeMmGlobal(g));
		rig.send(ed::mmSetActiveGlobal(0));
		rig.run(4096);
		rig.run(8192);
		check(rig.level[2] > 0.01 && rig.level[0] > 0.01, "AB=MIX: CD and the mix");
	}

	// LIVE, GRID and STEP RECORDING as measured on OS 1.32B
	void recording()
	{
		using R = Monomachine::Recording;
		Rig rig;
		const auto mode = [&] { return static_cast<R>(rig.mm.status().recording); };
		const auto pattern = [&]() -> const ed::MmPattern& { return rig.mm.pattern(90); };
		constexpr size_t step = 44100 / 8;	// a step at 120 BPM
		const auto until = [&](const int _step, const size_t _more)
		{
			for(int i = 0; i < 6000 && rig.mm.status().step == _step; ++i)
				rig.run(64, {}, 64);
			for(int i = 0; i < 6000 && rig.mm.status().step != _step; ++i)
				rig.run(64, {}, 64);
			rig.run(_more / 64 * 64, {}, 64);
		};
		const auto send = [&](const Bytes& _m)
		{
			rig.send(_m);
			rig.run(64, {}, 64);
		};
		rig.send(ed::encodeMmKit(rig.sine(90)));
		auto empty = blankMonoPattern(90);
		empty.kit = 90;
		empty.length = 16;
		rig.send(ed::encodeMmPattern(empty));
		rig.send(ed::mmLoadPattern(90));
		rig.run(256);

		// the modes
		rig.mm.pressRecord();
		check(mode() == R::Grid, "RECORD: GRID RECORDING");
		rig.mm.pressRecord();
		check(mode() == R::Off, "and off");
		rig.mm.recordLive();
		check(mode() == R::Live && rig.mm.status().playing, "RECORD + PLAY: LIVE RECORDING plays");
		rig.mm.pressRecord();
		check(mode() == R::Grid && rig.mm.status().playing, "RECORD from LIVE: GRID");
		rig.mm.recordLive();
		rig.mm.play();
		check(mode() == R::Off && rig.mm.status().playing, "PLAY ends LIVE, the pattern plays on");
		rig.mm.recordLive();

		// notes: the nearest step, their end as a NOTE OFF
		until(3, step / 4);
		send({0x90, 69, 100});
		until(5, step / 4);
		send({0x80, 69, 0});
		check(pattern().notes[0][3] == 69 && pattern().amp[0] == 1u << 3 && pattern().filter[0] == 1u << 3 && pattern().lfo[0] == 1u << 3 && pattern().pitch[0] == 1u << 3,
			"a note is a trig with its note");
		check(pattern().noteOff[0] == 1u << 5, "a key let go is a NOTE OFF");
		until(15, step * 3 / 4);
		send({0x91, 60, 100});	// track 2, ahead of the first step
		send({0x81, 60, 0});
		check(pattern().notes[1][0] == 60 && pattern().noteOff[1] == 1u << 1, "before the pattern's end: its first step");
		until(4, 0);
		rig.run(step / 64 * 64, {}, 64);
		check(rig.level[0] > 0.005, "what was recorded is heard");
		// a chord: keys pressed while one is held, on the same step
		until(8, step / 8);
		send({0x92, 60, 100});
		send({0x92, 64, 100});
		send({0x92, 67, 100});
		until(9, 0);
		for(const uint8_t n : {60, 64, 67})
			send({0x82, n, 0});
		check(pattern().notes[2][8] == 60 && pattern().chordNoteCount == 2 && ed::mmStepSet(pattern().chord[2], 8), "a chord is one step's");

		// a value on the track's channel: a lock on the step that plays, a trigless trig where there is none
		until(6, step / 2);
		send({0xb0, 48, 33});
		const auto locks = ed::mmLockParams(pattern());
		check(locks.size() == 1 && locks[0].track == 0 && pattern().lockRows[0][6] == 33 && pattern().lockRowCount == 1, "a CC is a lock on the step that plays");
		check(ed::mmStepSet(pattern().pitch[0], 6) && !ed::mmStepSet(pattern().amp[0], 6), "on a step without a trig: a trigless one");
		until(3, step / 4);
		send({0xb0, 49, 20});
		send({0xb0, 48, 34});
		check(pattern().lockRowCount == 2 && pattern().lockRows[0][6] == 33 && pattern().lockRows[0][3] == 34 && pattern().lockRows[1][3] == 20, "each value has its row");
		check(ed::decodeMmPatternAll(ed::encodeMmPatternAll(pattern())) == pattern(), "the recorded pattern is a whole one");

		// EXIT held: the notes of the track in focus go as they pass
		rig.mm.selectTrack(0);
		until(1, 0);
		rig.mm.holdExit(true);
		until(5, step / 2);
		rig.mm.holdExit(false);
		until(12, 0);
		check(pattern().amp[0] == 0 && pattern().notes[0][3] > 127 && pattern().noteOff[0] == 0, "EXIT: the notes that pass are erased");
		check(pattern().notes[1][0] == 60 && pattern().notes[2][8] == 60, "the other tracks keep theirs");
		rig.mm.stop();
		check(mode() == R::Off, "STOP ends LIVE");

		// STEP: a note is written to the step and the next one comes
		rig.send(ed::encodeMmPattern(empty));
		rig.run(256);
		rig.mm.recordSteps();
		check(mode() == R::Step && rig.mm.status().stepCursor == 0, "STOP + RECORD: STEP RECORDING");
		const auto key = [&](const std::vector<uint8_t>& _notes, const uint8_t _channel = 0)
		{
			for(const auto n : _notes)
				send({static_cast<uint8_t>(0x90 | _channel), n, 100});
			for(const auto n : _notes)
				send({static_cast<uint8_t>(0x80 | _channel), n, 0});
		};
		key({60});
		check(rig.mm.status().stepCursor == 1, "a note moves on");
		rig.mm.moveStep(1);
		key({62, 65});
		check(rig.mm.status().stepCursor == 3, "a rest and a chord");
		key({70}, 1);
		check(rig.mm.status().stepCursor == 3 && pattern().amp[1] == 0, "a note of another track writes nothing");
		check(pattern().notes[0][0] == 60 && pattern().notes[0][2] == 62 && pattern().amp[0] == 5 && pattern().chordNoteCount == 1, "the steps hold them");
		rig.mm.moveStep(-1);
		rig.mm.clearStep();
		check(pattern().amp[0] == 1 && pattern().chordNoteCount == 0 && rig.mm.status().stepCursor == 3, "ENTER clears the step and moves on");
		rig.mm.moveStep(-4);
		check(rig.mm.status().stepCursor == 15, "the cursor goes round");
		rig.mm.pressRecord();
		check(mode() == R::Off, "RECORD leaves it");
		key({72});
		check(pattern().amp[0] == 1, "a note is only heard then");
	}

	// The DigiPRO's user waveforms (doc/release/0.9/mm-digipro.md)
	void waves()
	{
		Rig rig;
		rig.send(ed::encodeMmKit(rig.sine(20)));
		rig.send(ed::mmLoadKit(20));
		std::vector<float> cycle(1024);
		for(size_t i = 0; i < cycle.size(); ++i)	// its third harmonic alone: no wave of the engine's own is that
			cycle[i] = 0.25f * static_cast<float>(std::sin(2 * 3.14159265358979 * 3 * static_cast<double>(i) / 1024));
		std::string why;
		const auto wave = ed::mmWaveFromCycle(cycle, 5, "THRD", why);
		check(wave.has_value(), why);
		const auto dump = ed::encodeMmWave(*wave);
		const auto ask = [&](Rig& _rig, const uint8_t _wave)
		{
			_rig.run(256);
			_rig.out.clear();
			_rig.send({0xf0, 0x00, 0x20, 0x3c, 0x03, 0x00, 0x5e, _wave, 0xf7});
			_rig.run(256);
			return _rig.out.empty() ? Bytes{} : _rig.out.front().second;
		};
		// WAVE (and DDRW's WAV1 and WAV2) at position 6; the level of the note and of its third harmonic
		const auto plays = [&](Rig& _rig, const char* const _machine, const std::vector<uint8_t>& _params, const uint8_t _note)
		{
			for(const auto& m : ed::mmMachines())
				if(m.name == std::string(_machine))
					_rig.send(ed::mmAssignMachine(0, m.id, 2));
			for(const auto p : _params)
				_rig.send({0xb0, static_cast<uint8_t>(48 + p), 10});
			_rig.run(2048);
			_rig.send({0x90, _note, 127});
			_rig.run(22016);
			const auto all = _rig.level[0];
			const double ratio = tone(_rig.left, _note + 19.01955, 8000, 8192) / std::max(1e-9, tone(_rig.left, _note, 8000, 8192));
			_rig.send({0x80, _note, 0});
			_rig.run(30000);
			std::printf("  %s %d: %.1f dB, third harmonic to first %.2f\n", _machine, _note, db(all), ratio);
			return std::make_pair(all, ratio);
		};
		check(ask(rig, 5).empty(), "a position without a user waveform answers nothing");
		const auto own = plays(rig, "DPRO-DDRW", {0, 2}, 48);
		rig.send(dump);
		check(ask(rig, 5) == dump, "a waveform is taken and sent back as it came");
		const auto user = plays(rig, "DPRO-DDRW", {0, 2}, 48);
		check(own.second < 2 && user.second > 20, "DDRW plays the user's waveform");
		check(std::abs(db(user.first) - db(own.first)) < 9, "about as loud as the engine's own");
		check(plays(rig, "DPRO-DDRW", {0, 2}, 72).second > 20, "and its higher notes");
		check(plays(rig, "DPRO-DENS", {3}, 48).second > 3, "DENS plays it");

		std::vector<uint8_t> state;
		rig.mm.getState(state);
		Rig back;
		check(back.mm.setState(state.data(), state.size()) && ask(back, 5) == dump, "a project keeps it");
		check(plays(back, "DPRO-DDRW", {0, 2}, 48).second > 20, "and plays it");
		Rig other;
		check(!other.mm.hasWave(5) && plays(other, "DPRO-DDRW", {0, 2}, 48).second < 2, "another machine has its own");
		rig.mm.eraseWave(4);
		check(rig.mm.hasWave(5), "another position is erased");
		rig.mm.eraseWave(5);
		check(ask(rig, 5).empty(), "erased");
		const auto again = plays(rig, "DPRO-DDRW", {0, 2}, 48);
		check(again.second < 2, "the engine's own wave is back");
		auto broken = dump;
		broken[100] ^= 1;
		rig.send(broken);
		check(ask(rig, 5).empty(), "a broken dump is refused");

		// what the editor draws of the engine's own (nativeWaves.h): every wave another one, and what its name says
		const auto shown = mdNative::monomachineWaves();
		check(shown.single.size() == 33 && shown.digipro.size() == 64, "33 waves of DPRO-WAVE and the 64 DigiPRO ones");
		const auto heard = [](const auto& _points) { return std::any_of(_points.begin(), _points.end(), [](const int16_t _v) { return _v != 0; }); };
		check(shown.drums.size() == 24 && std::all_of(shown.drums.begin(), shown.drums.end(), heard) && shown.sid.size() == 1 && heard(shown.sid[0]),
			"and the 24 drums of DPRO-BBOX and the SID's mixed wave");
		const auto harmonic = [](const auto& _cycle, const int _h)
		{
			std::complex<double> sum;
			for(size_t i = 0; i < _cycle.size(); ++i)
				sum += std::polar(static_cast<double>(_cycle[i]), -2 * 3.14159265358979 * _h * static_cast<double>(i) / static_cast<double>(_cycle.size()));
			return std::abs(sum);
		};
		size_t alike = 0;
		for(const auto* bank : {&shown.single, &shown.digipro})
			for(size_t a = 0; a < bank->size(); ++a)
				for(size_t b = 0; b < a; ++b)
				{
					double dot = 0, aa = 1, bb = 1;
					for(size_t i = 0; i < (*bank)[a].size(); ++i)
					{
						const double x = (*bank)[a][i], y = (*bank)[b][i];
						dot += x * y;
						aa += x * x;
						bb += y * y;
					}
					alike += dot / std::sqrt(aa * bb) > 0.999 ? 1 : 0;
				}
		if(!shown.original)
		{
			check(!alike, "no two waves are the same one, " + std::to_string(alike));
			const auto& sine = shown.digipro[0];
			const auto& square = shown.digipro[4];
			const auto& saw = shown.digipro[5];
			check(harmonic(sine, 2) + harmonic(sine, 3) < 0.01 * harmonic(sine, 1), "D01 is a sine");
			check(harmonic(square, 2) < 0.01 * harmonic(square, 1) && std::abs(harmonic(square, 3) / harmonic(square, 1) - 1.0 / 3) < 0.03, "D05 is a square");
			check(std::abs(harmonic(saw, 2) / harmonic(saw, 1) - 0.5) < 0.03, "D06 is a saw");
		}
	}

	// While it plays: a song that is edited plays on as it is now, SONG mode begins at the pattern's end, and a row's mutes
	// are its own from its first step on, on T1 and on T16.
	void songChanges()
	{
		namespace r = ed::mmSongRow;
		constexpr size_t step = 44100 / 8;
		Rig rig;
		rig.send(ed::mmSetTempo(120));
		rig.send(ed::encodeMmKit(rig.sine(20)));
		for(uint8_t i = 0; i < 6; ++i)
		{
			auto p = blankMonoPattern(static_cast<uint8_t>(30 + i));
			p.length = 16;
			p.kit = 20;
			p.amp[0] = p.pitch[0] = p.filter[0] = p.lfo[0] = ed::mmStepBit(0);
			p.notes[0][0] = 72;
			p.noteOff[0] = ed::mmStepBit(1);
			rig.send(ed::encodeMmPattern(p));
		}
		const auto send = [&](const std::vector<std::vector<int>>& _rows)	// pattern, repeats, target, mutes
		{
			ed::MmSong s;
			s.position = 3;
			for(auto& row : s.rows)
				row.bytes[r::g_pattern] = ed::MmSong::g_end;
			for(size_t i = 0; i < _rows.size(); ++i)
			{
				auto& b = s.rows[i].bytes;
				b = {};
				b[r::g_pattern] = static_cast<uint8_t>(_rows[i][0]);
				b[r::g_repeats] = static_cast<uint8_t>(_rows[i][1]);
				b[r::g_target] = static_cast<uint8_t>(_rows[i][2]);
				b[r::g_mutes] = static_cast<uint8_t>(_rows[i][3]);
				b[r::g_length] = 4;
				b[r::g_tempo] = b[r::g_tempo + 1] = 0xff;
			}
			rig.send(ed::encodeMmSong(s));
		};
		std::string order;
		int last = -1, lastStep = -1;
		const auto play = [&](const double _steps)
		{
			return db(rig.run(static_cast<size_t>(_steps * step / 64) * 64, [&]
			{
				const auto s = rig.mm.status();
				if(!s.playing || (s.step == lastStep && s.pattern == last))
					return;
				if(s.step == 0)
					order += std::to_string(s.pattern - 30);
				last = s.pattern;
				lastStep = s.step;
			}, 64));
		};
		const auto start = [&](const std::vector<std::vector<int>>& _rows)
		{
			rig.mm.stop();
			rig.mm.stop();
			send(_rows);
			rig.send(ed::mmLoadSong(3));
			rig.send(ed::mmSetStatus(ed::MmStatus::SongMode, 1));
			rig.run(256);
			order.clear();
			last = lastStep = -1;
			rig.mm.play();
		};
		const auto is = [&](const std::string& _order, const std::string& _what) { check(order == _order, _what + ": " + order); };
		start({{30, 0, 0, 0}, {31, 0, 0, 0}});
		play(6);
		send({{30, 0, 0, 0}, {31, 0, 0, 0}, {32, 0, 0, 0}});
		play(10);
		is("012", "a row added behind the last one while that plays");
		check(!rig.mm.status().playing, "then the song ends");
		start({{30, 0, 0, 0}, {31, 0, 0, 0}, {ed::MmSong::g_loop, 1, 1, 0}, {32, 0, 0, 0}});
		play(6);
		send({{33, 0, 0, 0}, {30, 0, 0, 0}, {31, 0, 0, 0}, {ed::MmSong::g_loop, 1, 2, 0}, {32, 0, 0, 0}});
		play(12);
		is("0112", "a row put in before the one that plays, a loop keeps its count");
		start({{30, 0, 0, 0}, {31, 0, 0, 0}});
		play(2);
		send({{30, 0, 0, 0}});
		play(8);
		is("0", "the last row taken out");

		start({{30, 0, 0, 0}, {31, 0, 0, 1}, {32, 0, 0, 0}});
		std::string heard;
		for(int row = 0; row < 3; ++row)
		{
			heard += play(row ? 2 : 1.5) > -60 ? '1' : '0';		// from half a step before the row
			play(2);
		}
		check(heard == "101", "a row's mutes are its own, from its first step: " + heard);

		rig.mm.stop();
		rig.mm.stop();
		send({{31, 0, 0, 0}, {32, 0, 0, 0}});
		rig.send(ed::mmSetStatus(ed::MmStatus::SongMode, 0));
		rig.send(ed::mmLoadPattern(35));
		rig.run(256);
		order.clear();
		last = lastStep = -1;
		rig.mm.play();
		play(10);
		rig.send(ed::mmSetStatus(ed::MmStatus::SongMode, 1));
		play(3);
		check(rig.mm.status().pattern == 35 && rig.mm.status().step > 10 && rig.statusOf(ed::MmStatus::SongMode) == 1, "the pattern plays to its end");
		play(5);
		is("51", "then the first row");
	}

	// A solo beside the mutes: a song row's mutes don't bring the other tracks back, not even for its first step
	void solos()
	{
		namespace r = ed::mmSongRow;
		const auto prepare = [](Rig& _rig)
		{
			_rig.send(ed::encodeMmKit(_rig.sine(20)));
			ed::MmSong s;
			s.position = 3;
			for(auto& row : s.rows)
				row.bytes[r::g_pattern] = ed::MmSong::g_end;
			for(uint8_t i = 0; i < 3; ++i)
			{
				auto p = blankMonoPattern(static_cast<uint8_t>(30 + i));
				p.length = 16;
				p.kit = 20;
				for(const size_t t : {0, 1})
				{
					p.amp[t] = p.filter[t] = p.lfo[t] = p.pitch[t] = ed::mmStepBit(0) | ed::mmStepBit(1);
					p.notes[t][0] = p.notes[t][1] = 72;
					p.noteOff[t] = ed::mmStepBit(2);
				}
				_rig.send(ed::encodeMmPattern(p));
				auto& b = s.rows[i].bytes;
				b = {};
				b[r::g_pattern] = static_cast<uint8_t>(30 + i);
				b[r::g_mutes] = i == 1 ? 1 : i == 2 ? 4 : 0;	// the second row mutes the track that is soloed
				b[r::g_length] = 16;
				b[r::g_tempo] = b[r::g_tempo + 1] = 0xff;
			}
			_rig.send(ed::encodeMmSong(s));
			_rig.send(ed::mmLoadSong(3));
			_rig.send(ed::mmSetStatus(ed::MmStatus::SongMode, 1));
			_rig.run(44100);
		};
		using Heard = std::array<std::array<bool, 2>, 3>;	// in each row: T1, T2
		const auto play = [&](Rig& _rig, const std::function<void(int _row)>& _each = {})
		{
			Heard heard{};
			_rig.mm.play();
			_rig.run(64, {}, 64);
			_rig.mm.takeTrackPeaks();
			_rig.run(44100 * 7, [&]
			{
				const auto s = _rig.mm.status();
				const auto peaks = _rig.mm.takeTrackPeaks();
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
			rig.send(ed::mmOwnSolo(true, 1, 0));
			bool own = true;
			check(play(rig, [&](const int _row) { own = own && rig.mm.status().mutes == (_row == 1 ? 1u : _row == 2 ? 4u : 0u); })
				== Heard{{{true, false}, {true, false}, {true, false}}}, "a solo of T1 stays from row to row");
			check(own, "the mutes stay the rows'");
			// let go while the next row is ready: that row has its own mutes
			bool letGo = false;
			check(play(rig, [&](const int _row)
			{
				if(_row != 0 || letGo || rig.mm.status().step != 14)
					return;
				rig.send(ed::mmOwnSolo(false, 0, 0));
				letGo = true;
			}) == Heard{{{true, false}, {false, true}, {true, true}}}, "let go, the next row has its own mutes");
			// and one that begins there
			bool begun = false;
			check(play(rig, [&](const int _row)
			{
				if(_row != 0 || begun || rig.mm.status().step != 14)
					return;
				rig.send(ed::mmOwnSolo(true, 1, 0));
				begun = true;
			}) == Heard{{{true, true}, {true, false}, {true, false}}}, "a solo that begins on a row's last steps");
			rig.send(ed::mmOwnSolo(true, 0, 0));
			check(play(rig) == Heard{}, "a solo on the other machine: silent");
			rig.mm.stop();
			rig.mm.stop();
			// a project of an editor that muted for its solo: the person's mutes come back, then only the solo counts
			rig.send(ed::mmOwnSolo(false, 0, 0));
			rig.send(ed::mmOwnSolo(true, 2, 8));
			rig.run(256);
			check(rig.mm.status().mutes == 8, "the mutes a solo begins with");
			rig.send(ed::mmOwnSolo(true, 3, 16));
			rig.run(256);
			check(rig.mm.status().mutes == 8, "and no others while it holds");
			std::vector<uint8_t> state;
			rig.mm.getState(state);
			Rig opened;
			opened.mm.setState(state.data(), state.size());
			opened.run(44100);
			check(play(opened)[1] == std::array<bool, 2>{true, true}, "a project keeps the solo");
			rig.send(ed::mmOwnSolo(false, 0, 0));
			rig.run(256);
			state.clear();
			rig.mm.getState(state);
			opened.mm.setState(state.data(), state.size());
			opened.run(44100);
			check(play(opened)[1] == std::array<bool, 2>{false, true}, "one without a solo ends it");
		}
	}

	// SONG chosen in a pause, with a song without a pattern row: PLAY has nothing to play. With one: it plays from its first.
	void songInAPause()
	{
		Rig rig;
		rig.run(1000);
		rig.mm.play();
		rig.run(20000);
		rig.mm.play();
		check(!rig.mm.status().playing, "a pause");
		rig.send(ed::mmSetStatus(ed::MmStatus::SongMode, 1));
		rig.run(3000);
		rig.mm.play();
		rig.run(20000);
		check(!rig.mm.status().playing, "an empty song does not play after a pause");
		rig.mm.stop();
		auto s = *ed::decodeMmSong(rig.ask(ed::mmSongRequest(3)));
		s.rows[0].bytes[0] = ed::MmSong::g_loop;
		s.rows[0].bytes[ed::mmSongRow::g_target] = 1;
		s.rows[1].bytes[0] = 30;
		s.rows[1].bytes[ed::mmSongRow::g_length] = 16;
		s.rows[2].bytes[0] = 0xff;
		rig.send(ed::encodeMmSong(s));
		rig.send(ed::mmSetStatus(ed::MmStatus::SongMode, 0));
		rig.run(3000);
		rig.mm.play();
		rig.run(20000);
		rig.mm.play();
		rig.send(ed::mmLoadSong(3));
		rig.send(ed::mmSetStatus(ed::MmStatus::SongMode, 1));
		rig.run(3000);
		rig.mm.play();
		rig.run(5000);
		check(rig.mm.status().playing && rig.mm.status().pattern == 30, "a song that starts with a jump plays after a pause");
	}

	// PAUSE and STOP end a MIDI track's arpeggio, not only its note.
	void midiArpEnds()
	{
		for(const bool stop : {false, true})
		{
			Rig rig;
			auto p = blankMonoPattern(20);
			p.kit = 20;
			p.midiTrig[1] = p.midiNote[1] = ed::mmStepBit(0);
			p.midiNoteCount = 1;
			p.midiNotes[0] = ed::mmNoteEntryWord({1, 0, 60});
			p.midiArp.mode[1] = 1;
			p.midiArp.playOjmp[1] = 2;
			p.midiArp.speed[1] = 5;
			p.midiArp.length[1] = 16;
			p.midiArp.steps[1].fill(0x40);
			auto k = blankMonoKit(20);
			k.tracks[1].midi[0] = 127;
			rig.send(ed::encodeMmKit(k));
			rig.send(ed::encodeMmPattern(p));
			rig.send(ed::mmLoadKit(20));
			rig.send(ed::mmLoadPattern(20));
			rig.run(256);
			rig.out.clear();
			const auto starts = [&]
			{
				return std::count_if(rig.out.begin(), rig.out.end(), [](const auto& _m) { return (_m.second[0] & 0xf0) == 0x90; });
			};
			rig.mm.play();
			rig.run(44100);
			check(starts() > 2, "the MIDI track's arpeggio plays");
			if(stop)
				rig.mm.stop();
			else
				rig.mm.play();
			rig.out.clear();
			rig.run(44100 * 2);
			check(starts() == 0, std::string("the arpeggio ends with ") + (stop ? "STOP" : "PAUSE") + ": " + std::to_string(starts()) + " more notes");
		}
	}

	void song()
	{
		namespace r = ed::mmSongRow;
		Rig rig;
		for(uint8_t i = 0; i < 3; ++i)
		{
			auto p = blankMonoPattern(static_cast<uint8_t>(30 + i));
			p.length = 16;
			p.kit = static_cast<uint8_t>(50 + i);
			rig.send(ed::encodeMmPattern(p));
		}
		auto s = *ed::decodeMmSong(rig.ask(ed::mmSongRequest(3)));
		const auto row = [&](const size_t _i, const std::vector<int>& _b)
		{
			auto& b = s.rows[_i].bytes;
			b = {};
			for(size_t i = 0; i < _b.size(); ++i)
				b[i] = static_cast<uint8_t>(_b[i]);
			b[r::g_tempo] = b[r::g_tempo + 1] = 0xff;
		};
		row(0, {30, 0, 1, 0, 0, 0, 0, 4});		// twice, 4 steps
		row(1, {31, 0, 0, 0, 5, 2, 8, 4});		// steps 9-12, tracks 1 and 3 and MIDI 2 muted
		row(2, {0xfe, 0, 1, 1});				// back to row 2 once
		row(3, {0xfe, 0, 0, 5});				// on to row 6
		row(4, {30, 0, 0, 0, 0, 0, 0, 4});
		row(5, {32, 0, 0, 0, 0, 0, 0, 4});
		s.rows[5].bytes[r::g_tempo] = 0;
		s.rows[5].bytes[r::g_tempo + 1] = 240;
		row(6, {0xff});
		rig.send(ed::encodeMmSong(s));
		rig.send(ed::mmLoadSong(3));
		// the pattern played before the song: its passes are not the first row's
		rig.run(256);
		rig.mm.play();
		rig.run(44032 * 10);
		rig.mm.stop();
		rig.run(4096);
		rig.mm.stop();
		rig.send(ed::mmSetStatus(ed::MmStatus::SongMode, 1));
		rig.run(256);
		rig.mm.play();
		std::string rows;
		int last = -1, lastStep = -1, high = 0;
		uint16_t mutes = 0;
		rig.run(44032 * 4, [&]
		{
			const auto st = rig.mm.status();
			if(!st.playing)
				return;
			if(st.songRow != last)
				rows += std::to_string(st.songRow) + "/" + std::to_string(st.pattern) + "/" + std::to_string(st.kit) + " ";
			if(st.songRow == 1)
			{
				mutes = st.mutes;
				check(st.step >= 8 && st.step < 12, "row 2 plays steps 9-12");
			}
			last = st.songRow;
			lastStep = st.step;
			high = std::max(high, st.songSteps);
		});
		(void)lastStep;
		check(rows == "0/30/50 1/31/51 5/32/52 ", "the rows, their patterns and kits: " + rows);
		check(mutes == (5 | (2 << 6)), "a row's mutes");
		check(high == 4 * 2 + 4 * 2 + 4 - 1, "the song's steps, " + std::to_string(high));
		check(!rig.mm.status().playing, "END stops the song");
		check(rig.mm.status().tempo == 240 * 24, "a row's tempo");

		// a chain: BANK B held, TRIG 15, 16 and 1
		rig.send(ed::mmSetStatus(ed::MmStatus::SongMode, 0));
		rig.run(256);
		const uint8_t trigs[]{14, 15, 0};
		rig.mm.pickPatterns(1, trigs, 3);
		rig.mm.play();
		std::string chain;
		int pattern = -1;
		rig.run(44032 * 5, [&]
		{
			if(const auto now = rig.mm.status().pattern; now != pattern)
				chain += std::to_string(pattern = now) + " ";
		});
		check(chain.rfind("30 31 16 30 31 ", 0) == 0, "the chain: " + chain);
		rig.mm.stop();
		check(rig.mm.chain().length == 3, "STOP keeps the chain");
		// PLAY after a STOP goes on with the pattern behind the one that played
		for(const double seconds : {0.3, 0.9, 1.7})
		{
			const auto stopped = rig.mm.status().pattern;
			chain.clear();
			pattern = -1;
			rig.mm.play();
			rig.run(44032 * 5, [&]
			{
				if(const auto now = rig.mm.status().pattern; now != pattern)
					chain += std::to_string(pattern = now) + " ";
			});
			const std::string round = "30 31 16 30 31 16 ";
			const auto want = round.substr(round.find(std::to_string(stopped)), 9);
			check(chain.rfind(want, 0) == 0, "PLAY goes on in the chain from " + std::to_string(stopped) + ": " + chain);
			rig.mm.stop();
			rig.mm.play();
			rig.run(static_cast<size_t>(seconds * 44100));
			rig.mm.stop();
		}
		rig.mm.stop();
		check(rig.mm.chain().length == 0, "STOP twice ends it");

		// a pattern waits for the end of the one that plays: a kit loaded meanwhile is not its own
		auto waits = *ed::decodeMmPattern(rig.ask(ed::mmPatternRequest(31)));
		waits.kit = 50;
		rig.send(ed::encodeMmPattern(waits));
		rig.send(ed::mmLoadPattern(30));	// kit 50
		rig.run(4096);
		rig.mm.play();
		rig.run(8192);
		rig.send(ed::mmLoadPattern(31));
		rig.run(256);
		rig.send(ed::mmLoadKit(7));
		rig.run(44032 * 4);
		check(rig.mm.status().pattern == 31 && rig.mm.status().kit == 50 && rig.mm.pattern(30).kit == 7 && rig.mm.pattern(31).kit == 50, "the pattern that waited plays its own kit");
	}

	void midi()
	{
		Rig rig;
		auto g = rig.mm.global();
		g.midiSeqChannels = {8, 9, 10, 11, 12, 13};
		g.midiSeqCcs[0] = {74, 128, 10, 11};
		rig.send(ed::encodeMmGlobal(g));
		rig.send(ed::mmSetActiveGlobal(0));
		auto p = blankMonoPattern(20);
		p.length = 16;
		p.midiTrig[0] = p.midiNote[0] = ed::mmStepBit(0) | ed::mmStepBit(4);
		p.midiNoteOff[0] = ed::mmStepBit(8);
		p.midiNoteCount = 3;
		p.midiNotes[0] = ed::mmNoteEntryWord({0, 0, 60});
		p.midiNotes[1] = ed::mmNoteEntryWord({0, 0, 64});
		p.midiNotes[2] = ed::mmNoteEntryWord({0, 4, 67});
		p.lockMasks[0][7] = 1 << 0 | 1 << 3 | 1 << 4;	// LEN, PCHG, CC1
		p.lockRowCount = 3;
		p.lockRows[0][4] = 127;
		p.lockRows[1][4] = 33;
		p.lockRows[2][4] = 99;
		rig.send(ed::encodeMmPattern(p));
		rig.send(ed::mmLoadPattern(20));
		for(const auto& m : {Bytes{0xb0, 99, 0}, Bytes{0xb0, 98, 0x38}, Bytes{0xb0, 6, 12}})	// LEN: two steps
			rig.send(m);
		rig.run(256);
		rig.out.clear();
		const auto from = rig.frame;
		rig.mm.play();
		rig.run(80128);
		const auto at = [&](const Bytes& _m) -> double
		{
			for(const auto& [frame, m] : rig.out)
				if(m == _m)
					return static_cast<double>(frame - from) / 5512.5;
			return -1;
		};
		const auto near = [](const double _a, const double _b) { return std::abs(_a - _b) < 0.1; };
		check(near(at({0x98, 60, 100}), 0) && near(at({0x98, 64, 100}), 0), "a chord of a MIDI track");
		check(near(at({0x88, 60, 0}), 2) && near(at({0x88, 64, 0}), 2), "its LEN, " + std::to_string(at({0x88, 60, 0})));
		check(near(at({0x98, 67, 100}), 4) && near(at({0x88, 67, 0}), 8), "LEN 127 holds to the NOTE OFF, " + std::to_string(at({0x88, 67, 0})));
		check(near(at({0xc8, 33}), 4) && near(at({0xb8, 74, 99}), 4), "locked PCHG and CC1");
		check(near(at({0xd8, 0}), 0), "CL2 as aftertouch");
		const auto clocks = rig.count([](const Bytes& _m) { return _m[0] == 0xf8; });
		check(rig.count([](const Bytes& _m) { return _m[0] == 0xfa; }) == 1 && std::abs(static_cast<int>(clocks) - 88) < 4, "Start and the clock out, " + std::to_string(clocks));
	}

	void clock()
	{
		Rig rig;
		auto g = rig.mm.global();
		g.tempoSync = g.transportIn = 1;
		rig.send(ed::encodeMmGlobal(g));
		rig.send(ed::mmSetActiveGlobal(0));
		rig.run(256);
		// 133 BPM: a clock every 829.0 frames
		constexpr double tick = 60.0 * 44100.0 / (133.0 * 24.0);
		double next = 0;
		size_t count = 0;
		int worst = 0;
		rig.send({0xfa});
		for(size_t block = 0; block < 1400; ++block)
		{
			while(next < 256.0 * static_cast<double>(block + 1))
			{
				rig.send({0xf8}, static_cast<uint32_t>(next - 256.0 * static_cast<double>(block)));
				next += tick;
				++count;
			}
			rig.run(256);
			if(block > 200)
			{
				const int expected = static_cast<int>((count - 1) / 6 % 64), step = rig.mm.status().step;
				const int d = std::abs(expected - step);
				worst = std::max(worst, std::min(d, 64 - d));
			}
		}
		check(rig.mm.status().playing && worst <= 1, "it stays on the clock's step, " + std::to_string(worst));
		check(std::abs(rig.mm.status().tempo - 133 * 24) < 12, "the clock's tempo, " + std::to_string(rig.mm.status().tempo / 24.0));
		rig.send({0xfc});
		rig.run(256);
		const auto held = rig.mm.status().step;
		check(!rig.mm.status().playing, "Stop");
		rig.send({0xfb});
		rig.run(256);
		check(rig.mm.status().playing && std::abs(rig.mm.status().step - held) <= 1, "Continue goes on from the step");
	}

	void state()
	{
		Rig a;
		a.send(ed::mmLoadPattern(1));
		a.send({0xb2, ed::mmParamCc(2, 1), 99});
		a.send(ed::mmSetTempo(141));
		a.run(256);
		Bytes block, again, fresh;
		a.mm.getState(block);
		Rig b;
		b.mm.getState(fresh);
		check(block != fresh, "a changed machine differs from a new one");
		check(b.mm.setState(block.data(), block.size()), "the state is taken");
		b.mm.getState(again);
		check(block == again, "and is the same");
		check(b.mm.workingKit().tracks[2].pages[2][1] == 99 && b.mm.status().tempo == 141 * 24, "the unsaved edit is there");
		check(!b.mm.setState(block.data(), block.size() - 3), "a cut block is refused");
		// whole or not: cut off between two chunks, a changed byte in a dump's head, in a wave
		{
			check(Monomachine::stateWhole(block.data(), block.size()), "the state is whole");
			std::vector<size_t> at;
			const auto next = [](const Bytes& _b, const size_t _at) { return _at + 5 + (size_t{_b[_at + 1]} | size_t{_b[_at + 2]} << 8 | size_t{_b[_at + 3]} << 16 | size_t{_b[_at + 4]} << 24); };
			for(size_t i = 4; i < block.size(); i = next(block, i))
				at.push_back(i);
			for(const auto cut : {at.size() - 1, at.size() - 2, at.size() / 2, size_t{1}})
				check(!Monomachine::stateWhole(block.data(), at[cut]), "one cut off between two chunks is not");
			for(const size_t i : {0, 2, 4, 6})
			{
				auto bad = block;
				bad[at[0] + 5 + i] ^= 1;
				check(!Monomachine::stateWhole(bad.data(), bad.size()), "nor one with a changed byte in a dump's head");
			}
			auto wave = block;
			const Bytes w{'W', 4, 0, 0, 0, 0xf0, 0, 0x20, 0xf7};
			wave.insert(wave.end(), w.begin(), w.end());
			check(!Monomachine::stateWhole(wave.data(), wave.size()), "nor one with a damaged wave");
		}
		b.mm.getState(again);
		check(std::equal(block.begin(), block.end(), again.begin() + static_cast<std::ptrdiff_t>(block.size())), "and changes nothing");
		std::printf("  the state is %zu bytes\n", block.size());
	}

	void starter()
	{
		for(uint8_t s = 0; s < 3; ++s)
		{
			Rig rig;
			rig.send(ed::mmLoadPattern(s));
			rig.run(256);
			rig.mm.play();
			const auto mix = db(rig.run(44032 * 8));
			std::printf("  %-10s %6.1f dB:", reinterpret_cast<const char*>(rig.mm.workingKit().name.data()), mix);
			check(mix > -40 && mix < -9, "the pattern's level");
			float peak = 0;
			for(const auto v : rig.left)
				peak = std::max(peak, std::abs(v));
			for(uint8_t t = 0; t < 6; ++t)
			{
				Rig one;
				one.send(ed::mmLoadPattern(s));
				const auto* const m = ed::mmMachine(one.mm.pattern(s).kit < 128 ? rig.mm.workingKit().machines[t] : 0);
				for(uint8_t other = 0; other < 6; ++other)
					if(other != t && !(m->fx && other + 1 == t))
						one.send({static_cast<uint8_t>(0xb0 | other), 3, 1});
				one.run(256);
				one.mm.play();
				const auto level = db(one.run(44032 * 2));
				std::printf(" %.1f", level);
				check(level > -60, std::string(m->name) + " of the starter kit sounds");
			}
			std::printf(", peak %.2f\n", peak);
		}
	}

	void blocks()
	{
		// the host's block size changes nothing that is heard
		const auto run = [](const size_t _block)
		{
			Rig rig;
			rig.mm.play();
			rig.run(40960, {}, _block);
			return rig.left;
		};
		const auto a = run(64), b = run(2048);
		check(a == b, "the same audio in blocks of 64 and 2048");
	}

	// The loudest of the notes from _low to _high in the last run.
	int heard(const std::vector<float>& _x, const int _low, const int _high, const size_t _from, const size_t _count)
	{
		int best = 0;
		double level = 0.002;
		for(int n = _low; n <= _high; ++n)
			if(const auto v = tone(_x, n, _from, _count); v > level)
			{
				level = v;
				best = n;
			}
		return best;
	}

	// The kit's KEY, LEGATO and ASSIGN, and the steps that start some of the envelopes.
	void perform()
	{
		constexpr size_t step = 5512;
		const auto load = [](Rig& _rig, const ed::MmKit& _k)
		{
			_rig.send({0xb0, 123, 0});
			_rig.run(8192);
			_rig.send(ed::encodeMmKit(_k));
			_rig.send(ed::mmLoadKit(_k.position));
			_rig.run(256);
		};
		const auto play = [](Rig& _rig, const uint8_t _note, const uint8_t _velocity = 127)
		{
			_rig.send({0x90, _note, _velocity});
			_rig.run(16384);
			const auto v = tone(_rig.left, _note, 8192, 8192);
			_rig.send({0x80, _note, 0});
			_rig.run(16384);
			return v;
		};

		// KEY, as measured on the OS (PROBES-manual-gaps.md, P10): a low LPF and a high HPF, C-1 and C-5
		{
			Rig rig;
			auto k = rig.sine(20);
			k.tracks[0].pages[2] = {0, 24, 0, 0, 0, 0, 64, 64};
			load(rig, k);
			const auto low = play(rig, 36), high = play(rig, 84);
			k.lpfMask = 0;
			load(rig, k);
			const auto lowOff = play(rig, 36), highOff = play(rig, 84);
			std::printf("  LPF on %.4f %.4f, off %.4f %.4f\n", low, high, lowOff, highOff);
			check(low > 0.02 && high > 0.7 * low, "the LPF follows the note");
			check(lowOff < 0.1 * low && highOff < 0.1 * high && highOff < lowOff, "KEY LPF off: it stays");
			k.tracks[0].pages[2] = {80, 47, 0, 0, 0, 0, 64, 64};
			k.lpfMask = 0x3f;
			load(rig, k);
			const auto through = play(rig, 84);
			k.hpfMask = 0;
			load(rig, k);
			const auto stays = play(rig, 84);
			std::printf("  HPF on %.4f, off %.4f\n", through, stays);
			check(through < 0.1 * stays, "KEY HPF: the high note gets through only when it is off");
		}
		// LEGATO: a note over a held one starts the amplifier's envelope again, or not
		for(const bool again : {true, false})
		{
			Rig rig;
			auto k = rig.sine(20);
			k.tracks[0].pages[1] = {0, 0, 30, 0, 64, 60, 64, 0};	// a short decay
			k.legatoAmp = again ? 0xff : 0xfe;
			load(rig, k);
			rig.send({0x90, 60, 127});
			rig.run(44032);
			rig.send({0x90, 67, 127});
			rig.run(4096);
			const auto level = tone(rig.left, 67, 0, 4096);
			check(again ? level > 0.01 : level < 0.001, again ? "LEGATO AMP on: a legato note starts again" : "LEGATO AMP off: it does not");
			rig.send({0xb0, 123, 0});
			rig.run(44032);
			rig.send({0x90, 67, 127});
			rig.run(4096);
			check(tone(rig.left, 67, 0, 4096) > 0.01, "a note on its own always starts");
		}
		// ASSIGN: the velocity on the volume, the joystick
		{
			Rig rig;
			auto k = rig.sine(20);
			k.assignPage[0][8] = 2;		// VELOCITY: AMP VOL, down
			k.assignDest[0][8] = 5;
			k.assignAdd[0][8] = -20;
			k.assignPage[0][4] = 2;		// JOY U: AMP VOL, down
			k.assignDest[0][4] = 5;
			k.assignAdd[0][4] = -64;
			load(rig, k);
			const auto soft = play(rig, 72, 40), loud = play(rig, 72, 127);
			std::printf("  VOL by velocity: 40 %.4f, 127 %.4f\n", soft, loud);
			check(soft > 1.5 * loud && loud > 0.001, "ASSIGN VELOCITY moves a value");
			rig.send({0xb0, 1, 127});
			const auto up = play(rig, 72, 40);
			rig.send({0xb0, 1, 0});
			check(up < 0.05 * soft && play(rig, 72, 40) > 0.9 * soft, "ASSIGN JOY U, and back");
			// MIRR: down as far as up; off: the left has rows of its own
			for(const bool mirrored : {true, false})
			{
				k.mirrorMask = mirrored ? 0x3f : 0;
				load(rig, k);
				rig.send({0x90, 69, 127});
				rig.send({0xe0, 0, 0});
				rig.run(16384);
				const auto n = heard(rig.left, 60, 80, 4096, 8192);
				check(n == (mirrored ? 67 : 69), "the joystick to the left, " + std::to_string(n));
				rig.send({0xe0, 0, 64});
			}
		}
		// Steps: a note, a step that only changes the pitch, one that only starts the filter, one that starts nothing alone
		{
			Rig rig;
			auto k = rig.sine(20);
			k.tracks[0].pages[1] = {0, 0, 127, 0, 64, 60, 64, 0};
			load(rig, k);
			auto p = blankMonoPattern(20);
			p.length = 16;
			p.pitch[0] = ed::mmStepBit(0) | ed::mmStepBit(4) | ed::mmStepBit(12);
			p.amp[0] = ed::mmStepBit(0);
			p.filter[0] = ed::mmStepBit(6);
			p.noteOff[0] = ed::mmStepBit(8);
			p.notes[0][0] = 72;
			p.notes[0][4] = 76;
			p.notes[0][12] = 79;
			p.lockMasks[0][1] = 1 << 5;		// a trigless trig carries its lock
			p.lockRowCount = 1;
			p.lockRows[0].fill(0xff);
			p.lockRows[0][4] = 30;
			rig.send(ed::encodeMmPattern(p));
			rig.send(ed::mmLoadPattern(20));
			rig.run(256);
			rig.mm.play();
			rig.run(16 * step);
			const auto at = [&](const size_t _step, const int _note) { return tone(rig.left, _note, _step * step + 1200, 4096); };
			std::printf("  C5 %.4f, trigless E5 %.4f, after the filter's %.4f, G5 alone %.5f\n", at(0, 72), at(4, 76), at(6, 76), at(12, 79));
			check(at(0, 72) > 0.02, "the note");
			check(at(4, 76) > 0.001 && at(4, 76) < 0.5 * at(0, 72) && at(4, 72) < 0.2 * at(4, 76), "a trigless trig: its pitch and its lock, the envelope runs on");
			check(at(6, 76) > at(4, 76), "a step of the filter's envelope: the note stays, the lock ends");
			check(at(12, 79) < 0.001, "a trigless trig after the note has ended is silent");
		}
	}

	// The arpeggiators on held notes and on a MIDI track, and an LFO on the MIDI page.
	void arps()
	{
		constexpr size_t step = 5512;
		Rig rig;
		auto k = rig.sine(20);
		rig.send(ed::encodeMmKit(k));
		auto p = blankMonoPattern(20);
		p.length = 16;
		p.arp.mode[0] = 1;
		p.arp.playOjmp[0] = 1;		// UP
		p.arp.speed[0] = 5;			// a note a step
		p.arp.trigs[0] = 7;
		p.arp.length[0] = 16;
		p.arp.steps[0].fill(0x40);
		const auto load = [&]
		{
			rig.send({0xb0, 123, 0});
			rig.send(ed::encodeMmPattern(p));
			rig.send(ed::mmLoadPattern(20));
			rig.run(16384);
		};
		const auto run = [&](const size_t _steps)
		{
			rig.run(_steps * step);
			std::string notes;
			for(size_t n = 0; n < _steps; ++n)
				notes += std::to_string(heard(rig.left, 55, 100, n * step + 1000, 4096)) + " ";
			return notes;
		};
		load();
		rig.send({0x90, 76, 127});
		rig.send({0x90, 72, 127});
		auto notes = run(4);
		check(notes == "72 76 72 76 ", "KEY: the held notes, " + notes);
		rig.send({0x80, 76, 0});
		rig.send({0x80, 72, 0});
		rig.run(16384);
		check(run(2) == "0 0 ", "KEY: it ends with the keys");
		p.arp.mode[0] = 2;
		p.arp.steps[0][1] = 0xff;		// a rest
		p.arp.steps[0][2] = 0x4c;		// an octave up
		p.arp.length[0] = 3;
		load();
		rig.send({0x90, 72, 127});
		rig.run(4096);
		check(db(rig.run(4096)) < -80, "SID: one note is not enough");
		rig.send({0x90, 76, 127});
		rig.send({0x80, 76, 0});
		rig.send({0x80, 72, 0});
		p.noteOff[0] = 0;
		notes = run(3);
		check(notes.rfind("72 ", 0) == 0 && notes.find(" 88 ") != std::string::npos, "SID: the chord stays, with the strip, " + notes);
		rig.send({0xb0, 123, 0});
		rig.run(16384);
		check(db(rig.run(4096)) < -60, "CC 123 ends it");
		p.arp.mode[0] = 3;
		p.arp.steps[0].fill(0x40);
		load();
		rig.send({0x90, 72, 127});
		rig.send({0x90, 79, 127});
		rig.send({0x80, 79, 0});
		notes = run(4);
		check(notes == "72 79 72 79 ", "ADD: a note joins while another is held, " + notes);
		rig.send({0x80, 72, 0});
		p.arp.mode[0] = 0;

		// MIDI track 2: a chord of two steps, a note a step
		p.midiTrig[1] = p.midiNote[1] = ed::mmStepBit(0);
		p.midiNoteCount = 2;
		p.midiNotes[0] = ed::mmNoteEntryWord({1, 0, 60});
		p.midiNotes[1] = ed::mmNoteEntryWord({1, 0, 64});
		p.midiArp = p.arp;
		p.midiArp.mode[1] = 1;
		p.midiArp.playOjmp[1] = 2;		// DOWN
		p.midiArp.speed[1] = 5;
		p.midiArp.length[1] = 16;
		p.midiArp.steps[1].fill(0x40);
		k.tracks[1].midi[0] = 23;		// just under four steps
		k.tracks[1].midi[4] = 64;
		k.tracks[1].pages[4] = {ed::mmEnumValue(8, 9), ed::mmEnumValue(4, 8), 0, 0, 0, 120, 0, 127};	// LFO 1: MIDI, CC1
		rig.send(ed::encodeMmKit(k));
		load();
		rig.send(ed::mmLoadKit(20));
		rig.run(256);
		rig.out.clear();
		rig.mm.play();
		rig.run(8 * step);
		std::string sent;
		size_t on = 0, off = 0, values = 0;
		uint8_t low = 127, high = 0;
		for(const auto& [at, m] : rig.out)
		{
			if((m[0] & 0xf0) == 0x90)
			{
				sent += std::to_string(m[1]) + " ";
				++on;
			}
			off += (m[0] & 0xf0) == 0x80 ? 1 : 0;
			if((m[0] & 0xf0) == 0xb0 || (m[0] & 0xf0) == 0xd0)
			{
				++values;
				low = std::min(low, m.back());
				high = std::max(high, m.back());
			}
		}
		check(sent == "64 60 64 60 " && on == off, "a MIDI track's arpeggiator, " + sent);
		std::printf("  the LFO on CC1: %zu values, %d to %d\n", values, low, high);
		check(values > 10 && values < 700 && high > low + 60, "an LFO moves a CC of the MIDI track");
		rig.mm.stop();
	}

	// Stand-ins for the original recordings: silence where the test asks whether the recording is what plays.
	void originalSamples()
	{
		if(FNA_ROM_TABLES)
		{
			std::puts("  this build plays the original tables: their samples come first");
			return;
		}
		static const std::vector<int32_t> silence(131072);
		static std::vector<int32_t> loud(2000);
		for(size_t i = 0; i < loud.size(); ++i)
			loud[i] = i % 100 < 50 ? 0x700700 : -0x700700;
		static fna::OriginalSamples samples;
		samples.dproWaves = {silence.data(), 8448};
		samples.dproFrames = {silence.data(), 131072};
		// drums of their own lengths, one after another; only the third is heard
		for(size_t i = 0; i < samples.dproDrums.size(); ++i)
			samples.dproDrums[i] = {silence.data(), 1000 + i * 100};
		samples.dproDrums[2] = {loud.data(), loud.size()};
		const bool before = mdNative::monomachineWaves().original;
		fna::setOriginalSamplesForTest(&samples);
		const auto shown = mdNative::monomachineWaves();
		check(!before && shown.original && shown.single[0] == deskCore::Waves::Cycle{} && shown.digipro[63] == deskCore::Waves::Cycle{}, "the editor draws the recorded waves");
		check(shown.drums.size() == 24 && shown.drums[1] == deskCore::Waves::Drum{} && shown.drums[2][0] == 0x700 && shown.drums[2][255] <= -0x700, "and the recorded drums");

		Rig rig;
		rig.send(ed::mmLoadKit(40));
		const auto level = [&](const char* const _name, const uint8_t _note)
		{
			for(const auto& m : ed::mmMachines())
				if(std::string(m.name) == _name)
					rig.send(ed::mmAssignMachine(0, m.id, 1));
			rig.run(22016);
			rig.send({0x90, _note, 100});
			const auto x = db(rig.run(22016));
			rig.send({0x80, _note, 0});
			std::printf("  %-11s %3d %6.1f dB\n", _name, _note, x);
			return x;
		};
		check(level("DPRO-WAVE", 60) < -90, "DPRO-WAVE plays the recorded waves");
		check(level("DPRO-DDRW", 60) < -90 && level("DPRO-DENS", 60) < -90, "DPRO-DDRW and DENS play the recorded waves");
		check(level("SWAVE-SAW", 60) > -60, "the other machines keep their sound");
		size_t heard = 0;
		for(uint8_t n = 48; n < 72; ++n)
			heard += level("DPRO-BBOX", n) > -60 ? 1 : 0;
		check(heard == 1, "DPRO-BBOX: one of the 24 drums is heard, " + std::to_string(heard));
	}
	// REC-PLAY plays the recordings at the note's pitch, on T7 to T16 and as a sound B: each note from another place when RAND
	// says so, a loop for as long as it is held.
	void recordings()
	{
		Rig rig;
		constexpr uint8_t slot = 70;
		constexpr uint8_t track = 12, rec = ed::g_mmRecPlay;	// T7
		check(fna::loadRecordings(), "the recordings are all there");
		{
			const auto drawn = mdNative::monomachineWaves().recordings;
			const auto& sets = *fna::recordings();
			bool same = drawn.size() == static_cast<size_t>(sets.setCount);
			for(size_t s = 0; s < static_cast<size_t>(sets.setCount); ++s)
			{
				const auto& pcm = sets.find(static_cast<int>(s), 6000)->pcm;
				constexpr size_t parts = 64;
				std::array<double, parts> high{};
				double top = 1;
				for(size_t i = 0; i < pcm.size(); ++i)
				{
					auto& h = high[i * parts / pcm.size()];
					h = std::max(h, std::abs(static_cast<double>(pcm[i])));
					top = std::max(top, h);
				}
				std::string line;
				for(const double h : high)
				{
					char digits[8];
					std::snprintf(digits, sizeof(digits), "%02x", static_cast<unsigned>(std::lround(h / top * 255)) & 0xffu);
					line += digits;
				}
				if(s < drawn.size() && drawn[s] == line)
					continue;
				same = false;
				std::printf("\t\t\t\"%s\",\n", line.c_str());
			}
			check(same, "the editors draw the recordings as they are (else: the lines for nativeWaves.cpp)");
		}
		constexpr size_t part = 32768;
		auto k = rig.sine(slot);
		k.tracks[0].pages[1] = {0, 127, 127, 0, 64, 60, 64, 0};	// it holds
		for(auto& l : k.more)
			for(auto& t : l.tracks)
				t.pages = k.tracks[0].pages;
		rig.send(ed::encodeMmKitAll(k));
		rig.send(ed::mmLoadKit(slot));
		const auto own = [&](const ed::MmOwn _kind, const Bytes& _data)
		{
			rig.send(ed::mmOwn(_kind, _data));
			rig.run(64);
		};
		own(ed::MmOwn::Machine, {0, rec, 0});
		check(rig.mm.workingKit().machines[0] != rec, "T1 goes to a real Monomachine: it does not take REC-PLAY");
		own(ed::MmOwn::Machine, {ed::mmSecondOf(0), rec, 0});
		check(rig.mm.workingKit().more[ed::mmLayerOf(ed::mmSecondOf(0))].machines[ed::mmLayerTrack(ed::mmSecondOf(0))] == rec, "T1's sound B takes it");
		own(ed::MmOwn::Machine, {track, rec, 0});
		check(rig.mm.workingKit().more[0].machines[0] == rec, "T7 takes it");
		const auto value = [&](const uint8_t _param, const int _value) { own(ed::MmOwn::Param, {track, 0, _param, static_cast<uint8_t>(_value)}); };
		const auto play = [&](const uint8_t _note, const size_t _wait = 0)
		{
			own(ed::MmOwn::Channel, {track, 1, _note, 100});
			for(size_t w = 0; w < _wait; ++w)
				rig.run(part);
			rig.run(part);
			auto heard = rig.left;
			own(ed::MmOwn::Channel, {track, 0, _note, 0});
			rig.run(part);
			return heard;
		};
		const auto level = [](const std::vector<float>& _x) { double sum = 0; for(const auto v : _x) sum += v * v; return db(std::sqrt(sum / static_cast<double>(_x.size()))); };
		constexpr const char* names[]{"bottles", "mute", "horn", "trombone", "glasses", "clarinet", "flute", "marimba", "vibraphone", "tubes", "harp", "tongue",
			"crotales", "harmonium", "bass", "violins", "cellos", "ebow", "violas", "voices", "wood", "kalimba", "upright", "toybell"};
		value(2, 0);
		value(4, 127);
		for(int set = 0; set < 24; ++set)
		{
			value(0, ed::mmEnumValue(set, 24));
			value(3, 100);
			const uint8_t note = set == 12 || set == 23 ? 86 : set == 4 || set == 6 || set == 17 ? 69 : set == 16 ? 45 : set == 14 ? 40 : 57;
			const auto x = play(note);
			double best = 0, at = 0;
			const int octave = set == 9 ? 12 : 0;	// a tubular bell has no partial at the note one hears, but at its double
			for(double cents = -300; cents <= 300; cents += 10)
				if(const auto v = tone(x, note + octave + cents / 100, 0, x.size()); v > best)
				{
					best = v;
					at = cents;
				}
			std::printf("  %-11s %6.1f dB, %4.0f cents from the note\n", names[set], level(x), at);
			check(level(x) > -45, std::string(names[set]) + " sound");
			if(set != 20)
				check(std::abs(at) <= 20, std::string(names[set]) + " are in tune");
		}
		for(int old = 0; old < 6; ++old)
			check(ed::mmEnumIndex(ed::mmEnumValue(old, 6), 24) == old * 4, "a sound from when there were six recordings keeps its own");
		for(int old = 0; old < 12; ++old)
			check(ed::mmEnumIndex(ed::mmEnumValue(old, 12), 24) == old * 2, "a sound from when there were twelve keeps its own");
		value(0, ed::mmEnumValue(4, 24));	// the glasses
		check(level(play(60, 12)) > -45, "LOOP holds a note for ten seconds");
		value(3, 0);
		check(level(play(72, 12)) < -80, "without it the recording ends");
		value(3, 100);
		const auto apart = [&]
		{
			const auto a = play(65), b = play(65);
			double sum = 0;
			for(size_t i = 0; i < a.size(); ++i)
				sum += std::pow(a[i] - b[i], 2);
			return db(std::sqrt(sum / static_cast<double>(a.size()))) - level(a);
		};
		const auto same = apart();
		value(2, 100);
		const auto other = apart();
		std::printf("  two notes differ by %.1f dB, with RAND by %.1f dB\n", same, other);
		check(other > -10, "RAND: every note starts somewhere else");
	}

	// The original's kits, patterns and songs in place of the starter's (nativeOriginalContent.h)
	// T7-T16, this engine's own.
	// A track's sound B, BLEND, DRIVE, WIDE and SPACE (elektronData/mmLayers.h)
	void secondSounds()
	{
		Rig rig;
		constexpr uint8_t slot = 70, tune = 48;
		constexpr size_t part = 16384;
		auto k = rig.sine(slot);
		k.tracks[0].pages[1] = {0, 127, 127, 0, 64, 60, 64, 0};	// it holds
		for(auto& l : k.more)
			for(auto& t : l.tracks)
				t.pages = k.tracks[0].pages;
		rig.send(ed::encodeMmKitAll(k));
		rig.send(ed::mmLoadKit(slot));
		const auto own = [&](const ed::MmOwn _kind, const Bytes& _data) { rig.send(ed::mmOwn(_kind, _data)); };
		const auto value = [&](const uint8_t _track, const ed::MmSecond _which, const uint8_t _value)
		{
			own(ed::MmOwn::Nrpn, {static_cast<uint8_t>(ed::mmSecondOf(_track)), static_cast<uint8_t>(0x38 + _which), _value});
		};
		struct Heard { double first = 0, third = 0, side = 0; };
		std::vector<float> right;
		const auto held = [&]
		{
			rig.run(part);
			right.clear();
			rig.run(part, [&] { right.insert(right.end(), rig.buffers[1].begin(), rig.buffers[1].end()); });
			Heard h{tone(rig.left, tune, 0, part), tone(rig.left, tune + 19.02, 0, part), 0};
			for(size_t i = 0; i < part; ++i)
				h.side += std::pow(rig.left[i] - right[i], 2);
			h.side = std::sqrt(h.side / part);
			return h;
		};
		const auto near = [](const double _a, const double _b) { return std::abs(db(_a) - db(_b)) < 0.7; };

		rig.send({0x90, tune, 100});
		const auto alone = held();
		check(alone.first > 0.02 && alone.third < 0.001, "T1 is a sine");
		// B with a silent machine: only the track's own share is heard
		own(ed::MmOwn::Machine, {24, 0, 0});
		value(0, ed::MmSecondOn, 1);
		check(near(held().first, alone.first * std::sqrt(0.5)), "BLEND in the middle: 3 dB less of A");
		value(0, ed::MmSecondBlend, 0);
		check(near(held().first, alone.first), "BLEND at 0: A as it is without B");
		value(0, ed::MmSecondBlend, 127);
		check(held().first < 0.001, "BLEND at 127: nothing of A");
		// a saw as B: its third harmonic
		own(ed::MmOwn::Machine, {24, 4, 0});
		rig.send({0x80, tune, 0});
		rig.run(part);
		rig.send({0x90, tune, 100});
		const auto b = held();
		check(b.third > 0.003, "the track's note plays B: " + std::to_string(db(b.third)));
		value(0, ed::MmSecondBlend, 64);
		const auto both = held();
		check(near(both.third, b.third * std::sqrt(0.5)), "and both in the middle");
		own(ed::MmOwn::Param, {24, 7, 0, 50});
		check(near(held().third, both.third * 0.25), "B's level is half, which is 12 dB as on the machine");
		own(ed::MmOwn::Param, {24, 2, 1, 0});
		own(ed::MmOwn::Param, {24, 2, 0, 0});
		own(ed::MmOwn::Param, {24, 2, 5, 0});
		check(held().third < both.third * 0.1, "B's filter closes while it is held");
		own(ed::MmOwn::Param, {24, 2, 1, 127});
		own(ed::MmOwn::Param, {24, 7, 0, 100});
		rig.send({0xb0, ed::g_mmMuteCc, 1});
		const auto muted = held();
		check(muted.first < 1e-4 && muted.third < 1e-4, "the track's mute silences both");
		rig.send({0xb0, ed::g_mmMuteCc, 0});
		rig.send({0x80, tune, 0});
		rig.run(part);
		check(rig.run(part) < 1e-4, "a note off lets both go");

		// BLEND moves by itself, once in about half a second
		value(0, ed::MmSecondMove, 127);
		value(0, ed::MmSecondSpeed, 96);
		rig.send({0x90, tune, 100});
		rig.run(part);
		rig.run(44100);
		double least = 1, most = 0;
		for(size_t at = 0; at + 2048 <= rig.left.size(); at += 1024)
		{
			const auto level = tone(rig.left, tune + 19.02, at, 2048);
			least = std::min(least, level);
			most = std::max(most, level);
		}
		check(most > 0.8 * b.third && least < 0.1 * b.third, "BLEND moves: " + std::to_string(db(least)) + " to " + std::to_string(db(most)));
		value(0, ed::MmSecondMove, 0);

		// the track's effects, also without a sound B
		value(0, ed::MmSecondOn, 0);
		const auto dry = held();
		check(near(dry.first, alone.first) && dry.third < 0.001, "switched off: A alone again");
		value(0, ed::MmSecondDrive, 100);
		const auto driven = held();
		check(driven.third > 5 * dry.third && driven.third > 0.002, "DRIVE: " + std::to_string(db(driven.third)));
		std::printf("  alone %.1f dB, driven %.1f dB\n", db(dry.first), db(driven.first));
		value(0, ed::MmSecondDrive, 0);
		check(near(held().first, dry.first) && held().third < 0.001, "DRIVE at 0: as before");
		value(0, ed::MmSecondWide, 127);
		const auto wide = held();
		std::printf("  WIDE: side %.1f dB\n", db(wide.side));
		check(dry.side < 0.05 * alone.first && wide.side > 0.1 * alone.first, "WIDE: the sides differ");
		value(0, ed::MmSecondWide, 0);
		value(0, ed::MmSecondSpace, 127);
		rig.run(44100);
		rig.send({0x80, tune, 0});
		rig.run(part);
		const auto tail = rig.run(part);
		std::printf("  SPACE: %.1f dB after the note\n", db(tail));
		check(tail > 1e-3, "SPACE goes on behind the note");
		value(0, ed::MmSecondSpace, 0);
		rig.run(44100 * 8);
		check(rig.run(part) < 1e-3, "and ends");

		// what makes it worn and alive (page 8 of the sound B)
		const auto texture = [&](const ed::MmTexture _which, const uint8_t _value)
		{
			own(ed::MmOwn::Nrpn, {24, static_cast<uint8_t>(0x40 + _which), _value});
		};
		const auto level = [&](const size_t _from, const size_t _frames)
		{
			double sum = 0;
			for(size_t i = _from; i < _from + _frames; ++i)
				sum += rig.left[i] * rig.left[i];
			return std::sqrt(sum / static_cast<double>(_frames));
		};
		rig.send({0x90, tune, 100});
		const auto clean = held();
		// all but the note itself: a sine of its pitch falls out of this difference
		const auto rest = [&]
		{
			held();
			const double turn = 2 * std::cos(2 * 3.14159265358979 * 440 * std::pow(2.0, (tune - 69) / 12.0) / 44100);
			double sum = 0;
			for(size_t i = 2; i < part; ++i)
				sum += std::pow(rig.left[i] - turn * rig.left[i - 1] + rig.left[i - 2], 2);
			return std::sqrt(sum / part);
		};
		const auto quiet = rest();
		for(uint8_t kind = 0; kind < ed::g_mmTextureKinds; kind = static_cast<uint8_t>(kind < 20 ? kind + 1 : kind + 15))
		{
			texture(ed::MmTextureKind, kind);
			texture(ed::MmTextureNoise, 100);
			rig.run(22050);
			const auto bed = rest();
			std::printf("  NOISE %d: %.1f dB under the sound\n", kind, db(clean.first) - 3 - db(bed));
			check(bed > 5 * quiet && bed < clean.first, "NOISE plays along");
		}
		texture(ed::MmTextureKind, 1);
		rig.send({0x80, tune, 0});
		rig.run(44100 * 12);
		check(rig.run(part) < 1e-5, "NOISE ends with the sound");
		texture(ed::MmTextureNoise, 0);
		texture(ed::MmTextureBreathe, 127);
		texture(ed::MmTextureRate, 96);		// about 1.9 breaths a second
		rig.send({0x90, tune, 100});
		rig.run(44100);
		rig.run(44100 * 3);
		least = 1;
		most = 0;
		for(size_t at = 0; at + 1024 <= rig.left.size(); at += 1024)
		{
			least = std::min(least, level(at, 1024));
			most = std::max(most, level(at, 1024));
		}
		std::printf("  BREATHE: %.1f to %.1f dB\n", db(least), db(most));
		check(most > 2 * least && most > 0.4 * clean.first, "BREATHE opens and closes the sound");
		texture(ed::MmTextureBreathe, 0);
		// VARY: how much of each note is there after 60 ms
		const auto starts = [&]
		{
			double low = 1, high = 0;
			for(int i = 0; i < 12; ++i)
			{
				rig.send({0x80, tune, 0});
				rig.run(22050);
				rig.send({0x90, tune, 100});
				rig.run(44100 / 4);
				const auto now = level(rig.mm.latency() + 2200, 1024);
				low = std::min(low, now);
				high = std::max(high, now);
			}
			std::printf("  starts: %.1f to %.1f dB\n", db(low), db(high));
			return db(high) - db(low);
		};
		check(starts() < 1, "every note starts the same");
		texture(ed::MmTextureVary, 127);
		check(starts() > 6, "VARY: every note starts differently");
		texture(ed::MmTextureVary, 0);
		texture(ed::MmTextureWear, 127);
		rig.run(22050);
		check(held().third > 10 * clean.third, "WEAR: the tape saturates");
		texture(ed::MmTextureWear, 0);
		rig.run(22050);
		// a note in a silence: in tune from its start (the tape's delay that came in with it made it 35 cents flat), hardly late
		for(const auto which : {ed::MmTextureVary, ed::MmTextureWear})
		{
			texture(which, 40);
			for(int i = 0; i < 2; ++i)
			{
				rig.send({0x80, tune, 0});
				rig.run(44100);
				rig.send({0x90, tune, 100});
				rig.run(44100 / 2);
				const auto& x = rig.left;
				// the time of sixteen waves, from crossing zero upwards to crossing it again
				const auto crossing = [&](size_t _at)
				{
					while(_at + 1 < x.size() && !(x[_at] <= 0 && x[_at + 1] > 0))
						++_at;
					return static_cast<double>(_at) - x[_at] / (x[_at + 1] - x[_at]);
				};
				const auto wave = 44100.0 / (440.0 * std::pow(2.0, (tune - 69) / 12.0));
				const auto from = crossing(rig.mm.latency() + 3000);
				const auto to = crossing(static_cast<size_t>(from + 15.5 * wave));
				const auto cents = -1200 * std::log2((to - from) / (16 * wave));
				std::printf("  note start: %.1f cents\n", cents);
				check(std::abs(cents) < 12, "VARY and WEAR: a note starts in tune");
			}
			texture(which, 0);
			rig.run(22050);
		}
		const auto again = held();
		check(near(again.first, clean.first) && again.third < 0.001, "all at 0: as before");
		rig.send({0x80, tune, 0});
		rig.run(part);

		// in a pattern, on T16, with TRIG POS: T1's notes play T16's B
		rig.send(ed::mmLoadKit(slot));
		own(ed::MmOwn::Machine, {39, 4, 0});
		value(21, ed::MmSecondOn, 1);
		value(21, ed::MmSecondBlend, 127);
		auto p = blankMonoPattern(slot);
		p.length = 16;
		auto& q = p.more[1];
		q.amp[3] = q.filter[3] = q.lfo[3] = q.pitch[3] = ed::mmStepBit(0);
		q.notes[3][0] = tune;
		q.noteOff[3] = ed::mmStepBit(8);
		ed::mmSyncLayers(p);
		rig.send(ed::encodeMmPatternAll(p));
		rig.send(ed::mmLoadPattern(slot));
		rig.run(4096);
		const auto step = static_cast<size_t>(44100.0 * 60 / 120 / 4);
		const auto playsAt = [&](const size_t _step)
		{
			return tone(rig.left, tune + 19.02, rig.mm.latency() + _step * step + 600, 2 * step) > 0.004;
		};
		value(21, ed::MmSecondOn, 1);		// LOAD PATTERN brought the kit of the slot back
		value(21, ed::MmSecondBlend, 127);
		own(ed::MmOwn::Machine, {39, 4, 0});
		rig.run(256);
		rig.mm.play();
		rig.run(16 * step);
		check(playsAt(2) && !playsAt(11), "T16's step plays its B until its NOTE OFF");
		rig.mm.stop();
		rig.run(44100);

		// kept with the kit, in the state, and in what an older version reads
		const auto kit = rig.mm.workingKit();
		check(kit.more.size() == ed::g_mmKitLayers && kit.more[4].machines[3] == 4 && kit.more[4].tracks[3].midi[1] == 127, "the working kit has it");
		rig.send(ed::mmSaveKit(slot));
		rig.run(256);
		check(ed::decodeMmKitAll(rig.ask(ed::mmOwn(ed::MmOwn::Request, {0x53, slot}))) == kit, "asked for: the kit with its sounds B");
		std::vector<uint8_t> state;
		rig.mm.getState(state);
		Rig other;
		check(other.mm.setState(state.data(), state.size()) && other.mm.workingKit() == kit, "a project keeps it");
		other.run(4096);
		other.mm.play();
		other.run(16 * step);
		rig.left = other.left;
		check(playsAt(2), "and plays it");
		own(ed::MmOwn::Machine, {39, 13, 1});
		rig.run(256);
		check(rig.mm.workingKit().more[4].machines[3] == 4, "an FX machine is no sound B");
	}

	void moreTracks()
	{
		Rig rig;
		const auto slot = uint8_t{90};
		auto k = rig.sine(slot);
		for(size_t l = 0; l < ed::g_mmLayers; ++l)
			k.more[l].tracks = k.tracks;
		rig.send(ed::encodeMmKitAll(k));
		auto p = blankMonoPattern(slot);
		p.length = 16;
		// a note on every track, each on a step and a pitch of its own
		for(int t = 0; t < 16; ++t)
		{
			auto& q = t < 6 ? p : p.more[static_cast<size_t>(t) / 6 - 1];
			const auto i = static_cast<size_t>(t) % 6;
			q.amp[i] = q.filter[i] = q.lfo[i] = q.pitch[i] = ed::mmStepBit(static_cast<size_t>(t));
			q.notes[i][static_cast<size_t>(t)] = static_cast<uint8_t>(48 + t);
			q.noteOff[i] = ed::mmStepBit(static_cast<size_t>(t + 1) % 16);
		}
		ed::mmSyncLayers(p);
		rig.send(ed::encodeMmPatternAll(p));
		rig.send(ed::mmLoadPattern(slot));
		rig.run(4096);
		const auto step = static_cast<size_t>(44100.0 * 60 / 120 / 4);
		// the notes that sound in one pass, each on its step
		const auto played = [&](const std::string& _what, const uint32_t _tracks)
		{
			rig.mm.play();
			const auto latency = rig.mm.latency();
			rig.run(16 * step + 8192);
			rig.mm.stop();
			const auto x = rig.left;
			rig.run(22016);
			for(size_t t = 0; t < 16; ++t)
			{
				const auto heard = tone(x, 48.0 + static_cast<double>(t), latency + t * step + 600, step - 900) > 0.01;
				check(heard == (((_tracks >> t) & 1) != 0), _what + ": T" + std::to_string(t + 1) + (heard ? " sounds" : " is silent"));
			}
		};
		played("every track", 0xffff);

		// messages by the editor's track numbers
		const auto own = [&](const ed::MmOwn _kind, const Bytes& _data) { rig.send(ed::mmOwn(_kind, _data)); };
		own(ed::MmOwn::Param, {12, 8, 0, 1});
		own(ed::MmOwn::Param, {21, 8, 0, 1});
		rig.run(256);
		check(rig.mm.status().mutes == ((1u << 12) | (1u << 21)), "the mutes of T7 and T16");
		played("T7 and T16 muted", 0xffffu & ~((1u << 6) | (1u << 15)));
		own(ed::MmOwn::Param, {12, 8, 0, 0});
		own(ed::MmOwn::Param, {21, 8, 0, 0});
		own(ed::MmOwn::Param, {13, 7, 0, 0});	// T8's level
		own(ed::MmOwn::Param, {14, 2, 3, 77});
		own(ed::MmOwn::Nrpn, {15, 0x42, 99});
		own(ed::MmOwn::Machine, {16, 4, 1});
		own(ed::MmOwn::Machine, {17, 13, 1});
		own(ed::MmOwn::Routing, {17, 2, 5});
		rig.run(256);
		const auto& w = rig.mm.workingKit();
		check(w.more[0].levels[1] == 0 && w.more[0].tracks[2].pages[2][3] == 77 && w.more[0].tracks[3].multiEnv[2] == 99, "values of T8, T9, T10");
		check(w.more[0].machines[4] == 4 && w.more[0].tracks[4].pages == monomachineStart(4), "a machine on T11");
		check(w.more[0].machines[5] == 13 && ed::mmRoutingOutputs(w.more[0].routing[5]) == 2 && ed::mmKitInput(w.more[0], 5) == 5, "an FX machine on T12, its output and input");
		check(w.machines == k.machines && w.tracks == k.tracks, "T1-T6 are as they were");
		rig.send(ed::mmLoadKit(slot));
		rig.run(256);
		check(rig.mm.workingKit().more[0].levels[1] == 100, "LOAD KIT brings T7-T16 back too");

		// a machine's request gets the machine's dump, the editor's gets everything
		const auto plain = rig.ask(ed::mmPatternRequest(slot));
		const auto all = rig.ask(ed::mmOwn(ed::MmOwn::Request, {0x68, slot}));
		check(plain == ed::encodeMmPattern(p) && all == ed::encodeMmPatternAll(p) && plain != all, "both forms of a pattern");
		check(rig.ask(ed::mmOwn(ed::MmOwn::Request, {0x53, slot})) == ed::mmDocument(ed::encodeMmKitAll(k)), "the kit with T7-T16");
		check(rig.ask(ed::mmOwn(ed::MmOwn::Request, {0x53, 91})) == ed::mmDocument(ed::encodeMmKit(blankMonoKit(91))), "a kit without them: the machine's dump, said to be all");

		// in focus: the AUTO channel plays it
		own(ed::MmOwn::Select, {20});
		check(rig.statusOf(ed::MmStatus::AudioTrack) == 20, "T15 is in focus");
		const auto automatic = rig.mm.global().autoChannel;
		rig.send({static_cast<uint8_t>(0x90 | automatic), 72, 100});
		rig.run(8192);
		check(tone(rig.left, 72, 2048, 6000) > 0.01, "the AUTO channel plays T15");
		rig.send({static_cast<uint8_t>(0x80 | automatic), 72, 0});
		own(ed::MmOwn::Channel, {21, 1, 74, 100});
		rig.run(8192);
		check(tone(rig.left, 74, 2048, 6000) > 0.01, "a note for T16");
		own(ed::MmOwn::Channel, {21, 0, 74, 0});
		rig.run(22016);

		// TRIG POS across the layers: T7 plays T16's notes too
		auto linked = k;
		linked.more[0].trigPos[0] = 15;
		linked.more[0].levels[0] = 0;
		rig.send(ed::encodeMmKitAll(linked));
		rig.send(ed::mmLoadKit(slot));
		rig.run(256);
		own(ed::MmOwn::Channel, {12, 1, 76, 100});
		rig.run(8192);
		check(tone(rig.left, 76, 2048, 6000) > 0.01, "T7's note plays T16");
		own(ed::MmOwn::Channel, {12, 0, 76, 0});
		rig.send(ed::encodeMmKitAll(k));
		rig.send(ed::mmLoadKit(slot));
		rig.run(22016);

		// MULTI TRIG leaves tracks out that the kit never used
		{
			Rig fresh;
			auto quiet = fresh.sine(3);
			quiet.levels.fill(0);
			fresh.send(ed::encodeMmKitAll(quiet));
			fresh.send(ed::mmLoadKit(3));
			fresh.run(4096);
			const auto channel = fresh.mm.global().multiTrigChannel;
			fresh.send({static_cast<uint8_t>(0x90 | channel), 60, 100});
			check(fresh.run(8192) < 1e-4, "MULTI TRIG: T7-T16 of a kit without them are silent");
			fresh.send({static_cast<uint8_t>(0x80 | channel), 60, 0});
			fresh.send(ed::mmOwn(ed::MmOwn::Machine, {18, 4, 1}));
			fresh.run(256);
			fresh.send({static_cast<uint8_t>(0x90 | channel), 60, 100});
			check(fresh.run(8192) > 1e-3, "and one with a machine of its own plays");
		}

		// a song row's mutes and transposes
		{
			namespace r = ed::mmSongRow;
			auto song = ed::MmSong{};
			song.position = 5;
			auto& row = song.rows[0].bytes;
			row[r::g_pattern] = slot;
			row[r::g_length] = 16;
			row[r::g_tempo] = row[r::g_tempo + 1] = 0xff;
			song.rows[1].bytes[r::g_pattern] = ed::MmSong::g_end;
			ed::mmAddLayers(song);
			song.more[0].rows[0].bytes[r::g_mutes] = 0x3f;
			song.more[1].rows[0].bytes[r::g_mutes] = 0x07;
			song.more[1].rows[0].bytes[r::g_trackTranspose + 3] = 12;
			rig.send(ed::encodeMmSongAll(song));
			rig.send(ed::mmLoadSong(5));
			rig.send(ed::mmSetStatus(ed::MmStatus::SongMode, 1));
			rig.run(256);
			rig.mm.play();
			const auto latency = rig.mm.latency();
			rig.run(16 * step + 8192);
			check(tone(rig.left, 75, latency + 15 * step + 600, step - 900) > 0.01, "the row transposes T16 an octave up");
			check(tone(rig.left, 54, latency + 6 * step + 600, step - 900) < 0.01 && tone(rig.left, 62, latency + 14 * step + 600, step - 900) < 0.01, "and mutes T7-T15");
			rig.mm.stop();
			rig.send(ed::mmSetStatus(ed::MmStatus::SongMode, 0));
			for(uint8_t t = 12; t < 22; ++t)
				own(ed::MmOwn::Param, {t, 8, 0, 0});
			rig.run(256);
			check(rig.ask(ed::mmOwn(ed::MmOwn::Request, {0x6a, 5})) == ed::mmDocument(ed::encodeMmSongAll(song)), "the song comes back");
		}

		// recording
		{
			auto empty = blankMonoPattern(91);
			empty.kit = slot;
			ed::mmSyncLayers(empty);
			rig.send(ed::encodeMmPatternAll(empty));
			rig.send(ed::mmLoadPattern(91));
			own(ed::MmOwn::Select, {19});
			rig.run(256);
			rig.mm.recordSteps();
			own(ed::MmOwn::Channel, {19, 1, 50, 100});
			own(ed::MmOwn::Channel, {19, 1, 53, 100});
			own(ed::MmOwn::Channel, {19, 0, 50, 0});
			own(ed::MmOwn::Channel, {19, 0, 53, 0});
			rig.run(256);
			rig.mm.pressRecord();
			const auto& q = rig.mm.pattern(91);
			check(q.more[1].notes[1][0] == 50 && q.more[1].chordNoteCount == 1 && q.amp == empty.amp && q.more[0] == empty.more[0], "STEP RECORDING on T14, a chord");
			rig.mm.recordLive();
			rig.run(step * 3 + step / 4);
			own(ed::MmOwn::Param, {19, 2, 1, 33});
			rig.run(256);
			rig.mm.stop();
			check(ed::mmLockParams(rig.mm.pattern(91).more[1]).size() == 1 && rig.mm.pattern(91).lockRowCount == 0, "LIVE RECORDING locks T14's value");
		}

		// the state
		{
			Bytes state;
			own(ed::MmOwn::Param, {21, 8, 0, 1});
			own(ed::MmOwn::Param, {15, 1, 1, 12});
			rig.run(256);
			rig.mm.getState(state);
			Monomachine other;
			check(other.setState(state.data(), state.size()), "the state is taken");
			check(other.workingKit() == rig.mm.workingKit() && other.pattern(slot) == rig.mm.pattern(slot) && other.pattern(91) == rig.mm.pattern(91)
				&& other.status().mutes == rig.mm.status().mutes, "T7-T16 come back with it");
			Bytes again;
			other.getState(again);
			check(again == state, "and give the same state");

			// a version from before T7-T16 passes over the small letters: it has T1-T6 of everything
			Bytes old(state.begin(), state.begin() + 4);
			size_t more = 0;
			for(size_t at = 4; at + 5 <= state.size();)
			{
				const auto size = 5 + (size_t{state[at + 1]} | size_t{state[at + 2]} << 8 | size_t{state[at + 3]} << 16 | size_t{state[at + 4]} << 24);
				if(state[at] >= 'a')
					++more;
				else
				{
					check(state[at + 5] != 0xf0 || state[at + 6] != 0x7d, "no message of our own where an older version reads");
					old.insert(old.end(), state.begin() + static_cast<ptrdiff_t>(at), state.begin() + static_cast<ptrdiff_t>(at + size));
				}
				at += size;
			}
			Monomachine six;
			check(more > 2 && six.setState(old.data(), old.size()), "the state without them is taken");
			{
				// the kit that plays with a damaged part for T7-T16: its six tracks stay
				auto torn = state;
				for(size_t at = 4; at + 5 <= torn.size();)
				{
					const auto size = 5 + (size_t{torn[at + 1]} | size_t{torn[at + 2]} << 8 | size_t{torn[at + 3]} << 16 | size_t{torn[at + 4]} << 24);
					if(torn[at] == 'k')
						std::fill(torn.begin() + static_cast<ptrdiff_t>(at + 5), torn.begin() + static_cast<ptrdiff_t>(at + size), uint8_t{0});
					at += size;
				}
				Monomachine part;
				check(part.setState(torn.data(), torn.size()) && part.workingKit().machines == rig.mm.workingKit().machines
					&& part.workingKit().tracks == rig.mm.workingKit().tracks, "a damaged part for T7-T16 leaves T1-T6 of the kit that plays");
			}
			check(six.workingKit().levels == rig.mm.workingKit().levels && six.workingKit().machines == rig.mm.workingKit().machines
				&& six.pattern(slot).amp == rig.mm.pattern(slot).amp && six.pattern(slot).more[0].amp == decltype(six.pattern(slot).amp){}, "and has T1-T6 alone");
		}
		// POLY on T7
		own(ed::MmOwn::Param, {21, 8, 0, 0});
		own(ed::MmOwn::Select, {12});
		rig.send(ed::mmSetStatus(ed::MmStatus::Poly, 1));
		for(const uint8_t n : {60, 64, 67})
			own(ed::MmOwn::Channel, {12, 1, n, 100});
		rig.run(8192);
		check(tone(rig.left, 60, 2048, 6000) > 0.005 && tone(rig.left, 64, 2048, 6000) > 0.005 && tone(rig.left, 67, 2048, 6000) > 0.005, "POLY: a chord on T7");
	}

	// POLY: free tracks play the chord with the sound of the track in focus, the others play on, the kit keeps its sounds.
	// Mix's meters: each track's own peak, as loud as it is at the output, a chord's voices for the track that is played
	void trackPeaks()
	{
		Rig rig;
		rig.send(ed::encodeMmKit(rig.sine(20)));
		rig.send(ed::mmLoadKit(20));
		rig.run(44100);
		const auto played = [&](const std::initializer_list<uint8_t> _notes)
		{
			rig.mm.takeTrackPeaks();
			for(const auto n : _notes)
				rig.send({0x92, n, 100});		// T3
			std::array<float, Monomachine::g_tracks> most{};
			float out = 0;
			for(int i = 0; i < 100; ++i)
			{
				rig.run(256);
				for(const auto* c : {&rig.buffers[0], &rig.buffers[1]})
					for(const float s : *c)
						out = std::max(out, std::fabs(s));
				const auto now = rig.mm.takeTrackPeaks();
				for(size_t t = 0; t < most.size(); ++t)
					most[t] = std::max(most[t], now[t]);
			}
			for(const auto n : _notes)
				rig.send({0x82, n, 0});
			rig.run(44100);
			std::printf("  out %.3f, T3 %.3f\n", out, most[2]);
			bool alone = most[2] > 0.01f;
			for(size_t t = 0; t < most.size(); ++t)
				alone = alone && (t == 2 || most[t] < 0.001f);
			check(alone, "T3 alone has a level");
			return most[2] / std::max(out, 1e-6f);
		};
		const auto ratio = played({60});
		check(ratio > 0.9f && ratio < 1.1f, "about as loud as at the output: " + std::to_string(ratio));
		rig.send(ed::mmSetStatus(ed::MmStatus::AudioTrack, 2));
		rig.send(ed::mmSetStatus(ed::MmStatus::Poly, 1));
		rig.run(256);
		played({60, 64, 67});
		rig.run(44100 * 2);
		rig.mm.takeTrackPeaks();
		rig.run(256);
		rig.mm.takeTrackPeaks();	// what was gathered up to the last call
		rig.run(4096);
		const auto rest = rig.mm.takeTrackPeaks();
		check(*std::max_element(rest.begin(), rest.end()) < 0.01f, "silence falls back to nothing");
	}

	void chords()
	{
		constexpr size_t step = 5512;
		Rig rig;
		rig.send(ed::mmSetTempo(120));
		auto k = rig.sine(20);
		for(size_t t = 0; t < 6; ++t)
			k.trigPos[t] = 0xff;
		rig.send(ed::encodeMmKit(k));
		auto p = blankMonoPattern(20);
		p.length = 16;
		p.kit = 20;
		for(const size_t s : {0, 4, 8, 12})		// T2 plays C3
		{
			p.amp[1] |= ed::mmStepBit(s);
			p.filter[1] |= ed::mmStepBit(s);
			p.lfo[1] |= ed::mmStepBit(s);
			p.pitch[1] |= ed::mmStepBit(s);
			p.notes[1][s] = 48;
		}
		rig.send(ed::encodeMmPattern(p));
		rig.send(ed::mmLoadPattern(20));
		rig.run(256);
		const auto kit = rig.mm.workingKit();
		const auto level = [&](const int _note) { return tone(rig.left, _note, 2 * step, 3 * step); };
		const auto keys = [&](const std::initializer_list<uint8_t> _notes, const uint8_t _velocity)
		{
			for(const auto n : _notes)
				rig.send({0x92, n, _velocity});		// T3
		};
		const auto held = [&](const std::initializer_list<uint8_t> _notes)
		{
			keys(_notes, 100);
			rig.run(16 * step);
			std::vector<double> l;
			for(const auto n : _notes)
				l.push_back(level(n));
			l.push_back(level(48));
			keys(_notes, 0);
			rig.run(16 * step);
			return l;
		};
		rig.mm.play();
		rig.run(16 * step);
		const auto mono = held({72});
		check(mono[0] > 0.01 && mono[1] > 0.01, "T3's key and T2's notes");
		rig.send(ed::mmOwn(ed::MmOwn::Select, {2}));
		rig.send(ed::mmSetStatus(ed::MmStatus::Poly, 1));
		rig.run(16 * step);
		const auto one = held({72});
		check(std::abs(db(one[0]) - db(mono[0])) < 0.5, "one key is as loud, " + std::to_string(db(one[0]) - db(mono[0])) + " dB");
		check(std::abs(db(one[1]) - db(mono[1])) < 0.5, "T2 plays on");
		const auto three = held({72, 76, 79});
		for(size_t i = 0; i < 3; ++i)
		{
			const auto less = db(three[i]) - db(mono[0]);
			std::printf("  key %zu of 3: %.1f dB\n", i + 1, less);
			check(less < -2 && less > -5, "three keys sound, each quieter: " + std::to_string(less));
		}
		check(std::abs(db(three[3]) - db(mono[1])) < 0.5, "and T2 plays on");
		const auto again = held({72});
		check(std::abs(db(again[0]) - db(mono[0])) < 0.5, "one key again: its level is back");
		check(rig.mm.workingKit() == kit, "the kit is as it was");
		keys({72, 76}, 100);
		rig.run(4 * step);
		rig.send(ed::mmSetStatus(ed::MmStatus::Poly, 0));
		rig.run(16 * step);
		check(level(72) < 0.05 * mono[0] && level(76) < 0.05 * mono[0] && level(48) > 0.01, "POLY off lets the chord go");

		// a track with notes lends itself to nobody, also when only the pattern that waits has them
		const auto voices = [&](const ed::MmPattern& _p, const ed::MmPattern* _next = nullptr)
		{
			std::string s;
			for(const auto v : ed::mmChordVoices(rig.mm.workingKit(), _p, _next, 2))
				s += std::to_string(v + 1) + " ";
			return s;
		};
		check(voices(p) == "3 7 8 9 10 11 ", "T7 to T11 first: " + voices(p));
		auto full = p;
		ed::mmAddLayers(full);
		for(size_t t = 6; t < 16; ++t)
			if(t != 14)
				full.more[t / 6 - 1].amp[t % 6] = 1;
		check(voices(full) == "3 15 1 4 5 6 ", "then the others that are free: " + voices(full));
		check(voices(p, &full) == voices(full), "and the pattern that waits counts");
	}

	// setExtras: without them the machine plays what the original has, and nothing of the rest is lost.
	void extras()
	{
		constexpr uint8_t slot = 20;
		constexpr size_t step = 5512;
		Rig all, plain;		// plain: the same content without T7-T16 and the sounds B
		auto k = all.sine(slot);
		for(size_t t = 0; t < 6; ++t)
			k.trigPos[t] = 0xff;
		k.tracks[0].pages[1] = {0, 127, 127, 0, 64, 60, 64, 0};
		k.trigPos[1] = 6;	// T2 plays T7 too
		k.more[0].tracks[0].pages[1] = k.tracks[0].pages[1];
		k.more[2].machines[0] = 4;
		k.more[2].tracks[0].pages[1] = k.tracks[0].pages[1];
		k.more[2].tracks[0].midi = {1, 64, 40, 40, 80, 90, 100, 3};
		k.more[2].tracks[0].multiEnv = {90, 3, 60, 60, 70, 70};
		auto p = blankMonoPattern(slot);
		p.length = 16;
		p.kit = slot;
		ed::mmAddLayers(p);
		for(const auto& [t, s] : {std::pair<size_t, size_t>{0, 0}, {1, 4}})
			p.amp[t] = p.filter[t] = p.lfo[t] = p.pitch[t] = uint64_t{1} << s, p.notes[t][s] = static_cast<uint8_t>(60 + t);
		p.more[0].amp[0] = p.more[0].filter[0] = p.more[0].lfo[0] = p.more[0].pitch[0] = uint64_t{1} << 8;
		p.more[0].notes[0][8] = 79;
		const auto load = [&](Rig& _rig, const ed::MmKit& _k, const ed::MmPattern& _p)
		{
			_rig.send(ed::encodeMmKitAll(_k));
			_rig.send(ed::encodeMmPatternAll(_p));
			_rig.send(ed::mmLoadPattern(slot));
			_rig.run(256);
		};
		const auto stereo = [](Rig& _rig, const size_t _frames)
		{
			std::vector<float> x;
			_rig.run(_frames, [&] { for(const auto c : {0, 1}) x.insert(x.end(), _rig.buffers[c].begin(), _rig.buffers[c].end()); });
			return x;
		};
		auto six = ed::mmMachinePart(k);
		six.trigPos[1] = 0xff;
		all.mm.setExtras(false);
		load(all, k, p);
		load(plain, six, ed::mmMachinePart(p));
		const auto kit = all.mm.workingKit();
		check(kit.more == k.more, "off, the kit keeps T7-T16 and the sounds B");
		all.mm.play();
		plain.mm.play();
		const auto off = stereo(all, 16 * step);
		check(off == stereo(plain, 16 * step), "off, the kit plays bit for bit as one without extras");
		check(tone(all.left, 79, 8 * step, 2 * step) < 1e-4, "T7 is silent");
		all.mm.setExtras(true);
		stereo(all, 16 * step);
		check(tone(all.left, 79, 8 * step, 2 * step) > 0.003, "on again, T7 plays in the running pattern");
		check(all.mm.trackVoices(0) == 4 && all.mm.workingKit() == kit, "and the kit has its voices and values");
		all.send(ed::mmOwnSolo(true, 1u << 12, 0));	// T7 alone
		all.mm.setExtras(false);
		all.run(step);
		check(all.run(16 * step) > 0.003, "a solo of a track that is gone silences nobody");
		all.send(ed::mmOwnSolo(false, 0, 0));
		all.mm.stop();
		all.run(44100);

		// keys
		const auto keys = [&](const uint8_t _velocity) { for(const uint8_t n : {60, 64, 67}) all.send({0x90, n, _velocity}); };
		const auto sounding = [&] { int n = 0; for(const auto note : {60, 64, 67}) n += tone(all.left, note, 2048, 8192) > 0.003; return n; };
		keys(100);
		all.run(12288);
		check(sounding() == 1, "one track, one note: " + std::to_string(sounding()));
		keys(0);
		all.run(44100);
		all.send(ed::mmSetStatus(ed::MmStatus::Poly, 1));
		keys(100);
		all.run(12288);
		check(sounding() == 3, "POLY plays the chord: " + std::to_string(sounding()));
		keys(0);
		check(ed::mmChordVoices(k, p, nullptr, 2, false) == std::vector<uint8_t>{2, 0, 1, 3, 4, 5}, "POLY has the machine's six tracks, with notes or without");
		all.send(ed::mmSetStatus(ed::MmStatus::Poly, 0));
		all.send(ed::mmChannelFor(12, 0x90, 79, 100));
		all.run(12288);
		check(tone(all.left, 79, 2048, 8192) < 1e-4, "a key for T7 does nothing");
		check(all.mm.workingKit() == kit, "the kit is as it was");
	}

	// VOICES: a track that plays several notes by itself
	void trackVoices()
	{
		constexpr size_t step = 5512;
		Rig rig;
		rig.send(ed::mmSetTempo(120));
		auto k = rig.sine(20);
		for(size_t t = 0; t < 6; ++t)
			k.trigPos[t] = 0xff;
		k.tracks[0].pages[1] = {0, 127, 127, 0, 64, 60, 64, 0};	// it holds
		rig.send(ed::encodeMmKitAll(k));
		auto p = blankMonoPattern(20);
		p.length = 16;
		p.kit = 20;
		rig.send(ed::encodeMmPattern(p));
		rig.send(ed::mmLoadPattern(20));
		rig.run(256);
		const auto extra = [&](const size_t _track, const uint8_t _more)
		{
			rig.send(ed::mmOwn(ed::MmOwn::Nrpn, {static_cast<uint8_t>(ed::mmSecondOf(_track)), static_cast<uint8_t>(0x38 + ed::MmSecondVoices), _more}));
			rig.run(256);
		};
		std::vector<float> right;
		struct Heard { double left = 0, right = 0; };
		const auto held = [&](const std::initializer_list<uint8_t> _notes)
		{
			for(const auto n : _notes)
				rig.send({0x90, n, 100});
			right.clear();
			rig.run(4 * step, [&] { right.insert(right.end(), rig.buffers[1].begin(), rig.buffers[1].end()); });
			std::vector<Heard> h;
			for(const auto n : _notes)
				h.push_back({tone(rig.left, n, 2 * step, step), tone(right, n, 2 * step, step)});
			for(const auto n : _notes)
				rig.send({0x80, n, 0});
			rig.run(4 * step);
			return h;
		};
		const auto before = rig.mm.workingKit();
		const auto mono = held({60, 64, 67});
		check(mono[0].left > 0.005 && mono[1].left > 0.005 && mono[2].left > 0.005, "keys held together are a chord without VOICES too");
		check(rig.mm.trackVoices(0) == 1 && rig.mm.workingKit() == before, "and the kit keeps its VOICES");
		const auto glide = [&](const uint8_t _port) { rig.send(ed::mmOwn(ed::MmOwn::Param, {0, 1, 7, _port})); rig.run(256); };
		glide(1);
		const auto line = held({60, 64, 67});
		check(line[0].left < 1e-3 && line[1].left < 1e-3 && line[2].left > 0.01, "a sound with glide plays the last key");
		glide(before.tracks[0].pages[1][7]);
		check(rig.run(4096) < 1e-3, "and no key hangs");
		extra(0, 3);
		const auto kit = rig.mm.workingKit();
		const auto chord = held({60, 64, 67, 71});
		bool leftish = false, rightish = false;
		for(const auto& h : chord)
		{
			std::printf("  one of 4: left %.1f dB, right %.1f dB\n", db(h.left), db(h.right));
			check(h.left + h.right > 0.005, "four keys are four notes");
			leftish |= h.left > 1.15 * h.right;
			rightish |= h.right > 1.15 * h.left;
		}
		check(leftish && rightish, "spread to both sides");
		check(rig.run(4096) < 1e-3, "and all let go");
		check(rig.mm.workingKit() == kit, "the kit is as it was");
		// more keys than voices: no more than four sound
		const auto six = held({60, 62, 64, 65, 67, 69});
		size_t count = 0;
		for(const auto& h : six)
			count += h.left + h.right > 0.005;
		check(count == 4, "six keys on four voices: " + std::to_string(count));
		// 16 extra ones over the kit: three tracks of six and one of two, the next stays with one
		for(size_t t = 0; t < 5; ++t)
			extra(t, 5);
		rig.run(256);
		for(size_t t = 0; t < 5; ++t)
			check(rig.mm.trackVoices(t) == (t < 3 ? 6 : t == 3 ? 2 : 1), "voices of T" + std::to_string(t + 1) + ": " + std::to_string(rig.mm.trackVoices(t)));
		// the track under the fingers gets its own, whoever has them
		{
			const uint8_t channel = 4;
			for(const uint8_t n : {60, 64, 67})
				rig.send({static_cast<uint8_t>(0x90 | channel), n, 100});
			rig.run(4 * step);
			check(rig.mm.trackVoices(4) == 6 && tone(rig.left, 60, 2 * step, step) > 0.003 && tone(rig.left, 64, 2 * step, step) > 0.003, "a chord on the track that got none");
			for(const uint8_t n : {60, 64, 67})
				rig.send({static_cast<uint8_t>(0x80 | channel), n, 0});
			rig.run(4 * step);
			const auto left = rig.run(4096);
			check(left < 1e-3, "it is let go: " + std::to_string(left));
		}
		for(size_t t = 0; t < 5; ++t)
			extra(t, 0);

		rig.run(256);
		// a chord recorded on a track without VOICES plays as it was played: the kit gets them
		rig.mm.recordLive();
		rig.run(256);
		for(const uint8_t n : {60, 64, 67})
			rig.send({0x90, n, 100});
		rig.run(2 * step);
		for(const uint8_t n : {60, 64, 67})
			rig.send({0x80, n, 0});
		rig.run(step);
		rig.mm.stop();
		check(rig.mm.trackVoices(0) == 6, "a recorded chord keeps its voices: " + std::to_string(rig.mm.trackVoices(0)));
		rig.run(8 * step);
		rig.mm.play();
		rig.run(2 * step);
		check(tone(rig.left, 60, step, step / 2) > 0.003 && tone(rig.left, 64, step, step / 2) > 0.003, "and is heard from the pattern");
		rig.mm.stop();
		extra(0, 0);
		rig.run(8 * step);

		// a pattern's notes ring into each other, and its chords are chords
		auto ringing = p;
		for(const size_t s : {0, 2})
		{
			for(auto* m : {&ringing.amp, &ringing.filter, &ringing.lfo, &ringing.pitch})
				(*m)[0] |= ed::mmStepBit(s);
			ringing.notes[0][s] = s ? 67 : 60;
		}
		rig.send(ed::encodeMmPattern(ringing));
		rig.send(ed::mmLoadPattern(20));
		rig.run(256);
		const auto played = [&]
		{
			rig.send(ed::mmOwn(ed::MmOwn::Param, {0, 1, 3, 110}));	// its release
			rig.mm.play();
			rig.run(6 * step);
			const auto l = std::pair(tone(rig.left, 60, 4 * step, step), tone(rig.left, 67, 4 * step, step));
			rig.mm.stop();
			rig.run(step);
			return l;
		};
		const auto one = played();
		check(one.first < 1e-3 && one.second > 0.01, "one voice: the second note ends the first");
		extra(0, 1);
		const auto two = played();
		std::printf("  first note under the second: %.1f dB, %.1f dB\n", db(two.first), db(two.second));
		check(two.first > 0.005 && two.second > 0.005, "two voices: the first rings on");
	}

	// Any keys in any order, more than there are voices, on tracks with VOICES and without: once all are up it is quiet
	void keysLetGo()
	{
		uint32_t seed = 1;
		const auto random = [&](const uint32_t _n) { seed = seed * 1664525u + 1013904223u; return (seed >> 16) % _n; };
		for(uint8_t more = 0; more < 7; ++more)	// the last: VOICES turned while keys are held
		{
			Rig rig;
			auto k = rig.sine(20);
			for(auto& t : k.tracks)
				t.pages[1] = {0, 127, 127, 20, 64, 60, 64, 0};
			ed::mmSyncLayers(k);
			rig.send(ed::encodeMmKitAll(k));
			rig.send(ed::mmLoadKit(20));
			const bool turned = more == 6;
			const auto voices = [&](const uint8_t _t, const uint8_t _more)
			{
				rig.send(ed::mmOwn(ed::MmOwn::Nrpn, {static_cast<uint8_t>(ed::mmSecondOf(_t)), static_cast<uint8_t>(0x38 + ed::MmSecondVoices), _more}));
			};
			for(uint8_t t = 0; t < 4; ++t)
				voices(t, turned ? 0 : more);
			rig.run(256);
			std::array<std::bitset<128>, 5> down;
			double most = 0;
			for(size_t n = 0; n < 600; ++n)
			{
				const auto t = static_cast<uint8_t>(random(5));
				const auto note = static_cast<uint8_t>(48 + random(24));
				const bool on = !down[t].test(note) && down[t].count() < 9;
				if(turned && n % 7 == 0)
					voices(static_cast<uint8_t>(random(4)), static_cast<uint8_t>(random(3)));
				down[t].set(note, on);
				// a key up comes in both forms
				rig.send({static_cast<uint8_t>((on || n % 2 ? 0x90 : 0x80) | t), note, static_cast<uint8_t>(on ? 1 + random(127) : 0)});
				most = std::max(most, rig.run(256 * random(8)));
			}
			for(uint8_t t = 0; t < 5; ++t)
				for(uint8_t note = 0; note < 128; ++note)
					if(down[t].test(note))
						rig.send({static_cast<uint8_t>(0x80 | t), note, 64});
			rig.run(3 * 44100);
			const auto left = rig.run(4096);
			check(most > 0.05 && left < 1e-4, (turned ? "VOICES turned" : "VOICES " + std::to_string(more + 1)) + ": 600 keys, then quiet: " + std::to_string(left));
		}
	}

	// A processor that is too slow: chords on five tracks, each voice taking a share of the time. Voices are given up until it fits,
	// nothing hangs after that, and with time to spare all of them play again
	void voicesForTheLoad()
	{
		Rig rig;
		auto k = rig.sine(20);
		for(auto& t : k.tracks)
			t.pages[1] = {0, 127, 127, 20, 64, 60, 64, 0};
		ed::mmSyncLayers(k);
		rig.send(ed::encodeMmKitAll(k));
		rig.send(ed::mmLoadKit(20));
		for(uint8_t t = 0; t < 5; ++t)
			rig.send(ed::mmOwn(ed::MmOwn::Nrpn, {static_cast<uint8_t>(ed::mmSecondOf(t)), static_cast<uint8_t>(0x38 + ed::MmSecondVoices), 3}));
		rig.run(256);
		const auto load = [&](const double _voice) { return 0.07 + _voice * static_cast<double>(rig.mm.soundingVoices()); };
		const auto chords = [&](const uint8_t _velocity, const double _voice)
		{
			for(uint8_t t = 0; t < 5; ++t)
				for(const uint8_t n : {48, 55, 60, 64})
				{
					rig.send({static_cast<uint8_t>(0x90 | t), n, _velocity});
					rig.run(2205);
					rig.mm.setLoad(load(_voice));
				}
		};
		chords(100, 0);
		const auto all = rig.mm.soundingVoices();
		check(all == 20, "chords on five tracks: " + std::to_string(all) + " voices");
		for(size_t n = 0; n < 20; ++n)
		{
			rig.mm.setLoad(load(0.08));
			rig.run(2205);
		}
		const auto some = rig.mm.soundingVoices();
		check(some >= 6 && load(0.08) < 0.86, "a slow processor: " + std::to_string(some) + " voices left");
		check(rig.run(4096) > 0.05, "they still sound");
		chords(0, 0.08);
		chords(100, 0.08);
		check(load(0.08) < 0.95, "chords again: " + std::to_string(rig.mm.soundingVoices()) + " voices");
		chords(0, 0.08);
		rig.run(3 * 44100);
		check(rig.run(4096) < 1e-4 && !rig.mm.soundingVoices(), "quiet once the keys are up");
		for(size_t n = 0; n < 60; ++n)
		{
			rig.mm.setLoad(0.1);
			rig.run(2205);
		}
		chords(100, 0);
		check(rig.mm.soundingVoices() == all, "with time to spare: " + std::to_string(rig.mm.soundingVoices()) + " voices");
	}

	// Every value of the AMP page reaches the voices of a chord, of both sounds (once a page with a fraction in PAN was refused, whole)
	// [STOP] once lets every note go, with its echoes; pressed again it ends those too, and the next note plays as ever.
	void stopTwice()
	{
		Rig rig;
		auto kit = mdNative::blankMonoKit(0);
		kit.machines[0] = 4;
		kit.tracks[0].pages[1] = {0, 0, 60, 60, 64, 100, 64, 0};
		kit.tracks[0].pages[3] = {64, 64, 0, 40, 100, 80, 0, 127};	// it feeds itself
		kit.position = 5;
		rig.send(ed::encodeMmKit(kit));
		rig.send(ed::mmLoadKit(5));
		rig.run(4096);
		const auto loud = [&](const size_t _frames) { rig.run(_frames); double most = 0; for(const auto v : rig.left) most = std::max<double>(most, std::fabs(v)); return most; };
		const auto play = [&] { rig.send({0x90, 60, 100}); const auto l = loud(8192); rig.send({0x80, 60, 0}); return l; };
		const auto first = play();
		rig.mm.stop();
		check(first > 0.01 && loud(44100 * 4) > first / 4, "its echo goes on after a STOP");
		rig.mm.stopKey();
		loud(8192);
		check(loud(44100) < 1e-4, "the second [STOP] ends it");
		const auto again = play();
		check(again > first * 0.7 && again < first * 1.4, "and the next note is as loud as the first: " + std::to_string(again) + ", " + std::to_string(first));
	}

	// Every echo of a short note comes, also when the track has been silent for seconds before it, and when the send is back in the middle by then.
	void echoes()
	{
		for(const auto [bpm, time, back] : {std::array{120, 63, 0}, std::array{60, 127, 0}, std::array{40, 127, 0}, std::array{40, 127, 1}})
		{
			Rig rig;
			rig.send(ed::mmSetTempo(static_cast<uint32_t>(bpm)));
			auto kit = blankMonoKit(5);
			kit.tracks[0].pages[1] = {0, 4, 20, 20, 64, 110, 64, 0};
			kit.tracks[0].pages[3] = {64, 64, 0, static_cast<uint8_t>(time), 0, 40, 0, 127};
			ed::mmSyncLayers(kit);
			rig.send(ed::encodeMmKit(kit));
			rig.send(ed::mmLoadKit(5));
			rig.run(4096);
			rig.send({0x90, 60, 110});
			rig.run(4096);
			rig.send({0x80, 60, 0});
			rig.run(8192);
			if(back)
				rig.send(ed::mmOwn(ed::MmOwn::Param, {0, 3, 4, 64}));
			const auto gap = static_cast<size_t>((time + 1) * 60.0 / bpm / 64.0 * 44100.0);
			rig.run(3 * gap + 8192);
			for(size_t echo = 1; echo < 4; ++echo)
			{
				double most = 0;
				for(size_t i = echo * gap - 12288 - 1000; i < echo * gap - 12288 + 6000; ++i)
					most = std::max<double>(most, std::fabs(rig.left[i]));
				check(most > 0.05, std::to_string(bpm) + " BPM, DTIM " + std::to_string(time) + (back ? ", send put back" : "") + ": echo " + std::to_string(echo) + " at " + std::to_string(db(most)) + " dB");
			}
		}
		// a short delay ends soon; what it leaves in the lines is not heard when the next sound has a longer one
		Rig rig;
		auto kit = blankMonoKit(5);
		kit.tracks[0].pages[1] = {0, 20, 20, 2, 64, 110, 64, 0};
		kit.tracks[0].pages[3] = {64, 64, 0, 1, 120, 0, 0, 127};
		rig.send(ed::encodeMmKit(kit));
		rig.send(ed::mmLoadKit(5));
		rig.run(4096);
		rig.send({0x90, 60, 110});
		rig.run(8192);
		rig.send({0x80, 60, 0});
		rig.run(44032);
		kit.tracks[0].pages[1][5] = 0;
		kit.tracks[0].pages[3][3] = 30;
		rig.send(ed::encodeMmKit(kit));
		rig.send(ed::mmLoadKit(5));
		rig.run(22016);
		rig.send({0x90, 60, 110});
		rig.run(44032);
		float most = 0;
		for(const auto f : rig.left)
			most = std::max(most, std::fabs(f));
		check(most < 1e-4f, "no echo of the sound before, " + std::to_string(most));
	}

	// Without the original recordings DPRO-BBOX plays drums of our own, and they sound like their names: how low and how long
	void ownDrums()
	{
		if(fna::originalSamples().dproDrums[0].count)
			return;
		Rig rig;
		auto kit = blankMonoKit(5);
		kit.machines[0] = 7;
		kit.tracks[0].pages[0] = {64, 0, 0, 0, 0, 0, 0, 0};
		kit.tracks[0].pages[1] = {0, 127, 127, 127, 64, 100, 64, 0};
		ed::mmSyncLayers(kit);
		rig.send(ed::encodeMmKit(kit));
		rig.send(ed::mmLoadKit(5));
		rig.run(4096);
		struct Heard { double crossings, seconds, peak; };	// zero crossings a second, as a measure of brightness
		const auto play = [&](const uint8_t _drum)
		{
			rig.send({0x90, static_cast<uint8_t>(48 + _drum), 110});
			rig.run(22050);
			rig.send({0x80, static_cast<uint8_t>(48 + _drum), 0});
			size_t first = 0, last = 0, crossings = 0;
			double most = 0;
			for(const auto v : rig.left)
				most = std::max<double>(most, std::fabs(v));
			for(size_t i = 1; i < rig.left.size(); ++i)
				if(std::fabs(rig.left[i]) > most * 0.03)
				{
					first = first ? first : i;
					last = i;
				}
			for(size_t i = first + 1; i < last; ++i)
				crossings += (rig.left[i] < 0) != (rig.left[i - 1] < 0);
			const auto seconds = static_cast<double>(last - first) / 44100.0;
			return Heard{static_cast<double>(crossings) / std::max(seconds, 1e-3), seconds, most};
		};
		std::array<Heard, 24> d;
		for(uint8_t i = 0; i < 24; ++i)
		{
			d[i] = play(i);
			check(d[i].peak > 0.1 && d[i].seconds > 0.01 && d[i].seconds < 0.45, "drum " + std::to_string(i) + " is heard and ends: " + std::to_string(d[i].seconds) + " s");
		}
		check(d[0].crossings < 250 && d[12].crossings < 300 && d[0].seconds < 0.1, "BD1 and BD2 are low and short: " + std::to_string(d[0].crossings) + ", " + std::to_string(d[12].crossings));
		check(d[8].crossings > 6000 && d[9].crossings > 6000 && d[9].seconds > 3 * d[8].seconds, "CH and OH are bright, OH is the longer one");
		check(d[11].seconds > 0.25 && d[11].crossings > 4000, "CRSH is long and bright");
		check(d[2].crossings < 600 && d[2].seconds > 0.12 && d[18].seconds < 0.05, "TOM1 is low, WOOD is a tick");
	}

	void valuesReachVoices()
	{
		const auto all = presets();
		const auto at = std::find_if(all.begin(), all.end(), [](const auto& _p) { return _p.name == "SLOW HARBOUR"; });
		for(const uint8_t track : {uint8_t{0}, uint8_t(ed::mmSecondOf(0))})
		{
			Rig rig;
			auto kit = at->kit;
			kit.position = 20;
			const auto second = ed::mmSecondOf(0);
			auto& b = kit.more[ed::mmLayerOf(second)].tracks[ed::mmLayerTrack(second)];
			b.midi[ed::MmSecondBlend] = track ? 127 : 0;	// this sound alone
			b.midi[ed::MmSecondMove] = b.multiEnv[0] = 0;
			rig.send(ed::encodeMmKitAll(kit));
			rig.send(ed::mmLoadKit(20));
			const auto param = [&](const uint8_t _t, const uint8_t _page, const uint8_t _i, const uint8_t _v) { rig.send(ed::mmOwn(ed::MmOwn::Param, {_t, _page, _i, _v})); };
			const auto chord = [&](const uint8_t _velocity) { for(const uint8_t n : {48, 55, 60}) rig.send({0x90, n, _velocity}); };
			const auto name = std::string(track ? "B" : "A");
			param(track, 1, 5, 0);
			rig.run(8192);
			chord(100);
			check(rig.run(44100) < 1e-3, name + ": VOL 0 is silent for new notes");
			param(track, 1, 5, 127);
			rig.run(8192);
			check(rig.run(22050) > 0.02, name + ": VOL 127 is heard on the notes held");
			param(track, 1, 5, 0);
			rig.run(22050);
			check(rig.run(22050) < 0.01, name + ": and VOL 0 takes them away");
			chord(0);
		}
	}

	// A preset let go fades away: no note rings on for ever, nor the noise under it
	// "presetSounds 2 8": the third of eight programs that share the presets, which take minutes
	size_t g_share = 0, g_shares = 1;

	void presetReleases()
	{
		size_t at = 0;
		for(const auto& preset : presets())
		{
			if(at++ % g_shares != g_share)
				continue;
			Rig rig;
			auto kit = preset.kit;
			kit.position = 20;
			rig.send(ed::encodeMmKitAll(kit));
			rig.send(ed::mmLoadKit(20));
			rig.run(512);
			for(const uint8_t n : {48, 55, 60, 64})
				rig.send({0x90, n, 100});
			const auto held = rig.run(3 * 44100);
			for(const uint8_t n : {48, 55, 60, 64})
				rig.send({0x80, n, 0});
			std::array<double, 5> left{};
			for(auto& l : left)
				l = rig.run(2 * 44100);
			const auto& a = kit.tracks[0].pages[1];
			const auto second = ed::mmSecondOf(0);
			const auto& b = kit.more[ed::mmLayerOf(second)].tracks[ed::mmLayerTrack(second)];
			std::printf("  %-22s A h%d d%d r%d, B h%d d%d r%d: held %.0f, then %.0f %.0f %.0f %.0f %.0f\n", preset.name.c_str(), a[1], a[2], a[3], b.pages[1][1], b.pages[1][2], b.pages[1][3], db(held),
				db(left[0]), db(left[1]), db(left[2]), db(left[3]), db(left[4]));
			check(left[4] < 1e-3, preset.name + " fades away once it is let go");
		}
	}

	// How loud a preset is, its loudest 0.4 s in dB, played as its group is; _blend: another than its own
	double presetLevel(Preset _p, const int _blend, const int _volumeA = -1, const int _volumeB = -1, const bool _alone = false)
	{
		Rig rig;
		const auto second = ed::mmSecondOf(0);
		auto& b = _p.kit.more[ed::mmLayerOf(second)].tracks[ed::mmLayerTrack(second)];
		if(_blend >= 0)
			b.midi[ed::MmSecondBlend] = static_cast<uint8_t>(_blend);
		if(_volumeA >= 0)
			_p.kit.tracks[0].pages[1][5] = static_cast<uint8_t>(_volumeA);
		if(_volumeB >= 0)
			b.pages[1][5] = static_cast<uint8_t>(_volumeB);
		if(_alone)	// what moves would make every measurement another one
		{
			b.multiEnv = ed::g_mmTextureStart;
			b.midi[ed::MmSecondMove] = 0;
		}
		_p.kit.position = 20;
		rig.send(ed::encodeMmKitAll(_p.kit));
		rig.send(ed::mmLoadKit(20));
		rig.run(512);
		const std::vector<uint8_t> notes = _p.group == "bass" ? std::vector<uint8_t>{33} : _p.group == "leads" ? std::vector<uint8_t>{69} : std::vector<uint8_t>{57, 60, 64};
		for(const auto n : notes)
			rig.send({0x90, n, 100});
		double most = 0;
		for(int i = 0; i < 8; ++i)
		{
			rig.run(17664);
			most = std::max(most, std::sqrt((rig.level[0] * rig.level[0] + rig.level[1] * rig.level[1]) / 2));
		}
		return db(most);
	}
	constexpr double g_presetLevel = -27;

	// _part of _parts: the recipes side by side in several programs
	void volumes(const size_t _part, const size_t _parts)
	{
		std::string out = _part ? "" : "// written by nativeMonomachineTest volumes: VOL of sound A and sound B of every recipe in nativePresets.cpp\n";
		const auto all = presets();
		for(size_t n = all.size() * _part / _parts; n < all.size() * (_part + 1) / _parts; ++n)
		{
			const auto& p = all[n];
			int v[2]{64, 64};
			for(int side = 0; side < 2; ++side)
				for(int round = 0; round < 2; ++round)
				{
					const auto l = presetLevel(p, side ? 127 : 0, v[0], v[1], true);
					v[side] = std::clamp(static_cast<int>(std::lround(v[side] * std::pow(10.0, (g_presetLevel - l) / 40))), 8, 127);
				}
			// and both as the preset plays them
			for(int round = 0; round < 2; ++round)
			{
				const auto by = std::pow(10.0, (g_presetLevel - presetLevel(p, -1, v[0], v[1])) / 40);
				for(auto& x : v)
					x = std::clamp(static_cast<int>(std::lround(x * by)), 8, 127);
			}
			out += "{" + std::to_string(v[0]) + ", " + std::to_string(v[1]) + "},\t// " + p.name + "\n";
		}
		std::printf("%s", out.c_str());
	}

	void presetSounds()
	{
		const auto all = presets();
		std::map<std::string, int> groups;
		std::set<std::string> names;
		double least = 0, most = -200;
		for(const auto& p : all)
		{
			++groups[p.group];
			check(names.insert(p.name).second, p.name + " is there once");
			if((names.size() - 1) % g_shares != g_share)
				continue;
			for(const auto& e : ed::validate(p.kit))	// the page puts them on every track
				check(false, p.name + " is a kit on the contract: " + e);
			const auto l = presetLevel(p, -1);
			std::printf("  %-7s %-20s %.1f dB\n", p.group.c_str(), p.name.c_str(), l);
			check(l > g_presetLevel - 8 && l < g_presetLevel + 6, p.name + " is as loud as the others: " + std::to_string(l));
			least = std::min(least, l);
			most = std::max(most, l);
		}
		for(const auto& g : presetGroups())
			check(groups[g] >= 8, g + ": " + std::to_string(groups[g]));
		check(groups.size() == presetGroups().size(), "every group is known");
		std::printf("  %zu presets, %.1f to %.1f dB\n", all.size(), least, most);
		check(std::count_if(all.begin(), all.end(), [](const auto& _p) { return _p.alone.first && _p.alone.second; }) == 18, "18 have another VOL for each of their sounds alone");
		for(const auto& g : presetGroups())
			for(uint32_t seed = 1; seed <= 8; ++seed)
			{
				if(seed % g_shares != g_share)
					continue;
				const auto p = makePreset(g, seed), again = makePreset(g, seed);
				check(p.kit == again.kit && p.kit != makePreset(g, seed + 1).kit, "a seed is a sound");
				for(const auto& e : ed::validate(p.kit))
					check(false, g + " " + std::to_string(seed) + " is a kit on the contract: " + e);
				const auto l = presetLevel(p, -1);
				std::printf("  %s %u: %.1f dB, %s\n", g.c_str(), seed, l, p.machines.c_str());
				check(l > g_presetLevel - 11 && l < g_presetLevel + 8, g + " " + std::to_string(seed) + " is loud enough: " + std::to_string(l));
			}
	}

	void originalContent()
	{
		mdNative::setOriginalContentForTest(nullptr);
		const auto built = mdNative::originalContent();
		if(!built.monomachine)
		{
			auto kit = mdNative::blankMonoKit(0);
			kit.levels[2] = 33;
			auto pattern = mdNative::blankMonoPattern(0);
			pattern.kit = 77;
			auto second = kit;
			second.position = 77;
			second.levels[2] = 44;
			ed::MmSong song;
			song.position = 3;
			song.rows[0].bytes[0] = 5;
			std::vector<uint8_t> dumps;
			for(const auto& d : {ed::encodeMmKit(kit), ed::encodeMmKit(second), ed::encodeMmPattern(pattern), ed::encodeMmSong(song)})
				dumps.insert(dumps.end(), d.begin(), d.end());
			dumps.insert(dumps.begin(), 0xf7);	// what is no dump is left out
			dumps.push_back(0xf0);
			mdNative::OriginalContent content;
			content.monomachine = dumps.data();
			content.monomachineSize = dumps.size();
			mdNative::setOriginalContentForTest(&content);
			Rig rig;
			check(rig.mm.workingKit().levels[2] == 44 && rig.mm.pattern(0).kit == 77, "it starts with the original's first pattern and its kit");
			rig.send(ed::mmLoadKit(0));
			rig.run(256);
			check(rig.mm.workingKit().levels[2] == 33, "the original's kits");
			const auto back = ed::decodeMmSong(rig.ask(ed::mmSongRequest(3)));
			check(back && back->rows[0].bytes[0] == 5, "the original's songs");
			std::vector<uint8_t> state;
			rig.mm.getState(state);
			mdNative::setOriginalContentForTest(&g_noContent);
			Rig other;
			check(other.mm.setState(state.data(), state.size()) && other.mm.workingKit().levels[2] == 33, "a project holds them: a build without them plays the same");
			return;
		}
		// this build's: every pattern with a trig is heard
		mdNative::setOriginalContentForTest(nullptr);
		Rig rig;
		size_t played = 0;
		for(size_t p = 0; p < Monomachine::g_patterns; ++p)
		{
			const auto& pattern = rig.mm.pattern(static_cast<uint8_t>(p));
			bool any = false;
			for(const auto t : pattern.amp)
				any = any || t;
			if(!any)
				continue;
			rig.send(ed::mmLoadPattern(static_cast<uint8_t>(p)));
			rig.run(256);
			rig.mm.play();
			const auto level = db(rig.run(44032 * 4));
			rig.mm.stop();
			rig.mm.stop();
			rig.run(4096);
			std::printf("  %3zu %-16.16s %6.1f dB\n", p + 1, reinterpret_cast<const char*>(rig.mm.workingKit().name.data()), level);
			check(level > -60 && level < -3, "pattern " + std::to_string(p + 1) + " of the original is heard");
			++played;
		}
		std::printf("  %zu patterns\n", played);
		check(played > 0, "the original has patterns");
	}
}

int main(const int _argc, char** _argv)
{
	const std::vector<std::pair<std::string, void (*)()>> parts{{"machines", machines}, {"protocol", protocol}, {"plays", plays}, {"linkedArps", linkedArps}, {"lfosOverKits", lfosOverKits}, {"originalBehaviour", originalBehaviour}, {"noteStarts", noteStarts}, {"notes", notes}, {"recording", recording}, {"waves", waves},
		{"songChanges", songChanges}, {"song", song}, {"songInAPause", songInAPause}, {"midiArpEnds", midiArpEnds}, {"solos", solos}, {"midi", midi}, {"clock", clock}, {"state", state}, {"starter", starter}, {"blocks", blocks},
		{"perform", perform}, {"moreTracks", moreTracks}, {"secondSounds", secondSounds}, {"extras", extras}, {"recordings", recordings}, {"chords", chords}, {"trackVoices", trackVoices}, {"keysLetGo", keysLetGo}, {"voicesForTheLoad", voicesForTheLoad}, {"stopTwice", stopTwice}, {"echoes", echoes}, {"ownDrums", ownDrums}, {"valuesReachVoices", valuesReachVoices}, {"presetReleases", presetReleases}, {"presetSounds", presetSounds}, {"trackPeaks", trackPeaks}, {"arps", arps},
		{"samples", originalSamples}, {"content", originalContent}};
	mdNative::setOriginalContentForTest(&g_noContent);
	if(_argc >= 2 && !std::strcmp(_argv[1], "volumes"))	// > nativePresetVolumes.h; with "part of" the recipes in several programs: 0 4, 1 4, 2 4, 3 4
	{
		const auto parts = _argc > 3 ? std::max(1ul, std::strtoul(_argv[3], nullptr, 10)) : 1ul;
		volumes(_argc > 3 ? std::strtoul(_argv[2], nullptr, 10) : 0, parts);
		return 0;
	}
	if(_argc == 4)
	{
		g_share = std::strtoul(_argv[2], nullptr, 10);
		g_shares = std::max(1ul, std::strtoul(_argv[3], nullptr, 10));
	}
	for(const auto& [name, part] : parts)
		if(_argc < 2 ? part != originalSamples : std::any_of(_argv + 1, _argv + _argc, [&](const char* _a) { return name == _a; }))	// that one in a process of its own: the engine reads the recordings once
		{
			std::printf("%s\n", name.c_str());
			part();
		}
	std::printf("nativeMonomachineTest: %s\n", g_failures ? "FAIL" : "PASS");
	return g_failures ? 1 : 0;
}
