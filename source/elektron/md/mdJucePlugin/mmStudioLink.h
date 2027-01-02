#pragma once

#include "mmDesk/mmDesk.h"

#include "mdLib/mddeskdevice.h"

#include "baseLib/event.h"
#include "synthLib/midiTypes.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace pluginLib
{
	class Parameter;
}

namespace mdJucePlugin
{
	class AudioPluginAudioProcessor;
	class Controller;

	// The Monomachine Editor page's edge to the machine: SysEx in and out, kit
	// values through the plug-in's parameter layer (so live edits are CCs, like
	// host automation), NRPN, panel keys timed in machine time, and the audio
	// thread's MM telemetry and LCD. Nothing here knows documents; that is
	// mmDesk::Desk. Call and receive on the message thread.
	class MmStudioLink
	{
	public:
		using Bytes = std::vector<uint8_t>;

		MmStudioLink(AudioPluginAudioProcessor& _processor, Controller& _controller);
		~MmStudioLink();

		MmStudioLink(const MmStudioLink&) = delete;
		MmStudioLink& operator=(const MmStudioLink&) = delete;

		void sendSysex(const Bytes& _message) const;
		// page 0-6 DATA pages, 7 level, 8 mute (parameterDescriptions_mm.json).
		bool setParam(uint8_t _track, uint8_t _page, uint8_t _index, uint8_t _value) const;
		// B-027: the controller holds what setParam gave it (no CC) until it has read the machine's kit and global again
		// (its synchronization after a kit change, a SET STATUS or a program change).
		bool paramsHeld() const;
		void sendNrpn(uint8_t _track, uint8_t _param, uint8_t _value) const;
		// A channel message from the page (keyboard, joystick): note on/off, CC, pitch bend.
		bool sendMidi(uint8_t _status, uint8_t _data1, uint8_t _data2) const;
		// A short message of 1-3 bytes (a CC, MIDI Stop, Continue, a song position), editor-sourced, after what was sent before.
		bool sendShort(const Bytes& _message) const;
		bool pressKeys(const std::vector<mmDesk::Key>& _keys) const;
		// Pattern edits straight into the memory the firmware plays from (md::DeskDevice::patternEditCommands);
		// false on a firmware whose memory is not mapped: the pattern goes as a dump.
		bool editPattern(uint8_t _pattern, const std::vector<elektronData::PatternEdit>& _edits) const;
		// MM-P8: BANK held, the TRIG keys pressed and held in order (a chain; one key: a pick).
		bool pressBankTrigs(uint8_t _bank, const std::vector<uint8_t>& _trigs) const;

		mmDesk::Telemetry readTelemetry();
		bool readWorkingKit(Bytes& _region);
		// What the device says about the firmware (the start screen is the adapter's fact, from telemetry).
		deskCore::LifeFacts::Probe probe();
		// The firmware's LCD, 128 x 64, one bit a pixel, rows of 16 bytes (MSB left).
		bool readLcd(std::vector<uint8_t>& _bits) const;

		static const char* parameterName(uint8_t _page, uint8_t _index);

		std::function<void(const Bytes&)> onSysex;
		// (track, page, index, value) for parameters changed since the last call.
		void drainParameterChanges(const std::function<void(uint8_t, uint8_t, uint8_t, uint8_t)>& _visit);

	private:
		deskCore::LifeFacts::Probe look() const;
		void onDeviceSysex(const synthLib::SysexBuffer& _message);
		bool pressNativeKeys(const std::vector<mmDesk::Key>& _keys) const;
		pluginLib::Parameter* parameter(uint8_t _track, uint8_t _page, uint8_t _index) const;

		AudioPluginAudioProcessor& m_processor;
		Controller& m_controller;
		std::shared_ptr<MmStudioLink*> m_alive;	// before the listener that uses it: made first, gone last
		baseLib::EventListener<synthLib::SysexBuffer> m_sysexListener;
		std::vector<baseLib::EventListener<pluginLib::Parameter*>> m_paramListeners;
		std::array<std::atomic<uint64_t>, 6> m_dirtyParams{};		// bit page*8+index; 56 level, 57 mute
		std::shared_ptr<const md::MmTelemetry> m_telemetry;
		// B-036: the front panel as the device publishes it (lock-free), for the LCD while the machine starts
		std::shared_ptr<md::FrontPanelPublisher> m_panel;
		std::shared_ptr<const md::RamBridge> m_ramBridge;	// whether this firmware takes pattern edits
		// the device the handles above belong to (MachineFacts::deviceId): looked up again, under the device lock, only
		// when the facts name another device (DESIGN-audio-lock.md step 2)
		uint64_t m_handlesDevice = 0;
		bool m_handlesKnown = false;
		uint32_t m_workingKitSequence = 0;
		const void* m_workingKitSource = nullptr;
		deskCore::LifeFacts::Probe m_probed = deskCore::LifeFacts::Probe::Loading;
		mutable uint64_t m_nativeSeen = 0;		// our own engine's device and epoch (mdNativeDevice.h), as the desk last read it
		mutable uint64_t m_nativeEpoch = 0;
	};
}
