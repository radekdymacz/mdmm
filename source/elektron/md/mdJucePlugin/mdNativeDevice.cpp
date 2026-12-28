#include "mdNativeDevice.h"

#include "nativeMachinedrum.h"

#include "elektronData/mdWorkingKit.h"
#include "mdLib/mdautomation.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>

namespace mdJucePlugin
{
	namespace
	{
		// other numbers than md::Device's: the facts tell a device from the next one by them
		uint64_t nextId()
		{
			static std::atomic<uint64_t> next{0};
			return (uint64_t{1} << 63) | ++next;
		}
	}

	bool NativeDevice::keyCommand(const std::string& _key, synthLib::DeviceCommand& _command)
	{
		_command.kind = g_keyCommand;
		if(_key == "play")
			_command.a = Play;
		else if(_key == "stop")
			_command.a = Stop;
		else if(_key.rfind("trig", 0) == 0)
		{
			const int n = std::atoi(_key.c_str() + 4);
			if(n < 1 || n > 16)
				return false;
			_command.a = Trig1 + static_cast<uint32_t>(n - 1);
		}
		else
			return false;
		return true;
	}

	NativeDevice::Samples::Bank NativeDevice::Samples::read(uint32_t& _sequence)
	{
		const std::lock_guard lock(m_mutex);
		_sequence = m_sequence;
		return m_bank;
	}

	void NativeDevice::Samples::tryPublish(const Bank& _bank)
	{
		const std::unique_lock lock(m_mutex, std::try_to_lock);
		if(!lock || m_bank == _bank)
			return;
		m_bank = _bank;
		++m_sequence;
	}

	NativeDevice::NativeDevice() : Device(synthLib::DeviceCreateParams{}), m_id(nextId()), m_machine(std::make_unique<mdNative::Machinedrum>())
	{
		m_latency = m_machine->latency();
		m_machine->getState(m_fresh);
		publish();
	}

	NativeDevice::~NativeDevice() = default;

	uint8_t NativeDevice::baseChannel() const { return m_machine->global().baseChannel; }
	uint8_t NativeDevice::kitSlot() const { return m_machine->workingKit().position; }

	uint8_t NativeDevice::parameter(const uint8_t _page, const uint8_t _track, const uint8_t _index) const
	{
		namespace a = md::automation::machinedrum;
		const auto& kit = m_machine->workingKit();
		const size_t t = _track & 0x0f, i = _page * size_t{8} + _index;
		if(_page == a::Level)
			return kit.levels[t];
		if(_page == a::Mute)
			return (m_machine->status().mutes >> t) & 1;
		return i < kit.params[t].size() ? kit.params[t][i] : uint8_t{0};
	}

	std::vector<uint8_t> NativeDevice::content() const
	{
		std::vector<uint8_t> state;
		m_machine->getState(state);
		if(state == m_fresh)
			state.clear();
		return state;
	}

	void NativeDevice::setContent(const std::vector<uint8_t>& _content)
	{
		if(_content.empty() || !m_machine->setState(_content.data(), _content.size()))
			m_machine->reset();
		++m_epoch;
		publish();
	}

	bool NativeDevice::applyCommand(const synthLib::DeviceCommand& _command)
	{
		if(_command.kind != g_keyCommand)
			return false;
		if(_command.a == Play)
			m_machine->play();
		else if(_command.a == Stop)
			m_machine->stop();
		else
			m_machine->trig(_command.a - Trig1);
		return true;
	}

	bool NativeDevice::sendMidi(const synthLib::SMidiEvent& _ev, std::vector<synthLib::SMidiEvent>&)
	{
		if(!_ev.sysex.empty())
			m_machine->receive(_ev.sysex.data(), _ev.sysex.size(), _ev.offset);
		else if(_ev.a >= 0x80)
		{
			const std::array<uint8_t, 3> m{_ev.a, _ev.b, _ev.c};
			const auto status = _ev.a & 0xf0;
			const size_t size = _ev.a >= 0xf4 ? 1 : _ev.a == 0xf2 ? 3 : _ev.a > 0xf0 || status == 0xc0 || status == 0xd0 ? 2 : 3;
			m_machine->receive(m.data(), size, _ev.offset);
		}
		return true;
	}

	void NativeDevice::processAudio(const synthLib::TAudioInputs& _inputs, const synthLib::TAudioOutputs& _outputs, const size_t _samples)
	{
		static_assert(mdNative::Machinedrum::g_outputs == 6);
		const float* const in[2]{_inputs[0], _inputs[1]};
		float* out[6]{};
		for(size_t i = 0; i < 6; ++i)
			out[i] = _outputs[i];
		m_machine->render(in, out, _samples);
		m_audition.mix(out[0], out[1], _samples, getSamplerate());
		publish();
	}

	void NativeDevice::readMidiOut(std::vector<synthLib::SMidiEvent>& _midiOut)
	{
		if(!m_machine->hasOutput())
			return;
		for(const auto& m : m_machine->takeOutput())
		{
			if(m.data.empty())
				continue;
			synthLib::SMidiEvent e(synthLib::MidiEventSource::Device);
			e.offset = m.offset;
			if(m.data[0] == 0xf0)
				e.sysex.assign(m.data.begin(), m.data.end());
			else
			{
				e.a = m.data[0];
				e.b = m.data.size() > 1 ? m.data[1] : 0;
				e.c = m.data.size() > 2 ? m.data[2] : 0;
			}
			_midiOut.push_back(std::move(e));
		}
	}

	// After every block (and a new content): what the editor reads without the device lock.
	void NativeDevice::publish()
	{
		constexpr auto relaxed = std::memory_order_relaxed;
		const auto s = m_machine->status();
		auto& t = *m_telemetry;
		t.step.store(s.step, relaxed);
		t.pattern.store(s.pattern, relaxed);
		t.playing.store(s.playing ? 1 : 0, relaxed);
		t.recording.store(0, relaxed);
		t.gridEdit.store(0, relaxed);
		t.knobPage.store(0, relaxed);
		t.bootAnimation.store(0, relaxed);
		t.mutes.store(s.mutes, relaxed);
		t.songRow.store(s.songRow, relaxed);
		t.songRepeats.store(s.songRepeats, relaxed);
		t.blocks.fetch_add(1, relaxed);
		m_samples->tryPublish(m_machine->samples());

		if(m_machine->workingKitVersion() == m_kitVersion && s.kit == m_kit)
			return;
		const auto image = elektronData::mdWorkingKitImage(m_machine->workingKit());
		if(image.size() + 2 != Telemetry::g_workingKitSize)
			return;
		m_kitVersion = m_machine->workingKitVersion();
		m_kit = s.kit;
		const auto sequence = t.workingKitSequence.load(relaxed);
		t.workingKitSequence.store(sequence + 1, relaxed);
		std::atomic_thread_fence(std::memory_order_release);
		t.workingKit[0].store(static_cast<uint8_t>(s.kit), relaxed);
		t.workingKit[1].store(0, relaxed);
		for(size_t i = 0; i < image.size(); ++i)
			t.workingKit[i + 2].store(image[i], relaxed);
		t.workingKitSequence.store(sequence + 2, std::memory_order_release);
	}
}
