#pragma once

#include "mmDeskAdapter.h"
#include "mmDeskModel.h"
#include "mmRecv.h"
#include "mmWaveRecv.h"

#include "deskCore/deskDesk.h"
#include "deskCore/deskMod.h"
#include "deskCore/deskSetup.h"
#include "deskCore/deskSolo.h"

#include "elektronData/json.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace mmDesk
{
	// The Monomachine Editor behind its page (MM OS 1.32B, P6): deskCore's Desk (the same core,
	// router and adapter seam as the Machinedrum's; here the edits are whole documents) plus what is
	// the Monomachine's own: the app modulators (deskCore's ModEngine, as the MD's) and the device
	// facts it forwards to its adapter. Single-threaded.
	class Desk final : public deskCore::Desk<MmModel, MmAdapter>
	{
	public:
		using Bytes = std::vector<uint8_t>;
		using Value = elektronData::json::Value;
		using Probe = MmAdapter::Probe;
		using Adapter = MmAdapter;
		using Profile = mmDesk::Profile;
		using DevicePort = mmDesk::DevicePort;

		// The device edge (the engine's) plus the page and the project's setup store.
		struct Port
		{
			DevicePort device;
			std::function<void(const Value&)> toPage;
			// The app modulators or the solo changed: keep them with the project (g_mmSetupSpec).
			std::function<void(const Value& _setup)> saveSetup;
			// After every ready of a page, once the desk has published its own documents.
			std::function<void()> ready;
		};

		// With the Monomachine adapter both engines use (MmMachine), for this profile.
		explicit Desk(Port _port, const Profile& _profile = emulatorProfile());
		Desk(std::unique_ptr<MmAdapter> _adapter, Port _port);

		static std::unique_ptr<MmAdapter> defaultAdapter(const Profile& _profile, const DevicePort& _device);

		void onTelemetry(const Telemetry& _t);
		// md::MmTelemetry's working-kit region: [0] kit number, [5..] the raw kit.
		// Device facts; what they change goes out at once, as with the MD's.
		void onWorkingKit(const Bytes& _region) { machine().onWorkingKit(_region); flush(); }
		// HW MIDI: what the machine sent, whole messages: SysEx, and the CCs of its DATA knobs and levels
		void onWire(uint8_t _baseChannel, const Bytes& _message);
		void setProbe(Probe _probe) { machine().setProbe(_probe); flush(); }
		// B-210: the host's transport stopped (or its MIDI Stop came), and runs again (MmAdapter::onHostStop)
		void onHostStop() { machine().onHostStop(documents()); flush(); }
		void onHostPlay() { machine().onHostPlay(); flush(); }
		// The setup stored with the project (the bare mm-desk/modulators with its solo, or mm-desk/setup): what of it
		// this version can use, the default for the rest (never the previous project's); errors say what was left out.
		std::vector<std::string> loadSetup(const Value& _setup);

		// MIDI Learn (0.8): the learned CCs, part of the setup (the same contract as the Machinedrum desk's). setMappings keeps
		// them with the project.
		const std::vector<deskCore::LearnMapping>& mappings() const { return m_mappings; }
		// I-070: AUTO RECEIVE (part of the setup): a user-data dump from the host's MIDI in goes to the machine the way
		// IMPORT SYSEX sends it (SYSEX RECV). The session captures those dumps while this is on and the engine is the emulator.
		bool autoReceive() const { return m_autoReceive; }
		void setMappings(std::vector<deskCore::LearnMapping> _mappings);

		// MIDI Learn's global targets (B-169), by id (append-only: a saved project names them): the tempo (0), the
		// active global's MASTER TUNE (1), the five MULTI ENV values ATK DEC SUS REL PORT (2-6) and the playing pattern's
		// SWING (7); part 2: the pattern's TRANSPOSE (8), the 12 tracks' TRANSPOSE SCALE KEY, ARPEGGIATOR (every value and step),
		// ASSIGN (the five sources' rows, MIRROR HPF LPF) and the six MIDI tracks (the MIDI page, CC numbers, channel); the full
		// list is in mmDesk.cpp. The tracks' DATA pages (FX included) and levels are the track targets.
		static const std::vector<deskCore::LearnGlobalSpec>& learnGlobals();

		bool isReady() const { return isInputReady(); }
		// The adapter's status line (Machine::status), read for tests and diagnostics.
		std::string recvState() const { const auto s = status(); const auto* v = s.find("recv"); return v && v->isString() ? v->asString() : std::string(); }
		bool recvParked() const { const auto s = status(); const auto* v = s.find("parked"); return v && v->isBool() && v->asBool(); }
		std::optional<elektronData::MmPattern> pattern(uint8_t _slot) const;
		// The stored slot (what a dump holds).
		std::optional<elektronData::MmKit> kit(uint8_t _slot) const;
		// The kit that plays, as the machine holds it (with the live edits it took).
		std::optional<elektronData::MmKit> workingKit() const;
		std::optional<elektronData::MmSong> song(uint8_t _slot) const;
		std::optional<elektronData::MmGlobal> global(uint8_t _slot) const;
		// What the default adapter (MmMachine) knows plays, for tests and diagnostics; -1 for another
		// adapter. Not part of MmAdapter: the machine document and the adapter's context carry it.
		int currentPattern() const;
		int currentKit() const;
		int currentSong() const;
		int currentGlobal() const;
		size_t loaded() const { const auto s = status(); const auto* v = s.find("loaded"); return v && v->isNumber() ? static_cast<size_t>(v->asNumber()) : 0; }
		double lastRoundTripMs() const { const auto s = status(); const auto* v = s.find("roundTripMs"); return v && v->isNumber() ? v->asNumber() : -1; }

		// The Owner::Setup ops the desk has a function for (checked against the table).
		static std::vector<std::string> setupOps();

	protected:
		const std::vector<deskCore::LearnGlobalSpec>& learnGlobalSpecs() const override { return learnGlobals(); }
		std::optional<int> learnGlobalValue(int _id, const Value& _state) const override;
		Value learnGlobalMessage(int _id, int _value, const Value& _state) const override;
		bool learnPlaying() const override;
		Value learnRecordMessage() const override;
		Value learnMuteMessage(int _track, const Value& _state) const override;

	private:
		void onSetup(const Value& _message) override;
		void onReadyExtra() override { publishModulators(); publishSolo(); }
		// The page dropped its solo with the rest: the project's is said again (B-123).
		void onStartOver() override { publishSolo(); }
		void publishModulators();
		void setSolo(const Value& _message);
		void publishSolo();
		void publishAutoReceive();
		// The setup the project keeps (g_mmSetupSpec): the modulators and the page's solo.
		Value setupDoc() const;
		void runModulators();

		std::function<void(const Value&)> m_saveSetup;
		deskCore::ModEngine m_mods;
		bool m_follow = false;	// I-003: the selected track follows the last played
		bool m_autoReceive = deskCore::g_autoReceiveDefault;	// I-070
		deskCore::SoloMemo m_solo;	// the page's solo and the mutes the person had before it
		std::vector<deskCore::LearnMapping> m_mappings;	// MIDI Learn
		bool m_mappingsKept = false;	// the member is written even when empty (deskSetup.h, mappingsKept)
	};

	// The Monomachine's links address its six synth tracks' DATA pages (page * 8 + index) and levels.
	constexpr deskCore::ModLimits g_mmModLimits{"mm-desk/modulators", 21, 63};
	// Its setup: the modulators and the solo of its tracks, 12 of the machine and T7-T16 (no knob rows), written in the 0.x shape (the bare
	// mm-desk/modulators with "solo" beside it) so 0.7 reads 1.0 projects; mm-desk/setup is read too, and written once a
	// member needs the wrapper.
	// The learn model: 6 synth tracks, 8 pages (the 7 DATA pages and the level), 8 values a page.
	// plus the global targets (B-169): the tempo, the master tune, the multi envelope, the pattern's swing (Desk::learnGlobals)
	// and the actions a button or a pad presses (591 on, deskCore::addLearnActions)
	constexpr int g_mmLearnGlobals = 591 + deskCore::learnActionCount(12);	// mmDeskTest checks it against Desk::learnGlobals()
	constexpr deskCore::SetupSpec g_mmSetupSpec{"mm-desk/setup", g_mmModLimits, 22, false, true, {6, 8, 8, g_mmLearnGlobals}};
}
