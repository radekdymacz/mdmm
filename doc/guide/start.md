# Install and first start
<!-- summary: Install the editors, choose the built-in engine, your ROM or a real machine, use them in a DAW. -->

Everything a first-time user needs for the Machinedrum Editor and the Monomachine Editor. Tested on macOS (Intel and Apple silicon builds, macOS 12 or later). Windows x64 and Linux x64 builds are available but not tested yet.

## Getting started

1. [Download](/get/) the installer for your machine. Each installer holds the standalone app, the VST3 and the AU.
2. Double-click the `.pkg`. It is not notarised by Apple, so macOS 15 and later blocks it. Open **System Settings → Privacy & Security**, scroll down to the message about the installer, click **Open Anyway** and confirm with your password or Touch ID. Right-click → Open no longer works for installers.
3. At **Destination Select** choose **Install for all users** (needs an administrator) or **Install for me only**. The app goes to `/Applications` or `~/Applications`. The plug-ins go to `/Library/Audio/Plug-Ins` or `~/Library/Audio/Plug-Ins`.
4. Open **Machinedrum Editor** or **Monomachine Editor** from Applications. After a short start-up picture the editor is ready to play on its built-in engine.
5. If you have the ROM of your machine, add it next. If not, go on to "Workspaces".

## Add your ROM

Without a ROM the editors play a built-in engine of our own. With a ROM they run the machine's real firmware. You bring your own: **Machinedrum OS 1.63** or **Monomachine SFX-60 OS 1.32B**, an 8 MiB image. No firmware is included, and we cannot supply it or link to it: use the image from your own machine or your own source. A `.syx` file is not firmware, and the editor does not receive one: import it after the ROM is in, by dropping it on the window or with **IMPORT SYSEX…** in the engine menu.

