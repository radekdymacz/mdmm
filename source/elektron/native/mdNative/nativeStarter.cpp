#include "nativeMachinedrum.h"

#include "nativeMachines.h"

#include "elektronData/mdMachines.h"

#include <algorithm>
#include <cstring>

namespace mdNative
{
	namespace ed = elektronData;

	namespace
	{
		using Kit = ed::MdKit;
		using Pattern = ed::MdPattern;

		struct Voice
		{
			const char* machine;
			uint8_t level, pan, reverb;
			int8_t muteGroup;
		};

		// One set of sixteen: the kick to the percussion, in the order of the machine's own TRIG keys.
		using Set = std::array<Voice, 16>;

		constexpr Set g_analog{{
			{"TRX-BD", 112, 64, 0, -1}, {"TRX-SD", 100, 64, 10, -1}, {"TRX-XT", 92, 40, 8, -1}, {"TRX-XT", 92, 64, 8, -1},
			{"TRX-XT", 92, 88, 8, -1}, {"TRX-CP", 92, 64, 20, -1}, {"TRX-RS", 88, 54, 10, -1}, {"TRX-CB", 80, 78, 8, -1},
			{"TRX-CH", 84, 58, 0, 9}, {"TRX-OH", 84, 58, 4, -1}, {"TRX-CY", 80, 74, 14, -1}, {"TRX-MA", 78, 46, 4, -1},
			{"TRX-CL", 80, 84, 10, -1}, {"TRX-B2", 104, 64, 0, -1}, {"TRX-SD", 90, 84, 20, -1}, {"TRX-XC", 88, 36, 10, -1}}};
		constexpr Set g_fm{{
			{"EFM-BD", 112, 64, 0, -1}, {"EFM-SD", 98, 64, 10, -1}, {"EFM-XT", 90, 40, 8, -1}, {"EFM-XT", 90, 64, 8, -1},
			{"EFM-XT", 90, 88, 8, -1}, {"EFM-CP", 92, 64, 18, -1}, {"EFM-RS", 88, 54, 10, -1}, {"EFM-CB", 80, 78, 10, -1},
			{"EFM-HH", 82, 58, 0, 9}, {"EFM-HH", 82, 58, 4, -1}, {"EFM-CY", 80, 74, 14, -1}, {"GND-NS", 60, 46, 8, -1},
			{"GND-IM", 80, 84, 20, -1}, {"GND-SIN", 96, 64, 0, -1}, {"EFM-CB", 76, 30, 20, -1}, {"EFM-RS", 80, 96, 16, -1}}};
		constexpr Set g_physical{{
			{"P-I-BD", 112, 64, 0, -1}, {"P-I-SD", 100, 64, 10, -1}, {"P-I-MT", 92, 40, 10, -1}, {"P-I-MT", 92, 64, 10, -1},
			{"P-I-MT", 92, 88, 10, -1}, {"P-I-ML", 90, 50, 12, -1}, {"P-I-RS", 88, 54, 12, -1}, {"P-I-MA", 84, 80, 6, -1},
			{"P-I-HH", 86, 58, 4, 9}, {"P-I-HH", 86, 58, 6, -1}, {"P-I-CC", 80, 34, 14, -1}, {"P-I-RC", 82, 92, 10, -1},
			{"E12-TA", 88, 84, 8, -1}, {"E12-BC", 84, 44, 10, -1}, {"E12-SH", 80, 72, 4, -1}, {"E12-BR", 84, 60, 8, -1}}};
		constexpr Set g_sampled{{
			{"E12-BD", 112, 64, 0, -1}, {"E12-SD", 100, 64, 8, -1}, {"E12-HT", 92, 88, 8, -1}, {"E12-LT", 92, 40, 8, -1},
			{"E12-TR", 80, 84, 14, -1}, {"E12-CP", 94, 64, 16, -1}, {"E12-RS", 88, 54, 8, -1}, {"E12-CB", 80, 78, 8, -1},
			{"E12-CH", 86, 58, 0, 9}, {"E12-OH", 84, 58, 4, -1}, {"E12-RC", 80, 92, 8, -1}, {"E12-CC", 80, 34, 14, -1},
			{"E12-BR", 84, 60, 6, -1}, {"E12-TA", 86, 84, 8, -1}, {"E12-SH", 80, 72, 4, -1}, {"E12-BC", 84, 44, 8, -1}}};

		struct NamedSet
		{
			const char* name;
			const Set* set;
		};
		constexpr std::array<NamedSet, 4> g_sets{{{"OWN ANALOG", &g_analog}, {"OWN FM", &g_fm}, {"OWN PHYSICAL", &g_physical}, {"OWN SAMPLED", &g_sampled}}};

