#include "mddevice.h"

#include "mdfirmware.h"
#include "mdsequencerstate.h"
#include "mdstate.h"
#include "mdstatecapture.h"
#include "mdromloader.h"
#include "mdtypes.h"

#include "baseLib/filesystem.h"
#include "synthLib/realtimeInstrumentation.h"

#include <atomic>
#include <cstdio>
#include <utility>

namespace
{
	std::atomic<uint64_t> g_sysexDeviceIds{0};
	std::vector<uint8_t> loadInitialPatchRam(const synthLib::DeviceCreateParams& _params,
		const md::MachineModel _model, const std::vector<uint8_t>& _initialPatchRam)
	{
		if(!_initialPatchRam.empty())
			return _initialPatchRam;
		if(_model != md::MachineModel::Monomachine || _params.homePath.empty())
			return {};

		const auto filename = baseLib::filesystem::validatePath(_params.homePath)
			+ "nvram/mm-factory-live3-be.bin";
		std::vector<uint8_t> data;
		if(!baseLib::filesystem::readFile(data, filename))
			return {};

		if(data.size() != md::g_patchRamStateSize)
		{
			std::fprintf(stderr,
				"[MM] ignoring factory patch RAM with unexpected size: %s (%zu bytes, expected %u)\n",
				filename.c_str(), data.size(), md::g_patchRamStateSize);
			return {};
		}

		std::fprintf(stderr, "[MM] factory patch RAM discovered at %s (%zu bytes)\n",
			filename.c_str(), data.size());
		return data;
	}

	// Each firmware initializes the UW flash itself and keeps a cache of its own
	std::string mdFlashCacheFilename(const std::string& _homePath, const md::Firmware _firmware)
	{
		if(md::modelOf(_firmware) != md::MachineModel::Machinedrum || _homePath.empty())
			return {};
		return baseLib::filesystem::validatePath(_homePath) + (_firmware == md::Firmware::MdX14
			? "nvram/md-uw-x14-factory-v2.cache" : "nvram/md-uw-1.63-factory-v2.cache");
	}

	struct InitialMdFlash
	{
		std::vector<uint8_t> flash;
		std::vector<uint8_t> cache;
	};

	InitialMdFlash loadInitialMdFlash(
		const synthLib::DeviceCreateParams& _params, const md::MachineModel _model)
	{
		if(_model != md::MachineModel::Machinedrum || _params.homePath.empty())
			return {};

		md::Rom rom;
		if(!_params.romData.empty())
		{
			md::Rom supplied(_params.romData, _params.romName);
			if(supplied.isValid() && md::RomLoader::isRomForModel(
				supplied.data(), _model))
				rom = std::move(supplied);
		}
		if(!rom.isValid())
			rom = md::RomLoader::findROM(_model);

		const auto filename = mdFlashCacheFilename(_params.homePath, md::identifyFirmware(rom.data()));
		std::vector<uint8_t> cache;
		if(!baseLib::filesystem::readFile(cache, filename))
			return {};

		InitialMdFlash result;
		if(!rom.isValid()
			|| !md::decodeFactoryFlashCache(result.flash, cache, rom.data()))
		{
			std::fprintf(stderr,
				"[MD] ignoring invalid or ROM-mismatched UW factory cache: %s\n",
				filename.c_str());
			return {};
		}
		result.cache = std::move(cache);
		return result;
	}

	InitialMdFlash loadInitialMdFlash(const md::Rom& _rom,
		const std::string& _filename)
	{
		InitialMdFlash result;
		if(!_rom.isValid() || _filename.empty()
			|| !baseLib::filesystem::readFile(result.cache, _filename)
			|| !md::decodeFactoryFlashCache(result.flash, result.cache, _rom.data()))
			return {};
		return result;
	}

	md::Rom loadStateRom(const std::vector<uint8_t>& _romData,
		const std::string& _romName,
		const md::MachineModel _model)
	{
		if(!_romData.empty())
		{
			md::Rom rom(_romData, _romName);
			if(rom.isValid() && md::RomLoader::isRomForModel(rom.data(), _model))
				return rom;
		}
		return md::RomLoader::findROM(_model);
	}
}

