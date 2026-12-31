#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <utility>
#include <vector>

namespace deskCore
{
	constexpr uint64_t g_takes = uint64_t{1} << 62;	// where the takes' gestures begin (Machine::takeOf)

	// Undo/redo over documents. A step is the list of changes one command (or one drag
	// gesture) made. Change needs `before`, `after` and `ref()`; inverting swaps before and after
	// and keeps every other member. Pure values, no clocks.
	//
	// Undo and redo are two steps (P6): next() says what to deliver (the caller refreshes each
	// change's `before` from what it shows now), done() records what was delivered. So a step
	// only ever holds changes that reached the machine.
	template<typename Change>
	class History
	{
	public:
		enum class Direction : uint8_t { Undo, Redo };

		explicit History(const size_t _limit = 200) : m_limit(_limit) {}

		// _gesture != 0 merges into the previous step when that step came from the
		// same gesture: a drag is one undo step. The merged step keeps the first
		// "before" of every document and the latest "after".
		// _session: the live recording it was made in (Machine::recording), 0: none.
		void record(const std::vector<Change>& _changes, const uint64_t _gesture, const uint64_t _session = 0)
		{
			if(_changes.empty())
				return;
			m_redo.clear();
			if(_gesture >= g_takes)
			{
				for(const auto& c : _changes)
					recordTake(c, _gesture, _session);
				return;
			}
			if(_gesture && !m_undo.empty() && m_undo.back().gesture == _gesture)
			{
				auto& step = m_undo.back();
				for(const auto& c : _changes)
				{
					bool merged = false;
					for(auto& existing : step.changes)
					{
						if(existing.ref() == c.ref())
						{
							existing.after = c.after;
							merged = true;
							break;
						}
					}
					if(!merged)
						step.changes.push_back(c);
				}
				return;
			}
			push(m_undo, {_changes, _gesture, _session});
		}

		// A change of a take (Machine::takeOf), which grows while the machine records: it goes into the take's step also when
		// steps of other documents came in between (the knobs turned meanwhile), so a take stays one step. A step of the same
		// document in between starts a new one: the order of that document's changes holds.
		// A later take's step holds a hit played ahead of its round: what comes in for the round before goes with it when it is
		// of the same document, else its own step stands under the later take's.
		void recordTake(const Change& _change, const uint64_t _take, const uint64_t _session = 0)
		{
			m_redo.clear();
			auto at = m_undo.size();	// where a new step goes: under the later takes' ones
			for(auto i = m_undo.size(); i-- > 0;)
			{
				auto& step = m_undo[i];
				const auto same = std::find_if(step.changes.begin(), step.changes.end(), [&](const Change& _c) { return _c.ref() == _change.ref(); });
				const bool take = step.gesture >= g_takes;
				if(same != step.changes.end())
				{
					if(!take || step.gesture < _take)
						break;
					same->after = _change.after;
					return;
				}
				if(take && step.gesture == _take)
				{
					step.changes.push_back(_change);
					return;
				}
				if(take && step.gesture < _take)
					break;
				if(take && _session && step.session == _session)
					at = i;
			}
			push(m_undo, {{_change}, _take, _session}, at);
		}

		// The changes to deliver for an undo (inverted, in reverse order) or a redo, or none.
		std::optional<std::vector<Change>> next(const Direction _d) const
		{
			const auto& from = _d == Direction::Undo ? m_undo : m_redo;
			if(from.empty())
				return {};
			return _d == Direction::Undo ? inverted(from.back().changes) : from.back().changes;
		}

		// The step next() gave is done: what of it was delivered (as delivered) moves to the other
		// list; what was not is dropped.
		void done(const Direction _d, const std::vector<Change>& _delivered)
		{
			auto& from = _d == Direction::Undo ? m_undo : m_redo;
			auto& to = _d == Direction::Undo ? m_redo : m_undo;
			if(from.empty())
				return;
			const auto gesture = from.back().gesture, session = from.back().session;
			from.pop_back();
			if(_delivered.empty())
				return;
			// Undo delivered inverted changes: the redo step is their inversion again.
			push(to, {_d == Direction::Undo ? inverted(_delivered) : _delivered, gesture >= g_takes ? gesture : 0, session});
		}

