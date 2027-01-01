#include "mddeskdevice.h"
#include "mdmemorymap.h"

#include <algorithm>
#include <array>
#include <cstdlib>

namespace md
{
	bool DeskDevice::beginPanelSequence(const size_t _count)
	{
		// Drop what was sent, then see whether the new packets fit.
		std::copy(m_panelSequence.begin() + static_cast<std::ptrdiff_t>(m_panelSequenceNext),
			m_panelSequence.begin() + static_cast<std::ptrdiff_t>(m_panelSequenceSize), m_panelSequence.begin());
		std::copy(m_panelSequenceHolds.begin() + static_cast<std::ptrdiff_t>(m_panelSequenceNext),
			m_panelSequenceHolds.begin() + static_cast<std::ptrdiff_t>(m_panelSequenceSize), m_panelSequenceHolds.begin());
		m_panelSequenceSize -= m_panelSequenceNext;
		m_panelSequenceNext = 0;
		return _count && m_panelSequenceSize + _count <= m_panelSequence.size();
	}

	void DeskDevice::appendPanelSequence(const PanelPacket* const _states, const size_t _count, const uint32_t _holdFrames)
	{
		const auto count = std::min(_count, m_panelSequence.size() - m_panelSequenceSize);
		std::copy(_states, _states + count, m_panelSequence.begin() + static_cast<std::ptrdiff_t>(m_panelSequenceSize));
		// Each packet keeps its own hold (a knob turn queued after a key does not shorten the key's).
		std::fill(m_panelSequenceHolds.begin() + static_cast<std::ptrdiff_t>(m_panelSequenceSize),
			m_panelSequenceHolds.begin() + static_cast<std::ptrdiff_t>(m_panelSequenceSize + count), _holdFrames);
		m_panelSequenceSize += count;
	}

	bool DeskDevice::sendPanelSequence(const std::vector<PanelPacket>& _states, const uint32_t _holdFrames)
	{
		if(!beginPanelSequence(_states.size()))
			return false;
		appendPanelSequence(_states.data(), _states.size(), _holdFrames);
		return true;
	}

	synthLib::DeviceCommand DeskDevice::panelEventCommand(const uint8_t _row, const uint8_t _mask)
	{
		synthLib::DeviceCommand c;
		c.kind = static_cast<uint32_t>(CommandKind::PanelEvent);
		c.a = _row;
		c.b = _mask;
		return c;
	}

	std::vector<synthLib::DeviceCommand> DeskDevice::panelSequenceCommands(const std::vector<PanelPacket>& _states, const uint32_t _holdFrames)
	{
		std::vector<synthLib::DeviceCommand> commands;
		for(size_t at = 0; at < _states.size(); at += PacketsPerCommand)
		{
			synthLib::DeviceCommand c;
			c.kind = static_cast<uint32_t>(at ? CommandKind::PanelSequenceMore : CommandKind::PanelSequenceBegin);
			c.a = _holdFrames;
			c.b = static_cast<uint32_t>(_states.size());
			const auto count = std::min(PacketsPerCommand, _states.size() - at);
			for(size_t i = 0; i < count; ++i)
			{
				c.data[i * 2] = _states[at + i].row;
				c.data[i * 2 + 1] = _states[at + i].mask;
			}
			c.size = static_cast<uint32_t>(count * 2);
			commands.push_back(c);
		}
		return commands;
	}

	namespace
	{
		// The firmware's memory, counting what is written.
		class CountingMemory final : public RamBridgeMemory
		{
		public:
			explicit CountingMemory(Microcontroller& _uc) : m_uc(_uc) {}
			uint8_t read8(const uint32_t _addr) override { return m_uc.read8(_addr); }
			void write8(const uint32_t _addr, const uint8_t _value) override
			{
				++m_writes;
				m_uc.write8(_addr, _value);
			}
			size_t writes() const { return m_writes; }

		private:
			Microcontroller& m_uc;
			size_t m_writes = 0;
		};
	}

