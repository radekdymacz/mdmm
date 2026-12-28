#pragma once

// Random changes of a pattern, as the desks edit documents: what mdPatternEditsTest (a byte array) and
// mdPatternEditsFirmwareTest (the firmware) turn into edits of the machine's memory.
#include "elektronData/patternEdits.h"

#include "mdLib/mdrambridge.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <random>

namespace mdPatternChanges
{
	using namespace elektronData;
	using Rng = std::mt19937;

	inline int pick(Rng& _rng, const int _n) { return static_cast<int>(_rng() % static_cast<uint32_t>(_n)); }

	inline MdPattern emptyMd()
	{
		MdPattern p;
		p.position = 77;
		p.swingPattern = 0xaaaaaaaaaaaaaaaaull;
		return p;
	}

	inline MmPattern emptyMm()
	{
		MmPattern p;
		p.position = 101;
		for(auto& t : p.notes)
			t.fill(MmPattern::g_noNote);
		p.chordNotes.fill(0);
		return p;
	}

	// One thing a person does to a pattern, as the desks edit documents.
	inline MdPattern change(Rng& _rng, const MdPattern& _p)
	{
		auto p = _p;
		const auto t = static_cast<size_t>(pick(_rng, 16)), s = static_cast<size_t>(pick(_rng, static_cast<int>(visibleSteps(_p))));
		const auto bit = uint64_t{1} << s;
		switch(pick(_rng, 12))
		{
		case 0: case 1:
			return withTrig(p, t, s, !hasTrig(p, t, s));
		case 2:	// the step goes with its locks
			p = withTrig(p, t, s, false);
			for(size_t i = 0; i < 24; ++i)
				p = withoutLock(p, t, i, s);
			return p;
		case 3: case 4: case 5:
			if(const auto locked = withLock(withTrig(p, t, s, true), t, static_cast<size_t>(pick(_rng, 24)), s, static_cast<uint8_t>(pick(_rng, 128))))
				return *locked;
			return p;
		case 6: return withoutLock(p, t, static_cast<size_t>(pick(_rng, 24)), s);
		case 7: return withoutLockRow(p, t, static_cast<size_t>(pick(_rng, 24)));
		case 8: (pick(_rng, 2) ? p.accentPattern : p.slidePattern) ^= bit; return p;
		case 9: (pick(_rng, 2) ? p.trackSwing : p.trackAccent)[t] ^= bit; p.trackSlide[t] ^= bit; return p;
		case 10: (pick(_rng, 2) ? p.swingEditAll : p.accentEditAll) ^= 1; return p;
		default:
			p.accentAmount = static_cast<uint8_t>(pick(_rng, 128));
			p.swingAmount = md::RamBridge::mdSwingRaw(50 + pick(_rng, 31));
			return p;
		}
	}

	inline void setMmRow(MmPattern& _p, const MmLockParam& _l, const std::optional<size_t>& _step, const uint8_t _value)
	{
		auto params = mmLockParams(_p);
		auto row = mmLockRow(_p, _l);
		auto& mask = _p.lockMasks[_l.track][_l.page];
		if(row < 0)
		{
			if(!_step || _value == MmPattern::g_noLock || params.size() >= MmPattern::g_lockRows)
				return;
			row = static_cast<int>(std::count_if(params.begin(), params.end(), [&](const MmLockParam& _o) { return _o < _l; }));
			std::move_backward(_p.lockRows.begin() + row, _p.lockRows.end() - 1, _p.lockRows.end());
			_p.lockRows[static_cast<size_t>(row)].fill(MmPattern::g_noLock);
			mask = static_cast<uint8_t>(mask | 1u << _l.param);
			++_p.lockRowCount;
		}
		auto& cells = _p.lockRows[static_cast<size_t>(row)];
		if(_step)
			cells[*_step] = _value;
		if(_step && std::any_of(cells.begin(), cells.end(), [](const uint8_t _v) { return _v != MmPattern::g_noLock; }))
			return;
		std::move(_p.lockRows.begin() + row + 1, _p.lockRows.end(), _p.lockRows.begin() + row);
		_p.lockRows.back().fill(0);
		mask = static_cast<uint8_t>(mask & ~(1u << _l.param));
		--_p.lockRowCount;
	}

	inline MmPattern change(Rng& _rng, const MmPattern& _p)
	{
		auto p = _p;
		const auto t = static_cast<size_t>(pick(_rng, 6)), s = static_cast<size_t>(pick(_rng, _p.length));
		const auto bit = uint64_t{1} << s;
		const MmLockParam lock{static_cast<uint8_t>(t), static_cast<uint8_t>(pick(_rng, 8)), static_cast<uint8_t>(pick(_rng, 8))};
		const auto clear = [&]
		{
			for(auto* m : {&p.amp, &p.filter, &p.lfo, &p.pitch})
				(*m)[t] &= ~bit;
			p.notes[t][s] = MmPattern::g_noNote;
		};
		switch(pick(_rng, 10))
		{
		case 0: case 1:	// a note, on any of the four trigs
			p.notes[t][s] = static_cast<uint8_t>(pick(_rng, 128));
			p.pitch[t] |= bit;
			for(auto* m : {&p.amp, &p.filter, &p.lfo})
				(*m)[t] = pick(_rng, 4) ? (*m)[t] | bit : (*m)[t] & ~bit;
			return p;
		case 2:	// the step's note goes, its locks stay (a trigless lock)
			clear();
			return p;
		case 3:
			clear();
			for(const auto& l : mmLockParams(p))
				if(l.track == t)
					setMmRow(p, l, s, MmPattern::g_noLock);
			return p;
		case 4: case 5: setMmRow(p, lock, s, static_cast<uint8_t>(pick(_rng, 128))); return p;
		case 6: setMmRow(p, lock, s, MmPattern::g_noLock); return p;
		case 7: setMmRow(p, lock, std::nullopt, 0); return p;
		case 8: (pick(_rng, 2) ? p.noteOff : p.slide)[t] ^= bit; return p;
		default: p.swing[t] ^= bit; p.swingAmount = static_cast<uint8_t>(pick(_rng, 31)); return p;
		}
	}
}
