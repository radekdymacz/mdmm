// The factory kits, patterns and songs of the user's own ROM as a SysEx file, for scripts/mdmm-original-content.py:
//   mdFactoryContentTool <md|mm> <ROM> <file.syx>
// A machine is started from the ROM with no patch RAM, unheard, and read as dumps (mdFactorySource.h); every slot in order.

#include "mdFactorySource.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

int main(const int _argc, char** _argv)
{
	const std::string model = _argc == 4 ? _argv[1] : "";
	if(model != "md" && model != "mm")
	{
		std::fputs("mdFactoryContentTool <md|mm> <ROM> <file.syx>\n", stderr);
		return 2;
	}
	const std::string path = _argv[2];
	std::ifstream f(path, std::ios::binary);
	const std::vector<uint8_t> rom{std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
	if(rom.empty())
	{
		std::fprintf(stderr, "cannot read %s\n", path.c_str());
		return 1;
	}
	const auto machine = model == "md" ? md::MachineModel::Machinedrum : md::MachineModel::Monomachine;
	const auto r = mdJucePlugin::MdFactorySource::read(rom, path.substr(path.find_last_of("/\\") + 1), machine);
	if(!r.error.empty() || r.dumps.size() != static_cast<size_t>(mdJucePlugin::MdFactorySource::total(machine)))
	{
		std::fprintf(stderr, "%s: %s\n", path.c_str(), r.error.empty() ? "dumps are missing" : r.error.c_str());
		return 1;
	}
	std::ofstream out(_argv[3], std::ios::binary);
	for(const auto& d : r.dumps)
		out.write(reinterpret_cast<const char*>(d.data()), static_cast<std::streamsize>(d.size()));
	out.close();
	if(!out)
	{
		std::fprintf(stderr, "cannot write %s\n", _argv[3]);
		return 1;
	}
	std::printf("%s: %zu dumps\n", _argv[3], r.dumps.size());
	return 0;
}
