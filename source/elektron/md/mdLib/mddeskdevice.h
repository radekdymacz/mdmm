#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

#include "elektronData/mdAudition.h"
#include "elektronData/mdClick.h"
#include "elektronData/mdSamples.h"
#include "elektronData/patternEdits.h"

#include "mddevice.h"
#include "mdrambridge.h"
#include "mdsamplesnapshot.h"
#include "mdsequencerstate.h"
#include "mmtelemetry.h"

namespace md
{
	// P9: the UW sample memory of _hardware (flash, patch RAM, DSP2's X memory) for elektronData's
	// sample reader. On the thread that owns the hardware only.
	elektronData::MdSampleMemory sampleMemoryOf(Hardware& _hardware);

	// The emulated machine as the Machinedrum and Monomachine Editors see it: md::Device, plus the
	// machine's state published for the editor pages and the timed panel key presses they send. The
	// plug-in makes this device (doc/modern-ux/UPSTREAM.md); md::Device itself is upstream's, unchanged.
	class DeskDevice : public Device
	{
	public:
		using Device::Device;

		// A key press as panel row states (md::panelKeySequence), each held for
		// _holdFrames of machine time: the audio thread sends them, so a hold does
		// not depend on UI timers (live recording needs RECORD held < 150 ms before
		// PLAY). Queued after a sequence still running. Needs the device lock.
		bool sendPanelSequence(const std::vector<PanelPacket>& _states, uint32_t _holdFrames);

		// DESIGN-audio-lock.md step 3: the same as commands for synthLib::Plugin::sendCommands, so the sender does
		// not take the device lock (applyCommand runs them on the audio thread at the start of the next block, all
		// of a sequence in the same block). A sequence is split into commands of 64 packets; all or none are queued
		// on the machine, as sendPanelSequence does.
		enum class CommandKind : uint32_t
		{
			PanelEvent = 1,			// a = row, b = mask: sendPanelEvent
			PanelSequenceBegin,		// a = hold frames, b = the sequence's packets in all, data = the first packets
			PanelSequenceMore,		// a = hold frames, data = the next packets
			PatternEdits,			// a = the pattern (0-127), data = edits of 6 bytes each (patternEditCommands)
			// The metronome (elektronData::Click), NativeDevice's too. While a count-in runs, the keys sent after it wait for its end.
			Click,					// a = on, b = ticks a step
			CountIn					// a = beats (0: given up, the waiting keys are dropped), b = BPM * 10, data[0] = heard
		};
		static constexpr size_t PacketsPerCommand = synthLib::DeviceCommand::DataSize / 2;
		static constexpr size_t PanelSequenceCapacity = 512;	// packets queued at most (m_panelSequence)
		static synthLib::DeviceCommand clickCommand(bool _on, int _ticksPerStep);
		static synthLib::DeviceCommand countInCommand(int _beats, double _bpm, bool _heard);
		// _click told by one of the two above; false: another command
		static bool applyClick(elektronData::Click& _click, const synthLib::DeviceCommand& _command, double _rate);
		static synthLib::DeviceCommand panelEventCommand(uint8_t _row, uint8_t _mask);
		static std::vector<synthLib::DeviceCommand> panelSequenceCommands(const std::vector<PanelPacket>& _states, uint32_t _holdFrames);
		// Pattern edits straight into the memory the firmware plays from (md::RamBridge, upstream #125): no dump, so the
		// machine follows at the next block and does not load its kit again. A few edits a block (g_editsPerBlock,
		// g_editWritesPerBlock), so a long list never makes one block late. OS 1.63 and 1.32B only: on another
		// firmware, or while it starts or a state is being restored, the edits are dropped, and the editor's
		// read-back finds the difference and sends the pattern as a dump.
		static constexpr size_t PatternEditBytes = 6;
		static constexpr size_t PatternEditsPerCommand = synthLib::DeviceCommand::DataSize / PatternEditBytes;
		static constexpr size_t PatternEditCapacity = 1024;		// edits waiting at most
		static std::vector<synthLib::DeviceCommand> patternEditCommands(uint8_t _pattern, const std::vector<elektronData::PatternEdit>& _edits);
		static std::optional<RamEdit> ramEdit(uint8_t _pattern, const elektronData::PatternEdit& _edit);
		bool applyCommand(const synthLib::DeviceCommand& _command) override;

