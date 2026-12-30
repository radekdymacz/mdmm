#pragma once

// The project's file, between an editor's window and the standalone app that keeps it (mdFileMenu.h): the page's `file`
// command goes to run, and state is what the page shows (skins/shared/deskFiles.js). Only the app sets it, so in a plug-in
// there are no files: the DAW's project holds the machine.

#include "elektronData/json.h"

#include "juce_core/juce_core.h"

#include <functional>
#include <string>

namespace mdJucePlugin::fileActions
{
	struct State
	{
		std::string name;		// the open project's name, empty: none
		std::string saved;		// when it was saved ("15:42"), empty: not in this session
		std::string autosaved;	// when the app last kept the work by itself
		std::string say;		// the last thing that happened, for the page to show once
		int number = 0;			// its number
		bool wav = false;		// Export as WAV: our own engine plays
	};

	struct Handler
	{
		// "new", "saveFirst", "open", "save", "saveAs", "forget", "wav", "wavMake", "wavStop"; _message: the page's, with its choice
		std::function<void(const std::string& _what, const elektronData::json::Value& _message)> run;
		std::function<State()> state;
	};

	// Where a file dialog starts: Documents, or the home folder where there is none (a Linux without ~/Documents).
	inline juce::File userFolder()
	{
		const auto documents = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
		return documents.isDirectory() ? documents : juce::File::getSpecialLocation(juce::File::userHomeDirectory);
	}

	// One a process, as the app has one window. The message thread only.
	inline Handler& handler()
	{
		static Handler h;
		return h;
	}
}
