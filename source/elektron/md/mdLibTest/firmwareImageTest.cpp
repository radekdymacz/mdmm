#include "mdLib/mdfirmware.h"
#include "mdLib/mdosupdate.h"
#include "mdLib/mdplusdrive.h"
#include "mdLib/mdromloader.h"
#include "mdLib/mdstate.h"
#include "mdLib/mdtypes.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

namespace
{
	constexpr uint32_t g_canonicalRomSize = 0x800000;
	constexpr uint64_t g_canonicalMd163Fnv1a = 0x33b7c1a9e29f43fdull;
	constexpr uint64_t g_canonicalMm132bFnv1a = 0xe1c1b461b6d0f21bull;

	bool check(const bool _condition, const std::string& _message)
	{
		if(_condition)
			return true;
		std::cerr << "FAIL: " << _message << '\n';
		return false;
	}

	bool testStrictSupportedImages()
	{
		using md::MachineModel;
		if(!check(md::RomLoader::isSupportedImage(g_canonicalRomSize,
				g_canonicalMd163Fnv1a, MachineModel::Machinedrum),
			"Machinedrum 1.63 fingerprint was rejected")
			|| !check(md::RomLoader::isSupportedImage(g_canonicalRomSize,
				g_canonicalMm132bFnv1a, MachineModel::Monomachine),
				"Monomachine 1.32b fingerprint was rejected")
			|| !check(!md::RomLoader::isSupportedImage(g_canonicalRomSize - 1u,
				g_canonicalMm132bFnv1a, MachineModel::Monomachine),
				"incomplete Monomachine image was accepted")
			|| !check(!md::RomLoader::isSupportedImage(g_canonicalRomSize + 1u,
				g_canonicalMd163Fnv1a, MachineModel::Machinedrum),
				"oversized Machinedrum image was accepted")
			|| !check(!md::RomLoader::isSupportedImage(g_canonicalRomSize,
				g_canonicalMm132bFnv1a, MachineModel::Machinedrum),
				"Monomachine image was accepted for Machinedrum")
			|| !check(!md::RomLoader::isSupportedImage(g_canonicalRomSize,
				g_canonicalMd163Fnv1a, MachineModel::Monomachine),
				"Machinedrum image was accepted for Monomachine"))
			return false;

		std::vector<uint8_t> unsupported(g_canonicalRomSize, 0xff);
		return check(!md::RomLoader::isRomForModel(
				unsupported, MachineModel::Machinedrum),
			"unsupported complete Machinedrum image was accepted")
			&& check(!md::RomLoader::isRomForModel(
				unsupported, MachineModel::Monomachine),
			"unsupported complete Monomachine image was accepted");
	}

	using Bytes = std::vector<uint8_t>;

	void putNibbles(Bytes& _out, const uint32_t _value, const int _count)
	{
		for(int i = _count - 1; i >= 0; --i)
			_out.push_back(static_cast<uint8_t>(_value >> (4 * i) & 0x0f));
	}

	// An OS update file as Elektron's are, holding _os: packets of 64 bytes, an empty one, then the length mark
	Bytes updateFile(Bytes _os, const uint8_t _device = 0x02)
	{
		const auto length = static_cast<uint32_t>(_os.size());
		if(_os.size() % 2)
			_os.push_back(0);
		Bytes file;
		for(size_t at = 0; at < _os.size(); at += 64)
		{
			const auto address = static_cast<uint32_t>(0x4000 + at);
			const auto end = std::min(at + 64, _os.size());
			uint32_t sum = (address >> 16 & 0x0f) + (address >> 12 & 0x0f) * 16 + (address >> 8 & 0x0f) + ((address >> 4 & 0x0c) << 4);
			Bytes payload;
			for(size_t i = at; i < end; i += 2)
			{
				const auto word = static_cast<uint16_t>(_os[i] << 8 | _os[i + 1]);
				payload.insert(payload.end(), {static_cast<uint8_t>(word >> 14), static_cast<uint8_t>(word >> 7 & 0x7f), static_cast<uint8_t>(word & 0x7f)});
				sum += _os[i] + _os[i + 1];
			}
			file.insert(file.end(), {0xf0, 0x00, 0x20, 0x3c, _device, 0x00, 0x7e});
			putNibbles(file, sum & 0xff, 2);
			putNibbles(file, address, 6);
			file.insert(file.end(), payload.begin(), payload.end());
			file.push_back(0xf7);
		}
		file.insert(file.end(), {0xf0, 0x00, 0x20, 0x3c, _device, 0x00, 0x7e, 0xf7, 0xf0, 0x00, 0x20, 0x3c, _device, 0x00, 0x7f});
		putNibbles(file, length, 6);
		file.push_back(0xf7);
		return file;
	}