namespace md
{
	Device::Device(const synthLib::DeviceCreateParams& _params,
		const std::vector<uint8_t>& _initialPatchRam)
		: synthLib::Device(_params)
		, m_model(machineModelFromDeviceCustomData(_params.customData))
		, m_frontPanelPublisher(std::make_shared<FrontPanelPublisher>())
		, m_preparationContext(new PreparationContext(_params, m_model))
		, m_sysexDeviceId(g_sysexDeviceIds.fetch_add(1, std::memory_order_relaxed) + 1)
	{
		auto initialFlash = loadInitialMdFlash(_params, m_model);
		m_hardware = std::make_unique<Hardware>(_params.romData, _params.romName, m_model,
			loadInitialPatchRam(_params, m_model, _initialPatchRam), m_frontPanelPublisher,
			initialFlash.flash, initialFlash.cache);
		m_mdFlashCacheFilename = mdFlashCacheFilename(_params.homePath, m_hardware->firmware());
		m_speedUps = m_hardware->speedUps();
		m_speedUpLeversOff = m_hardware->speedUpLeversOff();
		m_exactEssiTiming = m_hardware->exactEssiTiming();
	}

	bool Device::captureFactoryFlashCachePersistence(std::string& _filename,
		SharedFactoryFlashSnapshot& _snapshot, std::string& _error)
	{
		_error.clear();
		_filename.clear();
		_snapshot = {};
		if(m_mdFlashCacheFilename.empty() || !m_hardware)
		{
			_error = "factory cache has no writable destination";
			return false;
		}
		if(!m_hardware->factoryFlashCacheReady())
		{
			_error = "factory cache is not ready";
			return false;
		}
		if(!m_hardware->shareFactoryFlashSnapshot(_snapshot))
		{
			_error = "validated factory cache could not be captured";
			return false;
		}
		_filename = m_mdFlashCacheFilename;
		return true;
	}

	bool Device::materializeFactoryFlashCache(FactoryFlashSnapshot& _snapshot,
		const std::shared_ptr<const PreparationContext>& _context,
		std::string& _error)
	{
		_error.clear();
		if(!_snapshot.cache.empty() || _snapshot.baseline.empty())
			return true;
		if(!_context)
		{
			_error = "factory cache has no preparation context";
			return false;
		}
		auto rom = loadStateRom(_context->m_romData, _context->m_romName,
			_context->m_model);
		if(!rom.isValid() || !encodeFactoryFlashCache(_snapshot.cache,
			_snapshot.baseline, rom.data()))
		{
			_error = "validated factory cache could not be encoded";
			return false;
		}
		_snapshot.baseline.clear();
		return true;
	}

	bool Device::writeFactoryFlashCachePersistence(const std::string& _filename,
		const std::vector<uint8_t>& _cache, std::string& _error)
	{
		_error.clear();
		if(_filename.empty() || _cache.empty())
		{
			_error = "factory cache persistence data is incomplete";
			return false;
		}

		// Project activity can never update a valid cache. Invalid or ROM-mismatched
		// data is replaced atomically so one damaged cache cannot poison every boot.
		// This method performs only filesystem work and is called outside the device
		// lock by the processor's first-run service.
		std::vector<uint8_t> existing;
		const bool exists = baseLib::filesystem::readFile(existing, _filename);
		if(exists && existing == _cache)
			return true;
		baseLib::filesystem::createDirectory(
			baseLib::filesystem::getPath(_filename));
		const bool written = exists
			? baseLib::filesystem::writeFileAtomic(_filename, _cache)
			: baseLib::filesystem::writeFileExclusive(_filename, _cache);
		if(written)
		{
			std::fprintf(stderr, "[MD] stored UW factory cache: %s\n",
				_filename.c_str());
			return true;
		}
		// A concurrent first-run instance may have won the exclusive create.
		existing.clear();
		if(baseLib::filesystem::readFile(existing, _filename) && existing == _cache)
			return true;
		_error = "could not store UW factory cache at " + _filename;
		return false;
	}

	float Device::getSamplerate() const
	{
		return g_samplerate;
	}

	bool Device::isValid() const
	{
		return m_hardware->isValid();
	}

