// The native Monomachine (nativeMonomachine.h) without a ROM: every machine sounds, the protocol the editor speaks is
// answered, patterns, notes, kits, songs and the MIDI tracks play, and the state comes back.

#include "nativeMonomachine.h"

#include "nativeOriginalContent.h"

#include "fnaOriginalSamples.h"
#include "fnaRomTablesGate.h"

#include "elektronData/mmCommands.h"
#include "elektronData/mmVoices.h"
#include "elektronData/mmDump.h"
#include "elektronData/mmLayers.h"
#include "elektronData/mmMachines.h"
#include "elektronData/mmWave.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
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
		fna::setOriginalSamplesForTest(&samples);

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
	// The original's kits, patterns and songs in place of the starter's (nativeOriginalContent.h)
	// T7-T16, this engine's own.
	void moreTracks()
	{
		Rig rig;
		const auto slot = uint8_t{90};
		auto k = rig.sine(slot);
		for(auto& l : k.more)
			l.tracks = k.tracks;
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
	const std::vector<std::pair<std::string, void (*)()>> parts{{"machines", machines}, {"protocol", protocol}, {"plays", plays}, {"linkedArps", linkedArps}, {"lfosOverKits", lfosOverKits}, {"originalBehaviour", originalBehaviour}, {"notes", notes}, {"recording", recording}, {"waves", waves},
		{"songChanges", songChanges}, {"song", song}, {"solos", solos}, {"midi", midi}, {"clock", clock}, {"state", state}, {"starter", starter}, {"blocks", blocks},
		{"perform", perform}, {"moreTracks", moreTracks}, {"chords", chords}, {"trackPeaks", trackPeaks}, {"arps", arps},
		{"samples", originalSamples}, {"content", originalContent}};
	mdNative::setOriginalContentForTest(&g_noContent);
	for(const auto& [name, part] : parts)
		if(_argc < 2 ? part != originalSamples : name == _argv[1])	// that one in a process of its own: the engine reads the recordings once
		{
			std::printf("%s\n", name.c_str());
			part();
		}
	std::printf("nativeMonomachineTest: %s\n", g_failures ? "FAIL" : "PASS");
	return g_failures ? 1 : 0;
}
