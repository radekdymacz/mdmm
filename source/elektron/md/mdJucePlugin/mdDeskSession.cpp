#include "mdDeskSession.h"
#include "mdController.h"
#include "synthLib/romLoader.h"
#include "mdLib/mdromcheck.h"
#include "mdLib/mdromloader.h"

#include "mdSessions.h"
#include "mdRomInstall.h"

#include "mdPluginProcessor.h"
#include "mdAudioMidiLink.h"
#include "mdDeskHost.h"
#include "mdProcessArch.h"
#include "mdLib/mddeskdevice.h"
#include "mdLib/mdSpeedUpLevers.h"

#include "synthLib/midiTypes.h"

#include "juce_core/juce_core.h"
#include <algorithm>
#include <cmath>
#include <array>

namespace mdJucePlugin
{
	bool followsHost(AudioPluginAudioProcessor& _processor)
	{
		const juce::AudioProcessor& p = pluginProcessorOf(_processor);
		return p.wrapperType != juce::AudioProcessor::wrapperType_Undefined && p.wrapperType != juce::AudioProcessor::wrapperType_Standalone;
	}

	double hostBpmOf(AudioPluginAudioProcessor& _processor)
	{
		return _processor.getHostBpm();
	}

	std::unique_ptr<LinkSession> makeLinkSession(AudioPluginAudioProcessor& _processor, std::function<void(const LinkSession::Value&)> _toDesk,
		std::function<void(const LinkSession::Value&)> _toPage, std::function<void(const std::string&)> _log)
	{
		auto* const clock = _processor.linkClock();
		if(!clock)
			return nullptr;
		LinkSession::Port port;
		port.toDesk = std::move(_toDesk);
		port.toPage = std::move(_toPage);
		port.log = std::move(_log);
		port.memoryFollows = [&_processor](const bool _on) { _processor.setLinkFollows(_on); };
		return std::make_unique<LinkSession>(*clock, _processor.getConfig(), std::move(port));
	}

	void setLinkLatency(AudioPluginAudioProcessor& _processor)
	{
		if(auto* const clock = _processor.linkClock())
			clock->setOutputLatency(AudioMidiLink::outputLatencySeconds(_processor));
	}

	std::optional<elektronData::json::Value> audioRunOf(AudioPluginAudioProcessor& _processor)
	{
		using Value = elektronData::json::Value;
		const auto& b = _processor.bootDiagnostics();
		if(!b.sampled())
			return std::nullopt;
		auto m = Value::object();
		m.set("type", "audioRun");
		m.set("plugin", !juce::JUCEApplicationBase::isStandaloneApp());
		m.set("seconds", static_cast<int>(b.last().wallMs / 1000.0));
		m.set("blocks", static_cast<double>(b.last().blocks));
		m.set("bypassed", static_cast<double>(b.last().bypassed));
		m.set("blocksPerSecond", b.rate().known ? b.rate().blocksPerSecond : 0.0);
		m.set("realtime", b.rate().known && b.last().blocks > 0 ? Value(b.rate().realtime) : Value());
		return m;
	}

