#pragma once

#include "elektronData/patternEdits.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace mdNative
{
	// What a machine recorded into its patterns since it last sent them. A pattern dump that comes while it records was made
	// from the pattern sent last (an Undo): what was played since is not in it and stays.
	class Unread
	{
	public:
		Unread() { m_steps.reserve(g_max); }

		void recorded(const uint8_t _pattern, const size_t _track, const size_t _step, const uint64_t _frame)
		{
			if(m_steps.size() == m_steps.capacity())
				m_steps.erase(m_steps.begin());
			m_steps.push_back({_frame, _pattern, static_cast<uint8_t>(_track), static_cast<uint8_t>(_step)});
		}

		void sent(const uint8_t _pattern)
		{
			m_steps.erase(std::remove_if(m_steps.begin(), m_steps.end(), [&](const Step& _s) { return _s.pattern == _pattern; }), m_steps.end());
		}

		// The steps played since the pattern was sent, no longer than _frames ago, from _now into _dump.
		template<typename Pattern>
		void keep(Pattern& _dump, const Pattern& _now, const uint64_t _frame, const uint64_t _frames) const
		{
			for(const auto& s : m_steps)
				if(s.pattern == _dump.position && _frame - s.frame < _frames)
					elektronData::takeSteps(_dump, _now, uint64_t{1} << s.step, s.track);
		}

		void clear() { m_steps.clear(); }

	private:
		static constexpr size_t g_max = 256;
		struct Step
		{
			uint64_t frame = 0;
			uint8_t pattern = 0, track = 0, step = 0;
		};
		std::vector<Step> m_steps;
	};
}
