#include "baseLib/filesystem.h"
#include "mdLib/mdplusdrive.h"
#include "mdLib/mdromdata.h"
#include "mdLib/mdstate.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

namespace
{
	int g_failures = 0;

	void check(const bool _condition, const char* const _message)
	{
		std::printf("[%s] %s\n", _condition ? "PASS" : "FAIL", _message);
		if(!_condition)
			++g_failures;
	}

	std::vector<uint8_t> makePatchRam()
	{
		std::vector<uint8_t> result(md::g_patchRamStateSize);
		uint32_t value = 0x12345678;
		for(auto& byte : result)
		{
			value = value * 1664525u + 1013904223u;
			byte = static_cast<uint8_t>(value >> 24);
		}
		return result;
	}

	uint32_t crc32(const uint8_t* const _data, const size_t _size)
	{
		uint32_t crc = 0xffffffffu;
		for(size_t i = 0; i < _size; ++i)
		{
			crc ^= _data[i];
			for(uint32_t bit = 0; bit < 8; ++bit)
				crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
		}
		return ~crc;
	}

	void writeU32(std::vector<uint8_t>& _data, const size_t _offset,
		const uint32_t _value)
	{
		_data[_offset] = static_cast<uint8_t>(_value >> 24);
		_data[_offset + 1] = static_cast<uint8_t>(_value >> 16);
		_data[_offset + 2] = static_cast<uint8_t>(_value >> 8);
		_data[_offset + 3] = static_cast<uint8_t>(_value);
	}

