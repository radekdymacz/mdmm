// The native Monomachine (nativeMonomachine.h) without a ROM: every machine sounds, the protocol the editor speaks is
// answered, patterns, notes, kits, songs and the MIDI tracks play, and the state comes back.

#include "nativeMonomachine.h"

#include "fnaOriginalSamples.h"

#include "elektronData/mmCommands.h"
#include "elektronData/mmDump.h"
#include "elektronData/mmMachines.h"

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
		rig.mm.stop();
		check(rig.mm.chain().length == 0, "STOP twice ends it");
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

	// Stand-ins for the original recordings: silence where the test asks whether the recording is what plays.
	void originalSamples()
	{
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
}

int main(const int _argc, char** _argv)
{
	const std::vector<std::pair<std::string, void (*)()>> parts{{"machines", machines}, {"protocol", protocol}, {"plays", plays}, {"notes", notes},
		{"song", song}, {"midi", midi}, {"clock", clock}, {"state", state}, {"starter", starter}, {"blocks", blocks},
		{"samples", originalSamples}};
	for(const auto& [name, part] : parts)
		if(_argc < 2 ? part != originalSamples : name == _argv[1])	// that one in a process of its own: the engine reads the recordings once
		{
			std::printf("%s\n", name.c_str());
			part();
		}
	std::printf("nativeMonomachineTest: %s\n", g_failures ? "FAIL" : "PASS");
	return g_failures ? 1 : 0;
}
