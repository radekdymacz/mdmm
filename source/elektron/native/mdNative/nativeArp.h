#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace mdNative
{
	// The Monomachine's arpeggiator for notes that are held by hand and for the MIDI tracks; a synth track's trigs have
	// theirs in the engine's sequencer (fnaSequencerMd.cpp, startArp), whose order of notes this one follows.
	class Arp
	{
	public:
		static constexpr size_t g_notes = 8;
		static constexpr int g_rest = -1;

		struct Settings
		{
			uint8_t mode = 0, play = 0, range = 0, jump = 0, speed = 0, trigs = 0, length = 0;
			std::array<uint8_t, 16> steps{};	// 0x40: the note itself, 0xff: a rest

			static Settings of(const uint8_t _mode, const uint8_t _playJump, const uint8_t _range, const uint8_t _speed, const uint8_t _trigs, const uint8_t _length,
				const std::array<uint8_t, 16>& _steps)
			{
				return {_mode, static_cast<uint8_t>(_playJump & 7), std::min<uint8_t>(_range, 8), static_cast<uint8_t>((_playJump >> 3) & 15), _speed, _trigs, _length, _steps};
			}
		};

		// Ticks from one of its notes to the next.
		static uint32_t period(const Settings& _s) { return _s.speed + 1u; }

		// Where the cycle and the strip stand; the notes may change under it.
		void restart() { m_index = m_strip = 0; }

		// The next note of _notes (in the order they came), its strip offset in it; g_rest: a rest.
		int next(const Settings& _s, const std::array<uint8_t, g_notes>& _notes, const size_t _count)
		{
			const auto strip = _s.steps[m_strip % _s.steps.size()];
			m_strip = (m_strip + 1) % std::max<size_t>(1, _s.length);
			if(strip == 0xff || !_count)
				return g_rest;
			auto sorted = _notes;
			std::sort(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(_count));
			std::array<uint8_t, 2 * g_notes> order{};
			size_t size = 0;
			for(size_t i = 0; i < _count; ++i)
				order[size++] = _s.play == 1 || _s.play == 3 ? sorted[i] : _s.play == 2 ? sorted[_count - 1 - i] : _notes[i];
			if(_s.play == 3)	// CYCLE: back down without the end notes
				for(size_t i = _count - 1; i-- > 1;)
					order[size++] = sorted[i];
			const size_t octaves = _s.range + size_t{1};
			auto at = m_index % (size * octaves);
			m_index = at + 1;
			if(_s.play > 3)		// RND
			{
				m_random = m_random * 1664525u + 1013904223u;
				at = (m_random >> 16) % (size * octaves);
			}
			// OJMP: the last notes of a block an octave up, round the range
			const auto jump = std::min<size_t>(_s.jump, size - 1);
			const auto i = at % size, block = at / size;
			const auto octave = i >= size - jump ? (block + 1) % octaves : block;
			return order[i] + 12 * static_cast<int>(octave) + strip - 0x40;
		}

	private:
		size_t m_index = 0, m_strip = 0;
		uint32_t m_random = 0x2545f491;
	};
}