	void testSparseProjectState()
	{
		const auto patchRam = makePatchRam();
		std::vector<uint8_t> rom(md::g_romSize, 0xff);
		for(size_t i = 0; i < rom.size(); i += 4093)
			rom[i] = static_cast<uint8_t>(i >> 8);
		auto factory = rom;
		factory[md::g_uwFlashSectorSize + 7] = 0x61;

		std::vector<uint8_t> factoryOnly;
		check(md::encodeStateWithFactoryBaseline(factoryOnly, patchRam, factory,
			factory, rom, md::MachineModel::Machinedrum,
			synthLib::StateTypeGlobal),
			"validated factory-relative UW state encodes");
		check(factoryOnly.size() == 52 + patchRam.size(),
			"ROM-equal or initialized factory data stays out of project state");

		// Equality with the ROM is not evidence that no validated factory cache
		// exists. This is the compactness regression fixed after PR #8.
		std::vector<uint8_t> romEqualFactory;
		check(md::encodeStateWithFactoryBaseline(romEqualFactory, patchRam, rom,
			rom, rom, md::MachineModel::Machinedrum,
			synthLib::StateTypeGlobal),
			"ROM-equal validated factory baseline encodes");
		check(romEqualFactory.size() == 52 + patchRam.size(),
			"ROM-equal validated baseline remains exactly header plus patch RAM");

		auto flashA = factory;
		flashA[3 * md::g_uwFlashSectorSize + 19] = 0x18;
		flashA.back() = 0x00;
		std::vector<uint8_t> encodedA;
		check(md::encodeStateWithFactoryBaseline(encodedA, patchRam, flashA,
			factory, rom, md::MachineModel::Machinedrum,
			synthLib::StateTypeGlobal), "two-sector UW state encodes");
		constexpr size_t changedSectors = 2;
		constexpr size_t stateHeaderSize = 52;
		constexpr size_t entryHeaderSize = 8;
		check(encodedA.size() == stateHeaderSize + patchRam.size()
			+ changedSectors * (entryHeaderSize + md::g_uwFlashSectorSize),
			"UW state contains exactly the two changed sectors");

		md::DecodedState decodedA;
		std::vector<uint8_t> restoredA;
		check(md::decodeState(decodedA, encodedA, rom,
			md::MachineModel::Machinedrum, synthLib::StateTypeGlobal),
			"UW state decodes against its ROM");
		check(decodedA.containsFlash && decodedA.patchRam == patchRam,
			"UW decode preserves patch RAM and flash marker");
		check(md::applyFlashOverlay(restoredA, decodedA.flashOverlay, factory),
			"UW sparse overlay applies to its factory baseline");
		check(restoredA == flashA, "patch RAM and flash round-trip byte exactly");

		// Version 3 was briefly published before its header-integrity gap was
		// discovered. Keep those Monday-night project states readable while all new
		// states use version 4 and bind the baseline metadata into the flash CRC.
		auto version3State = encodedA;
		version3State[4] = 0;
		version3State[5] = 3;
		const auto overlayOffset = stateHeaderSize + patchRam.size();
		writeU32(version3State, 48, crc32(version3State.data() + overlayOffset,
			version3State.size() - overlayOffset));
		md::DecodedState decodedVersion3;
		check(md::decodeState(decodedVersion3, version3State, rom,
			md::MachineModel::Machinedrum, synthLib::StateTypeGlobal),
			"briefly published version-3 UW state remains compatible");

		auto flashB = factory;
		flashB[7 * md::g_uwFlashSectorSize + 11] = 0x77;
		std::vector<uint8_t> encodedB;
		md::DecodedState decodedB;
		std::vector<uint8_t> restoredB;
		check(md::encodeStateWithFactoryBaseline(encodedB, patchRam, flashB,
			factory, rom, md::MachineModel::Machinedrum,
			synthLib::StateTypeGlobal)
			&& md::decodeState(decodedB, encodedB, rom,
				md::MachineModel::Machinedrum, synthLib::StateTypeGlobal)
			&& md::applyFlashOverlay(restoredB, decodedB.flashOverlay, factory),
			"second UW instance state round-trips");
		check(restoredB == flashB && restoredB != restoredA,
			"two UW instances retain isolated flash images");

		auto wrongRom = rom;
		wrongRom[123] ^= 1;
		md::DecodedState unchanged;
		unchanged.patchRam = {1, 2, 3};
		check(!md::decodeState(unchanged, encodedA, wrongRom,
			md::MachineModel::Machinedrum, synthLib::StateTypeGlobal),
			"UW state rejects the wrong ROM");
		check(unchanged.patchRam == std::vector<uint8_t>({1, 2, 3}),
			"wrong-ROM rejection leaves decoded output unchanged");
		auto wrongFactory = factory;
		wrongFactory[456] ^= 1;
		const std::vector<uint8_t> applySentinel{4, 5, 6};
		std::vector<uint8_t> unchangedFlash = applySentinel;
		check(!md::applyFlashOverlay(unchangedFlash, decodedA.flashOverlay,
			wrongFactory), "UW state rejects the wrong factory baseline");
		check(unchangedFlash == applySentinel,
			"wrong-factory rejection leaves flash output unchanged");

		auto corrupt = encodedA;
		corrupt.back() ^= 1;
		check(!md::decodeState(unchanged, corrupt, rom,
			md::MachineModel::Machinedrum, synthLib::StateTypeGlobal),
			"UW state rejects corrupt flash CRC data");
		auto corruptBaselineFingerprint = encodedA;
		corruptBaselineFingerprint[28] ^= 1;
		check(!md::decodeState(unchanged, corruptBaselineFingerprint, rom,
			md::MachineModel::Machinedrum, synthLib::StateTypeGlobal),
			"UW state rejects corrupt baseline metadata");
		auto truncated = encodedA;
		truncated.pop_back();
		check(!md::decodeState(unchanged, truncated, rom,
			md::MachineModel::Machinedrum, synthLib::StateTypeGlobal),
			"UW state rejects truncation");
		auto trailing = encodedA;
		trailing.push_back(0);
		check(!md::decodeState(unchanged, trailing, rom,
			md::MachineModel::Machinedrum, synthLib::StateTypeGlobal),
			"UW state rejects trailing bytes");

		// Before a machine-local factory cache exists, every sector must be carried.
		// This records even a factory-populated sector erased back to ROM bytes.
		auto firstRunFlash = factory;
		std::copy_n(rom.begin() + md::g_uwFlashSectorSize,
			md::g_uwFlashSectorSize,
			firstRunFlash.begin() + md::g_uwFlashSectorSize);
		firstRunFlash[9 * md::g_uwFlashSectorSize + 31] = 0x27;
		std::vector<uint8_t> firstRunState;
		md::DecodedState decodedFirstRun;
		std::vector<uint8_t> restoredFirstRun;
		check(md::encodeState(firstRunState, patchRam, firstRunFlash, rom, rom,
			md::MachineModel::Machinedrum, synthLib::StateTypeGlobal),
			"pre-baseline UW fallback state encodes");
		check(firstRunState.size() == stateHeaderSize + patchRam.size()
			+ (md::g_romSize / md::g_uwFlashSectorSize)
				* (entryHeaderSize + md::g_uwFlashSectorSize),
			"pre-baseline fallback contains every flash sector");
		check(md::decodeState(decodedFirstRun, firstRunState, rom,
			md::MachineModel::Machinedrum, synthLib::StateTypeGlobal)
			&& md::applyFlashOverlay(restoredFirstRun,
				decodedFirstRun.flashOverlay, factory),
			"complete fallback decodes without the original baseline");
		check(restoredFirstRun == firstRunFlash,
			"complete fallback preserves a ROM-equal deletion");

		std::vector<uint8_t> legacy;
		md::DecodedState decodedLegacy;
		check(md::encodeState(legacy, patchRam, md::MachineModel::Machinedrum,
			synthLib::StateTypeGlobal)
			&& md::decodeState(decodedLegacy, legacy, rom,
				md::MachineModel::Machinedrum, synthLib::StateTypeGlobal),
			"legacy version-1 Machinedrum state remains compatible");
		check(!decodedLegacy.containsFlash && decodedLegacy.patchRam == patchRam,
			"legacy state changes patch RAM without replacing flash");
	}

