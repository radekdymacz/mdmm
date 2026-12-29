#pragma once

#include "mdplusdrive.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace md
{
	// What a +Drive holds, as OS 1.63 (and X.14) lays it out, so the editor lists, names and copies its slots itself:
	// 128 snapshots (the machine's whole patch RAM) and 128 sample banks. Each slot ends in a 16-byte entry with its name.
	//  - Snapshot s: 1 MiB from sector s * 0x800, a copy of 0x700000-0x7fffff. Its entry is at 0x77ffe0 of that copy
	//    (sector 0x3ff of the snapshot, byte 0x1e0), and the machine's own 0x77ffe0 names the snapshot it works on.
	//  - Sample bank b: 4 MiB from sector 0x200000 + b * 0x2000, its table of samples in sector 0x1fe0 of the bank (the
	//    bank's number at byte 510), its entry in the bank's last sector.
	//  - The entry: 0-7 the name, 8 zero, 12 locked, 13 a snapshot's sample bank or a bank's "used",
	//    14 0xab when the entry is written, 15 the slot.
	// The firmware keeps both lists in RAM (g_snapshotCache, g_bankCache): an edit made here is written there too.
	enum class PlusDriveList : uint8_t { Snapshots, SampleBanks };

	struct PlusDriveSlot
	{
		std::string name;
		bool used = false;
		bool locked = false;
		uint8_t bank = 0;	// a snapshot's sample bank

		bool operator==(const PlusDriveSlot& _o) const
		{
			return name == _o.name && used == _o.used && locked == _o.locked && bank == _o.bank;
		}
	};

	namespace plusDriveSlots
	{
		constexpr uint32_t g_count = 128;
		constexpr size_t g_entrySize = 16;
		constexpr size_t g_nameLength = 8;
		constexpr size_t g_patchRamSize = 0x100000;
		constexpr size_t g_entryOffset = 0x7ffe0;		// the machine's own entry in the patch RAM (0x77ffe0)
		constexpr size_t g_lockedByte = 12;
		constexpr size_t g_bankByte = 13;				// of a snapshot; a bank's: used
		constexpr size_t g_validByte = 14;
		constexpr size_t g_slotByte = 15;
		constexpr uint32_t g_snapshotCache = 0x2b1f36;	// main RAM, 128 entries each
		constexpr uint32_t g_bankCache = 0x2b6736;

		using Entry = std::array<uint8_t, g_entrySize>;

		uint32_t entrySector(PlusDriveList _list, uint32_t _slot);
		Entry entry(const PlusDriveImage& _image, PlusDriveList _list, uint32_t _slot);
		PlusDriveSlot slot(const PlusDriveImage& _image, PlusDriveList _list, uint32_t _slot);
		std::vector<PlusDriveSlot> read(const PlusDriveImage& _image, PlusDriveList _list);
		// The drive was formatted: its header is there
		bool isFormatted(const PlusDriveImage& _image);

		// Eight characters at most, printable ASCII, not blank
		bool isName(const std::string& _name);

		// Each: false when the slot can't (out of range, empty, locked), the image is then unchanged.
		bool rename(PlusDriveImage& _image, PlusDriveList _list, uint32_t _slot, const std::string& _name);
		bool lock(PlusDriveImage& _image, PlusDriveList _list, uint32_t _slot, bool _locked);
		bool copy(PlusDriveImage& _image, PlusDriveList _list, uint32_t _from, uint32_t _to);
		bool clear(PlusDriveImage& _image, PlusDriveList _list, uint32_t _slot);

		// The machine's memory into a snapshot. An empty slot gets _name. _entry: what the machine's own entry has to be
		// then (it works on this snapshot from now on).
		bool save(PlusDriveImage& _image, uint32_t _slot, const std::vector<uint8_t>& _patchRam, const std::string& _name,
			Entry& _entry);
		// The machine's memory as it is after the snapshot is loaded: the snapshot's, except what the firmware keeps (three
		// settings), and the sample bank when the snapshot's own is not there any more.
		std::optional<std::vector<uint8_t>> load(const PlusDriveImage& _image, uint32_t _slot,
			const std::vector<uint8_t>& _patchRam);
		// The same with another sample bank
		std::optional<std::vector<uint8_t>> loadBank(const PlusDriveImage& _image, uint32_t _bank,
			const std::vector<uint8_t>& _patchRam);
	}
}
