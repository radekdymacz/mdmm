#include "mdplusdriveslots.h"

#include <algorithm>

namespace md::plusDriveSlots
{
	namespace
	{
		constexpr uint32_t g_sectorSize = 512;
		constexpr uint32_t g_snapshotSectors = g_patchRamSize / g_sectorSize;
		constexpr uint32_t g_banksAt = 0x200000;
		constexpr uint32_t g_bankSectors = 0x2000;
		constexpr uint32_t g_bankTable = 0x1fe0;
		constexpr uint32_t g_bankTableNumber = 510;
		constexpr uint32_t g_headerSector = 0x1fffff;
		constexpr uint32_t g_entryInSector = g_sectorSize - 32;

		constexpr uint8_t g_validMark = 0xab;

		// Kept when a snapshot is loaded, as the firmware does: byte ranges of the patch RAM
		struct Kept { size_t at, size; };
		constexpr std::array<Kept, 3> g_kept{{{0x0, 4}, {0x723c0, 2}, {0x72446, 4}}};

		PlusDriveImage::Sector sector(const PlusDriveImage& _image, const uint32_t _sector)
		{
			PlusDriveImage::Sector data;
			data.fill(0xff);
			if(const auto* const stored = _image.find(_sector))
				std::copy_n(stored, data.size(), data.begin());
			return data;
		}

		void writeEntry(PlusDriveImage& _image, const PlusDriveList _list, const uint32_t _slot, const Entry& _entry)
		{
			const auto at = entrySector(_list, _slot);
			auto data = sector(_image, at);
			std::copy(_entry.begin(), _entry.end(), data.begin() + g_entryInSector);
			_image.write(at, data);
		}

		bool isUsed(const Entry& _entry, const PlusDriveList _list)
		{
			return _entry[g_validByte] == g_validMark && (_list == PlusDriveList::Snapshots || _entry[g_bankByte] != 0);
		}

		void setName(Entry& _entry, const std::string& _name)
		{
			std::fill_n(_entry.begin(), g_nameLength + 1, uint8_t{0});
			std::copy(_name.begin(), _name.end(), _entry.begin());
		}

		uint32_t firstSector(const PlusDriveList _list, const uint32_t _slot)
		{
			return _list == PlusDriveList::Snapshots ? _slot * g_snapshotSectors : g_banksAt + _slot * g_bankSectors;
		}

		uint32_t sectorsOf(const PlusDriveList _list)
		{
			return _list == PlusDriveList::Snapshots ? g_snapshotSectors : g_bankSectors;
		}
	}

	uint32_t entrySector(const PlusDriveList _list, const uint32_t _slot)
	{
		return firstSector(_list, _slot)
			+ (_list == PlusDriveList::Snapshots ? static_cast<uint32_t>(g_entryOffset / g_sectorSize) : g_bankSectors - 1);
	}

	Entry entry(const PlusDriveImage& _image, const PlusDriveList _list, const uint32_t _slot)
	{
		Entry e;
		e.fill(0xff);
		if(_slot < g_count)
			if(const auto* const data = _image.find(entrySector(_list, _slot)))
				std::copy_n(data + g_entryInSector, e.size(), e.begin());
		return e;
	}

	PlusDriveSlot slot(const PlusDriveImage& _image, const PlusDriveList _list, const uint32_t _slot)
	{
		PlusDriveSlot s;
		const auto e = entry(_image, _list, _slot);
		if(!isUsed(e, _list))
			return s;
		s.used = true;
		s.locked = e[g_lockedByte] == 1;
		if(_list == PlusDriveList::Snapshots)
			s.bank = e[g_bankByte];
		for(size_t i = 0; i < g_nameLength && e[i]; ++i)
			s.name.push_back(e[i] >= 0x20 && e[i] < 0x7f ? static_cast<char>(e[i]) : '?');
		while(!s.name.empty() && s.name.back() == ' ')
			s.name.pop_back();
		return s;
	}

	std::vector<PlusDriveSlot> read(const PlusDriveImage& _image, const PlusDriveList _list)
	{
		std::vector<PlusDriveSlot> slots(g_count);
		for(uint32_t i = 0; i < g_count; ++i)
			slots[i] = slot(_image, _list, i);
		return slots;
	}

	bool isFormatted(const PlusDriveImage& _image)
	{
		const auto* const header = _image.find(g_headerSector);
		return header && header[0] == 0x4e && header[1] == 0x45;
	}

	bool isName(const std::string& _name)
	{
		return _name.size() <= g_nameLength && _name.find_first_not_of(' ') != std::string::npos
			&& std::all_of(_name.begin(), _name.end(), [](const char _c) { return _c >= 0x20 && _c < 0x7f; });
	}

	bool rename(PlusDriveImage& _image, const PlusDriveList _list, const uint32_t _slot, const std::string& _name)
	{
		auto e = entry(_image, _list, _slot);
		if(!isUsed(e, _list) || e[g_lockedByte] == 1 || !isName(_name))
			return false;
		setName(e, _name);
		writeEntry(_image, _list, _slot, e);
		return true;
	}