	bool Device::getState(std::vector<uint8_t>& _state, synthLib::StateType _type)
	{
		auto capture = beginStateCapture(_type);
		if(!capture)
			return false;
		while(capture->captureMore())
		{
		}
		return capture->encode(_state);
	}

	bool Device::setState(const std::vector<uint8_t>& _state, synthLib::StateType _type)
	{
		auto transaction = beginStateTransaction(
			std::make_shared<const std::vector<uint8_t>>(_state), _type);
		if(!transaction)
			return false;
		const auto preparationSucceeded = transaction->prepare();
		return finishStateTransaction(*transaction) && preparationSucceeded;
	}

	bool Device::StateTransactionImpl::prepare()
	{
		// Release an interrupted candidate before constructing the replacement. Both
		// operations can tear down or create a complete emulated machine.
		m_displaced.reset();
		// The factory flash's bytes as beginStateTransaction shared them (immutable), copied here off the device lock
		FactoryFlashSnapshot factoryFlash;
		m_factoryFlash.copyTo(factoryFlash);
		m_prepared = m_state
			? Device::prepareState(m_context, *m_state, m_type,
				factoryFlash, &m_error) : nullptr;
		if(!m_state)
			m_error = "The project state payload is missing.";
		return m_prepared != nullptr;
	}

	std::unique_ptr<synthLib::Device::StateTransaction> Device::beginStateTransaction(
		std::shared_ptr<const std::vector<uint8_t>> _state,
		const synthLib::StateType _type)
	{
		// An empty payload is what the no-ROM stand-in leaves behind: synthLib::Plugin puts its
		// version/type header on a state even when the device has none to give, and hands it to the
		// machine that replaces the stand-in. There is nothing to restore, and nothing failed.
		if(!_state || _state->empty())
			return {};
		// Under the Plugin device lock: the factory flash is shared here and copied in prepare(), and what this load
		// displaces (a deferred candidate, the requested payload) is released with the transaction, both off the lock
		SharedFactoryFlashSnapshot factoryFlash;
		if(m_model == MachineModel::Machinedrum)
			(void)m_hardware->shareFactoryFlashSnapshot(factoryFlash);
		auto displaced = std::move(m_deferredPreparedState);
		++m_deferredStateGeneration;
		auto retiredState = std::exchange(m_requestedState, _state);
		m_requestedStateType = _type;
		m_restoreStatus = ProjectStateRestoreStatus::Preparing;
		m_restoreError.clear();
		auto transaction = std::unique_ptr<StateTransactionImpl>(
			new StateTransactionImpl(m_preparationContext, std::move(_state), _type,
				std::move(factoryFlash), m_deferredStateGeneration,
				std::move(displaced), std::move(retiredState)));
		// A state-load attempt invalidates confirmations and interrupts an import,
		// even if preparing that state later fails. Never continue writing an old
		// file into a newly selected project. The UART cancellation drains normally.
		(void)m_hardware->cancelMidiSysexTransfer(transaction->m_retiredSysex);
		return transaction;
	}

	bool Device::finishStateTransaction(synthLib::Device::StateTransaction& _transaction)
	{
		auto* const transaction = dynamic_cast<StateTransactionImpl*>(&_transaction);
		if(!transaction || transaction->m_context != m_preparationContext
			|| transaction->m_generation != m_deferredStateGeneration)
			return false;
		if(!transaction->m_prepared)
		{
			failProjectStateRestore(transaction->m_error.empty()
				? "The project state could not be prepared."
				: transaction->m_error);
			return false;
		}
		transaction->m_prepared->m_hardware->requestRamRecordingMode(m_ramRecordingMode);
		transaction->m_prepared->m_hardware->setSpeedUps(m_speedUps);
		transaction->m_prepared->m_hardware->setSpeedUpLeversOff(m_speedUpLeversOff);
		transaction->m_prepared->m_hardware->setExactEssiTiming(m_exactEssiTiming);
		if(transaction->m_prepared->m_hardware->isProjectStateRestorePending())
		{
			m_deferredPreparedState = std::move(transaction->m_prepared);
			m_restoreStatus = ProjectStateRestoreStatus::Initializing;
			return true;
		}
		if(!commitPreparedState(*transaction->m_prepared))
		{
			failProjectStateRestore("The prepared project state could not be committed.");
			return false;
		}
		clearProjectStateRestore();
		return true;
	}

