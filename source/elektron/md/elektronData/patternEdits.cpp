#include "patternEdits.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <map>
#include <tuple>
#include <utility>

namespace elektronData
{
	namespace
	{
		using Edit = PatternEdit;
		using Kind = Edit::Kind;
		using Row = std::array<uint8_t, 64>;
		using Rows = std::map<std::pair<uint8_t, uint8_t>, Row>;	// by track, parameter
		constexpr uint8_t g_unlocked = 0xff;

		uint64_t bitOf(const size_t _step) { return uint64_t{1} << _step; }

		Edit edit(const Kind _kind, const size_t _track, const size_t _step, const size_t _param, const uint8_t _value, const bool _on = true)
		{
			return {_kind, static_cast<uint8_t>(_track), static_cast<uint8_t>(_step), static_cast<uint8_t>(_param), _value, _on};
		}

		// The steps where two masks differ, as edits of one kind.
		void addMask(std::vector<Edit>& _out, const Kind _kind, const size_t _track, const uint8_t _param, const uint64_t _before, const uint64_t _after)
		{
			for(size_t s = 0; s < 64; ++s)
				if((_before ^ _after) & bitOf(s))
					_out.push_back(edit(_kind, _track, s, _param, 0, (_after & bitOf(s)) != 0));
		}

		bool lockedWithin(const Row& _row, const size_t _length)
		{
			return std::any_of(_row.begin(), _row.begin() + static_cast<std::ptrdiff_t>(_length), [](const uint8_t _v) { return _v != g_unlocked; });
		}

		Rows rowsOf(const MdPattern& _p)
		{
			Rows rows;
			size_t n = 0;
			for(size_t t = 0; t < MdPattern::g_tracks; ++t)
				for(size_t p = 0; p < 32; ++p)
					if(((_p.lockMasks[t] >> p) & 1) && n < _p.lockRows.size())
						rows[{static_cast<uint8_t>(t), static_cast<uint8_t>(p)}] = _p.lockRows[n++];
			return rows;
		}

		Rows rowsOf(const MmPattern& _p)
		{
			Rows rows;
			size_t n = 0;
			for(const auto& l : mmLockParams(_p))
				if(n < _p.lockRows.size())
					rows[{l.track, static_cast<uint8_t>(l.page * 8 + l.param)}] = _p.lockRows[n++];
			return rows;
		}

		// The machine's lock rows on the way from one pattern to the other. It gives a row up once no step within the
		// pattern's length is locked, with whatever the row holds past it.
		class Locks
		{
		public:
			Locks(const Rows& _before, const Rows& _after, const size_t _length) : m_now(_before), m_after(_after), m_length(_length)
			{
			}

			// The locks a step keeps are cleared with its trig and set again after it.
			void clearStep(const size_t _track, const size_t _step)
			{
				for(auto it = m_now.begin(); it != m_now.end();)
				{
					const auto next = std::next(it);
					if(it->first.first == _track && it->second[_step] != g_unlocked)
						unlock(it, _step);
					it = next;
				}
			}

			bool diff()
			{
				for(auto it = m_now.begin(); it != m_now.end();)
				{
					const auto next = std::next(it);
					const auto after = m_after.find(it->first);
					// a row that goes away: past the length its cells go with it
					const size_t end = after == m_after.end() ? m_length : 64;
					const auto key = it->first;
					for(size_t s = 0; s < end; ++s)
					{
						const auto wanted = after == m_after.end() ? g_unlocked : after->second[s];
						if(it->second[s] == g_unlocked || wanted != g_unlocked)
							continue;
						unlock(it, s);
						if(!m_now.count(key))
							break;
					}
					it = next;
				}
				for(const auto& [key, row] : m_after)
				{
					auto now = m_now.find(key);
					for(size_t s = 0; s < row.size(); ++s)
					{
						if(row[s] == g_unlocked || (now != m_now.end() && now->second[s] == row[s]))
							continue;
						if(row[s] > 127)
							return false;
						if(now == m_now.end())
						{
							now = m_now.emplace(key, Row{}).first;
							now->second.fill(g_unlocked);
						}
						now->second[s] = row[s];
						locks.push_back(edit(Kind::Lock, key.first, s, key.second, row[s]));
					}
				}
				return m_now == m_after;
			}

