#include "mdRomInstall.h"

#include "mdLib/mdosupdate.h"
#include "mdLib/mdromcheck.h"
#include "mdOsPatch/osPatch.h"

namespace mdJucePlugin
{
	namespace
	{
		// a SysEx file chosen where the ROM goes (the start-up card, LOAD ROM)
		constexpr const char* g_sysexNotRom = "This is a SysEx file, not the ROM image. Choose the ROM (.bin, 8 MB) here; import SysEx with Import SysEx\xE2\x80\xA6 after start-up.";
		constexpr juce::int64 g_maxFile = 64 * 1024 * 1024;

		std::vector<uint8_t> bytesOf(const juce::MemoryBlock& _block)
		{
			const auto* const data = static_cast<const uint8_t*>(_block.getData());
			return {data, data + _block.getSize()};
		}

		std::optional<std::vector<uint8_t>> readFile(const juce::File& _file)
		{
			juce::MemoryBlock mb;
			if(_file.getSize() > g_maxFile || !_file.loadFileAsData(mb))
				return std::nullopt;
			return bytesOf(mb);
		}

		// The files of a .zip whose names end in _extension, the ones macOS adds beside them left out
		std::vector<const juce::ZipFile::ZipEntry*> entriesOf(const juce::ZipFile& _zip, const char* _extension)
		{
			std::vector<const juce::ZipFile::ZipEntry*> entries;
			for(int i = 0; i < _zip.getNumEntries(); ++i)
				if(const auto* e = _zip.getEntry(i); e && e->filename.endsWithIgnoreCase(_extension) && !e->filename.contains("__MACOSX"))
					entries.push_back(e);
			return entries;
		}

		// The user's own official image, which an OS update is installed on: one in the ROM folder
		std::optional<std::vector<uint8_t>> officialImage(const md::MachineModel _model, const juce::File& _romFolder)
		{
			for(const auto& f : romsInFolder(_model, _romFolder))
				if(auto bytes = readFile(f); bytes && md::isOfficial(md::identifyFirmware(*bytes)))
					return bytes;
			return std::nullopt;
		}

		// The image of a machine the OS update was installed on, with the name its file gets; or why not
		std::optional<std::vector<uint8_t>> installedUpdate(const std::vector<uint8_t>& _sysex, const md::MachineModel _model,
			const juce::File& _romFolder, juce::String& _name, std::string& _why)
		{
			md::osUpdate::Update update;
			std::string error;
			if(!md::osUpdate::decode(update, _sysex, error))
			{
				_why = "This OS update file can't be used: " + error + ".";
				return std::nullopt;
			}
			if(update.model != _model)
			{
				_why = std::string("This OS update is for the ") + (update.model == md::MachineModel::Monomachine ? "Monomachine" : "Machinedrum") + ".";
				return std::nullopt;
			}
			const auto firmware = md::osUpdate::identify(update);
			if(firmware == md::Firmware::Unknown)
			{
				_why = "The editor does not know this OS version.";
				for(const auto& os : md::g_customOs)
					if(os.model == _model)
						_why += std::string(" It can install ") + md::firmwareName(os.firmware) + ".";
				return std::nullopt;
			}
			const auto official = officialImage(_model, _romFolder);
			if(!official)
			{
				_why = std::string(md::firmwareName(firmware)) + " is installed on top of your own " + md::firmwareName(_model)
					+ " image. Load that image (.bin, 8 MB) first, then this file.";
				return std::nullopt;
			}
			std::vector<uint8_t> image;
			if(!md::osUpdate::install(image, *official, update, error))
			{
				_why = "This OS update can't be installed: " + error + ".";
				return std::nullopt;
			}
			_name = md::firmwareName(firmware);
			return image;
		}

		// The OS update in a file: the .syx itself, or the only .syx that is one in a .zip. Nothing if the file holds none.
		std::optional<std::vector<uint8_t>> readOsUpdate(const juce::File& _file)
		{
			if(_file.hasFileExtension("syx"))
			{
				auto bytes = readFile(_file);
				return bytes && md::osUpdate::isUpdate(*bytes) ? bytes : std::nullopt;
			}
			if(!_file.hasFileExtension("zip"))
				return std::nullopt;
			juce::ZipFile zip(_file);
			if(!entriesOf(zip, ".bin").empty())
				return std::nullopt;	// a ROM image
			std::optional<std::vector<uint8_t>> found;
			for(const auto* e : entriesOf(zip, ".syx"))
			{
				if(e->uncompressedSize > g_maxFile)
					continue;
				const std::unique_ptr<juce::InputStream> in(zip.createStreamForEntry(*e));
				juce::MemoryBlock mb;
				if(!in || in->readIntoMemoryBlock(mb, static_cast<juce::pointer_sized_int>(e->uncompressedSize)) != static_cast<size_t>(e->uncompressedSize))
					continue;
				auto bytes = bytesOf(mb);
				if(!md::osUpdate::isUpdate(bytes))
					continue;
				if(found)
					return std::nullopt;	// which one?
				found = std::move(bytes);
			}
			return found;
		}

