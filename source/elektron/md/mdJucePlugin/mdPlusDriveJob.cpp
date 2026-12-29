#include "mdPlusDriveJob.h"

#include "mdLiveState.h"

#include "mdLib/mddeskdevice.h"
#include "mdLib/mdstatecapture.h"

#include <chrono>
#include <utility>

namespace mdJucePlugin
{
	namespace
	{
		constexpr auto g_unreadable = "The Machinedrum's memory could not be read. Nothing was changed.";

		bool isPlaying(const md::Device& _device)
		{
			const auto* const desk = dynamic_cast<const md::DeskDevice*>(&_device);
			const auto* const telemetry = desk ? desk->sequencerTelemetryPtr() : nullptr;
			return telemetry && telemetry->playing.load(std::memory_order_relaxed) == 1;
		}
	}

	PlusDriveJob::PlusDriveJob(synthLib::Plugin& _plugin, PlusDriveChange _change)
		: m_plugin(_plugin)
		, m_kind(_change.kind)
		, m_done(_change.done)
		, m_change(std::move(_change))
		, m_thread([this] { run(); })
	{
	}

	PlusDriveJob::~PlusDriveJob()
	{
		m_stop = true;
		if(m_thread.joinable())
			m_thread.join();
	}

	bool PlusDriveJob::pause(const int _ms) const
	{
		for(int waited = 0; waited < _ms && !m_stop; waited += 20)
			std::this_thread::sleep_for(std::chrono::milliseconds(20));
		return !m_stop;
	}

	void PlusDriveJob::run()
	{
		// Each round starts a machine. One round is enough, two for an empty drive (the firmware formats it first), more
		// only while somebody edits.
		constexpr int rounds = 24;
		for(int i = 0; i < rounds && !m_stop; ++i)
			if(attempt() == Attempt::Finished)
				return;
		if(!m_stop)
			(void)fail("The Machinedrum's memory kept changing, so nothing was changed. Try again.");
	}

	PlusDriveJob::Attempt PlusDriveJob::fail(std::string _error)
	{
		m_error = std::move(_error);
		m_phase.store(Phase::Failed, std::memory_order_release);
		return Attempt::Finished;
	}

	bool PlusDriveJob::applyTo(md::DeviceStateCapture& _capture, std::string& _error) const
	{
		using Kind = PlusDriveChange::Kind;
		if(m_change.kind == Kind::Create || m_change.kind == Kind::Install)
			_capture.plusDrive = m_change.image;
		else if(m_change.kind == Kind::Remove)
			_capture.plusDrive.reset();
		else if(!_capture.plusDrive)
		{
			_error = "This project has no +Drive.";
			return false;
		}
		if(m_change.kind != Kind::Load && m_change.kind != Kind::LoadBank)
			return true;
		auto memory = m_change.kind == Kind::Load
			? md::plusDriveSlots::load(*_capture.plusDrive, m_change.slot, _capture.patchRam)
			: md::plusDriveSlots::loadBank(*_capture.plusDrive, m_change.slot, _capture.patchRam);
		if(!memory)
		{
			_error = "This slot is empty. Nothing was changed.";
			return false;
		}
		_capture.patchRam = std::move(*memory);
		return true;
	}

