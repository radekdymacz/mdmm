#include "mdStudioLink.h"

#include "mdController.h"
#include "mdEditFlowCounters.h"
#include "mdPluginProcessor.h"
#include "mdDeskHost.h"

#include "mdLib/mdhardware.h"
#include "mdLib/mdpanelsequence.h"

#include "elektronData/mdWorkingKit.h"

#include "jucePluginLib/parameter.h"
#include "synthLib/plugin.h"

#include "juce_events/juce_events.h"

#include <algorithm>
#include <cstdlib>

namespace mdJucePlugin
{
	namespace
	{
		// parameterDescriptions_md.json: pages 0-2 (synthesis, effects, routing),
		// 3 level, 4 mute; one part per track.
		constexpr const char* g_paramNames[26] = {
			"MachineParameter1", "MachineParameter2", "MachineParameter3", "MachineParameter4",
			"MachineParameter5", "MachineParameter6", "MachineParameter7", "MachineParameter8",
			"AMDepth", "AMRate", "EQFrequency", "EQGain", "FilterBase", "FilterWidth", "FilterQ",
			"SampleRateReduction",
			"Distortion", "Volume", "Pan", "DelaySend", "ReverbSend", "LFOSpeed", "LFOAmount", "LFOShape",
			"Level", "Mute"};
		constexpr uint8_t g_muteIndex = 25;
	}

	StudioLink::StudioLink(AudioPluginAudioProcessor& _processor, Controller& _controller)
		: m_processor(_processor)
		, m_controller(_controller)
		, m_alive(std::make_shared<StudioLink*>(this))
		, m_sysexListener(_controller.evDeviceSysex, [this](const synthLib::SysexBuffer& _m) { onDeviceSysex(_m); })
	{
		for(uint8_t t = 0; t < 16; ++t)
		{
			for(uint8_t i = 0; i <= g_muteIndex; ++i)
			{
				auto* p = parameter(t, i);
				if(!p)
					continue;
				// Any thread; the message thread reads the values in drainParameterChanges.
				m_paramListeners.emplace_back(p->onValueChanged, [this, t, i](const pluginLib::Parameter* _p)
				{
					// The controller's own read of a stored kit (applyKitParameters; its status poll may ask up to 5 s after
					// another kit plays) is not a change of the kit that plays: taken as one, it put the stored value over an
					// edit made since, the kit read "clean" and a chain or a pick dropped the edit unasked. The desk has the
					// slot's dump and the machine's memory itself.
					if(_p->getChangeOrigin() == pluginLib::Parameter::Origin::PresetChange)
						return;
					m_dirtyParams[t].fetch_or(1u << i, std::memory_order_relaxed);
				});
			}
		}
	}

	StudioLink::~StudioLink()
	{
		*m_alive = nullptr;
	}

	const char* StudioLink::parameterName(const uint8_t _index)
	{
		return _index <= g_muteIndex ? g_paramNames[_index] : "";
	}

	pluginLib::Parameter* StudioLink::parameter(const uint8_t _track, const uint8_t _index) const
	{
		if(_track > 15 || _index > g_muteIndex)
			return nullptr;
		return m_controller.getParameter(g_paramNames[_index], _track);
	}

	void StudioLink::sendSysex(const Bytes& _message) const
	{
		// LOAD PATTERN, LOAD KIT, SAVE KIT: the values made before go first
		if(_message.size() > 7 && _message[0] == 0xf0 && _message[6] >= 0x57 && _message[6] <= 0x59)
			m_controller.deliverHeldParameterChanges();
		// Same route as Controller::sendSysEx: editor-sourced MIDI into the device.
		editFlow::sysexOut(_message);
		synthLib::SMidiEvent event(synthLib::MidiEventSource::Editor);
		event.sysex.assign(_message.begin(), _message.end());
		m_processor.addMidiEvent(event);
	}

	void StudioLink::sendChannel(const Bytes& _message) const
	{
		if(_message.empty() || _message.size() > 3 || _message[0] < 0x80 || _message[0] == 0xf0)
			return;
		synthLib::SMidiEvent event(synthLib::MidiEventSource::Editor);
		event.a = _message[0];
		event.b = _message.size() > 1 ? _message[1] : 0;
		event.c = _message.size() > 2 ? _message[2] : 0;
		m_processor.addMidiEvent(event);
	}