	elektronData::json::Value cpuLoadOf(AudioPluginAudioProcessor& _processor)
	{
		using Value = elektronData::json::Value;
		const auto r = _processor.cpuLoadReading();
		const auto& b = _processor.bootDiagnostics();
		const auto& s = b.last();
		const auto round3 = [](const double _v) { return std::round(_v * 1000.0) / 1000.0; };
		const bool running = r.state == cpuLoad::State::Running;
		auto m = Value::object();
		m.set("type", "cpuLoad");
		m.set("state", cpuLoad::stateName(r.state));
		m.set("load", running ? Value(round3(r.load)) : Value());
		m.set("worst", running ? Value(round3(r.worst)) : Value());
		m.set("realtime", b.sampled() && b.rate().known && s.blocks > 0 ? Value(round3(b.rate().realtime)) : Value());
		m.set("sampleRate", s.sampleRate > 0 ? s.sampleRate : 0.0);
		m.set("blockSize", s.blockSize > 0 ? s.blockSize : 0);
		m.set("plugin", !juce::JUCEApplicationBase::isStandaloneApp());
		// the machine stopped moving and is muted (the scheduler's watchdog, mdschedwatchdog.h): the meter says so
		m.set("stalled", s.machine && s.stalled);
		// the speed-ups as the machine runs them (the boot sample reads them under its lock once a second)
		auto off = Value::array();
		if(s.machine && s.speedUps)
			for(const auto& l : md::speedUpLevers())
				if(s.leversOff & md::bit(l.lever))
					off.push(l.key);
		m.set("speedUps", !s.machine ? "unknown" : !s.speedUps ? "off" : off.asArray().empty() ? "on" : "some");
		m.set("leversOff", std::move(off));
		m.set("exactEssi", s.machine && s.speedUps && s.exactEssi);
		// what the next session starts with (the settings file; the menu's switches write it)
		auto saved = Value::object();
		saved.set("legacyEmulation", _processor.savedLegacyEmulation());
		auto savedOff = Value::array();
		for(const auto& l : md::speedUpLevers())
			if(_processor.savedSpeedUpLeversOff() & md::bit(l.lever))
				savedOff.push(l.key);
		saved.set("leversOff", std::move(savedOff));
		m.set("saved", std::move(saved));
		const auto& arch = processArch::current();
		m.set("translated", arch.translated);
		m.set("arch", processArch::describe(arch));
		// B-196 (diagnostics): the plug-in's parameter layer, which the emulator's kit values (CCs) go through: whether it
		// holds them (not synchronized), the base channel it puts them on (0x7f OFF) and how many it has sent
		if(auto* c = dynamic_cast<Controller*>(&_processor.getController()))
		{
			auto a = Value::object();
			a.set("ready", c->isAutomationSynchronized());
			a.set("haveGlobal", c->hasAutomationGlobalSnapshot());
			a.set("haveKit", c->hasAutomationKitSnapshot());
			a.set("base", static_cast<int>(c->getAutomationBaseChannel()));
			a.set("sent", static_cast<double>(c->getTransmittedAutomationChangeCount()));
			a.set("requests", static_cast<double>(c->getSynchronizationRequestCount()));
			m.set("automation", std::move(a));
		}
		return m;
	}

	elektronData::json::Value outputLevelOf(AudioPluginAudioProcessor& _processor)
	{
		using Value = elektronData::json::Value;
		const auto p = _processor.takeOutputPeaks();
		const auto db = outputLevel::dbOfGain(_processor.getOutputGain());
		const auto round4 = [](const float _v) { return std::round(static_cast<double>(_v) * 10000.0) / 10000.0; };
		auto m = Value::object();
		m.set("type", "outputLevel");
		m.set("peakL", round4(p.left));
		m.set("peakR", round4(p.right));
		m.set("clip", outputLevel::clipped(p.all));
		m.set("gainDb", db ? Value(*db) : Value());
		return m;
	}

	elektronData::json::Value mixLevelsOf(AudioPluginAudioProcessor& _processor)
	{
		using Value = elektronData::json::Value;
		namespace mm = mixMeters;
		const auto l = _processor.takeMixLevels();
		auto pairs = Value::array();
		for(size_t p = 0; p < mm::g_pairs; ++p)
		{
			auto peak = Value::array();
			auto rms = Value::array();
			for(size_t ch = p * 2; ch < p * 2 + 2; ++ch)
			{
				peak.push(mm::toDb(l.peak[ch]));
				rms.push(mm::toDb(l.rms[ch]));
			}
			auto o = Value::object();
			o.set("on", l.on[p]);
			o.set("clip", mm::clipped(std::max(l.peak[p * 2], l.peak[p * 2 + 1])));
			o.set("peak", std::move(peak));
			o.set("rms", std::move(rms));
			pairs.push(std::move(o));
		}
		auto m = Value::object();
		m.set("type", "mixLevels");
		m.set("pairs", std::move(pairs));
		const auto peaks = _processor.takeTrackPeaks();
		if(_processor.machineFacts().kind == MachineFacts::Kind::Native)
		{
			auto tracks = Value::array();
			for(const auto p : peaks)
				tracks.push(mm::toDb(p));
			m.set("tracks", std::move(tracks));
		}
		return m;
	}

	elektronData::json::Value midiInOf(const midiIn::Note& _note)
	{
		auto m = elektronData::json::Value::object();
		m.set("type", "midiIn");
		m.set("ch", static_cast<int>(_note.channel));
		m.set("note", static_cast<int>(_note.note));
		m.set("vel", static_cast<int>(_note.velocity));
		return m;
	}

	void machineMemorySampleStoredOf(AudioPluginAudioProcessor& _processor)
	{
		_processor.machineMemorySampleStored();
	}

	namespace
	{
		// The used slots: [{slot, name, locked, bank (a snapshot's)}]
		elektronData::json::Value plusDriveSlotsOf(const std::vector<md::PlusDriveSlot>& _slots, const bool _snapshots)
		{
			auto list = elektronData::json::Value::array();
			for(size_t i = 0; i < _slots.size(); ++i)
			{
				const auto& s = _slots[i];
				if(!s.used)
					continue;
				auto o = elektronData::json::Value::object();
				o.set("slot", static_cast<int>(i));
				o.set("name", s.name);
				o.set("locked", s.locked);
				if(_snapshots)
					o.set("bank", static_cast<int>(s.bank));
				list.push(std::move(o));
			}
			return list;
		}
	}