	std::vector<synthLib::DeviceCommand> DeskDevice::patternEditCommands(const uint8_t _pattern, const std::vector<elektronData::PatternEdit>& _edits)
	{
		std::vector<synthLib::DeviceCommand> commands;
		for(size_t at = 0; at < _edits.size(); at += PatternEditsPerCommand)
		{
			synthLib::DeviceCommand c;
			c.kind = static_cast<uint32_t>(CommandKind::PatternEdits);
			c.a = _pattern;
			const auto count = std::min(PatternEditsPerCommand, _edits.size() - at);
			auto* out = c.data.data();
			for(size_t i = 0; i < count; ++i)
			{
				const auto& e = _edits[at + i];
				for(const uint8_t b : {static_cast<uint8_t>(e.kind), e.track, e.step, e.param, e.value, static_cast<uint8_t>(e.on)})
					*out++ = b;
			}
			c.size = static_cast<uint32_t>(count * PatternEditBytes);
			commands.push_back(c);
		}
		return commands;
	}

	std::optional<RamEdit> DeskDevice::ramEdit(const uint8_t _pattern, const elektronData::PatternEdit& _edit)
	{
		using From = elektronData::PatternEdit::Kind;
		using To = RamEdit::Kind;
		RamEdit e;
		e.pattern = _pattern;
		e.track = _edit.track;
		e.step = _edit.step;
		e.param = _edit.param;
		e.value = _edit.value;
		e.on = _edit.on;
		const auto flag = [&](const To _kind, const RamFlag _flag)
		{
			e.kind = _kind;
			e.param = static_cast<uint8_t>(_flag);
			return e;
		};
		const auto of = [&](const To _kind)
		{
			e.kind = _kind;
			return e;
		};
		switch(_edit.kind)
		{
		case From::Trig:
			e.note = _edit.value;
			return of(To::Trig);
		case From::Lock:			return of(To::Lock);
		case From::Unlock:			return of(To::Unlock);
		case From::Accent:			return flag(To::Flag, RamFlag::Accent);
		case From::Slide:			return flag(To::Flag, RamFlag::Slide);
		case From::Swing:			return flag(To::Flag, RamFlag::Swing);
		case From::AccentAll:		return flag(To::FlagAll, RamFlag::Accent);
		case From::SlideAll:		return flag(To::FlagAll, RamFlag::Slide);
		case From::SwingAll:		return flag(To::FlagAll, RamFlag::Swing);
		case From::AccentAmount:	return of(To::AccentAmount);
		case From::SwingAmount:		return of(To::Swing);
		case From::MmTrig:			return of(To::MmTrig);
		case From::MmNote:			return of(To::Note);
		}
		return std::nullopt;
	}

	bool DeskDevice::queuePatternEdits(const synthLib::DeviceCommand& _command)
	{
		const auto count = std::min<size_t>(_command.size, _command.data.size()) / PatternEditBytes;
		if(_command.a > 127 || m_patternEditCount + count > m_patternEdits.size())
			return false;
		for(size_t i = 0; i < count; ++i)
		{
			const auto* b = _command.data.data() + i * PatternEditBytes;
			const auto edit = ramEdit(static_cast<uint8_t>(_command.a),
				{static_cast<elektronData::PatternEdit::Kind>(b[0]), b[1], b[2], b[3], b[4], b[5] != 0});
			if(edit)
				m_patternEdits[(m_patternEditFirst + m_patternEditCount++) % m_patternEdits.size()] = *edit;
		}
		return true;
	}

	// Between two runs of the machine, on the thread that owns it.
	void DeskDevice::applyPatternEdits()
	{
		if(!m_patternEditCount)
			return;
		auto& hardware = getHardware();
		auto& bridge = *getRamBridge();
		if(hardware.firmwareFingerprint() != bridge.layout().firmware || !hardware.isFirmwareMidiReady() || hardware.isProjectStateRestorePending())
		{
			m_patternEditCount = 0;
			return;
		}
		CountingMemory memory(hardware.getUC());
		for(size_t n = 0; m_patternEditCount && n < g_editsPerBlock && memory.writes() < g_editWritesPerBlock; ++n)
		{
			bridge.apply(memory, m_patternEdits[m_patternEditFirst]);
			m_patternEditFirst = (m_patternEditFirst + 1) % m_patternEdits.size();
			--m_patternEditCount;
		}
	}

	synthLib::DeviceCommand DeskDevice::clickCommand(const bool _on, const int _ticksPerStep)
	{
		synthLib::DeviceCommand c;
		c.kind = static_cast<uint32_t>(CommandKind::Click);
		c.a = _on ? 1 : 0;
		c.b = static_cast<uint32_t>(std::clamp(_ticksPerStep, 1, elektronData::Click::g_ticksPerBeat));
		return c;
	}

