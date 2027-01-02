#include "mdDesk.h"

#include "mdDeskMachine.h"

#include "deskWire/mdWire.h"

#include "elektronData/mdNames.h"
#include "elektronData/mdValidate.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <map>

namespace mdDesk
{
	using Value = elektronData::json::Value;

	Desk::Desk(Port _port, const Profile& _profile) : Desk(defaultAdapter(_profile, _port.device), _port)
	{
	}

	Desk::Desk(std::unique_ptr<MdAdapter> _adapter, Port _port)
		: deskCore::Desk<MdModel, MdAdapter>(std::move(_adapter), _port.toPage, _port.device.nowMs, _port.ready)
		, m_saveSetup(std::move(_port.saveSetup))
		, m_device(_port.device)
	{
	}

	namespace
	{
		const MdMachine* mdMachineOf(const MdAdapter& _a) { return dynamic_cast<const MdMachine*>(&_a); }
	}

	const mdDataLink::Session::State& Desk::linkState() const
	{
		static const mdDataLink::Session::State none;
		const auto* m = mdMachineOf(machine());
		return m ? m->linkState() : none;
	}

	bool Desk::isReady() const
	{
		const auto* m = mdMachineOf(machine());
		return m ? m->replied() : deskCore::takesMidi(lifecycle());
	}

	double Desk::lastRoundTripMs() const
	{
		const auto* m = mdMachineOf(machine());
		return m ? m->lastRoundTripMs() : -1;
	}

	std::unique_ptr<MdAdapter> Desk::defaultAdapter(const Profile& _profile, const DevicePort& _device)
	{
		return std::make_unique<MdMachine>(_profile, _device);
	}

	// ---- the editor's setup: the app modulators and the knob rows ----

	// The table's Owner::Setup rows, one function each.
	const std::map<std::string, void (Desk::*)(const Value&)>& Desk::setups()
	{
		static const std::map<std::string, void (Desk::*)(const Value&)> map{
			{"modSet", &Desk::setModulators}, {"knobs", &Desk::setKnobs}, {"soloSet", &Desk::setSolo}, {"followSet", &Desk::setFollow},
			{"sampleName", &Desk::renameSample}, {"sampleCopy", &Desk::copySample}, {"samplePaste", &Desk::pasteSample},
			{"ramToRom", &Desk::ramToRom}, {"sampleUndo", &Desk::undoSample}, {"sampleErase", &Desk::eraseSample}, {"sampleEraseAll", &Desk::eraseAllSamples}, {"sampleWave", &Desk::sampleWave}, {"audition", &Desk::audition}, {"auditionStop", &Desk::auditionStop}};
		return map;
	}

	std::vector<std::string> Desk::setupOps()
	{
		std::vector<std::string> ops;
		for(const auto& [op, f] : setups())
			ops.push_back(op);
		return ops;
	}

	void Desk::onSetup(const Value& _message)
	{
		const auto it = setups().find(deskCore::opOf(_message));
		if(it == setups().end())
			result(_message, {"no such setup"}, {});
		else
			(this->*(it->second))(_message);
		publishSampleHistory(false);
	}

	// App-only LFO and random sources (deskMod.h): the page sends the whole setup.
	void Desk::setModulators(const Value& _message)
	{
		std::vector<std::string> errors;
		if(const auto setup = modSetupFromJson(*_message.find("doc"), errors, g_mdModLimits))
		{
			m_mods.setSetup(*setup);
			m_setup.modulators = *setup;
			saveSetup();
		}
		result(_message, errors, {});
		publishModulators();
	}

	// The Control workspace's knob rows: which CC each row is.
	void Desk::setKnobs(const Value& _message)
	{
		std::vector<int> ccs;
		for(const auto& v : _message.find("ccs")->asArray())
			ccs.push_back(v.isNumber() ? static_cast<int>(v.asNumber()) : -1);
		auto errors = validateKnobCcs(ccs);
		if(errors.empty())
		{
			// one intent, one command: the knob row's any-channel mappings follow its CC (the learned ones stay learned)
			std::vector<uint8_t> from, to;
			for(size_t i = 0; i < m_setup.knobCcs.size() && i < ccs.size(); ++i)
			{
				from.push_back(m_setup.knobCcs[i]);
				to.push_back(static_cast<uint8_t>(ccs[i]));
				m_setup.knobCcs[i] = static_cast<uint8_t>(ccs[i]);
			}
			m_setup.mappings = deskCore::moveKnobCcs(m_setup.mappings, from, to);
			saveSetup();
		}
		result(_message, errors, {});
		publishSetup();
	}

	// The page's solo and the mutes the person had before it: kept with the project (B-123). Not echoed: the page
	// knows what it sent; publishSolo says it again when a project is opened, after a reset and when the page is made.
	void Desk::setSolo(const Value& _message)
	{
		std::vector<std::string> errors;
		if(const auto solo = deskCore::solo::fromJson(_message.find("tracks"), _message.find("mutes"), 16, errors, "$"))
		{
			if(m_setup.solo != *solo)
			{
				m_setup.solo = *solo;
				saveSetup();
			}
			deskCore::solo::hand(machine(), m_setup.solo, _message);
		}
		result(_message, errors, {});
	}

	// I-003: follow the last played track. Not echoed (the page knows what it sent); the setup message says it again.
	void Desk::setFollow(const Value& _message)
	{
		const auto* on = _message.find("on");
		const bool follow = on && on->isBool() && on->asBool();
		if(m_setup.followPlayed != follow)
		{
			m_setup.followPlayed = follow;
			saveSetup();
		}
		result(_message, {}, {});
	}

	void Desk::publishSolo()
	{
		if(!m_setup.solo.empty())
			deskCore::solo::hand(machine(), m_setup.solo, Value::object());	// a machine that started again, or a project from an editor that muted for it
		publish(deskCore::solo::message(m_setup.solo, machine().solos()));
	}

