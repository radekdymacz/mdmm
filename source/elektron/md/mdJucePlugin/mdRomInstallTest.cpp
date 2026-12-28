// P7: the ROM install validator (mdRomInstall, md::checkRom): wrong size, not a .bin, a .zip without a .bin,
// an unknown 8 MiB image, the other machine's firmware, and a copy that never overwrites. With the real
// firmware images (the user's own, only when GEARMULATOR_MD_FIRMWARE_BIN / GEARMULATOR_MM_FIRMWARE_BIN are
// set) also the accepted case; they are read in place, never copied into the repository.
#include "mdRomInstall.h"

#include "mdLib/mdromcheck.h"

#include <cstdio>
#include <cstdlib>

namespace
{
	int g_failures = 0;
	void check(const bool _ok, const std::string& _what, const std::string& _text = {})
	{
		std::printf("  %s %s%s\n", _ok ? "ok  " : "FAIL", _what.c_str(), _text.empty() ? "" : (": " + _text).c_str());
		if(!_ok) ++g_failures;
	}
	bool has(const std::string& _s, const char* _part) { return _s.find(_part) != std::string::npos; }

	juce::File zipWith(const juce::File& _dir, const juce::String& _name, const juce::String& _entry, const juce::MemoryBlock& _data)
	{
		juce::ZipFile::Builder b;
		b.addEntry(new juce::MemoryInputStream(_data, true), 0, _entry, juce::Time::getCurrentTime());
		auto f = _dir.getChildFile(_name);
		f.deleteFile();
		juce::FileOutputStream out(f);
		b.writeToStream(out, nullptr);
		return f;
	}

	// OS X.14's public update (GEARMULATOR_MDX_UPDATE_SYX, read in place): refused without the user's own OS 1.63, and
	// installed on it when GEARMULATOR_MD_FIRMWARE_BIN is that image. _data is SysEx that is no OS update.
	void osUpdateFile(const juce::File& _dir, const juce::File& _data)
	{
		using md::MachineModel;
		check(!mdJucePlugin::holdsOsUpdate(_data), "the machine's own SysEx is no OS update");
		const char* path = std::getenv("GEARMULATOR_MDX_UPDATE_SYX");
		if(!path || !juce::File(path).existsAsFile())
		{
			std::printf("  skip GEARMULATOR_MDX_UPDATE_SYX not set: installing an OS update is not checked\n");
			return;
		}
		_dir.createDirectory();
		juce::MemoryBlock bytes;
		juce::File(path).loadFileAsData(bytes);
		const auto update = _dir.getChildFile("my download.syx");
		update.replaceWithData(bytes.getData(), bytes.getSize());
		const auto zipped = zipWith(_dir, "update.zip", "inside/update.syx", bytes);
		const auto roms = _dir.getChildFile("roms");
		const auto images = [&] { return mdJucePlugin::romsInFolder(MachineModel::Machinedrum, roms).size(); };
		check(mdJucePlugin::holdsOsUpdate(update) && mdJucePlugin::holdsOsUpdate(zipped), "the OS update is known, also in a .zip");

		for(const auto& f : {update, zipped})
		{
			auto r = mdJucePlugin::installRom(f, MachineModel::Machinedrum, roms);
			check(!r.ok && has(r.text, "OS 1.63"), "without OS 1.63 in the ROM folder it says to load that first", r.text);
			r = mdJucePlugin::installRom(f, MachineModel::Monomachine, roms);
			check(!r.ok && has(r.text, "for the Machinedrum"), "the Monomachine editor refuses it", r.text);
		}
		juce::MemoryBlock cut(bytes.getData(), bytes.getSize() / 2);
		const auto half = _dir.getChildFile("half.syx");
		half.replaceWithData(cut.getData(), cut.getSize());
		auto r = mdJucePlugin::installRom(half, MachineModel::Machinedrum, roms);
		check(!r.ok && images() == 0, "half an update is refused", r.text);

		const char* rom = std::getenv("GEARMULATOR_MD_FIRMWARE_BIN");
		juce::MemoryBlock official;
		if(!rom || !juce::File(rom).loadFileAsData(official) || official.getSize() != md::g_romSize
			|| md::identifyFirmware({static_cast<const uint8_t*>(official.getData()), static_cast<const uint8_t*>(official.getData()) + official.getSize()}) != md::Firmware::MdOs163)
		{
			std::printf("  skip GEARMULATOR_MD_FIRMWARE_BIN is not OS 1.63: the accepted update is not checked\n");
			return;
		}
		r = mdJucePlugin::installRom(juce::File(rom), MachineModel::Machinedrum, roms);
		check(r.ok, "OS 1.63 is installed", r.text);
		const auto first = r.installed;
		r = mdJucePlugin::installRom(update, MachineModel::Machinedrum, roms);
		check(r.ok && r.installed != first && has(r.installed.getFileName().toStdString(), "X.14") && images() == 2, "X.14 joins it as a second image", r.text);
		const auto x14 = r.installed;
		juce::MemoryBlock kept, made;
		first.loadFileAsData(kept);
		x14.loadFileAsData(made);
		check(kept == official, "the user's own image is unchanged");
		check(made.getSize() == md::g_romSize && md::identifyFirmware({static_cast<const uint8_t*>(made.getData()), static_cast<const uint8_t*>(made.getData()) + made.getSize()}) == md::Firmware::MdX14,
			"the new image is X.14");
		r = mdJucePlugin::installRom(zipped, MachineModel::Machinedrum, roms);
		check(r.ok && r.installed == x14 && images() == 2, "installing it again adds nothing", r.text);
	}
}

