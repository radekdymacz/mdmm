#include "mmStudioLink.h"
#include "mdEditFlowCounters.h"

#include "mdController.h"
#include "mdNativeDevice.h"
#include "mdPluginProcessor.h"
#include "mdDeskHost.h"

#include "deskWire/mmWire.h"

#include "mmDesk/mmRecv.h"

#include "elektronData/mmLayers.h"
#include "elektronData/syxImport.h"

#include "mdLib/mdhardware.h"
#include "mdLib/mdpanelsequence.h"

#include "jucePluginLib/parameter.h"
#include "synthLib/plugin.h"

#include "juce_events/juce_events.h"

#include <algorithm>
#include <utility>

namespace mdJucePlugin
{
	namespace
	{
		// parameterDescriptions_mm.json: pages 0-6 (8 each), 7 level, 8 mute.
		constexpr const char* g_names[7][8] = {
			{"SynthesisA", "SynthesisB", "SynthesisC", "SynthesisD", "SynthesisE", "SynthesisF", "SynthesisG", "SynthesisH"},
			{"AmpAttack", "AmpHold", "AmpDecay", "AmpRelease", "AmpDistortion", "AmpVolume", "AmpPan", "AmpPortamento"},
			{"FilterBase", "FilterWidth", "FilterHighpassQ", "FilterLowpassQ", "FilterAttack", "FilterDecay", "FilterBaseOffset", "FilterWidthOffset"},
			{"EffectsEqFrequency", "EffectsEqGain", "EffectsSampleRate", "EffectsDelayTime", "EffectsDelaySend", "EffectsDelayFeedback", "EffectsDelayBase", "EffectsDelayWidth"},
			{"Lfo1Page", "Lfo1Destination", "Lfo1Trigger", "Lfo1Waveform", "Lfo1Multiplier", "Lfo1Speed", "Lfo1Interlace", "Lfo1Depth"},
			{"Lfo2Page", "Lfo2Destination", "Lfo2Trigger", "Lfo2Waveform", "Lfo2Multiplier", "Lfo2Speed", "Lfo2Interlace", "Lfo2Depth"},
			{"Lfo3Page", "Lfo3Destination", "Lfo3Trigger", "Lfo3Waveform", "Lfo3Multiplier", "Lfo3Speed", "Lfo3Interlace", "Lfo3Depth"}};

		std::optional<md::PanelControl> control(const mmDesk::Key _k)
		{
			using K = mmDesk::Key;
			using C = md::PanelControl;
			switch(_k)
			{
			case K::Exit: return C::Exit;
			case K::Enter: return C::Enter;
			case K::Up: return C::Up;
			case K::Down: return C::Down;
			case K::Left: return C::Left;
			case K::Right: return C::Right;
			case K::Play: return C::Play;
			case K::Stop: return C::Stop;
			case K::Global: return C::Kit;
			case K::Record: return C::Record;
			case K::LiveRecord: return C::Play;	// with RECORD held
			case K::MuteWindow: return C::BankGroup;	// with FUNCTION
			case K::BankGroup: return C::BankGroup;
			case K::Trig9: case K::Trig10: case K::Trig11: case K::Trig12: case K::Trig13: case K::Trig14:
				return static_cast<C>(static_cast<int>(C::Trigger1) + 8 + (static_cast<int>(_k) - static_cast<int>(K::Trig9)));
			case K::Transpose: return C::BankB;	// with FUNCTION
			case K::Track1: case K::Track2: case K::Track3: case K::Track4: case K::Track5: case K::Track6:
				return static_cast<C>(static_cast<int>(C::Track1) + (static_cast<int>(_k) - static_cast<int>(K::Track1)));
			case K::KnobUp: case K::KnobDown: return std::nullopt;	// an encoder, not a key (pressKeys)
			case K::StepRecord: return C::Record;	// with STOP held
			case K::ExitDown: case K::ExitUp: return C::Exit;	// half a press each
			case K::Kit: return C::Kit;
			}
			return std::nullopt;
		}
	}

