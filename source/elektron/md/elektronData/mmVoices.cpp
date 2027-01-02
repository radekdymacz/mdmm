#include "mmVoices.h"

#include "mmMachines.h"

namespace elektronData
{
	namespace
	{
		template<typename Doc> const Doc& layer(const Doc& _doc, const size_t _t) { return _t < 6 ? _doc : _doc.more[_t / 6 - 1]; }

		bool plays(const MmPattern* const _p, const size_t _t)
		{
			if(!_p || (_t >= 6 && _p->more.size() < g_mmLayers))
				return false;
			const auto& p = layer(*_p, _t);
			return p.amp[_t % 6] | p.filter[_t % 6] | p.lfo[_t % 6] | p.pitch[_t % 6];
		}
	}

	std::vector<uint8_t> mmChordVoices(const MmKit& _kit, const MmPattern& _playing, const MmPattern* const _next, const size_t _track, const bool _more)
	{
		std::vector<uint8_t> voices{static_cast<uint8_t>(_track)};
		if(_kit.more.size() < g_mmLayers || _track >= g_mmAllTracks)
			return voices;
		const auto effect = [&](const size_t _t)
		{
			const auto* const m = mmMachine(layer(_kit, _t).machines[_t % 6]);
			return m && m->fx;
		};
		if(effect(_track))
			return voices;
		if(!_more)
		{
			for(size_t t = 0; t < 6; ++t)
				if(t != _track)
					voices.push_back(static_cast<uint8_t>(t));
			return voices;
		}
		const auto free = [&](const size_t _t)
		{
			if(_t == _track || plays(&_playing, _t) || plays(_next, _t) || effect(_t))
				return false;
			if(_t % 6 < 5 && _t + 1 < g_mmAllTracks && effect(_t + 1))
				return false;
			for(size_t t = 0; t < g_mmAllTracks; ++t)
				if(t != _t && layer(_kit, t).trigPos[t % 6] == _t)
					return false;
			return true;
		};
		for(size_t i = 0; i < g_mmAllTracks && voices.size() < g_mmChordVoices; ++i)
			if(const auto t = (i + 6) % g_mmAllTracks; free(t))
				voices.push_back(static_cast<uint8_t>(t));
		return voices;
	}
}
