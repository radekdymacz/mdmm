#include "webOriginal.h"

#if !MDMM_WEB_SLOTS

std::string mdmmWeb::loadOriginal(const uint8_t*, size_t) { return "this page has no place for the original data"; }

#else

#include "webWire.h"

#include "fnaOriginalSamples.h"
#include "nativeOriginalContent.h"
#include "webSlots.h"

#include <map>

namespace mdmmWeb
{
	namespace
	{
		constexpr uint32_t g_version = 1;
		constexpr size_t g_headSize = 24;

		struct Entry
		{
			uint32_t width = 0, count = 0, rate = 0;
			std::string label;
			std::vector<int32_t> words;	// its values, aligned
			template<typename T> const T* as() const { return reinterpret_cast<const T*>(words.data()); }
		};
		std::map<std::string, Entry> g_entries;		// the engine keeps pointers into it

		template<typename T, size_t N> bool fill(std::array<T, N>& _slot, const char* _name)
		{
			const auto it = g_entries.find(std::string("t/") + _name);
			if(it == g_entries.end() || it->second.width != sizeof(T) || it->second.count != N)
				return false;
			std::memcpy(_slot.data(), it->second.as<T>(), sizeof(_slot));
			return true;
		}

		std::string fillTables()
		{
#define SLOT(name) if(!fill(fna::romTables::name, #name)) return "the table " #name " is missing or has another size";
#include "webSlots.inc"
#undef SLOT
			return {};
		}

		fna::OriginalWords words(const std::string& _name)
		{
			const auto it = g_entries.find("s/" + _name);
			if(it == g_entries.end() || it->second.width != 4)
				return {};
			return {it->second.as<int32_t>(), it->second.count};
		}

		std::string two(const size_t _n) { return {static_cast<char>('0' + _n / 10), static_cast<char>('0' + _n % 10)}; }
	}

	std::string loadOriginal(const uint8_t* const _data, const size_t _size)
	{
		if(_size < g_headSize || std::memcmp(_data, "MDMMORIG", 8) != 0)
			return "not a block of original data";
		Reader r(_data + 8, _size - 8);
		if(const auto v = r.get<uint32_t>(); v != g_version)
			return "the original data has version " + std::to_string(v) + ", this page reads " + std::to_string(g_version);
		if(r.get<uint32_t>() != _size)
			return "the original data is cut short";
		const auto sum = r.get<uint32_t>();
		uint32_t h = 2166136261u;
		for(size_t i = 20; i < _size; ++i)
			h = (h ^ _data[i]) * 16777619u;
		if(h != sum)
			return "the original data is damaged";
		g_entries.clear();
		for(auto n = r.get<uint32_t>(); n && r.ok(); --n)
		{
			const auto name = r.text();
			auto& e = g_entries[name];
			e.width = r.get<uint32_t>();
			e.count = r.get<uint32_t>();
			e.rate = r.get<uint32_t>();
			e.label = r.text();
			const size_t bytes = size_t{e.width} * e.count;
			if(bytes > r.left())
				return "the original data is cut short";
			e.words.resize((bytes + 3) / 4);
			std::memcpy(e.words.data(), r.bytes(bytes), bytes);
		}
		if(!r.ok())
			return "the original data is cut short";
		if(auto error = fillTables(); !error.empty())
			return error;

		static fna::OriginalSamples samples;
		samples = {};
		for(size_t i = 0; i < samples.e12.size(); ++i)
			samples.e12[i] = words("e12_" + two(i));
		samples.piBd = words("piBd");
		samples.piSd = words("piSd");
		samples.piMt = words("piMt");
		samples.piMl = words("piMl");
		samples.piRs = words("piRs");
		samples.dproWaves = words("dproWaves");
		samples.dproFrames = words("dproFrames");
		for(size_t i = 0; i < samples.dproDrums.size(); ++i)
			samples.dproDrums[i] = words("dproDrum_" + two(i));
		for(size_t i = 0; i < samples.romSlots.size(); ++i)
			if(const auto it = g_entries.find("s/romSlot_" + two(i + 1)); it != g_entries.end() && it->second.width == 2)
				samples.romSlots[i] = {it->second.as<int16_t>(), it->second.count, it->second.rate, it->second.label.c_str(), -1, 0};
		if(const auto it = g_entries.find("s/romLoops"); it != g_entries.end() && it->second.width == 4)
			for(size_t i = 0; i < samples.romSlots.size() && i * 2 + 1 < it->second.count; ++i)	// from, to; -1: it ends
			{
				const auto* const l = it->second.as<int32_t>() + i * 2;
				if(l[0] >= 0 && l[0] < l[1] && static_cast<size_t>(l[1]) <= samples.romSlots[i].frames)
				{
					samples.romSlots[i].loop = l[0];
					samples.romSlots[i].loopEnd = l[1];
				}
			}
		fna::setOriginalSamplesForTest(&samples);

		static mdNative::OriginalContent content;
		content = {};
		if(const auto it = g_entries.find("c/machinedrum"); it != g_entries.end() && it->second.width == 1)
		{
			content.machinedrum = it->second.as<uint8_t>();
			content.machinedrumSize = it->second.count;
		}
		if(const auto it = g_entries.find("c/monomachine"); it != g_entries.end() && it->second.width == 1)
		{
			content.monomachine = it->second.as<uint8_t>();
			content.monomachineSize = it->second.count;
		}
		mdNative::setOriginalContentForTest(&content);
		return {};
	}
}

#endif