	void StudioLink::sendNote(const uint8_t _channel, const uint8_t _note, const uint8_t _velocity) const
	{
		synthLib::SMidiEvent event(synthLib::MidiEventSource::Editor);
		event.a = static_cast<uint8_t>((_velocity ? 0x90 : 0x80) | (_channel & 0x0f));
		event.b = static_cast<uint8_t>(_note & 0x7f);
		event.c = static_cast<uint8_t>(_velocity & 0x7f);
		m_processor.addMidiEvent(event);
	}

	bool StudioLink::setKitParam(const uint8_t _track, const uint8_t _index, const uint8_t _value) const
	{
		auto* p = parameter(_track, _index);
		if(!p || _index > 24)
			return false;
		// B-193 (full CI run 41572548038, md-sound-knob-steps step 3: the wheel's 62 never reached the machine, which kept
		// 61 for 9 s): the parameter caches the last value it sent or read, not what the machine holds. A kit loaded,
		// reloaded or cleared by SysEx changes the machine's values and not the cache, and Parameter::sendToSynth drops a
		// value equal to the cache as unchanged. The page's edit is sent anyway (the Monomachine does the same: B-027).
		if(p->getUnnormalizedValue() == _value)
		{
			m_controller.sendParameterChange(*p, _value, pluginLib::Parameter::Origin::Ui);
			return true;
		}
		p->setUnnormalizedValueNotifyingHost(static_cast<int>(_value), pluginLib::Parameter::Origin::Ui);
		return true;
	}

	bool StudioLink::setMute(const uint8_t _track, const bool _muted) const
	{
		auto* p = parameter(_track, g_muteIndex);
		if(!p)
			return false;
		p->setUnnormalizedValueNotifyingHost(_muted ? 1 : 0, pluginLib::Parameter::Origin::Ui);
		return true;
	}

	void StudioLink::drainParameterChanges(const std::function<void(uint8_t, uint8_t, uint8_t)>& _visit)
	{
		for(uint8_t t = 0; t < 16; ++t)
		{
			auto bits = m_dirtyParams[t].exchange(0, std::memory_order_relaxed);
			for(uint8_t i = 0; bits; ++i, bits >>= 1)
			{
				if(!(bits & 1))
					continue;
				if(const auto* p = parameter(t, i))
					_visit(t, i, static_cast<uint8_t>(p->getUnnormalizedValue()));
			}
		}
	}

	bool StudioLink::sendPanel(const uint8_t _row, const uint8_t _mask) const
	{
		return m_processor.sendDeskCommands({md::DeskDevice::panelEventCommand(_row, _mask)});
	}

	bool StudioLink::pressKey(const std::string& _key)
	{
		if(m_processor.machineFacts().kind == MachineFacts::Kind::Native)
		{
			synthLib::DeviceCommand c;
			return NativeDevice::keyCommand(_key, c) && m_processor.sendDeskCommands({c});
		}
		const auto states = md::panelKeySequence(md::MachineModel::Machinedrum, _key);
		if(states.empty())
			return false;
		editFlow::panelOut(states.size());
		// Each held for a moment of machine time (the audio thread sends them).
		std::vector<synthLib::DeviceCommand> commands;
		for(size_t i = 0; i < states.size(); ++i)
			for(const auto& c : md::DeskDevice::panelSequenceCommands({states[i]}, md::g_samplerate * md::panelKeyHoldMs(_key == "recordPlay", i) / 1000))
				commands.push_back(c);
		return m_processor.sendDeskCommands(commands, states.size());
	}

	bool StudioLink::pressPlusDriveKey(const std::string& _key)
	{
		const bool snapshots = _key == "snapshots";
		if(!snapshots && _key != "sampleBanks")
			return pressKey(_key);
		constexpr auto model = md::MachineModel::Machinedrum;
		const auto function = md::panelPacket(model, md::PanelControl::Function);
		const auto key = md::panelPacket(model, snapshots ? md::PanelControl::PatternSong : md::PanelControl::Kit);
		if(!function || !key)
			return false;
		// OS 1.63 opens them on a long press (mdPlusDriveFirmwareTest): the pair two seconds, the rest 40 ms each
		constexpr uint32_t tap = md::g_samplerate * 40 / 1000;
		auto commands = md::DeskDevice::panelSequenceCommands({*function}, tap);
		for(const auto& c : md::DeskDevice::panelSequenceCommands({*key}, md::g_samplerate * 2))
			commands.push_back(c);
		for(const auto& c : md::DeskDevice::panelSequenceCommands({{key->row, 0}, {function->row, 0}}, tap))
			commands.push_back(c);
		editFlow::panelOut(4);
		return m_processor.sendDeskCommands(commands, 4);
	}