	std::vector<uint8_t> makePlusDriveImage(const uint32_t _sector, const uint8_t _value)
	{
		md::PlusDrive drive;
		auto image = drive.copyStorage();
		image[15] = 1;
		image.push_back(static_cast<uint8_t>(_sector >> 24));
		image.push_back(static_cast<uint8_t>(_sector >> 16));
		image.push_back(static_cast<uint8_t>(_sector >> 8));
		image.push_back(static_cast<uint8_t>(_sector));
		image.insert(image.end(), 512, _value);
		return image;
	}

	void testPlusDriveProjectState()
	{
		const auto patchRam = makePatchRam();
		std::vector<uint8_t> rom(md::g_romSize, 0xff);
		for(size_t i = 0; i < rom.size(); i += 4093)
			rom[i] = static_cast<uint8_t>(i >> 8);
		auto factory = rom;
		factory[md::g_uwFlashSectorSize + 7] = 0x61;
		auto flashA = factory;
		flashA[3 * md::g_uwFlashSectorSize + 19] = 0x18;
		flashA.back() = 0x00;

		const auto blankDrive = md::PlusDrive().copyStorage();
		const auto driveA = makePlusDriveImage(7, 0x5a);
		const auto driveB = makePlusDriveImage(9, 0x27);
		check(blankDrive.size() == 16 && md::PlusDrive::validateStorage(blankDrive)
			&& md::PlusDrive::validateStorage(driveA),
			"+Drive fixtures are valid sparse MDPD images");

		constexpr size_t plusDriveHeaderSize = 60;
		constexpr size_t entryHeaderSize = 8;
		constexpr size_t changedSectors = 2;
		const auto flashEntries = changedSectors
			* (entryHeaderSize + md::g_uwFlashSectorSize);
		std::vector<uint8_t> encodedA;
		check(md::encodeStateWithFactoryBaseline(encodedA, patchRam, flashA,
			factory, rom, md::MachineModel::Machinedrum,
			synthLib::StateTypeGlobal, nullptr, driveA), "UW state with +Drive encodes");
		check(encodedA.size() == plusDriveHeaderSize + patchRam.size()
			+ flashEntries + driveA.size() && encodedA[5] == 5,
			"+Drive state is version 5 with an exact appended payload");

		md::DecodedState decodedA;
		std::vector<uint8_t> restoredA;
		check(md::decodeState(decodedA, encodedA, rom,
			md::MachineModel::Machinedrum, synthLib::StateTypeGlobal)
			&& decodedA.containsFlash && decodedA.containsPlusDrive
			&& decodedA.patchRam == patchRam && decodedA.plusDrive == driveA
			&& md::applyFlashOverlay(restoredA, decodedA.flashOverlay, factory)
			&& restoredA == flashA,
			"+Drive state round-trips patch RAM, flash and +Drive byte exactly");

		std::vector<uint8_t> withoutDrive;
		md::DecodedState decodedWithoutDrive;
		check(md::encodeStateWithFactoryBaseline(withoutDrive, patchRam, flashA,
			factory, rom, md::MachineModel::Machinedrum, synthLib::StateTypeGlobal)
			&& withoutDrive[5] == 4 && withoutDrive.size() + 8 + driveA.size()
				== encodedA.size()
			&& md::decodeState(decodedWithoutDrive, withoutDrive, rom,
				md::MachineModel::Machinedrum, synthLib::StateTypeGlobal)
			&& !decodedWithoutDrive.containsPlusDrive,
			"states without +Drive remain version 4 for older release readers");

		std::vector<uint8_t> encodedB;
		md::DecodedState decodedB;
		check(md::encodeStateWithFactoryBaseline(encodedB, patchRam, flashA,
			factory, rom, md::MachineModel::Machinedrum,
			synthLib::StateTypeGlobal, nullptr, driveB)
			&& md::decodeState(decodedB, encodedB, rom,
				md::MachineModel::Machinedrum, synthLib::StateTypeGlobal)
			&& decodedB.plusDrive == driveB && decodedB.plusDrive != decodedA.plusDrive,
			"two project states retain isolated +Drive images");

		std::vector<uint8_t> invalidState;
		check(!md::encodeStateWithFactoryBaseline(invalidState, patchRam, flashA,
			factory, rom, md::MachineModel::Machinedrum, synthLib::StateTypeGlobal,
			nullptr, std::vector<uint8_t>{1, 2, 3}) && invalidState.empty(),
			"invalid +Drive image is rejected by the encoder");

		auto corruptDrive = encodedA;
		corruptDrive.back() ^= 0x01;
		auto corruptHeader = encodedA;
		corruptHeader[52] ^= 0x01;
		auto truncated = encodedA;
		truncated.pop_back();
		md::DecodedState unchanged;
		unchanged.patchRam = {1, 2, 3};
		check(!md::decodeState(unchanged, corruptDrive, rom,
			md::MachineModel::Machinedrum, synthLib::StateTypeGlobal)
			&& !md::decodeState(unchanged, corruptHeader, rom,
				md::MachineModel::Machinedrum, synthLib::StateTypeGlobal)
			&& !md::decodeState(unchanged, truncated, rom,
				md::MachineModel::Machinedrum, synthLib::StateTypeGlobal)
			&& unchanged.patchRam.size() == 3,
			"corrupt, resized or truncated +Drive payloads are rejected");

		// Rewriting the flash fingerprint must still be caught in version 5: the
		// +Drive CRC is separate and must not weaken the version-4 header binding.
		auto corruptBaseline = encodedA;
		corruptBaseline[29] ^= 0x01;
		check(!md::decodeState(unchanged, corruptBaseline, rom,
			md::MachineModel::Machinedrum, synthLib::StateTypeGlobal),
			"version 5 keeps the header-bound flash CRC");

		// Alpha.7/alpha.8 wrote the same 60-byte layout as version 4 with an
		// overlay-only flash CRC. Those projects must still load.
		auto alpha8 = encodedA;
		alpha8[5] = 4;
		const auto overlayOffset = plusDriveHeaderSize + patchRam.size();
		writeU32(alpha8, 48, crc32(alpha8.data() + overlayOffset, flashEntries));
		md::DecodedState decodedAlpha8;
		check(md::decodeState(decodedAlpha8, alpha8, rom,
			md::MachineModel::Machinedrum, synthLib::StateTypeGlobal)
			&& decodedAlpha8.plusDrive == driveA
			&& decodedAlpha8.patchRam == patchRam,
			"alpha.7/alpha.8 +Drive project states remain compatible");

		auto replaced = encodedA;
		md::DecodedState decodedReplacement;
		check(md::replacePlusDriveState(replaced, driveB)
			&& md::decodeState(decodedReplacement, replaced, rom,
				md::MachineModel::Machinedrum, synthLib::StateTypeGlobal)
			&& decodedReplacement.plusDrive == driveB
			&& decodedReplacement.patchRam == decodedA.patchRam
			&& decodedReplacement.flashOverlay.data == decodedA.flashOverlay.data,
			"+Drive replacement changes only the project +Drive payload");
		auto rejected = replaced;
		check(!md::replacePlusDriveState(rejected, {1, 2, 3}) && rejected == replaced,
			"invalid +Drive replacements leave the state unchanged");
		auto upgraded = withoutDrive;
		check(md::replacePlusDriveState(upgraded, driveA) && upgraded == encodedA,
			"adding a +Drive to a version-4 state equals encoding it directly");
		auto version3 = withoutDrive;
		version3[5] = 3;
		check(!md::replacePlusDriveState(version3, driveA),
			"version-3 states are not upgraded in place");

		// A meaningfully populated drive without the documented worst case. The
		// MDPD encoding is exactly 516 bytes per occupied 512-byte sector.
		constexpr uint32_t populatedSectorCount = 16u * 1024u;
		std::vector<uint8_t> populatedDrive{
			'M', 'D', 'P', 'D', 0, 0, 0, 1, 0, 0, 2, 0,
			0, 0, static_cast<uint8_t>(populatedSectorCount >> 8), 0};
		populatedDrive.reserve(16u + static_cast<size_t>(populatedSectorCount) * 516u);
		for(uint32_t sector = 0; sector < populatedSectorCount; ++sector)
		{
			populatedDrive.push_back(static_cast<uint8_t>(sector >> 24));
			populatedDrive.push_back(static_cast<uint8_t>(sector >> 16));
			populatedDrive.push_back(static_cast<uint8_t>(sector >> 8));
			populatedDrive.push_back(static_cast<uint8_t>(sector));
			populatedDrive.insert(populatedDrive.end(), 512, static_cast<uint8_t>(sector % 255));	// never all 0xff: such a sector is erased, and not stored
		}
		md::PlusDrive populated;
		std::vector<uint8_t> populatedState;
		md::DecodedState decodedPopulated;
		check(populated.replaceStorage(populatedDrive)
			&& populated.copyStorage() == populatedDrive
			&& md::encodeStateWithFactoryBaseline(populatedState, patchRam, flashA,
				factory, rom, md::MachineModel::Machinedrum,
				synthLib::StateTypeGlobal, nullptr, populatedDrive)
			&& populatedState.size() == plusDriveHeaderSize + patchRam.size()
				+ flashEntries + populatedDrive.size()
			&& md::decodeState(decodedPopulated, populatedState, rom,
				md::MachineModel::Machinedrum, synthLib::StateTypeGlobal)
			&& decodedPopulated.plusDrive == populatedDrive,
			"8 MiB populated +Drive state is linear and round-trips exactly");

		md::PlusDrive left;
		md::PlusDrive right;
		check(left.replaceStorage(driveA, true) && right.replaceStorage(driveB), "+Drive exchange fixtures install");
		left.exchangeStorage(right);
		check(left.copyStorage() == driveB && right.copyStorage() == driveA
			&& !left.storageDirty() && right.storageDirty(),
			"+Drive exchange swaps storage and persistence generations");

		// A state save shares the drive's pages and serializes them after the device lock is released: what the machine
		// writes meanwhile is not in it, and does not change it.
		md::PlusDrive running;
		check(running.replaceStorage(populatedDrive), "the running drive takes the populated image");
		const auto saved = running.image();
		check(running.replaceStorage(driveB) && saved.serialize() == populatedDrive
			&& running.copyStorage() == driveB, "a snapshot keeps the replaced contents");
		md::PlusDriveImage writing = saved;
		md::PlusDriveImage::Sector sector;
		sector.fill(0x42);
		check(writing.write(5, sector) && !writing.write(5, sector) && writing.write(populatedSectorCount + 200, sector)
			&& writing.sectorCount() == populatedSectorCount + 1 && writing != saved
			&& saved.serialize() == populatedDrive && writing.find(5)[511] == 0x42 && saved.find(5)[511] == 5,
			"writing a sector of a shared page leaves the snapshot alone");
		sector.fill(0xff);
		check(writing.write(5, sector) && !writing.find(5) && !writing.write(5, sector)
			&& writing.sectorCount() == populatedSectorCount && saved.find(5),
			"an erased sector is no longer stored");
	}

