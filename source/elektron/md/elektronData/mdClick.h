#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace elektronData
{
	// The metronome: mixed in after the machine, as the audition is, so no recording, resample or export has it. It counts the
	// steps the sequencer plays, so it stays with the music through every change of tempo. Audio thread only.
	class Click
	{
	public:
		static constexpr int g_ticksPerBeat = 24;

		// _ticksPerStep: 6 at the pattern's normal speed, 3 at 2X, 4 at 3/2X, 8 at 3/4X
		void set(const bool _on, const int _ticksPerStep)
		{
			m_on = _on;
			m_ticksPerStep = std::clamp(_ticksPerStep, 1, g_ticksPerBeat);
		}
		// Beats before the start; the host holds the start back while counting(). _heard: false on the second of two machines, which
		// waits just as long. 0 beats: over at once.
		void countIn(const int _beats, const uint32_t _framesPerBeat, const bool _heard)
		{
			m_countPerBeat = std::max<uint32_t>(1, _framesPerBeat);
			m_countFrames = static_cast<uint64_t>(std::max(0, _beats)) * m_countPerBeat;
			m_countDone = 0;
			m_countHeard = _heard;
		}
		bool counting() const { return m_countDone < m_countFrames; }

		// _step: the one that plays, -1 while the sequencer stands
		void mix(float* _left, float* _right, const size_t _frames, const int _step, const double _rate)
		{
			if(_step != m_step)
			{
				if(_step >= 0)
				{
					m_ticks = m_step < 0 ? _step * m_ticksPerStep : m_ticks + m_ticksPerStep;
					if(m_on && m_ticks % g_ticksPerBeat == 0)
						strike(m_ticks % (4 * g_ticksPerBeat) == 0, _rate);
				}
				m_step = _step;
			}
			for(size_t i = 0; i < _frames; ++i)
			{
				if(counting())
				{
					if(m_countHeard && m_countDone % m_countPerBeat == 0)
						strike(m_countDone == 0, _rate);
					++m_countDone;
				}
				if(m_level < 1.0e-4f)
					continue;
				const auto s = static_cast<float>(std::sin(m_phase)) * m_level;
				m_phase += m_turn;
				m_level *= m_decay;
				if(_left)
					_left[i] += s;
				if(_right)
					_right[i] += s;
			}
		}

	private:
		void strike(const bool _first, const double _rate)
		{
			m_phase = 0;
			m_turn = 6.283185307179586 * (_first ? 1760.0 : 1174.7) / _rate;
			m_level = _first ? 0.4f : 0.25f;
			m_decay = static_cast<float>(std::exp(-1.0 / (0.012 * _rate)));
		}

		bool m_on = false, m_countHeard = false;
		int m_ticksPerStep = 6, m_ticks = 0, m_step = -1;
		uint32_t m_countPerBeat = 1;
		uint64_t m_countFrames = 0, m_countDone = 0;
		double m_phase = 0, m_turn = 0;
		float m_level = 0, m_decay = 0;
	};
}
