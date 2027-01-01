#include "nativePresets.h"

#include "nativeMonomachine.h"

#include "elektronData/mmLayers.h"
#include "elektronData/mmMachines.h"

#include <algorithm>
#include <array>
#include <initializer_list>
#include <iterator>

namespace mdNative
{
	namespace ed = elektronData;

	namespace
	{
		using Page = std::array<uint8_t, 8>;

		enum Machine : uint8_t { Sine = 1, Noise = 2, Sid = 3, Saw = 4, Pulse = 5, Wave = 6, Stat = 8, Par = 9, Dyn = 10, Voice = 11, Ens = 14, Two = 32, Dens = 33, Rec = ed::g_mmRecPlay };
		enum LfoPage { Pitch, Syn, Amp, Filter };
		enum LfoTrig { Free, Trig, Hold, One, Half };
		enum LfoWave { Tri, ITri, SawUp, SawDown, Sqr, ISqr, Exp, IExp, Ramp, IRamp, Rnd };

		constexpr uint8_t on(const int _i, const int _n) { return static_cast<uint8_t>(ed::mmEnumValue(_i, _n)); }

		// One of a track's two sounds: the machine and its seven pages. What is not said is at the machine's own start value.
		struct Layer
		{
			uint8_t machine;
			std::array<Page, 7> pages;
			size_t lfos = 0;

			Layer(const Machine _m, const Page& _syn) : machine(_m)
			{
				pages = {_syn, Page{0, 127, 127, 64, 64, 64, 64, 0}, Page{0, 127, 0, 0, 0, 32, 64, 64}, Page{64, 64, 0, 64, 64, 28, 0, 127},
					Page{0, on(4, 8), 0, 0, 0, 64, 0, 0}, Page{0, on(4, 8), 0, 0, 0, 64, 0, 0}, Page{0, on(4, 8), 0, 0, 0, 64, 0, 0}};
			}
			// one that makePreset found and that was liked, as it was: the machine and its seven pages, two hex digits a value
			explicit Layer(const char* _data) : lfos(3)
			{
				const auto next = [&_data]
				{
					const auto digit = [](const char _c) { return _c <= '9' ? _c - '0' : _c - 'a' + 10; };
					const auto v = static_cast<uint8_t>(digit(_data[0]) * 16 + digit(_data[1]));
					_data += 2;
					return v;
				};
				machine = next();
				for(auto& p : pages)
					for(auto& v : p)
						v = next();
			}
			// ATK HOLD DEC REL, then DIST, PORT and PAN; VOL is measured (g_volumes)
			Layer& amp(const uint8_t _atk, const uint8_t _hold, const uint8_t _dec, const uint8_t _rel, const uint8_t _dist = 64, const uint8_t _port = 0, const uint8_t _pan = 64)
			{
				pages[1] = {_atk, _hold, _dec, _rel, _dist, 64, _pan, _port};
				return *this;
			}
			// WDTH, LPQ, then the envelope's ATK DEC WOFS; BASE and HPQ
			Layer& flt(const uint8_t _wdth, const uint8_t _lpq = 0, const uint8_t _atk = 0, const uint8_t _dec = 64, const uint8_t _wofs = 64, const uint8_t _base = 0, const uint8_t _hpq = 0)
			{
				pages[2] = {_base, _wdth, _hpq, _lpq, _atk, _dec, 64, _wofs};
				return *this;
			}
			Layer& echo(const uint8_t _time, const uint8_t _send, const uint8_t _back = 40, const uint8_t _wdth = 80)
			{
				pages[3][3] = _time;
				pages[3][4] = static_cast<uint8_t>(64 + _send / 2);
				pages[3][5] = _back;
				pages[3][6] = 24;
				pages[3][7] = _wdth;
				return *this;
			}
			Layer& crush(const uint8_t _srr) { pages[3][2] = _srr; return *this; }
			Layer& lfo(const LfoPage _page, const int _dest, const LfoTrig _trig, const LfoWave _wave, const int _mult, const uint8_t _speed, const uint8_t _depth)
			{
				pages[4 + lfos++ % 3] = {on(_page, 9), on(_dest, 8), on(_trig, 5), on(_wave, 11), on(_mult, 7), _speed, 0, _depth};
				return *this;
			}
			// the tuning wanders; the filter, the place and the level go to and fro
			Layer& drift(const uint8_t _depth, const uint8_t _speed = 14) { return lfo(Pitch, 0, Free, Tri, 0, _speed, _depth); }
			Layer& sweep(const uint8_t _depth, const uint8_t _speed, const LfoWave _wave = Tri) { return lfo(Filter, 1, Free, _wave, 0, _speed, _depth); }
			Layer& place(const uint8_t _depth, const uint8_t _speed) { return lfo(Amp, 6, Free, Tri, 0, _speed, _depth); }
			Layer& tremolo(const uint8_t _depth, const uint8_t _speed = 74) { return lfo(Amp, 5, Free, Tri, 4, _speed, _depth); }
			Layer& vibrato(const uint8_t _depth, const uint8_t _speed = 84) { return lfo(Pitch, 0, Free, Tri, 4, _speed, _depth); }
			Layer& morph(const int _dest, const uint8_t _depth, const uint8_t _speed) { return lfo(Syn, _dest, Free, Tri, 0, _speed, _depth); }
			// the note slides into its pitch
			Layer& scoop(const uint8_t _depth, const uint8_t _speed = 60) { return lfo(Pitch, 2, One, Exp, 3, _speed, _depth); }
		};
		// how the two sounds go together, from the first knob on: BLEND, its movement and speed, DRIVE, WIDE, SPACE, VOICES (all of them)
		using Mix = std::array<uint8_t, 7>;
		using Texture = std::array<uint8_t, ed::MmTextureEnd>;	// NOISE, kind, BREATHE, RATE, VARY, WEAR
		enum Kind : uint8_t { Tape, Vinyl, Dust, Rain, Shore, Air, Fire, Digital, Cassette, Room, Radio, Cloth, Leaves, Paper, Steam, Sparks };

		struct Recipe
		{
			const char* name;
			const char* group;
			Layer a, b;
			Mix mix;
			Texture texture;
		};

		constexpr uint8_t d(const int _wave) { return static_cast<uint8_t>(_wave * 2); }	// DPRO-DDRW and -DENS: D01-D64
		// REC-PLAY's recordings
		constexpr uint8_t Bottles = on(0, 24), Horn = on(2, 24), Glasses = on(4, 24), Flute = on(6, 24), Vibes = on(8, 24), Harp = on(10, 24),
			Crotales = on(12, 24), Contrabass = on(14, 24), Cello = on(16, 24), Violas = on(18, 24), Wood = on(20, 24), Upright = on(22, 24),
			Muted = on(1, 24), Trombone = on(3, 24), Clarinet = on(5, 24), Marimba = on(7, 24), Tubes = on(9, 24), Tongue = on(11, 24),
			Harmonium = on(13, 24), Violins = on(15, 24), Ebow = on(17, 24), Voices = on(19, 24), Kalimba = on(21, 24), Toybells = on(23, 24);
		constexpr uint8_t s(const int _wave) { return static_cast<uint8_t>(_wave * 4); }	// DPRO-WAVE: S01-S32
		// the ratios of FM+STAT and FM+PAR
		enum Ratio : uint8_t { R14 = 32, R12 = 59, R34 = 70, R1 = 80, R125 = 86, R15 = 91, R175 = 96, R2 = 102, R25 = 107, R3 = 112, R35 = 118, R4 = 123 };

