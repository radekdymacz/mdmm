#pragma once

#include "deskCore/deskCommands.h"

#include <cstdint>
#include <optional>
#include <string>

namespace deskHost
{
	// THE switch for MIDI mapping (MIDI learn and the pages' CONTROL workspace). On since 0.8 (doc/midilearn/DESIGN-learn-0.8.md).
	// Off (-DMDMM_MIDI_MAPPING=0): the learn commands are refused, the plug-in applies no learned mappings (MIDI reaches the
	// machine raw), and the learn document tells the pages ("enabled") to hide the CONTROL workspace and the LEARN key.
#ifndef MDMM_MIDI_MAPPING
#define MDMM_MIDI_MAPPING 1
#endif
	inline constexpr bool midiMappingEnabled = MDMM_MIDI_MAPPING != 0;

	// What the plug-in does for one of its commands: the handler column of its table.
	enum class Action : uint8_t
	{
		Engine,				// switch to an entry of the engine map
		RecheckFirmware,	// look for the ROM again
		RevealRomFolder,
		Midi,				// a channel message from the page (keys, joystick), to the engine
		Menu,				// the editor's menu
		Look,				// the page's plate, light or dark, for the menus the standalone draws
		File,				// the standalone's project file: open, save, save as
		LearnStart,			// MIDI learn (mdMidiLearnCommands)
		LearnAdd,
		LearnCancel,
		LearnRemove,
		LearnInvert,
		KnobTurn,			// B-205 (0.9.1): a knob row dragged on the page: the host parameter Knob k + 1 follows
		AudioPublish,		// the standalone's audio and MIDI devices
		AudioSet,
		KeysTrack,			// the synth track the page has selected: a MIDI keyboard plays it (the standalone Monomachine on our own engine)
		Sounds,				// the sounds the person saved (our own engine): read, or kept in a file every project shares (mdSoundsFile.h)
		AudioMeter,
		ChooseRom,			// P7: the native file chooser for a firmware file (.bin, or a .zip with it)
		ChooseSyx,			// P7: the native file chooser for a .syx to import (its preview follows)
		SyxImport,			// P7, B-019: send the previewed .syx to the machine as it is (the kinds and items chosen), read back, report
		SyxCancel,
		SyxExport,			// P7: the native save dialog, then the documents the editor holds as one .syx (0.6: kinds and ranges)
		SyxPlace,			// 0.6: the open .syx's preview again, its items placed from a first slot per kind (SPECIFIC)
		SyxExportInfo,		// 0.6: the export panel's facts (per kind: slots, held, used)
		MachineReset,		// 0.6: Reset machine… (empty; factory from the machine's own ROM: the MD, the MM since 0.9.1)
		RomInfo,			// the installed firmware: name, OS, size, where (answered with a romInfo message)
		RemoveRom,			// move a firmware image out of the editor's ROM folder into its "removed" folder (the page asked the user first); nothing is deleted
		UseRom,				// run this image of the ROM folder in this instance (remembered with the project)
		NoticeAnswer,		// the button the user pressed on a notice (a message the plug-in has for the user)
		ChooseSample,		// P9: the native file chooser for a sample (WAV, AIFF) for a UW ROM slot
		SampleExport,		// 0.9: a UW slot's samples (or all of a bank's) as WAV files: the native save dialog, or a folder for all
		PageZoom,			// B-001: the page's zoom one step smaller, larger or back to 100 % (Cmd - / Cmd + / Cmd 0)
		// I-008: the entry of the editor's menu the page chose (the menu the window sent as editorMenu)
		MenuPick,
		// a ROM dropped on the window (its drop message's number and the file's): installed as a chosen one
		DropRom,
		DropSyx,			// a .syx dropped on the window: its import preview, as a chosen one's
		DropSample,			// a sample dropped on the window: into a UW ROM slot, as a chosen one
		Click,				// the metronome and the count-in (elektronData::Click), mixed in after the machine
		OutputGain,			// I-021: the editor's volume (the plug-in's output gain, after the emulation)
		MemoryKeep,			// I-024: KEEP MEMORY on or off (the machine memory file for new sessions)
		Extras,				// EXTRA EFFECTS on or off: what the editor and our own engine have more than the original
		MemoryFactory,		// I-024: RESET MACHINE… > Start from factory memory (the file goes; the page asked the user first)
		MixMeters,			// I-032: the Mix page is shown (on) or left (off): the output pair meters' levels (mixLevels) flow or stop
		Waves,				// 0.9 wave 2: the Monomachine's DigiPRO manager (the session's SysEx work, mdSyxWaves.h)
		ChooseWave,			// 0.9 wave 2: the native file chooser for a DigiPRO waveform (.syx, WAV, AIFF) into a position
		PlusDrive,			// the Machinedrum's +Drive: create, remove (the page asked the user first)
		PlusDriveSlot,		// one snapshot or sample bank of it: load, save, rename, lock, copy, clear
		PanelScreen,		// the machine's own LCD while it runs (the +Drive panel is open), or no longer
		PanelKey,			// a key of the machine's panel (the +Drive panel's)
		PlusDriveFile,		// the native file dialog to load or save the +Drive as a file
		Link				// Ableton Link in the standalone app: on, off, start and stop shared (mdLinkSession.h)
	};

	// Who acts on a row: the session (it outlives the window) or the window (the menu and the
	// audio devices are the window's).
	enum class Actor : uint8_t
	{
		Session,
		Window
	};

	struct Handler
	{
		Action action = Action::Engine;
		Actor actor = Actor::Session;
	};

	using Table = deskCore::CommandTable<Handler>;

	// The plug-in's commands, one table for both editors. A model's limits (which tracks and
	// parameters can be learned, whether the page has a keyboard) are the session's data (the
	// learn document publishes them); the arguments here are the widest the contract allows.
	const Table& commands();

	// The contract's $defs/command: a model's table and the plug-in's, as one list.
	elektronData::json::Value contractCommands(const elektronData::json::Value& _modelSchema);

	// audioSet's vocabulary (its set and do arguments): the row's oneOf lists are these names.
	enum class AudioSetting : uint8_t
	{
		Driver,			// device: the driver type
		Output,			// device: the output device
		Input,			// device: the input device ("" = none)
		Mute,			// on: the input muted
		OutputChannel,	// index, on: one output channel
		SampleRate,		// value
		BufferSize,		// value
		MidiInput,		// device, on: a MIDI input enabled
		MidiOutput,		// device: the MIDI output
		MidiPlays,		// plays: what a MIDI keyboard plays, "track" (the selected one) or "channel"
		Count
	};

	enum class AudioAction : uint8_t
	{
		Test,			// play the test sound
		Bluetooth,		// the Bluetooth MIDI pairing dialogue
		Count
	};

	const char* audioSettingName(AudioSetting _s);
	const char* audioActionName(AudioAction _a);
	std::optional<AudioSetting> audioSettingOf(const std::string& _name);
	std::optional<AudioAction> audioActionOf(const std::string& _name);
}