	elektronData::json::Value plusDriveOf(AudioPluginAudioProcessor& _processor, const bool _ok, const std::string& _text)
	{
		const auto v = _processor.plusDriveView();
		auto m = elektronData::json::Value::object();
		m.set("type", "plusDrive");
		m.set("offered", _processor.isPlusDriveOffered());
		m.set("present", v.present);
		m.set("bytes", static_cast<double>(v.bytes));
		m.set("ok", _ok);
		m.set("text", _text);
		m.set("busy", v.busy);
		m.set("stopFirst", v.waitingForStop);
		if(v.formatted)
		{
			m.set("snapshots", plusDriveSlotsOf(v.snapshots, true));
			m.set("banks", plusDriveSlotsOf(v.banks, false));
			m.set("snapshot", v.snapshot < v.snapshots.size() ? static_cast<int>(v.snapshot) : -1);
			m.set("bank", v.bank < v.banks.size() ? static_cast<int>(v.bank) : -1);
		}
		return m;
	}

	void DeskSession::plusDrive(const Value& _message) const
	{
		std::string note;
		const bool ok = _message.find("do")->asString() == "create" ? m_processor.createPlusDrive(note) : m_processor.removePlusDrive(note);
		reply(_message, ok, note);
		toPage(plusDriveOf(m_processor, ok, {}));
	}

	void DeskSession::plusDriveSlot(const Value& _message) const
	{
		using Do = PlusDriveEdit::Do;
		const auto what = _message.find("do")->asString();
		const auto number = [&](const char* const _key)
		{
			const auto* const v = _message.find(_key);
			return v ? static_cast<uint32_t>(v->asNumber()) : 0u;
		};
		PlusDriveEdit edit;
		edit.list = _message.find("list")->asString() == "snapshots" ? md::PlusDriveList::Snapshots : md::PlusDriveList::SampleBanks;
		edit.slot = number("slot");
		edit.to = number("to");
		if(const auto* const name = _message.find("name"))
			edit.name = name->asString();
		edit.what = what == "save" ? Do::Save : what == "rename" ? Do::Rename : what == "lock" ? Do::Lock
			: what == "unlock" ? Do::Unlock : what == "copy" ? Do::Copy : Do::Clear;
		std::string note;
		const bool ok = what == "load" ? m_processor.loadPlusDriveSlot(edit.list, edit.slot, note) : m_processor.editPlusDrive(edit, note);
		reply(_message, ok, note);
		toPage(plusDriveOf(m_processor, ok, {}));
	}

	void DeskSession::plusDriveFile(const juce::File& _file, const bool _save) const
	{
		std::string note;
		const bool ok = _save ? m_processor.exportPlusDrive(_file, note) : m_processor.importPlusDrive(_file, note);
		toPage(plusDriveOf(m_processor, ok, note));
	}

	elektronData::json::Value machineMemoryOf(AudioPluginAudioProcessor& _processor)
	{
		const auto s = _processor.machineMemoryStatus();
		auto m = elektronData::json::Value::object();
		m.set("type", "machineMemory");
		m.set("keep", s.keep);
		m.set("available", s.available);
		m.set("saved", s.saved);
		m.set("note", s.note);
		return m;
	}

	uint64_t midiInCountOf(AudioPluginAudioProcessor& _processor)
	{
		return _processor.midiMonitorCounts().total(midiMonitor::Direction::InFirmware);
	}

	elektronData::json::Value midiStatsOf(AudioPluginAudioProcessor& _processor)
	{
		using Value = elektronData::json::Value;
		namespace mon = midiMonitor;
		const auto c = _processor.midiMonitorCounts();
		auto dirs = Value::object();
		for(size_t d = 0; d < mon::g_directions; ++d)
		{
			auto types = Value::object();
			for(size_t t = 0; t < mon::g_types; ++t)
				types.set(mon::typeName(static_cast<mon::Type>(t)), static_cast<double>(c.type[d][t]));
			auto channels = Value::array();
			for(const auto n : c.channel[d])
				channels.push(static_cast<double>(n));
			auto o = Value::object();
			o.set("total", static_cast<double>(c.total(static_cast<mon::Direction>(d))));
			o.set("types", std::move(types));
			o.set("channels", std::move(channels));
			dirs.set(mon::directionName(static_cast<mon::Direction>(d)), std::move(o));
		}
		auto dropped = Value::object();
		dropped.set("scheduled", static_cast<double>(c.dropped.scheduledOverflow));
		dropped.set("external", static_cast<double>(c.dropped.externalIn));
		dropped.set("allocation", static_cast<double>(c.dropped.allocationFallback));
		auto m = Value::object();
		m.set("type", "midiStats");
		m.set("directions", std::move(dirs));
		m.set("dropped", std::move(dropped));
		return m;
	}

