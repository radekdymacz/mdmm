#pragma once

#include "elektronData/json.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

namespace deskCore
{
	// The DigiPRO waves the Monomachine plays, as a page draws them (catalogue.waves): one cycle each, 16-bit values. As the
	// finished sounds (deskSounds.h) the desk doesn't know where they come from: the host says it once, before it makes a
	// desk (our own engine's, mdNative/nativeWaves.h). Without that there are none.
	class Waves
	{
	public:
		static constexpr size_t g_points = 128;
		using Cycle = std::array<int16_t, g_points>;
		struct List
		{
			bool original = false;			// the machine's own recordings: right for an emulated machine too
			std::vector<Cycle> single;		// DPRO-WAVE: S01 to S32, and the one behind S32 that it slides into
			std::vector<Cycle> digipro;		// DPRO-DDRW and DPRO-DENS: D01 to D64
		};

		static void provide(std::function<List()> _source) { source() = std::move(_source); }
		// null: no host gives them
		static elektronData::json::Value list()
		{
			using elektronData::json::Value;
			if(!source())
				return {};
			const auto l = source()();
			const auto bank = [](const std::vector<Cycle>& _waves)
			{
				auto a = Value::array();
				for(const auto& w : _waves)
				{
					auto points = Value::array();
					for(const auto p : w)
						points.push(static_cast<int>(p));
					a.push(std::move(points));
				}
				return a;
			};
			auto v = Value::object();
			v.set("original", l.original);
			v.set("single", bank(l.single));
			v.set("digipro", bank(l.digipro));
			return v;
		}

	private:
		static std::function<List()>& source() { static std::function<List()> s; return s; }
	};
}
