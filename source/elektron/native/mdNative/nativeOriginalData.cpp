#include "nativeOriginalData.h"

#include "fnaOriginalSamples.h"
#include "fnaRomTablesGate.h"
#include "fnaTableSourceKind.h"
#include "nativeOriginalContent.h"

namespace mdNative
{
	std::string originalDataMissing()
	{
		std::string missing;
		const auto need = [&](const bool _there, const std::string& _name) { if(!_there) missing += (missing.empty() ? "" : ", ") + _name; };
		need(fna::romTablesThere(), "the tables");
		const auto& s = fna::originalSamples();
		for(size_t i = 0; i < s.e12.size(); ++i)
			need(s.e12[i].words, "E12 sample " + std::to_string(i));
		need(s.piBd.words && s.piSd.words && s.piMt.words && s.piMl.words && s.piRs.words, "the P-I hits");
		need(s.dproWaves.is(33 * 256), "the DPRO waves");
		need(s.dproFrames.is(64 * 2048), "the DPRO frames");
		for(size_t i = 0; i < s.dproDrums.size(); ++i)
			need(s.dproDrums[i].words, "DPRO drum " + std::to_string(i + 1));
		for(size_t i = 0; i < 32; ++i)	// a Machinedrum comes with ROM-01 to ROM-32, the rest are empty
			need(s.romSlots[i].pcm, "ROM-" + std::to_string(i + 1));
		bool loops = false;		// ROM-20, 22 and 26 go on sounding
		for(const auto& slot : s.romSlots)
			loops |= slot.loop >= 0;
		need(loops, "the ROM samples' loops");
		need(originalContent().machinedrumSize, "the Machinedrum's kits");
		need(originalContent().monomachineSize, "the Monomachine's kits");
		return missing;
	}
}

#if !FNA_TABLE_SLOTS

namespace mdNative
{
	bool originalDataPlace() { return false; }
	std::string loadOriginalData(const uint8_t*, size_t) { return "this build has no place for the original data"; }
}

#else

#include "fnaTableSlots.h"

#include <cstring>
#include <map>
#include <vector>

namespace mdNative
{
	bool originalDataPlace() { return true; }

	namespace
	{
		constexpr uint32_t g_version = 1;
		constexpr size_t g_headSize = 24;

		class Reader
		{
		public:
			Reader(const uint8_t* _data, const size_t _size) : m_at(_data), m_left(_size) {}
			const uint8_t* bytes(const size_t _size)
			{
				if(_size > m_left)
				{
					m_ok = false;
					m_left = 0;
					return nullptr;
				}
				const auto* p = m_at;
				m_at += _size;
				m_left -= _size;
				return p;
			}
			uint32_t u32()
			{
				uint32_t value = 0;
				if(const auto* p = bytes(sizeof(value)))
					std::memcpy(&value, p, sizeof(value));
				return value;
			}
			std::string text()
			{
				const auto size = u32();
				const auto* p = bytes(size);
				return p ? std::string(reinterpret_cast<const char*>(p), size) : std::string();
			}
			size_t left() const { return m_left; }
			bool ok() const { return m_ok; }

		private:
			const uint8_t* m_at;
			size_t m_left;
			bool m_ok = true;
		};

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
#include "fnaTableSlots.inc"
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

	std::string loadOriginalData(const uint8_t* const _data, const size_t _size)
	{
		if(_size < g_headSize || std::memcmp(_data, "MDMMORIG", 8) != 0)
			return "not a block of original data";
		Reader r(_data + 8, _size - 8);
		if(const auto v = r.u32(); v != g_version)
			return "the original data has version " + std::to_string(v) + ", this build reads " + std::to_string(g_version);
		if(r.u32() != _size)
			return "the original data is cut short";
		const auto sum = r.u32();
		uint32_t h = 2166136261u;
		for(size_t i = 20; i < _size; ++i)
			h = (h ^ _data[i]) * 16777619u;
		if(h != sum)
			return "the original data is damaged";
		g_entries.clear();
		for(auto n = r.u32(); n && r.ok(); --n)
		{
			const auto name = r.text();
			auto& e = g_entries[name];
			e.width = r.u32();
			e.count = r.u32();
			e.rate = r.u32();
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

		static OriginalContent content;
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
		setOriginalContentForTest(&content);
		fna::tableSlotsFilled = true;
		return {};
	}
}

#endif
