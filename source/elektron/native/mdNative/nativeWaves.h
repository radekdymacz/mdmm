#pragma once

#include "deskCore/deskWaves.h"

namespace mdNative
{
	// What DPRO-WAVE, DPRO-DDRW and DPRO-DENS play on this engine, without the user's own waveforms.
	deskCore::Waves::List monomachineWaves();
	// The Monomachine's desk shows them (deskCore/deskWaves.h). Before a desk is made.
	void provideWaves();
}
