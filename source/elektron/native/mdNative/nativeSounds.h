#pragma once

#include "deskCore/deskSounds.h"

#include "elektronData/mdKit.h"
#include "elektronData/mmKit.h"

namespace mdNative
{
	// The finished sounds of both machines, by kind: every track of the kits a machine starts with (the original's, when
	// the build has it, or this project's own) that is heard by itself. Never from the user's slots.
	deskCore::Sounds<elektronData::MdKit>::List machinedrumSounds();
	deskCore::Sounds<elektronData::MmKit>::List monomachineSounds();
	// The desks of both machines offer them (deskCore/deskSounds.h, command soundPut). Before a desk is made.
	void provideSounds();
}
