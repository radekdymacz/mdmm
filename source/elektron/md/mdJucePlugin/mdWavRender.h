#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace mdJucePlugin::wavRender
{
	// Export as WAV in the apps: what our own engine would play, made into a file by a second machine that gets the content of
	// the one that plays (DeskHost::nativeContent) and is gone when the file is done. The same way, constants and names as the
	// web page's (elektron/web/page/mdmmRender.js), for one machine. It knows no window and no file.
	using Bytes = std::vector<uint8_t>;

	struct Job
	{
		bool mono = false;
		Bytes content;			// empty: as a new machine starts
		bool song = false;		// the working song once through, else the pattern that plays
		int times = 4;			// how often the pattern plays
		bool extras = true;		// EXTRA EFFECTS (Monomachine::setExtras)
		bool loop = true;		// the file joins its own start without a gap; else the last sounds end by themselves
	};

	struct Names
	{
		std::string pattern;	// "E02 125 BPM"
		std::string song;		// "Song 01"
		bool inSong = false;	// what PLAY would play
	};
	Names names(bool _mono, const Bytes& _content);

	struct Result
	{
		std::string name;		// without .wav
		Bytes wav;				// 44.1 kHz, 24 bit, stereo; empty: see error, or it was given up
		size_t frames = 0;
		std::string error;
	};
	// Any thread. _progress: 0 to 1.
	Result render(const Job& _job, const std::function<void(double)>& _progress = {}, const std::atomic<bool>* _stop = nullptr);
}