			std::vector<Edit> unlocks;
			std::vector<Edit> locks;

		private:
			void unlock(const Rows::iterator _it, const size_t _step)
			{
				_it->second[_step] = g_unlocked;
				unlocks.push_back(edit(Kind::Unlock, _it->first.first, _step, _it->first.second, 0));
				if(!lockedWithin(_it->second, m_length))
					m_now.erase(_it);
			}

			Rows m_now;
			const Rows& m_after;
			const size_t m_length;
		};

		std::optional<std::vector<Edit>> inOrder(Locks& _locks, const std::vector<Edit>& _off, const std::vector<Edit>& _on)
		{
			if(!_locks.diff())
				return std::nullopt;
			auto all = _locks.unlocks;
			all.insert(all.end(), _off.begin(), _off.end());
			all.insert(all.end(), _locks.locks.begin(), _locks.locks.end());
			all.insert(all.end(), _on.begin(), _on.end());
			if(all.size() > g_maxPatternEdits)
				return std::nullopt;
			return all;
		}

		size_t lengthOf(const uint8_t _length)
		{
			return _length < 1 || _length > 64 ? 64 : _length;
		}

		// The machine keeps swing as a fraction of 0x8000 (50% = 0); a value no percentage gives has no edit.
		std::optional<uint8_t> mdSwingPercent(const uint32_t _raw)
		{
			for(uint32_t percent = 50; percent <= 80; ++percent)
				if(((percent - 50) * 32768 + 50) / 100 == _raw)
					return static_cast<uint8_t>(percent);
			return std::nullopt;
		}
	}

	std::optional<std::vector<Edit>> patternEdits(const MdPattern& _before, const MdPattern& _after)
	{
		auto rest = _after;
		rest.trigs = _before.trigs;
		rest.lockMasks = _before.lockMasks;
		rest.lockRows = _before.lockRows;
		rest.accentPattern = _before.accentPattern;
		rest.slidePattern = _before.slidePattern;
		rest.swingPattern = _before.swingPattern;
		rest.accentEditAll = _before.accentEditAll;
		rest.slideEditAll = _before.slideEditAll;
		rest.swingEditAll = _before.swingEditAll;
		rest.trackAccent = _before.trackAccent;
		rest.trackSlide = _before.trackSlide;
		rest.trackSwing = _before.trackSwing;
		rest.accentAmount = _before.accentAmount;
		rest.swingAmount = _before.swingAmount;
		if(rest != _before || !_after.extended)
			return std::nullopt;

		std::vector<Edit> off, on;
		const auto rowsBefore = rowsOf(_before), rowsAfter = rowsOf(_after);
		Locks locks(rowsBefore, rowsAfter, lengthOf(_after.length));
		for(size_t t = 0; t < MdPattern::g_tracks; ++t)
		{
			for(size_t s = 0; s < 64; ++s)
			{
				if(!((_before.trigs[t] ^ _after.trigs[t]) & bitOf(s)))
					continue;
				const bool set = (_after.trigs[t] & bitOf(s)) != 0;
				(set ? on : off).push_back(edit(Kind::Trig, t, s, 0, 0, set));
				if(!set)
					locks.clearStep(t, s);
			}
			addMask(on, Kind::Accent, t, 0, _before.trackAccent[t], _after.trackAccent[t]);
			addMask(on, Kind::Slide, t, 0, _before.trackSlide[t], _after.trackSlide[t]);
			addMask(on, Kind::Swing, t, 0, _before.trackSwing[t], _after.trackSwing[t]);
		}
		addMask(on, Kind::Accent, Edit::g_allTracks, 0, _before.accentPattern, _after.accentPattern);
		addMask(on, Kind::Slide, Edit::g_allTracks, 0, _before.slidePattern, _after.slidePattern);
		addMask(on, Kind::Swing, Edit::g_allTracks, 0, _before.swingPattern, _after.swingPattern);
		for(const auto& [kind, from, to] : {std::tuple{Kind::AccentAll, _before.accentEditAll, _after.accentEditAll},
			std::tuple{Kind::SlideAll, _before.slideEditAll, _after.slideEditAll}, std::tuple{Kind::SwingAll, _before.swingEditAll, _after.swingEditAll}})
		{
			if(from == to)
				continue;
			if(to > 1)
				return std::nullopt;
			on.push_back(edit(kind, 0, 0, 0, 0, to != 0));
		}
		if(_before.accentAmount != _after.accentAmount)
			on.push_back(edit(Kind::AccentAmount, 0, 0, 0, _after.accentAmount));
		if(_before.swingAmount != _after.swingAmount)
		{
			const auto percent = mdSwingPercent(_after.swingAmount);
			if(!percent)
				return std::nullopt;
			on.push_back(edit(Kind::SwingAmount, 0, 0, 0, *percent));
		}
		return inOrder(locks, off, on);
	}

