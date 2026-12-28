// The Machinedrum's +Drive at the plug-in (after joelanders/gearmulator-md-mm #102, #116 and #117): made, removed,
// read from and written to a file, always by a restart of the machine with the drive its firmware finds at power on.
// OS 1.63 only. On X.14 a project's drive stays in the project, disconnected: it can be saved to a file or removed.
// The drive's contents live in the project's state (mdLib/mdstate.h, version 5); a project without one stays version 4.

#include "mdPluginProcessor.h"

#include "mdLiveState.h"
#include "mdStorageImage.h"

#include "mdLib/mdplusdrive.h"

#include <cstdio>

namespace mdJucePlugin
{
	bool AudioPluginAudioProcessor::isPlusDriveOffered() const
	{
		const auto f = machineFacts();
		return f.kind == MachineFacts::Kind::Machine && f.valid && f.firmware == md::Firmware::MdOs163;
	}

	bool AudioPluginAudioProcessor::rebootWithPlusDrive(const PlusDriveChange _change, const std::vector<uint8_t>& _image,
		std::string& _note)
	{
		_note.clear();
		// a drive that came with a project of OS 1.63 can be removed on X.14 too
		if(!isPlusDriveOffered() && !(_change == PlusDriveChange::Remove && machineFacts().plusDrive))
		{
			_note = "The +Drive needs a running Machinedrum with OS 1.63.";
			return false;
		}
		if(_change == PlusDriveChange::Install && !md::PlusDrive::validateStorage(_image))
		{
			_note = "This is not a +Drive image. Nothing was changed.";
			return false;
		}
		std::unique_lock operationLock(m_storageLoadMutex, std::try_to_lock);
		if(!operationLock.owns_lock())
		{
			_note = "The machine's storage is already being changed. Try again in a moment.";
			return false;
		}

		md::Device* liveDevice = nullptr;
		uint64_t liveEpoch = 0;
		bool busy = false;
		md::SharedFactoryFlashSnapshot sharedFlash;
		std::shared_ptr<const md::Device::PreparationContext> context;
		getPlugin().withDeviceLocked([&](synthLib::Device* const _device)
		{
			auto* const device = dynamic_cast<md::Device*>(_device);
			if(!device || !device->isValid())
				return;
			// a pending restore and the first run's factory initialization restart the machine themselves: a restart
			// underneath them could lose either
			busy = device->isProjectStateRestorePending() || device->getHardware().isFactoryFlashInitializationExpected();
			if(busy)
				return;
			liveDevice = device;
			liveEpoch = device->hardwareEpoch();
			context = device->getPreparationContext();
			(void)device->getHardware().shareFactoryFlashSnapshot(sharedFlash);
		});
		if(!liveDevice || !context)
		{
			_note = busy ? "Wait until the Machinedrum has started, then try again." : "The Machinedrum's memory could not be read. Nothing was changed.";
			return false;
		}

		// The state a part per hold, the encode and the new machine outside the lock: the sound goes on meanwhile
		std::unique_ptr<md::DeviceStateCapture> capture;
		md::Device::StateMark mark;
		std::vector<uint8_t> state;
		const bool captured = captureLiveState(getPlugin(), liveDevice, liveEpoch, capture, mark);
		if(captured && _change == PlusDriveChange::Remove)
			capture->plusDrive.reset();
		if(!captured || !capture->encode(state)
			|| (_change == PlusDriveChange::Install && !md::replacePlusDriveState(state, _image)))
		{
			_note = "The Machinedrum's memory could not be read. Nothing was changed.";
			return false;
		}
		md::FactoryFlashSnapshot factoryFlash;
		sharedFlash.copyTo(factoryFlash);
		std::string error;
		auto prepared = md::Device::prepareState(context, state, synthLib::StateTypeGlobal, factoryFlash, &error);
		if(!prepared)
		{
			_note = "The Machinedrum did not start with it. Nothing was changed." + (error.empty() ? std::string() : " " + error);
			return false;
		}

		const bool committed = getPlugin().withDeviceLocked([&](synthLib::Device* const _device)
		{
			auto* const device = dynamic_cast<md::Device*>(_device);
			return device && device == liveDevice && device->hardwareEpoch() == liveEpoch && device->stateMark() == mark
				&& device->getHardware().patchRamEquals(capture->patchRam) && device->commitPreparedState(*prepared);
		});
		// the retired Hardware is in prepared: released here, off the lock
		prepared.reset();
		if(!committed)
		{
			_note = "The Machinedrum saved something meanwhile, so nothing was changed. Try again.";
			return false;
		}
		if(hasController())
			getController().onStateLoaded();
		updateHostDisplay(juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged(true));
		return true;
	}

	bool AudioPluginAudioProcessor::createPlusDrive(std::string& _note)
	{
		if(machineFacts().plusDrive)
		{
			_note = "This project has a +Drive already.";
			return false;
		}
		if(!rebootWithPlusDrive(PlusDriveChange::Install, md::PlusDrive().copyStorage(), _note))
			return false;
		_note = "The Machinedrum starts with an empty +Drive. It formats the drive and restarts by itself.";
		return true;
	}

	bool AudioPluginAudioProcessor::removePlusDrive(std::string& _note)
	{
		if(!machineFacts().plusDrive)
		{
			_note = "This project has no +Drive.";
			return false;
		}
		if(!rebootWithPlusDrive(PlusDriveChange::Remove, {}, _note))
			return false;
		_note = "The +Drive is removed. The Machinedrum restarts without it.";
		return true;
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
		if(!rebootWithPlusDrive(PlusDriveChange::Install, image, _note))
			return false;
		_note = "The Machinedrum starts with the +Drive from " + _source.getFileName().toStdString() + ".";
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

	// The firmware formats an empty +Drive at its first start and then waits at PLEASE REBOOT for the power switch: the
	// editor has none, so it restarts the machine itself (upstream #117).
	bool AudioPluginAudioProcessor::servicePlusDriveFormat()
	{
		const auto facts = machineFacts();
		if(!facts.plusDriveRebootPending || facts.restorePending)
			return false;
		std::string note;
		const bool done = rebootWithPlusDrive(PlusDriveChange::Keep, {}, note);
		std::fprintf(stderr, "[MD] +Drive formatted: %s\n", done ? "the machine restarted" : note.c_str());
		return done;
	}
}