	bool StudioLink::editPattern(const uint8_t _pattern, const std::vector<elektronData::PatternEdit>& _edits) const
	{
		return m_ramBridge && m_ramBridge->isAvailable()
			&& m_processor.sendDeskCommands(md::DeskDevice::patternEditCommands(_pattern, _edits));
	}

	bool StudioLink::turnKnob(const uint8_t _encoder, const int _steps) const
	{
		const auto command = md::panelEncoderCommand(md::MachineModel::Machinedrum,
			static_cast<md::PanelEncoder>(_encoder));
		if(_encoder > 7 || !command || !_steps)
			return false;
		if(m_processor.machineFacts().kind == MachineFacts::Kind::Native)
			return m_processor.sendDeskCommands({NativeDevice::knobCommand(_encoder, _steps)});
		// One packet a step, through the device's panel sequence, so its pending fact covers them. (A
		// packet can carry several steps, but with FUNCTION held the firmware then loses some: measured,
		// editFlowBenchTest tweak and mdDeskFirmwareTest tweak.)
		const std::vector<md::PanelPacket> steps(static_cast<size_t>(std::abs(_steps)),
			md::PanelPacket{*command, static_cast<uint8_t>(_steps > 0 ? 0x01 : 0xff)});
		editFlow::panelOut(steps.size());
		return m_processor.sendDeskCommands(md::DeskDevice::panelSequenceCommands(steps, 1), steps.size());
	}

	mdDesk::Telemetry StudioLink::readTelemetry()
	{
		// The device can be replaced (ROM change, state restore): look again when the facts name another one.
		const auto device = m_processor.machineFacts().deviceId;
		if(!m_handlesKnown || device != m_handlesDevice)
		{
			m_handlesKnown = true;
			m_handlesDevice = device;
			m_telemetry = m_processor.getPlugin().withDeviceLocked(
				[](synthLib::Device* _base) -> std::shared_ptr<const md::DeskDevice::SequencerTelemetry>
			{
				if(const auto* native = dynamic_cast<const NativeDevice*>(_base))
					return native->telemetry();
				auto* device = dynamic_cast<md::DeskDevice*>(_base);
				return device ? device->getSequencerTelemetry() : nullptr;
			});
			m_panel = m_processor.getPlugin().withDeviceLocked([](synthLib::Device* _base) -> std::shared_ptr<md::FrontPanelPublisher>
			{
				auto* device = dynamic_cast<md::DeskDevice*>(_base);
				return device ? device->getFrontPanelPublisher() : nullptr;
			});
			m_ramBridge = m_processor.getPlugin().withDeviceLocked([](synthLib::Device* _base) -> std::shared_ptr<const md::RamBridge>
			{
				auto* device = dynamic_cast<md::DeskDevice*>(_base);
				return device ? device->getRamBridge() : nullptr;
			});
		}
		mdDesk::Telemetry t;
		if(!m_telemetry)
			return t;
		const int step = m_telemetry->step.load(std::memory_order_relaxed);
		const int playing = m_telemetry->playing.load(std::memory_order_relaxed);
		t.valid = step >= 0 && playing >= 0;
		t.patternEdits = t.valid && m_ramBridge && m_ramBridge->isAvailable();
		t.step = step;
		t.pattern = m_telemetry->pattern.load(std::memory_order_relaxed);
		t.playing = playing == 1;
		t.recording = m_telemetry->recording.load(std::memory_order_relaxed) == 1;
		t.gridEdit = m_telemetry->gridEdit.load(std::memory_order_relaxed) == 1;
		t.knobPage = m_telemetry->knobPage.load(std::memory_order_relaxed);
		t.bootAnimation = m_telemetry->bootAnimation.load(std::memory_order_relaxed);
		t.mutes = m_telemetry->mutes.load(std::memory_order_relaxed);
		t.panelPending = m_telemetry->panelPending.load(std::memory_order_relaxed);
		t.songRow = m_telemetry->songRow.load(std::memory_order_relaxed);
		t.songRepeats = m_telemetry->songRepeats.load(std::memory_order_relaxed);
		const int active = m_telemetry->chainActive.load(std::memory_order_relaxed);
		t.chainKnown = active >= 0;
		if(t.chainKnown)
		{
			t.chain.active = active == 1;
			t.chain.next = m_telemetry->chainNext.load(std::memory_order_relaxed);
			const int length = std::min(16, m_telemetry->chainLength.load(std::memory_order_relaxed));
			for(int i = 0; i < length; ++i)
				t.chain.patterns.push_back(m_telemetry->chain[static_cast<size_t>(i)].load(std::memory_order_relaxed));
		}
		if(m_processor.machineFacts().kind == MachineFacts::Kind::Native)
			t.bankGroup = 0;	// its BANK GROUP key counts for the chain after it only
		else if(m_panel)
		{
			const auto panel = m_panel->read();
			using L = md::FrontPanel::ModeLed;
			if(panel.wasLedBankWritten(md::FrontPanel::LedBank::Mode))
				t.bankGroup = panel.getModeLed(L::BankGroupEH) ? 1 : panel.getModeLed(L::BankGroupAD) ? 0 : -1;
		}
		return t;
	}