		// The steps of a track as text: x a trig, X an accented one.
		struct Line
		{
			uint8_t track;
			const char* steps;
		};
		using Groove = std::array<Line, 6>;
		constexpr std::array<Groove, 4> g_grooves{{
			{{{0, "X...x...x...x..."}, {1, "....X.......X..."}, {8, "x.x.x.x.x.x.x.x."}, {9, "..............x."}, {5, "............X..."}, {11, "..x...x...x...x."}}},
			{{{0, "X..x..x...x..x.."}, {1, "....X.......X..x"}, {8, "xxxxxxxxxxxxx.xx"}, {9, ".............x.."}, {7, "x..x..x..x..x..."}, {13, "x.....x...x....."}}},
			{{{0, "X.....x.x......."}, {1, "....X..x.x..X..."}, {8, "x.x.x.x.x.x.x..."}, {9, "..............X."}, {2, "..........x....."}, {4, "...........x.x.."}}},
			{{{0, "X.x.......xx...."}, {1, "....X.......X..."}, {8, "x.xxx.x.x.xxx.x."}, {9, "......x........."}, {6, "...x.......x...."}, {14, "x...x...x...x..."}}}}};

		template<size_t N> void setName(std::array<uint8_t, N>& _to, const char* const _name)
		{
			_to.fill(0);
			for(size_t i = 0; i < N && _name[i]; ++i)
				_to[i] = static_cast<uint8_t>(_name[i]);
		}

		void assign(Kit& _kit, const size_t _t, const uint32_t _model)
		{
			_kit.models[_t] = _model;
			const auto s = startSynthesis(_model), e = startEffects(_model), r = startRouting(_model);
			auto& p = _kit.params[_t];
			std::copy(s.begin(), s.end(), p.begin());
			std::copy(e.begin(), e.end(), p.begin() + 8);
			std::copy(r.begin(), r.end(), p.begin() + 16);
		}
	}

	Kit blankKit(const uint8_t _slot)
	{
		Kit k;
		k.position = _slot;
		k.name[0] = 0x7f;	// no name, as the machine's CLEAR KIT leaves it
		for(size_t t = 0; t < Kit::g_tracks; ++t)
		{
			assign(k, t, 0);
			k.levels[t] = 100;
			k.lfos[t].track = static_cast<uint8_t>(t);
			k.lfos[t].shape2 = 1;
			k.lfos[t].update = 1;
			k.trigGroups[t] = k.muteGroups[t] = Kit::g_noGroup;
		}
		k.masterFx[Kit::GateBox] = {0, 10, 56, 50, 20, 110, 127, 80};
		k.masterFx[Kit::RhythmEcho] = {24, 0, 0, 40, 10, 110, 20, 90};
		k.masterFx[Kit::Eq] = {30, 64, 100, 64, 64, 64, 60, 64};
		k.masterFx[Kit::Dynamix] = {20, 60, 100, 30, 40, 10, 10, 0};
		return k;
	}

	Pattern blankPattern(const uint8_t _slot)
	{
		Pattern p;
		p.position = _slot;
		p.kit = static_cast<uint8_t>(_slot % Kit::g_slots);
		p.accentAmount = 64;
		p.swingPattern = 0xaaaaaaaaaaaaaaaaull;
		p.trackSwing.fill(p.swingPattern);
		return p;
	}

	void starterContent(std::vector<Kit>& _kits, std::vector<Pattern>& _patterns)
	{
		_kits.clear();
		_patterns.clear();
		for(uint8_t i = 0; i < Kit::g_slots; ++i)
			_kits.push_back(blankKit(i));
		for(uint8_t i = 0; i < 128; ++i)
			_patterns.push_back(blankPattern(i));

		for(size_t s = 0; s < g_sets.size(); ++s)
		{
			auto& k = _kits[s];
			setName(k.name, g_sets[s].name);
			k.masterFx[Kit::Eq][7] = 112;	// their start values are careful: the master GAIN brings them near the other kits
			for(size_t t = 0; t < Kit::g_tracks; ++t)
			{
				const auto& v = (*g_sets[s].set)[t];
				assign(k, t, ed::mdMachineModel(v.machine).value_or(0));
				k.levels[t] = v.level;
				k.params[t][18] = v.pan;
				k.params[t][20] = v.reverb;
				if(v.muteGroup >= 0)
					k.muteGroups[t] = static_cast<uint8_t>(v.muteGroup);	// the closed hi-hat stops the open one
			}
			// three toms, three pitches
			k.params[2][0] = 46;
			k.params[4][0] = 82;

			auto& p = _patterns[s];
			for(const auto& line : g_grooves[s])
				for(size_t n = 0; n < 16; ++n)
				{
					if(line.steps[n] == '.')
						continue;
					p.trigs[line.track] |= uint64_t{1} << n;
					if(line.steps[n] == 'X')
						p.trackAccent[line.track] |= uint64_t{1} << n;
				}
			p.accentEditAll = 0;
		}
	}
}