// em's Monomachine firmware (GEARMULATOR_MM_EM_PATCH, the published .zip, read in place): refused without the user's own
// OS 1.32B, and made from it when GEARMULATOR_MM_FIRMWARE_BIN is that image.
namespace
{
	void firmwarePatchFile(const juce::File& _dir)
	{
		using md::MachineModel;
		_dir.createDirectory();
		const auto roms = _dir.getChildFile("roms");
		const auto unknown = zipWith(_dir, "unknown.zip", "recipe.json", juce::MemoryBlock("{}", 2));
		auto r = mdJucePlugin::installRom(unknown, MachineModel::Monomachine, roms);
		check(!r.ok && has(r.text, "does not know this firmware patch") && has(r.text, "26910"), "an unknown patch is refused, with the ones it knows", r.text);
		const char* path = std::getenv("GEARMULATOR_MM_EM_PATCH");
		if(!path || !juce::File(path).existsAsFile())
		{
			std::printf("  skip GEARMULATOR_MM_EM_PATCH not set: em's firmware patch is not checked\n");
			return;
		}
		const juce::File patch(path);
		r = mdJucePlugin::installRom(patch, MachineModel::Machinedrum, roms);
		check(!r.ok && has(r.text, "for the Monomachine"), "the Machinedrum editor refuses it", r.text);
		r = mdJucePlugin::installRom(patch, MachineModel::Monomachine, roms);
		check(!r.ok && has(r.text, "OS 1.32B") && mdJucePlugin::romsInFolder(MachineModel::Monomachine, roms).empty(), "without OS 1.32B it says to load that first", r.text);

		const char* rom = std::getenv("GEARMULATOR_MM_FIRMWARE_BIN");
		juce::MemoryBlock official;
		if(!rom || !juce::File(rom).loadFileAsData(official) || official.getSize() != md::g_romSize
			|| md::identifyFirmware({static_cast<const uint8_t*>(official.getData()), static_cast<const uint8_t*>(official.getData()) + official.getSize()}) != md::Firmware::MmOs132b)
		{
			std::printf("  skip GEARMULATOR_MM_FIRMWARE_BIN is not OS 1.32B: the accepted patch is not checked\n");
			return;
		}
		r = mdJucePlugin::installRom(juce::File(rom), MachineModel::Monomachine, roms);
		check(r.ok, "OS 1.32B is installed", r.text);
		const auto first = r.installed;
		r = mdJucePlugin::installRom(patch, MachineModel::Monomachine, roms);
		check(r.ok && r.installed != first && has(r.installed.getFileName().toStdString(), "em 26910"), "em's OS joins it as a second image", r.text);
		const auto made = r.installed;
		juce::MemoryBlock kept;
		first.loadFileAsData(kept);
		check(kept == official, "the user's own image is unchanged");
		r = mdJucePlugin::installRom(patch, MachineModel::Monomachine, roms);
		check(r.ok && r.installed == made && mdJucePlugin::romsInFolder(MachineModel::Monomachine, roms).size() == 2, "installing it again adds nothing", r.text);
	}
}

