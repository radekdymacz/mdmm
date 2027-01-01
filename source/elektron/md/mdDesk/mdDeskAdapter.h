#pragma once

#include "mdDeskModel.h"
#include "mdDeskTelemetry.h"

#include "mdDeskSds.h"

#include "deskCore/deskCore.h"
#include "deskCore/deskPush.h"

#include "elektronData/mdAudition.h"
#include "elektronData/mdSamples.h"
#include "elektronData/patternEdits.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace mdDesk
{
	// What an engine's wire allows, as data (P6). The emulated MD OS 1.63 and a real Machinedrum
	// over HW MIDI speak the same protocol (mdDataLink); the profile is how they differ. The engine
	// map (the plug-in's session) holds one engine record per engine, with its profile.
	struct Profile
	{
		std::string id;				// the engine map's key
		std::string label;			// the LCD's engine label when ready ("EMU OS 1.63")
		std::string about;			// what the engine is, for the label's tooltip
		bool wire = false;			// at DIN speed: timeouts follow it, the lifecycle follows replies
		bool kitsFirst = false;		// background loads: the 64 small kits first (a pattern is 1.7 s over DIN)
		bool memory = true;			// the device publishes the working kit and the LCD
		bool panel = true;			// the editor can press the machine's keys (live record, chains, TRIG keys)
		// Whole-document pushes (DESIGN-edit-flow.md): at most one dump per document per interval, one
		// read-back at quiet. Over a wire the interval is at least the dump's time on it. The read-back
		// waits for 750 ms without edits (B-010): it is a whole dump the firmware sends, and while it
		// builds one the sequencer stands for several ms, so a run of clicks gets one, at its end.
		// The emulator takes a pattern dump in about 45 ms (md::Hardware's SysEx ingress), inside
		// the interval.
		deskCore::PushPolicy push{200, 750};
		// B-014: the editor's SysEx to the machine, as fast as a cable carries it (SysexOut). Unset: at once.
		StreamPolicy stream;
		// The panel is the whole machine's: its menus (UNDO KIT) and FUNCTION with a knob (Control All) answer too. Without
		// them Control All goes as kit values.
		bool menus = true;
		// The machine starts up: it takes input after its first status reply. Our own engine has no start-up and publishes its
		// state from the first moment; its replies come only with the audio, so without a sound device it would never be ready.
		bool boots = true;
		// Packets of a sample on their way at once (SdsSender). The firmware takes them one by one; our own engine takes
		// many, so a sample doesn't need a round trip of the audio block for every 40 of its values.
		size_t samplePackets = 1;
		// Our own engine answers at once: documents are read a few at a time, without a pause between two (LoadQueue::ahead)
		bool fastReads = false;
		bool solos = false;		// it keeps a solo beside its mutes (deskCore::Machine::solo)
		bool emptySlots = false;	// it takes a sample of no length as an empty ROM slot (the editor's erase without the panel)
	};

	const Profile& emulatorProfile();	// "emu"
	const Profile& nativeProfile();		// "own": our own engine (mdNative), with a ROM there or not
	const Profile& wireProfile();		// "hw"

	// The device edge an adapter drives: where bytes, CCs and keys go. The engine implements it.
	struct DevicePort
	{
		using Bytes = std::vector<uint8_t>;

		std::function<void(const Bytes&)> sendSysex;
		// Live kit parameter: index 0-23, or 24 for the track level (CCs).
		std::function<void(uint8_t _track, uint8_t _index, uint8_t _value)> sendKitParam;
		std::function<void(uint8_t _track, bool _muted)> sendMute;
		// A MIDI note into the machine on MIDI channel _channel (0-15): note on at _velocity 1-127, note off
		// at 0. The firmware's MAP EDITOR turns a note into a track's trig (the page's keyboard). It goes
		// after any kit value sent before it. Unset: this engine cannot play notes.
		std::function<void(uint8_t _channel, uint8_t _note, uint8_t _velocity)> sendNote;
		// A kit value the machine holds only while a key is down (the keyboard's PTCH, noteOn): to the
		// machine as its CC on the base channel, never through the plug-in's parameter, so a DAW sees no
		// move and records no automation. Unset: sendKitParam.
		std::function<void(uint8_t _track, uint8_t _index, uint8_t _value)> sendHeldParam;
		// A panel key press and release; false when not possible here. Keys: "play", "stop",
		// "record", "recordPlay", "page", "trig1".."trig16". Unset: no panel.
		std::function<bool(const std::string& _key)> pressKey;
		// The changes of pattern _pattern straight into the memory the machine plays it from (elektronData/patternEdits.h):
		// heard at the next audio block, no dump, the kit that plays stays as it is. False when not possible now: the
		// pattern goes as a dump. Unset: this engine has no such way (a real machine).
		std::function<bool(uint8_t _pattern, const std::vector<elektronData::PatternEdit>& _edits)> editPattern;
		// The machine's own screen, 128 x 64, one bit a pixel (16 bytes a row, bit 7 the left pixel), as it is now; false when it
		// cannot be read. The sample manager's Erase looks at it between panel keys (mdDeskErase.h). Unset: no screen (a real
		// Machinedrum), so no Erase.
		std::function<bool(Bytes& _lcd)> lcd;
		// A short MIDI message straight into the machine (1 to 3 bytes: MIDI Stop, Continue, a Song Position Pointer, a
		// channel mode CC), after what was sent before it: the pause and the play from a song row over MIDI, the panic
		// (doc/modern-ux/PROBES-manual-gaps.md P1, P5). Unset: this engine cannot.
		std::function<void(const Bytes&)> sendMidi;
		// DATA ENTRY knob 0-7 turned by _steps. Unset: no panel. Held keys (Control All, FUNCTION +
		// a knob) are "hold:function" and "release:function".
		std::function<bool(uint8_t _encoder, int _steps)> turnKnob;
		// The machine's MIDI base channel (the active global's), a fact for an engine that encodes
		// CCs itself. Unset: not needed.
		std::function<void(uint8_t _channel)> baseChannel;
		std::function<double()> nowMs;
		// P9: play a slot's samples once on the plug-in's own output (a null pcm stops); the request's id,
		// 0 = not possible. Unset: this engine has no sound of its own (a real Machinedrum).
		std::function<uint64_t(const elektronData::AuditionClip&)> audition;
		std::function<elektronData::AuditionStatus()> auditionStatus;
		// A slot's sample as a track with these eight values (PTCH DEC HOLD BRR STRT END RTRG RTIM) plays it, 44.1 kHz. Unset:
		// only the plain sample.
		std::function<std::vector<int16_t>(const elektronData::MdSampleSlot&, const std::array<uint8_t, 8>&)> samplePlayed;
	};

	// The Machinedrum's adapter interface (P6): deskCore's Machine protocol plus the facts a
	// Machinedrum device reports. The desk holds whichever adapter the engine gives it; MdMachine
	// (mdDataLink over SysEx and panel keys) is the one both engines use today.
	class MdAdapter : public deskCore::Machine<MdModel>
	{
	public:
		using Bytes = std::vector<uint8_t>;
		using Probe = deskCore::LifeFacts::Probe;

		// What the device says about the firmware (the emulator; a wire has no probe).
		virtual void setProbe(Probe _probe) = 0;
		// Every tick, also without telemetry (valid = false).
		virtual TelemetryEvents onTelemetry(const Telemetry& _telemetry) = 0;
		// The working-kit region read from memory (elektronData::mdWorkingKitFromMemory).
		virtual void onWorkingKitMemory(const Bytes& _region, const Documents& _view) = 0;
		// A kit parameter changed outside the editor (host automation, MIDI learn). _index 24 = level.
		virtual void onHostKitParam(uint8_t _track, uint8_t _index, uint8_t _value, const Documents& _view) = 0;
		virtual void onHostMute(uint8_t _track, bool _muted) = 0;
		// App modulation: a CC through the parameter layer, like host automation.
		virtual void sendModulation(uint8_t _track, uint8_t _param, uint8_t _value, const Documents& _view) = 0;

		virtual const Telemetry& telemetry() const = 0;

		// P9, UW samples: _upload to ROM slot _slot (0-47) as SDS, paced by the machine's handshake
		// (SdsSender); the device's other SysEx waits meanwhile. The reason when it cannot start ("" =
		// started).
		// A sample sent to the machine may go with its loop (our own engine).
		virtual bool sampleLoops() const { return false; }
		virtual std::string sendSample(uint8_t _slot, const elektronData::MdSampleUpload& _upload) = 0;
		virtual void cancelSample() = 0;
		// Our own engine only (Profile::emptySlots): the ROM slot is empty from now on; false: this machine can't.
		virtual bool canEmptySlots() const { return false; }
		virtual void emptySlot(uint8_t) {}
		virtual const SdsSender::Progress& sampleProgress() const = 0;
		// P9: _clip heard once on the plug-in's own output (null pcm: stop), the request's id; 0 = this
		// engine cannot. The status of the latest request (another id: it is gone, e.g. a new device).
		virtual uint64_t audition(const elektronData::AuditionClip&) { return 0; }
		virtual elektronData::AuditionStatus auditionStatus() const { return {}; }
		virtual std::vector<int16_t> samplePlayed(const elektronData::MdSampleSlot&, const std::array<uint8_t, 8>&) { return {}; }
		// 0.9, Erase (mdDeskErase.h): a panel key pressed and the machine's screen as it is now (128 x 64, one bit a pixel); the
		// adapter owns the device edge, so the desk asks it. Not possible here: false.
		virtual bool pressPanel(const std::string&) { return false; }
		virtual bool readScreen(Bytes&) { return false; }
	};
}