	void testMonomachineUserFlashState()
	{
		const auto patchRam = makePatchRam();
		std::vector<uint8_t> userFlash(md::g_mmUserFlashStateSize);
		for(size_t i = 0; i < userFlash.size(); ++i)
			userFlash[i] = static_cast<uint8_t>((i * 37u) ^ (i >> 9));

		std::vector<uint8_t> encoded;
		check(md::encodeState(encoded, patchRam, md::MachineModel::Monomachine,
			synthLib::StateTypeGlobal, userFlash),
			"Monomachine DigiPRO user flash encodes");
		check(encoded.size() == 28 + patchRam.size() + userFlash.size(),
			"Monomachine state has bounded patch-plus-user-flash size");
		md::DecodedState decoded;
		check(md::decodeState(decoded, encoded, {},
			md::MachineModel::Monomachine, synthLib::StateTypeGlobal),
			"Monomachine DigiPRO user flash decodes");
		check(decoded.containsFlash && decoded.patchRam == patchRam
			&& decoded.userFlash == userFlash,
			"Monomachine patch RAM and DigiPRO flash round-trip byte exactly");

		auto corrupt = encoded;
		corrupt.back() ^= 1;
		md::DecodedState unchanged;
		unchanged.patchRam = {1, 2, 3};
		check(!md::decodeState(unchanged, corrupt, {},
			md::MachineModel::Monomachine, synthLib::StateTypeGlobal),
			"Monomachine state rejects corrupt DigiPRO flash");
		check(unchanged.patchRam == std::vector<uint8_t>({1, 2, 3}),
			"corrupt Monomachine state leaves decoded output unchanged");
		check(!md::decodeState(unchanged, encoded, {},
			md::MachineModel::Machinedrum, synthLib::StateTypeGlobal),
			"Monomachine user-flash state rejects the wrong model");

		std::vector<uint8_t> legacy;
		md::DecodedState decodedLegacy;
		check(md::encodeState(legacy, patchRam, md::MachineModel::Monomachine,
			synthLib::StateTypeGlobal)
			&& md::decodeState(decodedLegacy, legacy, {},
				md::MachineModel::Monomachine, synthLib::StateTypeGlobal),
			"legacy version-1 Monomachine state remains compatible");
		check(!decodedLegacy.containsFlash && decodedLegacy.userFlash.empty()
			&& decodedLegacy.patchRam == patchRam,
			"legacy Monomachine state remains patch-only");
	}

