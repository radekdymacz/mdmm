#pragma once

#include <memory>
#include <string>
#include <utility>

#include "mdhardware.h"
#include "mdrambridge.h"
#include "mdsyseximport.h"

#include "synthLib/device.h"

namespace md
{
	struct DevicePreparedStateTestAccess;
	class DeviceStateCapture;

	class Device : public synthLib::Device
	{
	public:
		enum class ProjectStateRestoreStatus
		{
			Idle,
			Preparing,
			Initializing,
			Finalizing,
			Failed
		};

		class PreparationContext
		{
		public:
			PreparationContext(const PreparationContext&) = delete;
			PreparationContext& operator=(const PreparationContext&) = delete;
			~PreparationContext() = default;

		private:
			friend class Device;
			friend struct DevicePreparedStateTestAccess;

			PreparationContext(const synthLib::DeviceCreateParams& _params,
				MachineModel _model)
				: m_romData(_params.romData)
				, m_romName(_params.romName)
				, m_homePath(_params.homePath)
				, m_model(_model)
			{
			}

			// Preparation may continue after the originating Device is replaced, so this
			// context must own ROM bytes supplied in DeviceCreateParams. That adds exactly
			// params.romData.size() persistent bytes (8 MiB for an in-memory MD/MM ROM,
			// zero for the normal filesystem-discovery path). Capturing the shared context
			// itself remains O(1); changing Hardware/Rom to shared immutable storage is a
			// separate, wider memory-layout change.
			const std::vector<uint8_t> m_romData;
			const std::string m_romName;
			const std::string m_homePath;
			const MachineModel m_model;
		};

		class PreparedState
		{
		public:
			PreparedState(const PreparedState&) = delete;
			PreparedState& operator=(const PreparedState&) = delete;
			PreparedState(PreparedState&&) noexcept = default;
			PreparedState& operator=(PreparedState&&) noexcept = default;
			~PreparedState() = default;

		private:
			friend class Device;
			friend struct DevicePreparedStateTestAccess;

			PreparedState(std::shared_ptr<const PreparationContext> _context,
				std::unique_ptr<Hardware> _hardware, const bool _containsFlash,
				const bool _containsPlusDrive)
				: m_context(std::move(_context)), m_hardware(std::move(_hardware))
				, m_containsFlash(_containsFlash)
				, m_containsPlusDrive(_containsPlusDrive)
			{
			}

			std::shared_ptr<const PreparationContext> m_context;
			std::unique_ptr<Hardware> m_hardware;
			bool m_containsFlash = false;
			bool m_containsPlusDrive = false;
			bool m_committed = false;
			uint64_t m_startFrames = 0;		// startAhead: the machine time so far
			uint64_t m_mainScreenAt = 0;	// and when the main screen was there (0: not yet)
		};

		Device(const synthLib::DeviceCreateParams& _params,
			const std::vector<uint8_t>& _initialPatchRam = {});

