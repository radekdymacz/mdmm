#pragma once

#include "mdLib/mddevice.h"
#include "mdLib/mdstatecapture.h"

#include "synthLib/plugin.h"

#include <cstdint>
#include <memory>

namespace mdJucePlugin
{
	// The live machine's state captured a part per device-lock hold (md::DeviceStateCapture::captureMore), every part
	// of _live at _epoch; _mark: the machine's state mark when the capture completed. False: the machine changed.
	bool captureLiveState(synthLib::Plugin& _plugin, md::Device* _live, uint64_t _epoch,
		std::unique_ptr<md::DeviceStateCapture>& _capture, md::Device::StateMark& _mark);
}
