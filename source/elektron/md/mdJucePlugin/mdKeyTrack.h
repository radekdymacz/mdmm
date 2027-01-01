#pragma once

// A MIDI keyboard in the standalone Monomachine plays the track the page has selected (the browser version's
// web/page/mdmmMidiIn.js does the same for its ports). In a plug-in the host's channels choose the tracks, as on the
// machine: there the track stays g_byChannel. Audio thread only, no allocation; the machine is a template for the test.
//   _machine.byTrack(track, status, data1, data2)	a message for a track itself, whatever its channel
//   _machine.byChannel(event bytes)				a message as it came

#include <array>
#include <cstddef>
#include <cstdint>

namespace mdJucePlugin
{
	class KeyTrack
	{
	public:
		static constexpr int g_byChannel = -1;

		// The synth track (0-15) that keys play from now on. Keys already down end on the track they began on.
		void select(const int _track) noexcept { m_track = _track >= 0 && _track < 16 ? _track : g_byChannel; }
		int track() const noexcept { return m_track; }

		template<typename Machine>
		void take(Machine& _machine, const uint8_t _status, const uint8_t _a, const uint8_t _b)
		{
			const auto kind = _status & 0xf0;
			const auto channel = static_cast<uint8_t>(_status & 0x0f);
			if(kind == 0x90 && _b > 0)
			{
				if(m_track < 0)
					return _machine.byChannel(_status, _a, _b);
				end(_machine, _a);		// the same key again
				m_keys[_a & 127] = {static_cast<int8_t>(m_track), channel, true};
				_machine.byTrack(m_track, 0x90, _a, _b);
			}
			else if(kind == 0x90 || kind == 0x80)
			{
				auto& key = m_keys[_a & 127];
				if(key.track < 0 || !key.down || key.channel != channel)
				{
					if(m_track < 0 || key.track < 0)
						_machine.byChannel(_status, _a, _b);	// nothing of ours: a key that went down by its channel
					return;
				}
				key.down = false;
				if(!m_pedal)
					end(_machine, _a);
			}
			else if(kind == 0xb0 && _a == 64)
			{
				const bool on = _b >= 64;
				const auto bit = static_cast<uint16_t>(1u << channel);
				if(m_track < 0 || (!on && (m_channelPedals & bit)))
				{
					m_channelPedals = static_cast<uint16_t>(on ? m_channelPedals | bit : m_channelPedals & ~bit);
					_machine.byChannel(_status, _a, _b);
				}
				if(m_track >= 0 || (!on && m_pedal))
					pedal(_machine, on);
			}
			else if(kind == 0xb0 && (_a == 120 || _a == 123) && m_track >= 0)
				release(_machine);
			else if(m_track < 0)
				_machine.byChannel(_status, _a, _b);
			else if(kind == 0xe0 || (kind == 0xb0 && _a == 1))
				_machine.byTrack(m_track, static_cast<uint8_t>(kind), _a, _b);
			// a controller's other knobs would turn whatever value has their number
		}

		// Every key of ours up: all notes off, or a keyboard that went away.
		template<typename Machine>
		void release(Machine& _machine)
		{
			m_pedal = false;
			for(size_t n = 0; n < m_keys.size(); ++n)
				end(_machine, static_cast<uint8_t>(n));
		}

	private:
		struct Key
		{
			int8_t track = -1;		// -1: silent
			uint8_t channel = 0;
			bool down = false;		// false with a track: the pedal holds it
		};

		template<typename Machine>
		void end(Machine& _machine, const uint8_t _note)
		{
			auto& key = m_keys[_note & 127];
			if(key.track < 0)
				return;
			_machine.byTrack(key.track, 0x80, _note, 0);
			key = {};
		}

		template<typename Machine>
		void pedal(Machine& _machine, const bool _on)
		{
			m_pedal = _on;
			for(size_t n = 0; !_on && n < m_keys.size(); ++n)
				if(!m_keys[n].down)
					end(_machine, static_cast<uint8_t>(n));
		}

		std::array<Key, 128> m_keys{};
		int m_track = g_byChannel;
		bool m_pedal = false;
		uint16_t m_channelPedals = 0;	// the channels on which the machine itself holds a pedal down
	};
}