	synthLib::DeviceCommand DeskDevice::countInCommand(const int _beats, const double _bpm, const bool _heard)
	{
		synthLib::DeviceCommand c;
		c.kind = static_cast<uint32_t>(CommandKind::CountIn);
		c.a = static_cast<uint32_t>(std::clamp(_beats, 0, 16));
		c.b = static_cast<uint32_t>(std::clamp(_bpm, 30.0, 300.0) * 10.0 + 0.5);
		c.size = 1;
		c.data[0] = _heard ? 1 : 0;
		return c;
	}

	bool DeskDevice::applyClick(elektronData::Click& _click, const synthLib::DeviceCommand& _command, const double _rate)
	{
		if(_command.kind == static_cast<uint32_t>(CommandKind::Click))
			_click.set(_command.a != 0, static_cast<int>(_command.b));
		else if(_command.kind == static_cast<uint32_t>(CommandKind::CountIn))
			_click.countIn(static_cast<int>(_command.a), static_cast<uint32_t>(_rate * 600.0 / std::max<uint32_t>(1, _command.b) + 0.5), _command.size && _command.data[0]);
		else
			return false;
		return true;
	}

	bool DeskDevice::applyCommand(const synthLib::DeviceCommand& _command)
	{
		if(static_cast<CommandKind>(_command.kind) == CommandKind::PatternEdits)
			return queuePatternEdits(_command);
		const bool counted = m_click.counting();
		if(applyClick(m_click, _command, getSamplerate()))
		{
			// only a count-in's own keys: the page also sends this without one, and RECORD + PLAY of "First hit starts" went with it
			if(counted && static_cast<CommandKind>(_command.kind) == CommandKind::CountIn && !_command.a)
				m_panelSequenceNext = m_panelSequenceSize;
			return true;
		}
		std::array<PanelPacket, PacketsPerCommand> packets;
		const auto count = std::min<size_t>(_command.size / 2, packets.size());
		for(size_t i = 0; i < count; ++i)
			packets[i] = PanelPacket{_command.data[i * 2], _command.data[i * 2 + 1]};
		switch(static_cast<CommandKind>(_command.kind))
		{
		case CommandKind::PanelEvent:
			return sendPanelEvent(static_cast<uint8_t>(_command.a), static_cast<uint8_t>(_command.b));
		case CommandKind::PanelSequenceBegin:
			m_panelSequenceRefused = !beginPanelSequence(_command.b);
			if(m_panelSequenceRefused)
				return false;
			appendPanelSequence(packets.data(), count, _command.a);
			return true;
		case CommandKind::PanelSequenceMore:
			if(m_panelSequenceRefused)
				return false;
			appendPanelSequence(packets.data(), count, _command.a);
			return true;
		case CommandKind::PatternEdits:
		case CommandKind::Click:
		case CommandKind::CountIn:
			break;
		}
		return false;
	}

	void DeskDevice::processAudio(const synthLib::TAudioInputs& _inputs, const synthLib::TAudioOutputs& _outputs, const size_t _samples)
	{
		applyPatternEdits();
		Device::processAudio(_inputs, _outputs, _samples);
		// P9: the audition on the main output (Main A/B), from its rate to the machine's.
		m_audition.mix(_outputs[0], _outputs[1], _samples, getSamplerate());
		publishSequencerTelemetry(_samples);
		const bool mm = getModel() == MachineModel::Monomachine;
		const bool playing = (mm ? m_mmTelemetry->running : m_sequencerTelemetry->playing).load(std::memory_order_relaxed) == 1;
		m_click.mix(_outputs[0], _outputs[1], _samples,
			playing ? (mm ? m_mmTelemetry->step : m_sequencerTelemetry->step).load(std::memory_order_relaxed) : -1, getSamplerate());
		if(m_silentOutput)
		{
			// A background run plays nothing to the speakers. With GEARMULATOR_MDMM_BACKGROUND_METER=1 (scripts/mdmm-e2e.sh)
			// the output is not zero but 0.003 of itself (-50 dB: nothing a person hears), so the output meter still reads what
			// the machine plays and an end-to-end run can say that a song is not silent. Zero otherwise.
			static const float g_residue = std::getenv("GEARMULATOR_MDMM_BACKGROUND_METER") ? 0.003f : 0.0f;
			for(auto* out : _outputs)
			{
				if(!out)
					continue;
				if(g_residue == 0.0f)
					std::fill_n(out, _samples, 0.0f);
				else
					for(size_t i = 0; i < _samples; ++i)
						out[i] *= g_residue;
			}
		}
		scanSamples();
		m_frames += _samples;
		sendPanelPackets();
	}

