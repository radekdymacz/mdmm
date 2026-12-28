#include "nativeMachines.h"

#include "elektronData/mdMachines.h"

#include "fnaSession.h"
#include "fnaMachineTable.h"

#include <cstring>
#include <string>

namespace mdNative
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
		constexpr Page g_player{64, 127, 0, 0, 0, 127, 0, 0};
		constexpr Page g_recorder{0, 64, 110, 64, 0, 0, 127, 127};
		constexpr Page g_midi{60, 0, 0, 40, 100, 64, 0, 0};
		constexpr Page g_center{64, 64, 0, 0, 0, 0, 0, 0};

		uint8_t typeOf(const std::string& _name)
		{
			for(const auto& row : fna::machineTable::table)
				if(_name == row.name)
					return static_cast<uint8_t>(row.type);	// the Machinedrum's rows come before the Monomachine's
			return static_cast<uint8_t>(fna::MachineType::MdGndEmptyCandidate);
		}

		MachineMap make(const uint32_t _model)
		{
			using R = MachineMap::Role;
			MachineMap m;
			m.type = static_cast<uint8_t>(fna::MachineType::MdGndEmptyCandidate);
			const auto name = elektronData::mdMachineName(_model);
			if(name.empty())
				return m;
			m.known = true;
			const auto number = [&](const size_t _from) { return static_cast<uint32_t>(std::stoul(name.substr(_from))); };
			if(name.rfind("ROM-", 0) == 0)
			{
				m.role = R::Player;
				m.type = static_cast<uint8_t>(fna::MachineType::MdSamplePlayerCandidate);
				m.source = number(4);
			}
			else if(name.rfind("RAM-P", 0) == 0)
			{
				m.role = R::Player;
				m.type = static_cast<uint8_t>(fna::MachineType::MdSamplePlayerCandidate);
				m.source = fna::MdSampleBank::ramFlag + number(5);
			}
			else if(name.rfind("RAM-R", 0) == 0)
			{
				m.role = R::Recorder;
				m.type = static_cast<uint8_t>(fna::MachineType::MdRamRecorderCandidate);
				m.source = number(5);
			}
			else if(name.rfind("MID-", 0) == 0)
			{
				m.role = R::Midi;
				m.source = number(4) - 1;
			}
			else if(name.rfind("CTR-", 0) == 0)
			{
				using C = fna::Engine::ControlRole;
				m.role = R::Control;
				m.source = static_cast<uint32_t>(name == "CTR-AL" ? C::CtrAll : name == "CTR-8P" ? C::Ctr8p : name == "CTR-RE" ? C::CtrEcho
					: name == "CTR-GB" ? C::CtrGate : name == "CTR-EQ" ? C::CtrEq : C::CtrDynamix);
			}
			else
				m.type = typeOf(name);
			return m;
		}
	}

	MachineMap mapMachine(const uint32_t _model)
	{
		// built once: the audio thread only reads it
		static const auto table = []
		{
			std::array<MachineMap, 256> t{};
			for(uint32_t i = 0; i < t.size(); ++i)
				t[i] = make(i);
			return t;
		}();
		return _model < table.size() ? table[_model] : table[0];
	}

	int knobOfParam(const uint32_t _model, const uint8_t _param)
	{
		if(_param > 7)
			return -1;
		const auto type = mapMachine(_model).type;
		if(type == static_cast<uint8_t>(fna::MachineType::MdPiSdCandidate) && _param == 7)
			return -1;		// no knob there, and OS 1.63's sound does not follow the value
		if(type != static_cast<uint8_t>(fna::MachineType::MdPiMaCandidate))
			return _param;
		constexpr std::array<int8_t, 8> slots{0, 1, 2, -1, 3, 4, -1, -1};
		return slots[_param];
	}

	std::array<uint8_t, 8> startSynthesis(const uint32_t _model)
	{
		const auto name = elektronData::mdMachineName(_model);
		for(const auto& s : g_start)
			if(name == s.machine)
				return s.values;
		if(name.rfind("E12-", 0) == 0)
			return name == "E12-OH" || name == "E12-BR" ? g_e12Open : g_e12;
		switch(mapMachine(_model).role)
		{
		case MachineMap::Role::Player: return g_player;
		case MachineMap::Role::Recorder: return g_recorder;
		case MachineMap::Role::Midi: return g_midi;
		case MachineMap::Role::Control: return {};
		default: return g_center;
		}
	}

	std::array<uint8_t, 8> startEffects(const uint32_t _model)
	{
		const auto role = mapMachine(_model).role;
		if(role == MachineMap::Role::Midi || role == MachineMap::Role::Control)
			return {};
		return {0, 0, 64, 64, 0, 127, 0, 0};	// AMD AMF EQF EQG FLTF FLTW FLTQ SRR: open
	}

	std::array<uint8_t, 8> startRouting(const uint32_t _model)
	{
		const auto role = mapMachine(_model).role;
		if(role == MachineMap::Role::Midi || role == MachineMap::Role::Control)
			return {0, 0, 0, 0, 0, 64, 0, 0};
		return {0, 100, 64, 0, 0, 64, 0, 0};	// DIST VOL PAN DEL REV LFOS LFOD LFOM
	}
}
