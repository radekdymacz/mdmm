#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace mdNative
{
	// Follows a MIDI clock (24 a quarter): the tempo is the mean of the last quarter's clocks, and the sequencer that plays
	// is held to their count. Tempos are BPM x 24. Pure.
	class ClockFollower
	{
	public:
		static constexpr uint32_t g_tickNumerator = 2646000;	// frames a clock x BPM x 24, at 44.1 kHz
		static constexpr uint16_t g_minTempo = 30 * 24, g_maxTempo = 300 * 24;
		static constexpr uint16_t clamped(const double _tempo)
		{
			return static_cast<uint16_t>(_tempo < g_minTempo ? g_minTempo : _tempo > g_maxTempo ? g_maxTempo : _tempo + 0.5);
		}

		// One clock at _frame (44.1 kHz): the measured tempo, _tempo while there is none.
		uint16_t clock(const uint64_t _frame, const uint16_t _tempo)
		{
			if(m_count && _frame - m_at[(m_count - 1) % m_at.size()] > 44100 / 4)
				m_count = 0;	// the clock was away
			m_at[m_count++ % m_at.size()] = _frame;
			m_spans = std::min(m_count, m_at.size()) - 1;
			m_measured = _tempo;
			if(m_spans)
			{
				const auto first = m_at[(m_count - 1 - m_spans) % m_at.size()];
				if(_frame > first)
					m_measured = static_cast<double>(g_tickNumerator) * static_cast<double>(m_spans) / static_cast<double>(_frame - first);
			}
			return m_spans ? clamped(m_measured) : _tempo;
		}

		// The count begins again (a start, another speed).
		void restart() { m_since = 0; }

		// While the sequencer plays, after clock(): the tempo that holds it, _tempo when it needs no change. _position: the
		// sequencer's own, in clocks.
		uint16_t hold(const double _position, const uint16_t _tempo)
		{
			if(!m_since)
				m_base = _position;
			const double error = static_cast<double>(m_since) - (_position - m_base);
			++m_since;
			if(m_spans < 6)
				return _tempo;
			const bool off = std::abs(error) > 0.02;
			const auto tempo = clamped(off ? m_measured * (1.0 + std::clamp(error * 0.05, -0.05, 0.05)) : m_measured);
			return std::abs(int(tempo) - int(_tempo)) > (off ? 0 : 2) ? tempo : _tempo;
		}

	private:
		std::array<uint64_t, 25> m_at{};
		size_t m_count = 0, m_spans = 0;
		uint64_t m_since = 0;
		double m_base = 0, m_measured = 0;
	};
}
