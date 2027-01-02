#pragma once

#include "webWire.h"

#include <cstddef>
#include <memory>

namespace mdmmWeb
{
	// The audio half: our own Machinedrum or Monomachine (elektron/native) at 44.1 kHz, driven by packets. What
	// mdJucePlugin/mdNativeDevice is in the plug-in.
	class Machine
	{
	public:
		static constexpr size_t g_outputs = 6;

		virtual ~Machine() = default;
		static std::unique_ptr<Machine> create(bool _mono);
		// Whether a state (a project's, toMachine::SetState) came through whole. One that did not changes nothing.
		static bool stateWhole(bool _mono, const uint8_t* _data, size_t _size);

		virtual void receive(const uint8_t* _packet, size_t _size) = 0;
		// _in: left and right, null for silence. _out: A to F.
		virtual void render(const float* const* _in, float* const* _out, size_t _frames) = 0;
		virtual void setGain(float _gain) = 0;
		virtual void setLoad(double /*_load*/) {}	// Monomachine::setLoad; the Machinedrum has no voices to spare
		// What it has to say: its MIDI at once, the facts and what changed when _facts.
		virtual std::vector<Bytes> take(bool _facts) = 0;
	};
}