		// The recipe in a .zip an OS is published in as a patch (osPatch.h); nothing if the file holds none
		std::optional<std::string> readRecipe(const juce::File& _file)
		{
			if(!_file.hasFileExtension("zip"))
				return std::nullopt;
			juce::ZipFile zip(_file);
			const auto entries = entriesOf(zip, "recipe.json");
			if(entries.size() != 1 || entries.front()->uncompressedSize > g_maxFile || !entriesOf(zip, ".bin").empty())
				return std::nullopt;
			const std::unique_ptr<juce::InputStream> in(zip.createStreamForEntry(*entries.front()));
			juce::MemoryBlock mb;
			if(!in || in->readIntoMemoryBlock(mb, static_cast<juce::pointer_sized_int>(entries.front()->uncompressedSize)) != static_cast<size_t>(entries.front()->uncompressedSize))
				return std::nullopt;
			return std::string(static_cast<const char*>(mb.getData()), mb.getSize());
		}

		// The image of a machine the patch was applied to, as installedUpdate
		std::optional<std::vector<uint8_t>> installedPatch(const std::string& _recipe, const md::MachineModel _model,
			const juce::File& _romFolder, juce::String& _name, std::string& _why)
		{
			const auto* const recipe = mdOsPatch::identify(_recipe);
			if(!recipe)
			{
				_why = "The editor does not know this firmware patch.";
				for(const auto& r : mdOsPatch::recipes())
					if(r.model == _model)
						_why += std::string(" It can install ") + r.name + ".";
				return std::nullopt;
			}
			if(recipe->model != _model)
			{
				_why = std::string("This firmware patch is for the ") + (recipe->model == md::MachineModel::Monomachine ? "Monomachine" : "Machinedrum") + ".";
				return std::nullopt;
			}
			const auto official = officialImage(_model, _romFolder);
			if(!official)
			{
				_why = std::string(recipe->name) + " is made from your own " + md::firmwareName(_model) + " image. Load that image (.bin, 8 MB) first, then this file.";
				return std::nullopt;
			}
			std::vector<uint8_t> image;
			std::string error;
			if(!mdOsPatch::apply(image, *official, _recipe, error))
			{
				_why = "This firmware patch can't be installed: " + error + ".";
				return std::nullopt;
			}
			_name = md::firmwareName(md::identifyFirmware(image));
			return image;
		}
	}

	bool holdsOsUpdate(const juce::File& _file)
	{
		return readOsUpdate(_file).has_value();
	}

	std::optional<std::vector<uint8_t>> readRomImage(const juce::File& _file, std::string& _why)
	{
		if(!_file.existsAsFile())
		{
			_why = "The file is not there any more.";
			return std::nullopt;
		}
		if(_file.hasFileExtension("syx"))
		{
			_why = g_sysexNotRom;
			return std::nullopt;
		}
		if(_file.hasFileExtension("zip"))
		{
			juce::ZipFile zip(_file);
			const juce::ZipFile::ZipEntry* found = nullptr;
			int bins = 0, syx = 0;
			for(int i = 0; i < zip.getNumEntries(); ++i)
			{
				const auto* e = zip.getEntry(i);
				if(e && e->filename.endsWithIgnoreCase(".syx") && !e->filename.contains("__MACOSX"))
					++syx;
				if(!e || !e->filename.endsWithIgnoreCase(".bin") || e->filename.contains("__MACOSX"))
					continue;
				++bins;
				if(e->uncompressedSize == md::g_romSize)
					found = e;
			}
			if(!found)
			{
				_why = !bins && syx ? g_sysexNotRom : bins ? "The .zip holds no 8 MiB .bin." : "The .zip holds no .bin file.";
				return std::nullopt;
			}
			std::unique_ptr<juce::InputStream> in(zip.createStreamForEntry(*found));
			juce::MemoryBlock mb;
			if(!in || in->readIntoMemoryBlock(mb) != static_cast<size_t>(md::g_romSize))
			{
				_why = "The .bin in the .zip could not be read.";
				return std::nullopt;
			}
			return std::vector<uint8_t>(static_cast<const uint8_t*>(mb.getData()), static_cast<const uint8_t*>(mb.getData()) + mb.getSize());
		}
		if(!_file.hasFileExtension("bin"))
		{
			_why = "Choose the firmware image (.bin), or a .zip with it.";
			return std::nullopt;
		}
		if(_file.getSize() > 64 * 1024 * 1024)
		{
			_why = "This file is far larger than a firmware image.";
			return std::nullopt;
		}
		juce::MemoryBlock mb;
		if(!_file.loadFileAsData(mb))
		{
			_why = "The file could not be read.";
			return std::nullopt;
		}
		return std::vector<uint8_t>(static_cast<const uint8_t*>(mb.getData()), static_cast<const uint8_t*>(mb.getData()) + mb.getSize());
	}