	MmStudioLink::MmStudioLink(AudioPluginAudioProcessor& _processor, Controller& _controller)
		: m_processor(_processor)
		, m_controller(_controller)
		, m_alive(std::make_shared<MmStudioLink*>(this))
		, m_sysexListener(_controller.evDeviceSysex, [this](const synthLib::SysexBuffer& _m) { onDeviceSysex(_m); })
	{
		for(uint8_t t = 0; t < 6; ++t)
		{
			for(uint8_t pg = 0; pg <= 8; ++pg)
			{
				for(uint8_t i = 0; i < (pg < 7 ? 8 : 1); ++i)
				{
					auto* p = parameter(t, pg, i);
					if(!p)
						continue;
					const uint64_t bit = uint64_t{1} << (pg < 7 ? pg * 8 + i : 56 + (pg - 7));
					m_paramListeners.emplace_back(p->onValueChanged, [this, t, bit](pluginLib::Parameter*)
					{
						m_dirtyParams[t].fetch_or(bit, std::memory_order_relaxed);
					});
				}
			}
		}
	}

	MmStudioLink::~MmStudioLink()
	{
		*m_alive = nullptr;
	}

	const char* MmStudioLink::parameterName(const uint8_t _page, const uint8_t _index)
	{
		if(_page < 7)
			return _index < 8 ? g_names[_page][_index] : "";
		return _page == 7 ? "Level" : _page == 8 ? "Mute" : "";
	}

	pluginLib::Parameter* MmStudioLink::parameter(const uint8_t _track, const uint8_t _page, const uint8_t _index) const
	{
		if(_track > 5 || _page > 8)
			return nullptr;
		const auto* name = parameterName(_page, _index);
		return *name ? m_controller.getParameter(name, _track) : nullptr;
	}

	void MmStudioLink::sendSysex(const Bytes& _message) const
	{
		// LOAD PATTERN, LOAD KIT, SAVE KIT: the values made before go first
		if(_message.size() > 7 && _message[0] == 0xf0 && _message[6] >= 0x57 && _message[6] <= 0x59)
			m_controller.deliverHeldParameterChanges();
		editFlow::sysexOut(_message);
		// B-195: a waveform request (0x5E): the controller's status polls wait while its dump may come back (a whole
		// dump's time on a cable, 2.3 s of machine time; wall time here, so twice that for an emulator behind). Our own
		// engine answers at once: held, the parameters would reach it up to six seconds late.
		if(_message.size() > 7 && _message[0] == 0xf0 && _message[6] == elektronData::g_mmWaveRequest
			&& m_processor.machineFacts().kind != MachineFacts::Kind::Native)
			m_controller.holdStatusPolls(6000);
		synthLib::SMidiEvent event(synthLib::MidiEventSource::Editor);
		event.sysex.assign(_message.begin(), _message.end());
		m_processor.addMidiEvent(event);
	}

	bool MmStudioLink::setParam(const uint8_t _track, const uint8_t _page, const uint8_t _index, const uint8_t _value) const
	{
		auto* p = parameter(_track, _page, _index);
		if(!p)
			return false;
		// A desk restore after a pattern dump is an explicit delivery. The firmware may have
		// reloaded its stored kit while the plug-in parameter still caches the unsaved value;
		// Parameter::sendToSynth would then suppress the CC as unchanged (B-027).
		if(p->getUnnormalizedValue() == _value)
		{
			m_controller.sendParameterChange(*p, _value, pluginLib::Parameter::Origin::Ui);
			return true;
		}
		p->setUnnormalizedValueNotifyingHost(static_cast<int>(_value), pluginLib::Parameter::Origin::Ui);
		return true;
	}

	bool MmStudioLink::paramsHeld() const
	{
		return !m_controller.isAutomationSynchronized();
	}