		// Bounded memory: the oldest undo steps go until the undo list holds at most _max changes in all (the newest
		// step stays, however large: an import's step holds one change per slot it overwrote).
		void limitChanges(const size_t _max)
		{
			size_t total = 0;
			for(const auto& s : m_undo)
				total += s.changes.size();
			while(total > _max && m_undo.size() > 1)
			{
				total -= m_undo.front().changes.size();
				m_undo.pop_front();
			}
		}

		// The live recording the step next() gives was made in, 0: none.
		uint64_t session(const Direction _d) const
		{
			const auto& from = _d == Direction::Undo ? m_undo : m_redo;
			return from.empty() ? 0 : from.back().session;
		}
		bool ofTake(const Direction _d) const
		{
			const auto& from = _d == Direction::Undo ? m_undo : m_redo;
			return !from.empty() && from.back().gesture >= g_takes;
		}
		// The undo steps made in that recording, down to the first one that was not.
		size_t inSession(const uint64_t _session) const
		{
			size_t n = 0;
			for(auto step = m_undo.rbegin(); step != m_undo.rend() && step->session == _session; ++step)
				++n;
			return n;
		}

		// The gesture of the newest undo step (0: none, or a step of no gesture).
		uint64_t lastGesture() const { return m_undo.empty() ? 0 : m_undo.back().gesture; }
		// The redo list goes (a trial taken back leaves nothing to redo).
		void dropRedo() { m_redo.clear(); }
		bool canUndo() const { return !m_undo.empty(); }
		bool canRedo() const { return !m_redo.empty(); }
		size_t size() const { return m_undo.size(); }
		size_t redoSize() const { return m_redo.size(); }
		void clear()
		{
			m_undo.clear();
			m_redo.clear();
		}

	private:
		struct Step
		{
			std::vector<Change> changes;
			uint64_t gesture = 0;
			uint64_t session = 0;
		};

		void push(std::deque<Step>& _list, Step _step, const size_t _at = ~size_t{0})
		{
			const auto session = _step.session;
			_list.insert(_list.begin() + static_cast<std::ptrdiff_t>(std::min(_at, _list.size())), std::move(_step));
			if(_list.size() <= m_limit)
				return;
			// a long recording pushes nothing out: half the limit is for it, then its oldest steps grow together
			if(session && _list.size() <= m_limit + m_limit / 2)
				return;
			if(session && joinOldest(_list, session))
				return;
			_list.pop_front();
		}

		static bool joinOldest(std::deque<Step>& _list, const uint64_t _session)
		{
			const auto older = std::find_if(_list.begin(), _list.end(), [&](const Step& _s) { return _s.session == _session; });
			if(older == _list.end() || std::next(older) == _list.end() || std::next(older)->session != _session)
				return false;
			const auto newer = std::next(older);
			for(auto& c : newer->changes)
			{
				const auto same = std::find_if(older->changes.begin(), older->changes.end(), [&](const Change& _c) { return _c.ref() == c.ref(); });
				if(same == older->changes.end())
					older->changes.push_back(std::move(c));
				else
					same->after = std::move(c.after);
			}
			older->gesture = newer->gesture;
			_list.erase(newer);
			return true;
		}

		static std::vector<Change> inverted(const std::vector<Change>& _changes)
		{
			std::vector<Change> out;
			for(auto it = _changes.rbegin(); it != _changes.rend(); ++it)
			{
				auto c = *it;
				std::swap(c.before, c.after);
				out.push_back(std::move(c));
			}
			return out;
		}

		size_t m_limit;
		std::deque<Step> m_undo;
		std::deque<Step> m_redo;
	};
}
