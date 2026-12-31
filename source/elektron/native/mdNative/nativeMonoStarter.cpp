#include "nativeMonomachine.h"

#include "elektronData/mmLayers.h"
#include "elektronData/mmMachines.h"

#include "fnaEngine.h"

#include <algorithm>

namespace mdNative
{
	namespace ed = elektronData;

	namespace
	{
		using Kit = ed::MmKit;
		using Pattern = ed::MmPattern;
		using Page = std::array<uint8_t, 8>;

		// The pages every machine starts at: AMP FLT EFX, then an LFO that does nothing yet (PAGE PTCH, DEST 2OCT, 64).
		constexpr Page g_amp{0, 0, 64, 64, 64, 64, 64, 0}, g_filter{0, 127, 0, 0, 0, 32, 64, 64}, g_effects{64, 64, 0, 64, 64, 28, 0, 127};
		constexpr Page g_lfo{0, ed::mmEnumValue(4, 8), 0, 0, 0, 64, 0, 0};

		template<size_t N> void setName(std::array<uint8_t, N>& _to, const char* const _name)
		{
			_to.fill(0);
			for(size_t i = 0; i < N && _name[i]; ++i)
				_to[i] = static_cast<uint8_t>(_name[i]);
		}

		struct Value
		{
			uint8_t page, index, value;
		};
		struct Voice
		{
			uint8_t machine, level;
			int8_t input;			// an FX machine's (mmKitInput), -1 none
			std::array<Value, 10> values;	// page 0 index 0 value 0: none
		};
		// pages: 0 SYN, 1 AMP, 2 FLT, 3 EFX, 4-6 LFO
		using Set = std::array<Voice, 6>;
		constexpr Value g_none{0, 0, 0};

		constexpr uint8_t lfoPage(const int _i) { return static_cast<uint8_t>(ed::mmEnumValue(_i, 9)); }
		constexpr uint8_t lfoDest(const int _i) { return static_cast<uint8_t>(ed::mmEnumValue(_i, 8)); }

		// bass, chords (three tracks), lead, an effect on the chords' neighbour
		constexpr Set g_saws{{
			{4, 104, -1, {{{0, 0, 40}, {0, 5, 90}, {1, 2, 70}, {1, 3, 30}, {2, 1, 44}, {2, 3, 40}, {2, 5, 58}, {2, 7, 96}, g_none, g_none}}},
			{4, 100, -1, {{{0, 0, 110}, {0, 1, 60}, {1, 0, 30}, {1, 2, 90}, {1, 3, 70}, {1, 6, 40}, {2, 1, 60}, {2, 3, 24}, {3, 4, 80}, g_none}}},
			{4, 100, -1, {{{0, 0, 110}, {0, 1, 60}, {1, 0, 30}, {1, 2, 90}, {1, 3, 70}, {1, 6, 88}, {2, 1, 60}, {2, 3, 24}, {3, 4, 80}, g_none}}},
			{14, 112, -1, {{{1, 0, 40}, {1, 2, 96}, {1, 3, 74}, {2, 1, 70}, {2, 3, 16}, {3, 4, 76}, g_none, g_none, g_none, g_none}}},
			{5, 100, -1, {{{0, 4, 40}, {0, 5, 30}, {1, 2, 76}, {1, 3, 44}, {1, 7, 40}, {2, 1, 80}, {2, 3, 30}, {3, 4, 90}, {3, 5, 48}, {4, 7, 6}}}},
			{2, 100, -1, {{{1, 2, 44}, {1, 3, 16}, {2, 0, 70}, {2, 1, 127}, g_none, g_none, g_none, g_none, g_none, g_none}}}}};
		constexpr Set g_fm{{
			{8, 104, -1, {{{0, 0, 32}, {0, 2, 70}, {0, 5, 0}, {1, 2, 66}, {1, 3, 30}, g_none, g_none, g_none, g_none, g_none}}},
			{9, 80, -1, {{{0, 0, 64}, {0, 1, 60}, {0, 3, 50}, {0, 5, 40}, {1, 2, 84}, {1, 3, 70}, {1, 6, 44}, {3, 4, 84}, g_none, g_none}}},
			{9, 80, -1, {{{0, 0, 64}, {0, 1, 60}, {0, 3, 50}, {0, 5, 40}, {1, 2, 84}, {1, 3, 70}, {1, 6, 84}, {3, 4, 84}, g_none, g_none}}},
			{10, 84, -1, {{{0, 0, 96}, {0, 2, 70}, {0, 3, 60}, {1, 2, 60}, {1, 3, 60}, {3, 4, 92}, {3, 5, 52}, g_none, g_none, g_none}}},
			{11, 84, -1, {{{1, 0, 20}, {1, 2, 90}, {1, 3, 50}, {1, 7, 50}, {3, 4, 80}, g_none, g_none, g_none, g_none, g_none}}},
			{13, 90, 0, {{{0, 0, 80}, {0, 3, 80}, g_none, g_none, g_none, g_none, g_none, g_none, g_none, g_none}}}}};
		constexpr Set g_chip{{
			{3, 104, -1, {{{0, 0, 64}, {1, 2, 60}, {1, 3, 20}, {2, 1, 70}, {2, 3, 50}, {2, 5, 50}, {2, 7, 90}, g_none, g_none, g_none}}},
			{3, 82, -1, {{{0, 0, 30}, {0, 1, 40}, {1, 2, 50}, {1, 3, 20}, {1, 6, 40}, {3, 4, 86}, {3, 5, 48}, g_none, g_none, g_none}}},
			{5, 82, -1, {{{0, 4, 90}, {1, 2, 50}, {1, 3, 20}, {1, 6, 88}, {3, 4, 86}, {3, 5, 48}, g_none, g_none, g_none, g_none}}},
			{1, 96, -1, {{{1, 2, 44}, {1, 3, 20}, {4, 0, lfoPage(0)}, {4, 1, lfoDest(7)}, {1, 4, 80}, g_none, g_none, g_none, g_none, g_none}}},
			{6, 86, -1, {{{0, 1, 40}, {1, 2, 80}, {1, 3, 50}, {2, 1, 80}, {3, 4, 88}, g_none, g_none, g_none, g_none, g_none}}},
			{2, 104, -1, {{{1, 2, 40}, {1, 3, 14}, {2, 0, 76}, {2, 1, 127}, g_none, g_none, g_none, g_none, g_none, g_none}}}}};