	PlusDriveJob::Attempt PlusDriveJob::attempt()
	{
		bool busy = false, same = true;
		md::SharedFactoryFlashSnapshot sharedFlash;
		std::shared_ptr<const md::Device::PreparationContext> context;
		m_plugin.withDeviceLocked([&](synthLib::Device* const _device)
		{
			auto* const device = dynamic_cast<md::Device*>(_device);
			if(!device || !device->isValid())
				return;
			// a pending restore and the first run's factory initialization restart the machine themselves
			busy = device->isProjectStateRestorePending() || device->getHardware().isFactoryFlashInitializationExpected();
			if(busy)
				return;
			if(m_live && (device != m_live || device->deviceId() != m_deviceId || device->hardwareEpoch() != m_epoch))
			{
				same = false;
				return;
			}
			m_live = device;
			m_deviceId = device->deviceId();
			m_epoch = device->hardwareEpoch();
			context = device->getPreparationContext();
			(void)device->getHardware().shareFactoryFlashSnapshot(sharedFlash);
		});
		if(busy)
			return fail("Wait until the Machinedrum has started, then try again.");
		if(!same)
			return fail("Another project or firmware was loaded meanwhile. Nothing was changed.");
		if(!context)
			return fail(g_unreadable);

		// The state a part per hold, the encode and the new machine outside the lock: the sound goes on meanwhile
		std::unique_ptr<md::DeviceStateCapture> capture;
		md::Device::StateMark mark;
		if(!captureLiveState(m_plugin, m_live, m_epoch, capture, mark))
			return Attempt::Again;
		const auto memory = capture->patchRam;
		std::string error;
		if(!applyTo(*capture, error))
			return fail(std::move(error));
		std::vector<uint8_t> state;
		if(!capture->encode(state))
			return fail(g_unreadable);
		capture.reset();
		md::FactoryFlashSnapshot factoryFlash;
		sharedFlash.copyTo(factoryFlash);
		auto prepared = md::Device::prepareState(context, state, synthLib::StateTypeGlobal, factoryFlash, &error);
		if(!prepared)
			return fail("The Machinedrum did not start with it. Nothing was changed." + (error.empty() ? std::string() : " " + error));
		state = {};

		auto started = md::Device::StartAhead::Starting;
		while(started == md::Device::StartAhead::Starting && !m_stop)
			started = md::Device::startAhead(*prepared, md::g_samplerate / 50);
		if(m_stop)
			return Attempt::Finished;
		if(started == md::Device::StartAhead::Formatted && !m_formatted)
		{
			// the firmware waits for the power switch now: the drive is ready, the next machine starts with it
			m_formatted = true;
			m_change.image = md::Device::startedPlusDrive(*prepared);
			if(m_change.kind != PlusDriveChange::Kind::Create)
				m_change.kind = PlusDriveChange::Kind::Install;
			return Attempt::Again;
		}
		if(started != md::Device::StartAhead::Ready)
			return fail("The Machinedrum did not start with it. Nothing was changed.");

		// A snapshot replaces the memory, so what changed in it meanwhile does not matter, nor that the sequencer runs
		const bool load = m_change.kind == PlusDriveChange::Kind::Load;
		uint64_t cycles = 0;
		for(;;)
		{
			enum class Result : uint8_t { Waiting, Changed, Gone, Committed } result = Result::Gone;
			m_plugin.withDeviceLocked([&](synthLib::Device* const _device)
			{
				auto* const device = dynamic_cast<md::Device*>(_device);
				if(!device || device != m_live || device->deviceId() != m_deviceId || device->hardwareEpoch() != m_epoch)
					return;
				// a host that gives no audio any more: the machine stands still, whatever it was at
				const auto now = device->getHardware().hostCurrentCycle();
				const bool moves = now != std::exchange(cycles, now);
				if(!load && moves && isPlaying(*device))
					result = Result::Waiting;
				else if(!(device->stateMark() == mark) || (!load && !device->getHardware().patchRamEquals(memory)))
					result = Result::Changed;
				else if(device->commitPreparedState(*prepared))
					result = Result::Committed;
			});
			if(result == Result::Committed)
			{
				prepared.reset();	// the machine that played: gone off the lock
				m_phase.store(Phase::Done, std::memory_order_release);
				return Attempt::Finished;
			}
			if(result == Result::Gone)
				return fail("Another project or firmware was loaded meanwhile. Nothing was changed.");
			if(result == Result::Changed)
			{
				m_phase.store(Phase::Starting, std::memory_order_release);
				return pause(300) ? Attempt::Again : Attempt::Finished;
			}
			m_phase.store(Phase::WaitingForStop, std::memory_order_release);
			if(!pause(100))
				return Attempt::Finished;
		}
	}
}
