#pragma once

#include "deskCore/deskMod.h"
#include "deskCore/deskSetup.h"
#include "deskCore/deskSolo.h"

#include "elektronData/json.h"

#include <string>
#include <vector>

namespace mdDesk
{
	// The app modulators are deskCore's (shared with the Monomachine); the MD's links address the
	// 16 tracks' 24 kit parameters.
	using deskCore::ModSetup;
	using deskCore::ModSource;
	using deskCore::ModLink;
	using deskCore::ModEngine;
	using deskCore::g_modCcPerSecond;
	using deskCore::modSetupFromJson;
	using deskCore::modSetupToJson;
	constexpr deskCore::ModLimits g_mdModLimits{"md-desk/modulators", 15, 23};

	// The editor's setup kept with the project (deskCore::DeskSetup): the app modulators, the Control workspace's eight
	// knob-row CCs and the solo, as the "md-desk/setup" document.
	using deskCore::DeskSetup;
	using deskCore::validateKnobCcs;
	// The learn model: 16 tracks, no DATA pages, 25 parameters (the 24 kit values and the level: StudioLink's indices 0-24)
	// plus the global targets (B-169): the master effects, the tempo, the pattern's swing and accent, the LFO pages and the
	// actions (Desk::learnGlobals)
	constexpr int g_mdLearnGlobals = 35 + 16 * 5 + deskCore::learnActionCount(16);
	constexpr deskCore::SetupSpec g_mdSetupSpec{"md-desk/setup", g_mdModLimits, 16, true, false, {16, 0, 25, g_mdLearnGlobals}};

	// A project's setup: what this version can use (deskCore::setupFromJson); errors carry JSON paths.
	inline DeskSetup deskSetupFromJson(const elektronData::json::Value& _doc, std::vector<std::string>& _errors)
	{
		return deskCore::setupFromJson(_doc, g_mdSetupSpec, _errors);
	}
	inline elektronData::json::Value deskSetupToJson(const DeskSetup& _setup) { return deskCore::setupToJson(_setup, g_mdSetupSpec); }
}