	std::unique_ptr<Device::PreparedState> Device::takeFinishedDeferredState(
		uint64_t& _generation)
	{
		if(!isDeferredStateFinished())
			return {};
		_generation = m_deferredStateGeneration;
		m_restoreStatus = ProjectStateRestoreStatus::Finalizing;
		return std::move(m_deferredPreparedState);
	}

	std::unique_ptr<Device::PreparedState> Device::makeDeferredStateReboot(
		const PreparedState& _validated)
	{
		if(!_validated.m_context || !_validated.m_hardware
			|| !_validated.m_hardware->isValid()
			|| _validated.m_hardware->isProjectStateRestorePending())
			return {};
		const auto cache = _validated.m_hardware->copyFactoryFlashCache();
		if(cache.empty())
			return {};
		auto replacement = std::make_unique<Hardware>(
			_validated.m_context->m_romData, _validated.m_context->m_romName,
			_validated.m_context->m_model, _validated.m_hardware->copyPatchRam(),
			std::shared_ptr<FrontPanelPublisher>{},
			_validated.m_hardware->copyFlashData(), cache);
		if(!replacement->isValid())
			return {};
		// The validated candidate held the project +Drive disconnected during its
		// first-run initialization, so these are still the project's bytes.
		if(_validated.m_containsPlusDrive
			&& !replacement->installPlusDrive(_validated.m_hardware->copyPlusDriveData()))
			return {};
		return std::unique_ptr<PreparedState>(new PreparedState(
			_validated.m_context, std::move(replacement), true,
			_validated.m_containsPlusDrive));
	}

