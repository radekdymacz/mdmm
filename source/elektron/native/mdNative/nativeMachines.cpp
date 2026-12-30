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
}