	std::optional<std::vector<Edit>> patternEdits(const MmPattern& _before, const MmPattern& _after)
	{
		using Masks = MmPattern::Masks;
		struct Block { Edit::MmTrigBlock id; Masks MmPattern::* masks; bool withNote; };
		static constexpr Block g_blocks[] = {{Edit::Amp, &MmPattern::amp, true}, {Edit::Filter, &MmPattern::filter, true},
			{Edit::Lfo, &MmPattern::lfo, true}, {Edit::NoteOff, &MmPattern::noteOff, false}, {Edit::Pitch, &MmPattern::pitch, true},
			{Edit::Slides, &MmPattern::slide, false}, {Edit::Swings, &MmPattern::swing, false}};

		auto rest = _after;
		for(const auto& b : g_blocks)
			rest.*b.masks = _before.*b.masks;
		rest.notes = _before.notes;
		rest.lockMasks = _before.lockMasks;
		rest.lockRows = _before.lockRows;
		rest.lockRowCount = _before.lockRowCount;
		rest.swingAmount = _before.swingAmount;
		if(rest != _before)
			return std::nullopt;

		std::vector<Edit> off, on;
		const auto rowsBefore = rowsOf(_before), rowsAfter = rowsOf(_after);
		Locks locks(rowsBefore, rowsAfter, lengthOf(_after.length));
		auto now = _before;
		for(size_t t = 0; t < MmPattern::g_tracks; ++t)
		{
			for(size_t s = 0; s < MmPattern::g_steps; ++s)
			{
				const auto from = _before.notes[t][s], to = _after.notes[t][s];
				if(from == to)
					continue;
				if(to != MmPattern::g_noNote && to > 127)
					return std::nullopt;
				if(from != MmPattern::g_noNote && to != MmPattern::g_noNote)
				{
					on.push_back(edit(Kind::MmNote, t, s, 0, to));
					continue;
				}
				// a note comes and goes with its step's four trigs (and, going, its locks); what the step keeps follows
				const bool set = to != MmPattern::g_noNote;
				(set ? on : off).push_back(edit(Kind::Trig, t, s, 0, set ? to : 0, set));
				if(!set)
					locks.clearStep(t, s);
				for(const auto& b : g_blocks)
					if(b.withNote)
						(now.*b.masks)[t] = set ? (now.*b.masks)[t] | bitOf(s) : (now.*b.masks)[t] & ~bitOf(s);
			}
			for(const auto& b : g_blocks)
				addMask(on, Kind::MmTrig, t, b.id, (now.*b.masks)[t], (_after.*b.masks)[t]);
		}
		if(_before.swingAmount != _after.swingAmount)
		{
			if(_after.swingAmount > 30)
				return std::nullopt;
			on.push_back(edit(Kind::SwingAmount, 0, 0, 0, static_cast<uint8_t>(_after.swingAmount + 50)));
		}
		return inOrder(locks, off, on);
	}

	bool samePattern(const MdPattern& _a, const MdPattern& _b)
	{
		auto b = _b;
		const auto used = usedLockRows(_a);
		if(used != usedLockRows(_b))
			return false;
		std::copy(_a.lockRows.begin() + static_cast<std::ptrdiff_t>(used), _a.lockRows.end(), b.lockRows.begin() + static_cast<std::ptrdiff_t>(used));
		return _a == b;
	}