	// P9: the UW sample memory as elektronData reads it, on the thread that owns the hardware.
	elektronData::MdSampleMemory sampleMemoryOf(Hardware& _hardware)
	{
		elektronData::MdSampleMemory m;
		auto& uc = _hardware.getUC();
		m.flash = [&uc](const uint32_t _offset, const size_t _size, uint8_t* _out) { return uc.copyFlashDataRangeRealtime(_out, _offset, _size); };
		m.patch = [&uc](const uint32_t _offset) { return uc.read8(0x700000 + _offset); };
		auto& memory = _hardware.getDspProducer().dsp().memory();
		m.dspX = [&memory](const uint32_t _address) { return static_cast<uint32_t>(memory.get(dsp56k::MemArea_X, _address)); };
		return m;
	}

	void DeskDevice::scanSamples()
	{
		auto& hardware = getHardware();
		auto& s = m_samples;
		if(s.of != &hardware)
		{
			s = SampleScan{&hardware};	// another machine (state restore): start over, keep the buffer
			m_sampleCopy.reset();
		}
		if(!m_sampleExchange->wanted() || !isLikeMdOs163(hardware.firmware())
			|| !hardware.isFirmwareMidiReady())
			return;
		if(m_sampleCopy.active())
		{
			// a few chunks a block, then hand the copy over (the reader builds the list from it)
			if(!m_sampleCopy.copyNext(hardware))
				return;
			// What was copied, not what the look before saw: the tables are read many blocks later, and a RAM-R that
			// loops has started the next take by then. Published as the take before, that short one stayed for good
			// (B-208). (0: the look could not read the flash, nothing to compare a copy of it with.)
			const auto copied = m_sampleBuffer->memory();
			const auto signature = s.copying ? elektronData::mdSampleSignature(copied) : 0;
			const auto flashSignature = s.copying ? elektronData::mdSampleFlashSignature(copied) : s.copyingFlash;
			if(!m_sampleExchange->tryPublish(m_sampleBuffer))
				return;
			m_sampleCopy.reset();
			s.published = true;
			s.publishedSignature = signature;
			s.publishedFlash = flashSignature;
			return;
		}
		// Look at the memory about 10 times a second (64-frame blocks); copy it once it is the same twice
		// and flash has been quiet for 0.3 s, or when asked. The quiet is for a flash being written (an SDS
		// import, an erase): a change of the RAM buffers alone (a RAM-R take), with the flash part as it was
		// copied last, is copied without it (B-204: on CI a take of 1.00 s stayed 0.07-0.21 s, the copy made in
		// the middle of the take, for seconds after the take ended, until a later copy).
		if(s.blocks++ % 64)
			return;
		const auto memory = sampleMemoryOf(hardware);
		const auto signature = elektronData::mdSampleSignature(memory);
		const auto flashSignature = elektronData::mdSampleFlashSignature(memory);
		s.stable = signature == s.seen ? s.stable + 1 : 0;
		s.seen = signature;
		const auto refresh = m_sampleRefresh.load(std::memory_order_relaxed);
		const bool asked = refresh != s.refresh;
		auto& uc = hardware.getUC();
		const bool flashSame = s.published && flashSignature == s.publishedFlash;
		const bool quiet = flashSame || !uc.flashDirty() || uc.flashIdleCycles() > 12'000'000;
		if(!asked && (s.stable < 1 || !quiet || (s.published && signature == s.publishedSignature)))
			return;
		if(!m_sampleBuffer)
			m_sampleBuffer = m_sampleExchange->tryTakeBuffer();
		if(!m_sampleBuffer)
			return;	// the reader still has it: next look
		s.refresh = refresh;
		s.copying = signature;
		s.copyingFlash = flashSignature;
		m_sampleCopy.begin(*m_sampleBuffer);
	}