		const std::vector<Recipe>& recipes()
		{
			static const std::vector<Recipe> all{
				// ---- pads
				{"SLOW HARBOUR", "pads", Layer(Saw, {96, 60, 40, 0, 0, 0, 0, 64}).amp(66, 127, 127, 64).flt(56, 8, 84, 100, 84).drift(8).sweep(14, 9).place(40, 7),
					Layer(Stat, {R1, 64, 60, 10, R2, 40, 80, 64}).amp(74, 127, 127, 67).flt(64, 0, 90, 90, 40).drift(6, 19).sweep(18, 6), {52, 40, 14, 22, 84, 86, 3}, {40, Vinyl, 46, 34, 66, 40}},
				{"PAPER MOON", "pads", Layer(Two, {d(34), 64, d(36), 70, 0, 14, 0, 64}).amp(70, 127, 127, 66).flt(66, 0, 80, 96, 80).drift(9, 11).morph(1, 50, 8),
					Layer(Voice, {40, 90, 64, 0, 0, 64, 0, 64}).amp(80, 127, 127, 68).flt(70, 6, 0, 64, 64, 14).morph(0, 40, 5).drift(8, 23), {46, 50, 9, 16, 92, 98, 3}, {34, Paper, 60, 28, 72, 34}},
				{"TIDE CLOCK", "pads", Layer(Pulse, {70, 44, 30, 0, 40, 60, 0, 64}).amp(60, 127, 127, 62).flt(50, 14, 76, 88, 90).drift(8).sweep(20, 12).morph(4, 40, 9),
					Layer(Saw, {110, 80, 70, 0, 0, 0, 0, 64}).amp(78, 127, 127, 65).flt(74, 0, 96, 80, 48).drift(10, 9).place(46, 11), {58, 34, 20, 26, 100, 82, 3}, {38, Shore, 70, 24, 58, 44}},
				{"HOLLOW CHOIR", "pads", Layer(Voice, {20, 60, 64, 0, 0, 64, 0, 64}).amp(68, 127, 127, 65).flt(84, 0, 0, 64, 64, 10).morph(0, 60, 7).drift(9, 13),
					Layer(Dens, {63, 63, 63, d(56), 0, 60, 90, 64}).amp(76, 127, 127, 68).flt(60, 4, 88, 92, 82).drift(6, 21).sweep(12, 10), {60, 46, 11, 14, 88, 112, 3}, {30, Air, 52, 30, 60, 30}},
				{"SLOW ENGINE", "pads", Layer("04520f1f0000000040407f7f4741734000001f0007456f406440400040401c007f00000000000e000600400000004000000040000000400000"),
					Layer("04665b3f0000000040507f7f42425c4000005500046456403640400040401c007f00000000000b00091d600000000f002c0040000000400000"), {55, 47, 4, 8, 103, 121, 3}, {45, 116, 49, 28, 80, 46}},
				{"GREENHOUSE", "pads", Layer(Dyn, {32, 64, 50, 64, 80, 64, 10, 64}).amp(64, 127, 127, 66).flt(72, 0, 86, 96, 44).drift(6, 12).sweep(16, 7),
					Layer(Ens, {63, 63, 63, 0, 64, 40, 110, 64}).amp(78, 127, 127, 67).flt(54, 10, 92, 90, 88).drift(9, 16).place(36, 9), {70, 38, 16, 12, 96, 94, 3}, {42, Leaves, 64, 38, 70, 28}},
				{"FROZEN LAKE", "pads", Layer(Par, {R1, 70, R3, 50, R4, 40, 84, 64}).amp(74, 127, 127, 70).flt(78, 0, 96, 96, 40, 10).drift(5, 9).sweep(20, 5),
					Layer(Two, {d(0), 40, d(44), 100, 0, 20, 0, 64}).amp(82, 127, 127, 71).flt(64, 0, 0, 64, 64).drift(8, 15).morph(1, 60, 6), {54, 56, 7, 8, 104, 120, 3}, {28, Steam, 74, 20, 80, 24}},
				{"OLD CINEMA", "pads", Layer(Dens, {63, 63, 63, d(33), 0, 50, 80, 64}).amp(54, 127, 127, 61).flt(52, 8, 72, 92, 86).drift(12, 24).tremolo(14, 52),
					Layer(Pulse, {90, 60, 0, 0, 64, 40, 0, 64}).amp(66, 127, 127, 62).flt(46, 16, 84, 100, 78).drift(10, 18).morph(4, 30, 10), {48, 30, 18, 38, 72, 78, 3}, {62, Radio, 34, 40, 62, 74}},
				{"NIGHT BUS", "pads", Layer(Sid, {60, 40, 0, on(2, 5), 0, 0, 64, 64}).amp(62, 127, 127, 63).flt(40, 30, 78, 100, 96).drift(8, 14).sweep(26, 10),
					Layer(Saw, {100, 70, 90, 0, 0, 30, 0, 64}).amp(70, 127, 127, 66).flt(58, 0, 90, 90, 70).drift(9, 21).place(50, 8), {56, 52, 22, 42, 90, 88, 3}, {44, Rain, 56, 32, 64, 48}},
				{"MESSAGE IN A BOTTLE", "pads", Layer(Saw, {90, 60, 50, 0, 0, 0, 0, 64}).amp(70, 127, 127, 65).flt(48, 10, 84, 100, 86).drift(8).sweep(16, 8),
					Layer(Rec, {Bottles, 10, 70, 90, 127, 0, 0, 64}).amp(62, 127, 127, 66).flt(84, 0).drift(7, 17).place(40, 9), {76, 40, 12, 18, 88, 92, 3}, {36, Vinyl, 54, 30, 70, 44}},
				{"WET FINGER", "pads", Layer(Two, {d(34), 60, d(0), 80, 0, 12, 0, 64}).amp(76, 127, 127, 68).flt(60, 0, 88, 100, 78).drift(7, 13).morph(1, 44, 7),
					Layer(Rec, {Glasses, 20, 90, 120, 127, 0, 0, 64}).amp(72, 127, 127, 69).flt(78, 0, 0, 64, 64, 8).drift(6, 21).sweep(18, 6), {82, 44, 8, 10, 100, 112, 3}, {30, Rain, 64, 24, 76, 30}},
				{"BOWED HALLWAY", "pads", Layer(Dens, {63, 63, 63, d(36), 0, 50, 90, 64}).amp(66, 127, 127, 64).flt(50, 6, 80, 96, 84).drift(9, 15),
					Layer(Rec, {Vibes, 14, 80, 100, 127, 0, 0, 64}).amp(58, 127, 127, 67).flt(72, 0).tremolo(16, 44).drift(6, 24), {80, 36, 15, 24, 92, 104, 3}, {40, Room, 48, 34, 66, 52}},
				{"HORNS AT DUSK", "pads", Layer(Saw, {90, 56, 40, 0, 0, 0, 0, 64}).amp(72, 127, 127, 66).flt(46, 6, 88, 104, 82).drift(8, 12).sweep(14, 8),
					Layer(Rec, {Horn, 12, 60, 110, 127, 0, 0, 64}).amp(68, 127, 127, 68).flt(64, 0).drift(7, 19).place(40, 8), {78, 38, 11, 20, 84, 100, 3}, {34, Vinyl, 52, 28, 68, 46}},
				{"TREMBLING LIGHT", "pads", Layer(Par, {R1, 60, R2, 40, R4, 24, 76, 64}).amp(76, 127, 127, 69).flt(70, 0, 90, 96, 44).drift(6, 10).place(44, 6),
					Layer(Rec, {Violas, 10, 90, 120, 127, 0, 0, 64}).amp(70, 127, 127, 68).flt(74, 0).drift(6, 23).sweep(16, 7), {74, 44, 9, 12, 92, 110, 3}, {28, Air, 60, 24, 74, 32}},
				{"FLUTE IN THE FOG", "pads", Layer(Two, {d(34), 54, d(8), 60, 0, 12, 0, 64}).amp(78, 127, 127, 68).flt(56, 0, 86, 98, 76).drift(8, 13).morph(1, 44, 7),
					Layer(Rec, {Flute, 14, 70, 110, 127, 0, 0, 64}).amp(74, 127, 127, 70).flt(66, 0).drift(6, 20).tremolo(10, 40), {72, 42, 10, 12, 90, 118, 3}, {36, Steam, 66, 22, 78, 34}},
				{"TIDAL HARP", "pads", Layer(Saw, {70, 50, 60, 0, 0, 20, 0, 64}).amp(74, 127, 127, 67).flt(42, 8, 92, 108, 84).drift(9, 11).sweep(18, 6),
					Layer(Rec, {Harp, 30, 100, 127, 127, 1, 0, 64}).amp(60, 127, 127, 70).flt(76, 0).drift(6, 24).place(50, 11), {82, 40, 14, 14, 96, 108, 3}, {32, Shore, 58, 26, 72, 36}},
				{"ABANDONED BALLROOM", "pads", Layer(Dens, {63, 63, 63, d(36), 0, 56, 84, 64}).amp(64, 127, 127, 65).flt(50, 6, 78, 98, 82).drift(11, 20).tremolo(10, 46),
					Layer(Rec, {Upright, 24, 80, 120, 127, 0, 0, 64}).amp(56, 127, 127, 68).flt(60, 0).drift(12, 30).place(36, 10), {80, 36, 16, 30, 80, 104, 3}, {48, Cassette, 42, 36, 66, 72}},
				{"MOTHBALLS", "pads", Layer(Pulse, {76, 50, 20, 0, 50, 70, 0, 64}).amp(66, 127, 127, 64).flt(44, 12, 80, 100, 84).drift(11, 18).morph(4, 44, 8),
					Layer(Rec, {Cello, 10, 60, 120, 127, 0, 0, 64}).amp(64, 127, 127, 66).flt(58, 4).drift(9, 25).tremolo(8, 38), {76, 34, 17, 34, 76, 86, 3}, {46, Cloth, 48, 34, 64, 64}},
				{"NORTHERN GLOW", "pads", Layer(Stat, {R2, 64, 50, 6, R1, 40, 78, 64}).amp(82, 127, 127, 71).flt(66, 0, 96, 100, 80).drift(6, 8).sweep(20, 5),
					Layer(Voice, {74, 34, 64, 0, 0, 64, 0, 64}).amp(76, 127, 127, 70).flt(76, 4, 0, 64, 64, 12).morph(0, 50, 6).morph(1, 40, 9).drift(8, 17), {56, 50, 7, 8, 104, 120, 3}, {26, 41, 70, 20, 80, 26}},
				{"RADIATOR HYMN", "pads", Layer(Saw, {110, 90, 40, 0, 0, 50, 0, 64}).amp(58, 127, 127, 62, 74).flt(38, 18, 72, 104, 96).drift(10, 15).sweep(22, 9, Rnd),
					Layer(Rec, {Bottles, 20, 80, 120, 127, 0, 0, 64}).amp(66, 127, 127, 66).flt(70, 0).drift(8, 22), {70, 54, 20, 42, 80, 84, 3}, {52, Steam, 44, 40, 72, 58}},
				{"CATHEDRAL OF GLASS", "pads", Layer(Par, {R1, 40, R3, 56, R4, 34, 84, 64}).amp(84, 127, 127, 72).flt(64, 0, 96, 104, 60).drift(5, 13).place(46, 9),
					Layer(Rec, {Glasses, 24, 90, 127, 127, 0, 0, 64}).amp(74, 127, 127, 71).flt(72, 0).drift(6, 20).sweep(16, 6), {84, 30, 8, 8, 104, 124, 3}, {24, Rain, 62, 22, 76, 24}},
				{"NUNS ON THE RADIO", "pads", Layer(Dens, {63, 63, 63, d(36), 0, 50, 84, 64}).amp(62, 127, 127, 65).flt(48, 6, 80, 96, 82).drift(9, 14),
					Layer(Rec, {Voices, 14, 70, 120, 127, 0, 0, 64}).amp(66, 127, 127, 68).flt(74, 0).drift(8, 22).place(38, 8), {84, 36, 13, 26, 88, 108, 3}, {40, Radio, 50, 28, 72, 52}},
				{"VIOLINS IN THE LOFT", "pads", Layer(Pulse, {66, 40, 20, 0, 40, 60, 0, 64}).amp(70, 127, 127, 66).flt(42, 10, 84, 100, 86).drift(8, 15).morph(4, 36, 8),
					Layer(Rec, {Violins, 12, 80, 120, 127, 0, 0, 64}).amp(68, 127, 127, 68).flt(60, 0, 92, 100, 78).drift(7, 21), {80, 38, 12, 18, 90, 104, 3}, {36, Vinyl, 54, 24, 70, 40}},
				{"EBOW HORIZON", "pads", Layer(Par, {R1, 56, R2, 44, R3, 30, 80, 64}).amp(80, 127, 127, 70).flt(68, 0, 94, 98, 60).drift(6, 10),
					Layer(Rec, {Ebow, 16, 80, 120, 127, 0, 0, 64}).amp(76, 127, 127, 71).flt(70, 0).drift(6, 19).place(44, 6).sweep(16, 8), {78, 44, 9, 20, 100, 116, 3}, {30, Shore, 62, 20, 78, 32}},
				{"CLARINETS AT NIGHT", "pads", Layer(Two, {d(4), 44, d(34), 60, 0, 12, 0, 64}).amp(70, 127, 127, 67).flt(50, 0, 82, 98, 76).drift(7, 13).morph(1, 40, 7),
					Layer(Rec, {Clarinet, 10, 70, 120, 127, 0, 0, 64}).amp(66, 127, 127, 68).flt(66, 0).drift(7, 22).tremolo(8, 38), {76, 40, 11, 14, 88, 102, 3}, {38, Rain, 56, 24, 70, 36}},
				{"MUTED MORNING", "pads", Layer(Ens, {63, 63, 63, 0, 64, 40, 80, 64}).amp(66, 127, 127, 66).flt(44, 8, 80, 98, 84).drift(8, 16),
					Layer(Rec, {Muted, 16, 80, 120, 127, 0, 0, 64}).amp(72, 127, 127, 69).flt(48, 6, 90, 100, 74).drift(7, 20).place(40, 9), {74, 36, 13, 28, 84, 110, 3}, {46, Leaves, 48, 26, 72, 48}},
				{"BELLS UNDER WATER", "pads", Layer(Voice, {30, 60, 64, 0, 0, 64, 0, 64}).amp(74, 127, 127, 69).flt(74, 0, 0, 64, 64, 8).morph(0, 40, 6).drift(8, 14),
					Layer(Rec, {Tubes, 30, 90, 127, 127, 0, 0, 40}).amp(70, 127, 127, 72).flt(58, 0).drift(9, 18).sweep(18, 6), {70, 46, 10, 12, 100, 120, 3}, {28, Shore, 66, 18, 80, 40}},
				{"SLEEPING TROMBONES", "pads", Layer(Saw, {70, 40, 30, 0, 0, 0, 0, 64}).amp(64, 127, 127, 65).flt(38, 6, 78, 100, 90).drift(9, 12),
					Layer(Rec, {Trombone, 14, 70, 120, 127, 0, 0, 64}).amp(70, 127, 127, 67).flt(50, 4, 88, 100, 82).drift(7, 23).place(32, 7), {74, 32, 12, 30, 80, 100, 3}, {42, Cassette, 46, 28, 68, 56}},

				// ---- brass
				{"BRICK HORNS", "brass", Layer(Saw, {80, 40, 0, 0, 0, 40, 0, 64}).amp(26, 127, 127, 50, 70).flt(36, 12, 46, 84, 108).scoop(6).drift(6),
					Layer(Pulse, {60, 30, 30, 0, 64, 20, 0, 64}).amp(34, 127, 127, 54).flt(44, 6, 54, 88, 100).drift(8, 21), {54, 16, 24, 40, 50, 40, 3}, {30, Tape, 14, 50, 44, 34}},
				{"DUSTY SECTION", "brass", Layer(Dyn, {64, 70, 76, 60, 74, 72, 40, 64}).amp(28, 127, 127, 48).flt(48, 4, 50, 86, 100).scoop(8, 52).vibrato(3),
					Layer(Saw, {100, 56, 30, 0, 0, 0, 0, 64}).amp(36, 127, 127, 56).flt(38, 14, 58, 90, 104).drift(9, 17), {60, 20, 30, 46, 62, 48, 3}, {48, Vinyl, 20, 46, 58, 52}},
				{"SLOW FANFARE", "brass", Layer(Saw, {96, 64, 60, 0, 0, 30, 20, 64}).amp(48, 127, 127, 66).flt(34, 10, 68, 100, 112).drift(7).sweep(10, 14),
					Layer(Stat, {R1, 64, 90, 34, R1, 70, 96, 64}).amp(54, 127, 127, 70).flt(56, 0, 60, 90, 88).drift(8, 24), {48, 30, 18, 34, 78, 74, 3}, {34, Room, 30, 40, 50, 36}},
				{"MUTED BRASS", "brass", Layer(Pulse, {40, 24, 0, 0, 100, 10, 0, 64}).amp(20, 127, 110, 44).flt(40, 40, 36, 66, 92, 26, 20).scoop(5).vibrato(4, 80),
					Layer(Two, {d(5), 50, d(12), 40, 30, 10, 20, 64}).amp(28, 127, 110, 46).flt(50, 10, 44, 72, 90).drift(6, 20), {50, 10, 30, 30, 34, 36, 2}, {36, Cassette, 12, 56, 46, 46}},
				{"COPPER WIRE", "brass", Layer(Stat, {R1, 66, 84, 60, R1, 84, 100, 64}).amp(18, 127, 127, 42, 74).flt(60, 6, 40, 76, 96).scoop(7, 66).drift(5),
					Layer(Sid, {80, 30, 0, on(1, 5), 0, 0, 64, 64}).amp(24, 127, 127, 46).flt(42, 20, 44, 80, 106).drift(7, 26), {46, 14, 40, 58, 42, 34, 2}, {40, Sparks, 16, 60, 40, 42}},
				{"WINTER PARADE", "brass", Layer(Ens, {63, 63, 63, 0, 64, 30, 90, 64}).amp(38, 127, 127, 60).flt(40, 8, 56, 92, 110).drift(8, 13).sweep(12, 11),
					Layer(Par, {R1, 80, R1, 70, R2, 50, 96, 64}).amp(44, 127, 127, 64).flt(58, 0, 62, 88, 84).drift(6, 28), {56, 24, 20, 26, 88, 80, 3}, {28, Air, 28, 36, 54, 30}},
				{"BROKEN BUGLE", "brass", Layer(Wave, {s(5), 60, 30, 0, 0, 0, 0, 64}).amp(22, 127, 127, 48, 78).flt(46, 18, 42, 78, 102).scoop(12, 48).vibrato(6, 76),
					Layer(Saw, {60, 90, 0, 0, 0, 0, 0, 64}).amp(30, 127, 127, 50).flt(40, 24, 50, 82, 98).drift(14, 34), {58, 26, 44, 64, 46, 44, 2}, {54, Radio, 24, 62, 76, 80}},
				{"SUNDAY LOW BRASS", "brass", Layer(Saw, {70, 36, 0, 0, 30, 70, 30, 64}).amp(34, 127, 127, 58, 72).flt(28, 10, 54, 94, 106).drift(6).sweep(8, 16),
					Layer(Pulse, {50, 40, 60, 0, 80, 20, 0, 64}).amp(42, 127, 127, 60).flt(34, 6, 60, 96, 98).drift(8, 19), {44, 18, 22, 50, 56, 52, 2}, {38, Vinyl, 22, 42, 48, 44}},
				{"BLOWN BOTTLES", "brass", Layer(Pulse, {50, 30, 30, 0, 70, 20, 0, 64}).amp(30, 127, 127, 52, 72).flt(38, 12, 48, 86, 104).scoop(6).drift(7),
					Layer(Rec, {Bottles, 0, 30, 80, 127, 0, 0, 64}).amp(18, 127, 127, 50).flt(80, 0).drift(8, 23), {78, 20, 26, 50, 58, 52, 3}, {42, Air, 24, 46, 52, 42}},
				{"TOWN HALL HORNS", "brass", Layer(Saw, {80, 44, 20, 0, 0, 20, 0, 64}).amp(28, 127, 127, 52, 70).flt(36, 10, 48, 88, 106).scoop(5).drift(7, 14),
					Layer(Rec, {Horn, 0, 20, 100, 127, 0, 0, 64}).amp(16, 127, 127, 52, 70).flt(82, 0).drift(7, 24), {76, 18, 22, 44, 56, 66, 3}, {38, Vinyl, 20, 44, 50, 46}},
				{"NIGHT WATCH", "brass", Layer(Pulse, {56, 36, 40, 0, 70, 30, 0, 64}).amp(40, 127, 127, 60).flt(32, 10, 62, 96, 104).drift(8, 17).sweep(8, 12),
					Layer(Rec, {Horn, 10, 40, 110, 127, 0, 0, 64}).amp(44, 127, 127, 62).flt(54, 4, 50, 90, 80).drift(6, 21), {72, 24, 16, 34, 70, 88, 3}, {42, Rain, 34, 34, 60, 48}},
				{"FOGHORN SOCIETY", "brass", Layer(Saw, {60, 40, 0, 0, 30, 40, 60, 64}).amp(30, 127, 127, 56).flt(24, 12, 60, 100, 100).scoop(6, 50).drift(8, 15),
					Layer(Rec, {Horn, 0, 30, 100, 127, 0, 0, 64}).amp(20, 127, 127, 54, 72).flt(72, 0).drift(8, 26), {64, 26, 20, 48, 64, 74, 3}, {46, Air, 28, 40, 56, 52}},
				{"PARADE IN THE RAIN", "brass", Layer(Dyn, {64, 66, 70, 58, 70, 66, 36, 64}).amp(26, 127, 127, 50).flt(46, 6, 48, 86, 98).scoop(9, 46).drift(9, 23),
					Layer(Rec, {Horn, 0, 50, 100, 127, 0, 0, 64}).amp(28, 127, 127, 54).flt(68, 0).vibrato(4, 74).drift(9, 18), {68, 30, 26, 44, 60, 70, 3}, {54, Rain, 26, 44, 58, 54}},
				{"SPLIT LIP", "brass", Layer(Sid, {70, 36, 0, on(1, 5), 0, 0, 64, 64}).amp(14, 127, 127, 40, 80).flt(40, 26, 34, 76, 108).scoop(12, 56).vibrato(5, 80),
					Layer(Rec, {Horn, 0, 20, 90, 127, 0, 0, 64}).amp(8, 127, 127, 44, 82).flt(84, 0).drift(10, 30), {60, 20, 44, 78, 40, 44, 2}, {48, Radio, 16, 60, 66, 66}},
				{"IRON LUNG", "brass", Layer(Ens, {63, 63, 1, 0, 64, 40, 80, 64}).amp(50, 127, 127, 58, 74).flt(34, 14, 60, 80, 110).tremolo(18, 36).drift(8, 15),
					Layer(Par, {R1, 76, R1, 60, R2, 44, 90, 64}).amp(44, 127, 127, 60).flt(50, 0, 56, 90, 88).drift(7, 24), {54, 34, 24, 56, 68, 62, 3}, {44, Steam, 60, 44, 50, 52}},
				{"SUBMARINE CHORALE", "brass", Layer(Saw, {70, 40, 0, 0, 20, 40, 40, 64}).amp(52, 127, 127, 64).flt(28, 8, 66, 100, 98).drift(7, 18).sweep(8, 10),
					Layer(Rec, {Horn, 8, 40, 110, 127, 0, 0, 40}).amp(48, 127, 127, 64).flt(50, 6, 60, 100, 82).drift(6, 13), {79, 26, 14, 40, 70, 90, 3}, {40, Room, 36, 30, 58, 44}},
				{"BACK ALLEY TRUMPET", "brass", Layer(Pulse, {40, 24, 0, 0, 90, 14, 0, 64}).amp(18, 127, 127, 48, 72).flt(40, 18, 34, 78, 98).scoop(6, 58).drift(7, 20),
					Layer(Rec, {Muted, 0, 16, 110, 127, 0, 0, 64}).amp(8, 127, 127, 50, 74).flt(80, 0).drift(7, 26), {84, 18, 26, 48, 46, 76, 2}, {44, Vinyl, 18, 44, 56, 56}},
				{"SOOT AND VELVET", "brass", Layer(Stat, {R1, 65, 60, 30, R1, 60, 90, 64}).amp(34, 127, 127, 56).flt(46, 4, 54, 92, 90).scoop(4, 60).drift(6, 17),
					Layer(Rec, {Trombone, 8, 50, 120, 127, 0, 0, 64}).amp(36, 127, 127, 60).flt(56, 6, 48, 92, 86).drift(8, 21), {70, 24, 18, 52, 66, 84, 3}, {48, Fire, 28, 36, 58, 58}},
				{"LATE CHOIR OF HORNS", "brass", Layer(Ens, {63, 63, 1, 0, 64, 30, 70, 64}).amp(44, 127, 127, 60).flt(38, 8, 62, 98, 98).drift(8, 14),
					Layer(Rec, {Muted, 6, 50, 120, 127, 0, 0, 40}).amp(40, 127, 127, 60).flt(62, 0).drift(8, 25).vibrato(3, 72), {72, 30, 18, 34, 74, 96, 3}, {40, Air, 36, 30, 60, 42}},
				{"RIVER BARGE", "brass", Layer(Dyn, {64, 60, 60, 58, 64, 60, 30, 64}).amp(30, 127, 127, 54).flt(44, 8, 50, 90, 96).drift(7, 16).tremolo(8, 30),
					Layer(Rec, {Clarinet, 0, 30, 110, 127, 0, 0, 40}).amp(24, 127, 127, 54, 74).flt(70, 0).drift(8, 24), {74, 26, 24, 54, 56, 70, 3}, {50, Shore, 26, 42, 56, 58}},

				// ---- plucks
				{"GLASS RAIN", "plucks", Layer(Stat, {R4, 64, 40, 0, R1, 40, 90, 64}).amp(0, 0, 70, 74).flt(80, 0, 0, 58, 70).echo(48, 44, 56).drift(4).place(56, 22),
					Layer(Two, {d(0), 64, d(8), 30, 0, 10, 0, 64}).amp(0, 2, 60, 70).flt(56, 6, 0, 48, 96).drift(6, 25), {42, 30, 40, 8, 80, 92, 3}, {26, Rain, 20, 44, 28, 26}},
				{"COPPER STRINGS", "plucks", Layer(Saw, {40, 24, 0, 0, 0, 0, 0, 64}).amp(0, 3, 66, 60).flt(40, 26, 0, 52, 118).drift(5).sweep(12, 18),
					Layer(Pulse, {30, 20, 0, 0, 110, 10, 0, 64}).amp(0, 2, 58, 56).flt(52, 10, 0, 48, 106).echo(64, 30, 44).drift(6, 29), {48, 20, 34, 30, 60, 62, 3}, {34, Vinyl, 14, 50, 25, 40}},
				{"TOY PIANO SHOP", "plucks", Layer(Par, {R3, 40, R4, 30, R35, 24, 90, 64}).amp(0, 0, 58, 62).flt(90, 0, 0, 64, 64, 20).drift(7, 31).place(40, 27),
					Layer(Wave, {s(3), 30, 20, 0, 0, 0, 0, 64}).amp(0, 2, 54, 58).flt(62, 0, 0, 50, 88).drift(9, 19), {40, 24, 28, 14, 56, 58, 3}, {44, Room, 10, 52, 34, 56}},
				{"KALIMBA DUST", "plucks", Layer(Stat, {R1, 64, 30, 0, R4, 50, 70, 64}).amp(0, 0, 66, 66).flt(66, 0, 0, 44, 92).drift(5, 16),
					Layer(Noise, {0, 60, 0, 0, 0, 0, 0, 64}).amp(0, 0, 30, 30).flt(40, 50, 0, 24, 90, 40, 40).drift(4), {34, 0, 24, 20, 48, 66, 3}, {42, Dust, 18, 40, 31, 38}},
				{"NEON KOTO", "plucks", Layer(Dyn, {64, 40, 70, 30, 100, 40, 20, 64}).amp(0, 0, 64, 64).flt(74, 8, 0, 52, 90).scoop(4, 90).drift(4),
					Layer(Saw, {60, 40, 0, 0, 0, 0, 0, 64}).amp(0, 1, 50, 54).flt(36, 30, 0, 38, 110).echo(48, 36, 50).drift(6, 23), {46, 18, 48, 36, 66, 54, 3}, {24, Sparks, 12, 54, 22, 22}},
				{"DAMP CELLAR", "plucks", Layer(Pulse, {50, 40, 40, 0, 50, 30, 0, 64}).amp(0, 2, 56, 58).flt(24, 34, 0, 42, 100).drift(8).sweep(14, 13),
					Layer(Two, {d(32), 60, d(40), 40, 20, 12, 0, 64}).amp(2, 2, 66, 68).flt(46, 6, 0, 56, 84).drift(9, 17), {52, 34, 22, 44, 70, 72, 3}, {48, Cassette, 26, 38, 24, 64}},
				{"PAPER HARP", "plucks", Layer(Two, {d(33), 40, d(0), 50, 0, 8, 0, 64}).amp(0, 1, 74, 78).flt(60, 0, 0, 60, 88).drift(6, 12).place(50, 14),
					Layer(Stat, {R2, 64, 34, 0, R1, 30, 80, 64}).amp(0, 0, 64, 72).flt(76, 0, 0, 56, 74).drift(5, 26), {50, 28, 18, 10, 90, 104, 3}, {30, Leaves, 24, 34, 30, 30}},
				{"SMALL MACHINES", "plucks", Layer(Sid, {50, 50, 0, on(2, 5), 0, 0, 64, 64}).amp(0, 2, 54, 50).flt(44, 40, 0, 42, 110).crush(20).drift(4),
					Layer(Par, {R1, 40, R25, 40, R4, 20, 100, 64}).amp(0, 1, 52, 52).flt(82, 0, 0, 44, 70).echo(32, 48, 60).drift(5, 33), {44, 40, 60, 40, 58, 40, 3}, {28, Digital, 8, 66, 26, 34}},
				{"LANTERN", "plucks", Layer(Wave, {s(12), 20, 40, 0, 0, 0, 0, 64}).amp(0, 3, 70, 72).flt(48, 12, 0, 54, 98).drift(7).morph(1, 40, 11),
					Layer(Voice, {30, 60, 64, 0, 0, 64, 0, 64}).amp(4, 2, 66, 74).flt(60, 0, 0, 58, 84).drift(8, 20), {38, 36, 26, 22, 82, 84, 3}, {36, Fire, 30, 36, 27, 44}},
				{"CROTALE SHELF", "plucks", Layer(Stat, {R4, 64, 30, 0, R1, 34, 80, 64}).amp(0, 0, 66, 70).flt(76, 0, 0, 56, 74).drift(5, 14),
					Layer(Rec, {Crotales, 0, 20, 70, 127, 0, 0, 64}).amp(0, 4, 72, 78).flt(88, 0).echo(48, 36, 52).drift(6, 26), {70, 24, 22, 8, 86, 100, 3}, {28, Dust, 20, 38, 30, 30}},
				{"GLASS HARP", "plucks", Layer(Saw, {40, 24, 0, 0, 0, 0, 0, 64}).amp(0, 1, 52, 56).flt(38, 26, 0, 42, 112).drift(5),
					Layer(Rec, {Glasses, 30, 60, 80, 127, 0, 0, 64}).amp(2, 3, 74, 80).flt(74, 6, 0, 60, 84).drift(6, 19).place(44, 16), {74, 30, 20, 16, 84, 96, 3}, {32, Cassette, 22, 40, 34, 44}},
				{"ATTIC HARP", "plucks", Layer(Pulse, {30, 24, 0, 0, 100, 14, 0, 64}).amp(0, 1, 58, 60).flt(44, 16, 0, 46, 100).drift(6, 16),
					Layer(Rec, {Harp, 0, 14, 0, 127, 0, 0, 64}).amp(0, 20, 86, 80).flt(86, 0).echo(48, 30, 46).drift(7, 28), {84, 20, 22, 20, 70, 88, 3}, {38, Vinyl, 18, 42, 40, 52}},
				{"HARP UNDER ICE", "plucks", Layer(Stat, {R4, 64, 34, 0, R2, 30, 80, 64}).amp(0, 0, 70, 76).flt(72, 0, 0, 60, 76).echo(64, 40, 54).drift(5, 14).place(50, 18),
					Layer(Rec, {Harp, 2, 30, 0, 127, 0, 0, 88}).amp(0, 14, 82, 82).flt(64, 6, 0, 62, 80).drift(5, 23), {74, 28, 18, 8, 88, 112, 3}, {24, Rain, 26, 34, 36, 26}},
				{"FOUND STRINGS", "plucks", Layer(Two, {d(9), 40, d(3), 40, 0, 10, 0, 64}).amp(0, 2, 62, 60).flt(50, 10, 0, 50, 96).drift(8, 19),
					Layer(Rec, {Contrabass, 0, 20, 0, 127, 0, 0, 88}).amp(0, 20, 78, 66).flt(80, 0).drift(8, 27).place(40, 20), {74, 20, 28, 40, 56, 60, 3}, {42, Room, 14, 46, 38, 58}},
				{"MUSIC BOX FOR NOBODY", "plucks", Layer(Stat, {R35, 64, 26, 0, R1, 26, 84, 88}).amp(0, 0, 64, 72).flt(82, 0, 0, 60, 70, 24).drift(10, 32),
					Layer(Rec, {Crotales, 0, 20, 0, 127, 0, 0, 64}).amp(0, 2, 66, 74).flt(76, 0).drift(8, 21).echo(48, 30, 48), {56, 26, 20, 6, 74, 98, 3}, {40, Cassette, 16, 44, 44, 74}},
				{"SEVEN MARBLES", "plucks", Layer(Wave, {s(14), 24, 30, 0, 0, 0, 0, 64}).amp(0, 1, 56, 64).flt(58, 10, 0, 46, 92).drift(6, 15).place(60, 21),
					Layer(Rec, {Vibes, 40, 60, 0, 127, 0, 0, 64}).amp(1, 4, 72, 78).flt(80, 0).echo(32, 40, 56).drift(6, 29), {66, 30, 26, 10, 82, 86, 3}, {30, Digital, 18, 54, 42, 28}},
				{"BROKEN KORA", "plucks", Layer(Saw, {30, 30, 0, 0, 0, 0, 0, 64}).amp(0, 1, 54, 58).flt(42, 34, 0, 44, 110).drift(9, 20),
					Layer(Rec, {Harp, 6, 40, 0, 127, 0, 0, 64}).amp(0, 10, 74, 72, 72).flt(70, 14, 0, 54, 90).scoop(4, 92).drift(9, 31), {64, 24, 32, 36, 58, 68, 3}, {46, Dust, 14, 48, 46, 60}},
				{"BLUE ICE CUBES", "plucks", Layer(Two, {d(0), 50, d(44), 20, 0, 8, 0, 88}).amp(0, 1, 58, 68).flt(70, 0, 0, 50, 84).drift(5, 17).place(54, 26),
					Layer(Stat, {R3, 64, 44, 0, R4, 34, 90, 64}).amp(0, 0, 60, 70).flt(84, 0, 0, 56, 70).echo(48, 50, 46).drift(5, 24), {48, 34, 34, 6, 86, 94, 3}, {22, 63, 18, 46, 38, 22}},
				{"MATCHSTICK ORCHESTRA", "plucks", Layer(Pulse, {40, 30, 30, 0, 90, 24, 0, 64}).amp(0, 1, 48, 50).flt(40, 20, 0, 38, 108).drift(6, 22),
					Layer(Rec, {Violas, 0, 60, 0, 127, 0, 0, 64}).amp(0, 8, 58, 60).flt(80, 0, 0, 50, 84).drift(6, 17).place(44, 23), {68, 22, 38, 26, 66, 64, 3}, {34, Fire, 14, 50, 36, 40}},
				{"GARDEN AT FOUR", "plucks", Layer(Voice, {44, 70, 64, 0, 0, 64, 0, 64}).amp(1, 2, 60, 70).flt(66, 0, 0, 56, 80).drift(7, 13),
					Layer(Rec, {Harp, 0, 20, 0, 127, 0, 0, 64}).amp(0, 16, 80, 78).flt(74, 0).echo(64, 36, 50).drift(6, 25), {76, 32, 20, 10, 88, 100, 3}, {32, Leaves, 24, 38, 40, 34}},
				{"PIZZICATO GHOSTS", "plucks", Layer(Pulse, {40, 20, 0, 0, 64, 20, 0, 64}).amp(0, 2, 60, 58).flt(28, 14, 0, 44, 104).drift(6, 16),
					Layer(Rec, {Contrabass, 0, 12, 0, 127, 0, 0, 64}).amp(0, 10, 68, 58).flt(66, 4, 0, 60, 80).echo(48, 40, 54).drift(6, 24), {58, 26, 18, 18, 80, 106, 3}, {30, Room, 24, 36, 38, 42}},
				{"ISLAND POSTCARD", "plucks", Layer(Stat, {R1, 64, 30, 0, R2, 30, 80, 64}).amp(0, 0, 64, 62).flt(60, 0, 0, 52, 86).drift(5, 15),
					Layer(Rec, {Tongue, 0, 12, 0, 127, 0, 0, 64}).amp(0, 20, 84, 74).flt(82, 0).echo(48, 34, 44).drift(5, 23), {88, 18, 16, 14, 78, 88, 3}, {34, Shore, 20, 36, 40, 38}},
				{"SLEEPY MARIMBA", "plucks", Layer(Sine, {0, 0, 0, 0, 0, 0, 0, 64}).amp(0, 0, 56, 54, 70).flt(96).drift(5, 18),
					Layer(Rec, {Marimba, 0, 10, 0, 127, 0, 0, 64}).amp(0, 14, 80, 64).flt(66, 0, 0, 58, 88).drift(7, 26), {90, 20, 18, 24, 60, 78, 3}, {46, Vinyl, 18, 42, 44, 60}},
				{"THUMBS AND DUST", "plucks", Layer(Pulse, {30, 20, 0, 0, 104, 10, 0, 64}).amp(0, 0, 48, 50).flt(40, 14, 0, 42, 100).drift(6, 17),
					Layer(Rec, {Kalimba, 0, 14, 0, 127, 0, 0, 64}).amp(0, 16, 78, 62).flt(74, 0).drift(8, 28).place(36, 20), {88, 22, 24, 34, 58, 70, 3}, {50, Dust, 16, 44, 46, 68}},
				{"TOWER CLOCK", "plucks", Layer(Par, {R1, 40, R35, 30, R2, 24, 78, 64}).amp(0, 2, 78, 70).flt(64, 0, 0, 66, 80).drift(6, 13),
					Layer(Rec, {Tubes, 0, 10, 100, 127, 0, 0, 64}).amp(0, 30, 92, 78).flt(76, 0).drift(6, 21), {82, 20, 18, 22, 76, 112, 2}, {38, Rain, 24, 32, 36, 46}},
				{"GLOCKEN IN A TIN", "plucks", Layer(Stat, {R4, 64, 24, 0, R3, 20, 74, 64}).amp(0, 0, 56, 60).flt(66, 0, 0, 50, 80).drift(6, 18),
					Layer(Rec, {Toybells, 0, 10, 0, 127, 0, 0, 40}).amp(0, 14, 76, 68).flt(58, 0).drift(9, 30).echo(40, 30, 40), {82, 24, 20, 26, 70, 84, 3}, {44, Sparks, 18, 42, 42, 62}},
				{"PALM COURT", "plucks", Layer(Wave, {s(7), 30, 40, 0, 0, 0, 0, 64}).amp(0, 1, 60, 56).flt(46, 10, 0, 50, 96).drift(6, 19),
					Layer(Rec, {Marimba, 0, 14, 0, 127, 0, 0, 88}).amp(0, 12, 76, 66).flt(84, 0).echo(56, 36, 46).drift(6, 24).place(42, 16), {82, 24, 20, 16, 80, 86, 3}, {32, Leaves, 22, 40, 40, 36}},
				{"DRIFTWOOD LUTE", "plucks", Layer(Saw, {30, 24, 10, 0, 0, 0, 0, 64}).amp(0, 0, 58, 54).flt(30, 22, 0, 46, 108).drift(6, 16),
					Layer(Rec, {Tongue, 2, 24, 0, 127, 0, 0, 40}).amp(0, 10, 72, 62).flt(54, 6, 0, 54, 88).drift(8, 27), {76, 26, 22, 30, 62, 74, 3}, {42, Fire, 18, 44, 48, 54}},

				// ---- keys
				{"LATE TRAIN KEYS", "keys", Layer(Stat, {R1, 66, 48, 14, R1, 56, 80, 64}).amp(0, 4, 88, 48).flt(58, 0, 0, 72, 90).drift(5).tremolo(10, 56),
					Layer(Stat, {R4, 64, 24, 0, R1, 20, 90, 64}).amp(0, 0, 62, 50).flt(84, 0, 0, 60, 64).drift(6, 24), {34, 10, 24, 34, 60, 52, 4}, {44, Tape, 16, 44, 20, 48}},
				{"FELT ROOM", "keys", Layer(Two, {d(2), 50, d(0), 40, 0, 6, 0, 64}).amp(2, 3, 86, 46).flt(42, 0, 0, 62, 88).drift(6, 13),
					Layer(Noise, {0, 90, 0, 0, 0, 0, 0, 64}).amp(0, 0, 26, 24).flt(36, 20, 0, 20, 84, 20).drift(4), {24, 0, 24, 16, 44, 58, 4}, {46, Room, 14, 36, 30, 40}},
				{"WORN WURLY", "keys", Layer(Par, {R1, 56, R2, 40, R1, 40, 92, 64}).amp(0, 6, 84, 44, 72).flt(54, 6, 0, 66, 94).tremolo(20, 62).drift(5),
					Layer(Two, {d(29), 64, d(30), 50, 0, 10, 0, 64}).amp(0, 4, 78, 46).flt(62, 0, 0, 60, 84).drift(7, 27), {48, 14, 30, 56, 52, 42, 4}, {40, Vinyl, 18, 48, 22, 58}},
				{"ATTIC UPRIGHT", "keys", Layer(Two, {d(5), 30, d(2), 60, 10, 16, 0, 64}).amp(0, 3, 82, 44).flt(38, 4, 0, 58, 104).drift(10, 36),
					Layer(Stat, {R1, 60, 40, 20, R3, 44, 84, 64}).amp(0, 1, 72, 42).flt(60, 0, 0, 54, 86).drift(12, 28), {44, 16, 20, 30, 40, 50, 4}, {52, Cloth, 12, 40, 33, 70}},
				{"MIDNIGHT TINE", "keys", Layer(Stat, {R1, 64, 40, 6, R4, 34, 76, 64}).amp(0, 5, 92, 52).flt(64, 0, 0, 70, 80).drift(4, 11).place(44, 40),
					Layer(Saw, {80, 50, 0, 0, 0, 0, 0, 64}).amp(20, 20, 84, 56).flt(34, 6, 30, 70, 84).drift(8, 19), {40, 28, 16, 20, 86, 74, 4}, {28, Air, 26, 32, 18, 24}},
				{"CLOUDED CLAV", "keys", Layer(Pulse, {20, 14, 0, 0, 114, 10, 0, 64}).amp(0, 4, 74, 34).flt(52, 32, 0, 54, 108, 10).drift(4),
					Layer(Sid, {96, 20, 0, on(2, 5), 0, 0, 64, 64}).amp(0, 2, 64, 32).flt(50, 20, 0, 42, 98).drift(6, 22), {46, 20, 44, 52, 42, 28, 4}, {34, Cassette, 10, 58, 19, 50}},
				{"SNOW GLOBE", "keys", Layer(Par, {R1, 44, R3, 36, R4, 30, 84, 64}).amp(0, 2, 84, 62).flt(76, 0, 0, 70, 70, 12).drift(5, 15).place(50, 18),
					Layer(Voice, {50, 80, 64, 0, 0, 64, 0, 64}).amp(30, 30, 90, 70).flt(58, 0, 0, 64, 64).drift(8, 12), {36, 34, 14, 6, 94, 104, 4}, {26, Steam, 34, 28, 26, 26}},
				{"BASEMENT TAPE KEYS", "keys", Layer(Dyn, {64, 50, 54, 40, 80, 50, 24, 64}).amp(0, 5, 82, 42, 74).flt(48, 8, 0, 64, 96).drift(12, 33).sweep(10, 15),
					Layer(Pulse, {60, 40, 30, 0, 70, 20, 0, 64}).amp(4, 8, 80, 48).flt(36, 10, 0, 60, 92).drift(9, 18), {50, 22, 26, 60, 48, 46, 4}, {60, Cassette, 22, 46, 28, 84}},
				{"BOWED TINES", "keys", Layer(Stat, {R1, 64, 40, 8, R4, 30, 78, 64}).amp(0, 5, 88, 50).flt(62, 0, 0, 70, 82).drift(5).tremolo(8, 54),
					Layer(Rec, {Vibes, 4, 40, 90, 127, 0, 0, 64}).amp(12, 20, 94, 60).flt(70, 0).drift(6, 20), {72, 22, 18, 26, 78, 72, 4}, {38, Vinyl, 20, 40, 32, 48}},
				{"CREAKING CHAIR KEYS", "keys", Layer(Two, {d(2), 50, d(30), 40, 0, 8, 0, 64}).amp(0, 4, 86, 46).flt(48, 0, 0, 62, 92).drift(7),
					Layer(Rec, {Wood, 0, 100, 0, 30, 0, 0, 64}).amp(0, 30, 70, 50).flt(70, 0, 0, 64, 64, 20).place(50, 30), {50, 0, 24, 20, 56, 60, 4}, {44, Cloth, 14, 40, 40, 52}},
				{"ABANDONED UPRIGHT", "keys", Layer(Two, {d(2), 40, d(5), 40, 0, 8, 0, 64}).amp(0, 3, 84, 48).flt(42, 0, 0, 62, 92).drift(9, 24),
					Layer(Rec, {Upright, 0, 4, 0, 127, 0, 0, 64}).amp(0, 60, 100, 50).flt(84, 0).drift(10, 33), {88, 12, 18, 30, 50, 66, 4}, {46, Cassette, 14, 40, 36, 72}},
				{"FELT AND FROST", "keys", Layer(Stat, {R2, 64, 30, 0, R1, 24, 76, 64}).amp(0, 2, 82, 60).flt(64, 0, 0, 64, 78).drift(5, 13).place(46, 17),
					Layer(Rec, {Upright, 0, 8, 0, 127, 0, 0, 64}).amp(1, 40, 96, 62).flt(56, 0, 0, 70, 82).drift(5, 21), {80, 24, 14, 10, 82, 104, 4}, {28, Air, 26, 32, 34, 30}},
				{"PIANO IN THE NEXT ROOM", "keys", Layer(Noise, {0, 100, 0, 0, 0, 0, 0, 64}).amp(0, 0, 28, 24).flt(30, 10, 0, 20, 80, 16).drift(4),
					Layer(Rec, {Upright, 2, 6, 0, 127, 0, 0, 64}).amp(1, 50, 98, 54).flt(38, 6, 0, 64, 84).drift(8, 28), {96, 0, 20, 36, 44, 92, 4}, {50, Room, 16, 36, 42, 66}},
				{"HARP PIANO", "keys", Layer(Dyn, {30, 64, 46, 58, 64, 44, 4, 64}).amp(0, 6, 92, 56).flt(72, 0, 0, 66, 82).drift(6, 18),
					Layer(Rec, {Harp, 0, 12, 0, 127, 0, 0, 64}).amp(0, 20, 86, 66).flt(78, 0).drift(6, 27).place(40, 19), {62, 22, 20, 16, 74, 90, 4}, {34, Leaves, 18, 40, 36, 42}},
				{"TWO CIGARETTES", "keys", Layer(Par, {R1, 60, R3, 26, R1, 44, 88, 64}).amp(0, 5, 86, 46, 74).flt(56, 4, 0, 62, 92).tremolo(14, 66).drift(6, 19),
					Layer(Pulse, {40, 30, 20, 0, 70, 20, 0, 64}).amp(2, 6, 78, 46).flt(38, 8, 0, 56, 94).drift(8, 24), {42, 18, 26, 60, 48, 48, 4}, {48, Vinyl, 16, 46, 38, 62}},
				{"PAPER CELESTA", "keys", Layer(Stat, {R4, 64, 28, 0, R1, 22, 78, 64}).amp(0, 1, 80, 64).flt(76, 0, 0, 66, 72, 14).drift(6, 16).place(50, 14),
					Layer(Rec, {Upright, 0, 10, 0, 127, 0, 0, 88}).amp(0, 14, 80, 58).flt(60, 0, 0, 60, 88).drift(9, 31), {58, 26, 18, 10, 78, 92, 4}, {38, Paper, 18, 42, 40, 48}},
				{"DREAMT CLAVICHORD", "keys", Layer(Pulse, {24, 20, 0, 0, 112, 14, 0, 64}).amp(0, 3, 72, 44).flt(54, 22, 0, 52, 100, 8).drift(7, 20),
					Layer(Rec, {Harp, 0, 8, 0, 127, 0, 0, 64}).amp(0, 10, 74, 52).flt(82, 0).drift(8, 29), {60, 20, 30, 30, 60, 70, 4}, {36, Cloth, 14, 46, 38, 50}},
				{"UNDERWATER WURLITZER", "keys", Layer(Par, {R1, 64, R2, 44, R4, 20, 84, 64}).amp(0, 8, 88, 52).flt(42, 10, 0, 70, 90).tremolo(24, 58).drift(8, 14).sweep(14, 11),
					Layer(Rec, {Glasses, 40, 60, 110, 127, 0, 0, 64}).amp(20, 30, 92, 66).flt(60, 0).drift(7, 20), {48, 34, 18, 38, 88, 90, 4}, {40, Steam, 34, 36, 40, 50}},
				{"LAST ORDERS", "keys", Layer(Stat, {R1, 64, 44, 16, R1, 60, 88, 64}).amp(0, 4, 80, 46, 72).flt(52, 0, 0, 60, 88).tremolo(18, 60).drift(6, 17),
					Layer(Rec, {Upright, 0, 6, 0, 127, 0, 0, 64}).amp(0, 30, 90, 48, 80).flt(58, 8, 0, 60, 94).drift(9, 22), {77, 20, 26, 64, 50, 50, 4}, {52, Vinyl, 18, 44, 40, 68}},
				{"BELL TOWER KEYS", "keys", Layer(Dyn, {64, 40, 48, 36, 112, 34, 10, 64}).amp(0, 3, 84, 58).flt(70, 0, 0, 64, 80).drift(6, 18),
					Layer(Rec, {Crotales, 10, 30, 0, 127, 0, 0, 40}).amp(1, 10, 84, 68).flt(64, 0).drift(6, 25).place(48, 13), {40, 24, 22, 18, 80, 104, 4}, {34, Rain, 20, 42, 34, 38}},
				{"WOODEN MALLETS", "keys", Layer(Sine, {0, 0, 0, 0, 0, 0, 0, 64}).amp(0, 2, 70, 46, 74).flt(100, 0, 0, 50, 84).lfo(Pitch, 3, One, Exp, 3, 110, 14).drift(4),
					Layer(Rec, {Contrabass, 0, 8, 0, 127, 0, 0, 88}).amp(0, 6, 62, 46).flt(78, 0, 0, 50, 90).drift(6, 23), {46, 10, 24, 28, 54, 70, 4}, {40, Dust, 12, 46, 38, 44}},
				{"TONGUE DRUM KEYS", "keys", Layer(Dyn, {30, 64, 44, 56, 64, 40, 0, 64}).amp(0, 4, 84, 52).flt(60, 0, 0, 62, 84).drift(5, 16),
					Layer(Rec, {Tongue, 0, 8, 0, 127, 0, 0, 64}).amp(0, 30, 90, 60).flt(78, 0).drift(6, 25), {72, 20, 18, 18, 72, 80, 4}, {36, Vinyl, 18, 38, 36, 46}},
				{"MARIMBA AFTER HOURS", "keys", Layer(Stat, {R1, 64, 40, 8, R1, 44, 84, 64}).amp(0, 4, 82, 50, 70).flt(48, 0, 0, 60, 90).tremolo(14, 56).drift(6, 18),
					Layer(Rec, {Marimba, 0, 8, 0, 127, 0, 0, 64}).amp(0, 20, 84, 54).flt(60, 4, 0, 58, 90).drift(7, 26), {68, 22, 22, 46, 54, 64, 4}, {46, Cassette, 16, 42, 40, 66}},
				{"NURSERY AT DUSK", "keys", Layer(Two, {d(34), 30, d(8), 40, 0, 10, 0, 64}).amp(0, 6, 86, 58).flt(58, 0, 0, 68, 82).drift(7, 17),
					Layer(Rec, {Toybells, 0, 12, 0, 127, 0, 0, 40}).amp(0, 20, 84, 64).flt(52, 0).drift(10, 32).tremolo(12, 48), {60, 26, 20, 24, 66, 90, 4}, {48, Cloth, 18, 38, 44, 72}},
				{"MOTEL VIBRAPHONE", "keys", Layer(Par, {R1, 50, R4, 24, R2, 20, 80, 64}).amp(0, 6, 88, 58).flt(66, 0, 0, 70, 78).tremolo(18, 52).drift(5, 14),
					Layer(Rec, {Kalimba, 0, 10, 0, 127, 0, 0, 64}).amp(0, 10, 74, 56).flt(62, 0, 0, 54, 86).drift(7, 23), {54, 20, 18, 28, 70, 82, 4}, {40, Rain, 18, 40, 36, 54}},
				{"CHURCH HALL PIANO", "keys", Layer(Dyn, {30, 60, 50, 60, 64, 46, 6, 64}).amp(0, 10, 92, 54).flt(56, 0, 0, 68, 86).drift(6, 19),
					Layer(Rec, {Tubes, 0, 14, 90, 127, 0, 0, 40}).amp(2, 14, 88, 66).flt(50, 0).drift(6, 24), {44, 20, 18, 24, 70, 106, 4}, {42, Room, 20, 34, 38, 50}},
				{"WARPED CLARINET KEYS", "keys", Layer(Stat, {R1, 65, 46, 12, R1, 50, 82, 64}).amp(0, 6, 88, 50).flt(50, 0, 0, 64, 90).vibrato(5, 40).drift(8, 20),
					Layer(Rec, {Clarinet, 4, 30, 110, 127, 0, 0, 64}).amp(10, 20, 92, 54).flt(56, 0).vibrato(6, 46), {58, 26, 24, 38, 64, 72, 4}, {50, Cassette, 18, 42, 44, 88}},

				// ---- organs
				{"CHAPEL DRAWBAR", "organs", Layer(Par, {R2, 64, R3, 64, R4, 64, 60, 64}).amp(6, 127, 127, 34).flt(74, 0).tremolo(12, 66).drift(4),
					Layer(Two, {d(17), 64, d(20), 60, 0, 8, 0, 64}).amp(10, 127, 127, 38).flt(66, 0).vibrato(4, 66).drift(5, 21), {54, 24, 16, 30, 76, 78, 4}, {30, Air, 24, 30, 40, 28}},
				{"SMOKE ORGAN", "organs", Layer(Two, {d(16), 50, d(24), 40, 0, 6, 0, 64}).amp(4, 127, 127, 30, 74).flt(60, 8).vibrato(6, 78).tremolo(18, 78),
					Layer(Pulse, {30, 20, 50, 0, 64, 0, 0, 64}).amp(2, 127, 127, 28).flt(46, 10, 0, 40, 84).drift(6, 25), {46, 18, 28, 70, 54, 46, 4}, {52, Vinyl, 20, 46, 44, 58}},
				{"BROKEN REED", "organs", Layer(Pulse, {24, 30, 0, 0, 90, 20, 0, 64}).amp(24, 127, 127, 40).flt(52, 26, 30, 90, 78, 18, 10).drift(10, 29).tremolo(14, 48),
					Layer(Sid, {30, 30, 0, on(1, 5), 0, 0, 64, 64}).amp(30, 127, 127, 42).flt(44, 16, 40, 90, 80).drift(12, 22), {50, 28, 24, 40, 50, 50, 4}, {56, Air, 46, 40, 66, 70}},
				{"MARBLE STAIRS", "organs", Layer(Stat, {R2, 64, 64, 0, R1, 60, 60, 64}).amp(8, 127, 127, 48).flt(80, 0).drift(4, 10).place(30, 12),
					Layer(Ens, {63, 125, 101, 0, 64, 30, 80, 64}).amp(20, 127, 127, 54).flt(50, 4, 40, 90, 76).drift(6, 17), {40, 34, 10, 14, 90, 110, 4}, {24, Room, 30, 26, 38, 20}},
				{"FAIRGROUND", "organs", Layer(Two, {d(19), 70, d(22), 30, 0, 14, 0, 64}).amp(2, 127, 127, 26).flt(82, 0).vibrato(9, 72).drift(8, 34),
					Layer(Par, {R1, 64, R2, 64, R3, 64, 70, 64}).amp(2, 127, 127, 26).flt(88, 0, 0, 64, 64, 14).tremolo(20, 70), {52, 40, 50, 36, 58, 44, 4}, {48, Radio, 16, 60, 56, 76}},
				{"COLD SERVICE", "organs", Layer(Two, {d(25), 40, d(0), 70, 0, 4, 0, 64}).amp(14, 127, 127, 58).flt(56, 0).drift(5, 9).sweep(14, 7),
					Layer(Dens, {63, 101, 63, d(26), 0, 40, 70, 64}).amp(28, 127, 127, 62).flt(48, 6, 50, 96, 80).drift(7, 14), {58, 44, 9, 18, 84, 100, 4}, {36, Tape, 40, 24, 50, 36}},
				{"ROLLER RINK", "organs", Layer(Pulse, {60, 20, 40, 30, 64, 10, 0, 64}).amp(0, 127, 127, 24).flt(64, 12, 0, 36, 82).vibrato(5, 88).drift(4),
					Layer(Two, {d(18), 60, d(28), 40, 0, 8, 0, 64}).amp(0, 127, 127, 24).flt(72, 0).tremolo(16, 88), {48, 12, 36, 48, 64, 36, 4}, {28, Cassette, 10, 54, 34, 44}},
				{"TIN CHURCH", "organs", Layer(Wave, {s(16), 30, 20, 0, 0, 0, 0, 64}).amp(10, 127, 127, 40, 70).flt(58, 14).drift(9, 26).morph(1, 30, 9),
					Layer(Stat, {R3, 64, 64, 10, R2, 50, 70, 64}).amp(16, 127, 127, 44).flt(70, 0, 0, 64, 64, 12).tremolo(12, 58), {44, 30, 20, 54, 46, 64, 4}, {58, Fire, 32, 42, 60, 62}},
				{"STRING ORGAN", "organs", Layer(Pulse, {24, 20, 40, 0, 80, 10, 0, 64}).amp(12, 127, 127, 40).flt(50, 10, 30, 90, 80).drift(6, 22),
					Layer(Rec, {Cello, 12, 60, 110, 127, 0, 0, 64}).amp(20, 127, 127, 44).flt(76, 0).tremolo(12, 60).drift(8, 16), {80, 28, 18, 34, 64, 70, 4}, {46, Tape, 34, 36, 56, 56}},
				{"VESPERS", "organs", Layer(Par, {R2, 50, R3, 40, R4, 40, 64, 64}).amp(18, 127, 127, 56).flt(66, 0).drift(4, 11).sweep(12, 7),
					Layer(Rec, {Horn, 20, 60, 120, 127, 0, 0, 64}).amp(36, 127, 127, 62).flt(50, 0).drift(5, 18), {52, 36, 11, 16, 84, 116, 4}, {28, Air, 34, 26, 50, 30}},
				{"STEAM FAIR", "organs", Layer(Two, {d(18), 60, d(21), 44, 0, 10, 0, 64}).amp(4, 127, 127, 28, 70).flt(70, 4).vibrato(8, 70).tremolo(14, 72),
					Layer(Rec, {Bottles, 0, 40, 100, 127, 0, 0, 64}).amp(8, 127, 127, 32).flt(82, 0).vibrato(6, 76).drift(9, 25), {66, 32, 40, 38, 56, 48, 4}, {50, Steam, 24, 56, 56, 58}},
				{"BLACK CANDLES", "organs", Layer(Stat, {R1, 64, 60, 30, R12, 60, 84, 64}).amp(12, 127, 127, 48, 76).flt(48, 10, 30, 90, 82).tremolo(10, 34).drift(7, 17),
					Layer(Dens, {63, 101, 63, d(16), 0, 44, 70, 64}).amp(20, 127, 127, 52).flt(56, 8).drift(8, 24).sweep(14, 12), {50, 40, 18, 60, 58, 76, 4}, {48, Fire, 34, 40, 62, 60}},
				{"PAPER BELLOWS", "organs", Layer(Pulse, {20, 24, 60, 0, 64, 30, 0, 64}).amp(16, 127, 127, 38).flt(58, 14, 26, 80, 80, 12).drift(11, 27),
					Layer(Voice, {50, 60, 64, 0, 0, 64, 0, 64}).amp(24, 127, 127, 46).flt(66, 0).morph(0, 30, 10).drift(10, 19), {46, 34, 20, 34, 62, 60, 4}, {52, Paper, 50, 38, 64, 58}},
				{"GLASS ORGAN", "organs", Layer(Two, {d(25), 40, d(0), 60, 0, 6, 0, 64}).amp(12, 127, 127, 50).flt(60, 0).drift(5, 10),
					Layer(Rec, {Glasses, 20, 70, 120, 127, 0, 0, 64}).amp(18, 127, 127, 56).flt(76, 0).tremolo(8, 48).drift(6, 21), {70, 36, 12, 12, 86, 108, 4}, {26, 34, 36, 28, 52, 28}},
				{"TELEVISION PREACHER", "organs", Layer(Two, {d(17), 70, d(24), 50, 0, 8, 0, 64}).amp(2, 127, 127, 28, 78).flt(62, 6).vibrato(7, 82).tremolo(22, 82),
					Layer(Saw, {60, 24, 40, 0, 0, 0, 0, 64}).amp(4, 127, 127, 30).flt(42, 8, 0, 50, 88).drift(7, 21), {40, 24, 34, 72, 64, 48, 4}, {46, Radio, 14, 54, 52, 64}},
				{"FOREST PIPES", "organs", Layer(Two, {d(4), 40, d(7), 76, 0, 10, 0, 64}).amp(20, 127, 127, 46).flt(62, 0).drift(8, 14).place(40, 9),
					Layer(Rec, {Flute, 20, 80, 110, 127, 0, 0, 40}).amp(26, 127, 127, 48).flt(70, 0).drift(7, 23), {56, 44, 15, 18, 80, 94, 4}, {48, Leaves, 48, 32, 66, 38}},
				{"TRAVELLING HARMONIUM", "organs", Layer(Pulse, {24, 20, 40, 0, 64, 20, 0, 64}).amp(14, 127, 127, 40).flt(50, 10, 26, 80, 82).drift(8, 22),
					Layer(Rec, {Harmonium, 0, 40, 120, 127, 0, 0, 64}).amp(12, 127, 127, 42).flt(86, 0).drift(6, 18), {88, 22, 16, 32, 60, 66, 4}, {42, Vinyl, 34, 34, 54, 52}},
				{"PRAYER WHEEL", "organs", Layer(Two, {d(7), 50, d(16), 40, 0, 10, 0, 64}).amp(20, 127, 127, 48).flt(56, 0).tremolo(10, 30).drift(6, 15),
					Layer(Rec, {Harmonium, 16, 80, 120, 127, 0, 0, 40}).amp(24, 127, 127, 52).flt(68, 0).drift(7, 23).place(44, 12), {72, 40, 15, 18, 84, 100, 4}, {38, Shore, 46, 26, 62, 38}},
				{"REED AND BREATH", "organs", Layer(Sine, {0, 0, 0, 0, 0, 0, 0, 64}).amp(12, 127, 127, 44, 72).flt(98).drift(5, 16).tremolo(8, 54),
					Layer(Rec, {Clarinet, 10, 60, 120, 127, 0, 0, 64}).amp(16, 127, 127, 46).flt(72, 0).drift(6, 21), {76, 26, 16, 28, 70, 88, 4}, {44, Air, 40, 30, 58, 44}},
				{"SUNDAY SCHOOL", "organs", Layer(Par, {R1, 56, R2, 50, R4, 30, 72, 64}).amp(8, 127, 127, 40, 70).flt(60, 0).tremolo(14, 58).drift(6, 18),
					Layer(Rec, {Voices, 10, 70, 120, 127, 0, 0, 64}).amp(28, 127, 127, 54).flt(60, 0).drift(8, 24), {48, 34, 18, 36, 74, 94, 4}, {46, Room, 34, 30, 60, 62}},

				// ---- leads
				{"SILVER THREAD", "leads", Layer(Saw, {40, 20, 0, 0, 0, 0, 0, 64}).amp(8, 127, 127, 50, 70, 34).flt(56, 20, 20, 80, 88).vibrato(4).echo(64, 36, 50),
					Layer(Pulse, {30, 20, 0, 0, 70, 40, 0, 64}).amp(14, 127, 127, 54, 64, 40).flt(62, 6, 30, 80, 80).drift(7, 21), {46, 26, 30, 36, 54, 60, 0}, {26, Air, 12, 48, 40, 26}},
				{"LONELY WHISTLE", "leads", Layer(Sine, {0, 0, 0, 0, 0, 0, 0, 64}).amp(20, 127, 127, 52, 72, 46).flt(110).vibrato(8, 78).scoop(5, 60),
					Layer(Noise, {0, 40, 0, 0, 0, 0, 0, 64}).amp(24, 127, 127, 50).flt(36, 60, 20, 80, 70, 56, 60).drift(6), {22, 20, 20, 18, 50, 96, 0}, {34, Vinyl, 20, 40, 56, 50}},
				{"CRYING WIRE", "leads", Layer(Saw, {20, 40, 0, 0, 0, 30, 0, 64}).amp(2, 127, 127, 48, 84, 38).flt(50, 40, 24, 86, 102).vibrato(6, 82).scoop(7, 70),
					Layer(Dyn, {64, 60, 74, 60, 80, 64, 50, 64}).amp(6, 127, 127, 50, 70, 42).flt(66, 0, 0, 70, 84).drift(6, 24), {48, 30, 40, 72, 44, 56, 0}, {30, Tape, 14, 56, 44, 54}},
				{"SAND FLUTE", "leads", Layer(Two, {d(40), 50, d(43), 40, 0, 6, 0, 64}).amp(28, 127, 127, 54, 64, 30).flt(64, 0, 30, 80, 80).vibrato(6, 74).scoop(4, 54),
					Layer(Noise, {0, 30, 0, 0, 0, 0, 0, 64}).amp(20, 60, 80, 50).flt(44, 40, 0, 60, 76, 50, 30).drift(5), {28, 26, 24, 14, 58, 84, 0}, {40, Dust, 30, 38, 70, 34}},
				{"PIRATE RADIO", "leads", Layer(Sid, {40, 60, 0, on(2, 5), on(2, 4), 0, 90, 64}).amp(0, 127, 127, 40, 76, 28).flt(52, 34, 12, 70, 98).vibrato(5, 90).morph(6, 20, 16),
					Layer(Wave, {s(20), 50, 40, 0, 0, 0, 0, 64}).amp(4, 127, 127, 44, 64, 32).flt(60, 10, 0, 64, 86).crush(30).drift(6, 26), {50, 44, 46, 66, 48, 44, 0}, {56, Radio, 10, 62, 50, 72}},
				{"VELVET SAW", "leads", Layer(Saw, {90, 40, 0, 0, 0, 40, 0, 64}).amp(12, 127, 127, 56, 64, 30).flt(44, 14, 40, 90, 94).drift(5).vibrato(3, 80),
					Layer(Voice, {60, 30, 64, 0, 0, 64, 0, 64}).amp(20, 127, 127, 58, 64, 36).flt(70, 0).morph(0, 40, 12).vibrato(4, 76), {42, 38, 22, 40, 76, 74, 0}, {32, Cassette, 22, 38, 52, 44}},
				{"PORCELAIN", "leads", Layer(Stat, {R1, 64, 56, 8, R2, 50, 84, 64}).amp(4, 40, 100, 60, 64, 22).flt(78, 0, 0, 84, 74).vibrato(5, 70).echo(48, 40, 56),
					Layer(Par, {R2, 44, R4, 34, R3, 30, 80, 64}).amp(0, 10, 88, 62, 64, 22).flt(84, 0, 0, 70, 70, 16).drift(5, 23), {38, 24, 34, 10, 82, 92, 1}, {24, Rain, 18, 42, 58, 24}},
				{"RED LINE", "leads", Layer(Pulse, {50, 60, 60, 0, 40, 60, 0, 64}).amp(0, 127, 127, 42, 80, 26).flt(48, 46, 10, 74, 106).drift(5).morph(4, 50, 18),
					Layer(Saw, {110, 70, 40, 0, 0, 0, 0, 64}).amp(2, 127, 127, 46, 72, 30).flt(58, 12, 16, 76, 92).drift(9, 27), {54, 36, 54, 84, 72, 38, 0}, {28, Sparks, 8, 70, 36, 46}},
				{"DUST THEREMIN", "leads", Layer(Wave, {s(1), 10, 30, 0, 0, 0, 0, 64}).amp(34, 127, 127, 60, 68, 70).flt(58, 8, 40, 90, 80).vibrato(11, 76).sweep(12, 14),
					Layer(Sine, {0, 0, 0, 0, 0, 0, 0, 64}).amp(40, 127, 127, 62, 76, 78).flt(100).vibrato(13, 72), {50, 40, 18, 24, 60, 88, 0}, {50, Vinyl, 26, 36, 60, 66}},
				{"GLASS VOICE", "leads", Layer(Saw, {30, 24, 0, 0, 0, 0, 0, 64}).amp(14, 127, 127, 52, 68, 34).flt(50, 18, 30, 84, 90).vibrato(5),
					Layer(Rec, {Glasses, 16, 40, 110, 127, 0, 0, 64}).amp(20, 127, 127, 60, 64, 36).flt(86, 0).vibrato(6, 72).echo(48, 34, 50), {76, 30, 24, 28, 64, 84, 0}, {34, Vinyl, 20, 42, 54, 40}},
				{"FLUTE FROM A TAPE", "leads", Layer(Two, {d(40), 60, d(41), 50, 0, 10, 0, 64}).amp(20, 127, 127, 52, 68, 24).flt(56, 4, 24, 80, 84).drift(9, 26),
					Layer(Rec, {Flute, 4, 40, 110, 127, 0, 0, 64}).amp(10, 127, 127, 50, 74, 24).flt(60, 8).drift(12, 34).scoop(4, 58), {78, 20, 24, 58, 50, 66, 0}, {54, Cassette, 22, 46, 64, 86}},
				{"HORN CALL", "leads", Layer(Pulse, {40, 24, 20, 0, 76, 20, 0, 64}).amp(20, 127, 127, 54, 70, 26).flt(40, 10, 36, 88, 98).scoop(6, 56).vibrato(3, 72),
					Layer(Rec, {Horn, 0, 16, 110, 127, 0, 0, 64}).amp(12, 127, 127, 56, 72, 26).flt(78, 0).drift(6, 20), {76, 18, 20, 40, 48, 94, 0}, {36, Rain, 20, 38, 56, 44}},
				{"VIOLA ON A TRAIN", "leads", Layer(Saw, {24, 30, 0, 0, 0, 0, 0, 64}).amp(18, 127, 127, 54, 72, 34).flt(46, 20, 30, 84, 94).vibrato(6, 76),
					Layer(Rec, {Violas, 4, 50, 120, 127, 0, 0, 64}).amp(16, 127, 127, 58, 70, 34).flt(80, 0).drift(7, 24), {80, 28, 30, 44, 60, 78, 0}, {44, Rain, 22, 42, 58, 54}},
				{"SODIUM LIGHT", "leads", Layer(Sid, {50, 44, 0, on(2, 5), 0, 0, 64, 64}).amp(4, 127, 127, 46, 78, 32).flt(46, 30, 18, 80, 102).vibrato(5, 84).sweep(10, 15),
					Layer(Saw, {80, 50, 40, 0, 0, 0, 0, 64}).amp(8, 127, 127, 50, 68, 34).flt(52, 14, 24, 84, 92).drift(8, 22), {46, 34, 32, 66, 68, 60, 0}, {40, 101, 14, 50, 50, 56}},
				{"MERCURY SPOON", "leads", Layer(Sine, {0, 0, 0, 0, 0, 0, 0, 64}).amp(12, 127, 127, 54, 74, 60).flt(110).vibrato(7, 74).scoop(8, 50),
					Layer(Rec, {Glasses, 24, 50, 120, 127, 0, 0, 64}).amp(24, 127, 127, 64, 64, 50).flt(82, 0).drift(6, 18), {62, 34, 20, 14, 66, 108, 0}, {30, Steam, 26, 38, 62, 38}},
				{"BENT ANTENNA", "leads", Layer(Dyn, {64, 54, 66, 54, 96, 56, 40, 64}).amp(2, 127, 127, 46, 80, 36).flt(58, 16, 10, 74, 96).scoop(9, 62).vibrato(6, 86),
					Layer(Wave, {s(22), 40, 50, 0, 0, 0, 0, 64}).amp(6, 127, 127, 48, 70, 40).flt(62, 14).crush(16).morph(1, 40, 14), {50, 38, 44, 70, 52, 54, 0}, {50, Radio, 12, 58, 56, 68}},
				{"HUMMING WIRES", "leads", Layer(Voice, {70, 40, 64, 0, 0, 64, 0, 64}).amp(16, 127, 127, 56, 68, 36).flt(68, 0).morph(0, 36, 11).vibrato(5, 74),
					Layer(Pulse, {30, 26, 0, 0, 84, 30, 0, 64}).amp(20, 127, 127, 56, 64, 38).flt(48, 14, 32, 86, 88).drift(7, 23), {44, 34, 20, 34, 64, 80, 0}, {38, 16, 22, 40, 54, 42}},
				{"SMALL HOURS", "leads", Layer(Stat, {R1, 64, 50, 14, R1, 44, 80, 64}).amp(8, 60, 110, 58, 70, 28).flt(58, 0, 0, 80, 84).vibrato(5, 68).echo(64, 40, 54),
					Layer(Rec, {Bottles, 0, 30, 110, 127, 0, 0, 64}).amp(12, 80, 112, 58, 64, 28).flt(78, 0).drift(7, 22), {62, 24, 18, 24, 60, 96, 0}, {42, Vinyl, 20, 38, 58, 48}},
				{"BOWED SAW", "leads", Layer(Sine, {0, 0, 0, 0, 0, 0, 0, 64}).amp(26, 127, 127, 58, 76, 72).flt(104).vibrato(12, 70).drift(8, 20),
					Layer(Rec, {Vibes, 24, 60, 120, 127, 0, 0, 64}).amp(30, 127, 127, 62, 64, 66).flt(74, 0).vibrato(10, 70), {54, 30, 18, 26, 58, 104, 0}, {44, Vinyl, 26, 36, 60, 58}},
				{"NOIR TRUMPET", "leads", Layer(Pulse, {34, 20, 0, 0, 96, 10, 0, 64}).amp(16, 127, 127, 52, 68, 28).flt(38, 16, 30, 82, 96).vibrato(4, 76),
					Layer(Rec, {Muted, 0, 12, 110, 127, 0, 0, 64}).amp(8, 127, 127, 54, 72, 28).flt(82, 0).scoop(4, 60).drift(6, 24), {86, 16, 20, 40, 44, 92, 0}, {44, Rain, 16, 40, 52, 48}},
				{"LONG DISTANCE GUITAR", "leads", Layer(Saw, {40, 34, 0, 0, 0, 0, 0, 64}).amp(20, 127, 127, 58, 74, 40).flt(44, 18, 32, 88, 92).vibrato(5, 72),
					Layer(Rec, {Ebow, 0, 30, 120, 127, 0, 0, 64}).amp(22, 127, 127, 60, 78, 40).flt(76, 0).vibrato(4, 68).echo(64, 40, 50), {80, 26, 34, 52, 66, 98, 0}, {36, Air, 20, 36, 56, 40}},
				{"CLARINET IN THE RAIN", "leads", Layer(Two, {d(4), 40, d(40), 40, 0, 8, 0, 64}).amp(16, 127, 127, 52, 66, 26).flt(56, 0, 24, 82, 84).drift(7, 20),
					Layer(Rec, {Clarinet, 0, 14, 110, 127, 0, 0, 64}).amp(12, 127, 127, 54, 68, 26).flt(84, 0).drift(6, 23).vibrato(3, 70), {84, 20, 18, 22, 52, 90, 0}, {46, Rain, 22, 34, 54, 40}},
				{"ONE VIOLIN SECTION", "leads", Layer(Ens, {63, 63, 63, 0, 64, 20, 60, 64}).amp(26, 127, 127, 58, 64, 36).flt(48, 10, 40, 90, 90).drift(7, 17),
					Layer(Rec, {Violins, 0, 40, 120, 127, 0, 0, 64}).amp(24, 127, 127, 60, 66, 36).flt(82, 0).drift(6, 22), {78, 26, 18, 30, 72, 98, 0}, {34, Vinyl, 22, 36, 56, 36}},
				{"SINGING CROWD", "leads", Layer(Voice, {30, 50, 64, 0, 0, 64, 0, 64}).amp(28, 127, 127, 58, 64, 34).flt(74, 0).morph(0, 30, 9).vibrato(4, 72),
					Layer(Rec, {Voices, 0, 40, 120, 127, 0, 0, 64}).amp(26, 127, 127, 60, 68, 34).flt(78, 0).drift(7, 24), {66, 28, 20, 38, 76, 104, 0}, {38, Room, 26, 34, 60, 50}},

				// ---- bass
				{"LONG WAY DOWN", "bass", Layer(Sine, {0, 0, 0, 0, 0, 0, 0, 64}).amp(0, 127, 127, 36, 72, 12).flt(90),
					Layer(Saw, {90, 40, 20, 0, 0, 30, 0, 64}).amp(4, 127, 127, 40, 64, 14).flt(38, 10, 20, 84, 88, 12).drift(7).sweep(14, 10), {44, 16, 20, 52, 24, 10, 0}, {34, Tape, 16, 40, 30, 46}},
				{"FADED ORCHARD", "bass", Layer("01000000000000004000645e20512140000050000a003d403840400040401c007f00404d463764001600400000004000000040000000400000"),
					Layer("28000d18617f000040097f7f264736400c0037000d0041403d40400040401c007f000000000008000700400000004000000040000000400000"), {52, 18, 47, 65, 29, 5, 0}, {45, 11, 17, 39, 25, 73}},
				{"WARM ENGINE", "bass", Layer(Saw, {20, 20, 0, 0, 30, 90, 20, 64}).amp(2, 127, 127, 34, 74, 10).flt(26, 20, 0, 70, 90).drift(4),
					Layer(Pulse, {30, 24, 60, 0, 60, 30, 0, 64}).amp(2, 127, 127, 36, 64, 12).flt(32, 8, 0, 64, 92, 10).drift(6, 20), {42, 14, 30, 60, 22, 8, 0}, {36, Cassette, 12, 44, 28, 56}},
				{"RUBBER SOUL FM", "bass", Layer(Stat, {R1, 64, 40, 10, R1, 50, 90, 64}).amp(0, 16, 76, 34, 72, 6).flt(50, 0, 0, 50, 96),
					Layer(Sine, {0, 0, 0, 0, 0, 0, 0, 64}).amp(0, 40, 84, 36, 68, 6).flt(90), {56, 0, 24, 44, 14, 12, 0}, {30, Tape, 8, 48, 34, 32}},
				{"GRAVEL ROAD", "bass", Layer(Sid, {70, 30, 0, on(1, 5), 0, 0, 64, 64}).amp(0, 127, 110, 34, 84, 8).flt(34, 30, 0, 60, 100).drift(5).sweep(10, 20, Rnd),
					Layer(Sine, {0, 0, 0, 0, 0, 0, 0, 64}).amp(0, 127, 127, 36, 70, 8).flt(84), {60, 10, 40, 92, 18, 6, 0}, {48, Fire, 14, 52, 32, 62}},
				{"DEEP TENANT", "bass", Layer(Sine, {0, 0, 0, 0, 0, 0, 0, 64}).amp(3, 127, 127, 44, 64, 24).flt(84),
					Layer(Two, {d(2), 40, d(5), 60, 0, 10, 0, 64}).amp(20, 127, 127, 50, 64, 26).flt(30, 6, 40, 90, 86, 10).drift(6, 12).morph(1, 40, 8), {40, 24, 12, 28, 34, 24, 0}, {30, Room, 30, 28, 40, 30}},
				{"PULSE CHECK", "bass", Layer(Pulse, {24, 20, 80, 0, 70, 20, 0, 64}).amp(0, 8, 66, 30, 74, 0).flt(28, 40, 0, 44, 112),
					Layer(Saw, {30, 24, 0, 0, 20, 60, 0, 64}).amp(0, 6, 62, 30, 70, 0).flt(34, 24, 0, 40, 104, 12).drift(5), {46, 8, 40, 66, 26, 8, 0}, {20, Digital, 6, 60, 24, 28}},
				{"SLEEPING GIANT", "bass", Layer(Saw, {100, 60, 40, 0, 20, 60, 0, 64}).amp(10, 127, 127, 54, 72, 20).flt(28, 12, 50, 96, 92).drift(6, 9).sweep(18, 7),
					Layer(Sine, {0, 0, 0, 0, 0, 0, 0, 64}).amp(4, 127, 127, 48, 72, 20).flt(80), {54, 26, 14, 58, 40, 26, 0}, {40, Shore, 40, 26, 46, 50}},
				{"TWO STROKE", "bass", Layer(Par, {R12, 70, R1, 60, R1, 40, 96, 64}).amp(0, 30, 80, 32, 82, 4).flt(38, 14, 0, 54, 100),
					Layer(Pulse, {40, 40, 0, 0, 40, 40, 0, 64}).amp(0, 24, 76, 34, 70, 4).flt(44, 16, 0, 50, 98, 16).drift(7, 26), {40, 20, 56, 82, 28, 10, 0}, {34, Sparks, 10, 58, 30, 48}},
				{"BOTTLED LOW", "bass", Layer(Sine, {0, 0, 0, 0, 0, 0, 0, 64}).amp(0, 127, 127, 40, 74, 10).flt(88),
					Layer(Rec, {Bottles, 4, 30, 90, 127, 0, 0, 64}).amp(6, 127, 127, 44, 72, 12).flt(56, 8).drift(6), {60, 14, 20, 56, 26, 16, 0}, {36, Cassette, 14, 40, 34, 48}},
				{"DOUBLE BASS CELLAR", "bass", Layer(Sine, {0, 0, 0, 0, 0, 0, 0, 64}).amp(0, 20, 96, 40, 72, 4).flt(80),
					Layer(Rec, {Contrabass, 0, 6, 0, 127, 0, 0, 64}).amp(0, 60, 100, 42, 72, 4).flt(80, 0).drift(5, 22), {72, 10, 18, 40, 16, 20, 0}, {34, Room, 10, 40, 34, 50}},
				{"SMOKY UPRIGHT", "bass", Layer(Saw, {20, 20, 0, 0, 0, 70, 0, 64}).amp(0, 10, 84, 36, 74, 6).flt(26, 16, 0, 52, 98).drift(4),
					Layer(Rec, {Contrabass, 0, 10, 0, 127, 0, 0, 64}).amp(0, 40, 96, 38, 78, 6).flt(66, 8, 0, 60, 84).drift(6, 26), {70, 14, 24, 60, 18, 14, 0}, {44, Vinyl, 12, 44, 38, 62}},
				{"FUSE BOX", "bass", Layer(Sid, {80, 30, 0, on(1, 5), 0, 0, 64, 64}).amp(0, 14, 74, 32, 86, 4).flt(30, 44, 0, 48, 112).drift(5, 20),
					Layer(Sine, {0, 0, 0, 0, 0, 0, 0, 64}).amp(0, 30, 82, 34, 74, 4).flt(80), {52, 8, 44, 90, 16, 8, 0}, {40, Sparks, 8, 60, 34, 54}},
				{"WET CONCRETE", "bass", Layer(Stat, {R1, 64, 60, 40, R1, 70, 92, 64}).amp(0, 24, 82, 38, 78, 8).flt(38, 14, 0, 56, 98).drift(4, 15),
					Layer(Sine, {0, 0, 0, 0, 0, 0, 0, 64}).amp(0, 60, 90, 40, 72, 8).flt(84), {54, 0, 24, 66, 20, 24, 0}, {42, Rain, 12, 44, 36, 48}},
				{"WALKING HOME", "bass", Layer(Two, {d(3), 40, d(6), 40, 0, 6, 0, 64}).amp(0, 14, 84, 36, 70, 5).flt(36, 6, 0, 52, 94).drift(5, 19),
					Layer(Rec, {Contrabass, 0, 8, 0, 127, 0, 0, 64}).amp(0, 30, 92, 36, 70, 5).flt(74, 0).drift(6, 25), {64, 12, 20, 36, 22, 26, 0}, {36, Leaves, 10, 42, 36, 40}},
				{"DUB PLATE", "bass", Layer(Sine, {0, 0, 0, 0, 0, 0, 0, 64}).amp(1, 127, 124, 42, 82, 16).flt(70),
					Layer(Saw, {30, 20, 0, 0, 0, 100, 40, 64}).amp(2, 127, 124, 42, 70, 16).flt(20, 10, 0, 64, 84, 0).drift(4, 14), {40, 10, 18, 58, 14, 16, 0}, {48, Vinyl, 10, 40, 36, 60}},
				{"GROWLER", "bass", Layer(Voice, {30, 90, 64, 0, 0, 64, 0, 64}).amp(4, 127, 127, 40, 84, 14).flt(50, 20, 0, 64, 84).morph(0, 60, 24).drift(6, 18),
					Layer(Sine, {0, 0, 0, 0, 0, 0, 0, 64}).amp(2, 127, 127, 40, 76, 14).flt(80), {58, 24, 28, 80, 22, 10, 0}, {32, Tape, 12, 46, 36, 50}},
				{"HORN OF THE DEEP", "bass", Layer(Sine, {0, 0, 0, 0, 0, 0, 0, 64}).amp(6, 127, 127, 50, 72, 26).flt(80),
					Layer(Rec, {Horn, 6, 30, 110, 127, 0, 0, 64}).amp(24, 127, 127, 54, 76, 28).flt(44, 8, 40, 94, 88).drift(6, 16), {54, 22, 14, 50, 36, 38, 0}, {38, Room, 28, 30, 44, 46}},
				{"TROMBONE FLOOR", "bass", Layer(Sine, {0, 0, 0, 0, 0, 0, 0, 64}).amp(2, 127, 127, 44, 72, 20).flt(90),
					Layer(Rec, {Trombone, 0, 12, 110, 127, 0, 0, 64}).amp(6, 127, 127, 42, 78, 20).flt(44, 6, 18, 70, 92).drift(5, 20), {46, 10, 14, 58, 14, 18, 0}, {26, Dust, 12, 40, 34, 44}},
				{"MARIMBA LOW END", "bass", Layer(Sine, {0, 0, 0, 0, 0, 0, 0, 64}).amp(0, 20, 92, 40, 72, 0).flt(88),
					Layer(Rec, {Marimba, 0, 8, 0, 127, 0, 0, 64}).amp(0, 14, 74, 42, 74).flt(60, 0, 0, 52, 90).drift(5, 22), {50, 8, 14, 50, 16, 20, 0}, {28, Vinyl, 10, 42, 34, 50}},
				{"HARMONIUM CELLAR", "bass", Layer(Sine, {0, 0, 0, 0, 0, 0, 0, 64}).amp(4, 127, 127, 46, 74, 14).flt(84),
					Layer(Rec, {Harmonium, 4, 30, 120, 127, 0, 0, 64}).amp(10, 127, 127, 46, 80, 14).flt(34, 14, 24, 80, 90).drift(6, 18), {48, 16, 12, 66, 18, 22, 0}, {32, Fire, 16, 36, 38, 48}},

			};
			return all;
		}

