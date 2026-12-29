// The Machinedrum's +Drive at the plug-in (after joelanders/gearmulator-md-mm #102, #116 and #117): made, removed,
// read from and written to a file, by another machine that starts with it unheard and takes over (mdPlusDriveJob.h); its
// snapshots and sample banks listed, named and copied by the editor itself (mdLib/mdplusdriveslots.h).
// OS 1.63 only. On X.14 a project's drive stays in the project, disconnected: it can be saved to a file or removed.
// The drive's contents live in the project's state (mdLib/mdstate.h, version 5); a project without one stays version 4.

#include "mdPluginProcessor.h"

#include "mdStorageImage.h"

#include "mdLib/mdmemorymap.h"
#include "mdLib/mdplusdrive.h"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace mdJucePlugin
{
	bool AudioPluginAudioProcessor::isPlusDriveOffered() const
	{
		const auto f = machineFacts();
		return f.kind == MachineFacts::Kind::Machine && f.valid && f.firmware == md::Firmware::MdOs163;
	}

	bool AudioPluginAudioProcessor::startPlusDriveJob(PlusDriveChange _change, std::string& _note)
	{
		using Kind = PlusDriveChange::Kind;
		_note.clear();
		(void)servicePlusDriveJob();
		const auto facts = machineFacts();
		// a drive that came with a project of OS 1.63 can be removed on X.14 too
		if(!isPlusDriveOffered() && !(_change.kind == Kind::Remove && facts.plusDrive))
		{
			_note = "The +Drive needs a running Machinedrum with OS 1.63.";
			return false;
		}
		if(m_plusDriveJob)
		{
			_note = "The +Drive is still busy with the last change. Try again in a moment.";
			return false;
		}
		if(facts.restorePending || facts.factoryFlashInitializationExpected)
		{
			_note = "Wait until the Machinedrum has started, then try again.";
			return false;
		}
		m_plusDriveJob = std::make_unique<PlusDriveJob>(getPlugin(), std::move(_change));
		return true;
	}

	bool AudioPluginAudioProcessor::servicePlusDriveJob()
	{
		if(!m_plusDriveJob)
			return false;
		const auto phase = m_plusDriveJob->phase();
		if(phase != PlusDriveJob::Phase::Done && phase != PlusDriveJob::Phase::Failed)
			return true;
		const auto job = std::move(m_plusDriveJob);
		PlusDriveOutcome outcome;
		outcome.ok = phase == PlusDriveJob::Phase::Done;
		outcome.text = outcome.ok ? job->done() : job->error();
		if(!outcome.ok)
			std::fprintf(stderr, "[MD] +Drive: %s\n", outcome.text.c_str());
		else
		{
			// The memory is another one after these: the documents are read again
			outcome.memoryReplaced = job->kind() == PlusDriveChange::Kind::Load;
			if(hasController())
				getController().onStateLoaded();
			updateHostDisplay(juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged(true));
		}
		m_plusDriveOutcome = std::move(outcome);
		return false;
	}

	std::optional<PlusDriveOutcome> AudioPluginAudioProcessor::takePlusDriveOutcome()
	{
		(void)servicePlusDriveJob();
		return std::exchange(m_plusDriveOutcome, std::nullopt);
	}

	PlusDriveView AudioPluginAudioProcessor::plusDriveView()
	{
		const auto facts = machineFacts();
		auto& v = m_plusDriveView;
		if(!facts.plusDrive)
			v = {};
		v.present = facts.plusDrive;
		v.bytes = static_cast<uint64_t>(facts.plusDriveSectors) * 512;
		v.busy = m_plusDriveJob != nullptr;
		v.waitingForStop = v.busy && m_plusDriveJob->phase() == PlusDriveJob::Phase::WaitingForStop;
		// the directory only when the drive was written since the last look
		if(v.present && (v.deviceId != facts.deviceId || v.epoch != facts.hardwareEpoch || v.generation != facts.plusDriveGeneration))
		{
			getPlugin().withDeviceLocked([&](synthLib::Device* const _device)
			{
				auto* const device = dynamic_cast<md::Device*>(_device);
				if(!device || !device->getHardware().hasPlusDrive())
					return;
				auto& hw = device->getHardware();
				const auto& image = hw.plusDriveStorage();
				v.formatted = md::plusDriveSlots::isFormatted(image);
				v.snapshots = md::plusDriveSlots::read(image, md::PlusDriveList::Snapshots);
				v.banks = md::plusDriveSlots::read(image, md::PlusDriveList::SampleBanks);
				v.deviceId = device->deviceId();
				v.epoch = device->hardwareEpoch();
				v.generation = hw.plusDriveGeneration();
			});
		}
		v.snapshot = facts.plusDriveSnapshot;
		v.bank = facts.plusDriveBank;
		return v;
	}

	bool AudioPluginAudioProcessor::createPlusDrive(std::string& _note)
	{
		if(machineFacts().plusDrive)
		{
			_note = "This project has a +Drive already.";
			return false;
		}
		PlusDriveChange change;
		change.kind = PlusDriveChange::Kind::Create;
		change.done = "The +Drive is ready.";
		return startPlusDriveJob(std::move(change), _note);
	}

	bool AudioPluginAudioProcessor::removePlusDrive(std::string& _note)
	{
		if(!machineFacts().plusDrive)
		{
			_note = "This project has no +Drive.";
			return false;
		}
		PlusDriveChange change;
		change.kind = PlusDriveChange::Kind::Remove;
		change.done = "The +Drive is removed.";
		return startPlusDriveJob(std::move(change), _note);
	}

	bool AudioPluginAudioProcessor::importPlusDrive(const juce::File& _source, std::string& _note)
	{
		std::vector<uint8_t> image;
		juce::String error;
		if(!storageImage::readPlusDrive(_source, image, error))
		{
			_note = error.toStdString();
			return false;
		}
		md::PlusDrive drive;
		if(!drive.replaceStorage(image))
		{
			_note = "This is not a +Drive image. Nothing was changed.";
			return false;
		}
		PlusDriveChange change;
		change.kind = PlusDriveChange::Kind::Install;
		change.image = drive.image();
		change.done = "The +Drive from " + _source.getFileName().toStdString() + " is in the project.";
		return startPlusDriveJob(std::move(change), _note);
	}

	bool AudioPluginAudioProcessor::loadPlusDriveSlot(const md::PlusDriveList _list, const uint32_t _slot, std::string& _note)
	{
		const auto view = plusDriveView();
		const bool snapshots = _list == md::PlusDriveList::Snapshots;
		const auto& slots = snapshots ? view.snapshots : view.banks;
		if(_slot >= slots.size() || !slots[_slot].used)
		{
			_note = "This slot is empty.";
			return false;
		}
		PlusDriveChange change;
		change.kind = snapshots ? PlusDriveChange::Kind::Load : PlusDriveChange::Kind::LoadBank;
		change.slot = _slot;
		change.done = (snapshots ? "Loaded snapshot " : "Loaded sample bank ") + slots[_slot].name + ".";
		return startPlusDriveJob(std::move(change), _note);
	}

	bool AudioPluginAudioProcessor::editPlusDrive(const PlusDriveEdit& _edit, std::string& _note)
	{
		namespace slots = md::plusDriveSlots;
		using Do = PlusDriveEdit::Do;
		_note.clear();
		if(!isPlusDriveOffered() || !machineFacts().plusDrive)
		{
			_note = "The +Drive needs a running Machinedrum with OS 1.63.";
			return false;
		}

		md::PlusDriveImage image;
		std::vector<uint8_t> memory;
		slots::Entry own{};		// the machine's own entry: the snapshot it works on
		uint64_t epoch = 0, generation = 0;
		bool lists = false;		// the firmware's lists are the drive's: they can be kept in step
		const auto cache = [](const md::PlusDriveList _list, const uint32_t _slot)
		{
			return (_list == md::PlusDriveList::Snapshots ? slots::g_snapshotCache : slots::g_bankCache)
				+ _slot * static_cast<uint32_t>(slots::g_entrySize);
		};
		const bool read = getPlugin().withDeviceLocked([&](synthLib::Device* const _device)
		{
			auto* const device = dynamic_cast<md::Device*>(_device);
			if(!device || !device->isValid() || device->isProjectStateRestorePending())
				return false;
			auto& hw = device->getHardware();
			if(!hw.isFirmwareMidiReady() || !hw.copyPatchRamRange(own.data(), slots::g_entryOffset, own.size()))
				return false;
			epoch = device->hardwareEpoch();
			generation = hw.plusDriveGeneration();
			image = hw.plusDriveImage();
			if(_edit.what == Do::Save)
				memory = hw.copyPatchRam();
			lists = true;
			for(const auto list : {md::PlusDriveList::Snapshots, md::PlusDriveList::SampleBanks})
				for(uint32_t s = 0; s < slots::g_count && lists; ++s)
				{
					const auto entry = slots::entry(image, list, s);
					for(uint32_t i = 0; i < entry.size() && lists; ++i)
						lists = hw.getUC().read8(cache(list, s) + i) == entry[i];
				}
			return true;
		});
		if(!read || !slots::isFormatted(image))
		{
			_note = "Wait until the Machinedrum has started, then try again.";
			return false;
		}

		const bool snapshots = _edit.list == md::PlusDriveList::Snapshots;
		const auto before = slots::slot(image, _edit.list, _edit.slot);
		const bool current = snapshots && own[slots::g_slotByte] == _edit.slot;
		bool done = false;
		uint32_t changed = _edit.slot;
		switch(_edit.what)
		{
		case Do::Save:
			done = snapshots && slots::save(image, _edit.slot, memory, _edit.name, own);
			break;
		case Do::Rename: done = slots::rename(image, _edit.list, _edit.slot, _edit.name); break;
		case Do::Lock: done = slots::lock(image, _edit.list, _edit.slot, true); break;
		case Do::Unlock: done = slots::lock(image, _edit.list, _edit.slot, false); break;
		case Do::Copy:
			done = slots::copy(image, _edit.list, _edit.slot, _edit.to);
			changed = _edit.to;
			break;
		case Do::Clear: done = slots::clear(image, _edit.list, _edit.slot); break;
		}
		if(!done)
		{
			_note = !slots::isName(_edit.name) && _edit.what == Do::Rename ? "A name has one to eight characters."
				: before.locked ? "This slot is locked. Unlock it first."
				: _edit.what == Do::Copy ? "The slot could not be copied: it is empty, or the other one is locked." : "This slot is empty.";
			return false;
		}
		if(image.sectorCount() > md::PlusDriveImage::g_maxStoredSectors)
		{
			_note = "The +Drive is full. Clear a slot first.";
			return false;
		}
		const auto entry = slots::entry(image, _edit.list, changed);
		if(current && (_edit.what == Do::Rename || _edit.what == Do::Lock || _edit.what == Do::Unlock))
		{
			std::copy_n(entry.begin(), slots::g_nameLength + 1, own.begin());
			own[slots::g_lockedByte] = entry[slots::g_lockedByte];
		}

		// the firmware moves a block for a moment only: tried again rather than refused
		bool written = false;
		for(int tries = 0; tries < 25 && !written; ++tries)
		{
			if(tries)
				juce::Thread::sleep(10);
			bool moved = false;
			getPlugin().withDeviceLocked([&](synthLib::Device* const _device)
			{
				auto* const device = dynamic_cast<md::Device*>(_device);
				moved = !device || device->hardwareEpoch() != epoch || device->getHardware().plusDriveGeneration() != generation;
				if(moved || !device->getHardware().exchangePlusDriveImage(image))
					return;
				auto& uc = device->getHardware().getUC();
				if(lists)
					for(uint32_t i = 0; i < entry.size(); ++i)
						uc.write8(cache(_edit.list, changed) + i, entry[i]);
				if(_edit.what == Do::Save || current)
					for(uint32_t i = 0; i < own.size(); ++i)
						uc.write8(md::memorymap::g_patchOsAlias.begin + static_cast<uint32_t>(slots::g_entryOffset) + i, own[i]);
				written = true;
			});
			if(moved)
				break;
		}
		if(!written)
		{
			_note = "The Machinedrum was using the +Drive, so nothing was changed. Try again.";
			return false;
		}
		updateHostDisplay(juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged(true));
		if(!lists && !m_plusDriveJob)
		{
			// The firmware's own lists are not where they are known to be: it reads the drive again
			PlusDriveChange change;
			std::string note;
			(void)startPlusDriveJob(std::move(change), note);
		}
		return true;
	}

	bool AudioPluginAudioProcessor::exportPlusDrive(const juce::File& _target, std::string& _note)
	{
		// the pages are shared under the lock (no sector is copied), serialized and written after it
		std::optional<md::PlusDriveImage> image;
		getPlugin().withDeviceLocked([&](synthLib::Device* const _device)
		{
			if(auto* const device = dynamic_cast<md::Device*>(_device); device && device->getHardware().hasPlusDrive())
				image = device->getHardware().plusDriveImage();
		});
		if(!image)
		{
			_note = "This project has no +Drive.";
			return false;
		}
		juce::String error;
		if(!storageImage::writePlusDrive(_target, image->serialize(), error))
		{
			_note = error.toStdString();
			return false;
		}
		_note = "Wrote " + _target.getFileName().toStdString() + ".";
		return true;
	}

	// A project can hold a drive that was never formatted: the firmware formats it when it starts and then waits at PLEASE
	// REBOOT for the power switch. The editor has none, so a machine with the formatted drive takes over (upstream #117).
	bool AudioPluginAudioProcessor::servicePlusDriveFormat()
	{
		if(servicePlusDriveJob())
			return true;
		const auto facts = machineFacts();
		if(!facts.plusDriveRebootPending || facts.restorePending)
			return false;
		std::string note;
		return startPlusDriveJob({}, note);
	}
}
