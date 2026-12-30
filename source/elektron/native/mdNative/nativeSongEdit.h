#pragma once

#include <algorithm>
#include <cstddef>

namespace mdNative
{
	// A song changed while it plays: where a row of the old one is in the new one. Rows before the change keep their place,
	// rows after it move with it; a row that is gone counts as the one before the change, so the next one follows it.
	class SongEdit
	{
	public:
		template<typename Same> SongEdit(const size_t _before, const size_t _after, const Same& _same)
			: m_before(_before), m_after(_after)
		{
			const auto shorter = std::min(_before, _after);
			while(m_same < shorter && _same(m_same, m_same))
				++m_same;
			size_t tail = 0;
			while(tail < shorter - m_same && _same(_before - 1 - tail, _after - 1 - tail))
				++tail;
			m_tail = _before - tail;
		}
		int place(const int _row) const
		{
			const auto shift = static_cast<int>(m_after) - static_cast<int>(m_before);
			if(_row < static_cast<int>(m_same))
				return _row;
			if(_row >= static_cast<int>(m_tail))
				return _row + shift;
			return std::min(_row, static_cast<int>(m_tail) + shift - 1);
		}
		// The loops' counts, moved with their rows
		template<typename Loops> void move(Loops& _loops) const
		{
			const auto old = _loops;
			_loops.fill(-1);
			for(size_t i = 0; i < std::min(m_before, old.size()); ++i)
				if(const int to = place(static_cast<int>(i)); old[i] >= 0 && to >= 0 && static_cast<size_t>(to) < _loops.size())
					_loops[static_cast<size_t>(to)] = old[i];
		}

	private:
		size_t m_before, m_after;
		size_t m_same = 0;		// rows alike at the start
		size_t m_tail = 0;		// the first of the old rows alike at the end
	};
}