	elektronData::json::Value midiHeldOf(const midiIn::Notes& _notes)
	{
		auto m = elektronData::json::Value::object();
		m.set("type", "midiHeld");
		auto notes = elektronData::json::Value::array();
		for(const auto& n : midiIn::list(_notes))
		{
			auto o = elektronData::json::Value::object();
			o.set("ch", n.ch);
			o.set("note", n.note);
			notes.push(std::move(o));
		}
		m.set("notes", std::move(notes));
		return m;
	}

	midiIn::Notes heldMidiNotesOf(AudioPluginAudioProcessor& _processor)
	{
		return _processor.heldMidiNotes();
	}

	bool sendClick(AudioPluginAudioProcessor& _processor, const elektronData::json::Value& _message)
	{
		const auto number = [&](const char* _key, const double _else) { const auto* v = _message.find(_key); return v ? v->asNumber() : _else; };
		const auto* heard = _message.find("heard");
		std::vector<synthLib::DeviceCommand> c;
		if(const auto* on = _message.find("on"))
			c.push_back(md::DeskDevice::clickCommand(on->asBool(), static_cast<int>(number("ticks", 6))));
		if(_message.find("count"))
			c.push_back(md::DeskDevice::countInCommand(static_cast<int>(number("count", 0)), number("bpm", 120), !heard || heard->asBool()));
		return _processor.sendDeskCommands(c);
	}

	void setOutputGainDb(AudioPluginAudioProcessor& _processor, const double _db)
	{
		_processor.setOutputGain(outputLevel::gainOfDb(_db));
	}

	pluginLib::Processor& pluginProcessorOf(AudioPluginAudioProcessor& _processor)
	{
		return _processor;
	}

	double sessionNowMs()
	{
		return juce::Time::getMillisecondCounterHiRes();
	}

	DeskSession::DeskSession(AudioPluginAudioProcessor& _processor) : m_processor(_processor)
	{
		// notes that came before this session are old: a page that opens later does not get them
		while(processor().takeMidiIn()) {}
	}

	DeskSession::~DeskSession()
	{
		stopTimer();
	}

	std::unique_ptr<DeskSession> DeskSession::create(AudioPluginAudioProcessor& _processor)
	{
		auto session = _processor.getModel() == md::MachineModel::Monomachine ? makeMmSession(_processor) : makeMdSession(_processor);
		// Steps start once the whole session exists, at the pace for no page (attach makes it 8 ms).
		session->pace();
		return session;
	}

	void DeskSession::attach(ToPage _toPage)
	{
		m_toPage = std::move(_toPage);
		onAttach();
		pace();
	}

	void DeskSession::detach()
	{
		onDetach();
		m_toPage = nullptr;
		pace();
	}

	void DeskSession::republish()
	{
		Value ready = Value::object();
		ready.set("op", "ready");	// no id: nobody waits for its result
		onPageMessage(ready);
	}

	void DeskSession::toPage(const Value& _message) const
	{
		// I-024: a sample the page sent is a save once the machine stores it (written by the machine memory's watch)
		if(const auto* type = _message.find("type"); type && type->isString() && type->asString() == "sampleLoad")
			if(const auto* state = _message.find("state"); state && state->isString() && state->asString() == "done")
				machineMemorySampleStoredOf(m_processor);
		if(m_toPage)
			m_toPage(_message);
	}

	void DeskSession::reply(const Value& _message, const bool _ok, const std::string& _note) const
	{
		toPage(deskCore::resultMessage(_message, _ok ? std::vector<std::string>{} : std::vector<std::string>{_note}, _note));
	}

	namespace
	{
		bool machineUp(const DeskSession& _s)
		{
			const auto life = _s.lifecycleName();
			// our own engine plays without a ROM: the held project waits for the ROM machine as with none
			return life != "missing" && life != "unsupported" && !_s.processor().machineFacts().withoutRom();
		}
	}

	namespace
	{
		void machineWillBeReplaced(AudioPluginAudioProcessor& _processor)
		{
			if(auto* c = _processor.hasController() ? dynamic_cast<Controller*>(&_processor.getController()) : nullptr)
				c->machineWillBeReplaced();
		}
	}

