#pragma once

#include "elektronData/sysex7bit.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <vector>

namespace mdNative
{
	// The machines' state (Machinedrum::getState, Monomachine::getState): an id of four bytes, then parts of a letter, a
	// size (32 bit, lowest byte first) and as many bytes.
	struct StatePart
	{
		char kind;
		std::vector<uint8_t> data;
	};

	// No value when the block is not one of _id or ends too early.
	template<typename Id> std::optional<std::vector<StatePart>> readState(const Id& _id, const uint8_t* const _data, const size_t _size)
	{
		if(_size < _id.size() || !std::equal(_id.begin(), _id.end(), _data))
			return {};
		std::vector<StatePart> parts;
		for(size_t at = _id.size(); at < _size;)
		{
			if(_size - at < 5)
				return {};
			const auto* const s = _data + at + 1;
			const size_t size = s[0] | (uint32_t{s[1]} << 8) | (uint32_t{s[2]} << 16) | (uint32_t{s[3]} << 24);
			if(size > _size - at - 5)
				return {};
			parts.push_back({static_cast<char>(_data[at]), {_data + at + 5, _data + at + 5 + size}});
			at += 5 + size;
		}
		return parts;
	}

	// A document of the state as it was written: a byte that changed on the way makes setState leave the document out.
	// Not cut off between two chunks either: what plays, its song and the selection are the last three that every state has.
	inline bool stateEnds(const std::vector<StatePart>& _parts, const size_t _selection)
	{
		const auto has = [&](const char _kind, const size_t _size)
		{
			return std::any_of(_parts.begin(), _parts.end(), [&](const StatePart& _p) { return _p.kind == _kind && _p.data.size() >= _size; });
		};
		return has('K', 1) && has('G', 1) && has('S', _selection);
	}

	inline bool stateDumpWhole(const StatePart& _p)
	{
		return (_p.kind != 'D' && _p.kind != 'K' && _p.kind != 'G') || elektronData::isDumpTrailerValid(_p.data);
	}
}
