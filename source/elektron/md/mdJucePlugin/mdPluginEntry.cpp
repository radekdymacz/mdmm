#include "mdOriginalSounds.h"
#include "mdPluginProcessor.h"

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
	// before the processor makes a machine
	const auto& sounds = mdJucePlugin::OriginalSounds::load();
	auto* const processor = new mdJucePlugin::AudioPluginAudioProcessor();
	processor->bootDiagnostics().note(sounds);
	return processor;
}
