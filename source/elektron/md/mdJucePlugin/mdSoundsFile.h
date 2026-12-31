#pragma once

// The sounds a person saved for our own Monomachine (the page's YOURS and FAVOURITES, skins/mmStudio/src/92-presets.js), in one
// file that every project, plug-in and app of this computer shares. A window sends what it has and what it threw away; the file
// keeps the rest, so two open windows do not lose each other's sounds. Pure over juce_core.

#include "elektronData/json.h"

#include "juce_core/juce_core.h"

#include <string>
#include <vector>

namespace mdJucePlugin::soundsFile
{
	struct Sound
	{
		std::string name, group, data;	// data: 256 hex digits, as soundSet takes it
		bool operator==(const Sound& _o) const { return name == _o.name && group == _o.group && data == _o.data; }
	};

	struct Sounds
	{
		std::vector<Sound> user;
		std::vector<std::string> fav;
		bool operator==(const Sounds& _o) const { return user == _o.user && fav == _o.fav; }
	};

	constexpr size_t g_most = 2000;		// of either

	// {user, fav}: what is no sound in it is left out.
	Sounds from(const elektronData::json::Value& _document);
	elektronData::json::Value document(const Sounds& _sounds);

	// _sent over _file: _sent's first, then what only the file has, without what is gone (data of sounds, names of favourites).
	Sounds merged(const Sounds& _file, const Sounds& _sent, const std::vector<std::string>& _gone, const std::vector<std::string>& _goneFav);

	// The "sounds" command: reads the file, with "user" in the message it writes it too. _error: why nothing was written ("" when all is well).
	// A file that is no document any more is put aside (".broken") first, never written over.
	Sounds handle(const juce::File& _file, const elektronData::json::Value& _message, std::string& _error);
}