	bool testOsUpdate()
	{
		namespace up = md::osUpdate;
		Bytes os(1001);
		for(size_t i = 0; i < os.size(); ++i)
			os[i] = static_cast<uint8_t>(i * 73 + (i >> 8));
		const auto file = updateFile(os);

		up::Update update;
		std::string error;
		const bool decoded = up::decode(update, file, error);
		if(!check(up::isUpdate(file) && decoded && update.os == os && update.model == md::MachineModel::Machinedrum,
				"an OS update was not read back: " + error)
			|| !check(up::decode(update, updateFile(os, 0x03), error) && update.model == md::MachineModel::Monomachine,
				"a Monomachine OS update was not read back")
			|| !check(up::identify(update) == md::Firmware::Unknown, "an unknown OS was taken for a known one"))
			return false;

		const auto refused = [&](Bytes _file, const std::string& _what)
		{
			update.os.clear();
			return check(!up::decode(update, _file, error) && update.os.empty() && !error.empty(), _what + " was accepted");
		};
		constexpr size_t packet = 1 + 6 + 8 + 96 + 1;	// a whole packet of the file above
		auto flipped = file;
		flipped[40] ^= 0x01;
		auto missing = file;
		missing.erase(missing.begin() + packet, missing.begin() + 2 * packet);
		auto noEnd = file;
		noEnd.resize(noEnd.size() - 14);
		auto cut = file;
		cut.resize(cut.size() / 2);
		auto twice = file;
		twice.insert(twice.end(), file.begin(), file.end());
		const Bytes kitRequest{0xf0, 0x00, 0x20, 0x3c, 0x02, 0x00, 0x53, 0x00, 0xf7};
		Bytes tooLarge(md::g_osFlashEnd - md::g_osFlashBegin + 64);
		if(!refused(flipped, "an update with a wrong byte") || !refused(missing, "an update without one packet")
			|| !refused(noEnd, "an update without its length mark") || !refused(cut, "half an update")
			|| !refused(twice, "two updates in a file") || !refused(updateFile(tooLarge), "an update larger than its space")
			|| !refused(kitRequest, "a kit request") || !refused({}, "an empty file")
			|| !check(!up::isUpdate(kitRequest) && !up::isUpdate({}) && !up::isUpdate({0xf0}), "other SysEx was taken for an update"))
			return false;

		// not on an image that is not the official one
		Bytes image;
		update.os = os;
		return check(!up::install(image, Bytes(g_canonicalRomSize, 0xff), update, error) && image.empty(),
			"an unknown OS was installed on an unknown image");
	}

	Bytes read(const char* _path)
	{
		std::ifstream file(_path, std::ios::binary);
		return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
	}

	// The smallest +Drive payload a project takes: a header and no pages
	Bytes plusDrivePayload()
	{
		return md::PlusDriveImage().serialize();
	}

