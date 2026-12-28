#pragma once

#include "mdtypes.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace md
{
	// The firmware versions the machines run. The two official images are known by the fingerprint of the whole
	// 8 MiB. A custom version is known by its two parts: the official boot loader and the OS as its author's update
	// file installs it. The flash above the OS is the user's own (the factory samples and patterns of their official
	// image), so it is no part of the identity.
	enum class Firmware : uint8_t
	{
		Unknown,
		MdOs163,		// Machinedrum OS 1.63
		MmOs132b,		// Monomachine OS 1.32B
		MdX14,			// Machinedrum OS X.14 (MDX, github.com/jmamma/MDX)
		MmEm26910,		// Monomachine OS 1.32B with em's changes, 26910 (github.com/emuyia/ems-monomachine-firmware)
	};

	constexpr uint64_t g_fnvStart = 14695981039346656037ull;

	inline uint64_t fnv1a(const uint8_t* _data, const size_t _size, uint64_t _hash = g_fnvStart)
	{
		for(size_t i = 0; i < _size; ++i)
			_hash = (_hash ^ _data[i]) * 1099511628211ull;
		return _hash;
	}

	// The layout of a flash image: the boot loader, then the space of the OS update, then everything else
	constexpr uint32_t g_osFlashBegin = 0x4000;
	constexpr uint32_t g_osFlashEnd = 0x100000;

	constexpr uint64_t g_mdBootLoaderFingerprint = 0x17b4e9af660cd177ull;	// of OS 1.63, and what X.14 itself installs
	constexpr uint64_t g_mmBootLoaderFingerprint = 0x6ddfe20a3c9c1517ull;	// of OS 1.32B, which em's OS leaves as it is

	// X.14 keeps the tracks' TONAL of the 64 stored kits, the kit that plays and its undo copy here in the patch RAM: a
	// big-endian word each, bit t is track t. OS 1.63 does not use them for a kit: its kits have no TONAL.
	constexpr uint32_t g_x14TonalMasks = 0x7253a;
	constexpr uint32_t g_x14PlayingTonalMasks = g_x14TonalMasks + 2 * 64;
	constexpr uint32_t g_x14TonalMasksEnd = g_x14PlayingTonalMasks + 2 * 2;

	// em's OS keeps its own data where OS 1.32B has the songs 13-24
	constexpr uint32_t g_mmEmSongs = 12;

	// A custom OS: the bytes its update file holds, which sit in the flash from g_osFlashBegin
	struct CustomOs
	{
		Firmware firmware;
		MachineModel model;
		uint32_t size;
		uint64_t fingerprint;
	};

	constexpr CustomOs g_customOs[] =
	{
		{Firmware::MdX14, MachineModel::Machinedrum, 0xf54a6, 0xb442c26deeeae539ull},
		{Firmware::MmEm26910, MachineModel::Monomachine, 0x82df9, 0x30b03117c93ed5dbull},
	};

	constexpr const char* firmwareName(const Firmware _firmware)
	{
		switch(_firmware)
		{
		case Firmware::MdOs163:		return "Machinedrum OS 1.63";
		case Firmware::MmOs132b:	return "Monomachine OS 1.32B";
		case Firmware::MdX14:		return "Machinedrum OS X.14";
		case Firmware::MmEm26910:	return "Monomachine OS em 26910";
		case Firmware::Unknown:		break;
		}
		return "";
	}

	constexpr bool isOfficial(const Firmware _firmware)
	{
		return _firmware == Firmware::MdOs163 || _firmware == Firmware::MmOs132b;
	}

	// What the editor and the speed-ups know of OS 1.63's memory and DSP programs holds for this firmware. X.14 keeps
	// 1.63's DSP programs but for one word of the producer's, and its variables where 1.63 has them.
	constexpr bool isLikeMdOs163(const Firmware _firmware)
	{
		return _firmware == Firmware::MdOs163 || _firmware == Firmware::MdX14;
	}

	// The same for OS 1.32B. em's OS is changed in place and keeps the DSP programs.
	constexpr bool isLikeMmOs132b(const Firmware _firmware)
	{
		return _firmware == Firmware::MmOs132b || _firmware == Firmware::MmEm26910;
	}

	constexpr MachineModel modelOf(const Firmware _firmware)
	{
		return isLikeMmOs132b(_firmware) ? MachineModel::Monomachine : MachineModel::Machinedrum;
	}

	// A custom OS reads the memory and the projects of the official OS it is installed on; not the other way round
	constexpr bool readsMemoryOf(const Firmware _firmware, const Firmware _of)
	{
		return _firmware == _of || (_firmware != Firmware::Unknown && !isOfficial(_firmware) && isOfficial(_of)
			&& modelOf(_firmware) == modelOf(_of));
	}

	// The firmware of a whole flash image; _imageFingerprint is fnv1a of all of it
	inline Firmware identifyFirmware(const std::vector<uint8_t>& _image, const uint64_t _imageFingerprint)
	{
		if(_image.size() != g_romSize)
			return Firmware::Unknown;
		if(_imageFingerprint == g_mdOs163Fingerprint)
			return Firmware::MdOs163;
		if(_imageFingerprint == g_mmOs132bFingerprint)
			return Firmware::MmOs132b;
		for(const auto& os : g_customOs)
		{
			if(fnv1a(_image.data() + g_osFlashBegin, os.size) == os.fingerprint
				&& fnv1a(_image.data(), g_osFlashBegin)
					== (os.model == MachineModel::Monomachine ? g_mmBootLoaderFingerprint : g_mdBootLoaderFingerprint))
				return os.firmware;
		}
		return Firmware::Unknown;
	}

	inline Firmware identifyFirmware(const std::vector<uint8_t>& _image)
	{
		return identifyFirmware(_image, fnv1a(_image.data(), _image.size()));
	}
}
