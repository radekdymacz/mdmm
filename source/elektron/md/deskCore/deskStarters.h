#pragma once

#include "elektronData/json.h"

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace deskCore
{
	// The sound sets a new beat can start with (command kitStarter, catalogue.starters): one kit of this machine for each
	// name. The desk doesn't know where they come from: the host says it once, before it makes a desk (our own engine's
	// start content, mdNative/nativeStarterSets.h). Without that there are none. Set n is the same pair on both machines.
	template<typename Kit>
	class Starters
	{
	public:
		using Sets = std::vector<std::pair<std::string, Kit>>;

		static void provide(std::function<Sets()> _source)
		{
			source() = std::move(_source);
		}
		static const Sets& all()
		{
			static const Sets none;
			if(!source())
				return none;
			static const Sets sets = source()();
			return sets;
		}
		// the catalogue's "starters": [{name: the set's, kit: this machine's kit in it}]
		static elektronData::json::Value list()
		{
			auto a = elektronData::json::Value::array();
			for(const auto& [name, kit] : all())
			{
				std::string text;
				for(const auto c : kit.name)
				{
					if(c < 0x20 || c > 0x7e)
						break;
					text += static_cast<char>(c);
				}
				auto s = elektronData::json::Value::object();
				s.set("name", name);
				s.set("kit", text);
				a.push(std::move(s));
			}
			return a;
		}

	private:
		static std::function<Sets()>& source()
		{
			static std::function<Sets()> s;
			return s;
		}
	};
}
