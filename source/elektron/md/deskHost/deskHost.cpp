#include "deskHost.h"

#include <array>

namespace deskHost
{
	namespace
	{
		constexpr std::array<const char*, static_cast<size_t>(AudioSetting::Count)> g_settings{
			"driver", "output", "input", "mute", "outputChannel", "sampleRate", "bufferSize", "midiInput", "midiOutput", "midiPlays"};
		constexpr std::array<const char*, static_cast<size_t>(AudioAction::Count)> g_actions{"test", "bluetooth"};

		template<size_t N>
		std::vector<const char*> names(const std::array<const char*, N>& _a)
		{
			return {_a.begin(), _a.end()};
		}

		template<typename E, size_t N>
		std::optional<E> find(const std::array<const char*, N>& _a, const std::string& _name)
		{
			for(size_t i = 0; i < N; ++i)
				if(_name == _a[i])
					return static_cast<E>(i);
			return std::nullopt;
		}
	}

	const char* audioSettingName(const AudioSetting _s) { return g_settings[static_cast<size_t>(_s)]; }
	const char* audioActionName(const AudioAction _a) { return g_actions[static_cast<size_t>(_a)]; }
	std::optional<AudioSetting> audioSettingOf(const std::string& _name) { return find<AudioSetting>(g_settings, _name); }
	std::optional<AudioAction> audioActionOf(const std::string& _name) { return find<AudioAction>(g_actions, _name); }