		float getSamplerate() const override;
		bool isValid() const override;
		bool getState(std::vector<uint8_t>& _state, synthLib::StateType _type) override;
		// The fork's (mdstatecapture.h): copied under synthLib::Plugin's lock, encoded after it (getState: at once)
		std::unique_ptr<synthLib::Device::StateCapture> beginStateCapture(synthLib::StateType _type) override;
		bool setState(const std::vector<uint8_t>& _state, synthLib::StateType _type) override;
		bool supportsStateTransactions() const override { return true; }
		std::unique_ptr<synthLib::Device::StateTransaction> beginStateTransaction(
			std::shared_ptr<const std::vector<uint8_t>> _state,
			synthLib::StateType _type) override;
		bool finishStateTransaction(synthLib::Device::StateTransaction& _transaction) override;
		std::shared_ptr<const PreparationContext> getPreparationContext() const
		{
			return m_preparationContext;
		}
		static std::unique_ptr<PreparedState> prepareState(
			std::shared_ptr<const PreparationContext> _context,
			const std::vector<uint8_t>& _state, synthLib::StateType _type,
			const FactoryFlashSnapshot& _factoryFlash = {},
			std::string* _error = nullptr);
		// A sparse UW state cannot be validated without its matching factory
		// baseline. Keep the live Hardware authoritative while an isolated candidate
		// performs first-run initialization, then cold-boot the validated images.
		bool hasDeferredStateRestore() const
		{
			return m_restoreStatus == ProjectStateRestoreStatus::Initializing
				|| m_restoreStatus == ProjectStateRestoreStatus::Finalizing;
		}
		uint64_t deferredStateGeneration() const { return m_deferredStateGeneration; }
		std::unique_ptr<PreparedState> takeFinishedDeferredState(uint64_t& _generation);
		// takeFinishedDeferredState would give one now
		bool isDeferredStateFinished() const
		{
			return m_deferredPreparedState && m_deferredPreparedState->m_hardware
				&& m_restoreStatus == ProjectStateRestoreStatus::Initializing
				&& !m_deferredPreparedState->m_hardware->isProjectStateRestorePending();
		}
		static std::unique_ptr<PreparedState> makeDeferredStateReboot(
			const PreparedState& _validated);
		// A replacement started before it is committed, off the device lock: the machine that plays goes on meanwhile, and
		// the one that takes over has its start-up behind it. Formatted: the firmware formatted an empty +Drive and waits
		// for the power switch, so the replacement is to be prepared again with that drive (startedPlusDrive).
		enum class StartAhead : uint8_t { Starting, Formatted, Ready, Failed };
		static StartAhead startAhead(PreparedState& _prepared, uint32_t _frames);
		static PlusDriveImage startedPlusDrive(const PreparedState& _prepared);
		// Requires exclusive access to this Device. A successful exchange leaves the
		// retired Hardware in _prepared so its destruction can happen after the
		// caller releases any process/control lock.
		bool commitPreparedState(PreparedState& _prepared);
		bool commitDeferredStateRestore(PreparedState& _prepared, uint64_t _generation);
		bool rejectDeferredStateRestore(uint64_t _generation, std::string _error);
		ProjectStateRestoreStatus projectStateRestoreStatus() const { return m_restoreStatus; }
		const std::string& projectStateRestoreError() const { return m_restoreError; }
		// Shares the factory flash (two reference counts), the caller copies it off the lock (SharedFactoryFlashSnapshot::copyTo)
		bool captureFactoryFlashCachePersistence(std::string& _filename,
			SharedFactoryFlashSnapshot& _snapshot, std::string& _error);
		static bool materializeFactoryFlashCache(FactoryFlashSnapshot& _snapshot,
			const std::shared_ptr<const PreparationContext>& _context,
			std::string& _error);
		static bool writeFactoryFlashCachePersistence(const std::string& _filename,
			const std::vector<uint8_t>& _cache, std::string& _error);
		uint32_t getChannelCountIn() override;
		uint32_t getChannelCountOut() override;
		// The synchronous scheduler needs no extra host-block MIDI reserve.
		uint32_t getDefaultLatencyBlocks() const override { return 0; }
		// The output queue's cushion, when it is on, delays everything the host hears (mdhostaudioqueue.h)
		uint32_t getInternalLatencyMidiToOutput() const override
		{
			return m_outputCushion ? g_hostAudioOutputCushionFrames : 0;
		}
		uint32_t getInternalLatencyInputToOutput() const override
		{
			return g_hostAudioInputSafetyFrames + getInternalLatencyMidiToOutput();
		}
		bool setDspClockPercent(uint32_t _percent) override;
		uint32_t getDspClockPercent() const override;
		uint64_t getDspClockHz() const override;
		MachineModel getModel() const { return m_model; }
		bool supportsRamRecordingMode() const
		{
			return m_hardware && m_hardware->supportsRamRecordingMode();
		}
		void setRamRecordingMode(RamRecordingMode _mode);
		RamRecordingMode ramRecordingMode() const { return m_ramRecordingMode; }
		// Tester switch for the speed-ups of steps 1 and 2 (Hardware::setSpeedUps; on unless
		// GEARMULATOR_MDMM_SPEEDUPS=0). Kept across project state restores, which replace the Hardware.
		// Requires the owning Plugin device lock.
		void setSpeedUps(bool _on);
		bool speedUps() const { return m_speedUps; }
		// The levers kept off alone while the speed-ups are on (Hardware::setSpeedUpLeversOff, SpeedUpLever bits;
		// GEARMULATOR_MDMM_<lever>=0 at start). Kept across restores like the speed-ups. Same lock.
		void setSpeedUpLeversOff(uint32_t _off);
		uint32_t speedUpLeversOff() const { return m_speedUpLeversOff; }
		// L3's opt-in, off by default (Hardware::setExactEssiTiming; GEARMULATOR_MDMM_EXACT_ESSI=1 starts it on).
		// Kept across restores like the speed-ups. Requires the owning Plugin device lock.
		void setExactEssiTiming(bool _on);
		bool exactEssiTiming() const { return m_exactEssiTiming; }
		uint64_t hardwareEpoch() const { return m_hardwareEpoch; }
		// What a state save of this device depends on besides the patch RAM's bytes (DESIGN-audio-lock.md step 1):
		// equal marks and an equal patch RAM (Hardware::patchRamEquals) give the same save, so a commit that must
		// find the machine unchanged compares these under the lock instead of a whole getState. Same lock.
		struct StateMark
		{
			uint64_t epoch = 0;
			uint64_t generation = 0;
			uint64_t flashWrites = 0;
			ProjectStateRestoreStatus restoreStatus = ProjectStateRestoreStatus::Idle;
			bool restorePending = false;
			bool factoryBaseline = false;
			bool candidate = false;
			bool plusDrive = false;
			uint64_t plusDriveWrites = 0;

