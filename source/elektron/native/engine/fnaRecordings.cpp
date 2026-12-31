#include "fnaRecordings.h"

#include "fnaFlac.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <mutex>
#include <string_view>

namespace fna
{
	namespace
	{
		struct Entry { size_t set; const char* file; int note; };

		// The sets in the order of REC (mmSynthEnum), and the note each file sounds. New ones go between the old: the twelve before are
		// the even ones, the six it began with every fourth, so that REC's values from then still choose them.
		constexpr Entry g_entries[]{
			{0, "bottle1", 5185}, {0, "bottle2", 5525}, {0, "bottle3", 5815}, {0, "bottle4", 6185},
			{2, "horn1", 4994}, {2, "horn2", 5294}, {2, "horn3", 5998}, {2, "horn4", 7406},
			{4, "glass1", 6505}, {4, "glass2", 7003}, {4, "glass3", 7501},
			{6, "flute1", 5996}, {6, "flute2", 7598}, {6, "flute3", 7200}, {6, "flute4", 8404},
			{8, "vibes1", 5312}, {8, "vibes2", 5912}, {8, "vibes3", 6314}, {8, "vibes4", 6909},
			{10, "harp1", 3794}, {10, "harp2", 5196}, {10, "harp3", 6188}, {10, "harp4", 7588}, {10, "harp5", 8292},
			{12, "crotale1", 8509}, {12, "crotale2", 8811}, {12, "crotale3", 9210},
			{14, "bass1", 2800}, {14, "bass2", 4002}, {14, "bass3", 5202},
			{16, "cello1", 4298},
			{18, "viola1", 5214}, {18, "viola2", 5904}, {18, "viola3", 6504}, {18, "viola4", 7204},
			{20, "chair1", 5840},
			{22, "upright1", 3594}, {22, "upright2", 5498}, {22, "upright3", 6700}, {22, "upright4", 7202},
			{1, "mute1", 5796}, {1, "mute2", 6301}, {1, "mute3", 7401},
			{3, "trombone1", 4103}, {3, "trombone2", 5796}, {3, "trombone3", 6500},
			{5, "clarinet1", 5300}, {5, "clarinet2", 6500}, {5, "clarinet3", 7400},
			{7, "marimba1", 4800}, {7, "marimba2", 5900}, {7, "marimba3", 6500}, {7, "marimba4", 9600},
			{9, "tube1", 6010}, {9, "tube2", 6703}, {9, "tube3", 7706},
			{11, "tongue1", 5698}, {11, "tongue2", 6198}, {11, "tongue3", 6697}, {11, "tongue4", 7199}, {11, "tongue5", 7598},
			{13, "harmonium1", 4796}, {13, "harmonium2", 5605}, {13, "harmonium3", 6507}, {13, "harmonium4", 7205},
			{15, "violins1", 5700}, {15, "violins2", 6600}, {15, "violins3", 7900}, {15, "violins4", 8600},
			{17, "ebow1", 6992}, {17, "ebow2", 7890},
			{19, "voices1", 5314},
			{21, "kalimba1", 6016}, {21, "kalimba2", 6503}, {21, "kalimba3", 7203}, {21, "kalimba4", 7997},
			{23, "toybell1", 8426}, {23, "toybell2", 8795}, {23, "toybell3", 9119}, {23, "toybell4", 9533},
		};

		std::atomic<const Recordings*> g_ready{nullptr};
	}

	const Recording* Recordings::find(const size_t _set, const int _cents) const
	{
		const Recording* best = nullptr;
		for(const auto& r : sets[std::min(_set, setCount - 1)])
			if(!best || std::abs(r.note - _cents) < std::abs(best->note - _cents))
				best = &r;
		return best;
	}

	bool loadRecordings()
	{
		static std::mutex mutex;
		const std::lock_guard<std::mutex> lock(mutex);
		if(recordings())
			return true;
		static Recordings all;
		for(auto& set : all.sets)
			set.clear();
		for(const auto& entry : g_entries)
		{
			const auto* const end = recordingsData::files + recordingsData::fileCount;
			const auto* const file = std::find_if(recordingsData::files, end, [&](const auto& _f) { return std::string_view(_f.name) == entry.file; });
			Recording r;
			uint32_t rate = 0;
			if(file == end || !flac::decode(file->data, file->size, r.pcm, rate) || rate != static_cast<uint32_t>(Recordings::rate))
				return false;
			r.note = entry.note;
			all.sets[entry.set].push_back(std::move(r));
		}
		g_ready.store(&all, std::memory_order_release);
		return true;
	}

	const Recordings* recordings() { return g_ready.load(std::memory_order_acquire); }
}