	// A project saved by X.14, with a +Drive or without, is refused by OS 1.63, and one of OS 1.63 is taken by X.14
	bool testProjectsAcross(const Bytes& _official, const Bytes& _x14)
	{
		constexpr auto model = md::MachineModel::Machinedrum;
		constexpr auto type = synthLib::StateTypeGlobal;
		const Bytes patchRam(md::g_patchRamStateSize, 0x35);
		const auto drive = plusDrivePayload();
		for(const auto& plusDrive : {Bytes{}, drive})
		{
			const std::string with = plusDrive.empty() ? "" : " with a +Drive";
			const auto save = [&](Bytes& _state, const Bytes& _rom)
			{
				auto flash = _rom;
				flash[0x300000] ^= 0x18;
				return md::encodeStateWithFactoryBaseline(_state, patchRam, flash, _rom, _rom, model, type, nullptr, plusDrive);
			};
			Bytes own, project;
			md::DecodedState read;
			if(!check(save(own, _x14) && md::decodeState(read, own, _x14, model, type) && !read.flashOverlay.migrated
					&& read.plusDrive == plusDrive, "X.14 did not read its own project" + with)
				|| !check(!md::decodeState(read, own, _official, model, type), "OS 1.63 took a project of X.14" + with)
				|| !check(save(project, _official) && md::decodeState(read, project, _official, model, type)
					&& !read.flashOverlay.migrated && read.plusDrive == plusDrive, "OS 1.63 did not read its own project" + with)
				|| !check(md::decodeState(read, project, _x14, model, type) && read.flashOverlay.migrated
					&& read.plusDrive == plusDrive, "X.14 refused a project of OS 1.63" + with))
				return false;
		}
		return true;
	}

	// The user's own files: X.14's update (GEARMULATOR_MDX_UPDATE_SYX) and the official image it goes on
	bool testX14()
	{
		namespace up = md::osUpdate;
		const auto* const path = std::getenv("GEARMULATOR_MDX_UPDATE_SYX");
		if(!path)
		{
			std::cout << "skip: GEARMULATOR_MDX_UPDATE_SYX is not set\n";
			return true;
		}
		up::Update update;
		std::string error;
		const bool known = up::decode(update, read(path), error) && up::identify(update) == md::Firmware::MdX14;
		if(!check(known, "X.14's update was not recognised: " + error))
			return false;
		const auto* const romPath = std::getenv("GEARMULATOR_MD_FIRMWARE_BIN");
		const auto official = romPath ? read(romPath) : Bytes{};
		if(md::identifyFirmware(official) != md::Firmware::MdOs163)
		{
			std::cout << "skip: GEARMULATOR_MD_FIRMWARE_BIN is not OS 1.63: nothing to install X.14 on\n";
			return true;
		}
		Bytes image;
		const bool installed = up::install(image, official, update, error);
		if(!check(installed, "X.14 was not installed: " + error)
			|| !check(md::RomLoader::isRomForModel(image, md::MachineModel::Machinedrum)
				&& !md::RomLoader::isRomForModel(image, md::MachineModel::Monomachine), "the image with X.14 is not the Machinedrum's")
			|| !testProjectsAcross(official, image)
			|| !check(std::equal(image.begin(), image.begin() + md::g_osFlashBegin, official.begin())
				&& std::equal(image.begin() + md::g_osFlashEnd, image.end(), official.begin() + md::g_osFlashEnd),
				"X.14 changed the boot loader or the flash above the OS"))
			return false;
		if(const auto* const out = std::getenv("GEARMULATOR_MDX_IMAGE_OUT"))	// for the other firmware tests
			std::ofstream(out, std::ios::binary).write(reinterpret_cast<const char*>(image.data()), static_cast<std::streamsize>(image.size()));
		image[md::g_osFlashBegin + 1000] ^= 1;
		return check(!md::RomLoader::isRomForModel(image, md::MachineModel::Machinedrum), "a damaged X.14 was accepted");
	}

