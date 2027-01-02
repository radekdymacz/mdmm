#pragma once

#include "mmDeskModel.h"
#include "mmDeskTelemetry.h"

#include "deskCore/deskCore.h"
#include "deskCore/deskPush.h"
#include "deskCore/deskStream.h"

#include "elektronData/patternEdits.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace mmDesk
{
	// The engine map (P6): the emulated MM OS 1.32B, or a real Monomachine over HW MIDI. Both speak
	// the same protocol; the profile says, as named facts, what the device offers.
	struct Profile
	{
		std::string id;				// the engine map's key
		std::string label;			// the LCD's engine label when ready ("EMU OS 1.32B")
		std::string about;			// what the engine is, for the label's tooltip
		bool wire = false;			// at DIN speed: timeouts follow it, the lifecycle follows replies
		bool memory = true;			// the device publishes the working kit and the LCD
		bool telemetry = true;		// the device publishes the playhead and the screen
		bool panel = true;			// the editor can press the machine's keys (SYSEX RECV, transport)
		// Whole-document pushes (DESIGN-edit-flow.md): at most one dump per document per interval, one
		// read-back at quiet. Over a wire the interval is at least the dump's time on it.
		deskCore::PushPolicy push{200, 150};
		// DESIGN-UNIFY.md 4.4: how long a field the editor set (a mute, POLY, the tempo) is shown while
		// memory still disagrees; then memory wins (deskCore::FieldExpectation).
		double settleMs = 1500;
		// B-014: the editor's values (CCs, NRPN), value SysEx (tempo) and dumps through one stream at MIDI cable
		// speed while the machine plays (deskCore::Stream: a pattern every 1.7 s, the newest wins meanwhile), as
		// fast as the machine reads while it stands. The SYSEX RECV session times the dumps themselves. Unset: at once.
		deskCore::StreamPolicy stream;
		// What only some engines have; "" it does, else why not.
		std::string noRecording;	// GRID, LIVE and STEP RECORDING
		std::string noWaves;		// user waveforms (DIGIPRO MGR)
		std::string noUndoKit;		// the machine's UNDO KIT
		// The synth tracks it plays: the Monomachine's six, or all sixteen (elektronData/mmLayers.h)
		int tracks = 6;
		// It takes dumps at any time, whatever its panel shows, and has each message done before the next (our own engine):
		// no SYSEX RECV, PLAY waits only for what was not sent yet, and a dump of the loaded song is in at once.
		bool freeDumps = false;
		bool solos = false;		// it keeps a solo beside its mutes (deskCore::Machine::solo)
	};

	const Profile& emulatorProfile();	// "emu"
	const Profile& nativeProfile();		// "own": our own engine (mdNative), with a ROM there or not
	const Profile& wireProfile();		// "hw"

	// The device edge an adapter drives. The engine implements it.
	struct DevicePort
	{
		using Bytes = std::vector<uint8_t>;

		std::function<void(const Bytes&)> sendSysex;
		// A kit value as the plug-in's parameter: page 0-6 (DATA pages, CC), 7 = level (index 0),
		// 8 = mute (index 0, value 0/1).
		std::function<void(uint8_t _track, uint8_t _page, uint8_t _index, uint8_t _value)> sendParam;
		// B-027: true while the parameter layer holds the values sendParam gave it (the plug-in reads the machine's kit
		// and global again after a kit change or a SET STATUS, and sends no CC until it has them): they are not on
		// their way to the machine yet. Unset: sendParam's values go at once.
		std::function<bool()> paramsHeld;
		// (Both: T7-T16 don't come here, the adapter reaches them with SysEx of our own.)
		// NRPN on the base channel: track 0-5, parameter (0x38-0x3f MIDI page, 0x40-0x45 multi env).
		std::function<void(uint8_t _track, uint8_t _param, uint8_t _value)> sendNrpn;
		// Press these keys one after another (10 ms held, 10 ms apart, machine time). Over HW
		// MIDI only Play and Stop exist (MIDI Start / Stop).
		std::function<bool(const std::vector<Key>&)> pressKeys;
		// The changes of pattern _pattern straight into the memory the machine plays it from (elektronData/patternEdits.h):
		// heard at the next audio block, no dump, the kit that plays stays as it is. False when not possible now: the
		// pattern goes as a dump. Unset: this engine has no such way (a real machine).
		std::function<bool(uint8_t _pattern, const std::vector<elektronData::PatternEdit>& _edits)> editPattern;
		// MM-P8: hold BANK _bank (0-3: A/E..D/H) and press the TRIG keys _trigs (0-15) in order, each
		// held until all are let go (md::panelKeySequence "chain:"), after the keys pressed before. Two
		// or more make the machine's chain; one is a pattern pick, which ends a chain. Unset: none
		// (HW MIDI: no message reaches them).
		std::function<bool(uint8_t _bank, const std::vector<uint8_t>& _trigs)> pressBankTrigs;
		// The machine's MIDI base channel (the active global's), a fact for an engine that encodes
		// CCs itself. Unset: not needed.
		std::function<void(uint8_t _channel)> baseChannel;
		// A MIDI note into the machine on MIDI channel _channel (0-15): note on at _velocity 1-127, note off
		// at 0 (the page's keyboard, noteOn). Unset: this engine cannot play notes.
		std::function<void(uint8_t _channel, uint8_t _note, uint8_t _velocity)> sendNote;
		// A short MIDI message straight into the machine (1 to 3 bytes: MIDI Stop, Continue, a Song Position Pointer, a
		// channel mode CC), after what was sent before it: the pause and the play from a song row over MIDI, the panic
		// (doc/modern-ux/PROBES-manual-gaps.md P1, P5). Unset: this engine cannot.
		std::function<void(const Bytes&)> sendMidi;
		std::function<double()> nowMs;
	};

	// The Monomachine's adapter interface (P6): deskCore's Machine protocol plus the facts a
	// Monomachine device reports. The desk holds whichever adapter the engine gives it; MmMachine is
	// the one both engines use today.
	class MmAdapter : public deskCore::Machine<MmModel>
	{
	public:
		using Bytes = std::vector<uint8_t>;
		using Probe = deskCore::LifeFacts::Probe;

		virtual void setProbe(Probe _probe) = 0;
		// Every tick; true on a step edge (the step byte moved), as the MD's TelemetryEvents.stepped.
		virtual bool onTelemetry(const Telemetry& _telemetry) = 0;
		// md::MmTelemetry's working-kit region: [0] kit number, [5..] the raw kit.
		virtual void onWorkingKit(const Bytes& _region) = 0;
		// App modulation of the kit that plays: param = DATA page * 8 + index.
		virtual void sendModulation(uint8_t _track, uint8_t _param, uint8_t _value, const Documents& _view) = 0;
		// HW MIDI: a DATA knob (_page 0-6) or the level (_page 7) turned on the machine itself
		virtual void onMachineParam(uint8_t _track, uint8_t _page, uint8_t _index, uint8_t _value, const Documents& _view) = 0;

		// B-210, in a DAW: the host's transport stopped, or the host's MIDI in sent MIDI Stop. The firmware heard MIDI Stop,
		// which on the Monomachine is a pause (PROBES-manual-gaps.md P1, P1b): LOAD SONG and a cued pattern wait for a real
		// stop (W12d), the panel's STOP. onHostPlay: the host's transport runs again. Unset: nothing.
		virtual void onHostStop(const Documents& _view) { (void)_view; }
		virtual void onHostPlay() {}

		virtual const Telemetry& telemetry() const = 0;
		// The song slots of the firmware that runs (12 in em's OS)
		virtual int songs() const { return 24; }
		// The sequencer plays (the RAM flag, or the step byte advancing).
		virtual bool playing() const = 0;

		// 0.9 wave 2, the DigiPRO manager (doc/release/0.9/mm-digipro.md): the machine takes waveform dumps (0x5D) only on
		// GLOBAL > FILE > DIGIPRO MGR > RECEIVE, and erases only on its panel. sendWaves queues dumps for RECEIVE > ORG (each
		// lands at the position it carries), eraseWave the panel's ERASE (a position 0-63, -1 ALL); "" or why not. Over HW
		// MIDI the dumps wait until the person opened RECEIVE and says so (wavesSendNow). waveWork says what runs; its
		// counters move when a job ends (the caller reads the positions again) or is given up.
		struct WaveWork
		{
			size_t queued = 0;		// dumps and erases not done yet
			bool busy = false;		// the panel is on its way to, on or back from DIGIPRO MGR
			std::string waitsFor;	// HW MIDI: what the person must do first ("" = nothing)
			uint32_t finished = 0;	// jobs ended
			uint32_t gaveUp = 0;	// jobs given up (the screen never came)
			std::string state;		// B-195: the panel session's state (WaveRecv::stateName), for diagnostics
		};
		virtual std::string sendWaves(const std::vector<Bytes>& _dumps) { (void)_dumps; return "This engine cannot send waveforms to the machine."; }
		virtual std::string eraseWave(int _wave) { (void)_wave; return "This engine cannot erase the machine's waveforms."; }
		virtual std::string wavesSendNow() { return "Nothing waits for DIGIPRO MGR > RECEIVE."; }
		virtual WaveWork waveWork() const { return {}; }
	};
}