	// The machine restarts on the image the instance was told to run, and the project goes with it (a state in hand). To
	// another firmware: the project it had when this instance last left that firmware, else this one if it can read it
	// (a custom OS reads the official one's, not the other way round), else its own memory. _note: what the person should know of it.
	bool DeskSession::restartOnChosenRom(const bool _keepProject, std::string& _note)
	{
		auto& processor = pluginProcessorOf(m_processor);
		const auto from = _keepProject ? m_processor.machineFacts().firmware : md::Firmware::Unknown;
		const auto to = m_processor.chosenFirmware();
		const bool other = from != md::Firmware::Unknown && to != md::Firmware::Unknown && from != to;
		juce::MemoryBlock project;
		bool startOver = false;
		if(_keepProject)
			m_processor.getStateInformation(project);
		if(other)
		{
			m_processor.keepLeftProject(from);
			if(auto left = m_processor.takeLeftProject(to); left.getSize() > 0)
			{
				project = std::move(left);
				_note = std::string("Your ") + md::firmwareName(to) + " project is back as you left it.";
			}
			else if(!md::readsMemoryOf(to, from))
			{
				project.reset();
				startOver = true;
				_note = std::string(md::firmwareName(to)) + " cannot read a project of " + md::firmwareName(from)
					+ ", so it runs with its own memory. The project comes back when you run " + md::firmwareName(from)
					+ " again before you close the editor.";
			}
		}
		if(startOver)
			m_processor.machineMemoryStartsOver();
		machineWillBeReplaced(m_processor);	// from one ROM to another too: the DAW's values must not meet a machine that is starting
		if(!processor.rebootDevice())
			return false;
		if(project.getSize() > 0)
			m_processor.restoreState(project.getData(), static_cast<int>(project.getSize()));
		return true;
	}

	std::optional<bool> DeskSession::ownEngineRuns() const
	{
		const auto kind = m_processor.machineFacts().kind;
		if(kind != MachineFacts::Kind::Native && kind != MachineFacts::Kind::Machine)
			return std::nullopt;
		return kind == MachineFacts::Kind::Native;
	}

	bool DeskSession::romThere() const
	{
		if(m_processor.machineFacts().kind == MachineFacts::Kind::Machine)
			return true;
		if(!m_romThere)
			m_romThere = !m_processor.activeRomName().empty() || md::RomLoader::findROM(m_processor.getModel()).isValid();
		return *m_romThere;
	}

	bool DeskSession::heldProjectNeedsOther(const std::string& _romName, std::string& _why) const
	{
		const auto needs = m_processor.firmwareOf(m_processor.getDeskHost()->heldRomName());
		const auto is = m_processor.firmwareOf(_romName);
		// as restartOnChosenRom: X.14 reads a project of OS 1.63, no other firmware reads another's
		if(!m_processor.ownEngineChosen() || needs == md::Firmware::Unknown || is == md::Firmware::Unknown || needs == is || is == md::Firmware::MdX14)
			return false;
		_why = std::string("Your ROM project was made with ") + md::firmwareName(needs) + ". Choose the ROM in the engine menu first, then this image.";
		return true;
	}