int main()
{
	using md::MachineModel;
	const auto dir = juce::File::createTempFile("mdRomInstallTest");
	dir.createDirectory();
	const auto roms = dir.getChildFile("roms");

	auto small = dir.getChildFile("small.bin");
	small.replaceWithData("abc", 3);
	auto r = mdJucePlugin::installRom(small, MachineModel::Machinedrum, roms);
	check(!r.ok && has(r.text, "exactly 8 MiB"), "a file of the wrong size is refused", r.text);

	auto txt = dir.getChildFile("notes.txt");
	txt.replaceWithText("hello");
	r = mdJucePlugin::installRom(txt, MachineModel::Machinedrum, roms);
	check(!r.ok && has(r.text, ".bin"), "a file that is not a .bin or .zip is refused", r.text);

	juce::MemoryBlock text("readme", 6);
	auto noBin = zipWith(dir, "nobin.zip", "readme.txt", text);
	r = mdJucePlugin::installRom(noBin, MachineModel::Machinedrum, roms);
	check(!r.ok && has(r.text, "holds no .bin"), "a .zip without a .bin is refused", r.text);

	// a SysEx file chosen where the ROM goes: said so, with where SysEx goes instead
	juce::MemoryBlock sysex("\xF0\x00\x20\x3C\x02\x00\xF7", 7);
	auto syx = dir.getChildFile("backup.syx");
	syx.replaceWithData(sysex.getData(), sysex.getSize());
	r = mdJucePlugin::installRom(syx, MachineModel::Machinedrum, roms);
	check(!r.ok && has(r.text, "This is a SysEx file, not the ROM image"), "a .syx is refused as SysEx, not the ROM", r.text);
	auto syxZip = zipWith(dir, "backup.zip", "backup/kits.syx", sysex);
	r = mdJucePlugin::installRom(syxZip, MachineModel::Monomachine, roms);
	check(!r.ok && has(r.text, "This is a SysEx file, not the ROM image"), "and so is a .zip holding .syx files and no ROM", r.text);

	juce::MemoryBlock zeros(md::g_romSize, true);
	auto unknown = zipWith(dir, "unknown.zip", "unknown.bin", zeros);
	r = mdJucePlugin::installRom(unknown, MachineModel::Machinedrum, roms);
	check(!r.ok && has(r.text, "not the Machinedrum OS 1.63"), "an unknown 8 MiB image is refused", r.text);
	check(!roms.exists() || roms.getNumberOfChildFiles(juce::File::findFiles) == 0, "nothing was copied for a refused file");

	osUpdateFile(dir.getChildFile("update"), syx);
	firmwarePatchFile(dir.getChildFile("patch"));

	// the real images, when the user's own are given
	for(const auto& [var, model, other] : {std::tuple{"GEARMULATOR_MD_FIRMWARE_BIN", MachineModel::Machinedrum, MachineModel::Monomachine},
		std::tuple{"GEARMULATOR_MM_FIRMWARE_BIN", MachineModel::Monomachine, MachineModel::Machinedrum}})
	{
		const char* path = std::getenv(var);
		if(!path || !juce::File(path).existsAsFile())
		{
			std::printf("  skip %s not set: the accepted case is not checked\n", var);
			continue;
		}
		const juce::File rom(path);
		r = mdJucePlugin::installRom(rom, other, roms);
		check(!r.ok && has(r.text, "This is the"), std::string("the ") + md::firmwareName(model) + " is refused by the other editor", r.text);
		r = mdJucePlugin::installRom(rom, model, roms);
		check(r.ok && r.installed.existsAsFile() && has(r.text, "found"), std::string("the ") + md::firmwareName(model) + " is accepted and copied", r.text);
		const auto first = r.installed;
		r = mdJucePlugin::installRom(rom, model, roms);
		check(r.ok && r.installed == first && has(r.text, "already"), "the same image is not copied twice", r.text);
		first.replaceWithText("another file of that name");
		r = mdJucePlugin::installRom(rom, model, roms);
		check(r.ok && r.installed != first && first.loadFileAsString() == "another file of that name", "another file of that name is kept (no overwrite)", r.installed.getFileName().toStdString());
		juce::MemoryBlock img;
		rom.loadFileAsData(img);
		auto zipped = zipWith(dir, "zipped.zip", "inside/" + rom.getFileName(), img);
		r = mdJucePlugin::installRom(zipped, model, roms.getChildFile("z"));
		check(r.ok, "the image inside a .zip is accepted", r.text);

		// Several images sit in the folder; nothing is ever deleted (I-071)
		// a folder per machine: the other machine's pass must not leave its images here
		const auto mine = dir.getChildFile(std::string("manage-") + var);
		const auto folder = mine.getChildFile("roms");
		folder.createDirectory();
		const auto decoy = mine.getChildFile("outside.bin");		// an image outside the folder: never touched
		decoy.replaceWithData(img.getData(), img.getSize());
		const auto note = folder.getChildFile("readme.txt");		// not an image: never touched
		note.replaceWithText("keep me");
		const auto oldName = folder.getChildFile("old-name.bin");
		oldName.replaceWithData(img.getData(), img.getSize());
		check(mdJucePlugin::romsInFolder(model, folder).size() == 1, "the folder holds one image of this machine");
		check(mdJucePlugin::romsInFolder(other, folder).empty(), "and none of the other machine's");
		const auto fresh = dir.getChildFile("new-dump.bin");
		fresh.replaceWithData(img.getData(), img.getSize());
		r = mdJucePlugin::installRom(fresh, model, folder);
		auto now = mdJucePlugin::romsInFolder(model, folder);
		check(r.ok && now.size() == 2 && oldName.existsAsFile() && fresh.existsAsFile() && r.installed.getFileName() == "new-dump.bin",
			"a second image joins the first: the earlier one is not deleted, the chosen file stays where it was", r.text);
		// the user's own copy made in the folder (the report): choosing it deletes nothing
		const auto copy = folder.getChildFile("my-copy.bin");
		oldName.copyFileTo(copy);
		r = mdJucePlugin::installRom(copy, model, folder);
		check(r.ok && r.installed == copy && mdJucePlugin::romsInFolder(model, folder).size() == 3 && oldName.existsAsFile() && copy.existsAsFile(),
			"a copy the user made in the folder is used where it is and every other file stays", r.text);
		const auto chosen = mdJucePlugin::findRomByName(model, folder, "my-copy.bin");
		check(chosen && *chosen == copy, "an image is found by its file name");
		check(!mdJucePlugin::findRomByName(model, folder, "../outside.bin") && !mdJucePlugin::findRomByName(model, folder, "readme.txt")
			&& !mdJucePlugin::findRomByName(model, folder, "") && !mdJucePlugin::findRomByName(other, folder, "my-copy.bin"),
			"a name with a path, a file that is no image, an empty name and the other machine's are never found");
		r = mdJucePlugin::installRom(dir.getChildFile("nothing.bin"), model, folder);
		check(!r.ok && mdJucePlugin::romsInFolder(model, folder).size() == 3, "a failed install leaves the images");
		// REMOVE moves the named image into the folder "removed"; nothing is deleted
		const auto gone = mdJucePlugin::removeRom(model, folder, "my-copy.bin");
		check(gone.removed == 1 && !copy.existsAsFile() && gone.movedTo.existsAsFile() && gone.movedTo.getParentDirectory().getFileName() == mdJucePlugin::g_removedFolder
			&& mdJucePlugin::romsInFolder(model, folder).size() == 2, "REMOVE moves the image aside, it is not deleted", gone.text);
		check(gone.movedTo.getSize() == static_cast<juce::int64>(img.getSize()), "and the moved file is whole");
		check(decoy.existsAsFile() && fresh.existsAsFile() && note.existsAsFile() && oldName.existsAsFile(), "REMOVE touched nothing else");
		check(mdJucePlugin::removeRom(model, folder, "my-copy.bin").removed == 0, "REMOVE of a name that is not there says so");
		check(mdJucePlugin::removeRom(model, folder, "../outside.bin").removed == 0 && decoy.existsAsFile(), "REMOVE never reaches outside the folder");
		// the same name removed twice keeps both files
		oldName.copyFileTo(copy);
		const auto again = mdJucePlugin::removeRom(model, folder, "my-copy.bin");
		check(again.removed == 1 && again.movedTo != gone.movedTo && again.movedTo.existsAsFile() && gone.movedTo.existsAsFile(), "a second image of the same name does not overwrite the first");
	}
	dir.deleteRecursively();
	std::printf("mdRomInstallTest: %s (%d failures)\n", g_failures ? "FAIL" : "PASS", g_failures);
	return g_failures ? 1 : 0;
}
