#pragma once

#include "mdLib/mddeskdevice.h"
#include "mdLib/mmtelemetry.h"

#include "elektronData/mdAudition.h"
#include "elektronData/mdClick.h"
#include "elektronData/mdSamples.h"

#include "synthLib/device.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace mdJucePlugin
{
	// The machine the editor plays when there is no ROM: mdNative's (elektron/native), this project's own engine, behind the
	// same MIDI, telemetry and working-kit region as md::DeskDevice, so the desk above it is the one that is there. The
	// processor makes it where it made the silent stand-in (createDevice); with a valid ROM it is never made.
	class NativeDevice : public synthLib::Device
	{
	public:
		using Telemetry = md::DeskDevice::SequencerTelemetry;

		static std::unique_ptr<NativeDevice> create(md::MachineModel _model);

		// A key as a device command: a = the key, for BankTrigs b = the bank and data the TRIG keys.
		static constexpr uint32_t g_keyCommand = 0x4e4b4559;	// "NKEY"
		enum Key : uint32_t
		{
			Play,
			Stop,
			// the Machinedrum's; + n: track n + 1
			Trig1 = 0x10,
			PanelKey = 0x40,	// data: the key's name (Machinedrum::pressKey)
			Knob,				// b: the DATA ENTRY knob, data[0]: its steps (int8_t)
			// the Monomachine's
			BankGroup = 0x100,
			BankTrigs,
			OpenRecv,		// SYSEX RECV opened and left: the engine takes dumps on every screen, but the desk drives it there
			CloseRecv,
			Record,			// GRID RECORDING on and off
			RecordLive,
			RecordSteps,
			ExitDown,
			ExitUp,
			StepLeft,
			StepRight,
			StepClear,
			OpenWaves,		// DIGIPRO MGR > RECEIVE, left with CloseRecv
			EraseWave,		// b: the waveform + 1, 0 all; the screen stays on DIGIPRO MGR
			Track1 = 0x110,
			MidiMute1 = 0x120	// a toggle, as TRIG 9 to 14 in the MUTE window
		};
		static synthLib::DeviceCommand keyCommand(uint32_t _key);
		static bool keyCommand(const std::string& _key, synthLib::DeviceCommand& _command);	// StudioLink::pressKey's names
		static synthLib::DeviceCommand knobCommand(uint8_t _encoder, int _steps);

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
			std::array<Bank, 4> m_old;	// the ones before: read() lets go of them, so that they are not freed on the audio thread
			uint32_t m_sequence = 0;
		};

		uint64_t deviceId() const { return m_id; }
		uint64_t epoch() const { return m_epoch; }	// another content (setContent), another number
		uint64_t frames() const { return m_frames.load(std::memory_order_relaxed); }	// rendered so far, the machine's own clock
		// what the machine publishes for its desk; null: the other machine's
		virtual std::shared_ptr<const Telemetry> telemetry() const { return nullptr; }
		virtual std::shared_ptr<const md::MmTelemetry> mmTelemetry() const { return nullptr; }
		virtual std::shared_ptr<Samples> samples() const { return nullptr; }
		uint64_t audition(const elektronData::AuditionClip& _clip) { return m_audition.play(_clip); }
		elektronData::AuditionStatus auditionStatus() const { return m_audition.status(); }

		// Each track's largest sample since the last call (Machinedrum::takeTrackPeaks). The thread that renders, or the device lock.
		static constexpr size_t g_tracks = 16;
		virtual std::array<float, g_tracks> takeTrackPeaks() = 0;

		// What the processor tells the machine after a block (OwnEngineFeed), on the thread that renders. The Machinedrum needs neither.
		virtual void setLoad(double) {}		// the share of its time the audio took: near all of it fewer voices play (Monomachine::setLoad)
		virtual void setExtras(bool) {}		// EXTRA EFFECTS: what the machine has more than the original (Monomachine::setExtras)
		virtual void setKeysTrack(int) {}	// the synth track (0-15) a MIDI keyboard plays; KeyTrack::g_byChannel: the channels say
		virtual void releaseKeys() {}		// a keyboard went away: the keys it held down come up

		// What the machine keeps, for the project's own chunk (DeskHost, "NATV"); empty: as a new machine starts.
		virtual std::vector<uint8_t> content() const = 0;
		// Empty or not readable: as a new machine starts.
		virtual void setContent(const std::vector<uint8_t>& _content) = 0;

		// What the DAW's parameters stand at on this machine: its kit as it plays, unsaved edits included (mdLib/mdautomation.h).
		virtual uint8_t baseChannel() const = 0;
		virtual uint8_t kitSlot() const = 0;
		virtual uint8_t parameter(uint8_t _page, uint8_t _track, uint8_t _index) const = 0;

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

	protected:
		NativeDevice();

		uint64_t m_epoch = 1;
		uint32_t m_latency = 0;
		std::atomic<uint64_t> m_frames{0};
		elektronData::AuditionMixer m_audition;
		elektronData::Click m_click;
		// the keys that wait for the end of a count-in
		std::array<synthLib::DeviceCommand, 8> m_later{};
		size_t m_laterCount = 0;

	private:
		const uint64_t m_id;
	};
}
