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
}