		// VOL of both sounds of each recipe, so that all are about as loud as each other: measured, nativeMonomachineTest volumes
		struct Volume
		{
			uint8_t a, b;
		};
		constexpr Volume g_volumes[] = {
#include "nativePresetVolumes.h"
		};
		// The two sounds of these are far louder or softer by themselves than together with the texture, DRIVE and SPACE: VOL
		// that brings each to -19 to -29 dB, its peaks under -4 (measured on track 1 with one voice and no sound B)
		struct Alone
		{
			const char* name;
			Volume volume;
		};
		constexpr Alone g_alone[] = {
			{"RADIATOR HYMN", {78, 43}},
			{"GLASS RAIN", {90, 77}},
			{"TOY PIANO SHOP", {127, 101}},
			{"KALIMBA DUST", {86, 97}},
			{"DAMP CELLAR", {99, 76}},
			{"PAPER HARP", {64, 95}},
			{"SMALL MACHINES", {91, 95}},
			{"MUSIC BOX FOR NOBODY", {127, 113}},
			{"SEVEN MARBLES", {87, 74}},
			{"MATCHSTICK ORCHESTRA", {113, 85}},
			{"PIZZICATO GHOSTS", {127, 74}},
			{"FELT ROOM", {43, 113}},
			{"WORN WURLY", {94, 62}},
			{"VESPERS", {35, 43}},
			{"LONELY WHISTLE", {40, 60}},
			{"SAND FLUTE", {58, 78}},
			{"GRAVEL ROAD", {36, 33}},
			{"FUSE BOX", {37, 33}},
		};

