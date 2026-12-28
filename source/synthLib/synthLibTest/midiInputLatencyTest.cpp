// A host is told one latency. While it feeds audio input, a note and an audio input that arrive together must both be
// heard after exactly that latency. The device here plays a click for each note, and copies its input.
#include "synthLib/device.h"
#include "synthLib/plugin.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <vector>

namespace
{
	class ClickDevice final : public synthLib::Device
	{
	public:
		static constexpr uint32_t InputLatency = 64;	// as the emulated machines' input queue

		ClickDevice() : Device({}), m_delay(InputLatency, 0.0f) {}

		float getSamplerate() const override { return 44100.0f; }
		bool isValid() const override { return true; }
#if SYNTHLIB_DEMO_MODE == 0
		bool getState(std::vector<uint8_t>&, synthLib::StateType) override { return false; }
		bool setState(const std::vector<uint8_t>&, synthLib::StateType) override { return false; }
#endif
		uint32_t getChannelCountIn() override { return 1; }
		uint32_t getChannelCountOut() override { return 2; }
		uint32_t getInternalLatencyInputToOutput() const override { return InputLatency; }
		bool setDspClockPercent(uint32_t) override { return false; }
		uint32_t getDspClockPercent() const override { return 100; }
		uint64_t getDspClockHz() const override { return 100000000; }

		std::vector<uint8_t> notes;

	private:
		void readMidiOut(std::vector<synthLib::SMidiEvent>&) override {}
		bool sendMidi(const synthLib::SMidiEvent& _ev, std::vector<synthLib::SMidiEvent>&) override
		{
			if((_ev.a & 0xf0) == 0x90)
			{
				m_clicks.push_back(_ev.offset);
				notes.push_back(_ev.b);
			}
			return true;
		}
		void processAudio(const synthLib::TAudioInputs& _in, const synthLib::TAudioOutputs& _out, const size_t _samples) override
		{
			for(size_t i = 0; i < _samples; ++i)
			{
				_out[0][i] = std::find(m_clicks.begin(), m_clicks.end(), i) != m_clicks.end() ? 1.0f : 0.0f;
				m_delay.push_back(_in[0][i]);
				_out[1][i] = m_delay[m_read++];
			}
			m_clicks.clear();
		}

		std::vector<float> m_delay;
		size_t m_read = 0;
		std::vector<size_t> m_clicks;
	};

	size_t peak(const std::vector<float>& _signal)
	{
		return static_cast<size_t>(std::max_element(_signal.begin(), _signal.end(),
			[](const float a, const float b) { return std::fabs(a) < std::fabs(b); }) - _signal.begin());
	}

	bool check(const float _rate, const synthLib::Resampler::Mode _mode, const uint32_t _block, const bool _input)
	{
		ClickDevice device;
		synthLib::Plugin plugin(&device, [](synthLib::Device* _d) { return _d; });
		plugin.setHostSamplerate(_rate, 44100.0f);
		plugin.setBlockSize(_block);
		plugin.setLatencyBlocks(0);	// the emulated machines' default
		plugin.setHostInputActive(_input);
		// As a processor does when it loads a project: the mode comes after the block size
		plugin.setResamplerMode(_mode);

		constexpr uint32_t at = 5003;
		std::vector<float> in(_block), note(_block), thru(_block), notes, audio;
		synthLib::TAudioInputs ins{};
		synthLib::TAudioOutputs outs{};
		ins[0] = in.data();
		outs[0] = note.data();
		outs[1] = thru.data();
		for(uint32_t host = 0; host < 12000; host += _block)
		{
			std::fill(in.begin(), in.end(), 0.0f);
			if(at >= host && at < host + _block)
			{
				in[at - host] = 1.0f;
				// Two at the same sample must stay in order
				plugin.addMidiEvent({synthLib::MidiEventSource::Host, 0x90, 60, 100, at - host});
				plugin.addMidiEvent({synthLib::MidiEventSource::Host, 0x90, 61, 100, at - host});
			}
			plugin.process(ins, outs, _block, 120.0f, 0.0f, false);
			notes.insert(notes.end(), note.begin(), note.end());
			audio.insert(audio.end(), thru.begin(), thru.end());
		}

		const auto midiLatency = plugin.getLatencyMidiToOutput();
		const auto inputLatency = plugin.getLatencyInputToOutput();
		const auto told = _input ? std::max(midiLatency, inputLatency) : midiLatency;
		const auto noteError = static_cast<double>(peak(notes)) - at - told;
		const auto inputError = static_cast<double>(peak(audio)) - at - told;
		const auto tolerance = std::ceil(_rate / 44100.0) + 1;
		const bool ok = std::fabs(noteError) <= tolerance && (!_input || std::fabs(inputError) <= tolerance)
			&& device.notes == std::vector<uint8_t>{60, 61};
		std::cout << (ok ? "ok   " : "FAIL ") << _rate << " Hz, mode " << static_cast<int>(_mode) << ", block " << _block
			<< (_input ? ", input on" : ", input off") << ": told " << told << ", note " << noteError << ", input "
			<< inputError << " samples off, notes " << device.notes.size() << '\n';
		return ok;
	}
}

int main()
{
	bool ok = true;
	for(const auto rate : {44100.0f, 48000.0f, 96000.0f})
		for(const auto mode : {synthLib::Resampler::Mode::Legacy, synthLib::Resampler::Mode::MameHq,
			synthLib::Resampler::Mode::MameLofi})
			for(const uint32_t block : {32u, 64u, 512u, 1024u})
				for(const bool input : {false, true})
					ok = check(rate, mode, block, input) && ok;
	return ok ? 0 : 1;
}