	// A project of OS 1.63 opened on X.14 (GEARMULATOR_MD_FIRMWARE_BIN is an image with X.14)
	bool testProjectOfOs163()
	{
		const auto* const path = std::getenv("GEARMULATOR_MD_FIRMWARE_BIN");
		const auto x14 = path ? read(path) : Bytes{};
		if(md::identifyFirmware(x14) != md::Firmware::MdX14)
		{
			std::cout << "skip: GEARMULATOR_MD_FIRMWARE_BIN is not X.14: no project to move\n";
			return true;
		}
		constexpr auto model = md::MachineModel::Machinedrum;
		constexpr auto type = synthLib::StateTypeGlobal;
		constexpr size_t romField = 20, baselineField = 28;
		const auto field = [](const Bytes& _state, const size_t _at)
		{
			uint64_t v = 0;
			for(size_t i = 0; i < 8; ++i)
				v = v << 8 | _state[_at + i];
			return v;
		};
		const Bytes patchRam(md::g_patchRamStateSize, 0x35);
		auto factory = x14;
		factory[0x200000] ^= 0x55;
		auto flash = factory;
		flash[0x300000] ^= 0x18;
		Bytes own;
		md::DecodedState decoded;
		if(!check(md::encodeStateWithFactoryBaseline(own, patchRam, flash, factory, x14, model, type)
				&& md::decodeState(decoded, own, x14, model, type) && !decoded.flashOverlay.migrated, "X.14's own state was not read"))
			return false;

		// the header OS 1.63 writes, with the factory flash it made
		constexpr uint64_t factory163 = 0x1234567890abcdefull;
		auto overlay = decoded.flashOverlay;
		overlay.baselineFingerprint = factory163;
		overlay.migrated = true;
		// the kits of OS 1.63 have no TONAL: X.14 starts with none set
		auto onX14 = patchRam;
		std::fill(onX14.begin() + md::g_x14TonalMasks, onX14.begin() + md::g_x14TonalMasksEnd, uint8_t{0});
		Bytes project;
		md::DecodedState moved;
		Bytes restored;
		if(!check(md::encodeState(project, patchRam, overlay, x14, model, type)
				&& field(project, romField) == md::g_mdOs163Fingerprint && field(project, baselineField) == factory163,
				"a project not moved yet does not keep OS 1.63's marks")
			|| !check(md::decodeState(moved, project, x14, model, type) && moved.flashOverlay.migrated && moved.patchRam == onX14,
				"X.14 refused a project of OS 1.63")
			|| !check(md::applyFlashOverlay(restored, moved.flashOverlay, factory, x14) && restored == flash, "the project's samples were lost"))
			return false;

		// the same project with a +Drive: X.14 has no use for the drive, but keeps it, and OS 1.63's marks with it
		auto withDrive = project;
		const auto drive = plusDrivePayload();
		Bytes again;
		if(!check(md::replacePlusDriveState(withDrive, drive) && field(withDrive, romField) == md::g_mdOs163Fingerprint,
				"the project did not take a +Drive")
			|| !check(md::decodeState(moved, withDrive, x14, model, type) && moved.flashOverlay.migrated && moved.containsPlusDrive
				&& moved.plusDrive == drive, "X.14 refused a project of OS 1.63 with a +Drive")
			|| !check(md::encodeState(again, patchRam, moved.flashOverlay, x14, model, type, nullptr, moved.plusDrive)
				&& field(again, romField) == md::g_mdOs163Fingerprint && field(again, baselineField) == factory163
				&& md::decodeState(moved, again, x14, model, type) && moved.plusDrive == drive,
				"X.14 did not save the +Drive with the project"))
			return false;
		withDrive[romField] ^= 1;
		if(!check(!md::decodeState(moved, withDrive, x14, model, type), "X.14 took a project with a +Drive of an unknown OS"))
			return false;
		project[romField] ^= 1;
		return check(!md::decodeState(moved, project, x14, model, type), "X.14 took a project of an unknown OS");
	}
}

int main()
{
	if(!testStrictSupportedImages() || !testOsUpdate() || !testX14() || !testProjectOfOs163())
		return 1;
	std::cout << "MD/MM firmware image validation: PASS\n";
	return 0;
}