	void Desk::onReadyExtra()
	{
		publishSetup();
		publishSolo();
		publishModulators();
		publishSamples();
		publishSampleLoad(true);
		publishSampleHistory(true);
		if(m_audition)
			publishAudition(true);
	}

	// ---- P9: UW samples ----

	void Desk::tick()
	{
		deskCore::Desk<MdModel, MdAdapter>::tick();
		publishSampleLoad();
		pollAudition();
		stepErase();
		flush();
	}

	void Desk::onDeviceSysex(const Bytes& _message)
	{
		deskCore::Desk<MdModel, MdAdapter>::onDeviceSysex(_message);
		if(m_sampleLoad)
		{
			publishSampleLoad();
			flush();
		}
	}

	// The page dropped the samples with every other document; they are the machine's, read again.
	void Desk::onStartOver()
	{
		m_samples.reset();
		m_erase.reset();	// the keys it pressed belong to the machine that went
		m_sampleSteps.clear();	// the memory is read anew: what a step would put back may not be what was there
		publishSetup();	// I-003: the follow option is in it
		publishSolo();	// the page dropped its solo with the rest: the project's is said again
	}

	void Desk::onSampleBank(const elektronData::MdSampleBank& _bank)
	{
		if(m_samples && *m_samples == _bank)
			return;
		m_samples = _bank;
		publishSamples();
		flush();
	}

	void Desk::publishSamples()
	{
		if(!m_samples)
			return;
		Value m = Value::object();
		m.set("type", "samples");
		m.set("doc", elektronData::mdSampleBankToJson(*m_samples));
		publish(m);
	}

	// The slot a sampleWave or audition names, or why there is none to read.
	const elektronData::MdSampleSlot* Desk::sampleSlotOf(const Value& _message, std::string& _why) const
	{
		const auto caps = machine().capabilities();
		if(!caps.has("sampleAudio"))
		{
			_why = caps.reason("sampleAudio");
			return nullptr;
		}
		if(!m_samples)
		{
			_why = "The samples are not read yet.";
			return nullptr;
		}
		const bool ram = _message.find("bank")->asString() == "ram";
		const auto slot = static_cast<size_t>(_message.find("slot")->asNumber());
		const auto& list = ram ? m_samples->ram : m_samples->rom;
		if(slot >= list.size())
		{
			_why = ram ? "There are four RAM slots (0-3)." : "There are 48 ROM slots (0-47).";
			return nullptr;
		}
		if(ram && !m_samples->ramReadable)
		{
			_why = m_samples->ramReason;
			return nullptr;
		}
		return &list[slot];
	}

	void Desk::sampleWave(const Value& _message)
	{
		std::string why;
		const auto* s = sampleSlotOf(_message, why);
		if(s)
			publish(elektronData::mdSampleWaveMessage(*s, static_cast<size_t>(_message.find("bins")->asNumber())));
		result(_message, s ? std::vector<std::string>{} : std::vector<std::string>{why}, {});
	}

	void Desk::audition(const Value& _message)
	{
		std::string why;
		const auto* s = sampleSlotOf(_message, why);
		if(s && (s->empty || !s->pcm || s->pcm->empty() || !s->rate))
		{
			why = "The slot is empty.";
			s = nullptr;
		}
		uint64_t id = 0;
		elektronData::AuditionClip clip;
		if(s)
			clip = {s->pcm, s->rate, s->loop};
		if(const auto* const values = _message.find("values"); s && values && values->isArray() && values->asArray().size() == 8)
		{
			std::array<uint8_t, 8> v{};
			for(size_t i = 0; i < v.size(); ++i)
				v[i] = static_cast<uint8_t>(std::clamp(values->asArray()[i].asNumber(), 0.0, 127.0));
			if(auto played = machine().samplePlayed(*s, v); !played.empty())
				clip = {std::make_shared<const std::vector<int16_t>>(std::move(played)), 44100, std::nullopt};
		}
		if(s && !(id = machine().audition(clip)))
			why = "This engine cannot play a sample.";
		if(!id)
		{
			result(_message, {why}, {});
			return;
		}
		m_audition = Audition{s->ram, s->slot, static_cast<uint32_t>(clip.pcm->size()), clip.rate, id};
		publishAudition(true);
		result(_message, {}, {});
	}

	void Desk::auditionStop(const Value& _message)
	{
		machine().audition({});
		if(m_audition)
			publishAudition(false);
		m_audition.reset();
		result(_message, {}, {});
	}

	// Event-driven: a message when it starts and one when it stops, never per frame (the page moves
	// its playhead from the rate itself).
	void Desk::pollAudition()
	{
		if(!m_audition)
			return;
		const auto st = machine().auditionStatus();
		if(st.id == m_audition->id && st.playing)
			return;
		publishAudition(false);
		m_audition.reset();
	}

	void Desk::publishAudition(const bool _playing)
	{
		const auto& a = *m_audition;
		Value m = Value::object();
		m.set("type", "audition");
		m.set("state", _playing ? "playing" : "stopped");
		m.set("bank", a.ram ? "ram" : "rom");
		m.set("slot", static_cast<int>(a.slot));
		m.set("length", a.length);
		m.set("rate", a.rate);
		publish(m);
	}

	namespace
	{
		std::string romLabel(const uint8_t _slot)
		{
			char t[16];
			std::snprintf(t, sizeof(t), "ROM-%02d", _slot + 1);
			return t;
		}
	}

