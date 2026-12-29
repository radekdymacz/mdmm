// The +Drive's slots as the editor reads and changes them (mdLib/mdplusdriveslots.h), on images made here in the layout
// OS 1.63 writes. That the firmware takes what is written: mdPlusDriveSessionFirmwareTest.

#include "mdLib/mdplusdriveslots.h"

#include <algorithm>
#include <cstdio>
#include <string>

namespace
{
	namespace slots = md::plusDriveSlots;
	using List = md::PlusDriveList;
	int g_failures = 0;

	void check(const bool _ok, const char* const _what)
	{
		std::printf("  %s: %s\n", _ok ? "ok" : "FAIL", _what);
		if(!_ok)
			++g_failures;
	}

	std::vector<uint8_t> memoryOf(const uint8_t _seed)
	{
		std::vector<uint8_t> m(slots::g_patchRamSize);
		for(size_t i = 0; i < m.size(); ++i)
			m[i] = static_cast<uint8_t>(i * 7 + (i >> 9) + _seed);
		std::fill_n(m.begin() + slots::g_entryOffset, slots::g_entrySize, uint8_t{0});
		return m;
	}

	// A sample bank as the firmware leaves it: a sector of samples, its table with its number, its entry
	void writeBank(md::PlusDriveImage& _image, const uint32_t _bank, const std::string& _name)
	{
		const auto first = 0x200000 + _bank * 0x2000;
		md::PlusDriveImage::Sector data;
		data.fill(0x55);
		_image.write(first + 3, data);
		data.fill(0);
		data[510] = static_cast<uint8_t>(_bank);
		_image.write(first + 0x1fe0, data);
		data.fill(0);
		std::copy(_name.begin(), _name.end(), data.begin() + 0x1e0);
		data[0x1e0 + slots::g_bankByte] = 1;
		data[0x1e0 + slots::g_validByte] = 0xab;
		data[0x1e0 + slots::g_slotByte] = static_cast<uint8_t>(_bank);
		_image.write(first + 0x1fff, data);
	}
}

int main()
{
	md::PlusDriveImage image;
	check(!slots::isFormatted(image), "a blank drive is not formatted");
	const auto none = slots::read(image, List::Snapshots);
	check(none.size() == 128 && std::none_of(none.begin(), none.end(), [](const auto& _s) { return _s.used; }), "its 128 slots are empty");

	md::PlusDriveImage::Sector header;
	header.fill(0xff);
	header[0] = 0x4e;
	header[1] = 0x45;
	image.write(0x1fffff, header);
	check(slots::isFormatted(image), "the format's header is known");

	writeBank(image, 0, "FACTORY");
	writeBank(image, 5, "MINE");
	auto memory = memoryOf(1);
	memory[slots::g_entryOffset + slots::g_bankByte] = 5;
	slots::Entry own;
	check(slots::save(image, 3, memory, "FIRST", own), "the memory saved in an empty slot");
	check(slots::slot(image, List::Snapshots, 3) == md::PlusDriveSlot{"FIRST", true, false, 5}, "its name and its sample bank");
	const auto* const last = image.find(3 * 0x800 + 0x3ff);
	check(last && std::equal(own.begin(), own.end(), last + 0x1e0) && last[0x1e8] == 0 && last[0x1ee] == 0xab && last[0x1ef] == 3,
		"the entry is where the firmware reads it");
	check(!slots::save(image, 4, memory, "", own) && !slots::save(image, 128, memory, "A", own), "no name, no slot: refused");

	check(slots::rename(image, List::Snapshots, 3, "LONGNAME") && slots::slot(image, List::Snapshots, 3).name == "LONGNAME", "renamed, eight characters");
	check(!slots::rename(image, List::Snapshots, 3, "NINECHARS") && !slots::rename(image, List::Snapshots, 3, "  ")
		&& !slots::rename(image, List::Snapshots, 7, "A"), "too long, blank or an empty slot: refused");

	const auto other = memoryOf(9);
	check(slots::save(image, 3, other, "IGNORED", own) && slots::slot(image, List::Snapshots, 3).name == "LONGNAME", "saved again it keeps its name");

	check(slots::lock(image, List::Snapshots, 3, true) && slots::slot(image, List::Snapshots, 3).locked, "locked");
	const auto before = image;
	check(!slots::save(image, 3, memory, "A", own) && !slots::rename(image, List::Snapshots, 3, "A") && !slots::clear(image, List::Snapshots, 3)
		&& image == before, "a locked slot is not saved to, renamed or cleared");
	check(slots::copy(image, List::Snapshots, 3, 100) && slots::slot(image, List::Snapshots, 100) == md::PlusDriveSlot{"LONGNAME", true, false, 0},
		"copied: the copy is not locked");
	check(slots::entry(image, List::Snapshots, 100)[slots::g_slotByte] == 100 && !slots::copy(image, List::Snapshots, 100, 3)
		&& !slots::copy(image, List::Snapshots, 50, 51), "it knows its slot; onto a locked one or from an empty one: refused");

	const auto live = memoryOf(77);
	const auto loaded = slots::load(image, 100, live);
	bool same = loaded.has_value();
	size_t kept = 0;
	for(size_t i = 0; same && i < slots::g_patchRamSize; ++i)
	{
		const bool keep = i < 4 || (i >= 0x723c0 && i < 0x723c2) || (i >= 0x72446 && i < 0x7244a);
		if(i >= slots::g_entryOffset && i < slots::g_entryOffset + slots::g_entrySize)
			continue;
		same = (*loaded)[i] == (keep ? live[i] : other[i]);
		kept += keep;
	}
	check(same && kept == 10, "loaded: the snapshot's memory, but the three settings the firmware keeps");
	check(loaded && (*loaded)[slots::g_entryOffset + slots::g_slotByte] == 100, "the machine works on that slot then");
	check(!slots::load(image, 50, live), "an empty slot does not load");

	check(slots::copy(image, List::SampleBanks, 5, 6) && slots::slot(image, List::SampleBanks, 6).name == "MINE"
		&& image.find(0x200000 + 6 * 0x2000 + 0x1fe0)[510] == 6 && image.find(0x200000 + 6 * 0x2000 + 3)[0] == 0x55,
		"a sample bank copied with its samples, its table numbered anew");
	const auto bank = slots::loadBank(image, 6, live);
	check(bank && (*bank)[slots::g_entryOffset + slots::g_bankByte] == 6 && !slots::loadBank(image, 7, live), "a bank that is there loads");
	check(slots::clear(image, List::SampleBanks, 5) && !slots::slot(image, List::SampleBanks, 5).used, "cleared");
	(void)slots::save(image, 20, memory, "BANK 5", own);
	auto onBank0 = live;
	onBank0[slots::g_entryOffset + slots::g_bankByte] = 0;
	const auto missing = slots::load(image, 20, onBank0);
	check(missing && (*missing)[slots::g_entryOffset + slots::g_bankByte] == 0, "a snapshot whose bank is gone keeps the machine's");

	const auto stored = image.sectorCount();
	check(slots::clear(image, List::Snapshots, 100) && image.sectorCount() + 0x800 == stored, "a cleared snapshot takes no space");

	std::printf("mdPlusDriveSlotsTest: %s\n", g_failures ? "FAILED" : "passed");
	return g_failures ? 1 : 0;
}