			bool operator==(const StateMark& _other) const
			{
				return epoch == _other.epoch && generation == _other.generation && flashWrites == _other.flashWrites
					&& restoreStatus == _other.restoreStatus && restorePending == _other.restorePending
					&& factoryBaseline == _other.factoryBaseline && candidate == _other.candidate
					&& plusDrive == _other.plusDrive && plusDriveWrites == _other.plusDriveWrites;
			}
			bool operator!=(const StateMark& _other) const { return !(*this == _other); }
		};
		StateMark stateMark() const;
		// md::DeviceStateCapture, typed (beginStateCapture's): taken in parts with captureMore, under the same lock
		std::unique_ptr<DeviceStateCapture> beginDeviceStateCapture(synthLib::StateType _type);
		// I-024: this device among every device of the process (a rebooted or reinstalled machine is another one)
		uint64_t deviceId() const { return m_sysexDeviceId; }
		// Install a validated +Drive image into the live machine and into any
		// project-state restore that is still pending, so the pending restore cannot
		// later replace it. Requires the owning Plugin/processor lock.
		bool installPlusDrive(const std::vector<uint8_t>& _data, bool _dirty);
		// All import lifecycle calls require the owning Plugin/processor lock.
		// Payload ownership remains in TurboMidiTransfer; dialogs carry only tickets.
		std::optional<SysexImportTicket> beginUserSysexImport();
		SysexImportStartResult startUserSysexImport(const SysexImportTicket& ticket,
			PreparedMidiSysexTransfer& transfer, bool receiveModeConfirmed);
		bool cancelUserSysexImport(const SysexImportTicket& ticket, std::vector<uint8_t>& retired);
		bool resumeUserSysexImport(const SysexImportTicket& ticket, uint32_t transferId,
			size_t receiveStep, bool receiveModeConfirmed);
		bool retireUserSysexImport(const SysexImportTicket& ticket, std::vector<uint8_t>& retired);
		SysexImportProgress userSysexImportProgress() const;
		void setNativeProgramChangesEnabled(bool _enabled) { m_nativeProgramChangesEnabled = _enabled; }
		bool nativeProgramChangesEnabled() const { return m_nativeProgramChangesEnabled; }
		bool isProjectStateRestorePending() const
		{
			return m_restoreStatus == ProjectStateRestoreStatus::Preparing
				|| m_restoreStatus == ProjectStateRestoreStatus::Initializing
				|| m_restoreStatus == ProjectStateRestoreStatus::Finalizing
				|| m_hardware->isProjectStateRestorePending();
		}
		// Panel interaction remains directed at the audible live machine while a
		// replacement is prepared. It is intentionally ephemeral across the reboot.
		bool sendPanelEvent(uint8_t _command, uint8_t _argument)
		{
			return m_hardware->trySendPanelEvent(_command, _argument);
		}
		PanelInputQueueStatus getPanelInputStatus() const
		{
			return m_hardware->getPanelInputStatus();
		}
		FrontPanel getFrontPanelSnapshot() const { return m_frontPanelPublisher->read(); }
		std::shared_ptr<FrontPanelPublisher> getFrontPanelPublisher() const
		{
			return m_frontPanelPublisher;
		}
		FrontPanelPublishedState getFrontPanelPublishedState() const
		{
			return m_frontPanelPublisher->readPublishedState();
		}
		size_t drainFrontPanelLedTransitions(FrontPanelLedTransition* _output,
			size_t _capacity)
		{
			return m_frontPanelPublisher->drainLedTransitions(_output, _capacity);
		}
		FrontPanelLedTransitionStatus getFrontPanelLedTransitionStatus() const
		{
			return m_frontPanelPublisher->getLedTransitionStatus();
		}
		// Direct access for the in-process editor (option B): the front-panel LCD/LED state
		// and panel-event injection. Only valid for a local (non-bridged) device instance.
		Hardware& getHardware() { return *m_hardware; }
		const Hardware& getHardware() const { return *m_hardware; }

