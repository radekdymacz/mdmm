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

		// The sets in the order of REC (mmSynthEnum), and the note each file sounds. The six it began with are the even ones, so
		// that REC's values from then still choose them.
		constexpr Entry g_entries[]{
			{0, "bottle1", 5185}, {0, "bottle2", 5525}, {0, "bottle3", 5815}, {0, "bottle4", 6185},
			{1, "horn1", 4994}, {1, "horn2", 5294}, {1, "horn3", 5998}, {1, "horn4", 7406},
			{2, "glass1", 6505}, {2, "glass2", 7003}, {2, "glass3", 7501},
			{3, "flute1", 5996}, {3, "flute2", 7598}, {3, "flute3", 7200}, {3, "flute4", 8404},
			{4, "vibes1", 5312}, {4, "vibes2", 5912}, {4, "vibes3", 6314}, {4, "vibes4", 6909},
			{5, "harp1", 3794}, {5, "harp2", 5196}, {5, "harp3", 6188}, {5, "harp4", 7588}, {5, "harp5", 8292},
			{6, "crotale1", 8509}, {6, "crotale2", 8811}, {6, "crotale3", 9210},
			{7, "bass1", 2800}, {7, "bass2", 4002}, {7, "bass3", 5202},
			{8, "cello1", 4298},
			{9, "viola1", 5214}, {9, "viola2", 5904}, {9, "viola3", 6504}, {9, "viola4", 7204},
			{10, "chair1", 5840},
			{11, "upright1", 3594}, {11, "upright2", 5498}, {11, "upright3", 6700}, {11, "upright4", 7202},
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