	bool StudioLink::readWorkingKit(Bytes& _region)
	{
		using T = md::DeskDevice::SequencerTelemetry;
		static_assert(T::g_workingKitAddress == elektronData::g_mdWorkingKitRegionAddress
			&& T::g_workingKitSize == elektronData::g_mdWorkingKitRegionSize && T::g_tonalMaskAddress == elektronData::g_mdTonalMaskAddress
			&& T::g_tonalMaskSize == elektronData::g_mdTonalMaskSize, "working-kit region: mdLib and elektronData disagree");
		if(!m_telemetry)
			return false;
		// the kit this link has already: nothing to copy
		if(m_workingKitSource == m_telemetry.get() && m_telemetry->workingKitIs(m_workingKitSequence))
			return false;
		uint32_t sequence = 0;
		if(!m_telemetry->readWorkingKit(_region, sequence))
			return false;
		// A new device (state restore, ROM change) starts its own sequence.
		if(sequence == m_workingKitSequence && m_workingKitSource == m_telemetry.get())
			return false;
		m_workingKitSequence = sequence;
		m_workingKitSource = m_telemetry.get();
		return true;
	}

	bool StudioLink::readSampleBank(std::shared_ptr<const elektronData::MdSampleBank>& _bank, const bool _again)
	{
		uint32_t sequence = 0;
		// the exchange is the device's: looked up again (under the lock) only for another device (DESIGN-audio-lock.md
		// step 2). The cached exchange stays alive, so another one never has its address.
		const auto device = m_processor.machineFacts().deviceId;
		if(!m_sampleKnown || device != m_sampleDevice)
		{
			m_sampleKnown = true;
			m_sampleDevice = device;
			m_nativeSamples = m_processor.getPlugin().withDeviceLocked([](synthLib::Device* _base) -> std::shared_ptr<NativeDevice::Samples>
			{
				const auto* native = dynamic_cast<const NativeDevice*>(_base);
				return native ? native->samples() : nullptr;
			});
			m_sampleExchange = m_processor.getPlugin().withDeviceLocked([&](synthLib::Device* _base) -> std::shared_ptr<md::SampleExchange>
			{
				auto* desk = dynamic_cast<md::DeskDevice*>(_base);
				return desk ? desk->sampleExchange() : nullptr;
			});
		}
		const auto& exchange = m_sampleExchange;
		const void* const source = m_nativeSamples ? static_cast<const void*>(m_nativeSamples.get()) : exchange.get();
		// the list is built from the audio thread's raw copy here, without the lock the audio thread needs
		auto bank = m_nativeSamples ? m_nativeSamples->read(sequence) : exchange ? exchange->read(sequence) : nullptr;
		if(!bank || (!_again && sequence == m_sampleSequence && source == m_sampleSource))
			return false;
		m_sampleSequence = sequence;
		m_sampleSource = source;
		_bank = std::move(bank);
		return true;
	}

