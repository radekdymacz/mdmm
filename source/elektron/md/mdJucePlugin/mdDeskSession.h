#pragma once

#include "mdLinkSession.h"
#include "mdKitTrace.h"
#include "mdMidiIn.h"
#include "mdMidiLearnCommands.h"
#include "mdPageSpec.h"
#include "mdRomInstall.h"
#include "mdSyxWork.h"

#include "deskCore/deskCapabilities.h"
#include "deskCore/deskCommands.h"
#include "deskCore/deskLcd.h"
#include "deskCore/deskLifecycle.h"
#include "deskCore/deskSetup.h"

#include "deskHost/deskHost.h"

#include "deskWire/deskWire.h"

#include "elektronData/json.h"
#include "elektronData/mdJson.h"
#include "elektronData/mdKit.h"
#include "elektronData/mmJson.h"
#include "elektronData/mmKit.h"

#include "juce_events/juce_events.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace mdJucePlugin
{
	class AudioPluginAudioProcessor;
	pluginLib::Processor& pluginProcessorOf(AudioPluginAudioProcessor& _processor);
	LearnRouter& learnRouterOf(AudioPluginAudioProcessor& _processor);
	// B-205 (0.9.1): the host parameter Knob _index + 1 (null: none)
	ControlKnob* controlKnobOf(AudioPluginAudioProcessor& _processor, size_t _index);
	// MIDI Learn: the model without the parameters the audio thread cannot move (the controller's), and a track's plug-in
	// parameter by name when it takes the realtime host-automation path (null: none, or not realtime)
	MidiLearnCommands::Model learnModelOf(AudioPluginAudioProcessor& _processor, MidiLearnCommands::Model _model);
	pluginLib::Parameter* learnParameterOf(AudioPluginAudioProcessor& _processor, const std::string& _name, int _track);
	// Learn is off while the HW MIDI engine runs (the host's MIDI in is the machine's own MIDI out): why, "" when it is on
	std::string learnPausedReason(AudioPluginAudioProcessor& _processor);
	double sessionNowMs();
	uint64_t midiInCountOf(AudioPluginAudioProcessor& _processor);	// messages from outside to the machine (MIDI monitor)

	// The session's pace. One step every 8 ms while a page is up (or a .syx import runs): the playhead (the app
	// modulators move on its steps) is looked at faster than the fastest step (300 BPM at 2X: 25 ms). With no page
	// (an editor closed: the usual case for most instances of a DAW project) one step every g_idleStepMs, standing
	// for that many 8 ms steps (its span), so every period below keeps its length in ms (1.0 review: 125 wake-ups a
	// second per closed instance were the message thread's for nothing). The host's automation and MIDI reach the
	// machine on the audio thread either way; the session only mirrors them into its documents, a little later.
	// The rest is periods in ms.
	constexpr double g_stepMs = 8;
	constexpr double g_idleStepMs = 64;
	constexpr double g_deskTickMs = 32;			// the desk's own work, about 30 Hz
	constexpr double g_lcdMs = 64;				// the machine's screen while it starts, about 15 Hz
	constexpr double g_engineChoicesMs = 1000;	// whether the engines are available (a MIDI out appeared)
	constexpr double g_followHostMs = 2000;		// in a DAW: the machine's global follows the host (followHost)
	constexpr double g_hostTempoMs = 100;		// B-030: the host's tempo, published to the page when it changed

	// B-030: the host's tempo for the page (a "host" message: {bpm, follows}), when the host reports one and it
	// moved, or the page is new. Pure: the decision only (mdDeskSetupStateTest checks it).
	struct HostTempo
	{
		double published = -1;	// the last bpm sent, -1 none (a new page)

		// The message to send now, or nothing: _bpm 0 = no host reports a tempo.
		std::optional<double> next(const double _bpm)
		{
			if(_bpm <= 0 || !(_bpm < 1000))
				return std::nullopt;
			const double rounded = std::round(_bpm * 100) / 100;
			if(published >= 0 && std::abs(rounded - published) < 0.005)
				return std::nullopt;
			published = rounded;
			return rounded;
		}
	};

	bool followsHost(AudioPluginAudioProcessor& _processor);
	double hostBpmOf(AudioPluginAudioProcessor& _processor);
	// Ableton Link: the standalone app's clock (null in a plug-in), its session logic on it, the sound card's latency
	std::unique_ptr<LinkSession> makeLinkSession(AudioPluginAudioProcessor& _processor, std::function<void(const LinkSession::Value&)> _toDesk,
		std::function<void(const LinkSession::Value&)> _toPage, std::function<void(const std::string&)> _log);
	void setLinkLatency(AudioPluginAudioProcessor& _processor);
	constexpr double g_linkMs = 64;
	constexpr double g_linkLatencyMs = 1000;
	// B-035: how the host runs the plug-in's audio, for the start-up card ({"type":"audioRun", ...}), once the
	// processor has a second's sample; nothing before.
	std::optional<elektronData::json::Value> audioRunOf(AudioPluginAudioProcessor& _processor);
	constexpr double g_audioRunMs = 1000;
	// I-018: the CPU meter's reading for the top bar ({"type":"cpuLoad", ...}): the share of the audio blocks'
	// budget processBlock spends, smoothed, the worst block of the last seconds, and the details the meter's popover
	// shows (realtime ratio, rate and block size, the speed-ups, Rosetta). A few times a second while the page is up.
	elektronData::json::Value cpuLoadOf(AudioPluginAudioProcessor& _processor);
	constexpr double g_cpuLoadMs = 250;
	// I-021: the LCD's output meter and volume ({"type":"outputLevel","peakL","peakR","clip","gainDb"}): the main
	// output's left and right peaks since the last one, after the output gain, whether any output clipped, and the gain
	// in dB (null: off). As often as cpuLoad.
	elektronData::json::Value outputLevelOf(AudioPluginAudioProcessor& _processor);
	// I-024: {"type":"machineMemory", keep, available, saved, note} for the engine menu's KEEP MEMORY and START FROM
	// FACTORY MEMORY (doc/modern-ux/DESIGN-machine-memory.md)
	elektronData::json::Value machineMemoryOf(AudioPluginAudioProcessor& _processor);
	void machineMemorySampleStoredOf(AudioPluginAudioProcessor& _processor);
	// The Machinedrum's +Drive: {"type":"plusDrive", offered, present, bytes, ok, text, busy, stopFirst, snapshots, banks,
	// snapshot, bank}; text: the outcome of the change just made (empty in the message that only says how the drive is);
	// snapshots and banks: the used slots, once the drive is formatted; snapshot, bank: what the machine works on.
	elektronData::json::Value plusDriveOf(AudioPluginAudioProcessor& _processor, bool _ok, const std::string& _text);
	// I-021: the page's volume (outputGain {db}): the processor's output gain (mdOutputLevel.h's range)
	void setOutputGainDb(AudioPluginAudioProcessor& _processor, double _db);
	// the page's click message as the machine's commands (md::DeskDevice::clickCommand); false: no machine takes them
	bool sendClick(AudioPluginAudioProcessor& _processor, const elektronData::json::Value& _message);
	constexpr double g_outputLevelMs = 250;
	// 0.6 (GLOBAL › Map editor › LEARN, I-002): a note on that reached the plug-in from outside, as the page's
	// {"type":"midiIn","ch","note","vel"} (ch 0-15). Every step, at most g_midiInPerStep of them (a full queue drops the
	// rest: they are hints).
	elektronData::json::Value midiInOf(const midiIn::Note& _note);
	constexpr int g_midiInPerStep = 16;
	// I-002, B-062: the notes held from outside, as the page's {"type":"midiHeld","notes":[{ch, note}...]} (by channel,
	// low to high; the page lights those on the channels the machine plays): when they changed, looked at every g_midiHeldMs (a burst is one message), and once for a new page.
	elektronData::json::Value midiHeldOf(const midiIn::Notes& _notes);
	midiIn::Notes heldMidiNotesOf(AudioPluginAudioProcessor& _processor);
	constexpr double g_midiHeldMs = 32;
	// 0.8 (WP3): the MIDI monitor's counts ({"type":"midiStats","directions":{inHost, inFirmware, outMachine, outHost:
	// {total, types, channels}},"dropped":{scheduled, external, allocation}}), once a second while the page is up (no lock:
	// relaxed atomics, mdMidiMonitor.h). The pages do not read it yet (the monitor panel is WP4's).
	elektronData::json::Value midiStatsOf(AudioPluginAudioProcessor& _processor);
	constexpr double g_midiStatsMs = 1000;
	constexpr double g_plusDriveMs = 500;		// the +Drive's facts compared (a message only when they changed)

	// I-032 (0.8, WP9): the Mix page's output meters ({"type":"mixLevels","pairs":[{"on","clip","peak":[L,R],"rms":[L,R]} x3]},
	// pairs A/B, C/D, E/F; dBFS to 0.1 dB, -96 for silence; the largest |sample| and the RMS since the last message), sent
	// every g_mixLevelsMs only between the page's mixMeters on and off. Lock-free atomics (two windows, see mdMixMeters.h) (mdMixMeters.h), no lock.
	elektronData::json::Value mixLevelsOf(AudioPluginAudioProcessor& _processor);
	constexpr double g_mixLevelsMs = 40;

	// P7: whether the machine follows the host's tempo and transport: in a DAW's plug-in only.

	// Due on the session's first step, then once every _periodMs (_tick counts 8 ms steps from 1). _span: the 8 ms
	// steps this one stands for (1 with a page up, g_idleStepMs / g_stepMs without one): due when the period fell on
	// any of them.
	constexpr bool due(const uint64_t _tick, const double _periodMs, const uint64_t _span = 1)
	{
		const auto n = std::max<uint64_t>(1, static_cast<uint64_t>(_periodMs / g_stepMs + 0.5));
		if(_tick == 0)
			return false;
		const uint64_t last = _tick - 1;								// the steps from 0: (last - span, last]
		const uint64_t first = last + 1 > _span ? last + 1 - _span : 0;
		return first == 0 || last / n != (first - 1) / n;
	}

	// The editor's session (P6), owned by the processor: the desk (core, Machine adapter, the
	// editor's setup), the engine that feeds it (the device edge and its facts: the emulator, or a
	// machine over the plug-in's MIDI) and the plug-in's own commands (deskHost's table: MIDI learn,
	// the engine map, the ROM folder, the page's MIDI). It lives as long as the plug-in instance, so
	// documents, undo, the clipboard, pushes in flight, the engine choice and the app modulators
	// survive the editor window. A page view attaches to it and detaches when the window closes.
	// Message thread only.
	class DeskSession : juce::Timer
	{
	public:
		using Value = elektronData::json::Value;
		using ToPage = std::function<void(const Value&)>;

		explicit DeskSession(AudioPluginAudioProcessor& _processor);
		~DeskSession() override;

		DeskSession(const DeskSession&) = delete;
		DeskSession& operator=(const DeskSession&) = delete;

		// The Machinedrum or Monomachine session for the processor's model, built and then started
		// (its steps begin once it is whole).
		static std::unique_ptr<DeskSession> create(AudioPluginAudioProcessor& _processor);

		void attach(ToPage _toPage);
		void detach();

		// A page message: the desk's commands (the model's table) and the plug-in's session rows
		// (deskHost's table, actor Session).
		virtual void onPageMessage(const Value& _message) = 0;
		// The page started again without saying so in a message (Linux: WebPageHost's restart): everything once more,
		// as on its ready.
		void republish();
		// One step of the session: the engine's facts in, the desk's work, the page's messages out.
		// The timer calls it; tests call it directly.
		virtual void step() = 0;
		// One line of state for the diagnostics log.
		virtual std::string status() const = 0;
		// B-035: the desk's lifecycle ("booting", "ready", ...), for the start-up log.
		virtual std::string lifecycleName() const = 0;
		// The page the editor window shows for this session (data: the file, its log, its self-tests).
		virtual const PageSpec& pageSpec() const = 0;

		void toPage(const Value& _message) const;
		AudioPluginAudioProcessor& processor() const { return m_processor; }
		// P7: a firmware file the user chose or dropped on the window: checked (md::checkRom), copied into
		// the ROM folder (never over another file), and the machine started again with it. The page hears
		// {"type":"romInstall", ok, text}. Nothing leaves this computer.
		void installRom(const juce::File& _file);
		// P7: a .syx the user chose or dropped: its preview for the page (syxPreview); and the documents the
		// editor holds written to a .syx (syxExport; 0.6: _request is the page's syxExport command, its kinds and
		// ranges, the Monomachine's waveforms read from the machine first). The model's session does both.
		virtual void openSyx(const juce::File& _file) = 0;
		virtual void exportSyx(const juce::File& _file, const elektronData::json::Value& _request) = 0;
		// P9: a sample file (WAV, AIFF) the user chose for UW ROM slot _slot. The Machinedrum's session
		// sends it (sampleLoad messages follow); a model without a sampler ignores it.
		virtual void loadSampleFile(uint8_t _slot, const juce::File& _file) { (void)_slot; (void)_file; }
		// 0.9 wave 2: a file for the DigiPRO manager's Load into position _wave (.syx, WAV, AIFF): its preview (waveFile)
		virtual void openWaveFile(uint8_t _wave, const juce::File& _file) { (void)_wave; (void)_file; }
		// The Machinedrum's +Drive as a file (plusDriveFile): saved to _file, or loaded from it (the machine restarts); a
		// plusDrive message says how it went
		void plusDriveFile(const juce::File& _file, bool _save) const;
		// 0.9: a slot's samples, or a bank's, written as WAV files (sampleExport): _target is the file, or the folder for all of
		// a bank's; the page hears {"type":"sampleExport"}. A model without a sampler ignores it.
		virtual void exportSamples(const juce::File& _target, const elektronData::json::Value& _request) { (void)_target; (void)_request; }

	protected:
		void reply(const Value& _message, bool _ok, const std::string& _note) const;
		void revealRomFolder(const Value& _message) const;
		// LOAD ROM: {"type":"romInfo", installed, name, os, size, file, folder, inFolder} for the page's firmware
		// dialog; REMOVE moves an image out of the way (nothing is deleted).
		void romInfo(const Value& _message) const;
		// REMOVE moves the named (default: the running) image to the folder "removed" inside the ROM folder, nothing is
		// deleted; USE ROM makes the named image the one this instance runs (saved with the project) and restarts it.
		void removeRom(const Value& _message);
		void plusDrive(const Value& _message) const;	// create or remove it
		void plusDriveSlot(const Value& _message) const;	// one snapshot or sample bank of it
		void useRom(const Value& _message);
		bool restartOnChosenRom(bool _keepProject, std::string& _note);
		// The built-in engines: our own (NativeDevice) or the ROM's machine, each with its own content. The one that stops
		// leaves it with the project: our own's is the chunk NATV, the ROM project is held (DeskHost::holdState) and comes
		// back with its machine. False: nothing changed, _note says why.
		bool chooseMachine(bool _own, std::string& _note);
		// USE and LOAD ROM while the person has chosen our own engine: the held project may need another firmware
		bool heldProjectNeedsOther(const std::string& _romName, std::string& _why) const;
		// Which built-in engine the processor runs: our own or the ROM's machine; none: neither (a stand-in)
		std::optional<bool> ownEngineRuns() const;
		void romsChanged() const { m_romThere.reset(); }
	public:
		// A ROM of this model to start (looked for once, then again after something changed the folder: romsChanged)
		bool romThere() const;
		// A line for the editor's log (diagnostics builds); set by the window while it is open.
		void setLog(std::function<void(const std::string&)> _log) { m_log = std::move(_log); }
	protected:
		void log(const std::string& _line) const { if(m_log) m_log(_line); }
		bool logs() const { return static_cast<bool>(m_log); }
		virtual void onAttach() {}
		virtual void onDetach() {}

		AudioPluginAudioProcessor& m_processor;

		// The 8 ms steps one step stands for now (its timer's interval): 1 while a page is up.
		uint64_t stepSpan() const
		{
			const auto ms = getTimerInterval();
			return ms > 0 ? std::max<uint64_t>(1, static_cast<uint64_t>(ms / static_cast<int>(g_stepMs))) : 1;
		}
		// Something runs that needs the fast pace without a page (a .syx import, messages waiting for a real machine's
		// wire): the model's session says.
		virtual bool needsPace() const { return false; }
	public:
		// The step interval the session wants now: 8 ms with a page or work that needs it, g_idleStepMs without.
		int paceMs() const { return static_cast<int>(m_toPage || needsPace() ? g_stepMs : g_idleStepMs); }
	protected:

	private:
		void timerCallback() override
		{
			step();
			pace();
		}
		// 8 ms with a page (or work that needs it), g_idleStepMs without
		void pace()
		{
			const auto want = paceMs();
			if(getTimerInterval() != want)
				startTimer(want);
		}

		mutable std::optional<bool> m_romThere;
		ToPage m_toPage;
		std::function<void(const std::string&)> m_log;
	};

	// The editor's setup kept with the project (the processor's setup chunk), for either model: the
	// session saves into it and hears when a project restore replaced it. Its own saves are not
	// restores.
	class SetupStore
	{
	public:
		using Value = elektronData::json::Value;

		explicit SetupStore(AudioPluginAudioProcessor& _processor) : m_processor(_processor) {}

		void save(const Value& _setup);
		// The project's setup text when it changed outside the session since the last call (the first
		// call: the project's); "" when the project keeps none.
		std::optional<std::string> restored();
		// An alpha project's "MDLN" text (read only; DeskHost::legacyMapping), "" when it has none or it was imported
		std::string legacyMapping() const;
		void clearLegacyMapping();

	private:
		AudioPluginAudioProcessor& m_processor;
		std::optional<uint32_t> m_seen;
	};

	// The plug-in's MIDI in and out as a wire, for as long as it lives: while it does, the
	// processor's MIDI goes to the wire (external MIDI on), not to the emulated device. An engine
	// on a wire owns one, so the routing follows the engine and no one else decides it.
	class PluginWire
	{
	public:
		explicit PluginWire(AudioPluginAudioProcessor& _processor);
		~PluginWire();

		PluginWire(const PluginWire&) = delete;
		PluginWire& operator=(const PluginWire&) = delete;

		deskWire::MidiWire& wire() { return m_wire; }

	private:
		AudioPluginAudioProcessor& m_processor;
		deskWire::MidiWire m_wire;
	};

	// Whether an engine can be chosen now, and why not.
	struct Availability
	{
		bool available = true;
		std::string reason;
	};

	// An engine on the plug-in's MIDI: the host or the plug-in's own ports must give a MIDI out.
	Availability midiOutAvailability(const DeskSession& _session);
	// The ROM's machine: where a ROM is
	Availability romAvailability(const DeskSession& _session);

	// An engine of the engine map, for a model (P6): the device edge its desk's adapter talks to and
	// the facts it feeds the desk. Engines queue what the device says and hand it over in step():
	// nothing reaches the desk outside the session's step. A third engine is one class implementing
	// this plus one record; an engine with its own protocol also gives its own adapter.
	template<typename DeskT>
	class Engine
	{
	public:
		using DevicePort = typename DeskT::DevicePort;
		using Adapter = typename DeskT::Adapter;
		using Profile = typename DeskT::Profile;
		virtual ~Engine() = default;

		virtual DevicePort device() = 0;
		// The adapter for this engine: the model's own over device() unless the engine speaks another
		// protocol.
		virtual std::unique_ptr<Adapter> adapter(const Profile& _profile) { return DeskT::defaultAdapter(_profile, device()); }
		// Feed the desk what the device said since the last step (sysex, telemetry, memory, probes,
		// its screen). _tick counts the session's 8 ms steps (g_stepMs) from 1, _span the ones this step stands for;
		// due() makes periods of them.
		virtual void step(DeskT& _desk, uint64_t _tick, uint64_t _span) = 0;
		// What the device says about the firmware now (Running for a wire: its replies decide).
		virtual deskCore::LifeFacts::Probe probe() = 0;
		// Messages still wait for a real machine's wire (DinPacer: one leaves a step once the wire is free, so the
		// session keeps its 8 ms pace without a page until they are out). The emulator: never.
		virtual bool wireBusy() { return false; }
		// The machine's global base channel as the adapter last told the port (0 until it has): the channels from it carry
		// the machine's CC map, which a learned mapping can hide (MIDI Learn's overrides).
		virtual int baseChannel() const { return 0; }
		// The machine's own LCD while it runs, and a key of its panel (the +Drive panel's names). False: not this engine's.
		virtual bool panelScreen(bool _on) { (void)_on; return false; }
		virtual bool panelKey(const std::string& _key) { (void)_key; return false; }
	};

	// One engine of the engine map: its profile (id, label, what it offers), how to make it and
	// whether it can be chosen now (none: always). EngineT is what make() returns, typed: a
	// SessionOf<DeskT, EngineT> holds these, so currentEngine() needs no cast (below).
	template<typename DeskT, typename EngineT = Engine<DeskT>>
	struct EngineRecord
	{
		static_assert(std::is_base_of_v<Engine<DeskT>, EngineT>, "EngineRecord's EngineT must derive from Engine<DeskT>");
		using Profile = typename DeskT::Profile;
		Profile profile;
		std::function<std::unique_ptr<EngineT>(DeskSession&)> make;
		std::function<Availability(const DeskSession&)> available;
		std::string menu;	// its entry in the engine menu (empty: the profile's label)
	};

	// The engine map's built-in entries: the ROM's machine and our own engine
	constexpr const char* g_romEngine = "emu";
	constexpr const char* g_ownEngine = "own";

	// The session for one model (P6: one class for both editors). The engine map, the plug-in's
	// commands, the setup store and the step are here; a model gives its engines, its learnable
	// parameters, its page and its default setup, and adds what is its own (the page's MIDI).
	// EngineT is the model's own engine base (Engine<DeskT> unless the model adds to it, e.g. the
	// MM's MmEngine for its page MIDI): currentEngine() returns it typed, so a model that needs
	// more than device()/step()/probe() casts once here rather than at every call site.
	template<typename DeskT, typename EngineT = Engine<DeskT>>
	class SessionOf : public DeskSession
	{
	public:
		static_assert(std::is_base_of_v<Engine<DeskT>, EngineT>, "SessionOf's EngineT must derive from Engine<DeskT>");

		using Record = EngineRecord<DeskT, EngineT>;
		using Action = deskHost::Action;

		// _defaultSetup: what a project without a setup gets (none: the desk keeps its own).
		SessionOf(AudioPluginAudioProcessor& _processor, std::vector<Record> _engines, MidiLearnCommands::Model _learn,
			PageSpec _page, std::optional<Value> _defaultSetup)
			: DeskSession(_processor)
			, m_engines(std::move(_engines))
			, m_setup(_processor)
			, m_defaultSetup(std::move(_defaultSetup))
			// only the parameters the audio thread can move through the realtime host-automation path are learnable
			, m_learn(learnRouterOf(_processor), learnModelOf(_processor, std::move(_learn)),
				learnHost(), [this](const Value& _m) { toPage(_m); })
			, m_page(std::move(_page))
			, m_followHost(followsHost(_processor))
		{
			m_engine = m_record->make(*this);
			m_desk = std::make_unique<DeskT>(m_engine->adapter(m_record->profile), port());
			m_desk->setExtras(processor().extras());
			// What the machine does now, before the page's first document: a machine still being prepared is
			// "loading" from the start, never addressed as a running one (B-003).
			m_desk->setProbe(m_engine->probe());
			// B-019: a .syx import reads back what the machine took from the dumps it sends
			m_desk->setSysexTap([this](const std::vector<uint8_t>& _m) { m_syx.onMachineSysex(_m); });
			m_choices = choices();
			m_desk->setEngines(m_choices);
			restoreSetup();
			startLink();
		}

		void onPageMessage(const Value& _message) override
		{
			if(deskCore::opOf(_message) == "ready")
				romsChanged();
			// a page that starts says again whether it shows Mix (mixMeters), so the meters stop until it does
			if(deskCore::opOf(_message) == "ready")
			{
				stopMixMeters();
				m_engine->panelScreen(false);
			}
			if(logs())
				m_kitTrace.command(_message, sessionNowMs());
			if(m_desk->onPageMessage(_message))
				return;
			const auto* row = deskHost::commands().find(deskCore::opOf(_message));
			if(!row)
			{
				reply(_message, false, "unknown command " + deskCore::opOf(_message));
				return;
			}
			if(row->handler.actor != deskHost::Actor::Session)
			{
				reply(_message, false, "the editor window acts on " + deskCore::opOf(_message));
				return;
			}
			if(const auto errors = deskHost::Table::check(*row, _message); !errors.empty())
			{
				reply(_message, false, errors.front());
				return;
			}
			// 0.6 (wave 6): the SysEx rows the session runs (mdSyxWork.h); a factory reset is the model's
			if(m_syx.handle(*m_desk, _message, [this](const Value& _m, const bool _ok, const std::string& _n) { reply(_m, _ok, _n); },
				[this](const Value& _m) { toPage(_m); }))
				return;
			switch(row->handler.action)
			{
			case Action::Engine: setEngine(_message); break;
			case Action::RecheckFirmware: recheckFirmware(_message); break;
			case Action::RevealRomFolder: revealRomFolder(_message); break;
			case Action::RomInfo: romInfo(_message); break;
			case Action::RemoveRom: removeRom(_message); break;
			case Action::UseRom: useRom(_message); break;
			case Action::MachineReset: machineReset(_message); break;
			case Action::Midi: onMidi(_message); break;
			case Action::Click:
			{
				const bool ok = sendClick(processor(), _message);
				reply(_message, ok, ok ? "" : "The click needs the machine in the editor, and it does not run now.");
				break;
			}
			case Action::OutputGain:
				// the next outputLevel message (within g_outputLevelMs) brings the gain back to the page
				setOutputGainDb(processor(), _message.find("db")->asNumber());
				reply(_message, true, "");
				break;
			case Action::MixMeters:
				{
					const bool on = _message.find("on")->asBool();
					if(on && !m_mixMeters)
						processor().takeMixLevels();	// what an earlier window left is stale: the first message is of now
					m_mixMeters = on;
				}
				processor().setMixMeterWanted(m_mixMeters);
				reply(_message, true, "");
				break;
			case Action::Link:
			{
				const auto why = m_link ? m_link->command(_message, linkFacts()) : std::string("LINK is the standalone app's: a plug-in follows its host.");
				reply(_message, why.empty(), why);
				break;
			}
			case Action::MemoryKeep:
				processor().setKeepMachineMemory(_message.find("on")->asBool());
				reply(_message, true, "");
				break;
			case Action::Extras:
				processor().setExtras(_message.find("on")->asBool());
				m_desk->setExtras(processor().extras());
				reply(_message, true, "");
				break;
			case Action::MemoryFactory:
			{
				std::string note;
				const bool ok = processor().startFromFactoryMemory(note);
				reply(_message, ok, note);
				break;
			}
			case Action::PlusDrive: plusDrive(_message); break;
			case Action::PlusDriveSlot: plusDriveSlot(_message); break;
			case Action::PanelScreen: panelScreen(_message); break;
			case Action::PanelKey:
			{
				const auto key = _message.find("key")->asString();
				const bool ok = m_engine->panelKey(key);
				m_panelUsed |= ok && key == "enter";	// only ENTER loads or stores
				reply(_message, ok, ok ? "" : "The machine's panel takes no keys now.");
				break;
			}
			case Action::LearnStart:
			case Action::LearnAdd:
			case Action::LearnCancel:
			case Action::LearnRemove:
			case Action::LearnInvert: m_learn.handle(row->handler.action, _message); break;
			case Action::KnobTurn:
				m_learn.knobTurned(static_cast<size_t>(_message.find("k")->asNumber()),
					static_cast<uint8_t>(_message.find("v")->asNumber()));
				reply(_message, true, "");
				break;
			default: break;	// the window's rows (actor Window, above)
			}
		}

		void step() override
		{
			// the 8 ms steps this one stands for (more than one without a page: g_idleStepMs)
			const auto span = stepSpan();
			const auto t = m_tick += span;
			const auto due = [t, span](const double _periodMs) { return mdJucePlugin::due(t, _periodMs, span); };
			m_learn.step();	// MIDI Learn: the captured CCs, the table, the host's notification (nothing when the switch is off)
			m_engine->step(*m_desk, t, span);
			if(const auto text = m_setup.restored())
				loadSetup(*text);
			if(due(g_engineChoicesMs))
				publishChoices();
			if(m_desk->pageSeen() && due(g_deskTickMs))
				m_desk->tick();
			traceKit();
			// P7: in a DAW the host's tempo and transport reach the machine as MIDI clock, Start and Stop
			// (synthLib::MidiClock); the machine follows them only with its global set for it. The model
			// says how (hostFollowing), the adapter sets it without an undo step; ready machines only.
			// P7, B-019: a .syx import goes to the machine as it is, a few messages at a time while the machine takes
			// input, then each document is read back (mdSyxSession.h), or the desk reads it again (B-174)
			if(m_syx.due() && m_desk->lifecycle() == deskCore::Lifecycle::Ready)
			{
				m_syx.step(*m_desk, sessionNowMs(), m_record->profile.wire, [this](const Value& _m) { toPage(_m); });
				m_desk->flush();
			}
			stepEngineChoice();
			stepModel();
			// B-030: at once when the machine becomes ready (not up to 2 s later), then on the cadence. A refusal is a
			// result (op followHost) the page shows and logs.
			const bool ready = m_desk->lifecycle() == deskCore::Lifecycle::Ready;
			if(m_followHost && ready && (!m_followReady || due(g_followHostMs)))
			{
				Value m = Value::object();
				m.set("op", "followHost");
				m.set("project", processor().projectStateSeen());
				m_desk->onPageMessage(m);
				// review 1 (I-026): the global's TEMPO IN is the switch: the host's clock goes to the machine only while it
				// follows
				const auto st = m_desk->status();
				const auto* hc = st.find("hostClock");
				const bool on = !hc || !hc->isBool() || hc->asBool();
				if(on != m_hostClockOn)
				{
					m_hostClockOn = on;
					processor().setHostClock(on);
					m_hostTempo = {};	// the page hears "follows" again at once
				}
			}
			m_followReady = ready;
			// Ableton Link (the standalone app, mdLinkSession.h)
			if(m_link && due(g_linkMs))
				m_link->step(linkFacts(), sessionNowMs());
			if(m_link && due(g_linkLatencyMs))
				setLinkLatency(processor());
			// B-035: while the machine starts (and for the first minute): the host's audio calls and the machine's
			// speed, for the start-up card
			if(m_desk->pageSeen() && due(g_audioRunMs) && (static_cast<double>(t) * g_stepMs < 60000 || !ready))
				if(auto a = audioRunOf(processor()))
					toPage(*a);
			// I-018: the CPU meter in the top bar (no lock: atomics read on this thread, mdCpuLoad.h)
			if(m_desk->pageSeen() && due(g_cpuLoadMs))
				toPage(cpuLoadOf(processor()));
			// 0.6: the notes from outside (LEARN; no lock: mdMidiIn.h). Taken also while no page is up, so a page that opens
			// later does not get old ones (the queue is emptied when the session starts, too).
			for(uint64_t n = 0; n < g_midiInPerStep * span; ++n)
			{
				const auto note = processor().takeMidiIn();
				if(!note)
					break;
				if(m_desk->pageSeen())
					toPage(midiInOf(*note));
			}
			// I-024: the machine memory's state (KEEP MEMORY, a file saved, what went wrong) when it changed
			if(m_desk->pageSeen() && processor().machineMemoryVersion() != m_memorySeen)
			{
				m_memorySeen = processor().machineMemoryVersion();
				toPage(machineMemoryOf(processor()));
			}
			// the +Drive (connected, how much it holds) when it changed; the first message says it is offered at all
			if(const auto outcome = processor().takePlusDriveOutcome())
			{
				if(m_desk->pageSeen())
					toPage(plusDriveOf(processor(), outcome->ok, outcome->text));
				if(outcome->memoryReplaced)
					m_desk->memoryReplaced();
			}
			if(m_desk->pageSeen() && due(g_plusDriveMs))
				if(auto drive = plusDriveOf(processor(), true, {}); drive != m_plusDriveSeen)
				{
					m_plusDriveSeen = drive;
					toPage(drive);
				}
			// I-002, B-062: the notes held from outside, as a state (the Perform keyboard's lit keys; no lock)
			if(m_desk->pageSeen() && due(g_midiHeldMs))
				if(const auto held = m_midiHeld.next(heldMidiNotesOf(processor())))
					toPage(midiHeldOf(*held));
			// 0.8 (WP3): the MIDI monitor's counts (no lock: relaxed atomics, mdMidiMonitor.h)
			if(m_desk->pageSeen() && due(g_midiStatsMs))
				toPage(midiStatsOf(processor()));
			// I-032: the Mix page's output pair meters, while it is shown (no lock: relaxed atomics, mdMixMeters.h)
			if(m_mixMeters && m_desk->pageSeen() && due(g_mixLevelsMs))
				toPage(mixLevelsOf(processor()));
			// I-021: the LCD's output meter and volume (no lock: one atomic swap, mdOutputLevel.h)
			if(m_desk->pageSeen() && due(g_outputLevelMs))
				toPage(outputLevelOf(processor()));
			// B-030: the host's tempo (a DAW's playhead, also while it is stopped) for the LCD's TEMPO
			if(m_desk->pageSeen() && due(g_hostTempoMs))
				if(const auto bpm = m_hostTempo.next(hostBpmOf(processor())))
				{
					Value h = Value::object();
					h.set("type", "host");
					h.set("bpm", *bpm);
					h.set("follows", m_followHost && m_hostClockOn);
					toPage(h);
				}
		}

		std::string status() const override
		{
			return "desk: engine " + m_record->profile.id + " " + deskCore::lifecycleName(m_desk->lifecycle()) + " "
				+ elektronData::json::write(m_desk->status());
		}

		std::string lifecycleName() const override { return deskCore::lifecycleName(m_desk->lifecycle()); }
		// a .syx import paces its messages on the session's steps: 8 ms also with no page up
		// and a real machine's wire with messages waiting (one leaves per step: at 64 ms a kit would crawl)
		bool needsPace() const override { return m_syx.running() || m_engine->wireBusy(); }

		const PageSpec& pageSpec() const override { return m_page; }

		DeskT& desk() { return *m_desk; }
		const DeskT& desk() const { return *m_desk; }
		const Record& record() const { return *m_record; }

	protected:
		virtual void onMidi(const Value& _message) { reply(_message, false, "midi: this editor's page has no keyboard"); }
		// MIDI Learn: what the firmware's own CC map drives at this offset from the base channel (pure; the model's)
		virtual std::optional<deskCore::LearnRef> firmwareCc(int /*_offset*/, int /*_cc*/) const { return std::nullopt; }
		// machineReset {how} that SyxWork does not run (the Machinedrum's factory reset): the model's
		virtual void machineReset(const Value& _message) { reply(_message, false, "This machine has no such reset in the editor."); }
		// The model's own step work (the factory data being prepared).
		virtual void stepModel() {}
		SyxWork<DeskT>& syx() { return m_syx; }
		virtual const char* missingText() const = 0;
		EngineT& currentEngine() { return *m_engine; }
		// The model's own work that must end before another engine plays (a factory reset being prepared)
		virtual bool modelBusy() const { return false; }
		// The built-in engine that plays is another one (chosen, a ROM came or went, a project was opened): its entry of
		// the engine map runs. Over a cable (HW MIDI) the map stays where it is. True: it changed since the last call.
		bool followMachine()
		{
			const auto runs = ownEngineRuns();
			if(!runs || *runs == m_own)
				return false;
			const bool own = m_own = *runs;
			if(!m_record->profile.wire)
				if(const auto* const r = recordOf(own ? g_ownEngine : g_romEngine))
					run(*r);
			return true;
		}
		bool ownPlays() const { return m_own && !m_record->profile.wire; }
		void onDetach() override
		{
			stopMixMeters();
			m_learn.cancelLearning();	// the page that waited for a controller is gone
			m_desk->detachPage();
		}

	private:
		// MIDI Learn's edges: the desk's mappings, the controller's parameters, the engine's base channel
		MidiLearnCommands::Host learnHost()
		{
			MidiLearnCommands::Host h;
			h.mappings = [this]() -> const std::vector<deskCore::LearnMapping>& { return m_desk->mappings(); };
			h.setMappings = [this](std::vector<deskCore::LearnMapping> _list) { m_desk->setMappings(std::move(_list)); };
			h.parameter = [this](const MidiLearnCommands::Ref& _at) { return learnParameter(_at); };
			h.baseChannel = [this] { return m_engine ? m_engine->baseChannel() : 0; };
			h.pausedReason = [this] { return learnPausedReason(processor()); };
			h.applyGlobals = [this](const std::vector<deskCore::LearnGlobalEvent>& _events)
			{
				if(m_desk)
					m_desk->applyLearnGlobals(_events);
			};
			h.firmwareCcMap = [this](const int _offset, const int _cc) { return firmwareCc(_offset, _cc); };
			h.nowMs = [] { return sessionNowMs(); };
			// B-205: the knob rows' CCs (a model without the setting: 21-28) and the host parameters Knob 1-8
			h.knobCcs = [this] { return knobCcsOf(m_desk.get()); };
			h.knob = [this](const size_t _index) { return controlKnobOf(processor(), _index); };
			return h;
		}

		// The setup's knob rows' CCs when the model's desk has them (the Machinedrum's), else the default rows
		template<typename D>
		static auto knobCcsOf(const D* _desk) -> decltype(_desk->setup().knobCcs)
		{
			return _desk ? _desk->setup().knobCcs : deskCore::DeskSetup::g_defaultKnobCcs;
		}
		static std::array<uint8_t, LearnTable::Knobs> knobCcsOf(const void*)
		{
			return deskCore::DeskSetup::g_defaultKnobCcs;
		}

		// A learn target's plug-in parameter: the model's name for (page, index) on the track, when it takes the
		// realtime host-automation path
		pluginLib::Parameter* learnParameter(const MidiLearnCommands::Ref& _at)
		{
			if(_at.t < 0 || _at.t >= m_learn.model().tracks)
				return nullptr;
			for(const auto& p : m_learn.model().params)
			{
				if(p.at.pg != _at.pg || p.at.i != _at.i)
					continue;
				return learnParameterOf(processor(), p.name, _at.t);
			}
			return nullptr;
		}

		// ---- Ableton Link (mdLinkSession.h) ----

		void startLink()
		{
			m_link = makeLinkSession(processor(), [this](const Value& _m) { m_desk->onPageMessage(_m); }, [this](const Value& _m)
			{
				if(m_desk && m_desk->pageSeen())
					toPage(_m);
			}, [this](const std::string& _l) { log(_l); });
			if(m_link)
				m_desk->setFilter([this](const Value& _m)
				{
					m_link->passed(_m);
					if(!m_link->on())
						return false;
					const auto a = m_link->take(_m, linkFacts());
					if(a)
						reply(_m, a->ok, a->note);
					return a.has_value();
				});
		}

		LinkSession::Facts linkFacts() const
		{
			LinkSession::Facts f;
			f.ready = m_desk->lifecycle() == deskCore::Lifecycle::Ready;
			f.wire = m_record->profile.wire;
			f.plays = m_desk->isPlaying();
			const auto st = m_desk->status();
			if(const auto* c = st.find("hostClock"))
				f.ownClock = c->isBool() && !c->asBool();
			if(const auto* a = st.find("globalApplied"))
				f.applied = !a->isBool() || a->asBool();
			activeSync(m_desk->documents(), f);
			return f;
		}
		// The active global's slot and clock settings: the model's
		virtual void activeSync(const typename DeskT::Documents& _docs, LinkSession::Facts& _f) const = 0;

		// The desk's edges that are the session's: the page and the project's setup (the device
		// edge is the engine's adapter).
		typename DeskT::Port port()
		{
			typename DeskT::Port p;
			p.device.nowMs = [] { return sessionNowMs(); };
			p.toPage = [this](const Value& _m)
			{
				if(logs())
					noteKitState(_m);
				toPage(_m);
			};
			p.saveSetup = [this](const Value& _setup) { m_setup.save(_setup); };
			// After the page's ready the plug-in publishes its own document too, and the host's tempo and the held notes
			// again, and the machine memory's state.
			p.ready = [this]
			{
				m_learn.publish();
				m_hostTempo = {};
				if(m_link)
					m_link->pageOpened();
				m_midiHeld = {};
				m_memorySeen = 0;
				m_plusDriveSeen = {};
				if(m_setupNotice)
					toPage(*m_setupNotice);
				m_setupNotice.reset();
			};
			return p;
		}

		// Why the kit that plays became edited, one line in the log (mdKitTrace.h): the machine document says that it did,
		// the next step says why (not from inside the desk's own flush).
		void noteKitState(const Value& _message)
		{
			const auto* type = _message.find("type");
			if(!type || !type->isString() || type->asString() != "machine")
				return;
			const auto* doc = _message.find("doc");
			const auto* kit = doc ? doc->find("kit") : nullptr;
			const auto* current = kit ? kit->find("current") : nullptr;
			const auto* working = kit ? kit->find("working") : nullptr;
			if(!current || !current->isNumber() || !working || !working->isString())
				return;
			if(m_kitTrace.look(working->asString(), static_cast<int>(current->asNumber()), midiInCountOf(processor())))
				m_kitToTrace = static_cast<int>(current->asNumber());
		}
		static Value kitDoc(const elektronData::MdKit& _k) { return elektronData::kitToJson(_k); }
		static Value kitDoc(const elektronData::MmKit& _k) { return elektronData::mmKitToJson(_k); }
		void traceKit()
		{
			if(m_kitToTrace < 0)
				return;
			const auto slot = static_cast<uint8_t>(std::exchange(m_kitToTrace, -1));
			const auto& docs = m_desk->documents();
			const auto* working = docs.workingKitOf(slot);
			const auto stored = docs.kits.find(slot);
			if(working && stored != docs.kits.end())
				log(m_kitTrace.line(kitDoc(*working), kitDoc(stored->second), sessionNowMs(), midiInCountOf(processor())));
		}

		void restoreSetup()
		{
			if(const auto text = m_setup.restored())
				loadSetup(*text);
		}

		// The editor's setup from the project, or the model's default when the project has none. The desk takes what it
		// can use (a newer editor's setup, a damaged one) and the default for the rest, never the previous project's; what
		// it left out is logged and said to the page (at once, or when the page is ready).
		void loadSetup(const std::string& _text)
		{
			std::vector<std::string> errors;
			auto doc = _text.empty() ? m_defaultSetup : elektronData::json::parse(_text);
			if(!doc)
			{
				errors.emplace_back("$: not JSON; the default setup is used");
				doc = m_defaultSetup ? *m_defaultSetup : Value::object();
			}
			const auto more = m_desk->loadSetup(*doc);
			// MIDI Learn: what the mappings member left out is said by the learn document (left), not by the generic notice
			std::vector<std::string> left;
			for(const auto& e : more)
				(e.rfind("$.mappings", 0) == 0 ? left : errors).push_back(e);
			importAlphaMapping(*doc, left);
			m_learn.setLeft(std::move(left));
			m_learn.rebuild();
			m_setupNotice.reset();
			if(errors.empty())
				return;
			std::string text = "The project's editor setup was written by a newer editor or is damaged: what this version cannot read was left out or reset (";
			for(size_t i = 0; i < errors.size() && i < 3; ++i)
				text += (i ? "; " : "") + errors[i];
			text += errors.size() > 3 ? "; ...)." : ").";
			log("setup: " + text);
			Value m = Value::object();
			m.set("type", "error");
			m.set("message", text);
			if(m_desk->pageSeen())
				toPage(m);
			else
				m_setupNotice = std::move(m);
		}

		// An alpha project's "MDLN" mapping (the pluginLib translator's preset): taken over once, only when the project's
		// setup has no "mappings" member; what cannot be taken over is left out and goes to the log and the learn document.
		void importAlphaMapping(const Value& _setupDoc, std::vector<std::string>& _left)
		{
			const auto text = m_setup.legacyMapping();
			if(text.empty() || deskCore::setupHasMappings(_setupDoc))
				return;
			m_setup.clearLegacyMapping();
			const auto preset = elektronData::json::parse(text);
			if(!preset)
			{
				_left.emplace_back("$.MDLN: not JSON; the alpha mapping is left out");
				return;
			}
			const auto& model = m_learn.model();
			const auto imported = deskCore::importMdln(*preset, [&model](const std::string& _name) -> std::optional<deskCore::LearnRef>
			{
				for(const auto& p : model.params)
					if(p.name == _name)
						return p.at;
				return std::nullopt;
			}, model.limits);
			for(const auto& l : imported.left)
			{
				_left.push_back("MDLN " + l);
				log("setup: MDLN " + l);
			}
			if(!imported.mappings.empty())
				m_desk->setMappings(imported.mappings);
		}

		std::vector<deskCore::EngineChoice> choices() const
		{
			std::vector<deskCore::EngineChoice> out;
			for(const auto& r : m_engines)
			{
				const auto a = r.available ? r.available(*this) : Availability{};
				out.push_back({r.profile.id, r.menu.empty() ? r.profile.label : r.menu, a.available, a.reason});
			}
			return out;
		}

		void publishChoices()
		{
			auto next = choices();
			const auto same = [](const deskCore::EngineChoice& _a, const deskCore::EngineChoice& _b)
			{
				return _a.id == _b.id && _a.label == _b.label && _a.available == _b.available && _a.reason == _b.reason;
			};
			if(std::equal(next.begin(), next.end(), m_choices.begin(), m_choices.end(), same))
				return;
			m_choices = std::move(next);
			m_desk->setEngines(m_choices);
		}

		void setEngine(const Value& _message)
		{
			const auto* kind = _message.find("kind");
			const auto id = kind && kind->isString() ? kind->asString() : std::string();
			const Record* record = recordOf(id);
			if(!record)
			{
				reply(_message, false, "engine: not in the engine map");
				return;
			}
			m_asked.reset();	// the last choice counts
			if(record == m_record && id == g_ownEngine)
			{
				std::string note;
				(void)chooseMachine(true, note);	// it plays already: from now on because it was chosen
			}
			if(record != m_record)
			{
				if(const auto a = record->available ? record->available(*this) : Availability{}; !a.available)
				{
					reply(_message, false, a.reason);
					return;
				}
				if(!record->profile.wire && (id == g_ownEngine) != m_own)
				{
					m_asked = Asked{_message, id == g_ownEngine, sessionNowMs()};
					stepEngineChoice();
					return;
				}
				run(*record);
			}
			reply(_message, true, "Engine: " + record->profile.label);
		}

		const Record* recordOf(const std::string& _id) const
		{
			for(const auto& r : m_engines)
				if(r.profile.id == _id)
					return &r;
			return nullptr;
		}

		// The new engine first, then the desk takes its adapter (the old adapter goes with it), then the old engine:
		// nothing ever points into an engine that is gone. An engine on a wire routes the plug-in's MIDI for its own
		// lifetime.
		void run(const Record& _record)
		{
			auto engine = _record.make(*this);
			m_record = &_record;
			m_desk->setEngine(engine->adapter(_record.profile));
			m_engine = std::move(engine);
			m_desk->setProbe(m_engine->probe());
			m_choices = choices();
			m_desk->setEngines(m_choices);
		}

		// The other built-in engine was asked for: it plays once the edits made so far are in the machine that stops, so
		// they are saved with its content. What the person started there (an import, a reset) ends first.
		void stepEngineChoice()
		{
			if(!m_asked)
				return;
			const auto refuse = [this](const std::string& _why)
			{
				const auto message = std::exchange(m_asked, std::nullopt)->message;
				reply(message, false, _why);
			};
			if(m_syx.running() || modelBusy())
			{
				refuse("The machine is still taking what you sent it. Choose the engine again when that is done.");
				return;
			}
			if(!m_record->profile.wire && m_desk->isInputReady()
				&& (m_desk->machine().busy() || m_desk->machine().asIs().queued > 0 || m_desk->coreState().anyPending()))
			{
				if(sessionNowMs() - m_asked->atMs > g_engineWaitMs)
					refuse("Edits are still on their way to the machine. Choose the engine again in a moment.");
				return;
			}
			const auto asked = *std::exchange(m_asked, std::nullopt);
			std::string note;
			const bool ok = chooseMachine(asked.own, note);
			const auto* const record = recordOf(asked.own ? g_ownEngine : g_romEngine);
			if(ok && record)
			{
				m_own = asked.own;
				run(*record);
			}
			reply(asked.message, ok, ok && record ? "Engine: " + record->profile.label + (note.empty() ? "" : ". " + note) : note);
		}

		void openSyx(const juce::File& _file) override
		{
			if(holdsOsUpdate(_file))	// an OS update is a firmware to install, not data to send
			{
				installRom(_file);
				return;
			}
			juce::MemoryBlock mb;
			if(_file.getSize() > 32 * 1024 * 1024 || !_file.loadFileAsData(mb))
			{
				Value m = Value::object();
				m.set("type", "syxPreview"); m.set("ok", false); m.set("file", _file.getFileName().toStdString());
				m.set("text", "The file could not be read.");
				toPage(m);
				return;
			}
			const auto* d = static_cast<const uint8_t*>(mb.getData());
			toPage(m_syx.open(*m_desk, std::vector<uint8_t>(d, d + mb.getSize()), _file.getFileName().toStdString()));
		}

		// 0.9 wave 2: the DigiPRO manager's Load: the file read here, its preview for the page (mdSyxWaves.h)
		void openWaveFile(const uint8_t _wave, const juce::File& _file) override
		{
			const auto name = _file.getFileName().toStdString();
			juce::MemoryBlock mb;
			if(_file.getSize() > 64 * 1024 * 1024 || !_file.loadFileAsData(mb))
			{
				toPage(m_syx.waves().refusedFile(name, "The file could not be read."));
				return;
			}
			const auto* d = static_cast<const uint8_t*>(mb.getData());
			toPage(m_syx.waves().openFile(std::vector<uint8_t>(d, d + mb.getSize()), name, _wave));
		}

		// 0.6: the kinds and ranges the page asked for (none: every document the editor holds); the Monomachine's
		// waveforms are read from the machine first, then the file is written.
		void exportSyx(const juce::File& _file, const Value& _request) override
		{
			using Work = SyxWork<DeskT>;
			const auto r = Work::exportRequest(_request);
			const auto write = [this, _file, r, all = r.all](const std::vector<uint8_t>& _bytes, const std::string& _words)
			{
				Value m = Value::object();
				m.set("type", "syxExport");
				const bool ok = !_bytes.empty() && _file.replaceWithData(_bytes.data(), _bytes.size());
				m.set("ok", ok);
				m.set("running", false);
				m.set("text", ok ? "Wrote " + _file.getFileName().toStdString() + " (" + std::to_string(_bytes.size()) + " bytes): "
					+ (all ? "every document the editor holds (" + _words + ")." : _words + ".")
					: _bytes.empty() ? "Nothing to write: the editor holds none of what was chosen." : "The .syx could not be written.");
				if(const auto left = Work::exportLeftOut(*m_desk, r); ok && !left.empty())
				{
					m.set("leftOut", left);
					m.set("text", m.find("text")->asString() + " " + left);
				}
				toPage(m);
			};
			if(r.waves)
			{
				if(!m_syx.exportStart(*m_desk, r, write))
				{
					Value m = Value::object();
					m.set("type", "syxExport");
					m.set("ok", false);
					m.set("text", "An import or export is running: try again when it is done.");
					toPage(m);
				}
				return;
			}
			write(Work::exportBytes(*m_desk, r), Work::exportWords(*m_desk, r));
		}

		void recheckFirmware(const Value& _message)
		{
			using P = deskCore::LifeFacts::Probe;
			const auto p = m_engine->probe();
			m_desk->setProbe(p);
			romsChanged();
			if(ownPlays())
			{
				// our own engine plays: the ROM in the folder, if any, is one the person can choose now
				m_choices = choices();
				m_desk->setEngines(m_choices);
				const auto* const rom = recordOf(g_romEngine);
				reply(_message, romThere(), !romThere() || !rom ? std::string("There is no ROM for this machine in the ROM folder yet.")
					: "Firmware found: choose " + rom->profile.label + " in the engine menu to run it.");
				return;
			}
			reply(_message, p != P::Missing && p != P::Unsupported, p == P::Missing ? missingText()
				: p == P::Unsupported ? "This ROM is not the firmware the editor knows." : "Firmware found");
		}

		std::vector<Record> m_engines;
		const Record* m_record = &m_engines.front();
		bool m_own = false;		// our own engine is the built-in one that plays (followMachine)
		struct Asked
		{
			Value message;
			bool own = false;
			double atMs = 0;
		};
		std::optional<Asked> m_asked;	// the other built-in engine, waiting for the last edits (stepEngineChoice)
		static constexpr double g_engineWaitMs = 15000;
		SetupStore m_setup;
		std::optional<Value> m_defaultSetup;
		std::optional<Value> m_setupNotice;	// what the project's setup lacked, for a page that was not up yet
		MidiLearnCommands m_learn;
		PageSpec m_page;
		std::unique_ptr<EngineT> m_engine;
		std::unique_ptr<DeskT> m_desk;
		std::vector<deskCore::EngineChoice> m_choices;
		uint64_t m_tick = 0;
		// A plug-in in a host (a DAW): not the standalone app, which has no host transport, and not a
		// processor without a plug-in wrapper (the tests).
		const bool m_followHost;
		bool m_hostClockOn = true;	// review 1 (I-026): the machine follows the host's clock (its global's TEMPO IN EXT)
		bool m_followReady = false;
		HostTempo m_hostTempo;
		std::unique_ptr<LinkSession> m_link;	// null: not the standalone app
		bool m_mixMeters = false;	// I-032: the page shows Mix (its mixMeters command): mixLevels flow, the audio thread measures
		// The +Drive panel opens or closes. A snapshot it loaded is another memory: after an ENTER there, the documents start over.
		bool m_panelUsed = false;
		void panelScreen(const Value& _message)
		{
			const bool on = _message.find("on")->asBool();
			const bool ok = m_engine->panelScreen(on);
			if(!on && m_panelUsed)
				m_desk->memoryReplaced();
			m_panelUsed = false;
			reply(_message, ok, ok ? "" : "This engine has no screen here.");
		}
		void stopMixMeters()
		{
			m_mixMeters = false;
			processor().setMixMeterWanted(false);
		}
		Value m_plusDriveSeen;		// the plusDrive message last published (null: publish again)
		uint32_t m_memorySeen = 0;	// the machine memory status last published (0: publish again)
		midiIn::HeldFeed m_midiHeld;
		KitTrace m_kitTrace;
		int m_kitToTrace = -1;		// the kit whose edit the next step logs, -1 none
		SyxWork<DeskT> m_syx;
	};

	// The machine's own screen while it starts, as the page's LCD (both models): every g_lcdMs, only
	// when it changed, through the desk (so it goes out in order with the rest). Not while the machine is
	// prepared (lifecycle "loading": a restored project or the first start's flash formatting): that run is
	// replaced by the one that follows, and its screen would be a start-up animation before the real one.
	class LcdFeed
	{
	public:
		// Also while the machine runs (the +Drive panel shows it)
		void setAlways(const bool _on)
		{
			m_always = _on;
			m_last.clear();
		}

		template<typename DeskT, typename Read>
		void step(DeskT& _desk, const uint64_t _tick, const uint64_t _span, const Read& _read)
		{
			if((_desk.isInputReady() && !m_always) || _desk.lifecycle() == deskCore::Lifecycle::Loading)
			{
				m_last.clear();
				return;
			}
			if(!due(_tick, g_lcdMs, _span))
				return;
			std::vector<uint8_t> bits;
			if(_read(bits) && bits != m_last)
			{
				m_last = bits;
				_desk.showLcd(bits, m_always);
			}
		}

	private:
		std::vector<uint8_t> m_last;
		bool m_always = false;
	};
}