	bool samePattern(const MmPattern& _a, const MmPattern& _b)
	{
		auto b = _b;
		const auto used = std::min(mmLockParams(_a).size(), _a.lockRows.size());
		if(used != std::min(mmLockParams(_b).size(), _b.lockRows.size()))
			return false;
		std::copy(_a.lockRows.begin() + static_cast<std::ptrdiff_t>(used), _a.lockRows.end(), b.lockRows.begin() + static_cast<std::ptrdiff_t>(used));
		return _a == b;
	}

	namespace
	{
		uint64_t anyMask(const MmPattern& _a, const MmPattern& _b, const size_t _t)
		{
			using Masks = MmPattern::Masks;
			uint64_t steps = 0;
			for(const Masks MmPattern::* const m : {&MmPattern::amp, &MmPattern::filter, &MmPattern::lfo, &MmPattern::noteOff, &MmPattern::pitch,
				&MmPattern::chord, &MmPattern::slide, &MmPattern::swing})
				steps |= (_a.*m)[_t] ^ (_b.*m)[_t];
			return steps;
		}

		uint64_t cells(const std::array<uint8_t, 64>* const _a, const std::array<uint8_t, 64>* const _b)
		{
			uint64_t steps = 0;
			for(size_t s = 0; (_a || _b) && s < 64; ++s)
				if((_a ? (*_a)[s] : g_unlocked) != (_b ? (*_b)[s] : g_unlocked))
					steps |= bitOf(s);
			return steps;
		}

		// A walk over the lock rows of a pattern, in their order: each parameter's row, or none.
		template<typename Pattern, typename Has, typename Each>
		void eachRow(const Pattern& _p, const size_t _params, const Has& _has, const Each& _each)
		{
			size_t n = 0;
			for(size_t i = 0; i < _params; ++i)
			{
				const bool has = _has(_p, i) && n < _p.lockRows.size();
				_each(i, has ? &_p.lockRows[n] : nullptr);
				n += has;
			}
		}

		bool mdLocked(const MdPattern& _p, const size_t _i) { return (_p.lockMasks[_i / 32] >> (_i % 32)) & 1; }
		bool mmLocked(const MmPattern& _p, const size_t _i) { return (_p.lockMasks[_i / 64][_i / 8 % 8] >> (_i % 8)) & 1; }

		template<typename Pattern, size_t Params, typename Has>
		uint64_t lockSteps(const Pattern& _a, const Pattern& _b, const Has& _has)
		{
			std::array<const std::array<uint8_t, 64>*, Params> rows{};
			eachRow(_a, Params, _has, [&](const size_t _i, const auto* _r) { rows[_i] = _r; });
			uint64_t steps = 0;
			eachRow(_b, Params, _has, [&](const size_t _i, const auto* _r) { steps |= cells(rows[_i], _r); });
			return steps;
		}

		int mmRowOf(const MmPattern& _p, const size_t _i)
		{
			int row = -1;
			if(mmLocked(_p, _i))
				for(size_t i = 0; i <= _i; ++i)
					row += mmLocked(_p, i);
			return row < static_cast<int>(MmPattern::g_lockRows) ? row : -1;
		}

		void mmPutLock(MmPattern& _p, const size_t _i, const size_t _step, const uint8_t _value)
		{
			// the rows are those of the masks; the count beside them comes from a dump and may say anything
			int rows = 0;
			for(const auto& track : _p.lockMasks)
				for(const auto mask : track)
					for(uint32_t m = mask; m; m &= m - 1)
						++rows;
			_p.lockRowCount = static_cast<uint8_t>(std::min(rows, static_cast<int>(MmPattern::g_lockRows)));

			int row = mmRowOf(_p, _i);
			if(row < 0)
			{
				if(_value == g_unlocked || _p.lockRowCount >= MmPattern::g_lockRows)
					return;
				_p.lockMasks[_i / 64][_i / 8 % 8] |= static_cast<uint8_t>(1u << (_i % 8));
				row = mmRowOf(_p, _i);
				std::move_backward(_p.lockRows.begin() + row, _p.lockRows.begin() + _p.lockRowCount, _p.lockRows.begin() + _p.lockRowCount + 1);
				_p.lockRows[static_cast<size_t>(row)].fill(MmPattern::g_noLock);
				++_p.lockRowCount;
			}
			auto& cells = _p.lockRows[static_cast<size_t>(row)];
			cells[_step] = _value;
			if(_value != g_unlocked || lockedWithin(cells, cells.size()))
				return;
			// the last lock of its row: the rows after it move up
			std::move(_p.lockRows.begin() + row + 1, _p.lockRows.begin() + _p.lockRowCount, _p.lockRows.begin() + row);
			--_p.lockRowCount;
			_p.lockRows[_p.lockRowCount].fill(MmPattern::g_noLock);
			_p.lockMasks[_i / 64][_i / 8 % 8] &= static_cast<uint8_t>(~(1u << (_i % 8)));
		}