		// A track's steps: a letter is a note (a = C of the track's octave, then the white keys up to n), '.' nothing, '-' a
		// NOTE OFF.
		struct Line
		{
			uint8_t octave;
			const char* steps;
		};
		using Groove = std::array<Line, 6>;
		constexpr std::array<Groove, 3> g_grooves{{
			{{{2, "a..aa..ah..a..g.a..aa..ah..a.eg.f..ff..fm..f..e.g..gg..gn..g..b."},
				{4, "a..............-a..............-f..............-g..............-"},
				{4, "c..............-c..............-a..............-b..............-"},
				{4, "e..............-e..............-c..............-d..............-"},
				{5, "....e..g....h...g...e...c..d..-.....f..a....h...a...g...d..b..-."},
				{5, "..a...a...a...a...a...a...a...aa..a...a...a...a...a...a...a..aa."}}},
			{{{2, "f.....f..f..c...f.....f..f..c.e.a.....a..a..e...g.....g..g..d.e."},
				{4, "f..f..f...f..f..f..f..f...f..f..a..a..a...a..a..g..g..g...g..g.."},
				{4, "a..a..a...a..a..a..a..a...a..a..c..c..c...c..c..b..b..b...b..b.."},
				{5, "c.e...h...e.....c.e...j...e.....c.e...h...e.....d.f...i...g....."},
				{4, "h...........-...j...........-...h.......g.......i...........-..."},
				{4, "a..............................................................."}}},
			{{{2, "a.a.h.a.a.h.a.h.a.a.h.a.a.h.a.h.f.f.m.f.f.m.f.m.g.g.n.g.g.n.g.n."},
				{4, "acehacehacehacehacehacehacehacehfachfachfachfachgbdgbdgbdgbdgbdg"},
				{5, "h...g...e...g...h...g...e...c...h...f...e...f...i...g...d...g..."},
				{2, "a...a...a...a...a...a...a...a...a...a...a...a...a...a...a...a.a."},
				{5, "e.......g.......h.......g.......f.......h.......i.......g......."},
				{5, "....a.......a.......a.......a.......a.......a.......a.......a.aa"}}}}};

		uint8_t noteOf(const uint8_t _octave, const char _c)
		{
			constexpr std::array<uint8_t, 7> white{0, 2, 4, 5, 7, 9, 11};
			const auto n = static_cast<size_t>(_c - 'a');
			return static_cast<uint8_t>(12 * (_octave + 1 + n / 7) + white[n % 7]);
		}
	}