	std::unique_ptr<Device::PreparedState> Device::prepareState(
		std::shared_ptr<const PreparationContext> _context,
		const std::vector<uint8_t>& _state, const synthLib::StateType _type,
		const FactoryFlashSnapshot& _factoryFlash, std::string* const _error)
	{
		const auto fail = [_error](const char* const _message)
		{
			if(_error)
				*_error = _message;
			return std::unique_ptr<PreparedState>{};
		};
		if(_error)
			_error->clear();
		if(!_context)
			return fail("The project state has no preparation context.");

		std::vector<uint8_t> patchRam;
		std::vector<uint8_t> initialFlash;
		bool containsFlash = false;
		if(_context->m_model == MachineModel::Monomachine)
		{
			DecodedState decoded;
			if(!decodeState(decoded, _state, {}, _context->m_model, _type))
				return fail("The Monomachine project payload is invalid or incompatible.");
			patchRam = std::move(decoded.patchRam);
			initialFlash = std::move(decoded.userFlash);
			containsFlash = decoded.containsFlash;
		}
		else
		{
			auto stateRom = loadStateRom(_context->m_romData, _context->m_romName,
				_context->m_model);
			if(!stateRom.isValid())
				return fail("The Machinedrum firmware needed to restore this project is unavailable or invalid.");
			DecodedState decoded;
			if(!decodeState(decoded, _state, stateRom.data(), _context->m_model, _type))
				return fail("The Machinedrum project payload is corrupt, incompatible, or belongs to different firmware.");
			patchRam = std::move(decoded.patchRam);
			containsFlash = decoded.containsFlash;
			// B-054: the firmware's own sectors come from the ROM, whatever the project holds there.
			if(containsFlash)
				if(const auto n = restoreFirmwareSectors(decoded.flashOverlay, stateRom.data()))
					std::fprintf(stderr, "[MD] the project's flash image had %zu damaged firmware sector(s): restored from the ROM\n", n);
			const bool containsPlusDrive = decoded.containsPlusDrive;
			auto factory = loadInitialMdFlash(stateRom,
				mdFlashCacheFilename(_context->m_homePath, identifyFirmware(stateRom.data())));
			if(factory.cache.empty() && !_factoryFlash.cache.empty())
			{
				if(!decodeFactoryFlashCache(factory.flash, _factoryFlash.cache,
					stateRom.data()))
					return fail("The captured Machinedrum factory-flash cache is invalid for this firmware.");
				factory.cache = _factoryFlash.cache;
			}
			else if(factory.cache.empty() && !_factoryFlash.baseline.empty())
			{
				factory.flash = _factoryFlash.baseline;
				if(!encodeFactoryFlashCache(factory.cache, factory.flash,
					stateRom.data()))
					return fail("The Machinedrum factory-flash baseline could not be prepared.");
			}
			FlashSectorOverlay pending;
			if(containsFlash)
			{
				if(!factory.flash.empty())
				{
					if(!applyFlashOverlay(initialFlash, decoded.flashOverlay,
						factory.flash, stateRom.data()))
						return fail("The project sample-flash overlay does not match the Machinedrum factory baseline.");
				}
				else if(decoded.flashOverlay.sectors.size()
					== g_romSize / g_uwFlashSectorSize)
				{
					// A complete overlay is baseline-independent. Materialize it before
					// the replacement starts so firmware boots from one coherent project.
					if(!applyFlashOverlay(initialFlash, decoded.flashOverlay,
						stateRom.data(), stateRom.data()))
						return fail("The complete project sample-flash image could not be materialized.");
				}
				else
					pending = std::move(decoded.flashOverlay);
			}
			else if(!factory.flash.empty())
				initialFlash = factory.flash;

			auto replacement = std::make_unique<Hardware>(
				_context->m_romData, _context->m_romName, _context->m_model, patchRam,
				std::shared_ptr<FrontPanelPublisher>{},
				initialFlash, factory.cache, pending);
			if(!replacement->isValid())
				return fail("The replacement Machinedrum machine rejected the restored firmware or memory image.");
			// The replacement has not executed yet, so the +Drive is present from the
			// first firmware instruction. A deferred first-run candidate keeps it
			// disconnected until the validated cold reboot.
			if(containsPlusDrive && !replacement->installPlusDrive(decoded.plusDrive))
				return fail("The project +Drive image could not be installed.");
			return std::unique_ptr<PreparedState>(
				new PreparedState(std::move(_context), std::move(replacement),
					containsFlash, containsPlusDrive));
		}

		auto replacement = std::make_unique<Hardware>(
			_context->m_romData, _context->m_romName, _context->m_model, patchRam,
			std::shared_ptr<FrontPanelPublisher>{}, std::vector<uint8_t>{},
			std::vector<uint8_t>{}, FlashSectorOverlay{}, initialFlash);
		if(!replacement->isValid())
			return fail("The replacement Monomachine rejected the restored firmware or memory image.");
		return std::unique_ptr<PreparedState>(
			new PreparedState(std::move(_context), std::move(replacement),
				containsFlash, false));
	}

	Device::StartAhead Device::startAhead(PreparedState& _prepared, const uint32_t _frames)
	{
		constexpr uint32_t slice = 128;
		// The longest start seen takes 14 s; the format of an empty +Drive comes on top
		constexpr uint64_t limit = uint64_t{g_samplerate} * 90;
		constexpr uint64_t settle = g_samplerate / 2;	// the main screen is drawn, the panel's keys are taken
		if(_prepared.m_committed || !_prepared.m_hardware || !_prepared.m_hardware->isValid()
			|| !isLikeMdOs163(_prepared.m_hardware->firmware()))
			return StartAhead::Failed;
		auto& hw = *_prepared.m_hardware;
		for(uint32_t done = 0; done < _frames; done += slice)
		{
			hw.advance(slice);
			_prepared.m_startFrames += slice;
			if(hw.isPlusDriveFormatRebootPending())
				return StartAhead::Formatted;
			if(!_prepared.m_mainScreenAt && hw.isFirmwareMidiReady()
				&& BootAnimation::isMainScreen(hw.getUC().read8(BootAnimation::g_mainScreenAddress)))
				_prepared.m_mainScreenAt = _prepared.m_startFrames;
			if(_prepared.m_mainScreenAt && _prepared.m_startFrames - _prepared.m_mainScreenAt >= settle)
			{
				hw.setStartedAhead();
				return StartAhead::Ready;
			}
		}
		return hw.schedulerStalled() || _prepared.m_startFrames >= limit ? StartAhead::Failed : StartAhead::Starting;
	}