	// B-054: a project's sector below the sample area (the OS) that is not the ROM's was damaged: the loader puts
	// the ROM's bytes back there and leaves the sample sectors as the project holds them.
	void testFirmwareSectorsRestored()
	{
		std::vector<uint8_t> rom(md::g_romSize);
		for(size_t i = 0; i < rom.size(); ++i)
			rom[i] = static_cast<uint8_t>((i * 7u) ^ (i >> 11));
		auto flash = rom;
		constexpr size_t os = 6, sample = 0x30;
		flash[os * md::g_uwFlashSectorSize + 100] ^= 0x5a;				// damage in the OS
		flash[sample * md::g_uwFlashSectorSize + 5] ^= 0x33;			// a sample the user recorded
		std::vector<uint8_t> state;
		md::DecodedState decoded;
		check(md::encodeState(state, makePatchRam(), flash, rom, rom, md::MachineModel::Machinedrum,
			synthLib::StateTypeGlobal) && md::decodeState(decoded, state, rom, md::MachineModel::Machinedrum,
			synthLib::StateTypeGlobal), "a state with a damaged OS sector decodes (its CRC is the stored bytes')");
		check(md::restoreFirmwareSectors(decoded.flashOverlay, rom) == 1, "one damaged firmware sector restored");
		std::vector<uint8_t> applied;
		check(md::applyFlashOverlay(applied, decoded.flashOverlay, rom, rom), "the overlay applies");
		auto expected = flash;
		std::copy_n(rom.begin() + os * md::g_uwFlashSectorSize, md::g_uwFlashSectorSize,
			expected.begin() + os * md::g_uwFlashSectorSize);
		check(applied == expected, "the OS sector is the ROM's, the sample sector the project's");
		check(md::restoreFirmwareSectors(decoded.flashOverlay, rom) == 0, "an image whose firmware is the ROM's: nothing to do");
		check(md::g_mdFirmwareFlashEnd == 0x200000 && md::g_mdFirmwareFlashEnd <= 0x2c0000,
			"the firmware's area ends below every sector OS 1.63 writes (0x2c0000-0x7bffff)");
	}