1. Open the editor. Click the engine's name at the left of the LCD and choose **LOAD ROM**. A card opens.
2. Click the large area on the card: **Choose your Machinedrum OS 1.63 ROM (.bin or .zip, 8 MB)** (for the Monomachine, **Choose your Monomachine SFX-60 OS 1.32B ROM**). Under it, **Click here to choose the file**. The file chooser opens. Pick the `.bin`, or a `.zip` that holds it. On macOS you can also drop the `.bin` or `.zip` onto the window; a dropped `.syx` opens the SysEx import window and dropped samples go into the Sampler. On Windows and Linux use the file chooser.
3. The editor checks the file and copies it into its ROM folder: on macOS `~/Documents/Gearmulator Preview/Machinedrum/roms/`, on Windows `Documents\Gearmulator Preview\Machinedrum\roms\` (or the `Monomachine` folder). The firmware stays on your computer and is sent nowhere. The machine then starts, which takes 10 to 15 seconds.

You can also copy the image into that folder yourself. On the card, the links **Show the ROM folder** and **Check again** open the folder and look again. A file that is the wrong OS or a damaged dump is refused, with the reason on the card. [ESC] closes the card.

**Several ROM files.** The ROM folder can hold as many images as you like, under any names. The editor never deletes, overwrites or renames a file in it: a file you choose is added beside the others, and a file that is already in the folder is used where it is. Each plug-in instance runs one image. **LOAD ROM** in the engine menu shows the one that runs and lists the others as **Use** links; click one and the machine restarts on it, with your project. The choice is saved with the project, so each project starts on its own image. A project that names an image you have since moved starts on the one the editor finds first. Only an exact copy of the supported OS counts as a ROM: a changed copy is not listed, and is not touched.

**Where your own SysEx goes.** Dumps you send to the machine are kept in the machine memory, a separate file per editor (`memory/machine-memory.bin` in the editor's data folder), not in a ROM file. Copying a ROM does not make a second memory. Save a set of dumps as a `.syx` or in a project instead.

To take an image out of use, **LOAD ROM** then **Remove**. The file is moved into a folder called `removed` inside the ROM folder; nothing is deleted, and you can move it back. If another image is in the folder the machine restarts on it, otherwise the built-in engine plays. Your project stays. A project made on a ROM keeps its ROM data while the built-in engine plays, and in a DAW the automation and the editor setup too. All of it is back when the ROM is.

**The X.14 update (Machinedrum).** **LOAD ROM** also takes the published X.14 update and puts it on a copy of your OS 1.63 image. See "MACHINEDRUM OS X.14" in chapter 17 of the Machinedrum guide.

**The firmware by em (Monomachine).** **LOAD ROM** also takes the patch that em published, which is not by Elektron and not part of the editor, and puts it on a copy of your OS 1.32B image. See "THE FIRMWARE BY EM" in chapter 24 of the Monomachine guide.

## Choose the engine

The **engine menu** in the editor's header chooses what the editor drives.

- **NATIVE ENGINE (BUILT-IN)**. Our own engine, part of the editor. It needs no ROM and little of the processor. It sounds close to the original, not the same to the last detail.
- **EMU OS 1.63** (Monomachine: **EMU OS 1.32B**). The real firmware runs inside the editor. It needs the ROM above. With a ROM in place this is the engine a new project starts on.
- **HW MIDI** (beta). The editor drives your own machine over MIDI. Choose its MIDI in and out in **AUDIO/MIDI…** in the same menu (also the [,] key). Until the machine answers, the editor dims and a card offers AUDIO / MIDI or a return to the emulator. It has so far only been tested against the emulator, not a real machine.

The built-in engine and the ROM keep their own kits, patterns and songs. You can change between them at any time, and the project remembers which one it plays. See "TWO ENGINES" in the last chapter of each guide.

The menu is one list in four groups:

- **Engine**: the engines above. The one that plays is marked.
- **Files**: in the standalone editor **OPEN PROJECT…**, **SAVE PROJECT** and **SAVE PROJECT AS…**; then **LOAD ROM**, **IMPORT SYSEX…**, **EXPORT SYSEX…** and, on the Machinedrum, **+DRIVE…**.
- **Settings**: **GLOBAL…**, **AUDIO/MIDI…** (in the standalone editor only) and the settings of the editor, such as **KEEP MEMORY** and **PLATE**. The state of a setting stands at its right. Click the line to change it.
- **Reset**: **RESET MACHINE…**.

![The engine menu](shot:md-engine-menu)

Over HW MIDI, some controls are disabled because the machine has no MIDI message for them. The editor says why. Use the standalone app for HW MIDI. In most DAWs the plug-in has no MIDI output to the machine, so HW MIDI is disabled there.

## Save your work

A project holds the whole machine: its kits, patterns, songs, globals and samples, and the settings of the editor. In a DAW the DAW's own project holds all of it, and the editor has no project files.

The standalone editor has a **File** menu in the menu bar and the same menu on the **FILE** key in its header. The three project entries are also in the engine menu, under **Files**.

- **New...** [⌘N] starts over. It asks first: **Save them first**, **Start new** or **Cancel**. With your own ROM it opens the questions of **RESET MACHINE…** instead. After it, **Save** asks for a new name.
- **Open...** [⌘O] opens a project. It replaces what the machine holds, so it asks first and offers to save yours.
- **Save** [⌘S] writes the open project. The first time it asks for a name. After that it asks nothing.
- **Save as...** [⇧⌘S] writes the project under another name. **Save** uses the new name from then on.
- **Import SysEx...** and **Export SysEx...** open the same windows as in the engine menu.

The files end in `.machinedrum` or `.monomachine`. A state saved with an earlier version opens with **Open...** too.

**Export as WAV…** in the same menu makes a sound file of the pattern or the song: 44.1 kHz, 24 bit, stereo. Choose how often the pattern plays, and how the file ends. **Loop** joins its own start without a gap. **Ring out** lets the last sounds end by themselves. The beat you hear plays on meanwhile. The entry is there while our own engine plays; with your own ROM, record the output instead.

The app also keeps your work by itself, every 30 seconds and when you quit. The last line of the **File** menu says when it did so last. The next start goes on from there. It does not change your project files: only **Save** and **Save as...** write those.

## In a DAW

After the installer, rescan plug-ins in your DAW. The plug-ins are called **Machinedrum Editor** and **Monomachine Editor** (by Future Native Audio), as VST3 and AU instruments. Up to 0.3.1 they were called Gearmulator MD and Gearmulator MM: the installer removes those, and projects saved with them open with the new names. If your DAW still lists the editor twice, delete the old-named `.vst3` and `.component` from `/Library/Audio/Plug-Ins` and `~/Library/Audio/Plug-Ins` by hand. The installer removes the copies it can show are its own. A copy of the original Gearmulator MD or MM may stay, because it could be the original plug-in, and the files of the `.dmg` are not removed at all. They follow the DAW's tempo and transport. The plug-in window shows the same editor. Without a ROM the plug-in plays the built-in engine too.

If a DAW will not load the AU, macOS may have quarantined it. In Terminal run:

`xattr -dr com.apple.quarantine "/Library/Audio/Plug-Ins/Components/Machinedrum Editor.component"`

Use `Monomachine Editor.component` for the Monomachine, and `~/Library/Audio/Plug-Ins/Components` if you installed for yourself only. Then rescan plug-ins.

**Logic Pro lists the editor twice, or loads the wrong one:** delete the old `GearmulatorMD.component` and `GearmulatorMM.component` from `/Library/Audio/Plug-Ins/Components` (and from `~/Library/Audio/Plug-Ins/Components`). The installer does not remove them. Then quit Logic and open it again so that it scans the plug-ins.

**Both editors open at once in Ableton Live:** Live shows only the selected track's plug-in windows while **Auto-Hide Plug-In Windows** is on, so picking the Machinedrum track hides the Monomachine Editor and the other way round. In Live, open Settings > Plug-Ins, turn **Multiple Plug-In Windows** on and **Auto-Hide Plug-In Windows** off.

## MIDI and sync

The editors answer to MIDI as the machines do. This part says how to get MIDI in and out, which messages travel, and how the tempo is shared. The chapters named below have the detail.

### Standalone: MIDI in and out

1. Open the engine menu and choose **AUDIO/MIDI…**, or press [,].
2. In the **MIDI** card switch on the input you play from. No MIDI input is on until you switch it on. The note under the **Input** row says why an audio input stays on NONE, for example when macOS has not been given microphone access.
3. Choose the **Output** that should take the machine's own MIDI. Leave it on NONE if you do not need it.
   The list follows the system: plug a MIDI device in or out and it appears or goes within a moment, with the panel open. An input you had switched on comes back on by itself when its device returns, and so does the output you chose. An input you switched off stays off.
4. Look at the **Monitor** row. **IN** counts what reached the editor from a port, **OUT** what it sent. Hover a number to see the types: notes, controllers, program changes, clock, transport.

A button pairs a Bluetooth MIDI device. The system opens its own pairing window.

**A loop warning** appears in red under the output when a virtual bus is on as an input and is also the output: an IAC bus on macOS, a loopMIDI port on Windows, Midi Through on Linux. What the editor sends then comes straight back in, and the sound can turn to noise. Switch the input off, or send to another bus. A real port, such as a USB interface or a machine, never gives the warning. To play the standalone from a DAW over IAC, use one bus to send to the editor and a second bus for its output, or leave the output on NONE.

**Windows:** a MIDI port belongs to one program at a time. A port that your DAW or another editor has open cannot be opened by the standalone, and the panel says so. Keep a port for each program, or use loopMIDI ports.

In a plug-in the host routes MIDI, so this panel does not exist there.

### What the machine sends

The machine's own MIDI out reaches the standalone's output, and in a DAW the plug-in's MIDI output. It carries notes, controllers, program changes, pitch bend, pressure, clock, start, stop and continue. It never carries SysEx: dumps and answers between the editor and the machine do not leave it. In HW MIDI mode nothing changes.

Clock and transport go out only when the machine is set to send them: **Tempo out** and **Ctrl out** in GLOBAL (Machinedrum, chapter 10; Monomachine, chapter 19).

### Notes and the key map

A note from a keyboard, a port or the DAW goes to the firmware's MIDI input, as it does on the real machine.

- **Machinedrum:** a note plays the track the Global key map gives it, when it arrives on one of the four channels that start at the base channel. A note on another channel plays nothing, so a DAW drum track on channel 10 needs the base channel set to 7, 8, 9 or 10, or its notes sent on channels 1 to 4. A change in GLOBAL > Map editor takes effect at once, and a note that is no longer mapped stops playing. With GRID RECORD on, host notes do not write steps.
- **Monomachine:** track t listens on the base channel plus t, as far as the channel span reaches. Six notes at one moment, one on each of the six channels, play six voices.

See chapter 10 of the Machinedrum guide and chapter 19 of the Monomachine guide.

### Program change

A program change selects a pattern when **Prg change in** is on (Machinedrum, in GLOBAL > Control) or always on the base channel (Monomachine). In a DAW a clip or an automation lane can send it. **Prg change out** makes the machine send one when you choose a pattern.

### Tempo: INT and EXT

**Tempo in** in GLOBAL > Sync decides who keeps the time.

- **EXT:** the machine follows the MIDI clock and transport. In a DAW it follows the host's tempo, loops and position, and the tempo shows as the host's. In the standalone it follows the clock that arrives at an input.
- **INT:** the machine runs on its own tempo. No clock from the host or a port reaches it, and the host's Play does not start it. Use it when you only play notes into the machine.

A new plug-in starts with EXT, and the project keeps what you choose. When the host stops, the Monomachine ends its held notes.

### Controllers and host automation

The machine answers to its own control change numbers (Machinedrum chapter 15, Monomachine chapter 22). In a DAW the same sound parameters are host parameters, per track, so a lane of automation moves a knob: synthesis, effects, routing, level and mute on the Machinedrum; synthesis, amplification, filter, effects, the three LFOs, level and mute on the Monomachine. Automation reaches the machine the way a control change does, and the knob follows.

## Workspaces

Each editor has five workspaces. Switch with the tabs, or with the keys [1] to [5].

### Machinedrum Editor

| Workspace | What it shows |
|---|---|
| [1] Pattern | The step grid for all 16 tracks, with trigs, accents, swing, slides and drawn parameter locks. One row of keys over the grid holds the tools. A lock needs a trig on its step: the Machinedrum (OS 1.63) keeps a lock on a step without a trig but never plays it, so there are no trigless locks as on the Monomachine. |
| [2] Kit | One track: its machine, effects, routing and LFO, grouped by function. |
| [3] Mix | A strip per track with a big level fader, then volume, pan, distortion, sends, output, mute and solo, and the four master effects. |
| [4] Sampler | Sample slots as waveform tiles, loading and auditioning WAV or AIFF files, and a RAM view of steps. |
| [5] Song | The arrangement: add patterns to the song, chain them and edit rows. Right-click a row for its menu. |

### Monomachine Editor

| Workspace | What it shows |
|---|---|
| [1] Pattern | A piano roll with a lock lane. Click to add a note of the length you pick (1/16, 1/8 …), drag a note's end to lengthen it and its body to move it; marks on a note (slide, swing, envelopes) show only where it differs, and are set in the step menu. |
| [2] Kit | One track's sound, grouped by function. |
| [3] Mix | Channel strips with amp volume, distortion, delay send and pan, a big level fader, and the routing into the buses. |
| [4] Perform | A big joystick with what it moves, the mutes, the multi envelope and the keyboard with its modes. |
| [5] Song | The arrangement: pick a song, add and edit rows. Right-click a row for its menu. |

### More to know

- **Icons**: rest the pointer on a key to read its name and its shortcut.
- **The shelf**: click the pattern or the kit on the LCD. 16 patterns and 16 kits open under the top bar, to change them with one click. [⌥]-click opens the full window.
- **New beat** [N] and **Duplicate** [⌥] [N], on the shelf: the next free pattern with a kit of its own, empty or as a copy.
- **Names**: click the name of a selected kit, song or +Drive slot and type.
- **GEN**, the die on Pattern: a rhythm generator per track. [R] rolls a new variation, [⌥] [R] does every track. One undo step.
- **MUTATE**, the die on Kit: vary a sound at random, then undo it.
- **IMPORT SYSEX…** and **EXPORT SYSEX…**, in the engine menu (the engine name at the left of the LCD): open a `.syx` and choose what to import, or save a backup.
- In a library, drag a kit (or pattern) slot onto another to copy it.
- **+DRIVE…** (Machinedrum, engine menu, with OS 1.63): snapshots of the whole machine and banks of samples, kept in the project.
- **Set up sampling** (Machinedrum, Sampler): one card that sets up the recorder and the player.
- **Trans** (Monomachine, Pattern): transpose with a clickable one-octave keyboard.

### How much of the processor it takes

On one Mac with Apple silicon, with a pattern playing, the ROM engine took about 20 % of the audio time for the Machinedrum and 25 % for the Monomachine, and the built-in engine about 2 %. Intel Macs, Windows and Linux are not measured yet. The **CPU** meter in the top bar shows the figure on your computer.

### Known limits

- The built-in engine cannot do a few things of the real firmware, such as **UNDO KIT**. The last chapter of each guide lists them.
- Over HW MIDI you can send a WAV or AIFF to a sample slot when the MIDI port can send SysEx. Samples cannot be read back, so there are no waveforms and no audition. Live recording and chains need the emulator.

## Uninstall

Delete the three bundles of each editor. Your ROM and your settings are not touched. Up to 0.3.1 the plug-ins were called Gearmulator MD and Gearmulator MM: delete any of those left in the same folders too.

| Format | Files |
|---|---|
| App | `Machinedrum Editor.app` and `Monomachine Editor.app` in `/Applications` (or `~/Applications`) |
| VST3 | `Machinedrum Editor.vst3` and `Monomachine Editor.vst3` in `/Library/Audio/Plug-Ins/VST3` (or `~/Library/Audio/Plug-Ins/VST3`) |
| AU | `Machinedrum Editor.component` and `Monomachine Editor.component` in `/Library/Audio/Plug-Ins/Components` (or `~/Library/Audio/Plug-Ins/Components`) |

## Report a fault

Right-click an empty part of the header and choose **Help**, then **Save Diagnostics…**. It writes one zip with the editor's log, its version and your system, your audio and MIDI setup, the settings and the last performance capture. It never holds a ROM, a project, a sample or the machine's memory. Send it with a line on what you did. It works from an empty window too.

Questions or bugs: [contact](/contact/). Release notes: [every version](/releases/).
