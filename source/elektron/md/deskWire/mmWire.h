#pragma once

#include "deskWire.h"

#include "mdLib/mdautomation.h"

#include <optional>

namespace deskWire::mm
{
	// A parameter (page _pg, index _i) of track _t as the Monomachine's CC on its base channel (one
	// channel per track from the base channel on). Nothing when it has no CC.
	inline std::optional<Bytes> param(const uint8_t _baseChannel, const uint8_t _t, const uint8_t _pg, const uint8_t _i, const uint8_t _value)
	{
		const auto cc = ::md::automation::encodeParameterChange(::md::MachineModel::Monomachine, {_pg, _t, _i, _value}, _baseChannel);
		if(!cc)
			return std::nullopt;
		return Bytes{(*cc)[0], (*cc)[1], (*cc)[2]};
	}

	// What a DATA knob or a level turned on the machine sends (its own CCs, the same map as above). Nothing for any other
	// message or channel, nor for a mute: the desk shows the Monomachine's mutes from memory only.
	struct Heard
	{
		uint8_t track = 0, page = 0, index = 0, value = 0;
	};
	inline std::optional<Heard> heard(const uint8_t _baseChannel, const Bytes& _m)
	{
		namespace a = ::md::automation;
		if(_m.size() != 3)
			return std::nullopt;
		const auto c = a::decodeParameterChange(::md::MachineModel::Monomachine, {_m[0], _m[1], _m[2]}, _baseChannel);
		if(!c || c->page > a::monomachine::Level)
			return std::nullopt;
		return Heard{c->track, c->page, c->index, c->value};
	}

	// An NRPN parameter on the base channel (MM manual, appendix B): the track as the NRPN MSB, the
	// parameter as the LSB, then the value.
	inline std::vector<Bytes> nrpn(const uint8_t _baseChannel, const uint8_t _t, const uint8_t _param, const uint8_t _value)
	{
		return deskWire::nrpn(_baseChannel, _t, _param, _value);
	}
}