	void testFactoryCache()
	{
		std::vector<uint8_t> rom(md::g_romSize, 0xff);
		rom.front() = 0x12;
		rom.back() = 0x34;
		auto initialized = rom;
		initialized[2 * md::g_uwFlashSectorSize + 9] = 0x56;

		std::vector<uint8_t> cache;
		std::vector<uint8_t> decoded;
		check(md::encodeFactoryFlashCache(cache, initialized, rom),
			"UW factory cache encodes");
		check(cache.size() == 36 + 8 + md::g_uwFlashSectorSize,
			"factory cache contains exactly one sparse sector");
		check(cache.size() < md::g_romSize,
			"factory cache does not copy the complete ROM");
		check(md::decodeFactoryFlashCache(decoded, cache, rom),
			"UW factory cache decodes");
		check(decoded == initialized, "UW factory cache round-trips byte exactly");

		auto wrongRom = rom;
		wrongRom[1234] ^= 1;
		decoded = {1, 2, 3};
		check(!md::decodeFactoryFlashCache(decoded, cache, wrongRom),
			"factory cache rejects the wrong ROM");
		check(decoded == std::vector<uint8_t>({1, 2, 3}),
			"wrong-ROM cache rejection leaves output unchanged");
		auto corrupt = cache;
		corrupt.back() ^= 1;
		check(!md::decodeFactoryFlashCache(decoded, corrupt, rom),
			"factory cache rejects corrupted sector data");
	}