	uint64_t StudioLink::audition(const elektronData::AuditionClip& _clip)
	{
		return m_processor.getPlugin().withDeviceLocked([&](synthLib::Device* _base) -> uint64_t
		{
			if(auto* native = dynamic_cast<NativeDevice*>(_base))
				return native->audition(_clip);
			auto* device = dynamic_cast<md::DeskDevice*>(_base);
			return device && device->isValid() ? device->audition(_clip) : 0;
		});
	}

	elektronData::AuditionStatus StudioLink::auditionStatus() const
	{
		// published with the facts after every block and after audition() itself
		const auto f = m_processor.machineFacts();
		return f.desk || f.kind == MachineFacts::Kind::Native ? f.audition : elektronData::AuditionStatus{};
	}

	bool StudioLink::readLcd(std::vector<uint8_t>& _bits)
	{
		if(!m_panel)
			return false;
		const auto panel = m_panel->read();
		_bits.assign(md::FrontPanel::g_lcdWidth * md::FrontPanel::g_lcdHeight / 8, 0);
		for(uint32_t y = 0; y < md::FrontPanel::g_lcdHeight; ++y)
			for(uint32_t x = 0; x < md::FrontPanel::g_lcdWidth; ++x)
				if(panel.getLcdPixel(x, y))
					_bits[y * 16 + x / 8] |= static_cast<uint8_t>(0x80 >> (x & 7));
		return true;
	}

	deskCore::LifeFacts::Probe StudioLink::probe()
	{
		const auto p = look();
		// The machine runs (again): the desk starts over now, and a kit that this link gave it before that is gone.
		// Nobody writes the region again until something changes, so the page would show the stored kit over the
		// restored one that plays.
		if(p == deskCore::LifeFacts::Probe::Running && m_probed != p)
			m_workingKitSource = nullptr;
		m_probed = p;
		return p;
	}

	deskCore::LifeFacts::Probe StudioLink::look() const
	{
		using P = deskCore::LifeFacts::Probe;
		// from the facts the audio thread published (DESIGN-audio-lock.md step 2): no device lock every desk step
		const auto f = m_processor.machineFacts();
		// No device yet (the processor is still making or replacing it): not a missing ROM.
		// Only a device that exists and has no valid firmware is a definite NO ROM.
		if(f.kind == MachineFacts::Kind::Native)
		{
			if(f.deviceId == m_nativeSeen && f.hardwareEpoch == m_nativeEpoch)
				return P::Running;
			m_nativeSeen = f.deviceId;
			m_nativeEpoch = f.hardwareEpoch;
			return P::Loading;	// what it held before is not known any more: the desk reads it again
		}
		m_nativeSeen = 0;
		if(!f.desk)
			return f.kind == MachineFacts::Kind::NoRom ? P::Missing : P::Loading;
		if(!f.valid)
			return P::Missing;
		if(!md::isLikeMdOs163(f.firmware))
			return P::Unsupported;
		if(f.restorePending)
			return P::Loading;
		// No UW factory cache yet (the first start in this data folder): the firmware formats its sample
		// flash and the processor starts it again (serviceFactoryInitialization). That first run prepares
		// the machine; the start the page shows, with its animation, is the one after it (B-003).
		if(f.factoryFlashInitializationExpected)
			return P::Loading;
		if(!f.firmwareMidiReady)
			return P::Booting;
		return P::Running;
	}

	void StudioLink::onDeviceSysex(const synthLib::SysexBuffer& _message)
	{
		// Drain thread -> message thread; the Desk is single-threaded.
		// our own engine's answers to a sample dump (SDS: ACK, NAK) too: they pace the sender
		const bool sds = _message.size() >= 6 && _message[0] == 0xf0 && _message[1] == 0x7e
			&& m_processor.machineFacts().kind == MachineFacts::Kind::Native;
		if(!sds && (_message.size() < 9 || _message[0] != 0xf0 || _message[4] != 0x02))
			return;
		juce::MessageManager::callAsync([alive = std::weak_ptr<StudioLink*>(m_alive),
			m = Bytes(_message.begin(), _message.end())]
		{
			const auto self = alive.lock();
			if(self && *self && (*self)->onSysex)
				(*self)->onSysex(m);
		});
	}
}
