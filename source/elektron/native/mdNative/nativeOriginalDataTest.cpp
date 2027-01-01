// The block of original data (nativeOriginalData.h) with made-up numbers in it: none of the original machines' data is here.
#include "nativeOriginalContent.h"
#include "nativeOriginalData.h"

#include "fnaOriginalSamples.h"
#include "fnaRomTablesGate.h"

#include <cstdio>

#if !FNA_TABLE_SLOTS

int main()
{
	const uint8_t none[1]{};
	const bool ok = !mdNative::originalDataPlace() && !mdNative::loadOriginalData(none, 1).empty();
	std::puts(ok ? "ok: this build has the data itself, or no place for it" : "FAIL a build without places took a block");
	return ok ? 0 : 1;
}

#else

#include "fnaTableSlots.h"
#include "fnaTableSourceKind.h"

#include <string>
#include <utility>
#include <vector>

namespace
{
	int g_failed = 0;
	void check(const bool _ok, const std::string& _what)
	{
		std::printf("%s %s\n", _ok ? "ok" : "FAIL", _what.c_str());
		g_failed += !_ok;
	}

	using Bytes = std::vector<uint8_t>;
	void u32(Bytes& _to, const uint32_t _value)
	{
		for(int i = 0; i < 4; ++i)
			_to.push_back(static_cast<uint8_t>(_value >> (8 * i)));
	}
	void text(Bytes& _to, const std::string& _text)
	{
		u32(_to, static_cast<uint32_t>(_text.size()));
		_to.insert(_to.end(), _text.begin(), _text.end());
	}

	struct Entries
	{
		Bytes bytes;
		uint32_t count = 0;
		void add(const std::string& _name, const uint32_t _width, const uint32_t _count, const uint8_t _value, const uint32_t _rate = 0, const char* _label = "")
		{
			text(bytes, _name);
			u32(bytes, _width);
			u32(bytes, _count);
			u32(bytes, _rate);
			text(bytes, _label);
			bytes.insert(bytes.end(), size_t{_width} * _count, _value);
			++count;
		}
	};

	// Every table as 01 01 01 ..., but the one that is to be missing.
	Entries tables(const std::string& _without = {})
	{
		Entries e;
#define SLOT(name) if(_without != #name) e.add("t/" #name, sizeof(fna::romTables::name[0]), static_cast<uint32_t>(fna::romTables::name.size()), 1);
#include "fnaTableSlots.inc"
#undef SLOT
		return e;
	}

	Bytes block(const Entries& _entries)
	{
		Bytes body;
		u32(body, _entries.count);
		body.insert(body.end(), _entries.bytes.begin(), _entries.bytes.end());
		uint32_t h = 2166136261u;
		for(const auto b : body)
			h = (h ^ b) * 16777619u;
		Bytes all{'M', 'D', 'M', 'M', 'O', 'R', 'I', 'G'};
		u32(all, 1);
		u32(all, static_cast<uint32_t>(20 + body.size()));
		u32(all, h);
		all.insert(all.end(), body.begin(), body.end());
		return all;
	}

	bool refused(const Bytes& _block, const char* _what)
	{
		const auto error = mdNative::loadOriginalData(_block.data(), _block.size());
		std::printf("  %s: \"%s\"\n", _what, error.c_str());
		return !error.empty() && !fna::romTablesThere() && !fna::originalSamples().dproWaves.words && !mdNative::originalContent().machinedrumSize;
	}
}

int main()
{
	check(mdNative::originalDataPlace() && !fna::romTablesThere() && fna::defaultTableSource() == fna::TableSource::Fna
		&& fna::effectiveTableSource(fna::TableSource::Original) == fna::TableSource::Fna, "without a block the engine runs its own laws");

	auto e = tables();
	e.add("s/dproWaves", 4, 33 * 256, 2);
	e.add("s/romSlot_01", 2, 100, 3, 44100, "AB");
	e.add("s/romLoops", 4, 96, 0);
	for(const auto& [at, value] : {std::pair{0, 10u}, {1, 90u}, {2, 0xffffffffu}})	// slot 1 goes on from 10 to 90, slot 2 ends
		for(size_t b = 0; b < 4; ++b)
			e.bytes[e.bytes.size() - 96 * 4 + static_cast<size_t>(at) * 4 + b] = static_cast<uint8_t>(value >> (8 * b));
	e.add("c/machinedrum", 1, 3, 4);
	auto good = block(e);

	check(refused({}, "nothing"), "nothing is refused");
	auto bad = good;
	bad[bad.size() / 2] ^= 1;
	check(refused(bad, "one bit changed"), "a damaged block is refused and nothing of it is used");
	bad.assign(good.begin(), good.end() - 10);
	check(refused(bad, "cut short"), "a block cut short is refused");
	bad = good;
	bad[8] = 2;
	check(refused(bad, "another version"), "a block of another version is refused");
	check(refused(block(tables("mmDproWave")), "a table missing"), "a block without one of the tables is refused");

	const auto error = mdNative::loadOriginalData(good.data(), good.size());
	check(error.empty(), "the whole block is taken" + (error.empty() ? std::string() : ": " + error));
	check(fna::romTablesThere() && fna::defaultTableSource() == fna::TableSource::Original, "the engine reads the original tables now");
	check(fna::romTables::mmDproSample.front() == 0x01010101 && fna::romTables::mmDproSample.back() == 0x01010101, "a table is filled from its first word to its last");
	const auto& s = fna::originalSamples();
	check(s.dproWaves.is(33 * 256) && s.dproWaves.words[7] == 0x02020202, "the waves are there");
	check(s.romSlots[0].frames == 100 && s.romSlots[0].rate == 44100 && s.romSlots[0].pcm[99] == 0x0303 && std::string(s.romSlots[0].name) == "AB", "a ROM slot has its sound, its rate and its name");
	check(s.romSlots[0].loop == 10 && s.romSlots[0].loopEnd == 90 && s.romSlots[1].loop < 0, "and the loop it goes on in");
	check(!s.romSlots[1].pcm && !s.piBd.words, "what the block doesn't have stays empty");
	const auto missing = mdNative::originalDataMissing();
	check(missing.find("the tables") == std::string::npos && missing.find("DPRO waves") == std::string::npos && missing.find("ROM-1,") == std::string::npos
		&& missing.find("E12 sample 20") != std::string::npos && missing.find("DPRO drum 24") != std::string::npos && missing.find("ROM-32") != std::string::npos && missing.find("ROM-33") == std::string::npos
		&& missing.find("the Monomachine's kits") != std::string::npos, "it says what is still a stand-in");
	check(mdNative::originalContent().machinedrumSize == 3 && !mdNative::originalContent().monomachineSize, "the factory content is there");
	return g_failed ? 1 : 0;
}

#endif