	PlusDriveImage Device::startedPlusDrive(const PreparedState& _prepared)
	{
		return _prepared.m_hardware ? _prepared.m_hardware->plusDriveImage() : PlusDriveImage{};
	}

	bool Device::commitPreparedState(PreparedState& _prepared)
	{
		if(_prepared.m_committed || _prepared.m_context != m_preparationContext
			|| !_prepared.m_hardware
			|| !_prepared.m_hardware->isValid())
			return false;

		const auto clockPercent = getDspClockPercent();
		_prepared.m_hardware->requestRamRecordingMode(m_ramRecordingMode);
		_prepared.m_hardware->setSpeedUps(m_speedUps);
		_prepared.m_hardware->setSpeedUpLeversOff(m_speedUpLeversOff);
		_prepared.m_hardware->setExactEssiTiming(m_exactEssiTiming);
		_prepared.m_hardware->getDspMixer().getPeriph().getEssiClock()
			.setSpeedPercent(clockPercent);
		if(m_model == MachineModel::Machinedrum && !_prepared.m_containsFlash)
		{
			// Patch-only and legacy states preserve the current sample flash. Both
			// machines are stopped under the outer Device lock, so exchange ownership
			// of the multi-megabyte backing stores and factory-capture progress in O(1).
			if(!_prepared.m_hardware->exchangePersistentFlashState(*m_hardware))
				return false;
			// A patch-only state likewise keeps the live +Drive. Complete UW states
			// without a +Drive describe a machine with no drive connected, so the
			// previous project's drive is never inherited.
			if(!_prepared.m_containsPlusDrive)
				_prepared.m_hardware->exchangePlusDriveState(*m_hardware);
		}

		m_frontPanelPublisher->reset();
		_prepared.m_hardware->setFrontPanelPublisher(m_frontPanelPublisher);
		m_hardware.swap(_prepared.m_hardware);
		++m_hardwareEpoch;
		_prepared.m_committed = true;
		return true;
	}

	bool Device::installPlusDrive(const std::vector<uint8_t>& _data, const bool _dirty)
	{
		if(m_model != MachineModel::Machinedrum || !m_hardware
			|| !m_hardware->installPlusDrive(_data, _dirty))
			return false;
		if(m_deferredPreparedState && m_deferredPreparedState->m_hardware
			&& m_deferredPreparedState->m_hardware->installPlusDrive(_data, _dirty))
			m_deferredPreparedState->m_containsPlusDrive = true;
		if(m_requestedState)
		{
			// Autosave during a pending restore returns the requested bytes. Keep
			// them coherent with the drive that the restore will finally expose.
			auto requested = *m_requestedState;
			if(replacePlusDriveState(requested, _data))
				m_requestedState = std::make_shared<const std::vector<uint8_t>>(
					std::move(requested));
		}
		return true;
	}

	void Device::setRamRecordingMode(const RamRecordingMode _mode)
	{
		m_ramRecordingMode = m_model == MachineModel::Machinedrum
			? _mode : RamRecordingMode::Original;
		if(m_hardware)
			m_hardware->requestRamRecordingMode(m_ramRecordingMode);
		if(m_deferredPreparedState && m_deferredPreparedState->m_hardware)
			m_deferredPreparedState->m_hardware->requestRamRecordingMode(m_ramRecordingMode);
	}

	void Device::setExactEssiTiming(const bool _on)
	{
		m_exactEssiTiming = _on;
		if(m_hardware)
			m_hardware->setExactEssiTiming(_on);
		if(m_deferredPreparedState && m_deferredPreparedState->m_hardware)
			m_deferredPreparedState->m_hardware->setExactEssiTiming(_on);
	}

	void Device::setSpeedUps(const bool _on)
	{
		m_speedUps = _on;
		if(m_hardware)
			m_hardware->setSpeedUps(_on);
		if(m_deferredPreparedState && m_deferredPreparedState->m_hardware)
			m_deferredPreparedState->m_hardware->setSpeedUps(_on);
	}