	bool lock(PlusDriveImage& _image, const PlusDriveList _list, const uint32_t _slot, const bool _locked)
	{
		auto e = entry(_image, _list, _slot);
		if(!isUsed(e, _list))
			return false;
		e[g_lockedByte] = _locked ? 1 : 0;
		writeEntry(_image, _list, _slot, e);
		return true;
	}

	bool copy(PlusDriveImage& _image, const PlusDriveList _list, const uint32_t _from, const uint32_t _to)
	{
		if(_from == _to || _to >= g_count || slot(_image, _list, _to).locked)
			return false;
		auto e = entry(_image, _list, _from);
		if(!isUsed(e, _list))
			return false;
		const auto from = firstSector(_list, _from), to = firstSector(_list, _to);
		for(uint32_t i = 0; i < sectorsOf(_list); ++i)
			_image.write(to + i, sector(_image, from + i));
		if(_list == PlusDriveList::SampleBanks)
		{
			auto table = sector(_image, to + g_bankTable);
			table[g_bankTableNumber] = static_cast<uint8_t>(_to);
			_image.write(to + g_bankTable, table);
		}
		e[g_lockedByte] = 0;
		e[g_slotByte] = static_cast<uint8_t>(_to);
		writeEntry(_image, _list, _to, e);
		return true;
	}

	bool clear(PlusDriveImage& _image, const PlusDriveList _list, const uint32_t _slot)
	{
		const auto s = slot(_image, _list, _slot);
		if(!s.used || s.locked)
			return false;
		PlusDriveImage::Sector erased;
		erased.fill(0xff);
		const auto first = firstSector(_list, _slot);
		for(uint32_t i = 0; i < sectorsOf(_list); ++i)
			_image.write(first + i, erased);
		return true;
	}

	bool save(PlusDriveImage& _image, const uint32_t _slot, const std::vector<uint8_t>& _patchRam,
		const std::string& _name, Entry& _entry)
	{
		if(_slot >= g_count || _patchRam.size() != g_patchRamSize)
			return false;
		const auto there = slot(_image, PlusDriveList::Snapshots, _slot);
		if(there.locked || (!there.used && !isName(_name)))
			return false;
		std::copy_n(_patchRam.begin() + g_entryOffset, _entry.size(), _entry.begin());
		setName(_entry, there.used && !there.name.empty() ? there.name : _name);
		_entry[g_lockedByte] = 0;
		_entry[g_validByte] = g_validMark;
		_entry[g_slotByte] = static_cast<uint8_t>(_slot);
		const auto first = firstSector(PlusDriveList::Snapshots, _slot);
		for(uint32_t i = 0; i < g_snapshotSectors; ++i)
		{
			PlusDriveImage::Sector data;
			std::copy_n(_patchRam.begin() + static_cast<std::ptrdiff_t>(i) * g_sectorSize, data.size(), data.begin());
			_image.write(first + i, data);
		}
		writeEntry(_image, PlusDriveList::Snapshots, _slot, _entry);
		return true;
	}

	std::optional<std::vector<uint8_t>> load(const PlusDriveImage& _image, const uint32_t _slot,
		const std::vector<uint8_t>& _patchRam)
	{
		const auto s = slot(_image, PlusDriveList::Snapshots, _slot);
		if(!s.used || _patchRam.size() != g_patchRamSize)
			return {};
		std::vector<uint8_t> loaded(_patchRam);
		const auto first = firstSector(PlusDriveList::Snapshots, _slot);
		for(uint32_t i = 0; i < g_snapshotSectors; ++i)
		{
			const auto data = sector(_image, first + i);
			std::copy(data.begin(), data.end(), loaded.begin() + static_cast<std::ptrdiff_t>(i) * g_sectorSize);
		}
		for(const auto& k : g_kept)
			std::copy_n(_patchRam.begin() + static_cast<std::ptrdiff_t>(k.at), k.size,
				loaded.begin() + static_cast<std::ptrdiff_t>(k.at));
		loaded[g_entryOffset + g_slotByte] = static_cast<uint8_t>(_slot);
		if(!slot(_image, PlusDriveList::SampleBanks, s.bank).used)
			loaded[g_entryOffset + g_bankByte] = _patchRam[g_entryOffset + g_bankByte];
		return loaded;
	}

	std::optional<std::vector<uint8_t>> loadBank(const PlusDriveImage& _image, const uint32_t _bank,
		const std::vector<uint8_t>& _patchRam)
	{
		if(_bank >= g_count || _patchRam.size() != g_patchRamSize || !slot(_image, PlusDriveList::SampleBanks, _bank).used)
			return {};
		auto loaded = _patchRam;
		loaded[g_entryOffset + g_bankByte] = static_cast<uint8_t>(_bank);
		return loaded;
	}
}
