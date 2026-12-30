#include "mdMachineStart.h"

#include "mdMachines.h"

#include <algorithm>
#include <string>

namespace elektronData
{
	namespace
	{
		using Page = std::array<uint8_t, 8>;

		struct Start
		{
			const char* machine;
			Page values;
		};

		constexpr Start g_start[] = {
			{"GND-SIN", {64, 70, 0, 40, 0, 0, 0, 0}},
			{"GND-NS", {60, 0, 0, 0, 0, 0, 0, 0}},
			{"GND-IM", {10, 64, 10, 64, 0, 0, 0, 0}},
			{"TRX-BD", {60, 72, 24, 48, 30, 10, 20, 10}},
			{"TRX-B2", {56, 70, 30, 40, 30, 10, 10, 20}},
			{"TRX-SD", {64, 60, 30, 40, 70, 60, 64, 20}},
			{"TRX-S2", {64, 56, 80, 56, 70, 64, 64, 0}},
			{"TRX-XT", {64, 64, 30, 50, 20, 10, 0, 0}},
			{"TRX-XC", {64, 50, 20, 40, 20, 10, 0, 0}},
			{"TRX-CP", {40, 64, 40, 64, 40, 50, 50, 64}},
			{"TRX-RS", {64, 40, 20, 0, 0, 0, 0, 0}},
			{"TRX-CB", {64, 56, 30, 40, 64, 30, 0, 0}},
			{"TRX-CH", {40, 24, 60, 127, 60, 0, 0, 0}},
			{"TRX-OH", {40, 72, 60, 127, 60, 0, 0, 0}},
			{"TRX-CY", {64, 84, 64, 64, 64, 40, 0, 0}},
			{"TRX-MA", {20, 40, 20, 40, 20, 0, 64, 40}},
			{"TRX-CL", {64, 40, 0, 30, 64, 20, 0, 0}},
			{"EFM-BD", {40, 70, 56, 40, 40, 32, 60, 0}},
			{"EFM-SD", {64, 60, 70, 60, 20, 40, 60, 40}},
			{"EFM-XT", {64, 80, 40, 50, 30, 40, 60, 20}},
			{"EFM-CP", {64, 60, 40, 70, 20, 40, 60, 64}},
			{"EFM-RS", {64, 40, 40, 40, 60, 64, 40, 40}},
			{"EFM-CB", {64, 50, 64, 20, 40, 40, 60, 0}},
			{"EFM-HH", {64, 30, 64, 64, 40, 40, 60, 20}},
			{"EFM-CY", {64, 80, 20, 60, 40, 40, 80, 0}},
			{"P-I-BD", {64, 64, 60, 60, 50, 40, 0, 0}},
			{"P-I-SD", {64, 60, 64, 50, 60, 70, 60, 0}},
			{"P-I-MT", {64, 70, 60, 60, 64, 40, 64, 40}},
			{"P-I-ML", {64, 64, 60, 60, 0, 0, 0, 0}},
			{"P-I-MA", {40, 40, 40, 0, 64, 64, 0, 0}},
			{"P-I-RS", {64, 50, 64, 50, 60, 50, 0, 0}},
			{"P-I-RC", {64, 80, 60, 50, 40, 40, 64, 0}},
			{"P-I-CC", {64, 90, 112, 60, 40, 40, 64, 0}},
			{"P-I-HH", {64, 60, 40, 50, 40, 40, 64, 64}},
			{"INP-GA", {100, 0, 0, 64, 64, 0, 0, 0}},
			{"INP-GB", {100, 0, 0, 64, 64, 0, 0, 0}},
			{"INP-FA", {100, 0, 10, 24, 64, 64, 40, 40}},
			{"INP-FB", {100, 0, 10, 24, 64, 64, 40, 40}},
			{"INP-EA", {100, 40, 64, 40, 64, 24, 64, 40}},
			{"INP-EB", {100, 40, 64, 40, 64, 24, 64, 40}},
			{"CTR-RE", {24, 0, 0, 48, 0, 127, 20, 100}},
			{"CTR-GB", {0, 10, 60, 50, 20, 110, 70, 90}},
			{"CTR-EQ", {64, 64, 64, 64, 64, 64, 64, 64}},
			{"CTR-DX", {20, 60, 127, 50, 40, 10, 30, 0}},
		};
		constexpr Page g_e12{64, 96, 0, 0, 0, 0, 0, 64};
		constexpr Page g_e12Open{64, 96, 0, 127, 0, 0, 0, 64};
		constexpr Page g_player{64, 127, 127, 0, 0, 127, 0, 0};	// the whole sample at its own pitch
		constexpr Page g_recorder{0, 64, 110, 64, 0, 0, 127, 127};
		constexpr Page g_midi{60, 0, 0, 40, 100, 64, 0, 0};
		constexpr Page g_center{64, 64, 0, 0, 0, 0, 0, 0};

		Page synthesis(const std::string& _name, const std::string& _family)
		{
			for(const auto& s : g_start)
				if(_name == s.machine)
					return s.values;
			if(_name == "GND-SN-PRO")
				return synthesis("GND-SIN", _family);	// X.14: the same first four parameters
			if(_family == "E12")
				return _name == "E12-OH" || _name == "E12-BR" ? g_e12Open : g_e12;
			if(_family == "ROM" || _name.rfind("RAM-P", 0) == 0)
				return g_player;
			if(_family == "RAM")
				return g_recorder;
			if(_family == "MID")
				return g_midi;
			return _family == "CTR" ? Page{} : g_center;
		}
	}

	std::array<uint8_t, 24> mdMachineStart(const uint32_t _model, const MdOs _os)
	{
		constexpr Page effects{0, 0, 64, 64, 0, 127, 0, 0};		// AMD AMF EQF EQG FLTF FLTW FLTQ SRR: open
		constexpr Page routing{0, 100, 64, 0, 0, 64, 0, 0};		// DIST VOL PAN DEL REV LFOS LFOD LFOM
		constexpr Page controls{0, 0, 0, 0, 0, 64, 0, 0};		// a MID or CTR machine's ROUTING: LFOS alone
		const auto page = synthesis(mdMachineName(_model, _os), mdMachineFamily(_model, _os));
		const bool audio = mdMachineFacts(_model, _os).audio;
		std::array<uint8_t, 24> v{};
		std::copy(page.begin(), page.end(), v.begin());
		if(audio)
			std::copy(effects.begin(), effects.end(), v.begin() + 8);
		const auto& last = audio ? routing : controls;
		std::copy(last.begin(), last.end(), v.begin() + 16);
		return v;
	}
}
