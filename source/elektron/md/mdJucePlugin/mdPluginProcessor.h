#pragma once

#include "jucePluginEditorLib/pluginProcessor.h"
#include "mdBootDiagnostics.h"
#include "mdCpuLoad.h"
#include "mdHostDumps.h"
#include "mdControlKnobs.h"
#include "mdLearnRouter.h"
#include "mdLinkClock.h"
#include "mdMidiIn.h"
#include "mdMidiMonitor.h"
#include "mdMixMeters.h"
#include "mdOutputLevel.h"
#include "mdMachineMemory.h"
#include "mdMachineMemoryService.h"
#include "mdMachineFacts.h"
#include "mdOwnEngineFeed.h"
#include "mdPlusDriveJob.h"

#include <functional>
#include <map>
#include "mdLib/mdtypes.h"
#include "synthLib/performanceReport.h"
#include "synthLib/seqlock.h"

#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <mutex>
#include <vector>

namespace md
{
	class FrontPanelPublisher;
}

namespace mdJucePlugin
{
	class AudioPluginAudioProcessor : public jucePluginEditorLib::Processor,
		private juce::Timer
	{
	public:
		struct EphemeralConfig final
		{
			// Tests may explicitly isolate the emulated machine from persistent
			// factory/storage caches. A disengaged value preserves normal discovery;
			// an engaged empty value disables the device home path entirely.
			std::optional<std::string> deviceHomePath;
			// I-024: the folder of the machine memory file (mdMachineMemory.h). Disengaged: none (an isolated test
			// keeps no memory between sessions); an engaged path: that folder.
			std::optional<std::string> machineMemoryFolder;
			// I-024: take the state given at the start as the standalone's own (the memory file wins over it)
			bool standaloneState = false;
		};

	    AudioPluginAudioProcessor();
		explicit AudioPluginAudioProcessor(md::MachineModel _model);
		AudioPluginAudioProcessor(md::MachineModel _model, EphemeralConfig);
		AudioPluginAudioProcessor(md::MachineModel _model, std::vector<uint8_t> _initialPatchRam);
	    ~AudioPluginAudioProcessor() override;

		md::MachineModel getModel() const { return m_model; }
		// The machine's facts as the audio thread (or the last locked call) published them, without the device lock
		// (mdMachineFacts.h, DESIGN-audio-lock.md step 2). Any thread.
		MachineFacts machineFacts() const { return m_facts->read(); }
		// Commands for the machine's desk device (md::DeskDevice::panelSequenceCommands, panelEventCommand), queued
		// for the audio thread without the device lock (DESIGN-audio-lock.md step 3). _panelPackets: the packets of a
		// panel sequence among them. Refused (false) when it can be known now: no desk device or not a valid one, an
		// empty or too long sequence, or one that does not fit beside what the device still has queued (as the facts
		// last said). What only the audio thread can know (the queue filled meanwhile, the device replaced) is not a
		// refusal here: the plug-in counts it (synthLib::Plugin::getDroppedCommandCount).
		bool sendDeskCommands(const std::vector<synthLib::DeviceCommand>& _commands, size_t _panelPackets = 0);
		static md::MachineModel getCompiledProductModel();
		static bool hasEmbeddedProductResource(std::string_view _filename);
		juce::File getStorageRecoveryImage() const;
		bool loadStorageImage(const juce::File& _source, juce::String& _result);
		// The Machinedrum's +Drive (mdPlusDriveService.cpp): part of the project. create, remove, import and load start a
		// PlusDriveJob: true while it works, takePlusDriveOutcome says how it went. editPlusDrive is done when it returns.
		// False with the reason in _note, and nothing changed. Message thread.
		bool isPlusDriveOffered() const;
		bool createPlusDrive(std::string& _note);
		bool removePlusDrive(std::string& _note);
		bool importPlusDrive(const juce::File& _source, std::string& _note);
		bool exportPlusDrive(const juce::File& _target, std::string& _note);
		bool loadPlusDriveSlot(md::PlusDriveList _list, uint32_t _slot, std::string& _note);
		bool editPlusDrive(const PlusDriveEdit& _edit, std::string& _note);
		PlusDriveView plusDriveView();
		std::optional<PlusDriveOutcome> takePlusDriveOutcome();
		bool serviceFactoryInitialization();
		bool serviceProjectStateRestore();
		std::string getProjectStateRestoreError();
		void setPerformanceDiagnosticsEnabled(bool _enabled);
		bool performanceDiagnosticsActive() const;
		std::string performanceDiagnosticsStatus() const;
		juce::File performanceDiagnosticsFolder() const;
		void setRamRecordingMode(md::RamRecordingMode _mode);
		md::RamRecordingMode getRamRecordingMode() const
		{
			return static_cast<md::RamRecordingMode>(
				m_ramRecordingMode.load(std::memory_order_relaxed));
		}
		bool isRamRecordingModeAvailable();
		// B-030: the host's tempo as its playhead reports it (also while its transport is stopped), 0 when no
		// host reports one (the standalone app). Any thread.
		double getHostBpm() const { return m_hostBpm.load(std::memory_order_relaxed); }
		void processBpm(float _bpm) override { m_hostBpm.store(_bpm, std::memory_order_relaxed); }
		// Ableton Link (mdLinkClock.h): the standalone app's; null in a plug-in, which follows its host.
		LinkClock* linkClock() const { return m_link.get(); }
		bool ownTransport(int _frames, uint64_t _hostTimeNs, double& _bpm, double& _ppq, bool& _playing) override;
		// Link sets the active global's clock bytes while it is on: they are left out of the machine memory file
		void setLinkFollows(bool _on) { m_memory.setLinkFollows(_on); }
		// B-035: the host's audio calls counted, the start-up log's lines and the rates (mdBootDiagnostics.h)
		void processBlockStarted(int _frames, bool _bypassed) override;
		BootDiagnostics& bootDiagnostics() { return m_boot; }
		// I-018: the CPU meter (mdCpuLoad.h): processBlock timed on the audio thread, read and smoothed here (message
		// thread, a few times a second: the session's cpuLoad message)
		void processBlockEnded(int _frames) override;
		cpuLoad::Reading cpuLoadReading();
		// I-021: the output meter in the LCD (mdOutputLevel.h): the main output's left and right peaks after the output
		// gain (and every output's, for the clip mark), raised on the audio thread, taken here (message thread: the
		// session's outputLevel message)
		void processBlockOutput(const synthLib::TAudioOutputs& _outputs, size_t _frames) override;
		outputLevel::Peaks takeOutputPeaks() { return m_outputMeter.take(); }
		// I-032 (0.8, WP9): the Mix page's meters, one per output pair (mdMixMeters.h): peak and RMS of each channel
		// since the last call (the page's mixLevels message, only while its Mix page is shown)
		mixMeters::Levels takeMixLevels() { return m_mixMeter.take(); }
		// each track's peak, before the volume: our own engine's only (MachineFacts::Kind::Native)
		mixMeters::TrackMeter::Peaks takeTrackPeaks() { return m_trackMeter->take(); }
		// the pass runs only while a page shows the Mix page (the page's mixMeters command): off, the audio thread skips it
		void setMixMeterWanted(const bool _on) { m_mixMeterWanted.store(_on, std::memory_order_relaxed); }
		bool mixMeterWanted() const { return m_mixMeterWanted.load(std::memory_order_relaxed); }
		// 0.6 (LEARN, I-002): each note on from the host's MIDI in or a port, kept for the session's midiIn message
		// (mdMidiIn.h); taken on the message thread
		void midiInReceived(const synthLib::SMidiEvent& _ev) override;
		// 0.8 (WP3): the MIDI monitor (mdMidiMonitor.h). The hooks count on the audio thread; the rest is the message
		// thread's, and takes no lock.
		void midiTraffic(MidiTraffic _where, const synthLib::SMidiEvent& _ev) override;
		// 0.8 (MIDI Learn L1, doc/midilearn/DESIGN-learn-0.8.md): the realtime router (mdLearnRouter.h). With MIDI
		// mapping on (deskHost::midiMappingEnabled) the host's MIDI goes through it: a mapped CC moves its parameter
		// and never reaches the firmware; while learning, CCs are captured for the session. Other sources are the base's.
		bool consumeMidiIn(const synthLib::SMidiEvent& _ev) override;
		LearnRouter& learnRouter() { return m_learnRouter; }
		// B-205 (0.9.1): the host parameters Knob 1-8 (mdControlKnobs.h), the Control page's knob rows
		ControlKnobs& controlKnobs() { return m_controlKnobs; }
		// The router's applier: a learned CC value onto its parameter through Parameter::setValue (the realtime
		// host-automation entry). Audio thread; no lock, no allocation.
		static bool applyLearnedCc(pluginLib::Parameter& _param, const LearnTarget& _target, uint8_t _value);
		midiMonitor::Counts midiMonitorCounts();			// the counts and the drops
		void logMidiMonitor(double _nowMs);						// the 10 s log line, when due (timerCallback)
		const std::string& lastMidiLogLine() const { return m_midiLogLine; }
		std::optional<midiIn::Note> takeMidiIn() { midiIn::Note n; if(m_midiIn.tryPop(n)) return n; return {}; }
		// I-070 (AUTO RECEIVE, mdHostDumps.h): while the session says so, a Monomachine user-data dump from the host's MIDI
		// in is kept for the session (takeHostDump, message thread) instead of going to the firmware raw. Set once a step by
		// the Monomachine session (on and the emulator engine); the Machinedrum's never sets it.
		void setHostDumpCapture(const bool _on) { m_hostDumpCapture.store(_on, std::memory_order_relaxed); }
		bool takeHostDump(std::vector<uint8_t>& _out) { return m_hostDumps.pop(_out); }
		// how many dumps went raw because the inbox was full or busy (the log says it)
		uint32_t hostDumpsPassed() const { return m_hostDumpsPassed.load(std::memory_order_relaxed); }
		// B-210: how many MIDI Stops (0xFC) came from the host's MIDI in (the audio thread counts, the session reads): on the
		// Monomachine MIDI Stop is a pause, so its session makes it a real stop (the panel's STOP)
		uint32_t hostMidiStops() const { return m_hostMidiStops.load(std::memory_order_acquire); }
		// Diagnostics (the journeys' hostsyx): a message as if the host's MIDI in sent it, through addMidiEvent
		void injectHostMidiForTest(const std::vector<uint8_t>& _message);
		// I-002, B-062: the notes held from outside (any channel), for the session's midiHeld message (mdMidiIn.h)
		midiIn::Notes heldMidiNotes() const { return m_midiHeld.notes(); }
		// I-002, B-062: every held note let go (a MIDI input opened, closed or switched; the HW MIDI engine on or off;
		// released by the host; bypassed: processBlockStarted). A note off that never comes cannot leave a key lit.
		void midiInputsChanged() override { m_midiHeld.clear(); m_ownFeed->letGo(); }
		void releaseResources() override { m_midiHeld.clear(); }	// the base does nothing here
		// Tester switch (doc/md_mm_performance_diagnostics.md): run the emulation as before the step 1
		// speed-ups (md::Device::setSpeedUps), more host CPU. Applies at once, but for the link between the DSPs
		// (mdLib/mdblocklink.h), the one part that moves the sound a little: it follows at the machine's next start,
		// and until then speedUpsAwaitRestart is true. Kept in the plug-in's config.
		void setLegacyEmulation(bool _legacy);
		bool isLegacyEmulation();
		bool speedUpsAwaitRestart();
		// The speed-ups one by one (md::Device::setSpeedUpLeversOff, md::SpeedUpLever bits): the levers kept off
		// while the speed-ups are on. Same audio. Kept in the plug-in's config (key speedUpLeversOff).
		void setSpeedUpLeversOff(uint32_t _off);
		uint32_t getSpeedUpLeversOff();
		// L3's opt-in (md::Device::setExactEssiTiming): exact serial-port timing on the Machinedrum, which changes
		// its sound; acts only with the speed-ups on. Off by default; kept in the plug-in's config.
		void setExactEssiTiming(bool _on);
		bool isExactEssiTiming();
		// I-018: the speed-up switches as saved in the plug-in's settings (what the next session starts with)
		bool savedLegacyEmulation();
		// I-018: one line in the start-up log for every speed-up switch change: the machine's state, why (_via: menu,
		// settings at start, env) and what the settings file holds now
		void logSpeedUps(const char* _via);
		uint32_t savedSpeedUpLeversOff();
		// I-024: the machine's memory that stays for every new session (doc/modern-ux/DESIGN-machine-memory.md,
		// mdMachineMemoryService.h): the processor owns it and forwards. Message thread unless said otherwise.
		using MachineMemoryStatus = MachineMemoryService::Status;
		using MachineMemoryCost = MachineMemoryService::Cost;
		using FlushMode = MachineMemoryService::FlushMode;
		MachineMemoryStatus machineMemoryStatus() const { return m_memory.status(); }
		// Changes whenever the status may have changed (any thread): the session republishes it to the page.
		uint32_t machineMemoryVersion() const { return m_memory.version(); }
		bool keepMachineMemory() const { return m_memory.keep(); }
		void setKeepMachineMemory(bool _keep);
		// EXTRA EFFECTS, the person's setting for every project (on by default): off, our own engine and the editor have what the
		// original has. Message thread.
		bool extras() const { return m_extras; }
		void setExtras(bool _on);
		// The start's decision is made (the file's slots laid over, or not needed): tests wait for it
		bool machineMemoryStarted() const { return m_memory.started(); }
		// Tests: the next restore the machine memory asks for (the start's overlay, factory memory) is refused at once
		void refuseNextMachineMemoryRestoreForTest() { m_memory.refuseNextRestoreForTest(); }
		// Tests: the machine follows the host (a plug-in in a DAW: tempo and sync are the host's, never saved)
		void setMachineMemoryFollowsHostForTest(bool _follows) { m_memory.setFollowsHostForTest(_follows); }
		// Review 1 (I-026): in a DAW, the machine follows the host's clock (the active global's TEMPO IN says EXT) or runs
		// on its own (INT): the host's clock and transport go to the machine, and the global's host bytes are left out of
		// the machine memory file, only while it follows (the session sets it from the desk's status)
		void setHostClock(bool _on);
		bool projectStateSeen() const { return m_memory.projectStateSeen(); }
		// Tests: called by the watch's thread after each piece of a look (the offset of the piece it copied)
		void setMachineMemoryLookHookForTest(std::function<void(size_t)> _hook) { m_memory.setLookHookForTest(std::move(_hook)); }
		// RESET MACHINE… > Start from factory memory: the file goes and the machine restarts from factory memory (a fresh machine's
		// state, as on a new install). The page asked the user first. False with the reason in _note.
		bool startFromFactoryMemory(std::string& _note) { return m_memory.startFromFactoryMemory(_note); }
		MachineMemoryCost machineMemoryCost() const { return m_memory.cost(); }
		// The saves this memory holds that the file lacks (the "MMEM" chunk of the standalone's state)
		machineMemory::Mark machineMemoryMark() const { return m_memory.mark(); }
		void flushMachineMemory(FlushMode _mode) { m_memory.flush(_mode); }
		// MD: the page's sample transfer ended; the machine stores it into a ROM slot (a save, written once stored)
		void machineMemorySampleStored() { m_memory.sampleStored(); }
		// The watch's thread runs once a second; a test may run it faster (milliseconds between looks).
		void setMachineMemoryLookMs(int _ms) { m_memory.setLookMs(_ms); }
		// The Machinedrum/Monomachine Editors' setup and session (mdDeskHost.h, doc/modern-ux/UPSTREAM.md).
		class DeskHost* getDeskHost() const { return m_desk.get(); }

	    jucePluginEditorLib::PluginEditorState* createEditorState() override;
	    synthLib::Device* createDevice() override;

	    pluginLib::Controller* createController() override;
		// Always false: the pluginLib translator is never made (MIDI Learn is the session's and the LearnRouter's)
		bool usesMidiLearn() const override;
		bool machineStateExpected() const override { return machineFacts().kind != MachineFacts::Kind::Native; }	// ours is in the editor's chunks
		void saveChunkData(baseLib::BinaryStream& _stream) override;
		// The plug-in's own settings, which live without a machine (DeskHost::holdState): pluginLib's, and "RAMF"
		void saveOwnSettings(baseLib::BinaryStream& _stream);
		void saveRamRecordingMode(baseLib::BinaryStream& _stream) const;
		void loadChunkData(baseLib::ChunkReader& _reader) override;
		bool loadCustomData(const std::vector<uint8_t>& _sourceBuffer) override;
		// No ROM: the project stays as it was (DeskHost::holdState, UPSTREAM.md); the ROM's arrival restores it.
		void getStateInformation(juce::MemoryBlock& _dest) override;
		// The project for a file of the standalone (mdFileMenu.h): the state, and never empty. Without a ROM the state of a
		// machine nobody has touched is (mdDeskHost.h heldState).
		void getProjectFile(juce::MemoryBlock& _dest);
		void setStateInformation(const void* _data, int _size) override;
		// _romName: the image the person chose for it, instead of the one the project names (empty: the project's)
		void restoreHeldState(const std::string& _romName = {});

		// The person plays our own engine (NativeDevice) though a ROM is there: createDevice then makes it. Saved with the
		// project (chunk "ENGN", DeskHost::saveChunks); a project without it plays the ROM's machine where there is one.
		// The caller restarts the machine (DeskSession::chooseMachine), except for a project that comes (engineOf).
		// A MIDI keyboard in the standalone Monomachine on our own engine plays the track the page has selected (0-15), or by its
		// channel the track that listens there, as in a plug-in; kept in the editor's settings. Message thread.
		static constexpr const char* g_midiPlaysKey = "midiPlays";
		static constexpr const char* g_extrasKey = "extraEffects";
		bool keysChoice() const { return m_keysChoice; }	// whether this instance has that choice (the standalone Monomachine)
		bool keysPlaySelected() const { return m_keysChoice && m_keysSelected; }
		void setKeysPlaySelected(bool _on);
		void setSelectedTrack(int _track);
		bool ownEngineChosen() const { return m_ownEngine.load(std::memory_order_acquire); }
		void chooseOwnEngine(bool _own) { m_ownEngine.store(_own, std::memory_order_release); }

		// Several ROM images may sit in the ROM folder; this instance runs the one it was told to (by its file name in
		// the folder), saved with the project (chunk "ROMC"). Empty: the engine's own search finds one.
		// useRom checks the name and makes the choice; the caller restarts the machine (rebootDevice).
		bool useRom(const std::string& _fileName);
		std::string romChoice() const { const std::lock_guard lock(m_romNamesMutex); return m_romChoice; }
		// the file name of the image the machine runs or would run now (the choice, else the search's first)
		std::string activeRomName() const;
		// The firmware of the image the next start runs: the chosen one's, else what the engine's search finds
		md::Firmware chosenFirmware() const;
		// The firmware of an image of the ROM folder; Unknown when it is not there
		md::Firmware firmwareOf(const std::string& _romName) const;
		// The project as the running machine leaves its firmware (without the image's name), until it runs again in this
		// instance; taken once. Message thread.
		void keepLeftProject(md::Firmware _firmware);
		juce::MemoryBlock takeLeftProject(md::Firmware _firmware);
		void machineMemoryStartsOver() { m_memory.startOver(); }
		// the file name the machine started with (the choice, or what the search found); empty before a device exists
		std::string runningRomName() const { const std::lock_guard lock(m_romNamesMutex); return m_runningRom; }
		// the project (a state as getStateInformation made it) loaded again after a restart, with the machine memory's
		// "replaced" mark; the held state's way, for a state in hand
		void restoreState(const void* _data, int _size);

	private:
		static BusesProperties createBusesProperties();
		bool isBusesLayoutSupported(const BusesLayout& _layout) const override;
		AudioPluginAudioProcessor(md::MachineModel _model,
			std::vector<uint8_t> _initialPatchRam, bool _ephemeralConfig,
			std::optional<std::string> _deviceHomePath = std::nullopt,
			std::optional<std::string> _memoryFolder = std::nullopt, bool _standaloneState = false);
		bool serviceDeferredStateRestore();
		bool startPlusDriveJob(PlusDriveChange _change, std::string& _note);
		bool servicePlusDriveJob();		// true: one works
		bool servicePlusDriveFormat();
		bool serviceStateRestoreFailure();
		void recordStandaloneStartupDiagnostics();
		void reportProjectStateRestoreFailure(const std::string& _error);
		void timerCallback() override;

		const std::shared_ptr<synthLib::Seqlock<MachineFacts>> m_facts = std::make_shared<synthLib::Seqlock<MachineFacts>>();
		uint64_t m_startupPanelDevice = 0;	// the device m_startupPanel belongs to (recordStandaloneStartupDiagnostics)
		std::shared_ptr<md::FrontPanelPublisher> m_startupPanel;
		std::unique_ptr<synthLib::PerformanceReport> m_performanceReport;
		juce::File m_performanceReportFile;
		bool m_performanceFolderError = false;
		const md::MachineModel m_model;
		const std::vector<uint8_t> m_initialPatchRam;
		const std::optional<std::string> m_deviceHomePath;
		std::mutex m_storageLoadMutex;
		std::unique_ptr<PlusDriveJob> m_plusDriveJob;
		std::optional<PlusDriveOutcome> m_plusDriveOutcome;
		PlusDriveView m_plusDriveView;	// the directory as last read
		uint64_t m_reportedRestoreFailureGeneration = 0;
		juce::File m_startupDiagnosticsFile;
		double m_startupDiagnosticsStartMilliseconds = 0.0;
		bool m_startupDiagnosticsEnabled = false;
		std::atomic<uint8_t> m_ramRecordingMode{
			static_cast<uint8_t>(md::RamRecordingMode::Original)};
		bool m_ramRecordingModeChunkSeen = false;
		std::atomic<double> m_hostBpm{0.0};
		std::unique_ptr<LinkClock> m_link;	// made in the constructor, before any audio
		BootDiagnostics m_boot;
		cpuLoad::Meter m_cpuMeter;
		cpuLoad::Smoother m_cpuSmoother;	// message thread
		outputLevel::Meter m_outputMeter;
		std::atomic<bool> m_mixMeterWanted{false};
		const std::shared_ptr<mixMeters::TrackMeter> m_trackMeter = std::make_shared<mixMeters::TrackMeter>();
		bool m_extras = true;
		const std::shared_ptr<OwnEngineFeed> m_ownFeed = std::make_shared<OwnEngineFeed>();
		bool m_keysChoice = false, m_keysSelected = true;	// message thread
		int m_selectedTrack = 0;
		void feedKeys() { m_ownFeed->setKeysTrack(keysPlaySelected() ? m_selectedTrack : OwnEngineFeed::g_byChannel); }
		mixMeters::Meter m_mixMeter;		// I-032: written on the audio thread once a block, read by the session
		midiIn::Queue m_midiIn;
		std::atomic<bool> m_hostDumpCapture{false};	// I-070
		HostDumpInbox m_hostDumps;
		std::atomic<uint32_t> m_hostDumpsPassed{0};
		std::atomic<uint32_t> m_hostMidiStops{0};	// B-210
		midiMonitor::Monitor m_midiMonitor;
		midiMonitor::LogPacer m_midiLogPacer;	// message thread
		std::string m_midiLogLine;				// the last line logged, message thread
		midiIn::Held m_midiHeld;
		LearnRouter m_learnRouter{&applyLearnedCc};
		ControlKnobs m_controlKnobs;
		void driveControlKnobs() noexcept;	// audio thread, at the block's start
		uint64_t m_blockStartNs = 0;		// audio thread
		static uint64_t cpuClockNs();
		void recordBoot();
		double m_lastBootRecordMs = 0;	// when recordBoot last ran
		const double m_bootStartMs = juce::Time::getMillisecondCounterHiRes();
		std::string m_bootRom;
		// A project comes: the engine it was saved with runs before its parts are read
		void engineOf(const void* _data, int _size);
		std::atomic<bool> m_ownEngine{false};
		bool m_keepRomChoice = false;	// restoreHeldState: the person chose the image, the project's name for it does not count
		// The two names: a project load on the host's thread writes them while the session reads them on the message thread
		mutable std::mutex m_romNamesMutex;
		void setRunningRom(std::string _name) { const std::lock_guard lock(m_romNamesMutex); m_runningRom = std::move(_name); }
		std::string m_romChoice;	// the ROM folder's file this instance was told to run ("" = none chosen)
		std::map<md::Firmware, juce::MemoryBlock> m_leftProjects;
		std::string m_runningRom;	// the file name the last createDevice used
		bool m_stallLogged = false;	// the watchdog's stall was logged (recordBoot)
		// the speed-ups as last written to the log (logSpeedUps): -1 none yet; else on | levers << 1 | L3 << 31
		int64_t m_loggedSpeedUps = -1;
		std::unique_ptr<class DeskHost> m_desk;
		// I-024: the machine memory and its port to this machine (the port first: the service talks to it)
		std::unique_ptr<class MachineMemoryDevice> m_memoryDevice;
		MachineMemoryService m_memory;
		JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AudioPluginAudioProcessor)
	};
}