	// B-128: the firmware takes 0x73 only as the name of the NEXT sample received and renames no slot. So Rename sends the
	// name, then the slot's own sample again by SDS into the same slot (the samples as the bank read them from memory, so
	// the audio stays as it was; only the name changes). A machine whose audio cannot be read back (a real one ignores SDS
	// dump requests) is refused with that reason: the name alone would change nothing.
	void Desk::renameSample(const Value& _message)
	{
		namespace ed = elektronData;
		const auto refuse = [&](const std::string& _why) { result(_message, {_why}, {}); };
		const auto slot = static_cast<uint8_t>(_message.find("slot")->asNumber());
		const auto* name = _message.find("name");
		if(!name || !name->isString() || ed::mdSetSampleName(slot, name->asString()).empty())
			return refuse("A sample name is 1-4 letters (A-Z, 0-9, space, punctuation) for ROM slot 1-48");
		if(!isInputReady())
			return refuse(MdModel::lifecycleText(lifecycle()));
		if(const auto busy = eraseBusy(); !busy.empty())
			return refuse(busy);
		if(!m_samples)
			return refuse("Rename needs the slot's audio, and this machine cannot send it back over MIDI (it ignores SDS dump requests): "
				"the Machinedrum renames a sample only when it receives the sample again. Rename it in SAMPLE MGR on the machine, "
				"or load the file again with Load sample.");
		const auto& s = m_samples->rom[slot];
		if(s.empty || !s.pcm || s.pcm->empty() || !s.rate)
			return refuse("ROM-" + std::to_string(slot + 1) + " holds no sample: there is nothing to name.");
		ed::MdSampleUpload upload;
		upload.samples = *s.pcm;
		upload.rate = s.rate;
		upload.name = name->asString();
		if(s.loop && machine().sampleLoops())
			upload.loop = s.loop;
		else if(s.loop)
			upload.notes.push_back("The slot's loop points are not sent again.");
		if(const auto why = machine().sendSample(slot, upload); !why.empty())
			return refuse(why);
		SampleLoad l;
		l.slot = slot;
		l.file = "Rename";
		l.name = upload.name;
		l.rate = upload.rate;
		l.length = static_cast<uint32_t>(upload.samples.size());
		l.notes = upload.notes;
		l.notes.insert(l.notes.begin(), "Rename sends the name, then the slot's own sample again: the machine renames a sample only when it receives it.");
		l.step = sampleStepOf(slot, "Rename " + romLabel(slot));
		m_sampleLoad = std::move(l);
		publishSampleLoad(true);
		result(_message, {}, {});
	}

	// ---- 0.9: the sample manager (doc/release/0.9/md-sample-manager.md) ----

	uint32_t Desk::sampleRoom(const uint8_t _slot) const
	{
		namespace ed = elektronData;
		constexpr uint32_t reserve = 4 * 44100;
		uint32_t others = 0;
		if(m_samples)
			for(const auto& s : m_samples->rom)
				if(s.slot != _slot)
					others += s.length;
		return ed::g_mdSampleCapacity > others + reserve ? ed::g_mdSampleCapacity - others - reserve : 0;
	}

	std::optional<Desk::SampleStep> Desk::sampleStepOf(const uint8_t _slot, const std::string& _what) const
	{
		if(!m_samples || _slot >= m_samples->rom.size())
			return std::nullopt;
		return sampleStepFrom(m_samples->rom[_slot], _slot, _what);
	}

	std::optional<Desk::SampleStep> Desk::sampleStepFrom(const elektronData::MdSampleSlot& _s, const uint8_t _slot, const std::string& _what)
	{
		if(_s.empty || !_s.pcm || _s.pcm->empty() || !_s.rate)
			return std::nullopt;
		SampleStep step;
		step.slot = _slot;
		step.what = _what;
		step.before.slot = _slot;
		step.before.name = _s.name;
		step.before.rate = _s.rate;
		step.before.loop = _s.loop;
		step.before.pcm = _s.pcm;
		return step;
	}

	void Desk::recordStep(SampleStep _step)
	{
		m_sampleSteps.push_back(std::move(_step));
		if(m_sampleSteps.size() > g_sampleUndoSteps)
			m_sampleSteps.erase(m_sampleSteps.begin());
	}

	std::string Desk::sendClip(const uint8_t _slot, const SampleClip& _clip, const std::string& _file, const std::string& _what, const bool _record)
	{
		namespace ed = elektronData;
		if(_slot >= ed::g_mdRomSlots)
			return "A sample goes into a ROM slot (1-48).";
		if(!isInputReady())
			return MdModel::lifecycleText(lifecycle());
		if(const auto busy = eraseBusy(); !busy.empty())
			return busy;
		if(!_clip.pcm || _clip.pcm->empty() || !_clip.rate)
			return "There is nothing to send.";
		if(const auto room = sampleRoom(_slot); _clip.length() > room)
		{
			char t[200];
			std::snprintf(t, sizeof(t), "It does not fit: it is %u samples and %s has room for %u with the other slots as they are.",
				static_cast<unsigned>(_clip.length()), romLabel(_slot).c_str(), static_cast<unsigned>(room));
			return t;
		}
		std::string name = _clip.name;
		while(!name.empty() && name.back() == ' ')
			name.pop_back();
		if(name.size() > 4)
			name.resize(4);
		if(ed::mdSetSampleName(_slot, name).empty())
			name = "SMPL";
		ed::MdSampleUpload upload;
		upload.samples = *_clip.pcm;
		upload.rate = _clip.rate;
		upload.name = name;
		if(_clip.loop && machine().sampleLoops())
			upload.loop = _clip.loop;
		else if(_clip.loop)
			upload.notes.push_back("The loop points are not sent.");
		if(const auto why = machine().sendSample(_slot, upload); !why.empty())
			return why;
		SampleLoad l;
		l.slot = _slot;
		l.file = _file;
		l.name = upload.name;
		l.rate = upload.rate;
		l.length = static_cast<uint32_t>(upload.samples.size());
		l.notes = upload.notes;
		if(_record)
			l.step = sampleStepOf(_slot, _what);
		m_sampleLoad = std::move(l);
		publishSampleLoad(true);
		return {};
	}