	void Device::setSpeedUpLeversOff(const uint32_t _off)
	{
		m_speedUpLeversOff = _off & g_allSpeedUpLevers;
		if(m_hardware)
			m_hardware->setSpeedUpLeversOff(m_speedUpLeversOff);
		if(m_deferredPreparedState && m_deferredPreparedState->m_hardware)
			m_deferredPreparedState->m_hardware->setSpeedUpLeversOff(m_speedUpLeversOff);
	}

	bool Device::commitDeferredStateRestore(PreparedState& _prepared,
		const uint64_t _generation)
	{
		if(_generation != m_deferredStateGeneration
			|| m_restoreStatus != ProjectStateRestoreStatus::Finalizing)
			return false;
		if(!commitPreparedState(_prepared))
		{
			failProjectStateRestore("The validated project state could not be committed.");
			return false;
		}
		clearProjectStateRestore();
		return true;
	}

	bool Device::rejectDeferredStateRestore(const uint64_t _generation,
		std::string _error)
	{
		if(_generation != m_deferredStateGeneration
			|| m_restoreStatus != ProjectStateRestoreStatus::Finalizing)
			return false;
		failProjectStateRestore(std::move(_error));
		return true;
	}

	void Device::clearProjectStateRestore()
	{
		m_deferredPreparedState.reset();
		m_requestedState.reset();
		m_restoreStatus = ProjectStateRestoreStatus::Idle;
		m_restoreError.clear();
	}

	void Device::failProjectStateRestore(std::string _error)
	{
		m_deferredPreparedState.reset();
		m_requestedState.reset();
		m_restoreStatus = ProjectStateRestoreStatus::Failed;
		m_restoreError = std::move(_error);
	}

	bool Device::matchesUserSysexImport(const SysexImportTicket& ticket) const
	{
		return ticket.request && ticket == m_sysexTicket && ticket.device == m_sysexDeviceId
			&& ticket.hardware == m_hardwareEpoch && ticket.restore == m_deferredStateGeneration;
	}

	std::optional<SysexImportTicket> Device::beginUserSysexImport()
	{
		if(isProjectStateRestorePending() || m_hardware->isMidiSysexTransferActive()) return {};
		m_sysexTicket = {m_sysexDeviceId, m_hardwareEpoch, m_deferredStateGeneration, m_sysexTicket.request + 1};
		m_sysexStarted = m_sysexPendingCancelled = false;
		return m_sysexTicket;
	}

	SysexImportStartResult Device::startUserSysexImport(const SysexImportTicket& ticket,
		PreparedMidiSysexTransfer& transfer, bool receiveModeConfirmed)
	{
		using Result = SysexImportStartResult;
		if(!matchesUserSysexImport(ticket) || m_sysexStarted || m_sysexPendingCancelled) return Result::StaleRequest;
		if(transfer.model() != m_model) return Result::WrongModel;
		if(isProjectStateRestorePending()) return Result::Restoring;
		if(!isValid() || !m_hardware->isFirmwareMidiReady()) return Result::NotReady;
		if(m_hardware->isFactoryFlashInitializationExpected()) return Result::Initializing;
		if(!receiveModeConfirmed && (m_model == MachineModel::Monomachine
			|| transfer.contains(MidiSysexMessageKind::SdsHeader))) return Result::ConfirmationRequired;
		if(!m_hardware->startMidiSysexTransfer(transfer)) return Result::Busy;
		m_sysexStarted = true;
		return Result::Started;
	}

	bool Device::cancelUserSysexImport(const SysexImportTicket& ticket, std::vector<uint8_t>& retired)
	{
		if(!matchesUserSysexImport(ticket) || m_sysexPendingCancelled) return false;
		if(!m_sysexStarted) { m_sysexPendingCancelled = true; return true; }
		return m_hardware->cancelMidiSysexTransfer(retired);
	}

	bool Device::resumeUserSysexImport(const SysexImportTicket& ticket, uint32_t transferId,
		size_t receiveStep, bool receiveModeConfirmed)
	{
		return matchesUserSysexImport(ticket) && m_sysexStarted && receiveModeConfirmed
			&& !isProjectStateRestorePending() && m_hardware->isFirmwareMidiReady()
			&& m_hardware->resumeMidiSysexReceiveMode(transferId, receiveStep);
	}