	void DeskDevice::sendPanelPackets()
	{
		// After a count-in: RECORD goes down one hold early, so PLAY falls on the beat.
		const bool wait = m_click.counting() && m_panelSequenceNext < m_panelSequenceSize && m_click.left() > m_panelSequenceHolds[m_panelSequenceNext];
		if(m_panelSequenceNext < m_panelSequenceSize && m_frames >= m_panelSequenceAt && !wait)
		{
			const auto hold = m_panelSequenceHolds[m_panelSequenceNext];
			const auto& p = m_panelSequence[m_panelSequenceNext++];
			(void)getHardware().trySendPanelEvent(p.row, p.mask);
			m_panelSequenceAt = m_frames + hold;
		}
		// Pending until the last packet was sent and held.
		m_sequencerTelemetry->panelPending.store(m_panelSequenceNext < m_panelSequenceSize || m_frames < m_panelSequenceAt
			? static_cast<int>(m_panelSequenceSize - m_panelSequenceNext) + 1 : 0, std::memory_order_relaxed);
	}

	void DeskDevice::publishSequencerTelemetry(const size_t _frames)
	{
		// Plain RAM reads on the thread that owns the hardware, once per block.
		constexpr uint32_t patternAddress = 0x28d205;
		// Playing and recording: md::SequencerState (the stopped byte alone reads
		// "playing" after STOP pressed twice).
		auto& t = *m_sequencerTelemetry;
		auto& hardware = getHardware();
		if(getModel() == MachineModel::Monomachine)
		{
			if(isLikeMmOs132b(hardware.firmware()))
			{
				auto& uc = hardware.getUC();
				const bool copyKit = hardware.speedUpLeverOn(SpeedUpLever::KitCopy);
				const bool em = hardware.firmware() == Firmware::MmEm26910;
				m_mmTelemetry->songs.store(em ? static_cast<int>(g_mmEmSongs) : 24, std::memory_order_relaxed);
				m_mmTelemetry->ownTracks.store(em, std::memory_order_relaxed);
				m_mmTelemetry->publish([&uc](const uint32_t _a) { return uc.read8(_a); },
					[&uc, copyKit](uint8_t* _out, const size_t _size)
					{
						return copyKit && uc.copyPatchRamRange(_out,
							memorymap::g_patchOsAlias.offset(MmTelemetry::g_workingKitAddress), _size);
					});
			}
			else
				m_mmTelemetry->clear();
		}
		if(!isLikeMdOs163(hardware.firmware()))
		{
			t.step.store(-1, std::memory_order_relaxed);
			t.pattern.store(-1, std::memory_order_relaxed);
			t.playing.store(-1, std::memory_order_relaxed);
			t.recording.store(-1, std::memory_order_relaxed);
			t.gridEdit.store(-1, std::memory_order_relaxed);
			t.knobPage.store(-1, std::memory_order_relaxed);
			t.bootAnimation.store(-1, std::memory_order_relaxed);
			t.mutes.store(-1, std::memory_order_relaxed);
			t.chainActive.store(-1, std::memory_order_relaxed);
			t.songRow.store(-1, std::memory_order_relaxed);
			t.songRepeats.store(-1, std::memory_order_relaxed);
			return;
		}
		auto& uc = hardware.getUC();
		// A new machine (state restore, ROM change) boots again.
		if(m_bootAnimationOf != &hardware)
		{
			m_bootAnimationOf = &hardware;
			t.hasTonalMask.store(hardware.firmware() == Firmware::MdX14, std::memory_order_relaxed);
			m_bootAnimation.reset();
			if(hardware.startedAhead())
				m_bootAnimation.over();
			m_sequencer = {};
		}
		const bool ready = hardware.isFirmwareMidiReady();
		// B-087: a machine that starts again in place (not ready, then ready) reads its sequencer afresh
		if(ready && !m_sequencerReady)
			m_sequencer = {};
		m_sequencerReady = ready;
		if(ready)
			m_bootAnimation.update(uc.read8(BootAnimation::g_mainScreenAddress), _frames);
		t.bootAnimation.store(m_bootAnimation.state(), std::memory_order_relaxed);
		const auto step = uc.read8(SequencerState::g_stepAddress);
		t.step.store(step, std::memory_order_relaxed);
		t.pattern.store(uc.read8(patternAddress), std::memory_order_relaxed);
		t.songRow.store(uc.read8(SongPosition::g_rowAddress), std::memory_order_relaxed);
		t.songRepeats.store(uc.read8(SongPosition::g_repeatsAddress), std::memory_order_relaxed);
		// B-087: not before the firmware takes MIDI. While it starts, its RAM is being set up: the step byte changed with
		// the stopped byte still 0 read as "playing" for 0.7 s, so the page showed PLAY pressed under the start-up card
		// and the machine as playing (md-boot-card, about one start in five)
		if(ready)
			m_sequencer.update(step, uc.read8(SequencerState::g_stoppedAddress), uc.read8(SequencerState::g_recordLedAddress),
				_frames);
		t.playing.store(m_sequencer.playing() ? 1 : 0, std::memory_order_relaxed);
		t.recording.store(m_sequencer.recording() ? 1 : 0, std::memory_order_relaxed);
		t.gridEdit.store(m_sequencer.gridEdit() ? 1 : 0, std::memory_order_relaxed);
		const auto page = uc.read8(SequencerState::g_knobPageAddress);
		t.knobPage.store(page <= 2 ? page : -1, std::memory_order_relaxed);
		const auto blocks = t.blocks.fetch_add(1, std::memory_order_release);

		// The working kit, mutes and chain about 90 times a second.
		if(blocks % 8)
			return;
		t.mutes.store((uc.read8(ChainAndMutes::g_muteAddress) << 8) | uc.read8(ChainAndMutes::g_muteAddress + 1),
			std::memory_order_relaxed);
		{
			const auto long32 = [&](const uint32_t _a)
			{
				return (uint32_t(uc.read8(_a)) << 24) | (uint32_t(uc.read8(_a + 1)) << 16) | (uint32_t(uc.read8(_a + 2)) << 8)
					| uc.read8(_a + 3);
			};
			const auto active = long32(ChainAndMutes::g_chainAddress);
			const auto next = long32(ChainAndMutes::g_chainAddress + 4);
			const auto length = long32(ChainAndMutes::g_chainAddress + 8);
			const bool sane = active <= 1 && length <= ChainAndMutes::g_maxChain && next <= ChainAndMutes::g_maxChain;
			t.chainActive.store(sane ? static_cast<int>(active) : -1, std::memory_order_relaxed);
			t.chainNext.store(sane ? static_cast<int>(next) : -1, std::memory_order_relaxed);
			t.chainLength.store(sane ? static_cast<int>(length) : 0, std::memory_order_relaxed);
			for(uint32_t i = 0; sane && i < length; ++i)
				t.chain[i].store(static_cast<uint8_t>(long32(ChainAndMutes::g_chainAddress + 12 + 4 * i) & 0x7f),
					std::memory_order_relaxed);
		}
		const auto size = t.workingKitSize();
		// One copy under one lock: read8 takes the patch RAM lock for each of the 1,122 bytes. X.14's TONAL bits lie apart.
		std::array<uint8_t, SequencerTelemetry::g_workingKitSize> copy;
		const bool copied = hardware.speedUpLeverOn(SpeedUpLever::KitCopy)
			&& uc.copyPatchRamRange(copy.data(), memorymap::g_patchOsAlias.offset(SequencerTelemetry::g_workingKitAddress), copy.size());
		const auto kitByte = [&](const size_t _i)
		{
			return copied && _i < copy.size() ? copy[_i] : uc.read8(SequencerTelemetry::workingKitAddress(_i));
		};
		bool changed = t.workingKitSequence.load(std::memory_order_relaxed) == 0;
		for(size_t i = 0; i < size && !changed; ++i)
			changed = kitByte(i) != t.workingKit[i].load(std::memory_order_relaxed);
		if(!changed)
			return;
		const auto sequence = t.workingKitSequence.load(std::memory_order_relaxed);
		t.workingKitSequence.store(sequence + 1, std::memory_order_relaxed);
		std::atomic_thread_fence(std::memory_order_release);
		for(size_t i = 0; i < size; ++i)
			t.workingKit[i].store(kitByte(i), std::memory_order_relaxed);
		t.workingKitSequence.store(sequence + 2, std::memory_order_release);
	}
}