	void MmStudioLink::sendNrpn(const uint8_t _track, const uint8_t _param, const uint8_t _value) const
	{
		// NRPN on the base channel, the wire's own encoding (deskWire::mm::nrpn).
		for(const auto& m : deskWire::mm::nrpn(static_cast<uint8_t>(m_controller.getAutomationBaseChannel() & 0x0f), _track, _param, _value))
			m_processor.addMidiEvent(synthLib::SMidiEvent(synthLib::MidiEventSource::Editor, m[0], m[1], m[2]));
	}

	bool MmStudioLink::sendMidi(const uint8_t _status, const uint8_t _data1, const uint8_t _data2) const
	{
		if(_status < 0x80 || _status >= 0xf0 || _data1 > 0x7f || _data2 > 0x7f)
			return false;
		m_processor.addMidiEvent(synthLib::SMidiEvent(synthLib::MidiEventSource::Editor, _status, _data1, _data2));
		return true;
	}

	bool MmStudioLink::sendShort(const Bytes& _message) const
	{
		if(_message.empty() || _message.size() > 3 || _message[0] < 0x80 || _message[0] == 0xf0)
			return false;
		m_processor.addMidiEvent(synthLib::SMidiEvent(synthLib::MidiEventSource::Editor, _message[0], _message.size() > 1 ? _message[1] : 0,
			_message.size() > 2 ? _message[2] : 0));
		return true;
	}

	// Our own engine has no panel: what the desk's key sequences are for, as commands. The transposes of a pattern that
	// plays (the TRANSPOSE screen) need none: it plays them from the dump. Not a key the engine has: false.
	bool MmStudioLink::pressNativeKeys(const std::vector<mmDesk::Key>& _keys) const
	{
		using K = mmDesk::Key;
		using N = NativeDevice;
		if(mmDesk::RecvSession::isEnterMacro(_keys))
			return m_processor.sendDeskCommands({N::keyCommand(N::OpenRecv)});
		if(mmDesk::WaveRecv::isReceiveMacro(_keys))
			return m_processor.sendDeskCommands({N::keyCommand(N::OpenWaves)});
		if(const auto wave = mmDesk::WaveRecv::eraseMacroWave(_keys))
		{
			auto c = N::keyCommand(N::EraseWave);
			c.b = static_cast<uint32_t>(*wave + 1);
			return m_processor.sendDeskCommands({c});
		}
		if(std::find(_keys.begin(), _keys.end(), K::Transpose) != _keys.end())
			return true;
		constexpr std::array<std::pair<K, uint32_t>, 11> plain{{{K::Play, N::Play}, {K::Stop, N::Stop}, {K::BankGroup, N::BankGroup}, {K::Record, N::Record},
			{K::LiveRecord, N::RecordLive}, {K::StepRecord, N::RecordSteps}, {K::ExitDown, N::ExitDown}, {K::ExitUp, N::ExitUp}, {K::Left, N::StepLeft},
			{K::Right, N::StepRight}, {K::Enter, N::StepClear}}};
		std::vector<synthLib::DeviceCommand> commands;
		bool mutes = false;		// the MUTE window is open
		for(const auto k : _keys)
		{
			if(k == K::MuteWindow)
				mutes = true;
			else if(k == K::Exit && std::exchange(mutes, false))
				continue;
			else if(k == K::Exit)
				commands.push_back(N::keyCommand(N::CloseRecv));
			else if(const auto key = std::find_if(plain.begin(), plain.end(), [&](const auto& _p) { return _p.first == k; }); key != plain.end())
				commands.push_back(N::keyCommand(key->second));
			else if(k >= K::Track1 && k <= K::Track6)
				commands.push_back(N::keyCommand(N::Track1 + (static_cast<uint32_t>(k) - static_cast<uint32_t>(K::Track1))));
			else if(mutes && k >= K::Trig9 && k <= K::Trig14)
				commands.push_back(N::keyCommand(N::MidiMute1 + (static_cast<uint32_t>(k) - static_cast<uint32_t>(K::Trig9))));
			else
				return false;
		}
		return m_processor.sendDeskCommands(commands);
	}

