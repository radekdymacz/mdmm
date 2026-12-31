#pragma once

#include "deskHistory.h"

#include "elektronData/patternEdits.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace deskCore
{
	// A live recording as undo steps, one per round of the pattern (Machine::takes), for an engine that takes a pattern
	// while it records (our own). The desk reads the pattern back now and then, so what a read-back brings may be from the
	// round before, or a hit played a little ahead of the next one's step 1: the step says which. Pure: the caller gives
	// the time, the playhead, and says what it asked, sent and got.
	class LiveTake
	{
	public:
		static constexpr double g_restMs = 2500;	// so long without a hit ends a step
		static constexpr double g_holdMs = 300;		// an Undo waits this long for the last hits

		struct Share
		{
			uint64_t take = 0;
			uint64_t steps = 0;		// bit n: step n
		};

		uint64_t next() { return ++m_ids; }

		void begin()
		{
			m_pass = 0;
			m_step = -1;
			m_slot = -1;
			m_erase = 0;
			m_last = 0;
			m_edges.clear();
			m_takes.clear();
		}

		void playhead(const int _slot, const int _step, const double _nowMs)
		{
			if(_step < 0)
				return;
			if(_slot != m_slot)
			{
				m_slot = _slot;
				m_pass = 0;
				m_step = -1;
				m_takes.clear();
			}
			if(_step == m_step)
				return;
			if(_step < m_step)
				++m_pass;
			else if(m_step >= 0)
				m_stepMs = std::clamp((_nowMs - m_stepAtMs) / (_step - m_step), 20.0, 1000.0);
			m_step = _step;
			m_stepAtMs = _nowMs;
		}

		// ---- the pattern's reads: replies come in the order asked ----

		void asked(const uint8_t _slot) { ++m_reads[_slot].asked; }
		// A dump of it went out: a reply asked for before it holds the pattern as it was.
		void dumped(const uint8_t _slot, const double _nowMs)
		{
			auto& r = m_reads[_slot];
			r.dumpAt = r.asked;
			r.dumpMs = _nowMs;
		}
		// A reply is in. False: it is older than the last dump.
		bool answered(const uint8_t _slot, const double _nowMs)
		{
			auto& r = m_reads[_slot];
			r.answered = std::min(r.answered + 1, r.asked);
			while(!m_edges.empty() && _slot == m_edges.front().slot && r.answered > m_edges.front().at)
			{
				m_erase = m_edges.front().on ? next() : 0;
				m_takes.clear();
				m_edges.erase(m_edges.begin());
			}
			return r.answered > r.dumpAt || _nowMs - r.dumpMs > 1000;
		}
		// How often to read a pattern of this length, and whether now is a moment for it: not on its last step, where hits
		// for the next round come in.
		double readMs(const int _length) const { return std::clamp((_length - 3) * m_stepMs, 100.0, 400.0); }
		bool closing(const int _length) const { return _length > 2 && m_step == _length - 1; }

		// ---- an Undo waits for the last hits ----

		void hold(const uint8_t _slot, const double _nowMs) { m_hold = {_slot, _nowMs}; }
		bool holds() const { return m_hold.has_value(); }
		// True once: they are in, or it took too long.
		bool in(const double _nowMs)
		{
			if(!m_hold)
				return false;
			const auto& r = m_reads[m_hold->first];
			if(r.answered < r.asked && _nowMs - m_hold->second < g_holdMs)
				return false;
			if(r.answered < r.asked)
				lost(m_hold->first);
			m_hold.reset();
			m_last = 0;		// the Undo takes the newest round: a note's end after it has no round to go back to
			return true;
		}

		// ---- the steps ----

		// Erase begins or ends (right after the pattern was asked for): what it takes away is a step of its own.
		void erase(const uint8_t _slot, const bool _on) { m_edges.push_back({_slot, m_reads[_slot].asked, _on}); }

		// The round that plays: a value turned now is in its step.
		uint64_t now(const int _length, const double _nowMs)
		{
			const auto shares = split(0, _length, _nowMs);
			return shares.back().take;
		}

		// Which of the changed steps belong to which round, the oldest first; never empty.
		// _offs: the steps of it where only the end of a held note came in. Such an end belongs to the round before when the note
		// is from there, or when nothing else is in its own round: an Undo never leaves a note without its end.
		std::vector<Share> split(uint64_t _steps, const int _length, const double _nowMs, const elektronData::NoteOffs& _offs = {})
		{
			if(m_erase)
				return {{m_erase, _steps}};
			const int length = std::clamp(_length, 1, 64), at = std::clamp(m_step, 0, length - 1);
			const int64_t here = m_pass * length + at;
			const int ahead = length < 8 ? 1 : 2;
			std::map<int64_t, uint64_t> rounds;
			int64_t first = here, last = _steps ? 0 : here;
			const auto posOf = [&](const int _s)
			{
				int d = _s < length ? (_s - at + length) % length : 0;
				if(d > ahead)
					d -= length;
				return std::max<int64_t>(0, here + d);
			};
			uint64_t ends = 0;
			if(m_last && _offs.steps)
			{
				// the rounds that have something of their own, this read's hits with them
				std::set<int64_t> own;
				for(const auto& [r, take] : m_takes)
					own.insert(r);
				for(int s = 0; s < 64; ++s)
				{
					if(((_steps & ~_offs.steps) >> s) & 1)
						own.insert(round(posOf(s), length));
				}
				for(int s = 0; s < 64; ++s)
				{
					if(((_offs.steps >> s) & 1) && (((_offs.crossing >> s) & 1) || !own.count(round(posOf(s), length))))
						ends |= uint64_t{1} << s;
				}
			}
			_steps &= ~ends;
			uint64_t endsTake = m_last;
			if(ends)
			{
				const auto now = m_takes.find(round(here, length));
				if(now != m_takes.end() && now != m_takes.begin())
					endsTake = std::prev(now)->second;
				if(!_steps)
				{
					m_hitMs = std::max(m_hitMs, _nowMs);
					return {{endsTake, ends}};
				}
			}
			for(int s = 0; s < 64; ++s)
			{
				if(!((_steps >> s) & 1))
					continue;
				const auto pos = posOf(s);
				rounds[round(pos, length)] |= uint64_t{1} << s;
				first = std::min(first, pos);
				last = std::max(last, pos);
			}
			if(rounds.empty())
				rounds[round(here, length)] = 0;
			const auto when = [&](const int64_t _pos) { return _nowMs - static_cast<double>(here - _pos) * m_stepMs; };
			if(when(first) - m_hitMs > g_restMs)
				m_takes.clear();
			m_hitMs = std::max(m_hitMs, when(last));
			std::vector<Share> shares;
			if(ends)
				shares.push_back({endsTake, ends});
			for(const auto& [r, steps] : rounds)
			{
				auto& take = m_takes[r];
				if(!take)
					take = next();
				m_last = std::max(m_last, take);
				shares.push_back({take, steps});
			}
			while(m_takes.size() > 3)
				m_takes.erase(m_takes.begin());
			return shares;
		}

		// The machine started over: no reply comes any more. The numbers go on.
		void startOver()
		{
			begin();
			m_reads.clear();
			m_hold.reset();
		}

	private:
		// a pattern shorter than 16 steps: as many rounds of it as fill 16
		static int64_t round(const int64_t _pos, const int _length) { return _pos / _length / ((16 + _length - 1) / _length); }

		struct Reads
		{
			uint32_t asked = 0, answered = 0, dumpAt = 0;
			double dumpMs = -1e18;
		};
		void lost(const uint8_t _slot) { m_reads[_slot].answered = m_reads[_slot].asked; }

		struct Edge
		{
			uint8_t slot = 0;
			uint32_t at = 0;
			bool on = false;
		};

		uint64_t m_ids = 0, m_last = 0;		// m_last: the newest round that has a step
		int m_slot = -1, m_step = -1;
		int64_t m_pass = 0;
		double m_stepAtMs = 0, m_stepMs = 125;
		double m_hitMs = -1e18;
		uint64_t m_erase = 0;
		std::vector<Edge> m_edges;
		std::map<int64_t, uint64_t> m_takes;	// by round
		std::map<uint8_t, Reads> m_reads;
		std::optional<std::pair<uint8_t, double>> m_hold;
	};

	// " in F13" when these changes are in one pattern, which is not _playing (values turned with them aside), else "".
	template<typename Change, typename Kind>
	std::string otherPattern(const std::vector<Change>& _changes, const Kind _pattern, const Kind _workingKit, const int _playing)
	{
		int slot = -1;
		for(const auto& c : _changes)
		{
			const auto ref = c.ref();
			if(ref.kind == _workingKit)
				continue;
			if(ref.kind != _pattern || (slot >= 0 && slot != static_cast<int>(ref.slot)))
				return {};
			slot = static_cast<int>(ref.slot);
		}
		if(slot < 0 || _playing < 0 || slot == _playing)
			return {};
		const auto n = slot % 16 + 1;
		return std::string(" in ") + static_cast<char>('A' + slot / 16) + (n < 10 ? "0" : "") + std::to_string(n);
	}

	// What a read-back brought, as the pattern after each round it belongs to (Machine::takes).
	template<typename Pattern>
	auto byRound(LiveTake& _live, const Pattern& _before, const Pattern& _after, const int _length, const double _nowMs)
	{
		std::vector<std::pair<uint64_t, Pattern>> takes;
		auto p = _before;
		for(const auto& share : _live.split(changedSteps(_before, _after), _length, _nowMs, newNoteOffs(_before, _after)))
		{
			takeSteps(p, _after, share.steps);
			takes.push_back({g_takes + share.take, p});
		}
		takes.back().second = _after;
		return takes;
	}

	template<typename Change, typename Kind>
	bool allOf(const std::vector<Change>& _changes, const Kind _kind)
	{
		return !_changes.empty() && std::all_of(_changes.begin(), _changes.end(), [&](const Change& _c) { return _c.ref().kind == _kind; });
	}
}