	void testCacheFilePublication()
	{
		const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
		const auto filename = baseLib::filesystem::getCurrentDirectory()
			+ ".md-cache-exclusive-test-" + std::to_string(nonce);
		const std::vector<uint8_t> first{1, 2, 3, 4};
		const std::vector<uint8_t> second{9, 8, 7};
		const std::vector<uint8_t> recovered{5, 6, 7, 8, 9};
		std::vector<uint8_t> readback;
		check(baseLib::filesystem::writeFileExclusive(filename, first),
			"immutable factory cache is created exclusively");
		check(!baseLib::filesystem::writeFileExclusive(filename, second),
			"second exclusive writer cannot replace the cache");
		check(baseLib::filesystem::writeFileAtomic(filename, recovered),
			"invalid cache can be replaced atomically");
		check(baseLib::filesystem::readFile(readback, filename)
			&& readback == recovered,
			"atomic replacement publishes the complete new cache");
		baseLib::filesystem::remove(filename);
	}

	// B-034: the state a save writes under the plug-in's lock (the audio thread waits for it). With the fingerprints
	// md::Hardware holds, the ROM and the factory baseline are not scanned again; the bytes are the same.
	void testKnownFingerprints()
	{
		const auto fnv = [](const std::vector<uint8_t>& _d) { uint64_t r = 14695981039346656037ull; for(const auto b : _d) { r ^= b; r *= 1099511628211ull; } return r; };
		const auto patchRam = makePatchRam();
		std::vector<uint8_t> rom(md::g_romSize, 0xff);
		for(size_t i = 0; i < rom.size(); i += 4093)
			rom[i] = static_cast<uint8_t>(i >> 8);
		auto factory = rom;
		for(size_t i = 0; i < factory.size(); i += 777)
			factory[i] ^= 0x5a;
		auto flash = factory;
		flash[5 * md::g_uwFlashSectorSize + 3] ^= 0x11;
		const md::FlashFingerprints known{fnv(rom), fnv(factory)};
		using clock = std::chrono::steady_clock;
		const auto time = [&](const md::FlashFingerprints* _k, std::vector<uint8_t>& _out)
		{
			double best = 1e9;
			for(int i = 0; i < 5; ++i)
			{
				_out.clear();
				const auto t0 = clock::now();
				const bool ok = md::encodeStateWithFactoryBaseline(_out, patchRam, flash, factory, rom, md::MachineModel::Machinedrum,
					synthLib::StateTypeGlobal, _k);
				best = std::min(best, std::chrono::duration<double, std::milli>(clock::now() - t0).count());
				if(!ok)
					return -1.0;
			}
			return best;
		};
		std::vector<uint8_t> scanned, cached;
		const auto before = time(nullptr, scanned);
		const auto after = time(&known, cached);
		std::printf("  B-034: UW state encode %.2f ms scanning the ROM and the baseline, %.2f ms with the stored fingerprints\n", before, after);
		check(before >= 0 && after >= 0 && scanned == cached, "the stored fingerprints write the same state bytes");
		md::DecodedState decoded;
		check(md::decodeState(decoded, cached, rom, md::MachineModel::Machinedrum, synthLib::StateTypeGlobal), "and it reads back");
	}
}

int main()
{
	std::puts("Machinedrum UW state and cache tests\n");
	testKnownFingerprints();
	testSparseProjectState();
	testPlusDriveProjectState();
	testMonomachineUserFlashState();
	testFirmwareSectorsRestored();
	testFactoryCache();
	testCacheFilePublication();
	std::printf("\n%s (%d failures)\n", g_failures == 0 ? "OK" : "FAILED",
		g_failures);
	return g_failures == 0 ? 0 : 1;
}