	bool MmStudioLink::pressKeys(const std::vector<mmDesk::Key>& _keys) const
	{
		if(m_processor.machineFacts().kind == MachineFacts::Kind::Native)
			return pressNativeKeys(_keys);
		std::vector<md::PanelPacket> states;
		const auto fn = md::panelPacket(md::MachineModel::Monomachine, md::PanelControl::Function);
		const auto rec = md::panelPacket(md::MachineModel::Monomachine, md::PanelControl::Record);
		const auto stop = md::panelPacket(md::MachineModel::Monomachine, md::PanelControl::Stop);
		const auto knobA = md::panelEncoderCommand(md::MachineModel::Monomachine, md::PanelEncoder::DataEntryA);
		for(const auto k : _keys)
		{
			if(mmDesk::isKnob(k))
			{
				// DATA ENTRY A: one pulse a state (B-060)
				if(!knobA)
					return false;
				for(int i = 0; i < mmDesk::g_knobPulses; ++i)
					states.push_back({*knobA, static_cast<uint8_t>(k == mmDesk::Key::KnobUp ? 0x01 : 0xff)});
				continue;
			}
			const auto c = control(k);
			const auto pk = c ? md::panelPacket(md::MachineModel::Monomachine, *c) : std::nullopt;
			if(!pk || !fn || !rec || !stop)
				return false;
			if(mmDesk::isHalf(k))
			{
				// a key held down for a while (EXIT while LIVE RECORDING erases), or let go
				states.push_back(mmDesk::isRelease(k) ? md::PanelPacket{pk->row, 0} : *pk);
				continue;
			}
			if(mmDesk::isChord(k))
			{
				// FUNCTION (RECORD for LIVE RECORDING, STOP for STEP RECORDING) held while the key goes down and up
				const auto held = mmDesk::heldIsRecord(k) ? *rec : mmDesk::heldIsStop(k) ? *stop : *fn;
				md::PanelRowState rows;
				states.push_back(rows.press(held));
				states.push_back(rows.press(*pk));
				states.push_back(rows.release(*pk));
				states.push_back(rows.release(held));
				continue;
			}
			states.push_back(*pk);
			states.push_back({pk->row, 0});
		}
		editFlow::panelOut(states.size());
		// 10 ms each, in machine time (the audio thread sends them).
		return m_processor.sendDeskCommands(md::DeskDevice::panelSequenceCommands(states, md::g_samplerate * 10 / 1000), states.size());
	}

	bool MmStudioLink::editPattern(const uint8_t _pattern, const std::vector<elektronData::PatternEdit>& _edits) const
	{
		return m_ramBridge && m_ramBridge->isAvailable()
			&& m_processor.sendDeskCommands(md::DeskDevice::patternEditCommands(_pattern, _edits));
	}

	bool MmStudioLink::pressBankTrigs(const uint8_t _bank, const std::vector<uint8_t>& _trigs) const
	{
		if(m_processor.machineFacts().kind == MachineFacts::Kind::Native)
		{
			auto c = NativeDevice::keyCommand(NativeDevice::BankTrigs);
			if(_trigs.empty() || _trigs.size() > c.data.size())
				return false;
			c.b = _bank;
			c.size = static_cast<uint32_t>(_trigs.size());
			std::copy(_trigs.begin(), _trigs.end(), c.data.begin());
			return m_processor.sendDeskCommands({c});
		}
		std::string spec = "chain:" + std::to_string(_bank & 3) + ":";
		for(size_t i = 0; i < _trigs.size(); ++i)
			spec += (i ? "," : "") + std::to_string(_trigs[i]);
		const auto states = md::panelKeySequence(md::MachineModel::Monomachine, spec);
		if(states.empty())
			return false;
		editFlow::panelOut(states.size());
		return m_processor.sendDeskCommands(md::DeskDevice::panelSequenceCommands(states, md::g_samplerate * 10 / 1000), states.size());
	}