		Volume volumeOf(const size_t _recipe) { return _recipe < std::size(g_volumes) ? g_volumes[_recipe] : Volume{64, 64}; }

		ed::MmKit kitOf(Layer _a, Layer _b, const Volume _volume, const Mix& _mix, const Texture& _texture)
		{
			auto k = blankMonoKit(0);
			ed::mmAddLayers(k);
			_a.pages[1][5] = _volume.a;
			_b.pages[1][5] = _volume.b;
			k.machines[0] = _a.machine;
			k.tracks[0].pages = _a.pages;
			const auto second = ed::mmSecondOf(0);
			auto& layer = k.more[ed::mmLayerOf(second)];
			const auto t = ed::mmLayerTrack(second);
			layer.machines[t] = _b.machine;
			layer.tracks[t].pages = _b.pages;
			layer.tracks[t].midi[ed::MmSecondOn] = 1;
			std::copy(_mix.begin(), _mix.end(), layer.tracks[t].midi.begin() + ed::MmSecondBlend);
			std::copy(_texture.begin(), _texture.end(), layer.tracks[t].multiEnv.begin());
			return k;
		}
		Preset presetOf(const std::string& _name, const std::string& _group, const Layer& _a, const Layer& _b, const Volume _volume, const Mix& _mix, const Texture& _texture)
		{
			const auto* const a = ed::mmMachine(_a.machine);
			const auto* const b = ed::mmMachine(_b.machine);
			return {_name, _group, std::string(a ? a->name : "") + " + " + (b ? b->name : ""), kitOf(_a, _b, _volume, _mix, _texture)};
		}