	// A slot's samples into the clipboard, or why not. A RAM take is copied as it is now.
	std::string Desk::copyFrom(const std::string& _bank, const size_t _slot)
	{
		const auto caps = machine().capabilities();
		if(!caps.has("sampleAudio"))
			return caps.reason("sampleAudio");
		if(!m_samples)
			return "The samples are not read yet.";
		const bool ram = _bank == "ram";
		const auto& list = ram ? m_samples->ram : m_samples->rom;
		if(_slot >= list.size())
			return ram ? "There are four RAM slots (1-4)." : "There are 48 ROM slots (1-48).";
		if(ram && !m_samples->ramReadable)
			return m_samples->ramReason;
		const auto& s = list[_slot];
		if(s.empty || !s.pcm || s.pcm->empty() || !s.rate)
			return (ram ? "RAM " + std::to_string(_slot + 1) : romLabel(static_cast<uint8_t>(_slot))) + " holds no sample: there is nothing to copy.";
		SampleClip c;
		c.ram = ram;
		c.slot = static_cast<uint8_t>(_slot);
		c.name = ram ? "RAM" + std::to_string(_slot + 1) : s.name;
		c.rate = s.rate;
		c.loop = s.loop;
		c.pcm = s.pcm;
		m_clip = std::move(c);
		return {};
	}

	void Desk::copySample(const Value& _message)
	{
		const auto why = copyFrom(_message.find("bank")->asString(), static_cast<size_t>(_message.find("slot")->asNumber()));
		result(_message, why.empty() ? std::vector<std::string>{} : std::vector<std::string>{why}, {});
	}

	void Desk::pasteSample(const Value& _message)
	{
		const auto slot = static_cast<uint8_t>(_message.find("slot")->asNumber());
		const auto why = !m_clip ? std::string("Nothing is copied. Copy a slot first.")
			: sendClip(slot, *m_clip, "Paste", "Paste into " + romLabel(slot), true);
		result(_message, why.empty() ? std::vector<std::string>{} : std::vector<std::string>{why}, {});
	}

	// RAM to ROM (the manual: copy the RAM machine, paste it into a ROM slot): the take as it is now, sent to the ROM slot.
	void Desk::ramToRom(const Value& _message)
	{
		const auto ram = static_cast<size_t>(_message.find("ram")->asNumber());
		const auto slot = static_cast<uint8_t>(_message.find("slot")->asNumber());
		auto why = copyFrom("ram", ram);
		if(why.empty())
			why = sendClip(slot, *m_clip, "RAM " + std::to_string(ram + 1), "Copy of RAM " + std::to_string(ram + 1) + " into " + romLabel(slot), true);
		result(_message, why.empty() ? std::vector<std::string>{} : std::vector<std::string>{why}, {});
	}

	// Puts back what the last step replaced (no redo). The step goes when the machine has taken the sample.
	void Desk::undoSample(const Value& _message)
	{
		std::string why;
		if(m_sampleSteps.empty())
			why = "Nothing to undo.";
		else
		{
			const auto step = m_sampleSteps.back();
			why = sendClip(step.slot, step.before, "Undo", "", false);
			if(why.empty() && m_sampleLoad)
				m_sampleLoad->undoing = true;
		}
		result(_message, why.empty() ? std::vector<std::string>{} : std::vector<std::string>{why}, {});
	}

	// ---- 0.9: Erase (mdDeskErase.h; doc/release/0.9/md-sample-manager.md, "Erase") ----
	// The machine frees a slot only from its panel. The desk presses the keys of SAMPLE MGR > ERASE one at a time, looks at the
	// screen after each, and stops with EXIT when it is not the one measured on the firmware. When the last ENTER is through, the
	// bank the machine's memory gives is read until the slot is empty (the proof; the step to undo it is kept then).

	std::string Desk::eraseBusy() const
	{
		return m_erase ? "The machine is erasing a sample from its panel: wait until it is done." : std::string();
	}

	std::string Desk::startErase(std::vector<erase::Step> _script, const int _slot)
	{
		const auto caps = machine().capabilities();
		Bytes probe;
		const bool own = machine().canEmptySlots();	// our own engine: no menus to go through
		if(!own && (!caps.has("panelKeys") || !machine().readScreen(probe)))
			return "The editor erases a sample by pressing the machine's keys and watching its screen, and this engine has neither (a real "
				"Machinedrum). Erase it in SAMPLE MGR on the machine: FUNCTION + PATTERN/SONG, FILE, SAMPLE MGR, ERASE.";
		if(!caps.has("sampleAudio"))
			return caps.reason("sampleAudio");
		if(!isInputReady())
			return MdModel::lifecycleText(lifecycle());
		if(m_erase)
			return eraseBusy();
		if(m_sampleLoad)
			return "A sample is on its way to the machine: wait until it is in.";
		if(!m_samples)
			return "The samples are not read yet.";
		EraseRun run(std::move(_script));
		run.slot = _slot;
		run.before = *m_samples;
		if(_slot >= 0)
		{
			if(static_cast<size_t>(_slot) >= m_samples->rom.size())
				return "There are 48 ROM slots (1-48).";
			const auto slot = static_cast<uint8_t>(_slot);
			run.step = sampleStepOf(slot, "Erase " + romLabel(slot));
			if(!run.step)
				return romLabel(slot) + " holds no sample: there is nothing to erase.";
		}
		m_erase.emplace(std::move(run));
		if(own)
		{
			for(size_t i = 0; i < m_samples->rom.size(); ++i)
				if(!m_samples->rom[i].empty && (_slot < 0 || i == static_cast<size_t>(_slot)))
					machine().emptySlot(static_cast<uint8_t>(i));
			m_erase->verifying = true;
			m_erase->verifyUntil = (m_device.nowMs ? m_device.nowMs() : 0) + g_eraseVerifyMs;
			publishErase("running", "Erasing.");
			flush();
			return {};
		}
		publishErase("running", _slot >= 0 ? "Erasing " + romLabel(static_cast<uint8_t>(_slot)) + " with the machine's own keys. Leave the machine alone until it is done."
			: "Erasing every ROM slot with the machine's own keys. Leave the machine alone until it is done.");
		return {};
	}