		// The chord notes of the tracks and steps taken, in the order of the machine: by step, then track.
		void takeChords(MmPattern& _p, const MmPattern& _from, const uint64_t _steps, const size_t _track)
		{
			const auto taken = [&](const uint16_t _w)
			{
				const auto e = mmNoteEntry(_w);
				return (_track == g_everyTrack || e.track == _track) && (_steps & bitOf(e.step));
			};
			const auto order = [](const uint16_t _w) { const auto e = mmNoteEntry(_w); return e.step * 8 + e.track; };
			std::array<uint16_t, MmPattern::g_chordNoteCapacity> notes;
			notes.fill(0xffff);
			size_t n = 0;
			for(size_t i = 0; i < std::min<size_t>(_p.chordNoteCount, notes.size()); ++i)
				if(!taken(_p.chordNotes[i]))
					notes[n++] = _p.chordNotes[i];
			for(size_t i = 0; i < std::min<size_t>(_from.chordNoteCount, notes.size()) && n < notes.size(); ++i)
			{
				const auto w = _from.chordNotes[i];
				if(!taken(w))
					continue;
				const auto end = notes.begin() + static_cast<std::ptrdiff_t>(n);
				const auto at = std::find_if(notes.begin(), end, [&](const uint16_t _w) { return order(_w) > order(w); });
				std::move_backward(at, end, end + 1);
				*at = w;
				++n;
			}
			_p.chordNotes = notes;
			_p.chordNoteCount = static_cast<uint8_t>(n);
		}
	}

	uint64_t changedSteps(const MdPattern& _a, const MdPattern& _b)
	{
		uint64_t steps = (_a.accentPattern ^ _b.accentPattern) | (_a.slidePattern ^ _b.slidePattern) | (_a.swingPattern ^ _b.swingPattern);
		for(size_t t = 0; t < MdPattern::g_tracks; ++t)
			steps |= (_a.trigs[t] ^ _b.trigs[t]) | (_a.trackAccent[t] ^ _b.trackAccent[t]) | (_a.trackSlide[t] ^ _b.trackSlide[t])
				| (_a.trackSwing[t] ^ _b.trackSwing[t]);
		return steps | lockSteps<MdPattern, MdPattern::g_tracks * 32>(_a, _b, mdLocked);
	}

	uint64_t changedSteps(const MmPattern& _a, const MmPattern& _b)
	{
		uint64_t steps = lockSteps<MmPattern, MmPattern::g_tracks * 64>(_a, _b, mmLocked);
		for(size_t t = 0; t < MmPattern::g_tracks; ++t)
			steps |= anyMask(_a, _b, t) | cells(&_a.notes[t], &_b.notes[t]);
		const auto chords = [&steps](const MmPattern& _p, const MmPattern& _o)
		{
			const auto end = _o.chordNotes.begin() + std::min<size_t>(_o.chordNoteCount, _o.chordNotes.size());
			for(size_t i = 0; i < std::min<size_t>(_p.chordNoteCount, _p.chordNotes.size()); ++i)
				if(std::find(_o.chordNotes.begin(), end, _p.chordNotes[i]) == end)
					steps |= bitOf(mmNoteEntry(_p.chordNotes[i]).step);
		};
		chords(_a, _b);
		chords(_b, _a);
		for(size_t l = 0; l < std::min(_a.more.size(), _b.more.size()); ++l)
			steps |= changedSteps(_a.more[l], _b.more[l]);
		return steps;
	}