	bool DeskSession::chooseMachine(const bool _own, std::string& _note)
	{
		auto& host = *m_processor.getDeskHost();
		const auto facts = m_processor.machineFacts();
		if((facts.kind == MachineFacts::Kind::Native) == _own)
		{
			m_processor.chooseOwnEngine(_own && romThere());
			return true;
		}
		if(_own)
		{
			// the ROM machine's project is what it is now, so it has to be there whole
			if(facts.kind == MachineFacts::Kind::Machine && (!facts.valid || !facts.firmwareMidiReady || facts.restorePending
				|| facts.factoryFlashInitializationExpected || facts.plusDriveRebootPending))
			{
				_note = "The machine is still starting. Choose the engine again when it is ready.";
				return false;
			}
			m_processor.flushMachineMemory(AudioPluginAudioProcessor::FlushMode::Replace);
			m_processor.chooseOwnEngine(true);	// before the save: it is part of the project
			juce::MemoryBlock block;
			m_processor.getStateInformation(block);
			const auto* const bytes = static_cast<const uint8_t*>(block.getData());
			const auto project = pluginLib::parseProject({bytes, bytes + block.getSize()});
			if(!project || !DeskHost::hasMachineState(*project))
			{
				m_processor.chooseOwnEngine(false);
				_note = "The machine's memory could not be read, so it plays on. Choose the engine again in a moment.";
				return false;
			}
			machineWillBeReplaced(m_processor);
			if(!pluginProcessorOf(m_processor).rebootDevice())
			{
				m_processor.chooseOwnEngine(false);
				_note = "The engine did not start.";
				return false;
			}
			host.holdState(block.getData(), static_cast<int>(block.getSize()));
			return true;
		}
		romsChanged();
		if(!romThere())
		{
			_note = "There is no ROM for this machine in the ROM folder: LOAD ROM adds one.";
			return false;
		}
		m_processor.chooseOwnEngine(false);
		// the image the held project was made with, where it is still there; else the one this instance would run
		if(const auto name = host.heldRomName(); !name.empty())
			(void)m_processor.useRom(name);
		std::vector<uint8_t> held;
		(void)host.takeHeldState(held);
		machineWillBeReplaced(m_processor);
		const bool started = pluginProcessorOf(m_processor).rebootDevice() && m_processor.machineFacts().kind == MachineFacts::Kind::Machine;
		if(!started)
		{
			m_processor.chooseOwnEngine(true);
			if(m_processor.machineFacts().kind != MachineFacts::Kind::Native)
				(void)pluginProcessorOf(m_processor).rebootDevice();
			if(!held.empty())
				host.holdState(held.data(), static_cast<int>(held.size()));
			_note = "The machine did not start with the ROM.";
			return false;
		}
		if(!held.empty())
			m_processor.restoreState(held.data(), static_cast<int>(held.size()));
		return true;
	}

	void DeskSession::installRom(const juce::File& _file)
	{
		romsChanged();
		const juce::File folder(juce::String::fromUTF8(m_processor.getPublicRomFolder().c_str()));
		// ADD, never replace: the file joins the images in the folder (or is used where it is) and this instance runs it.
		// Every other file stays.
		const auto r = mdJucePlugin::installRom(_file, m_processor.getModel(), folder);
		Value m = Value::object();
		m.set("type", "romInstall");
		m.set("ok", r.ok);
		m.set("text", r.text);
		toPage(m);
		log(std::string("rom install ") + (r.ok ? "ok: " : "failed: ") + r.text);
		if(!r.ok)
			return;
		const auto name = r.installed.getFileName().toStdString();
		if(std::string why; heldProjectNeedsOther(name, why))
		{
			Value n = Value::object();
			n.set("type", "romInstall");
			n.set("ok", true);
			n.set("text", r.text + " " + why);
			toPage(n);
			return;
		}
		m_processor.chooseOwnEngine(false);
		const bool wasUp = machineUp(*this);
		const bool same = wasUp && m_processor.runningRomName() == name;
		(void)m_processor.useRom(name);
		if(same)
			return;		// this image already runs: no restart
		// The machine starts again with the new firmware, without reopening the plug-in; the page's boot
		// card shows its start-up. A running machine keeps its project; with none, the held one comes back.
		std::string note;
		const bool restarted = restartOnChosenRom(wasUp, note);
		if(restarted && !note.empty())
		{
			Value n = Value::object();
			n.set("type", "romInstall");
			n.set("ok", true);
			n.set("text", r.text + " " + note);
			toPage(n);
		}
		if(restarted && !wasUp)
			m_processor.restoreHeldState(name);	// the project the app was opened with (no ROM held it)
		if(!restarted)
		{
			Value e = Value::object();
			e.set("type", "romInstall");
			e.set("ok", false);
			e.set("text", r.text + ". The machine did not start with it: close and reopen the plug-in.");
			toPage(e);
		}
	}

	void DeskSession::useRom(const Value& _message)
	{
		const juce::File folder(juce::String::fromUTF8(m_processor.getPublicRomFolder().c_str()));
		const auto* n = _message.find("name");
		const std::string name = n && n->isString() ? n->asString() : std::string();
		if(!findRomByName(m_processor.getModel(), folder, name))
		{
			reply(_message, false, "That firmware image is not in the ROM folder (any more).");
			return;
		}
		if(machineUp(*this) && m_processor.runningRomName() == name)
		{
			(void)m_processor.useRom(name);	// remembered with the project
			reply(_message, true, name + " is the image this machine runs.");
			return;
		}
		if(std::string why; heldProjectNeedsOther(name, why))
		{
			reply(_message, false, why);
			return;
		}
		m_processor.chooseOwnEngine(false);
		(void)m_processor.useRom(name);
		std::string note;
		const bool wasUp = machineUp(*this);
		const bool restarted = restartOnChosenRom(wasUp, note);
		if(restarted && !wasUp)
			m_processor.restoreHeldState(name);	// the project our own engine kept for the ROM machine
		if(!restarted)
		{
			reply(_message, false, "The machine did not start with " + name + ": close and reopen the plug-in.");
			return;
		}
		reply(_message, true, "The machine runs " + name + "." + (note.empty() ? "" : " " + note));
	}

