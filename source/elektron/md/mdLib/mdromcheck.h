#pragma once

#include "mdfirmware.h"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace md
{
	// P7: what a user's firmware file is, before the editor copies it into its ROM folder. Pure: bytes in,
	// a verdict out. Accepted images are named by their fingerprints (mdfirmware.h, and mdtypes.h: the FNV-1a
	// identifiers and the SHA-1 digests beside them), never by their contents.
	struct RomCheck
	{
		bool ok = false;
		Firmware firmware = Firmware::Unknown;
		std::string text;	// "✓ Machinedrum OS 1.63 found", or why not
	};

	inline uint64_t romFingerprint(const std::vector<uint8_t>& _data)
	{
		return fnv1a(_data.data(), _data.size());
	}

	// The official firmware of a machine
	inline const char* firmwareName(const MachineModel _model)
	{
		return _model == MachineModel::Monomachine ? "Monomachine OS 1.32B" : "Machinedrum OS 1.63";
	}

	inline RomCheck checkRom(const std::vector<uint8_t>& _data, const MachineModel _want)
	{
		const std::string want = firmwareName(_want);
		if(_data.size() != g_romSize)
		{
			char mb[32];
			std::snprintf(mb, sizeof(mb), "%.2f", static_cast<double>(_data.size()) / (1024.0 * 1024.0));
			return {false, Firmware::Unknown, "This file is " + std::string(mb) + " MiB. The " + want + " image is exactly 8 MiB."};
		}
		const auto f = identifyFirmware(_data);
		if(f != Firmware::Unknown && modelOf(f) == _want)
			return {true, f, std::string("\xE2\x9C\x93 ") + firmwareName(f) + " found"};
		if(f != Firmware::Unknown)
			return {false, f, std::string("This is the ") + firmwareName(f) + " firmware. This editor needs the " + want + " image."};
		return {false, f, "This 8 MiB image is not the " + want + " the editor knows (another OS version, or a damaged dump)."};
	}
}
