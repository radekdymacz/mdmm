#pragma once

#include "mdfirmware.h"

#include <cstdint>
#include <string>
#include <vector>

namespace md::osUpdate
{
	// An Elektron OS update as its SysEx file carries it (the Machinedrum's and the Monomachine's format): the bytes
	// the machine writes into its flash from g_osFlashBegin.
	struct Update
	{
		MachineModel model = MachineModel::Machinedrum;
		std::vector<uint8_t> os;
	};

	// True for a file that starts as an OS update does, whole or not; other SysEx (kits, patterns, samples) is not one
	bool isUpdate(const std::vector<uint8_t>& _sysex);

	// Reads the update out of the file. Every packet's order and checksum and the file's length mark are checked.
	bool decode(Update& _update, const std::vector<uint8_t>& _sysex, std::string& _error);

	// The version the update installs: one the editor knows (g_customOs), else Unknown
	Firmware identify(const Update& _update);

	// What the machine's flash holds once the update is installed on a machine that ran _official, the user's own
	// official image. False if that image is not the official one, or the update is not one the editor knows.
	bool install(std::vector<uint8_t>& _image, const std::vector<uint8_t>& _official, const Update& _update, std::string& _error);
}