	void DeskSession::romInfo(const Value& _message) const
	{
		const auto model = m_processor.getModel();
		const juce::File folder(juce::String::fromUTF8(m_processor.getPublicRomFolder().c_str()));
		// The image the machine runs: the one this instance was told to, else the first valid one along the same search paths.
		juce::File found, custom;
		auto firmware = md::Firmware::Unknown;
		if(const auto chosen = findRomByName(model, folder, m_processor.activeRomName()))
			found = *chosen;
		for(const auto& path : synthLib::RomLoader::findFiles(".bin", md::g_romSize, md::g_romSize))
		{
			if(found != juce::File())
				break;
			const juce::File f(juce::String::fromUTF8(path.c_str()));
			juce::MemoryBlock mb;
			if(!f.loadFileAsData(mb))
				continue;
			const std::vector<uint8_t> bytes(static_cast<const uint8_t*>(mb.getData()), static_cast<const uint8_t*>(mb.getData()) + mb.getSize());
			const auto check = md::checkRom(bytes, model);
			if(!check.ok)
				continue;
			firmware = check.firmware;
			if(md::isOfficial(firmware))
				found = f;
			else if(custom == juce::File())
				custom = f;
		}
		if(found == juce::File())
			found = custom;		// as the engine's search: an official image first (md::RomLoader::findROM)
		else if(juce::MemoryBlock mb; found.loadFileAsData(mb))
			firmware = md::identifyFirmware({static_cast<const uint8_t*>(mb.getData()), static_cast<const uint8_t*>(mb.getData()) + mb.getSize()});
		Value m = Value::object();
		m.set("type", "romInfo");
		m.set("installed", found != juce::File());
		m.set("running", m_processor.machineFacts().kind == MachineFacts::Kind::Machine);
		m.set("os", std::string(firmware == md::Firmware::Unknown ? md::firmwareName(model) : md::firmwareName(firmware)));
		m.set("name", found.getFileName().toStdString());
		m.set("size", static_cast<double>(found.getSize()));
		m.set("folder", folder.getFullPathName().toStdString());
		m.set("inFolder", found != juce::File() && found.isAChildOf(folder));
		// every image in the folder, for the choice on the LOAD ROM card
		auto all = Value::array();
		for(const auto& f : romsInFolder(model, folder))
			all.push(f.getFileName().toStdString());
		m.set("roms", std::move(all));
		toPage(m);
		reply(_message, true, {});
	}

	void DeskSession::removeRom(const Value& _message)
	{
		const auto model = m_processor.getModel();
		const juce::File folder(juce::String::fromUTF8(m_processor.getPublicRomFolder().c_str()));
		const auto* n = _message.find("name");
		std::string name = n && n->isString() ? n->asString() : std::string();
		if(name.empty())
			name = m_processor.runningRomName();
		// The image moves to the folder "removed" inside the ROM folder; nothing is deleted.
		const auto r = mdJucePlugin::removeRom(model, folder, name);
		if(r.removed == 0)
		{
			reply(_message, false, r.text);
			return;
		}
		if(m_processor.romChoice() == name)
			(void)m_processor.useRom({});
		romsChanged();
		if(m_processor.ownEngineChosen())
		{
			reply(_message, true, r.text);	// our own engine plays on
			return;
		}
		const bool others = !romsInFolder(model, folder).empty();
		if(others)
		{
			// another image is there: the machine goes on with it, the project with it
			std::string note;
			if(!restartOnChosenRom(true, note))
			{
				reply(_message, false, r.text + " The machine did not restart: close and reopen the plug-in.");
				return;
			}
			reply(_message, true, r.text + (note.empty() ? "" : " " + note));
			return;
		}
		// The machine stops (the stand-in takes its place) and the page's start-up card asks for a ROM. The
		// project stays with the app meanwhile (DeskHost::holdState): the next ROM gets it back.
		juce::MemoryBlock project;
		m_processor.getStateInformation(project);
		machineWillBeReplaced(m_processor);
		if(!pluginProcessorOf(m_processor).rebootDevice())
		{
			reply(_message, false, r.text + " The machine did not stop: close and reopen the plug-in.");
			return;
		}
		m_processor.getDeskHost()->holdState(project.getData(), static_cast<int>(project.getSize()));
		reply(_message, true, r.text);
	}

