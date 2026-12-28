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

	bool DeskDevice::applyCommand(const synthLib::DeviceCommand& _command)
	{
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
		}
		return false;
	}

	void DeskDevice::processAudio(const synthLib::TAudioInputs& _inputs, const synthLib::TAudioOutputs& _outputs, const size_t _samples)
	{
		Device::processAudio(_inputs, _outputs, _samples);
		// P9: the audition on the main output (Main A/B), from its rate to the machine's.
		m_audition.mix(_outputs[0], _outputs[1], _samples, getSamplerate());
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
		publishSequencerTelemetry(_samples);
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
		if(!m_sampleExchange->wanted() || getModel() != MachineModel::Machinedrum
			|| hardware.firmwareFingerprint() != g_mdOs163Fingerprint || !hardware.isFirmwareMidiReady())
			return;
		if(m_sampleCopy.active())
		{
			// a few chunks a block, then hand the copy over (the reader builds the list from it)
			if(!m_sampleCopy.copyNext(hardware) || !m_sampleExchange->tryPublish(m_sampleBuffer))
				return;
			m_sampleCopy.reset();
			s.published = true;
			s.publishedSignature = s.copying;
			s.publishedFlash = s.copyingFlash;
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
		if(m_panelSequenceNext < m_panelSequenceSize && m_frames >= m_panelSequenceAt)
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
			if(hardware.firmwareFingerprint() == g_mmOs132bFingerprint)
			{
				auto& uc = hardware.getUC();
				const bool copyKit = hardware.speedUpLeverOn(SpeedUpLever::KitCopy);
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
		if(getModel() != MachineModel::Machinedrum || hardware.firmwareFingerprint() != g_mdOs163Fingerprint)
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
			m_bootAnimation.reset();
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
		constexpr auto size = SequencerTelemetry::g_workingKitSize;
		// One copy under one lock: read8 takes the patch RAM lock for each of the 1,122 bytes.
		std::array<uint8_t, size> copy;
		const bool copied = hardware.speedUpLeverOn(SpeedUpLever::KitCopy)
			&& uc.copyPatchRamRange(copy.data(), memorymap::g_patchOsAlias.offset(SequencerTelemetry::g_workingKitAddress), size);
		const auto kitByte = [&](const size_t _i)
		{
			return copied ? copy[_i] : uc.read8(SequencerTelemetry::g_workingKitAddress + static_cast<uint32_t>(_i));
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