	void Desk::eraseSample(const Value& _message)
	{
		const auto why = startErase(erase::scriptOne(static_cast<uint8_t>(_message.find("slot")->asNumber())), static_cast<int>(_message.find("slot")->asNumber()));
		result(_message, why.empty() ? std::vector<std::string>{} : std::vector<std::string>{why}, {});
	}

	void Desk::eraseAllSamples(const Value& _message)
	{
		// scriptAll is UP once from ROM-01 to the ALL line, ENTER, ENTER (proven, run 41321610226). It has no undo step.
		const auto why = !erase::g_eraseAllProven
			? std::string("Erase all is not ready: its keys are not yet proven on the firmware. Erase the slots one at a time.")
			: startErase(erase::scriptAll(), -1);
		result(_message, why.empty() ? std::vector<std::string>{} : std::vector<std::string>{why}, {});
	}

	void Desk::publishErase(const std::string& _state, const std::string& _text)
	{
		Value m = Value::object();
		m.set("type", "sampleErase");
		m.set("state", _state);
		m.set("slot", m_erase ? m_erase->slot : -1);
		m.set("step", m_erase ? static_cast<int>(m_erase->job.position()) : 0);
		m.set("steps", m_erase ? static_cast<int>(m_erase->job.size()) : 0);
		m.set("text", _text);
		// a step that did not find its screen: what it saw, hashes and picture (the page logs them; the next run shows the screen)
		if(m_erase && !m_erase->job.seen().empty())
		{
			m.set("seen", m_erase->job.seen());
			Value rows = Value::array();
			for(const auto& row : m_erase->lcd)
				rows.push(row);
			m.set("lcd", rows);
		}
		publish(m);
	}

	void Desk::finishErase(const std::string& _state, const std::string& _text)
	{
		publishErase(_state, _text);
		m_erase.reset();
		publishSampleHistory(false);
	}

	void Desk::stepErase()
	{
		if(!m_erase)
			return;
		auto& r = *m_erase;
		const double now = m_device.nowMs ? m_device.nowMs() : 0;
		const std::string label = r.slot >= 0 ? romLabel(static_cast<uint8_t>(r.slot)) : "every ROM slot";
		if(!r.verifying)
		{
			erase::Screen screen;
			Bytes lcd;
			if(machine().readScreen(lcd))
				screen = erase::screenOf(lcd);
			const auto state = r.job.step(now, screen, [this](const std::string& _key) { return machine().pressPanel(_key); });
			if(!r.job.seen().empty() && r.lcd.empty())
				r.lcd = erase::textOf(lcd);	// the screen the step did not expect, read this tick
			if(state == erase::Job::State::Running)
				return;
			if(state == erase::Job::State::Stopped && !r.job.erasing())
			{
				finishErase("stopped", "Nothing was erased: " + r.job.why() + " The machine's menu was left with EXIT.");
				return;
			}
			// the keys are through (or the last one was pressed and the screen did not follow): the bank has the last word
			r.verifying = true;
			r.verifyUntil = now + g_eraseVerifyMs;
			r.stopped = r.job.why();
			return;
		}
		bool gone = m_samples.has_value();
		if(gone)
		{
			if(r.slot >= 0)
				gone = r.slot < static_cast<int>(m_samples->rom.size()) && m_samples->rom[static_cast<size_t>(r.slot)].empty;
			else
				for(const auto& s : m_samples->rom)
					gone = gone && s.empty;
		}
		if(!gone)
		{
			if(now >= r.verifyUntil)
				finishErase("failed", "The keys ran, but " + label + " still holds a sample. " + (r.stopped.empty() ? std::string() : r.stopped + " ")
					+ "Look at the machine's screen: it may still be in SAMPLE MGR.");
			return;
		}
		// Erased. Any other slot that changed (the keys are proven, but the bank is the proof) is recorded as a step too, before this one.
		std::string also;
		if(r.slot >= 0)
		{
			for(size_t i = 0; i < r.before.rom.size() && i < m_samples->rom.size(); ++i)
			{
				const auto& was = r.before.rom[i];
				const auto& now2 = m_samples->rom[i];
				if(static_cast<int>(i) == r.slot || was.empty || (!now2.empty && now2.length == was.length))
					continue;
				if(auto step = sampleStepFrom(was, static_cast<uint8_t>(i), "Erase " + romLabel(static_cast<uint8_t>(i)) + " (by mistake)"))
					recordStep(std::move(*step));
				also += " " + romLabel(static_cast<uint8_t>(i)) + " changed too.";
			}
			if(r.step)
				recordStep(std::move(*r.step));
		}
		char t[200];
		if(r.slot >= 0)
		{
			const auto& was = r.before.rom[static_cast<size_t>(r.slot)];
			std::string name = was.name;
			while(!name.empty() && name.back() == ' ')
				name.pop_back();
			std::snprintf(t, sizeof(t), "Erased %s%s%s, %.2f s freed. Undo sample brings it back.", label.c_str(), name.empty() ? "" : " ",
				name.c_str(), was.length / double(was.rate ? was.rate : 1));
		}
		else
			std::snprintf(t, sizeof(t), "Erased %s. This cannot be undone with Undo sample.", label.c_str());
		finishErase("done", std::string(t) + also);
	}

	// The clipboard and the last step, for the page's keys; when it changed (or _force: after a ready).
	void Desk::publishSampleHistory(const bool _force)
	{
		Value m = Value::object();
		m.set("type", "sampleHistory");
		if(m_clip)
		{
			Value c = Value::object();
			c.set("bank", m_clip->ram ? "ram" : "rom");
			c.set("slot", static_cast<int>(m_clip->slot));
			c.set("name", m_clip->name);
			c.set("length", m_clip->length());
			c.set("rate", m_clip->rate);
			m.set("clip", c);
		}
		else
			m.set("clip", nullptr);
		if(!m_sampleSteps.empty())
		{
			Value u = Value::object();
			u.set("slot", static_cast<int>(m_sampleSteps.back().slot));
			u.set("what", m_sampleSteps.back().what);
			u.set("depth", static_cast<int>(m_sampleSteps.size()));
			m.set("undo", u);
		}
		else
			m.set("undo", nullptr);
		const auto key = elektronData::json::write(m, 0);
		if(!_force && key == m_historyKey)
			return;
		m_historyKey = key;
		publish(m);
	}

