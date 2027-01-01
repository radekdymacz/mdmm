#pragma once

#include "elektronData/json.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace deskCore
{
	// The finished sounds a track can take (command soundPut, catalogue.sounds): tracks of the kits a machine starts with,
	// never of the user's own. As the sound sets (deskStarters.h) the desk doesn't know where they come from: the host says
	// it once, before it makes a desk (our own engine's start content, mdNative/nativeSounds.h). Without that there are none.
	template<typename Kit>
	class Sounds
	{
	public:
		struct Sound
		{
			std::string name;		// for people: "FM bass drum"
			std::string kind;		// what it is browsed by: "kick"
			std::string from;		// the second line: the kit it is from, or its machine in words
			std::string machine;	// the machine's name: "EFM-BD"
			size_t kit = 0;			// where it is: an index into List::kits, and the track there
			size_t track = 0;
			uint8_t volume = 0;		// its VOL, the very loud and the very quiet ones brought nearer to the others
			std::pair<uint8_t, uint8_t> alone{};	// a sound with two sounds of which one by itself needs another VOL: both of them
		};
		struct List
		{
			std::vector<Kit> kits;
			std::vector<Sound> sounds;
		};

		static void provide(std::function<List()> _source)
		{
			source() = std::move(_source);
			made() = {};
			ready() = false;
		}
		// New sounds of a kind, the same for the same seed (command soundMake): track 1 of the kit it gives. Our own engine's Monomachine has them.
		using Maker = std::function<Kit(const std::string& _kind, uint32_t _seed)>;
		static void provideMaker(Maker _maker) { maker() = std::move(_maker); }
		static Maker& maker() { static Maker m; return m; }
		static const List& all()
		{
			if(!ready() && source())
				made() = source()();
			ready() = true;
			return made();
		}
		// the catalogue's "sounds": soundPut's n is the place in this list. _values: the values that soundPut writes, in the
		// order of the kit document; they go as hex, two digits each, so that a page can say which sound a track has
		static elektronData::json::Value list(const std::function<std::vector<uint8_t>(const Sound&, const Kit&)>& _values)
		{
			auto a = elektronData::json::Value::array();
			for(const auto& s : all().sounds)
			{
				auto v = elektronData::json::Value::object();
				v.set("name", s.name);
				v.set("kind", s.kind);
				v.set("from", s.from);
				v.set("machine", s.machine);
				std::string hex;
				for(const auto b : _values(s, all().kits[s.kit]))
				{
					hex += "0123456789abcdef"[b >> 4];
					hex += "0123456789abcdef"[b & 15];
				}
				v.set("values", std::move(hex));
				if(s.alone.first)
				{
					auto alone = elektronData::json::Value::array();
					alone.push(static_cast<int>(s.alone.first));
					alone.push(static_cast<int>(s.alone.second));
					v.set("alone", std::move(alone));
				}
				a.push(std::move(v));
			}
			return a;
		}
		// sound n and its kit, nothing when there is no such sound
		static std::pair<const Sound*, const Kit*> at(const int _n)
		{
			const auto& l = all();
			if(_n < 0 || static_cast<size_t>(_n) >= l.sounds.size())
				return {};
			const auto& s = l.sounds[static_cast<size_t>(_n)];
			return {&s, &l.kits[s.kit]};
		}

	private:
		static std::function<List()>& source() { static std::function<List()> s; return s; }
		static List& made() { static List l; return l; }
		static bool& ready() { static bool r = false; return r; }
	};
}
