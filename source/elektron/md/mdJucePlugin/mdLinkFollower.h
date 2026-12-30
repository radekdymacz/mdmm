#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace mdJucePlugin
{
	// Ableton Link in the standalone editors (doc/modern-ux/DESIGN-P7-sync.md, section 3): what the Link session says at a
	// block's output time, turned into the transport a DAW would report for that block (tempo, position, playing), which
	// synthLib::MidiClock then makes into the machine's Start, clocks and Stop. Pure (no Link, no JUCE); audio thread.
	//
	// The machine starts at a bar of the session (quantum beats), where every other peer starts, and its position counts
	// from there. While it plays, the position runs on by itself from block to block and the tempo leans a little to stay
	// on the session's beat: the clocks of the computer and of the sound card drift, and a position that jumped would be a
	// relocation (Stop and Start) to the machine.
	class LinkFollower
	{
	public:
		struct Transport
		{
			bool playing = false;
			double bpm = 120.0;
			double ppq = 0.0;		// quarters since the machine's start; before it (waiting) negative
		};

		struct Block
		{
			bool ready = false;		// the machine follows its clock input: a Start would play on the session's tempo
			bool playing = false;	// the session's transport
			double startBeat = 0;	// the beat the session's start was asked for at
			double beat = 0;		// the beat heard at the block's first sample
			double tempo = 120;
			double quantum = 4;
			double seconds = 0;		// the block's length
			uint32_t restart = 0;	// counts the requests to start again at the next bar
		};

		static constexpr double g_late = 0.05;		// beats: a start noticed this late still counts as that bar's
		static constexpr double g_lost = 0.25;		// beats off the session: start again at a bar, no leaning
		static constexpr double g_settle = 1.0;		// seconds in which an error goes
		static constexpr double g_lean = 0.04;		// the most the tempo leans, of the tempo

		Transport process(const Block& _b)
		{
			Transport t;
			t.bpm = _b.tempo;
			const bool again = _b.restart != m_restart;
			m_restart = _b.restart;
			if(!_b.ready || !_b.playing || !(_b.tempo > 0))
			{
				m_state = State::Idle;
				return t;
			}
			const double q = _b.quantum;
			const double beats = _b.tempo / 60.0 * _b.seconds;
			if(m_state == State::Playing)
			{
				const double error = _b.beat - m_launch - m_next;
				if(again || std::abs(error) > g_lost)
				{
					// asked to, or the session's beat moved (another session joined, the sound card stood still)
					m_state = State::Waiting;
					m_launch = barFrom(_b.beat, q);
					t.ppq = _b.beat - m_launch;
					return t;		// at least one block of Stop, also when the bar is in this one
				}
				const double lean = std::clamp(error * 60.0 / g_settle, -g_lean * _b.tempo, g_lean * _b.tempo);
				return play(m_next, _b.tempo + lean, _b.seconds);
			}
			if(m_state == State::Idle)
			{
				m_state = State::Waiting;
				m_launch = barFrom(_b.startBeat, q);
			}
			// the bar has passed (this editor joined a session that plays), or the session's beats were numbered again
			if(_b.beat > m_launch + g_late || m_launch - _b.beat > q + 0.5)
				m_launch = barFrom(_b.beat, q);
			if(_b.beat + beats > m_launch)
			{
				m_state = State::Playing;
				return play(std::min(_b.beat - m_launch, 0.0), _b.tempo, _b.seconds);
			}
			t.ppq = _b.beat - m_launch;
			return t;
		}

		void reset() { m_state = State::Idle; }
		bool waiting() const { return m_state == State::Waiting; }
		bool playing() const { return m_state == State::Playing; }

	private:
		enum class State : uint8_t { Idle, Waiting, Playing };

		static double barFrom(const double _beat, const double _quantum)
		{
			return std::ceil(_beat / _quantum - 1e-6) * _quantum;
		}

		Transport play(const double _ppq, const double _bpm, const double _seconds)
		{
			m_next = _ppq + _bpm / 60.0 * _seconds;
			return {true, _bpm, _ppq};
		}

		State m_state = State::Idle;
		double m_launch = 0;	// the session's beat the machine started, or starts, at
		double m_next = 0;		// the next block's position
		uint32_t m_restart = 0;
	};
}