	std::vector<Desk::ExportFile> Desk::exportSamples(const std::string& _bank, const int _slot, const bool _all, const std::string& _format, std::string& _why) const
	{
		namespace ed = elektronData;
		const auto caps = machine().capabilities();
		if(!caps.has("sampleAudio"))
		{
			_why = caps.reason("sampleAudio");
			return {};
		}
		if(!m_samples)
		{
			_why = "The samples are not read yet.";
			return {};
		}
		const bool ram = _bank == "ram";
		const bool syx = _format == "syx";
		if(syx && ram)
		{
			_why = "A RAM take has no place in a SysEx sample file: keep it as a ROM slot first, or export it as WAV.";
			return {};
		}
		if(ram && !m_samples->ramReadable)
		{
			_why = m_samples->ramReason;
			return {};
		}
		const auto& list = ram ? m_samples->ram : m_samples->rom;
		static const std::string notInFileNames = "/\\:*?\"<>|";
		std::vector<ExportFile> files;
		for(const auto& s : list)
		{
			if((!_all && s.slot != _slot) || s.empty || !s.pcm || s.pcm->empty() || !s.rate)
				continue;
			char number[16];
			if(ram)
				std::snprintf(number, sizeof(number), "RAM-%d", s.slot + 1);
			else
				std::snprintf(number, sizeof(number), "ROM-%02d", s.slot + 1);
			std::string name = number;
			std::string label;
			for(const char c : s.name)
				label.push_back(c < 0x20 || c > 0x7e || notInFileNames.find(c) != std::string::npos ? '_' : c);
			while(!label.empty() && label.back() == ' ')
				label.pop_back();
			if(!label.empty())
				name += " " + label;
			if(syx)
			{
				std::string sdsName = s.name;
				while(!sdsName.empty() && sdsName.back() == ' ')
					sdsName.pop_back();
				if(sdsName.size() > 4)
					sdsName.resize(4);
				if(ed::mdSetSampleName(s.slot, sdsName).empty())
					sdsName = "SMPL";
				const auto dump = ed::mdSdsDump(s.slot, *s.pcm, s.rate, sdsName);
				if(dump)
					files.push_back({name + ".syx", dump->bytes()});
				continue;
			}
			files.push_back({name + ".wav", ed::encodeWavMono16(*s.pcm, s.rate)});
		}
		if(files.empty())
			_why = _all ? "No slot of this bank holds a sample." : "The slot holds no sample.";
		return files;
	}

	std::string Desk::loadSample(const uint8_t _slot, const std::string& _fileName, const Bytes& _file)
	{
		namespace ed = elektronData;
		const auto refuse = [&](const std::string& _why)
		{
			Value m = Value::object();
			m.set("type", "sampleLoad");
			m.set("slot", static_cast<int>(_slot));
			m.set("state", "failed");
			m.set("file", _fileName);
			m.set("text", _why);
			publish(m);
			flush();
			return _why;
		};
		if(_slot >= ed::g_mdRomSlots)
			return refuse("A sample goes into a ROM slot (1-48). The RAM slots take only what RAM-R records: "
				"the machine does not answer an SDS sample for them (measured on OS 1.63).");
		if(!isInputReady())
			return refuse(MdModel::lifecycleText(lifecycle()));
		if(const auto busy = eraseBusy(); !busy.empty())
			return refuse(busy);
		std::string error;
		const auto clip = ed::decodeAudioFile(_file, error);
		if(!clip)
			return refuse(error);
		// The memory left: the emulated machine's bank says what the other slots hold; a real one does not
		// say. One second is kept for each RAM buffer (they share the same memory).
		const uint32_t left = sampleRoom(_slot);
		auto upload = ed::prepareMdSample(*clip, _fileName, left, error);
		if(!upload)
			return refuse(error);
		if(const auto why = machine().sendSample(_slot, *upload); !why.empty())
			return refuse(why);
		SampleLoad l;
		l.slot = _slot;
		l.file = _fileName;
		l.name = upload->name;
		l.rate = upload->rate;
		l.length = static_cast<uint32_t>(upload->samples.size());
		l.notes = upload->notes;
		l.step = sampleStepOf(_slot, "Load into " + romLabel(_slot));
		if(!m_samples)
			l.notes.push_back("A real Machinedrum does not say how much sample memory is free; if it is full, it keeps the slot as it was.");
		m_sampleLoad = std::move(l);
		publishSampleLoad(true);
		flush();
		return {};
	}

