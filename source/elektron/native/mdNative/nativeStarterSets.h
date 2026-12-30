#pragma once

#include "elektronData/mdKit.h"
#include "elektronData/mmKit.h"

#include <string>
#include <vector>

namespace mdNative
{
	// A sound set for a new beat: one kit for each machine that go together. They come from the content a machine starts with
	// (the original's, when the build has it, or this project's own), never from the user's slots.
	struct StarterSet
	{
		std::string name;	// "Club"
		elektronData::MdKit machinedrum;
		elektronData::MmKit monomachine;
	};

	std::vector<StarterSet> starterSets();
	// The desks of both machines offer them (deskCore/deskStarters.h, command kitStarter). Before a desk is made.
	void provideStarterSets();
}
