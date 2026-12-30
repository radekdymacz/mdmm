#pragma once

#include "mdMachines.h"

#include <array>
#include <cstdint>

namespace elektronData
{
	// The 24 values a track starts with when it gets this machine: SYNTHESIS, EFFECTS, ROUTING. The machine starts the
	// synthesis page afresh with every new machine too (SysEx 0x5b); its own start values are in the firmware and can't be
	// read, so these are this project's own choice. Used by the editor for every engine, and by our own engine.
	std::array<uint8_t, 24> mdMachineStart(uint32_t _model, MdOs _os = MdOs::Os163);
}