	// The transfer's progress, when it changed (or _force: after a ready).
	void Desk::publishSampleLoad(const bool _force)
	{
		if(!m_sampleLoad)
			return;
		using S = SdsSender::State;
		const auto& p = machine().sampleProgress();
		auto& l = *m_sampleLoad;
		Value m = Value::object();
		m.set("type", "sampleLoad");
		m.set("slot", static_cast<int>(l.slot));
		m.set("state", p.state == S::Sending ? "sending" : p.state == S::Done ? "done" : p.state == S::Cancelled ? "cancelled" : "failed");
		m.set("file", l.file);
		m.set("name", l.name);
		m.set("rate", l.rate);
		m.set("length", l.length);
		m.set("sent", static_cast<int>(p.sent));
		m.set("total", static_cast<int>(p.total));
		m.set("handshake", p.handshake);
		m.set("retries", static_cast<int>(p.retries));
		Value notes = Value::array();
		for(const auto& n : l.notes)
			notes.push(n);
		m.set("notes", notes);
		std::string text = p.text;
		if(p.state == S::Done)
		{
			char t[160];
			std::snprintf(t, sizeof(t), "Sent to ROM-%02d: %s, %.2f s at %u Hz. The machine stores it now.", l.slot + 1, l.name.c_str(),
				l.length / double(l.rate ? l.rate : 1), l.rate);
			text = t;
		}
		m.set("text", text);
		// At most a message a per cent.
		const int key = static_cast<int>(p.state) * 1000 + static_cast<int>(p.total ? p.sent * 100 / p.total : 0);
		if(!_force && key == l.last)
			return;
		l.last = key;
		publish(m);
		if(p.state != S::Sending)
		{
			// the step to undo it is kept only when the machine took the sample; an undo takes its step off
			if(p.state == S::Done)
			{
				if(l.undoing)
				{
					if(!m_sampleSteps.empty())
						m_sampleSteps.pop_back();
				}
				else if(l.step)
					recordStep(std::move(*l.step));
			}
			m_sampleLoad.reset();
			publishSampleHistory(false);
		}
	}

	std::vector<std::string> Desk::loadSetup(const Value& _setup)
	{
		// never the previous project's setup: what this one holds that can be used, else the default (errors say what not)
		std::vector<std::string> errors;
		m_setup = deskSetupFromJson(_setup, errors);
		m_mods.setSetup(m_setup.modulators);
		publishSetup();
		publishSolo();
		publishModulators();
		return errors;
	}

	void Desk::setMappings(std::vector<deskCore::LearnMapping> _mappings)
	{
		if(_mappings == m_setup.mappings)
			return;
		const bool had = !m_setup.mappings.empty();
		m_setup.mappings = std::move(_mappings);
		m_setup.mappingsKept = m_setup.mappings.empty() && (m_setup.mappingsKept || had);
		saveSetup();
		publishSetup();
	}

	void Desk::publishSetup()
	{
		Value m = Value::object();
		m.set("type", "setup");
		m.set("doc", deskSetupToJson(m_setup));
		publish(m);
	}

	void Desk::saveSetup() const
	{
		if(m_saveSetup)
			m_saveSetup(deskSetupToJson(m_setup));
	}

	void Desk::publishModulators()
	{
		publish(m_mods.message(g_mdModLimits, now()));
	}


	// App modulators move on the machine's own steps.
	void Desk::runModulators()
	{
		if(!machine().extras())
			return;
		const auto& t = machine().telemetry();
		if(auto m = m_mods.step(machine(), documents(), g_mdModLimits, t.step, t.playing, now()))
			publish(*m);
	}

	// ---- device facts -> the adapter ----

	void Desk::onHostKitParam(const uint8_t _track, const uint8_t _index, const uint8_t _value)
	{
		machine().onHostKitParam(_track, _index, _value, documents());
		flush();
	}

	void Desk::onHostMute(const uint8_t _track, const bool _muted)
	{
		machine().onHostMute(_track, _muted);
	}

	void Desk::onWire(const uint8_t _baseChannel, const Bytes& _message)
	{
		if(!_message.empty() && _message[0] == 0xf0)
			onDeviceSysex(_message);
		else if(const auto h = deskWire::md::heard(_baseChannel, _message))
		{
			if(h->index == deskWire::md::g_muteIndex)
				onHostMute(h->track, h->value != 0);
			else
				onHostKitParam(h->track, h->index, h->value);
		}
	}

	void Desk::onTelemetry(const Telemetry& _telemetry)
	{
		const auto e = machine().onTelemetry(_telemetry);
		if(e.stepped)
			runModulators();
		publishSampleLoad();
		pollAudition();
		// Every 8 ms while a page is up, mostly with nothing new: the sends still go on, but the machine document is made
		// and compared only when there is something to say. What time alone changes in it goes with the desk's tick (32 ms).
		core().pump();
		if(e.any || core().waiting())
			core().flush();
	}

	void Desk::onWorkingKitMemory(const Bytes& _region)
	{
		machine().onWorkingKitMemory(_region, documents());
		flush();
	}

	void Desk::setProbe(const Probe _probe)
	{
		machine().setProbe(_probe);
		flush();
	}
}

namespace mdDesk
{
	// ---- MIDI Learn's global targets (B-169) ----

	namespace
	{
		namespace ed = elektronData;
		using Value = elektronData::json::Value;

		struct FxCard
		{
			const char* group;
			const char* fx;		// the kit's name for it (g_mdMasterFx)
			std::array<const char*, 8> knobs;	// the page's names, in the order of the stored values
		};
		constexpr std::array<FxCard, 4> g_fxCards{{
			{"RHYTHM ECHO", "rhythmEcho", {"TIME", "MOD", "MFRQ", "FB", "FILTF", "FILTW", "MONO", "LEV"}},
			{"GATE BOX", "gateBox", {"DVOL", "PRED", "DEC", "DAMP", "HP", "LP", "GATE", "LEV"}},
			{"MASTER EQ", "eq", {"LF", "LG", "HF", "HG", "PF", "PG", "PQ", "GAIN"}},
			{"DYNAMIX", "dynamix", {"ATCK", "REL", "TRHD", "RTIO", "KNEE", "HP", "OUTG", "MIX"}}}};
		constexpr int g_fxTargets = 32, g_tempoTarget = 32, g_swingTarget = 33, g_accentTarget = 34;
		// 35.. the LFO page of every track (B-169 part 2): track t's five settings (TRCK PARAM SHP1 SHP2 UPDTE, the lfo command's
		// fields in order) are 35 + 5 t + field; SPD, DEPTH and SHMIX are kit parameters of the routing page and were learnable
		// per track already. A choice (a shape, UPDTE, the target) is learned by spreading the CC over its entries.
		constexpr int g_lfoFirst = 35, g_lfoFields = 5;
		static_assert(g_lfoFirst + 16 * g_lfoFields + deskCore::learnActionCount(16) == g_mdLearnGlobals);
	}

