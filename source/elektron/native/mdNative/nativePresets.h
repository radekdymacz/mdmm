#pragma once

#include "elektronData/mmKit.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace mdNative
{
	// Finished instruments for our own engine's Monomachine, by what they are played as: each is a whole track, its two sounds,
	// how they blend, its texture, its effects and its voices (elektronData/mmLayers.h). This project's own work.
	struct Preset
	{
		std::string name;
		std::string group;				// one of presetGroups()
		std::string machines;			// "SWAVE-SAW + FM+STAT", for the second line
		elektronData::MmKit kit;		// track 1 is the sound
		std::pair<uint8_t, uint8_t> alone{};	// VOL of its sound A and its sound B as a sound of their own (one side of a track): the same but for the few that are then much louder or softer than the others
	};
	const std::vector<std::string>& presetGroups();	// pads brass plucks keys organs leads bass
	std::vector<Preset> presets();

	// A new one of a group, the same for the same seed: its sounds A and B, their movement and the texture each come from
	// another preset of the group, and every value that may move does, within what still sounds like the group.
	Preset makePreset(const std::string& _group, uint32_t _seed);
}