		// MD OS 1.63 sequencer telemetry from emulated RAM, published by the audio
		// thread after every block and read lock-free by editors (MD Desk). -1 =
		// unknown: another firmware, or nothing published yet. Addresses: P0
		// (step) and the P2 smoke test (pattern, playing), fingerprint-gated.
		struct SequencerTelemetry
		{
			std::atomic<int> step{-1};		// current step, 0-based, wraps at the pattern length
			std::atomic<int> pattern{-1};	// switches with the status reply, ~2 steps before it is heard
			std::atomic<int> playing{-1};	// 1 playing, 0 stopped or paused
			// P3 (md::SequencerState): live recording (RECORD held + PLAY), grid edit
			// (RECORD alone) and the DATA ENTRY knob page: 0 synthesis, 1 effects, 2 routing.
			std::atomic<int> recording{-1};
			std::atomic<int> gridEdit{-1};
			std::atomic<int> knobPage{-1};
			std::atomic<uint64_t> blocks{0};
			// P6: panel packets (keys, encoder steps) queued by sendPanelSequence and not yet sent to the
			// machine. A fact for the editor: the firmware loses keys while it builds a dump, so it does
			// not ask for one while keys are on their way.
			std::atomic<int> panelPending{0};
			// P4 (md::BootAnimation, md::ChainAndMutes): the start-up animation (-1 unknown,
			// 1 running: panel keys are ignored, 0 over), the pattern mutes (bit 0 = track 1,
			// -1 unknown) and the firmware's pattern chain. The chain is published as values
			// that may tear for one read while it changes; readers see the next block's.
			std::atomic<int> bootAnimation{-1};
			std::atomic<int> mutes{-1};
			std::atomic<int> chainActive{-1};
			std::atomic<int> chainNext{-1};
			std::atomic<int> chainLength{0};
			std::array<std::atomic<uint8_t>, 16> chain{};
			// 0.3.5 (md::SongPosition): the song row the sequencer plays, -1 unknown
			std::atomic<int> songRow{-1};
			// 0.6 (MD-147, md::SongPosition): that row's passes still to come, -1 unknown
			std::atomic<int> songRepeats{-1};

			// The working kit (P3, mdEditorProbeFirmwareTest workkit): patch RAM
			// 0x700008 holds the current kit number, 0x70000a the kit that plays,
			// unsaved edits included, as the kit dump's raw fields in dump order.
			// elektronData::mdWorkingKitFromMemory decodes the region. Republished
			// when it changes; a seqlock of relaxed atomics.
			static constexpr uint32_t g_workingKitAddress = 0x700008;
			static constexpr size_t g_workingKitSize = 0x462;
			// X.14: the tracks' TONAL bits, published after the region (elektronData::g_mdTonalMaskAddress)
			static constexpr uint32_t g_tonalMaskAddress = 0x7725ba;
			static constexpr size_t g_tonalMaskSize = 2;
			std::atomic<bool> hasTonalMask{false};		// set once, before the first publication
			std::atomic<uint32_t> workingKitSequence{0};		// odd while written, 0 = never
			std::array<std::atomic<uint8_t>, g_workingKitSize + g_tonalMaskSize> workingKit{};
			size_t workingKitSize() const { return g_workingKitSize + (hasTonalMask.load(std::memory_order_relaxed) ? g_tonalMaskSize : 0); }
			static uint32_t workingKitAddress(const size_t _i)
			{
				return static_cast<uint32_t>(_i < g_workingKitSize ? g_workingKitAddress + _i : g_tonalMaskAddress + (_i - g_workingKitSize));
			}

			// A consistent copy of the working kit; false while it is being written or
			// before the first publication. _sequence identifies the copy.
			bool readWorkingKit(std::vector<uint8_t>& _image, uint32_t& _sequence) const
			{
				const auto before = workingKitSequence.load(std::memory_order_acquire);
				if(before == 0 || (before & 1))
					return false;
				const auto size = workingKitSize();
				_image.resize(size);
				for(size_t i = 0; i < size; ++i)
					_image[i] = workingKit[i].load(std::memory_order_relaxed);
				std::atomic_thread_fence(std::memory_order_acquire);
				if(workingKitSequence.load(std::memory_order_relaxed) != before)
					return false;
				_sequence = before;
				return true;
			}

			// True when the published kit is the copy a reader already has (the sequence readWorkingKit gave it).
			bool workingKitIs(const uint32_t _sequence) const
			{
				return _sequence != 0 && workingKitSequence.load(std::memory_order_acquire) == _sequence;
			}
		};
		std::shared_ptr<const SequencerTelemetry> getSequencerTelemetry() const { return m_sequencerTelemetry; }
		// the same, without a shared_ptr copy (the audio thread's facts read it every block); valid as long as the device
		const SequencerTelemetry* sequencerTelemetryPtr() const { return m_sequencerTelemetry.get(); }
		// P9: the UW's samples (elektronData/mdSamples.h) for the editor: every ROM slot from flash, the RAM
		// buffers from DSP2's memory. The audio thread copies the raw memory a few chunks a block (md::SampleCopy,
		// no allocation), only once someone has asked (SampleExchange::read) and when the memory changed and has
		// been quiet a moment (an SDS import writes flash, a RAM-R recording grows its buffer); the reader builds
		// the list from that copy. Take the exchange under the device lock, read it after releasing the lock.
		std::shared_ptr<SampleExchange> sampleExchange() const { return m_sampleExchange; }
		// Read the samples again now, also when the memory did not change.
		void refreshSampleBank() { m_sampleRefresh.fetch_add(1, std::memory_order_relaxed); }