	std::array<std::array<uint8_t, 8>, 7> monomachineStart(const uint8_t _machine)
	{
		std::array<Page, 7> pages{{{}, g_amp, g_filter, g_effects, g_lfo, g_lfo, g_lfo}};
		const auto* const m = ed::mmMachine(_machine);
		if(!m)
			return pages;
		const auto type = static_cast<fna::MachineType>(monomachineType(_machine));
		const auto knobs = fna::MmMachineCandidate::defaultKnobs(fna::mmKindOf(type));
		for(size_t i = 0; i < 8; ++i)
			if(*m->synth[i])
				pages[0][i] = static_cast<uint8_t>(knobs[i]);
		return pages;
	}

	Kit blankMonoKit(const uint8_t _slot)
	{
		Kit k;
		k.position = _slot;
		const auto pages = monomachineStart(1);
		for(size_t t = 0; t < Kit::g_tracks; ++t)
		{
			k.machines[t] = 1;	// GND-SIN
			k.levels[t] = 100;
			auto& track = k.tracks[t];
			track.pages = pages;
			track.midi = {6, 100, 64, 0, 0, 0, 0, 0};
			track.multiEnv = {0, 0, 127, 127, 0, 0};	// leaves the level alone
			ed::mmSetKitOutputs(k, t, 1);
			// the joystick bends two semitones: JOY R/L, PTCH 2/12, mirrored to the left
			k.assignPage[t].fill(0);
			k.assignDest[t][0] = 1;
			k.assignAdd[t][0] = 63;
		}
		k.trigPos.fill(Kit::g_noTrigPos);
		ed::mmAddLayers(k);
		return k;
	}

	Pattern blankMonoPattern(const uint8_t _slot)
	{
		Pattern p;
		p.position = _slot;
		p.kit = _slot & 0x7f;
		for(auto& t : p.notes)
			t.fill(Pattern::g_noNote);
		for(auto& r : p.lockRows)
			r.fill(Pattern::g_noLock);
		p.midiNotes.fill(0xffff);
		p.chordNotes.fill(0xffff);
		p.swing.fill(0xaaaaaaaaaaaaaaaaull);
		p.midiSwing = p.swing;
		for(auto* a : {&p.arp, &p.midiArp})
		{
			a->speed.fill(5);
			a->length.fill(8);
			for(auto& s : a->steps)
				s.fill(0x40);
		}
		p.arp.trigs.fill(7);
		ed::mmAddLayers(p);
		return p;
	}

	void monomachineStarter(std::vector<Kit>& _kits, std::vector<Pattern>& _patterns)
	{
		_kits.clear();
		_patterns.clear();
		for(uint8_t i = 0; i < 128; ++i)
		{
			_kits.push_back(blankMonoKit(i));
			_patterns.push_back(blankMonoPattern(i));
		}
		constexpr std::array<const char*, 3> names{"OWN SAWS", "OWN FM", "OWN CHIP"};
		const std::array<const Set*, 3> sets{&g_saws, &g_fm, &g_chip};
		for(size_t s = 0; s < sets.size(); ++s)
		{
			auto& k = _kits[s];
			auto& p = _patterns[s];
			setName(k.name, names[s]);
			k.lpfMask = k.hpfMask = 0;	// their filters are set for no KEY tracking
			p.length = 64;
			for(size_t t = 0; t < Kit::g_tracks; ++t)
			{
				const auto& v = (*sets[s])[t];
				k.machines[t] = v.machine;
				k.levels[t] = v.level;
				k.tracks[t].pages = monomachineStart(v.machine);
				for(const auto& value : v.values)
					if(value.page || value.index || value.value)
						k.tracks[t].pages[value.page][value.index] = value.value;
				if(v.input >= 0)
					ed::mmSetKitInput(k, t, static_cast<uint8_t>(v.input));
				const auto& line = g_grooves[s][t];
				for(size_t n = 0; n < Pattern::g_steps; ++n)
				{
					const auto c = line.steps[n];
					const auto bit = ed::mmStepBit(n);
					if(c == '-')
						p.noteOff[t] |= bit;
					else if(c != '.')
					{
						p.amp[t] |= bit;
						p.filter[t] |= bit;
						p.lfo[t] |= bit;
						p.pitch[t] |= bit;
						p.notes[t][n] = noteOf(line.octave, c);
					}
				}
			}
			ed::mmSyncLayers(k);
			ed::mmSyncLayers(p);
		}
	}
}