	RomInstall installRom(const juce::File& _file, const md::MachineModel _model, const juce::File& _romFolder)
	{
		std::string why;
		auto name = _file.getFileNameWithoutExtension();
		const auto update = readOsUpdate(_file);
		const auto recipe = update ? std::nullopt : readRecipe(_file);
		const auto image = update ? installedUpdate(*update, _model, _romFolder, name, why)
			: recipe ? installedPatch(*recipe, _model, _romFolder, name, why) : readRomImage(_file, why);
		if(!image)
			return {false, why, {}};
		const auto check = md::checkRom(*image, _model);
		if(!check.ok)
			return {false, check.text, {}};
		if(_file.hasFileExtension("bin") && _file.getParentDirectory() == _romFolder)
			return {true, check.text + " (already in the ROM folder)", _file};	// used where it is, never copied or touched
		if(!_romFolder.createDirectory())
			return {false, "The ROM folder could not be made: " + _romFolder.getFullPathName().toStdString(), {}};
		// The name the user knows, as a .bin; an existing file of that name is kept (the same image is not copied twice).
		auto target = _romFolder.getChildFile(name + ".bin");
		for(int n = 2; target.existsAsFile(); ++n)
		{
			juce::MemoryBlock have;
			if(target.getSize() == static_cast<juce::int64>(image->size()) && target.loadFileAsData(have)
				&& std::memcmp(have.getData(), image->data(), image->size()) == 0)
				return {true, check.text + " (already in the ROM folder)", target};
			target = _romFolder.getChildFile(name + "-" + juce::String(n) + ".bin");
		}
		if(!target.replaceWithData(image->data(), image->size()))
			return {false, "The ROM could not be written to " + target.getFullPathName().toStdString(), {}};
		return {true, check.text, target};
	}

	std::vector<juce::File> romsInFolder(const md::MachineModel _model, const juce::File& _romFolder)
	{
		std::vector<juce::File> found;
		if(!_romFolder.isDirectory())
			return found;
		for(const auto& f : _romFolder.findChildFiles(juce::File::findFiles, false, "*.bin"))
		{
			if(!f.isAChildOf(_romFolder) || f.getSize() != static_cast<juce::int64>(md::g_romSize))
				continue;
			juce::MemoryBlock mb;
			if(!f.loadFileAsData(mb))
				continue;
			const std::vector<uint8_t> bytes(static_cast<const uint8_t*>(mb.getData()), static_cast<const uint8_t*>(mb.getData()) + mb.getSize());
			if(md::checkRom(bytes, _model).ok)
				found.push_back(f);
		}
		return found;
	}

	std::optional<juce::File> findRomByName(const md::MachineModel _model, const juce::File& _romFolder, const std::string& _name)
	{
		if(_name.empty() || _name.find_first_of("/\\") != std::string::npos || _name == "." || _name == "..")
			return std::nullopt;
		for(const auto& f : romsInFolder(_model, _romFolder))
			if(f.getFileName().toStdString() == _name)
				return f;
		return std::nullopt;
	}

	RomRemoval removeRom(const md::MachineModel _model, const juce::File& _romFolder, const std::string& _name)
	{
		RomRemoval r;
		const auto f = findRomByName(_model, _romFolder, _name);
		if(!f)
		{
			r.text = "There is no firmware image of that name in the ROM folder to remove.";
			return r;
		}
		const auto aside = _romFolder.getChildFile(g_removedFolder);
		if(!aside.createDirectory().wasOk())
		{
			r.text = "Could not make the folder " + aside.getFullPathName().toStdString() + ".";
			return r;
		}
		const auto target = aside.getNonexistentChildFile(f->getFileNameWithoutExtension(), ".bin", false);
		if(!f->moveFileTo(target))
		{
			r.text = "Could not move " + f->getFileName().toStdString() + " out of the ROM folder.";
			return r;
		}
		r.removed = 1;
		r.movedTo = target;
		r.text = "Moved " + f->getFileName().toStdString() + " to the folder \"" + g_removedFolder + "\" inside the ROM folder. Nothing was deleted.";
		return r;
	}
}
