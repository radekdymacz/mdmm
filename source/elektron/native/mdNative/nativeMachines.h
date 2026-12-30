#pragma once

#include <array>
#include <cstdint>

namespace mdNative
{
	// A Machinedrum machine number (elektronData/mdMachines.h) as the native engine plays it. Pure.
	struct MachineMap
	{
		enum class Role : uint8_t
		{
			Voice,		// one of the engine's own voice machines
			Player,		// ROM-nn, RAM-Pn: source
			Recorder,	// RAM-Rn: source = the buffer
			Midi,		// MID-nn: source = the MIDI channel 0-15
			Control		// CTR-xx: source = the engine's control role
		};
		Role role = Role::Voice;
		uint8_t type = 0;		// fna::MachineType
		uint32_t source = 0;
		bool known = false;		// false: an unknown number, played as an empty track
	};
	MachineMap mapMachine(uint32_t _model);

	// The kit's synthesis parameter 0-7 as the engine's knob slot, -1 when the machine has none there. The engine leaves
	// out the unused parameter in the middle of the P-I-MA's page.
	int knobOfParam(uint32_t _model, uint8_t _param);
}