		// Direct sequencer reads and edits in emulated RAM; serviced at the start of every processAudio block. Shared
		// like the front panel publisher, so a UI may keep it past the device.
		const std::shared_ptr<RamBridge>& getRamBridge() const { return m_ramBridge; }

	protected:
		void extraLatencyChanged() override;
		void readMidiOut(std::vector<synthLib::SMidiEvent>& _midiOut) override;
		void processAudio(const synthLib::TAudioInputs& _inputs, const synthLib::TAudioOutputs& _outputs, size_t _samples) override;
		bool sendMidi(const synthLib::SMidiEvent& _ev, std::vector<synthLib::SMidiEvent>& _response) override;

	private:
		friend struct DevicePreparedStateTestAccess;
		friend class DeviceStateCapture;
		// The capture in parts (mdstatecapture.cpp): the Hardware a save reads (a deferred candidate's while one
		// prepares), the capture begun on it, and its next part
		Hardware& stateCaptureHardware();
		void startStateCapture(DeviceStateCapture& _capture);
		bool continueStateCapture(DeviceStateCapture& _capture);
		bool matchesUserSysexImport(const SysexImportTicket& ticket) const;

		class StateTransactionImpl final : public synthLib::Device::StateTransaction
		{
		public:
			bool prepare() override;

		private:
			friend class Device;
			StateTransactionImpl(std::shared_ptr<const PreparationContext> _context,
				std::shared_ptr<const std::vector<uint8_t>> _state,
				synthLib::StateType _type,
				SharedFactoryFlashSnapshot _factoryFlash, uint64_t _generation,
				std::unique_ptr<PreparedState> _displaced,
				std::shared_ptr<const std::vector<uint8_t>> _retiredState)
				: m_context(std::move(_context)), m_state(std::move(_state)), m_type(_type)
				, m_factoryFlash(std::move(_factoryFlash))
				, m_generation(_generation), m_displaced(std::move(_displaced))
				, m_retiredState(std::move(_retiredState))
			{
			}

			std::shared_ptr<const PreparationContext> m_context;
			std::shared_ptr<const std::vector<uint8_t>> m_state;
			synthLib::StateType m_type;
			// Shared under the device lock, copied in prepare() off it (the copy was 8 MiB under the lock, CI.md)
			SharedFactoryFlashSnapshot m_factoryFlash;
			uint64_t m_generation;
			std::unique_ptr<PreparedState> m_displaced;
			// The project payload this load replaced as the requested one, freed with the transaction off the lock
			std::shared_ptr<const std::vector<uint8_t>> m_retiredState;
			std::unique_ptr<PreparedState> m_prepared;
			std::string m_error;
			// Disposed with the transaction outside the realtime device lock.
			std::vector<uint8_t> m_retiredSysex;
		};

		void clearProjectStateRestore();
		void failProjectStateRestore(std::string _error);

		const MachineModel m_model;
		std::shared_ptr<FrontPanelPublisher> m_frontPanelPublisher;
		std::shared_ptr<const PreparationContext> m_preparationContext;
		std::unique_ptr<Hardware> m_hardware;
		std::unique_ptr<PreparedState> m_deferredPreparedState;
		std::shared_ptr<const std::vector<uint8_t>> m_requestedState;
		synthLib::StateType m_requestedStateType = synthLib::StateTypeGlobal;
		ProjectStateRestoreStatus m_restoreStatus = ProjectStateRestoreStatus::Idle;
		std::string m_restoreError;
		bool m_nativeProgramChangesEnabled = true;
		RamRecordingMode m_ramRecordingMode = RamRecordingMode::Original;
		bool m_speedUps = true;
		uint32_t m_speedUpLeversOff = 0;
		bool m_exactEssiTiming = false;
		const bool m_outputCushion = outputCushionFromEnvironment();	// as every Hardware of this session has it
		std::string m_mdFlashCacheFilename;
		uint64_t m_hardwareEpoch = 0;
		const uint64_t m_sysexDeviceId;
		SysexImportTicket m_sysexTicket;
		bool m_sysexStarted = false;
		bool m_sysexPendingCancelled = false;
		uint64_t m_deferredStateGeneration = 0;
		std::shared_ptr<RamBridge> m_ramBridge = std::make_shared<RamBridge>(m_model);
	};
}
