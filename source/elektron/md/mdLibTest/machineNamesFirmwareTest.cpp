// The knob names of every machine against the machine's own screen: each machine of elektronData's tables on track 1,
// its knob pages, the names over the eight boxes read off the LCD (the letters are known by a hash of their pixels,
// g_letters). The tables first came from the manual, which has some knobs in another order (P-I-SD, P-I-MA).
//
//   machineNamesFirmwareTest md|mm [--print]	--print: every page as read (also unknown letters)
// Needs the ROM in GEARMULATOR_MD_FIRMWARE_BIN / GEARMULATOR_MM_FIRMWARE_BIN; exit 77 without.

#include "mdFirmwareSession.h"

#include "elektronData/mdCommands.h"
#include "elektronData/mdMachines.h"
#include "elektronData/mmCommands.h"
#include "elektronData/mmMachines.h"

#include <cstdlib>
#include <map>
#include <memory>

namespace
{
	namespace ed = elektronData;
	using Machine = mdFirmwareSession::Machine;
	using Names = std::array<std::string, 8>;

	int g_failures = 0;
	std::map<uint32_t, std::string> g_unknown;	// a letter's hash, where it was seen

	const std::map<uint32_t, char> g_letters{
		{0xf6244fa5, '-'}, {0x0333117f, '1'}, {0xce220215, '1'}, {0xdf63a701, '1'}, {0xd97de86b, '2'}, {0xf3f86591, '2'},
		{0x37222e91, '3'}, {0x9b1235cb, '3'}, {0x318c21cd, '4'}, {0x64160695, '4'}, {0x332e7141, '6'}, {0xa11863bb, '6'},
		{0x2e92ceb1, '7'}, {0x3b2e7dd9, '8'}, {0x1cc9750f, 'A'}, {0x3a8f1a19, 'A'}, {0x0f2e3895, 'B'}, {0xb3188011, 'B'},
		{0x2b557419, 'C'}, {0xa52bf1bf, 'C'}, {0x7f55f855, 'D'}, {0xbb2c1461, 'D'}, {0x532ea3a1, 'E'}, {0x91184a8b, 'E'},
		{0x928fa4a1, 'F'}, {0xf0c92fcb, 'F'}, {0x2a927cc5, 'G'}, {0x5622bc85, 'G'}, {0x1ccdf23d, 'H'}, {0x3a99a775, 'H'},
		{0x714181e1, 'I'}, {0xd022053b, 'I'}, {0x24cdfed5, 'K'}, {0x2a998e45, 'K'}, {0x033102e7, 'L'}, {0x5f605351, 'L'},
		{0x1cec0751, 'M'}, {0x3ad5d19d, 'M'}, {0x1adcf9a1, 'N'}, {0x3eb7c2d5, 'N'}, {0x3b558d49, 'O'}, {0x9d2be527, 'O'},
		{0xae8fd0b5, 'P'}, {0xe2c919c1, 'P'}, {0x2892799f, 'Q'}, {0x4a22a9a1, 'Q'}, {0x14c96877, 'R'}, {0x4a8f3349, 'R'},
		{0x520ec72b, 'S'}, {0x951b3821, 'S'}, {0x92ad33fb, 'T'}, {0xf657df61, 'T'}, {0x1d312bd5, 'U'}, {0x3b601aa5, 'U'},
		{0x3d315e35, 'V'}, {0xfb5fb5e5, 'V'}, {0x1cba6a85, 'W'}, {0x3a729805, 'W'}, {0x7c7e7035, 'X'}, {0xadc03d6d, 'X'},
		{0x4e133e0d, 'Y'}, {0x9d243f15, 'Y'}, {0x349ff9d1, 'Z'},
	};

	// The table's name as the screen draws it: 5 and S are one letter there, and CTR-8P's "P1TR" and "P1PA" (track,
	// parameter) are "P1" over a line of its own.
	std::string drawn(std::string _name)
	{
		if(_name.size() == 4 && _name[0] == 'P' && _name[1] >= '1' && _name[1] <= '8')
			_name.resize(2);
		std::replace(_name.begin(), _name.end(), '5', 'S');
		return _name;
	}

