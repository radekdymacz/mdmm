#include "mdromloader.h"

#include "mdfirmware.h"

namespace md
{
	Rom RomLoader::findROM()
	{
		return findROM(MachineModel::Machinedrum);
	}

	Rom RomLoader::findROM(const MachineModel _model)
	{
		const auto files = findFiles(".bin", g_romSize, g_romSize);

		if(files.empty())
			return {};

		// The official image comes first: a custom one beside it runs only where the user chose it
		Rom custom;
		for (const auto& file : files)
		{
			auto rom = Rom(file);
			if(!rom.isValid())
				continue;
			const auto firmware = identifyFirmware(rom.data());
			if(firmware == Firmware::Unknown || modelOf(firmware) != _model)
				continue;
			if(isOfficial(firmware))
				return rom;
			if(!custom.isValid())
				custom = std::move(rom);
		}
		return custom;
	}

	bool RomLoader::isSupportedImage(const size_t _size,
		const uint64_t _fingerprint, const MachineModel _model)
	{
		if(_size != g_romSize)
			return false;
		return _model == MachineModel::Monomachine
			? _fingerprint == g_mmOs132bFingerprint
			: _fingerprint == g_mdOs163Fingerprint;
	}

	bool RomLoader::isRomForModel(const std::vector<uint8_t>& _data,
		const MachineModel _model)
	{
		const auto firmware = identifyFirmware(_data);
		return firmware != Firmware::Unknown && modelOf(firmware) == _model;
	}
}
