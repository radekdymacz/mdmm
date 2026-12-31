#pragma once

// The recordings REC-PLAY (fnaMmRec.h) plays: our own cuts of public-domain sounds (../recordings/README.md), compiled in as
// FLAC and read once by loadRecordings(), on the message thread. A voice sees them only when they are all there.

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace fna
{
	struct Recording
	{
		std::vector<int16_t> pcm;	// mono, Recordings::rate
		int note = 0;				// what it sounds, in cents of a MIDI note number
	};

	struct Recordings
	{
		static constexpr double rate = 32000.0;
		static constexpr double gain = 6.0;	// the files are 15.6 dB down, so that FLAC packs them smaller
		static constexpr size_t setCount = 12;
		std::array<std::vector<Recording>, setCount> sets;	// by note, the lowest first

		// The recording of a set whose note is nearest.
		[[nodiscard]] const Recording* find(size_t _set, int _cents) const;
	};

	// Reads the files the first time; false when one does not read.
	bool loadRecordings();
	// Null until loadRecordings() has come back.
	const Recordings* recordings();

	namespace recordingsData
	{
		struct File { const char* name; const uint8_t* data; size_t size; };
		extern const File files[];
		extern const size_t fileCount;
	}
}
