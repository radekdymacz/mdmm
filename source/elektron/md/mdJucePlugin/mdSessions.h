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
	// GEARMULATOR_MDMM_DIRECT_EDITS=0: every edit as a pattern dump, as in 0.9 (to compare, or should one misbehave).
	bool directPatternEdits();
}
