#pragma once

#include "mmLayers.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace elektronData
{
	// Chords on our own engine: the tracks (0-15) that play track _track's notes while POLY is on, itself first. The others
	// are free ones, T7-T16 before T1-T6: no notes in the pattern that plays nor in the one that waits (_next, may be null),
	// no effect machine, none behind them that hears them, and no other track's trigs start them. They get the track's sound
	// for as long; the kit keeps theirs. An effect track plays alone, and so does every track of a machine with six.
	// _more false: as on the machine, whose six tracks all play the one in POLY, whatever notes the other five have.
	constexpr size_t g_mmChordVoices = 6;
	std::vector<uint8_t> mmChordVoices(const MmKit& _kit, const MmPattern& _playing, const MmPattern* _next, size_t _track, bool _more = true);
}