	const std::vector<deskCore::LearnGlobalSpec>& Desk::learnGlobals()
	{
		static const std::vector<deskCore::LearnGlobalSpec> list = []
		{
			std::vector<deskCore::LearnGlobalSpec> v;
			for(const auto& card : g_fxCards)
				for(const auto* knob : card.knobs)
					v.push_back({std::string(card.group) + " " + knob, card.group, 0, 127});
			v.push_back({"TEMPO", "TEMPO", 30, 300});
			v.push_back({"SWING", "PATTERN", 50, 80});
			v.push_back({"ACCENT", "PATTERN", 0, 15});
			for(size_t t = 0; t < 16; ++t)
				for(size_t f = 0; f < g_lfoFields; ++f)
				{
					static constexpr std::array<const char*, g_lfoFields> label{"TRCK", "PARAM", "SHP1", "SHP2", "UPDTE"};
					v.push_back({"T" + std::to_string(t + 1) + " LFO " + label[f], "LFO T" + std::to_string(t + 1), 0, ed::g_mdLfoFieldMax[f]});
				}
			std::vector<std::string> tracks;
			for(int t = 0; t < 16; ++t)
				tracks.push_back("T" + std::to_string(t + 1));
			deskCore::addLearnActions(v, tracks);
			return v;
		}();
		return list;
	}

	std::optional<int> Desk::learnGlobalValue(const int _id, const Value& _state) const
	{
		const int kit = stateInt(_state, "kit", "current");
		if(_id >= 0 && _id < g_fxTargets)
		{
			if(kit < 0 || kit > 255)
				return std::nullopt;
			const auto* k = documents().workingKitOf(static_cast<uint8_t>(kit));
			if(!k)
			{
				const auto it = documents().kits.find(static_cast<uint8_t>(kit));
				if(it == documents().kits.end())
					return std::nullopt;
				k = &it->second;
			}
			const auto& name = g_fxCards[static_cast<size_t>(_id / 8)].fx;
			for(size_t f = 0; f < ed::g_mdMasterFx.size(); ++f)
				if(std::string(ed::g_mdMasterFx[f]) == name)
					return k->masterFx[f][static_cast<size_t>(_id % 8)];
			return std::nullopt;
		}
		if(_id >= g_lfoFirst && _id < g_lfoFirst + 16 * g_lfoFields)
		{
			if(kit < 0 || kit > 255)
				return std::nullopt;
			const auto* k = documents().workingKitOf(static_cast<uint8_t>(kit));
			if(!k)
			{
				const auto it = documents().kits.find(static_cast<uint8_t>(kit));
				if(it == documents().kits.end())
					return std::nullopt;
				k = &it->second;
			}
			const auto& l = k->lfos[static_cast<size_t>((_id - g_lfoFirst) / g_lfoFields)];
			const std::array<int, g_lfoFields> fields{l.track, l.param, l.shape1, l.shape2, l.update};
			return fields[static_cast<size_t>((_id - g_lfoFirst) % g_lfoFields)];
		}
		if(_id == g_tempoTarget)
		{
			if(!documents().global)
				return std::nullopt;
			return static_cast<int>(std::lround(documents().global->tempo / 24.0));
		}
		const int pattern = stateInt(_state, "pattern", "current");
		const auto it = pattern >= 0 && pattern <= 255 ? documents().patterns.find(static_cast<uint8_t>(pattern)) : documents().patterns.end();
		if(it == documents().patterns.end())
			return std::nullopt;
		if(_id == g_swingTarget)
			return ed::swingPercent(it->second.swingAmount);
		if(_id == g_accentTarget)
			return ed::accentDisplay(it->second.accentAmount);
		return std::nullopt;
	}

	Value Desk::learnGlobalMessage(const int _id, const int _value, const Value& _state) const
	{
		Value m = Value::object();
		if(_id >= 0 && _id < g_fxTargets)
		{
			m.set("op", "masterFx");
			m.set("k", stateInt(_state, "kit", "current"));
			m.set("fx", g_fxCards[static_cast<size_t>(_id / 8)].fx);
			m.set("i", _id % 8);
			m.set("v", _value);
		}
		else if(_id >= g_lfoFirst && _id < g_lfoFirst + 16 * g_lfoFields)
		{
			m.set("op", "lfo");
			m.set("k", stateInt(_state, "kit", "current"));
			m.set("t", (_id - g_lfoFirst) / g_lfoFields);
			m.set("field", ed::g_mdLfoFields[static_cast<size_t>((_id - g_lfoFirst) % g_lfoFields)]);
			m.set("v", _value);
		}
		else if(_id == g_tempoTarget)
		{
			m.set("op", "tempo");
			m.set("bpm", _value);
		}
		else if(_id == g_swingTarget || _id == g_accentTarget)
		{
			m.set("op", _id == g_swingTarget ? "swing" : "accentAmount");
			m.set("p", stateInt(_state, "pattern", "current"));
			m.set("v", _value);
		}
		else
			return Value();
		return m;
	}

	bool Desk::learnPlaying() const { return machine().telemetry().valid && machine().telemetry().playing; }

	Value Desk::learnRecordMessage() const
	{
		Value m = Value::object();
		m.set("op", "record");
		return m;
	}

	Value Desk::learnMuteMessage(const int _track, const Value& _state) const
	{
		const auto* desk = _state.find("desk");
		const auto* mutes = desk && desk->isObject() ? desk->find("mutes") : nullptr;
		if(!mutes || !mutes->isArray())
			return Value();
		const auto& list = mutes->asArray();
		const bool muted = std::any_of(list.begin(), list.end(), [&](const Value& _v) { return _v.isNumber() && static_cast<int>(_v.asNumber()) == _track; });
		Value m = Value::object();
		m.set("op", "mute");
		m.set("t", _track);
		m.set("on", !muted);
		return m;
	}
}