	void DeskSession::revealRomFolder(const Value& _message) const
	{
		const juce::File folder(juce::String::fromUTF8(m_processor.getPublicRomFolder().c_str()));
		folder.createDirectory();
		folder.revealToUser();
		reply(_message, true, {});
	}

	std::string SetupStore::legacyMapping() const
	{
		return m_processor.getDeskHost()->legacyMapping();
	}

	void SetupStore::clearLegacyMapping()
	{
		m_processor.getDeskHost()->clearLegacyMapping();
	}

	std::string learnPausedReason(AudioPluginAudioProcessor& _processor)
	{
		return _processor.getExternalMidi().isOn()
			? "MIDI Learn is off with the HW MIDI engine: the host's MIDI in is the machine's own MIDI out. Choose the emulator to learn."
			: std::string();
	}

	LearnRouter& learnRouterOf(AudioPluginAudioProcessor& _processor)
	{
		return _processor.learnRouter();
	}

	ControlKnob* controlKnobOf(AudioPluginAudioProcessor& _processor, const size_t _index)
	{
		return _processor.controlKnobs().knob(_index);
	}

	MidiLearnCommands::Model learnModelOf(AudioPluginAudioProcessor& _processor, MidiLearnCommands::Model _model)
	{
		return MidiLearnCommands::onlyRealtime(std::move(_model), _processor.getController());
	}

	pluginLib::Parameter* learnParameterOf(AudioPluginAudioProcessor& _processor, const std::string& _name, const int _track)
	{
		auto* param = _processor.getController().getParameter(_name, static_cast<uint8_t>(_track));
		return param && param->takesRealtimeHostValues() ? param : nullptr;
	}

	void SetupStore::save(const Value& _setup)
	{
		m_processor.getDeskHost()->setSetup(elektronData::json::write(_setup));
		m_seen = m_processor.getDeskHost()->setupVersion();
	}

	std::optional<std::string> SetupStore::restored()
	{
		const auto version = m_processor.getDeskHost()->setupVersion();
		if(m_seen && *m_seen == version)
			return std::nullopt;
		m_seen = version;
		return m_processor.getDeskHost()->setup();
	}

	namespace
	{
		deskWire::MidiWire wireOf(AudioPluginAudioProcessor& _processor)
		{
			auto* p = &_processor;
			return deskWire::MidiWire([p](const deskWire::Bytes& _m)
			{
				synthLib::SMidiEvent e(synthLib::MidiEventSource::Editor);
				if(!_m.empty() && _m[0] == 0xf0)
					e.sysex.assign(_m.begin(), _m.end());
				else
				{
					e.a = _m.size() > 0 ? _m[0] : 0;
					e.b = _m.size() > 1 ? _m[1] : 0;
					e.c = _m.size() > 2 ? _m[2] : 0;
				}
				p->getExternalMidi().send(e);
			}, [p]
			{
				std::vector<synthLib::SMidiEvent> in;
				p->getExternalMidi().drainIn(in);
				std::vector<deskWire::Bytes> out;
				for(const auto& e : in)
					if(!e.sysex.empty())
						out.emplace_back(e.sysex.begin(), e.sysex.end());
				return out;
			});
		}
	}

	PluginWire::PluginWire(AudioPluginAudioProcessor& _processor) : m_processor(_processor), m_wire(wireOf(_processor))
	{
		m_processor.getExternalMidi().set(true);
		m_processor.midiInputsChanged();	// the held notes: from now on the machine's own MIDI comes in
	}

	PluginWire::~PluginWire()
	{
		m_processor.getExternalMidi().set(false);
		m_processor.midiInputsChanged();
	}

	Availability romAvailability(const DeskSession& _session)
	{
		return _session.romThere() ? Availability{} : Availability{false, "No ROM yet: LOAD ROM in this menu adds the one from your own machine."};
	}

	Availability midiOutAvailability(const DeskSession& _session)
	{
		auto& p = _session.processor();
		// The standalone's MIDI output is chosen in its AUDIO / MIDI panel, after the engine. The editors' plug-ins
		// declare a MIDI out to their host (juce.cmake, NEEDS_MIDI_OUTPUT TRUE: producesMidi), where the host routes it
		// (B-037: the emulated machine's own MIDI goes there too, mdMachineMidiOut.h); a plug-in without one reaches a
		// machine only through its own MIDI port.
		if(p.wrapperType == juce::AudioProcessor::wrapperType_Standalone || static_cast<const juce::AudioProcessor&>(p).producesMidi()
			|| p.getMidiPorts().getOutputId().isNotEmpty())
			return {};
		return {false, "The plug-in has no MIDI out in this host: HW MIDI works in the standalone app."};
	}
}