	const Table& commands()
	{
		using deskCore::Arg;
		using deskCore::ArgType;
		using deskCore::CoreOp;
		using deskCore::Gate;
		using deskCore::Owner;
		const Arg t{"t", ArgType::Integer, 0, 15, true};	// optional: a global target has none (g)
		const Arg g{"g", ArgType::Integer, 0, 4095, true};	// B-169: a global target's id (learn.doc.limits.globals)
		const Arg pg{"pg", ArgType::Integer, 0, 7, true};
		const Arg i{"i", ArgType::Integer, 0, 24, true};
		// An entry of the learn document's mappings; the handler checks it against the list.
		const Arg index{"index", ArgType::Integer, 0, 65535};
		const Arg on{"on", ArgType::Bool, 0, 0, true};
		// A MIDI channel message: status 0x80-0xef, then two data bytes.
		Arg bytes{"b", ArgType::Bytes, 0, 0xef};
		bytes.length = 3;
		// "device" names a device (the request's own "id" is the result's).
		Arg set{"set", ArgType::Text, 0, 0, true, names(g_settings)};
		Arg act{"do", ArgType::Text, 0, 0, true, names(g_actions)};
		const Arg device{"device", ArgType::Text, 0, 0, true};
		const Arg channel{"index", ArgType::Integer, 0, 255, true};	// an output channel of the device
		const Arg value{"value", ArgType::Number, 0, 1e6, true};		// a sample rate or a buffer size
		const Arg dropNumber{"drop", ArgType::Integer, 1, 1e9};	// a drop message's number
		const Arg dropFile{"n", ArgType::Integer, 0, 65535};		// a file's number in that drop
		const auto row = [](const char* _op, std::vector<Arg> _args, const char* _help, const Action _a, const Actor _who = Actor::Session)
		{
			return deskCore::Command<Handler>{_op, Owner::Host, Gate::None, -1, std::move(_args), _help, CoreOp::Edit, 0, {_a, _who}};
		};
		static const Table table({
			row("engine", {{"kind", ArgType::Text}}, "an entry of the engine map (machine.engines)", Action::Engine),
			row("recheckFirmware", {}, "look for the ROM again", Action::RecheckFirmware),
			row("revealRomFolder", {}, "", Action::RevealRomFolder),
			row("chooseRom", {}, "choose the firmware file (.bin, or a .zip with it): the window's native file chooser; the file stays on this computer",
				Action::ChooseRom, Actor::Window),
			row("romInfo", {}, "which firmware is installed (answered with a romInfo message): the LOAD ROM dialog", Action::RomInfo),
			row("removeRom", {{"name", ArgType::Text, 0, 0, true}},
				"move a firmware image (name; default: the one that runs) out of the editor's ROM folder into its \"removed\" folder: nothing is deleted, never outside the folder; "
				"without another image the machine stops and the start-up card asks for a ROM again",
				Action::RemoveRom),
			row("useRom", {{"name", ArgType::Text}}, "run the image name of the ROM folder in this instance (several may sit there); remembered with the project; the machine restarts",
				Action::UseRom),
			// "notice" names the notice (its message's id); the request's own "id" is the result's, as for
			// every command (the page's bridge numbers every request, so a notice number sent as "id" never arrived)
			row("noticeAnswer", {{"notice", ArgType::Integer, 1, 1e9}, {"button", ArgType::Integer, 0, 8}},
				"the button pressed on the notice numbered notice (a notice message's id: the plug-in's own question "
				"or warning, shown by the page); "
				"refused when that notice waits for no answer (answered already, or replaced) or has no such button",
				Action::NoticeAnswer, Actor::Window),
			row("chooseSyx", {}, "choose a .syx to import: the window's native file chooser; a preview follows (syxPreview)", Action::ChooseSyx, Actor::Window),
			row("chooseSample", {{"slot", ArgType::Integer, 0, 47}},
				"choose a sample (WAV or AIFF) for UW ROM slot slot: the window's native file chooser; the plug-in reads the file, "
				"converts it and sends it as SDS (sampleLoad messages follow); the file never passes through the page",
				Action::ChooseSample, Actor::Window),
			row("sampleExport", {{"bank", ArgType::Text, 0, 0, false, {"rom", "ram"}}, {"slot", ArgType::Integer, 0, 47, true}, {"all", ArgType::Bool, 0, 0, true},
					{"format", ArgType::Text, 0, 0, true, {"wav", "syx"}}},
				"export UW samples as WAV files (16-bit mono at the slot's own rate, the samples the machine holds): the slot of bank "
				"through the window's save dialog, or with all every slot of the bank that holds one into a folder the window asks for; "
				"format syx (ROM only) writes the SDS dump the machine's own SEND makes, with the slot's position in it; "
				"a sampleExport message follows",
				Action::SampleExport, Actor::Window),
			row("syxImport", {{"kinds", ArgType::Array}, {"skip", ArgType::Array, 0, 0, true}, {"placeAt", ArgType::Object, 0, 0, true},
					{"checkOnly", ArgType::Bool, 0, 0, true}, {"readBack", ArgType::Bool, 0, 0, true}},
				"import the previewed .syx: the kinds chosen (global, kit, pattern, song, other) but the items in skip (\"kind:slot\", the slot "
				"an item lands in), sent to the machine as they are (the firmware decides what it takes), then read back and reported "
				"(syxProgress); one undo step puts back the kits, patterns and songs it overwrote. placeAt (SPECIFIC, 0.6): per kind the first slot its items land in, in slot order "
				"({\"kit\": 4}; the dumps go with that position byte and checksum); checkOnly (VERIFY ONLY): nothing is sent, each item's "
				"slot is read and compared with the file; readBack (I-038, default true): false ends the import after the messages are sent, "
				"without reading the slots back, and the report says the items were sent, not read back",
				Action::SyxImport),
			row("syxCancel", {}, "stop an import: nothing more is sent, what went is read back and reported", Action::SyxCancel),
			row("syxPlace", {{"placeAt", ArgType::Object}},
				"the open .syx's preview again (syxPreview) with its items placed: per kind the first slot ({\"kit\": 4, \"pattern\": 16}), "
				"a kind not named in its own slots; each item says where it lands (slot), where it came from (from), whether it "
				"overwrites data there; an item past the last slot does not land",
				Action::SyxPlace),
			row("syxExport", {{"kinds", ArgType::Array, 0, 0, true}, {"ranges", ArgType::Object, 0, 0, true}, {"playing", ArgType::Array, 0, 0, true},
					{"name", ArgType::Text, 0, 0, true}},
				"the documents the editor holds as one .syx, through the window's native save dialog: every one (no kinds), or the kinds "
				"named (global, kit, pattern, song; the Monomachine's DigiPRO waveforms as wave, read from the machine) with their "
				"ranges ({\"kit\": [0, 11]}, from 0, inclusive; a kind without one: all its slots), or what plays now (playing: kit, "
				"the kit as it sounds with its unsaved edits, and pattern, each in its own slot); name is the file name the dialog offers; "
				"syxExport messages follow",
				Action::SyxExport, Actor::Window),
			row("syxExportInfo", {}, "the export panel's facts (a syxExportInfo message): per kind its slots, how many the editor holds, "
				"how many hold data and the first and last of those; and the slots of the pattern and the kit that play", Action::SyxExportInfo),
			row("machineReset", {{"how", ArgType::Text, 0, 0, false, {"empty", "factory"}}},
				"Reset machine: empty clears every kit, pattern and song (the library's Clear in each slot, sent as dumps; globals "
				"and samples stay), factory brings back the factory kits, patterns and songs read from a second machine started "
				"from the user's own ROM (globals stay); both read back and reported as an import (syxPreview with reset, then "
				"syxProgress); one undo step puts them back; the page asks first",
				Action::MachineReset),
			row("midi", {bytes, {"t", ArgType::Integer, 0, 21, true}},
				"a channel message from the page: [status 0x80-0xef, data, data]; t: it is for that track of our own Monomachine (T7-T16, "
				"which have no channel: the status's is not used)", Action::Midi),
			row("openMenu", {}, "the editor's menu: the window answers with an editorMenu message (its entries as data), the page draws it (I-008)",
				Action::Menu, Actor::Window),
			row("menuPick", {{"menu", ArgType::Integer, 0, 1e9}, {"n", ArgType::Integer, 0, 65535}},
				"the entry n the user chose in the editor's menu numbered menu (the editorMenu message): the window runs it", Action::MenuPick, Actor::Window),
			row("file", {{"do", ArgType::Text, 0, 0, false, {"new", "saveFirst", "open", "save", "saveAs", "forget", "wav", "wavMake", "wavStop"}},
					{"what", ArgType::Text, 0, 0, true, {"pattern", "song"}}, {"times", ArgType::Integer, 1, 8, true}, {"apart", ArgType::Bool, 0, 0, true},
					{"ends", ArgType::Object, 0, 0, true}},
				"the standalone's project file (the page has the entries once a files message came): new asks to start over, open and saveAs ask with the native "
				"chooser, save writes the open project's file or asks as saveAs, forget: the machine starts over, so save asks again; "
				"wav: asks for the sheet of Export as WAV (a fileMenu message), wavMake: makes the file from the sheet's choice, wavStop: gives it up; "
				"refused in a plug-in",
				Action::File, Actor::Window),
			row("look", {{"dark", ArgType::Bool}},
				"the page's plate is a dark one: the standalone's own menus follow it. Sent where a files message has look: true, and when the plate changes",
				Action::Look, Actor::Window),
			row("pageZoom", {{"step", ArgType::Integer, -1, 1}},
				"the page's zoom one step smaller (-1), larger (1) or back to 100 % (0); the window remembers it", Action::PageZoom, Actor::Window),
			// Files dropped on the window (macOS; mdDroppedFiles.h): the window keeps them and sends the drop message;
			// the page names a file by drop and n, never by a path. Each file serves once, as the kind it was dropped
			// as, until the next drop or 10 minutes without use.
			row("dropRom", {dropNumber, dropFile},
				"install the ROM (.bin, or a .zip with it) numbered n in the drop message numbered drop: checked and "
				"copied like a chosen one, "
				"then the machine starts again with it (romInstall follows); refused when the window no longer holds "
				"that file",
				Action::DropRom, Actor::Window),
			row("dropSyx", {dropNumber, dropFile},
				"open the .syx numbered n in the drop message numbered drop: its import preview follows (syxPreview), "
				"as for Import SysEx "
				"after its chooser; refused when the window no longer holds that file",
				Action::DropSyx, Actor::Window),
			row("dropSample", {dropNumber, dropFile, {"slot", ArgType::Integer, 0, 47}},
				"load the sample (WAV or AIFF) numbered n in the drop message numbered drop into UW ROM slot slot, as "
				"a chosen one "
				"(sampleLoad messages follow; one sample at a time); refused when the window no longer holds that file",
				Action::DropSample, Actor::Window),
			row("learnStart", {t, pg, i, g}, "MIDI learn a track's parameter, or a global one with g (learn.doc.limits: which)", Action::LearnStart),
			row("learnAdd", {{"cc", ArgType::Integer, 0, 127}, t, pg, i, g, {"ch", ArgType::Integer, 0, 15, true},
					{"note", ArgType::Bool, 0, 0, true}},
				"a CC mapping without learning, on channel ch (none: all channels); note: cc is a note's number, for a global target that is an action", Action::LearnAdd),
			row("learnCancel", {}, "", Action::LearnCancel),
			row("learnRemove", {index}, "", Action::LearnRemove),
			row("learnInvert", {index}, "", Action::LearnInvert),
			row("knobTurn", {{"k", ArgType::Integer, 0, 7}, {"v", ArgType::Integer, 0, 127}},
				"knob row k (0-7) dragged on the page to v: the host parameter Knob k + 1 shows it (a DAW records or maps it); "
				"the page moves the row's targets itself", Action::KnobTurn),
			row("audio", {}, "the standalone's audio and MIDI devices", Action::AudioPublish, Actor::Window),
			row("audioSet", {set, act, device, on, channel, value, {"plays", ArgType::Text, 0, 0, true, {"track", "channel"}}}, "change one audio or MIDI setting (set), or do something (do)",
				Action::AudioSet, Actor::Window),
			row("keysTrack", {{"t", ArgType::Integer, 0, 21}},
				"the synth track the page has selected (0-5, T7-T16 as 12-21): with midiPlays track a MIDI keyboard plays it", Action::KeysTrack, Actor::Window),
			row("sounds", {{"user", ArgType::Array, 0, 0, true}, {"fav", ArgType::Array, 0, 0, true}, {"gone", ArgType::Array, 0, 0, true},
					{"goneFav", ArgType::Array, 0, 0, true}},
				"the sounds the person saved, in one file for every project: without user only read; user ({name, group, data} each) and fav (names) "
				"are added to what the file holds, so two windows do not lose each other's; gone (data) and goneFav (names) go out of it. A sounds "
				"message with all of them follows",
				Action::Sounds, Actor::Window),
			row("audioMeter", {on}, "", Action::AudioMeter, Actor::Window),
			row("outputGain", {{"db", ArgType::Number, -60, 6}},
				"the editor's volume in dB (I-021: the LCD's output meter): the plug-in's output gain on every output, after the "
				"emulation (the machine's own volume is untouched); -60 is off; saved with the project and the standalone's state",
				Action::OutputGain),
			row("click", {{"on", ArgType::Bool, 0, 0, true}, {"ticks", ArgType::Integer, 1, 24, true}, {"count", ArgType::Integer, 0, 16, true},
					{"bpm", ArgType::Number, 30, 300, true}, {"heard", ArgType::Bool, 0, 0, true}},
				"the metronome, mixed in after the machine, so nothing records it: on with ticks, the 24ths of a beat a step lasts (6 at 1X, 3 at "
				"2X, 4 at 3/2X, 8 at 3/4X); count: a count-in of so many beats at bpm, and the play or record sent next waits for its end "
				"(heard false: it waits in silence); count 0 gives it up and drops what waits",
				Action::Click),
			row("mixMeters", {{"on", ArgType::Bool}},
				"I-032: the Mix page's output meters: on while the page shows Mix, off when it leaves; the plug-in then sends mixLevels "
				"messages (about 25 a second) and the audio thread measures the outputs, or neither",
				Action::MixMeters),
			row("link", {{"on", ArgType::Bool, 0, 0, true}, {"bpm", ArgType::Number, 30, 300, true}, {"ext", ArgType::Bool, 0, 0, true},
					{"startStop", ArgType::Bool, 0, 0, true}},
				"Ableton Link, the standalone app's: on joins the session on the network (bpm: the tempo when there is none) and the "
				"machine follows it; off gives the machine its own clock settings back (ext: TEMPO IN external or internal instead); "
				"startStop: start and stop shared with the others; kept in the editor's settings; a link message follows",
				Action::Link),
			// I-024 (doc/modern-ux/DESIGN-machine-memory.md): the machine memory that stays for new sessions
			row("memoryKeep", {{"on", ArgType::Bool}},
				"KEEP MEMORY: on, a session without a project state starts from the machine memory file and every save on the "
				"machine writes it; off, neither (the file stays); kept in the editor's settings; a machineMemory message follows",
				Action::MemoryKeep),
			row("extras", {{"on", ArgType::Bool}},
				"EXTRA EFFECTS: what this editor added to the machines' sound (the Monomachine on our own engine: a second sound a track, "
				"its effects and noise, VOICES, T7-T16, REC-PLAY; both machines: the app modulators); off, it is neither shown nor "
				"heard and every document keeps it; the person's setting, not the project's; capabilities.values.extras says it",
				Action::Extras),
			// 0.9 wave 2 (doc/release/0.9/mm-digipro.md): the Monomachine's DigiPRO manager, the GLOBAL page's DigiPRO card
			row("waveList", {{"again", ArgType::Bool, 0, 0, true}},
				"the DigiPRO user waveforms: the 64 positions read from the machine (0x5E, once a session; again with again), a "
				"waveList message follows and another as the reading goes on; the Machinedrum refuses",
				Action::Waves),
			row("chooseWave", {{"wave", ArgType::Integer, 0, 63}},
				"choose a file for DigiPRO position wave: the window's native file chooser (.syx of waveform dumps, or a WAV / AIFF of "
				"one cycle); the plug-in reads it and a waveFile preview follows (the file never passes through the page)",
				Action::ChooseWave, Actor::Window),
			row("waveLoad", {}, "send the previewed waveform file to the machine (DIGIPRO MGR > RECEIVE > ORG), the positions read "
				"again after; the page asked first when the preview says it replaces a user waveform; one step of the manager's undo",
				Action::Waves),
			row("waveRename", {{"wave", ArgType::Integer, 0, 63}, {"name", ArgType::Text}},
				"rename user waveform wave (at most four of A-Z 0-9 space - + . / #): its dump sent again with the new name",
				Action::Waves),
			row("waveCopy", {{"from", ArgType::Integer, 0, 63}, {"to", ArgType::Integer, 0, 63}},
				"copy user waveform from into position to (its dump with the new position); the page asked first when to holds a "
				"user waveform", Action::Waves),
			row("waveErase", {{"wave", ArgType::Integer, 0, 63, true}, {"all", ArgType::Bool, 0, 0, true}},
				"erase user waveform wave, or every one with all: the machine's ERASE on its panel (the emulator only; the factory "
				"waveform of that position comes back); the page asked first",
				Action::Waves),
			row("waveUndo", {}, "take back the DigiPRO manager's last change (each position it touched as it was)", Action::Waves),
			row("waveSendNow", {}, "HW MIDI: the Monomachine is on DIGIPRO MGR > RECEIVE > ORG; send the waveforms that wait for it",
				Action::Waves),
			row("memoryFactory", {},
				"RESET MACHINE… > Start from factory memory: the machine memory file is deleted and the machine restarts from factory memory (the "
				"page asked the user first); a machineMemory message follows",
				Action::MemoryFactory),
			row("plusDrive", {{"do", ArgType::Text, 0, 0, false, {"create", "remove"}}},
				"the Machinedrum's +Drive, kept in the project: create an empty one or remove it with all it holds (the page asked "
				"the user first); another machine starts with it unheard and takes over once the sequencer stands still; plusDrive "
				"messages follow (busy, then the outcome); the Monomachine refuses",
				Action::PlusDrive),
			row("plusDriveSlot", {{"do", ArgType::Text, 0, 0, false, {"load", "save", "rename", "lock", "unlock", "copy", "clear"}},
				{"list", ArgType::Text, 0, 0, false, {"snapshots", "banks"}}, {"slot", ArgType::Integer, 0, 127},
				{"to", ArgType::Integer, 0, 127, true}, {"name", ArgType::Text, 0, 0, true}},
				"one slot of the +Drive: load it (as plusDrive: busy, then the outcome), or change the drive at once: save the "
				"machine's memory in a snapshot (name for an empty one), rename (one to eight characters), lock, unlock, copy to slot "
				"to, clear; the page asked first when something is replaced; a plusDrive message follows; the Monomachine refuses",
				Action::PlusDriveSlot),
			row("panelScreen", {{"on", ArgType::Bool}},
				"the machine's own LCD while it runs: lcd messages follow until off (the +Drive panel); off after a panelKey enter, the "
				"documents are read again, since the machine's memory may be another one; the Monomachine refuses",
				Action::PanelScreen),
			row("panelKey", {{"key", ArgType::Text, 0, 0, false, {"snapshots", "sampleBanks", "up", "down", "left", "right", "enter", "exit"}}},
				"press a key of the machine's panel; snapshots and sampleBanks are the +Drive's: FUNCTION with PATTERN/SONG or KIT "
				"held for two seconds; the Monomachine refuses",
				Action::PanelKey),
			row("plusDriveFile", {{"save", ArgType::Bool}},
				"the +Drive as a file: save it (the native save dialog) or load one in its place (the native file chooser; as "
				"plusDrive create); a plusDrive message with the outcome in text follows; the Monomachine refuses",
				Action::PlusDriveFile, Actor::Window),
		});
		return table;
	}

	elektronData::json::Value contractCommands(const elektronData::json::Value& _modelSchema)
	{
		auto out = _modelSchema;
		auto* one = out.find("oneOf");
		if(!one)
			return out;
		const auto host = commands().schema();
		auto merged = elektronData::json::Value::array();
		for(const auto& c : one->asArray())
			merged.push(c);
		for(const auto& c : host.find("oneOf")->asArray())
			merged.push(c);
		*one = std::move(merged);
		out.put("description", "Generated from the model's command table and the plug-in's (deskHost), P6: every command the page may send.");
		return out;
	}
}