		// P9: a sample slot heard once (elektronData::AuditionMixer), mixed into the main output after the
		// machine's own audio, so it is the plug-in's output (a DAW hears it). _clip's pcm null: stop. The
		// request's id. Needs the device lock; the audio thread takes no lock and allocates nothing for it.
		uint64_t audition(const elektronData::AuditionClip& _clip) { return m_audition.play(_clip); }
		elektronData::AuditionStatus auditionStatus() const { return m_audition.status(); }
		// Every output block zeroed after the machine made it (a test run on a person's computer: the emulation and
		// the host's audio run as ever, nothing is heard). Set before the device runs.
		void setSilentOutput(const bool _silent) { m_silentOutput = _silent; }

		// MM OS 1.32B state for the Monomachine Editor (md::MmTelemetry).
		std::shared_ptr<const MmTelemetry> getMmTelemetry() const { return m_mmTelemetry; }

	protected:
		void processAudio(const synthLib::TAudioInputs& _inputs, const synthLib::TAudioOutputs& _outputs, size_t _samples) override;

	private:
		static constexpr size_t g_editsPerBlock = 8;
		static constexpr size_t g_editWritesPerBlock = 4096;	// a lock row put in or taken out moves up to 63 rows of 64
		bool queuePatternEdits(const synthLib::DeviceCommand& _command);
		void applyPatternEdits();
		void sendPanelPackets();
		// sendPanelSequence in parts: drops what was sent, then says whether _count more packets fit; then append
		bool beginPanelSequence(size_t _count);
		void appendPanelSequence(const PanelPacket* _states, size_t _count, uint32_t _holdFrames);
		void publishSequencerTelemetry(size_t _frames);
		void scanSamples();

		// P9 samples: when the audio thread looks, the copy it makes and what it published.
		struct SampleScan
		{
			const Hardware* of = nullptr;
			uint64_t blocks = 0;
			uint64_t seen = 0;			// the signature at the last look
			uint32_t stable = 0;		// looks it has been the same
			bool published = false;		// a copy was handed over
			uint64_t publishedSignature = 0;
			uint64_t publishedFlash = 0;	// its flash part (mdSampleFlashSignature)
			uint64_t copying = 0;		// the signature of the copy in progress
			uint64_t copyingFlash = 0;
			uint32_t refresh = 0;		// the refresh requests done
		} m_samples;
		SampleCopy m_sampleCopy;
		std::unique_ptr<SampleSnapshot> m_sampleBuffer;	// the audio thread's while it copies
		std::shared_ptr<SampleExchange> m_sampleExchange = std::make_shared<SampleExchange>();
		std::atomic<uint32_t> m_sampleRefresh{0};

		elektronData::AuditionMixer m_audition;
		elektronData::Click m_click;

		std::shared_ptr<SequencerTelemetry> m_sequencerTelemetry = std::make_shared<SequencerTelemetry>();
		std::shared_ptr<MmTelemetry> m_mmTelemetry = std::make_shared<MmTelemetry>();
		SequencerState m_sequencer;
		bool m_sequencerReady = false;	// the firmware took MIDI at the last read (B-087)
		BootAnimation m_bootAnimation;
		const Hardware* m_bootAnimationOf = nullptr;
		// 512: the MM SYSEX RECV macro alone is 29 keys, about 60 row states (MM-P2); the UNDO KIT route is up to
		// 128 + 3 keys, about 262 states on the MM and 134 on the MD (MD-043, MM-102).
		std::array<PanelPacket, PanelSequenceCapacity> m_panelSequence{};
		size_t m_panelSequenceSize = 0;
		size_t m_panelSequenceNext = 0;
		std::array<uint32_t, PanelSequenceCapacity> m_panelSequenceHolds{};
		uint64_t m_panelSequenceAt = 0;
		bool m_panelSequenceRefused = false;	// the sequence being applied as commands did not fit: its rest is dropped
		std::array<RamEdit, PatternEditCapacity> m_patternEdits{};	// a ring, the audio thread's
		size_t m_patternEditFirst = 0;
		size_t m_patternEditCount = 0;
		uint64_t m_frames = 0;
		bool m_silentOutput = false;
	};
}