	NoteOffs newNoteOffs(const MmPattern& _a, const MmPattern& _b)
	{
		auto without = _b;
		uint64_t off = 0, late = 0;
		const auto look = [&](MmPattern& _p, const MmPattern& _was)
		{
			for(size_t t = 0; t < MmPattern::g_tracks; ++t)
			{
				for(MmPattern::Masks MmPattern::* const m : {&MmPattern::noteOff, &MmPattern::midiNoteOff})
				{
					const auto come = (_p.*m)[t] & ~(_was.*m)[t];
					const bool midi = m == &MmPattern::midiNoteOff;
					const auto notes = midi ? _p.midiNote[t] : _p.pitch[t] | _p.chord[t];
					(_p.*m)[t] &= ~come;
					off |= come;
					// a note of the track before it in the pattern: that one ends there
					if(notes)
						late |= come & ~((notes & (~notes + 1)) - 1);
				}
			}
		};
		look(without, _a);
		for(size_t l = 0; l < std::min(without.more.size(), _a.more.size()); ++l)
			look(without.more[l], _a.more[l]);
		const auto steps = off & ~changedSteps(_a, without);
		return {steps, steps & ~late};
	}

	void takeSteps(MdPattern& _p, const MdPattern& _from, const uint64_t _steps, const size_t _track)
	{
		const auto take = [&](uint64_t& _to, const uint64_t _is) { _to = (_to & ~_steps) | (_is & _steps); };
		if(_track == g_everyTrack)
		{
			take(_p.accentPattern, _from.accentPattern);
			take(_p.slidePattern, _from.slidePattern);
			take(_p.swingPattern, _from.swingPattern);
		}
		for(size_t t = 0; t < MdPattern::g_tracks; ++t)
		{
			if(_track != g_everyTrack && _track != t)
				continue;
			take(_p.trigs[t], _from.trigs[t]);
			take(_p.trackAccent[t], _from.trackAccent[t]);
			take(_p.trackSlide[t], _from.trackSlide[t]);
			take(_p.trackSwing[t], _from.trackSwing[t]);
			for(size_t i = 0; i < 32; ++i)
			{
				if(!mdLocked(_p, t * 32 + i) && !mdLocked(_from, t * 32 + i))
					continue;
				for(size_t s = 0; s < 64; ++s)
				{
					if(!(_steps & bitOf(s)))
						continue;
					const auto is = lockValue(_from, t, i, s);
					if(is == lockValue(_p, t, i, s))
						continue;
					if(!is)
						_p = withoutLock(_p, t, i, s);
					else if(const auto locked = withLock(_p, t, i, s, *is))
						_p = *locked;
				}
			}
		}
	}

	void takeSteps(MmPattern& _p, const MmPattern& _from, const uint64_t _steps, const size_t _track)
	{
		for(size_t t = 0; t < MmPattern::g_tracks; ++t)
		{
			if(_track != g_everyTrack && _track != t)
				continue;
			for(MmPattern::Masks MmPattern::* const m : {&MmPattern::amp, &MmPattern::filter, &MmPattern::lfo, &MmPattern::noteOff, &MmPattern::pitch,
				&MmPattern::chord, &MmPattern::slide, &MmPattern::swing})
				(_p.*m)[t] = ((_p.*m)[t] & ~_steps) | ((_from.*m)[t] & _steps);
			for(size_t s = 0; s < MmPattern::g_steps; ++s)
				if(_steps & bitOf(s))
					_p.notes[t][s] = _from.notes[t][s];
			for(size_t i = t * 64; i < (t + 1) * 64; ++i)
			{
				const int row = mmRowOf(_from, i);
				if(row < 0 && !mmLocked(_p, i))
					continue;
				for(size_t s = 0; s < MmPattern::g_steps; ++s)
					if(_steps & bitOf(s))
						mmPutLock(_p, i, s, row < 0 ? g_unlocked : _from.lockRows[static_cast<size_t>(row)][s]);
			}
		}
		if(_track == g_everyTrack || _track < MmPattern::g_tracks)
			takeChords(_p, _from, _steps, _track);
		for(size_t l = 0; l < std::min(_p.more.size(), _from.more.size()); ++l)
			if(_track == g_everyTrack || _track / MmPattern::g_tracks == l + 1)
				takeSteps(_p.more[l], _from.more[l], _steps, _track == g_everyTrack ? _track : _track % MmPattern::g_tracks);
	}
}
