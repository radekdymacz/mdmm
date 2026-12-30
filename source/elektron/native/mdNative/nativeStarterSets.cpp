#include "nativeStarterSets.h"

#include "nativeMachinedrum.h"
#include "nativeMonomachine.h"
#include "nativeOriginalContent.h"

#include "deskCore/deskStarters.h"

#include "elektronData/mdCommands.h"
#include "elektronData/mmDump.h"
#include "elektronData/mmLayers.h"

#include <algorithm>
#include <array>
#include <utility>

namespace mdNative
{
	namespace ed = elektronData;

	namespace
	{
		struct Pair
		{
			const char* name;
			uint8_t machinedrum, monomachine;	// kit numbers as on the machine: 1 is K01
		};
		// picked by what the kits are made of; how they sound together is for the ear (review report, proposal 1)
		constexpr std::array<Pair, 8> g_original{{{"Analogue", 1, 6}, {"FM", 2, 42}, {"12-bit", 3, 29}, {"Physical", 4, 2}, {"Hot", 6, 5},
			{"Club", 7, 41}, {"Gold", 8, 37}, {"Dark", 10, 7}}};
		constexpr std::array<Pair, 4> g_own{{{"Analogue", 1, 1}, {"FM", 2, 2}, {"Physical", 3, 1}, {"Sampled", 4, 3}}};

		template<size_t N> std::vector<StarterSet> pairs(const std::array<Pair, N>& _pairs, const std::vector<ed::MdKit>& _md, const std::vector<ed::MmKit>& _mm)
		{
			std::vector<StarterSet> sets;
			for(const auto& p : _pairs)
			{
				const auto md = std::find_if(_md.begin(), _md.end(), [&](const auto& _k) { return _k.position + 1 == p.machinedrum; });
				const auto mm = std::find_if(_mm.begin(), _mm.end(), [&](const auto& _k) { return _k.position + 1 == p.monomachine; });
				if(md != _md.end() && mm != _mm.end())
					sets.push_back({p.name, *md, *mm});
			}
			return sets;
		}
	}

	std::vector<StarterSet> starterSets()
	{
		std::vector<ed::MdKit> md;
		std::vector<ed::MmKit> mm;
		const auto& original = originalContent();
		for(const auto& dump : splitDumps(original.machinedrum, original.machinedrumSize))
			if(ed::mdDumpCommand(dump) == ed::g_mdKitDump)
				if(auto k = ed::decodeMdKit(dump))
					md.push_back(std::move(*k));
		for(const auto& dump : splitDumps(original.monomachine, original.monomachineSize))
			if(dump.size() > 7 && dump[6] == ed::g_mmKitDump)
				if(auto k = ed::decodeMmKitAll(dump))
					mm.push_back(std::move(*k));
		if(auto sets = pairs(g_original, md, mm); !sets.empty())
			return sets;

		std::vector<ed::MdPattern> mdPatterns;
		std::vector<ed::MmPattern> mmPatterns;
		starterContent(md, mdPatterns);
		monomachineStarter(mm, mmPatterns);
		return pairs(g_own, md, mm);
	}

	void provideStarterSets()
	{
		using Md = deskCore::Starters<ed::MdKit>;
		using Mm = deskCore::Starters<ed::MmKit>;
		Md::provide([]
		{
			Md::Sets kits;
			for(auto& s : starterSets())
				kits.emplace_back(std::move(s.name), std::move(s.machinedrum));
			return kits;
		});
		Mm::provide([]
		{
			Mm::Sets kits;
			for(auto& s : starterSets())
				kits.emplace_back(std::move(s.name), std::move(s.monomachine));
			return kits;
		});
	}
}
