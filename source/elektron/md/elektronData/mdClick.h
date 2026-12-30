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
		// Beats before the start; the host holds the start back while waiting(). _heard: false on the second of two machines, which
		// waits just as long. 0 beats: over at once.
		void countIn(const int _beats, const uint32_t _framesPerBeat, const bool _heard)
		{
			m_countPerBeat = std::max<uint32_t>(1, _framesPerBeat);
			m_countFrames = static_cast<uint64_t>(std::max(0, _beats)) * m_countPerBeat;
			m_countDone = 0;
			m_countHeard = _heard;
			m_countStart = m_countFrames;
			m_countShift = 0;
			m_countGoes = m_countFrames > 0;
		}
		// A machine is heard some time after it starts, and only on the grid of its own control cycle. So it starts that much before
		// the count ends, and the clicks move by a part of that grid: the first step sounds on the sample the next click would have.
		// Right after countIn(). _delay(n): frames from a start n frames from now to its sound.
		template<typename Delay> void aim(const Delay& _delay)
		{
			constexpr uint64_t reach = 640, halfGrid = 48;
			if(m_countFrames < reach || m_countDone)
				return;
			const uint64_t want = m_countFrames + halfGrid;	// never before the count's end: the first click is due now
			uint64_t best = ~uint64_t{0}, first = 0, last = 0, sound = 0;
			for(uint64_t at = want - reach; at <= want; ++at)
			{
				const uint64_t heard = at + _delay(static_cast<uint32_t>(at));
				const uint64_t off = heard > want ? heard - want : want - heard;
				if(heard < m_countFrames || off > best)
					continue;
				if(off < best || heard != sound)
					first = at;
				last = at;
				best = off;
				sound = heard;
			}
			if(best > 2 * halfGrid)
				return;
			m_countStart = first + (last - first) / 2;	// the middle: the steps after it spread evenly around their beats
			m_countShift = sound - m_countFrames;
		}
		bool counting() const { return m_countDone < m_countFrames + m_countShift; }
		// The start is still held back; startsIn() frames from now it has to go, then the host calls started().
		bool waiting() const { return m_countGoes; }
		uint64_t startsIn() const { return m_countStart > m_countDone ? m_countStart - m_countDone : 0; }
		void started() { m_countGoes = false; }
		uint64_t left() const { return m_countFrames + m_countShift - std::min(m_countDone, m_countFrames + m_countShift); }	// frames until the count-in is over

		// _step: the one that plays, -1 while the sequencer stands. _at: where its trigs are heard, in frames from this block's start.
		void mix(float* _left, float* _right, const size_t _frames, const int _step, const double _rate, const size_t _at = 0)
		{
			if(_step != m_step)
			{
				if(_step >= 0)
				{
					m_ticks = m_step < 0 ? _step * m_ticksPerStep : m_ticks + m_ticksPerStep;
					if(m_on && m_ticks % g_ticksPerBeat == 0)
					{
						m_wait = _at;
						m_waits = true;
						m_waitFirst = m_ticks % (4 * g_ticksPerBeat) == 0;
					}
				}
				else
					m_waits = false;
				m_step = _step;
			}
			for(size_t i = 0; i < _frames; ++i)
			{
				if(counting())
				{
					if(const auto n = m_countDone - m_countShift; m_countHeard && m_countDone >= m_countShift && n < m_countFrames && n % m_countPerBeat == 0)
						strike(n == 0, _rate);
					++m_countDone;
				}
				if(m_waits && !m_wait--)
				{
					m_waits = false;
					strike(m_waitFirst, _rate);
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

		bool m_on = false, m_countHeard = false, m_countGoes = false, m_waits = false, m_waitFirst = false;
		int m_ticksPerStep = 6, m_ticks = 0, m_step = -1;
		uint32_t m_countPerBeat = 1;
		uint64_t m_countFrames = 0, m_countDone = 0, m_countStart = 0, m_countShift = 0;
		size_t m_wait = 0;
		double m_phase = 0, m_turn = 0;
		float m_level = 0, m_decay = 0;
	};
}
