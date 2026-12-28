#pragma once

#include "mdLib/mddeskdevice.h"

#include "elektronData/mdAudition.h"
#include "elektronData/mdSamples.h"

#include "synthLib/device.h"

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace mdNative
{
	class Machinedrum;
}

namespace mdJucePlugin
{
	// The machine the editor plays when there is no ROM: mdNative's (elektron/native), this project's own engine, behind the
	// same MIDI, telemetry and working-kit region as md::DeskDevice, so the desk above it is the one that is there. The
	// processor makes it where it made the silent stand-in (createDevice); with a valid ROM it is never made.
	class NativeDevice final : public synthLib::Device
	{
	public:
		using Telemetry = md::DeskDevice::SequencerTelemetry;

		// A key (StudioLink::pressKey) as a device command: a = the key.
		static constexpr uint32_t g_keyCommand = 0x4e4b4559;	// "NKEY"
		enum Key : uint32_t { Play, Stop, Trig1 };	// Trig1 + n: track n + 1
		static bool keyCommand(const std::string& _key, synthLib::DeviceCommand& _command);

		// The sample list's way to the message thread; it outlives the device.
		class Samples
		{
		public:
			using Bank = std::shared_ptr<const elektronData::MdSampleBank>;
			Bank read(uint32_t& _sequence);
			void tryPublish(const Bank& _bank);		// the audio thread: never waits
		private:
			std::mutex m_mutex;
			Bank m_bank;
			uint32_t m_sequence = 0;
		};

		NativeDevice();
		~NativeDevice() override;

		uint64_t deviceId() const { return m_id; }
		uint64_t epoch() const { return m_epoch; }	// another content (setContent), another number
		std::shared_ptr<const Telemetry> telemetry() const { return m_telemetry; }
		std::shared_ptr<Samples> samples() const { return m_samples; }
		uint64_t audition(const elektronData::AuditionClip& _clip) { return m_audition.play(_clip); }
		elektronData::AuditionStatus auditionStatus() const { return m_audition.status(); }

		// What the machine keeps, for the project's own chunk (DeskHost, "NATV"); empty: as a new machine starts.
		std::vector<uint8_t> content() const;
		// Empty or not readable: as a new machine starts.
		void setContent(const std::vector<uint8_t>& _content);

		// What the DAW's parameters stand at on this machine: its kit as it plays, unsaved edits included (mdLib/mdautomation.h).
		uint8_t baseChannel() const;
		uint8_t kitSlot() const;
		uint8_t parameter(uint8_t _page, uint8_t _track, uint8_t _index) const;

		float getSamplerate() const override { return 44100.0f; }
		bool isValid() const override { return true; }
#if !SYNTHLIB_DEMO_MODE
		// The project's machine state is the ROM machine's: this one never reads or writes it.
		bool getState(std::vector<uint8_t>&, synthLib::StateType) override { return false; }
		bool setState(const std::vector<uint8_t>&, synthLib::StateType) override { return false; }
#endif
		uint32_t getChannelCountIn() override { return 2; }
		uint32_t getChannelCountOut() override { return 6; }
		bool setDspClockPercent(uint32_t) override { return false; }
		uint32_t getDspClockPercent() const override { return 100; }
		uint64_t getDspClockHz() const override { return 100000000; }
		uint32_t getInternalLatencyMidiToOutput() const override { return m_latency; }
		uint32_t getInternalLatencyInputToOutput() const override { return m_latency; }
		bool applyCommand(const synthLib::DeviceCommand& _command) override;

	protected:
		void readMidiOut(std::vector<synthLib::SMidiEvent>& _midiOut) override;
		void processAudio(const synthLib::TAudioInputs& _inputs, const synthLib::TAudioOutputs& _outputs, size_t _samples) override;
		bool sendMidi(const synthLib::SMidiEvent& _ev, std::vector<synthLib::SMidiEvent>& _response) override;

	private:
		void publish();

		const uint64_t m_id;
		std::unique_ptr<mdNative::Machinedrum> m_machine;
		uint64_t m_epoch = 1;
		uint32_t m_latency = 0;
		std::vector<uint8_t> m_fresh;
		std::shared_ptr<Telemetry> m_telemetry = std::make_shared<Telemetry>();
		std::shared_ptr<Samples> m_samples = std::make_shared<Samples>();
		uint32_t m_kitVersion = 0;
		int m_kit = -1;
		elektronData::AuditionMixer m_audition;
	};
}