	mmDesk::Telemetry MmStudioLink::readTelemetry()
	{
		// the handles again only when the facts name another device (DESIGN-audio-lock.md step 2)
		const auto facts = m_processor.machineFacts();
		const auto device = facts.deviceId;
		if(!m_handlesKnown || device != m_handlesDevice)
		{
			m_handlesKnown = true;
			m_handlesDevice = device;
			m_telemetry = m_processor.getPlugin().withDeviceLocked(
				[](synthLib::Device* _base) -> std::shared_ptr<const md::MmTelemetry>
			{
				if(const auto* native = dynamic_cast<const NativeDevice*>(_base))
					return native->mmTelemetry();
				auto* device = dynamic_cast<md::DeskDevice*>(_base);
				return device ? device->getMmTelemetry() : nullptr;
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
		mmDesk::Telemetry t;
		if(!m_telemetry)
			return t;
		t.machineMs = static_cast<double>(facts.cycles) * 1000.0 / md::g_ucClockHz;
		t.blocks = m_telemetry->blocks.load(std::memory_order_acquire);
		t.step = m_telemetry->step.load(std::memory_order_relaxed);
		t.pattern = m_telemetry->pattern.load(std::memory_order_relaxed);
		const int running = m_telemetry->running.load(std::memory_order_relaxed);
		t.valid = t.step >= 0 && running >= 0;
		t.patternEdits = t.valid && m_ramBridge && m_ramBridge->isAvailable();
		t.running = running == 1;
		t.songs = m_telemetry->songs.load(std::memory_order_relaxed);
		t.ownTracks = m_telemetry->ownTracks.load(std::memory_order_relaxed);
		t.screen = md::MmTelemetry::screenOf(m_telemetry->screen.load(std::memory_order_relaxed));
		t.recvCount = m_telemetry->recvCount.load(std::memory_order_relaxed);
		t.recvErrors = m_telemetry->recvErrors.load(std::memory_order_relaxed);
		t.recvActive = m_telemetry->recvActive.load(std::memory_order_relaxed) == 1;
		t.tempo = m_telemetry->tempo.load(std::memory_order_relaxed);
		t.mutes = m_telemetry->mutes.load(std::memory_order_relaxed);
		t.recording = m_telemetry->recording.load(std::memory_order_relaxed);
		t.stepCursor = m_telemetry->stepCursor.load(std::memory_order_relaxed);
		t.bankGroup = m_telemetry->bankGroup.load(std::memory_order_relaxed);
		t.songRow = m_telemetry->songRow.load(std::memory_order_relaxed);
		t.songSteps = m_telemetry->songSteps.load(std::memory_order_relaxed);
		t.chainKnown = m_telemetry->readChain(t.chain.active, t.chain.next, t.chain.patterns);
		return t;
	}

	bool MmStudioLink::readWorkingKit(Bytes& _region)
	{
		if(!m_telemetry)
			return false;
		// the kit this link has already: nothing to copy
		if(m_workingKitSource == m_telemetry.get() && m_telemetry->workingKitIs(m_workingKitSequence))
			return false;
		uint32_t sequence = 0;
		if(!m_telemetry->readWorkingKit(_region, sequence))
			return false;
		if(sequence == m_workingKitSequence && m_workingKitSource == m_telemetry.get())
			return false;
		m_workingKitSequence = sequence;
		m_workingKitSource = m_telemetry.get();
		return true;
	}

	deskCore::LifeFacts::Probe MmStudioLink::probe()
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

	deskCore::LifeFacts::Probe MmStudioLink::look() const
	{
		using P = deskCore::LifeFacts::Probe;
		// from the facts the audio thread published (DESIGN-audio-lock.md step 2): no device lock every desk step
		const auto f = m_processor.machineFacts();
		if(f.kind == MachineFacts::Kind::Native)
		{
			if(f.deviceId == m_nativeSeen && f.hardwareEpoch == m_nativeEpoch)
				return P::Running;
			m_nativeSeen = f.deviceId;
			m_nativeEpoch = f.hardwareEpoch;
			return P::Loading;	// what it held before is not known any more: the desk reads it again
		}
		m_nativeSeen = 0;
		// No device yet: not a missing ROM (P5). Only an invalid device is a definite NO ROM.
		if(!f.desk)
			return f.kind == MachineFacts::Kind::NoRom ? P::Missing : P::Loading;
		if(!f.valid)
			return P::Missing;
		if(!md::isLikeMmOs132b(f.firmware))
			return P::Unsupported;
		if(f.restorePending)
			return P::Loading;
		return f.firmwareMidiReady ? P::Running : P::Booting;
	}

	bool MmStudioLink::readLcd(std::vector<uint8_t>& _bits) const
	{
		// B-036: the panel the device publishes, without the plug-in's device lock (as the Machinedrum's, StudioLink)
		if(m_panel)
		{
			const auto panel = m_panel->read();
			_bits.assign(1024, 0);
			for(uint32_t y = 0; y < 64; ++y)
				for(uint32_t x = 0; x < 128; ++x)
					if(panel.getLcdPixel(x, y))
						_bits[y * 16 + x / 8] |= static_cast<uint8_t>(0x80 >> (x & 7));
			return true;
		}
		// no machine (the facts say so): nothing to lock for
		if(const auto f = m_processor.machineFacts(); !f.desk || !f.valid)
			return false;
		return m_processor.getPlugin().withDeviceLocked([&](synthLib::Device* _base)
		{
			auto* device = dynamic_cast<md::DeskDevice*>(_base);
			if(!device || !device->isValid())
				return false;
			const auto panel = device->getFrontPanelSnapshot();
			_bits.assign(1024, 0);
			for(uint32_t y = 0; y < 64; ++y)
				for(uint32_t x = 0; x < 128; ++x)
					if(panel.getLcdPixel(x, y))
						_bits[y * 16 + x / 8] |= static_cast<uint8_t>(0x80 >> (x & 7));
			return true;
		});
	}

	void MmStudioLink::drainParameterChanges(const std::function<void(uint8_t, uint8_t, uint8_t, uint8_t)>& _visit)
	{
		for(uint8_t t = 0; t < 6; ++t)
		{
			auto bits = m_dirtyParams[t].exchange(0, std::memory_order_relaxed);
			for(uint8_t b = 0; bits; ++b, bits >>= 1)
			{
				if(!(bits & 1))
					continue;
				const uint8_t page = b < 56 ? b / 8 : static_cast<uint8_t>(7 + (b - 56));
				const uint8_t index = b < 56 ? b % 8 : 0;
				if(const auto* p = parameter(t, page, index))
					_visit(t, page, index, static_cast<uint8_t>(p->getUnnormalizedValue()));
			}
		}
	}

	void MmStudioLink::onDeviceSysex(const synthLib::SysexBuffer& _message)
	{
		if(_message.size() < 9 || _message[0] != 0xf0)
			return;
		// the Monomachine's own, or a document with T7-T16 (elektronData/mmLayers.h)
		if(_message[4] != 0x03 && !elektronData::mmOwnKind({_message.begin(), _message.end()}))
			return;
		juce::MessageManager::callAsync([alive = std::weak_ptr<MmStudioLink*>(m_alive), m = Bytes(_message.begin(), _message.end())]
		{
			const auto self = alive.lock();
			if(self && *self && (*self)->onSysex)
				(*self)->onSysex(m);
		});
	}
}