		// The same numbers on every computer.
		class Random
		{
		public:
			explicit Random(const uint32_t _seed) : m_state(_seed * 0x9e3779b1u ^ 0x7f4a7c15u) { for(int i = 0; i < 8; ++i) next(); }
			int between(const int _low, const int _high) { return _low + static_cast<int>(next() % static_cast<uint32_t>(_high - _low + 1)); }
			bool chance(const int _percent) { return between(1, 100) <= _percent; }
			// _value and up to _by to each side, most often near it
			uint8_t near(const uint8_t _value, const int _by, const int _low = 0, const int _high = 127)
			{
				return static_cast<uint8_t>(std::clamp(_value + (between(-_by, _by) + between(-_by, _by)) / 2, _low, _high));
			}
			template<typename T> T oneOf(const std::initializer_list<T> _values) { return *(_values.begin() + between(0, static_cast<int>(_values.size()) - 1)); }

		private:
			uint32_t next()
			{
				if(!m_state)
					m_state = 1;
				m_state ^= m_state << 13;
				m_state ^= m_state >> 17;
				m_state ^= m_state << 5;
				return m_state;
			}
			uint32_t m_state;
		};

		// Another wave of the same family, or a neighbour
		uint8_t otherWave(Random& _r, const uint8_t _value)
		{
			const int w = _value / 2;
			const auto within = [&](const int _low, const int _high) { return d(_r.between(_low, _high)); };
			return w < 8 ? within(0, 5) : w < 16 ? within(8, 15) : w < 29 ? within(16, 28) : w < 32 ? within(29, 31) : w < 40 ? within(32, 39) : w < 48 ? within(40, 47) : within(48, 63);
		}
		void vary(Random& _r, Layer& _l)
		{
			auto& syn = _l.pages[0];
			auto& amp = _l.pages[1];
			auto& filter = _l.pages[2];
			auto& effects = _l.pages[3];
			const auto move = [&](const std::initializer_list<int> _which, const int _by) { for(const auto i : _which) syn[static_cast<size_t>(i)] = _r.near(syn[static_cast<size_t>(i)], _by); };
			switch(_l.machine)
			{
			case Saw: move({0, 1, 2}, 30); if(_r.chance(40)) syn[5] = _r.oneOf<uint8_t>({0, 0, 30, 60}); break;
			case Pulse: move({0, 1, 5}, 24); syn[4] = _r.near(syn[4], 30, 10, 118); break;
			case Sid: move({0, 1}, 30); break;
			case Wave: syn[0] = s(std::clamp(syn[0] / 4 + _r.between(-3, 3), 0, 31)); move({1, 2}, 30); break;
			case Two: syn[0] = otherWave(_r, syn[0]); syn[2] = otherWave(_r, syn[2]); move({1, 3}, 26); break;
			case Dens: syn[3] = otherWave(_r, syn[3]); move({5, 6}, 24); break;
			case Ens: move({5, 6}, 24); break;
			case Stat: move({2, 5, 6}, 18); if(_r.chance(35)) syn[4] = _r.oneOf<uint8_t>({R1, R2, R3, R4}); break;
			case Par: move({1, 3, 5}, 18); if(_r.chance(35)) syn[4] = _r.oneOf<uint8_t>({R2, R3, R4}); break;
			case Dyn: move({2, 3, 5}, 16); break;
			case Voice: move({0, 1}, 20); break;
			case Rec: syn[1] = _r.near(syn[1], 24, 0, 80); syn[2] = _r.near(syn[2], 30, 10); if(syn[3]) syn[3] = _r.near(syn[3], 30, 30); if(_r.chance(20)) syn[5] = on(1, 2); break;
			default: break;
			}
			amp[0] = _r.near(amp[0], amp[0] > 24 ? 10 : amp[0] ? 4 : 0);
			if(amp[2] < 120)
				amp[2] = _r.near(amp[2], 8);
			amp[3] = _r.near(amp[3], 10);
			amp[4] = _r.near(amp[4], 6, 56, 92);
			if(filter[1] < 120)
				filter[1] = _r.near(filter[1], 12, 20);
			filter[3] = _r.near(filter[3], 10, 0, 60);
			filter[4] = _r.near(filter[4], filter[4] ? 12 : 0);
			filter[5] = _r.near(filter[5], 12);
			filter[7] = _r.near(filter[7], 12, 30, 120);
			if(effects[4] > 64 && _r.chance(30))
				effects[3] = _r.oneOf<uint8_t>({32, 48, 64, 96});
			for(auto* l : {&_l.pages[4], &_l.pages[5], &_l.pages[6]})
				if((*l)[7])
				{
					(*l)[5] = _r.near((*l)[5], (*l)[4] ? 8 : 10, 3);
					(*l)[7] = _r.near((*l)[7], std::max(2, (*l)[7] / 3), 1);
				}
		}
	}

