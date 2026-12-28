#pragma once

#include <memory>

namespace mdJucePlugin
{
	class AudioPluginAudioProcessor;
	class DeskSession;

	// The two sessions (mdSessionMd.cpp, mdSessionMm.cpp); DeskSession::create picks one.
	std::unique_ptr<DeskSession> makeMdSession(AudioPluginAudioProcessor& _processor);
	std::unique_ptr<DeskSession> makeMmSession(AudioPluginAudioProcessor& _processor);

	// Pattern edits go straight into the emulated machine's memory (md::DeskDevice::patternEditCommands).
	// Off by default: every edit is a pattern dump, as in 0.9. GEARMULATOR_MDMM_DIRECT_EDITS=1 turns it on.
	bool directPatternEdits();
}