	// The name over one of the eight boxes (four a row): the letters stand apart by a dark column
	std::string readName(const md::FrontPanel& _lcd, const uint32_t _box, const std::string& _where)
	{
		const uint32_t x0 = 48 + 20 * (_box % 4), y0 = _box < 4 ? 2 : 33;
		std::string name;
		uint32_t hash = 0;
		uint32_t box = 0;	// CTR-AL's names stand dark on a lit box: the rows of that box
		for(uint32_t x = x0; x <= x0 + 19; ++x)
		{
			uint32_t column = 0;
			for(uint32_t y = 0; y < 8 && x < x0 + 19; ++y)
				column |= static_cast<uint32_t>(_lcd.getLcdPixel(x, y0 + y)) << y;
			if(!hash && name.empty() && !box && ((column & 0x7f) == 0x7f || (column & 0xfe) == 0xfe))
				box = column;
			if(box)
				column = column ? box & ~column : 0;
			if(column)
			{
				hash = (hash ^ column) * 16777619u + 1;
				continue;
			}
			if(!hash)
				continue;
			const auto it = g_letters.find(hash);
			if(it == g_letters.end())
			{
				char text[12];
				std::snprintf(text, sizeof(text), "{%08x}", hash);
				name += text;
				g_unknown.emplace(hash, _where);
			}
			else
				name += it->second;
			hash = 0;
		}
		return name;
	}
}

int main(int _argc, char** _argv)
{
	const std::string model = _argc > 1 ? _argv[1] : "";
	if(model != "md" && model != "mm")
	{
		std::puts("usage: machineNamesFirmwareTest md|mm [--print]");
		return 2;
	}
	const bool print = _argc > 2 && std::string(_argv[2]) == "--print";
	const bool mm = model == "mm";
	const char* const rom = std::getenv(mm ? "GEARMULATOR_MM_FIRMWARE_BIN" : "GEARMULATOR_MD_FIRMWARE_BIN");
	if(!rom || !*rom)
	{
		std::puts("machineNamesFirmwareTest: SKIP (no firmware)");
		return 77;
	}
	try
	{
		Machine m(mdFirmwareSession::load(rom), rom, {}, true,
			mm ? md::MachineModel::Monomachine : md::MachineModel::Machinedrum);
		m.panel(md::PanelControl::Exit);
		m.panel(md::PanelControl::Exit);
		uint32_t pages = 0;
		const auto page = [&](const std::string& _machine, const char* _page, const Names& _table)
		{
			const auto lcd = m.hardware().getFrontPanelSnapshot();
			std::string shown, listed;
			for(uint32_t i = 0; i < 8; ++i)
			{
				const auto name = readName(lcd, i, _machine);
				shown += ' ' + (name.empty() ? "-" : name);
				listed += ' ' + (_table[i].empty() ? "-" : drawn(_table[i]));
			}
			++pages;
			if(shown != listed)
				++g_failures;
			if(shown != listed || print)
				std::printf("  %-4s %-10s %-9s screen%s | table%s\n",
					shown == listed ? "ok" : "FAIL", _machine.c_str(), _page, shown.c_str(), listed.c_str());
		};
		if(mm)
		{
			for(const auto& info : ed::mmMachines())
			{
				if(info.own)	// no machine of the ROM's
					continue;
				m.send(ed::mmAssignMachine(0, info.id, 1));
				m.run(600);
				m.panel(md::PanelControl::Exit);
				m.run(200);
				Names table;
				for(uint8_t i = 0; i < 8; ++i)
					table[i] = info.synth[i];
				page(info.name, "synthesis", table);
			}
		}
		else
		{
			for(uint32_t id = 0; id < 256; ++id)
			{
				const auto name = ed::mdMachineName(id);
				if(name.empty())
					continue;
				m.send(ed::mdAssignMachine(0, id, ed::MdMachineInit::SynthesisEffectsRouting));
				m.run(400);
				m.panel(md::PanelControl::Exit);
				m.run(200);
				const auto names = ed::mdMachineParamNames(id);
				static const char* const pageNames[3] = {"synthesis", "effects", "routing"};
				for(size_t p = 0; p < 3; ++p)
				{
					if(p)
					{
						m.panel(md::PanelControl::SynthesisEffectsRouting);
						m.run(100);
					}
					Names table;
					for(size_t i = 0; i < 8; ++i)
						table[i] = names[p * 8 + i];
					page(name, pageNames[p], table);
				}
				m.panel(md::PanelControl::SynthesisEffectsRouting);
			}
		}
		for(const auto& [hash, where] : g_unknown)
			std::printf("  unknown letter %08x, first on %s\n", hash, where.c_str());
		std::printf("machineNamesFirmwareTest %s: %s (%u pages, %d wrong)\n",
			model.c_str(), g_failures ? "FAIL" : "PASS", pages, g_failures);
		return g_failures ? 1 : 0;
	}
	catch(const std::exception& e)
	{
		std::fprintf(stderr, "machineNamesFirmwareTest: FAIL %s\n", e.what());
		return 1;
	}
}