	const std::vector<std::string>& presetGroups()
	{
		static const std::vector<std::string> all{"pads", "brass", "plucks", "keys", "organs", "leads", "bass"};
		return all;
	}

	std::vector<Preset> presets()
	{
		std::vector<Preset> all;
		const auto& from = recipes();
		for(size_t i = 0; i < from.size(); ++i)
			all.push_back(presetOf(from[i].name, from[i].group, from[i].a, from[i].b, volumeOf(i), from[i].mix, from[i].texture));
		for(const auto& [name, volume] : g_alone)
			if(const auto it = std::find_if(all.begin(), all.end(), [n = std::string(name)](const auto& _p) { return _p.name == n; }); it != all.end())
				it->alone = {volume.a, volume.b};
		return all;
	}

	Preset makePreset(const std::string& _group, const uint32_t _seed)
	{
		Random r(_seed);
		const auto& all = recipes();
		std::vector<size_t> own;
		for(size_t i = 0; i < all.size(); ++i)
			if(all[i].group == _group)
				own.push_back(i);
		if(own.empty())
			return makePreset(presetGroups().front(), _seed);
		const auto any = [&] { return own[static_cast<size_t>(r.between(0, static_cast<int>(own.size()) - 1))]; };
		const auto a = any(), strip = any(), wear = any();
		auto b = any();
		if(b == a)
			b = own[(static_cast<size_t>(std::find(own.begin(), own.end(), a) - own.begin()) + 1) % own.size()];
		// two noises are no note: then the first keeps the sound B it was made with
		if(all[a].a.machine == Noise && all[b].b.machine == Noise)
			b = a;
		auto first = all[a].a, second = all[b].b;
		vary(r, first);
		vary(r, second);
		// a bass keeps one of its two sounds a plain sine
		if(_group == "bass" && first.machine != Sine && second.machine != Sine)
			for(const auto i : own)
				if(all[i].a.machine == Sine)
				{
					first = all[i].a;
					return presetOf("", _group, first, second, {volumeOf(i).a, volumeOf(b).b}, all[i].mix, all[wear].texture);
				}
		auto mix = all[strip].mix;
		auto texture = all[wear].texture;
		mix[0] = r.near(mix[0], 14, 20, 96);
		for(size_t i = 1; i < 6; ++i)
			mix[i] = r.near(mix[i], 14, i == 2 ? 4 : 0);
		mix[6] = all[a].mix[6];
		if(_group == "bass")
			mix[5] = std::min<uint8_t>(mix[5], 24);
		// half of them with a noise nobody has heard yet
		texture[ed::MmTextureKind] = static_cast<uint8_t>(r.chance(50) ? r.between(ed::g_mmTextureNamed, ed::g_mmTextureKinds - 1) : r.between(0, ed::g_mmTextureNamed - 1));
		texture[ed::MmTextureNoise] = r.near(texture[ed::MmTextureNoise], 14, 14, 74);
		for(const auto i : {ed::MmTextureBreathe, ed::MmTextureRate, ed::MmTextureVary, ed::MmTextureWear})
			texture[i] = r.near(texture[i], 16, 4);
		return presetOf("", _group, first, second, {volumeOf(a).a, volumeOf(b).b}, mix, texture);
	}
}