	bool Device::retireUserSysexImport(const SysexImportTicket& ticket, std::vector<uint8_t>& retired)
	{
		return matchesUserSysexImport(ticket) && m_sysexStarted
			&& m_hardware->retireMidiSysexTransferPayload(retired);
	}

	SysexImportProgress Device::userSysexImportProgress() const
	{
		SysexImportProgress result;
		result.ticket = m_sysexTicket;
		if(!m_sysexTicket.request) return result;
		if(!matchesUserSysexImport(m_sysexTicket))
		{
			result.stage = SysexImportStage::Invalidated;
			return result;
		}
		if(!m_sysexStarted)
		{
			result.stage = m_sysexPendingCancelled ? SysexImportStage::Cancelled : SysexImportStage::Preparing;
			return result;
		}
		static_cast<MidiSysexTransferProgress&>(result) = m_hardware->getMidiSysexTransferProgress();
		switch(result.state)
		{
		case MidiSysexTransferState::Complete: result.stage = SysexImportStage::DeliveredUnverified; break;
		case MidiSysexTransferState::Cancelled: result.stage = SysexImportStage::Cancelled; break;
		case MidiSysexTransferState::Failed: result.stage = SysexImportStage::Failed; break;
		case MidiSysexTransferState::WaitingForReceiveMode: result.stage = SysexImportStage::AwaitingReceiveMode; break;
		default: result.stage = SysexImportStage::Transferring; break;
		}
		return result;
	}

	uint32_t Device::getChannelCountIn()
	{
		return 2;
	}

	uint32_t Device::getChannelCountOut()
	{
		return 6;
	}

	bool Device::setDspClockPercent(const uint32_t _percent)
	{
		return m_hardware->getDspMixer().getPeriph().getEssiClock().setSpeedPercent(_percent);
	}

	uint32_t Device::getDspClockPercent() const
	{
		return m_hardware->getDspMixer().getPeriph().getEssiClock().getSpeedPercent();
	}

	uint64_t Device::getDspClockHz() const
	{
		return m_hardware->getDspMixer().getPeriph().getEssiClock().getSpeedInHz();
	}

	void Device::readMidiOut(std::vector<synthLib::SMidiEvent>& _midiOut)
	{
		m_hardware->readMidiOut(_midiOut);
	}

	void Device::processAudio(const synthLib::TAudioInputs& _inputs, const synthLib::TAudioOutputs& _outputs, const size_t _samples)
	{
		{
			// Apply queued RAM edits between machine slices, never while the firmware runs. Edits wait while the
			// firmware boots or a project state restore is pending, and are refused on any image but the mapped one.
			MicrocontrollerRamBridgeMemory memory(m_hardware->getUC());
			m_ramBridge->service(memory, m_hardware->firmwareFingerprint(),
				m_hardware->isFirmwareMidiReady() && !m_hardware->isProjectStateRestorePending());
		}
		m_hardware->processAudio(_inputs, _outputs,
			static_cast<uint32_t>(_samples), getExtraLatencySamples());
		if(m_deferredPreparedState && m_deferredPreparedState->m_hardware
			&& m_deferredPreparedState->m_hardware->isProjectStateRestorePending())
		{
			synthLib::RealtimeInstrumentation::DeferredCandidateScope instrumentation(
				static_cast<uint32_t>(_samples));
			m_deferredPreparedState->m_hardware->advance(
				static_cast<uint32_t>(_samples));
		}
	}

	void Device::extraLatencyChanged()
	{
		m_hardware->retimeMidi(getExtraLatencySamples());
	}

	bool Device::sendMidi(const synthLib::SMidiEvent& _ev, std::vector<synthLib::SMidiEvent>& _response)
	{
		if(_ev.sysex.empty())
		{
			const auto status = static_cast<uint8_t>(_ev.a & 0xf0);

			// Native Program Change selects a firmware pattern independently of the
			// host's preset list. Forward it by default so firmware can apply its own
			// receive-enable/channel settings. Embedders may explicitly opt out.
			if(m_model != MachineModel::Monomachine
				&& status == synthLib::M_PROGRAMCHANGE
				&& !m_nativeProgramChangesEnabled)
				return true;
		}

		return m_hardware->scheduleMidi(_ev, getExtraLatencySamples());
	}
}
