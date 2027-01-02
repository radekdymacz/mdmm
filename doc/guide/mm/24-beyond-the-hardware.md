# 24. Beyond the hardware
<!-- summary: What the editor does that the Monomachine itself does not have, or does in its own way. -->

The editor plays your Monomachine ROM or its own built-in engine, and adds a few things around them. This chapter describes them.

## TWO ENGINES

The editor has two engines. **EMU OS 1.32B** runs the real Monomachine operating system from your ROM. **NATIVE ENGINE (BUILT-IN)** is our own engine. It needs no ROM and is part of the editor. It has the same machines, controls and pages, so everything you see works in the same way.

The built-in engine sounds close to the original. It is not the same to the last detail, so play a project through before you change its engine. It also uses much less of the processor.

1. Open the engine menu, from the engine's name at the left of the LCD.
2. Choose **NATIVE ENGINE (BUILT-IN)**. The LCD reads NATIVE ENGINE.
3. Choose **EMU OS 1.32B** to go back to your ROM.

If you have edits that are still on their way to the machine, the change waits for them. Each engine keeps its own kits, patterns and songs, so a change of engine takes nothing with it and loses nothing. The project remembers which engine it plays. With a ROM in place and no choice made, the editor plays the ROM.

To use the ROM for the first time, choose **LOAD ROM** in the engine menu. See the installation guide. When you remove the ROM, the built-in engine plays.

### What the built-in engine does not do

- **UNDO KIT** is off. The editor's own undo works as with the ROM.
- Live recording does not record the notes of MIDI tracks or of **Multi trig**.
- In **Poly** the arpeggiator does not play on the notes you play.
- A MIDI track does not hear a step lock on a value of its LFOs.
- The machine's own LCD screens and menus do not exist, so a control that would press the machine's keys for you is off. It says why.

## SIXTEEN TRACKS
<!-- rows: MM-X30 @c232f7 -->

The Monomachine has six synth tracks. The built-in engine has sixteen, because it has none of the machine's limits. Tracks 1 to 6 are the machine's own and work as they always did. Tracks 7 to 16 are extra synth tracks. The ROM and the **HW MIDI** engine keep six.

1. Choose **NATIVE ENGINE (BUILT-IN)** in the engine menu. The rail shows sixteen tracks.
2. Click track 7 on the rail. It is empty until you use it.
3. Click the **Kit** tab and choose a machine for it. The extra tracks have the same machines, pages, LFOs and assigns as tracks 1 to 6.
4. Click the **Pattern** tab and draw notes. Press {key:play-stop}. The track plays with the others.

**Mix**, **Perform**, **Song** and **Mapping** show all sixteen as well: levels, mutes, solo, song mutes and transposes. Tracks 7 to 12 have their own 62 rows of parameter locks, and so do tracks 13 to 16. They take none from tracks 1 to 6.

The kits, patterns and songs you have do not change. Their extra tracks are empty, and they sound as before.

### What the machine cannot take

A real Monomachine has no place for tracks 7 to 16. When you export SysEx or send to the machine, tracks 1 to 6 go and the editor says that the others stay behind. Save the project to keep them. A SysEx kit you import has six tracks, so it empties tracks 7 to 16 of the slot it goes to.

An editor from before 1.0 RC5 opens such a project with tracks 1 to 6. When you save there, the extra tracks are lost.

### Differences from tracks 1 to 6

- Tracks 7 to 16 have no MIDI channel of their own. To play one from a keyboard, select it and play on the AUTO channel.
- **MIDI Learn** and the automation of a DAW reach tracks 1 to 6 only.
- The six separate outputs of the plug-in are shared: tracks 7 and 13 go with track 1, 8 and 14 with track 2, and so on.
- The phone version shows them in its own layout.

## EXTRA EFFECTS ON OR OFF

The editor adds sounds and effects that the Monomachine does not have. They are on. If you want the instrument as it was made, switch them off.

1. Open the engine menu, from the engine's name at the left of the LCD.
2. Choose **EXTRA EFFECTS**. The state at its right changes from ON to OFF.

Off, these are not on the page and not heard:

- Sound B of a track, with **BLEND** and its movement.
- **DRIVE**, **CHORUS**, **REVERB** and the noise and tape controls under the tracks.
- **VOICES**, and chords from keys held together on a track. **Poly** works as on the machine.
- Tracks 7 to 16, and the REC-PLAY machine with its recordings.
- The finished sounds that are made of these.
- **App LFO** and **Random** on the **Control** page.

Your kits and patterns keep all of it. When the kit that plays uses some of it, the **Kit** page says what, under the tracks, with **Turn on**. Undo, GEN, the libraries, names and SysEx work the same with it on or off.

It is your setting and not the project's, so a project you open does not change it. With your ROM only **App LFO** and **Random** are added, so only they go. On the web pages one switch goes for the Machinedrum, the Monomachine and the phone page in the same browser. The Machinedrum and the Monomachine apps each have their own.

NOTE: Off, a new sound put on a track still replaces the whole sound there, sound B too. **Undo** brings it back.

## MACHINE MEMORY
<!-- rows: MM-X01 @77a95b -->

A Monomachine keeps what you save when you switch it off: its kits, patterns, songs and globals stay in its memory. The editor does the same. When you save on the machine, the editor writes what you saved to a file on your computer, slot by slot. A new session starts from factory memory with the saved slots put back in.

Only a save writes the file: a kit, pattern, song or global stored into its slot. That is SAVE KIT, a change to a pattern (the machine stores pattern edits as you make them), SAVE SONG, a change to a global, a SysEx dump the machine takes in, a storage image you load. It makes no difference whether you save in the editor or on the machine's own keys. The editor writes the file a second or two after the save. Turning a knob, automation from a DAW and changes to the kit that plays that you have not saved write nothing, and neither does playing. In a DAW the machine follows the DAW's clock; that setting is never saved.

A new session is a new plug-in in a DAW project, a new DAW project, or a start of the standalone editor. It has every slot you saved, wherever you saved it. The standalone editor also keeps the kit that played when you quit it, with its unsaved changes.

NOTE: A DAW project keeps its own memory. When you open a saved project, the machine starts with the memory of that project, not with the file. A save you then make in that project goes to the file too, and only the slot you saved.

### Start from factory memory

1. Choose **RESET MACHINE…** in the engine menu, the drop-down at the left of the LCD.
2. Click **Start from factory memory…**. The editor asks a second time.
3. Click **Start from factory memory**. The machine restarts with its factory memory, as on a new install, and the saved memory file is deleted. This takes a few seconds.

New sessions now start from factory memory until you save again. The reset has no undo: click **Export SysEx…** in the question first to keep a way back.

### Turn it off

Choose **KEEP MEMORY** in the engine menu. The state at its right changes from ON to OFF, and new sessions start from factory memory. The editor no longer writes the file. The file stays, so when you turn it on again, new sessions start with the memory you saved before.

### Two editors at once

Two Monomachine editors open at the same time, in one DAW project or in two, share the same file. Each writes the slots it saves and leaves the others. When two editors save the same slot, the last save wins.

### When the file cannot be used

The file is written in one step, so a crash leaves the old memory or the new one. If the file is damaged, the machine starts from factory memory and the editor says so. It keeps the file beside the new one as machine-memory.unusable with the date and time in its name, and your next save writes a new memory file. If the file was written by a newer editor, the editor leaves it as it is and saves nothing over it. It says so; move the file away to save again.

If the editor cannot write the file, because the disk is full or the folder is read only, it says so and keeps the old file. It tries again at your next save and when it closes. Your saves stay in the session. The standalone editor starts with them next time, not with the old file, and writes them then.

The file is machine-memory.bin in the memory folder of the editor's data folder: Documents/Gearmulator Preview/Monomachine/memory. It holds the slots you saved, nothing else. It holds no firmware.

## FACTORY SONGS PLAY
<!-- rows: MM-X02 @4c9c09 -->

The songs of the factory memory are in the song slots of the editor, and they play.

1. Press {key:workspace-5}, or click the **Song** tab.
2. Click a song slot. It is only selected, and the machine keeps the song it has.
3. Click **Load**, or press {key:song-slot-load}. The machine takes the song while it is stopped, and the arrangement on the right shows its rows.
4. Click the **SONG** key in the middle of the page, so that the machine plays the song and not a pattern.
5. Press {key:play-stop}. The machine starts, the step moves and the song goes on to a later row. The output is not silent.
6. Press {key:play-stop} again. The machine stops.

Every factory song that holds rows plays this way. The arrangement follows the machine as it plays. See "LOAD SONG" in chapter 17.

## FACTORY PATTERNS PLAY
<!-- rows: MM-X03 @127e75 -->

The patterns of the factory memory are there too, A01 to H16.

1. Hold [⌥] and click the pattern field of the LCD. The pattern chooser opens.
2. Click the pattern you want. The machine goes to it and loads the kit it recalls.
3. Press {key:play-stop}. The step moves through the pattern and the output is not silent.
4. Press {key:play-stop} again, and pick another pattern.

Patterns that hold notes, spread over all 128, play the same way one after the other.

## GEN ROLLS A RHYTHM
<!-- rows: MM-X04 @aba97e -->

The machine has no such function: you set the hits by hand. **GEN** writes a rhythm and a melody for a track from a few settings. It writes ordinary trigs, so you can edit the result as any other.

1. Press {key:workspace-1}, or click the **Pattern** tab, and pick a track on the rail.
2. Click the die over the roll. The **GEN** window opens and names the track.
3. Choose **EUCLID**, which spreads the hits evenly, or **RANDOM**.
4. Drag a value, or click it to step it up and [⇧]-click to step it down. The notes change as you work, and you can play the pattern meanwhile.
5. Click **R** for a new variation. The round arrow puts the values back to where they start.
6. Click **Done** to keep the notes, or **Cancel** to put the old ones back.

**Hits**, **Steps** and **Rotate** make the rhythm. Under **Notes**, **Motion** says how the pitch moves: **OFF** keeps it, **STEP** walks through the scale and **LEAP** jumps. **Root**, **Scale** and **Range** set the notes it may use. The same **Seed** gives the same notes again.

{key:randomise-track} rolls a new variation without the window, and {key:randomise-all} rolls every track. Everything you do in the window is one undo step.

Tick **Keep** in the window and {key:randomise-all} leaves the track alone. A die with a lock in the rail marks a kept track. Point at another track in the rail and its die shows: click it to open the window for that track.

![The Kit workspace after a roll of GEN and MUTATE](shot:e2e-mm-gen-mutate-undo)

## MUTATE CHANGES A SOUND
<!-- rows: MM-X05 @13088d -->

The machine has no such function. **MUTATE** nudges the sound of the selected track at random. It sits at the top right of **Kit**.

1. Click the **Kit** tab and pick a track on the rail.
2. Click the die, **Randomise**. The sound changes. Click it again for another roll.
3. To keep the change to one part of the sound, click the keys **SYN**, **AMP**, **FLT**, **EFX** and **LFO**. Switch **FLT** on and **SYN** off, and only the filter moves. To add one group of values, click its title.
4. Drag the **Amount** value to say how far a roll goes.
5. Click **Undo** in the top bar, or press {key:undo}, to bring the sound back.

NOTE: A roll on **Kit** with {key:randomise-track} is always taken from the sound as it was before the trials, so repeated rolls do not wander off.

## CLEAR
<!-- rows: MM-X25 @4574fb -->

When you play with a sound, the round arrow at the top of **Kit** puts the selected track back as the kit's slot stores it. Its name is **Clear** to the kit's saved sound. The bin beside **Copy** is another key: see "Clear machine" in chapter 6. On a synth track it restores the machine, the seven pages, the level, the outputs and input, the assign rows, the key tracking, portamento and legato switches and the track the notes are forwarded to. On a MIDI track it restores the MIDI page. The other tracks, the multi envelope, MULTI TRIG and the kit name stay as they are. The kit library's **Reload** loads the whole kit again. The arrow does one track.

1. Click the **Kit** tab and pick a track on the rail.
2. Turn a few knobs. The arrow turns on.
3. Click the arrow. The values are the stored ones, and the key is off again.
4. Press {key:undo}. Your edits are back, and the key is on.

The arrow is off while the track is as stored. Saving the kit makes the saved sound the stored one.

## SOLO
<!-- rows: MM-X06 @9ed0e1 -->

**S** on a track plays that track alone. The mutes you had come back when you let go.

1. Click **S** on the strip of a track on **Mix**, or on its entry in the rail. The other synth tracks are muted.
2. Click **S** again. The mutes are as they were before.

The solo is saved with the project, in the DAW and in the standalone editor. Open the project again and the solo is on, the other synth tracks are muted, and the mutes you had before the solo come back when you end it.

## UNDO AND REDO
<!-- rows: MM-X07 @d80fd0 -->

The machine has no undo. Every edit of the editor can be taken back and done again, across kits, patterns and songs.

1. Make an edit, for example click an empty cell of the piano roll.
2. Press {key:undo}, or click **Undo**, the arrow to the left in the top bar. The edit is gone.
3. Press {key:redo}, or click **Redo**. It is back.

A drag, a paint or a run of rotates is one undo step. A SysEx import and the Empty reset are one step each: **Undo** writes back the kits, patterns and songs they overwrote. A global is not put back (chapters 19 and 20). A kit you leave without saving is kept as the machine's UNDO KIT: choose it in the kit library to get the edited kit back, still unsaved, in its own slot.

## TYPED VALUES
<!-- rows: MM-X08 @8e3474 -->

Instead of turning a value, you can type it.

1. Click the **Kit** tab and pick a track.
2. Hold [⌘] and click a value box, for example in the filter. A field opens over it with the value it shows. Press [ENTER] on a focused box and the field opens as well.
3. Type a number and press [ENTER]. The box shows it and the machine has it.
4. A number out of range is refused: the field stays and nothing is sent. Press [ESC] to leave the field with the value as it was.

A value that shows names, such as a waveform, takes a name. Type it in small letters if you like. A name the value does not have is refused, and the message lists the names it has.

With a value focused, press {key:value-up-down} to step it, and [⇧] for larger or finer steps. Double-click a box to put it back to its default. {key:undo} takes back a typed value in one step.

## THE STEP MENU
<!-- rows: MM-X09 @02465f -->

Right-click a step in the roll. A menu offers what a step can do: its trig, accent or slide, copy, cut, paste here, duplicate, clear and the fill of every second or fourth step from it.

1. Click the **Pattern** tab and pick a track.
2. Click an empty cell of the roll. A note is there.
3. Right-click the note. Its menu opens.
4. Choose **Slide**. The note slides.
5. Right-click the note again and choose **Copy**. Right-click an empty step and choose **Paste here**. The note lands there.

Each choice is one undo step. {key:deselect} leaves the selection, and {key:undo} takes the choices back in turn.

## SELECT, COPY AND PASTE STEPS
<!-- rows: MM-X10 @19ed49 -->

You select steps with the mouse and copy, paste and clear them, in one track or in several.

1. Click the **Pattern** tab and pick a track that has a note.
2. Hold [⌘] and click a note in the roll. It is selected. Hold [⌘] and drag to select a block of steps. Hold [⌘] and [⇧] and click a step of another track to take that track in.
3. Press {key:copy}, or click **Copy** over the roll.
4. Hold [⌘] and click an empty step. Press {key:paste}, or click **Paste**. The block lands there from its first step and track.
5. Press {key:duplicate} to repeat the block right after itself.
6. Click **Clear**. Only the selected steps are cleared.
7. Press {key:deselect} to leave the selection, and {key:undo} for each step you took.

To paste into several tracks, copy the steps, hold [⇧] and click the headers of the other tracks to mark them, and press {key:paste}. All of them take the copy, and the rest of their pages stays as it was. A paste puts the steps on the page you look at, not on the first page of the track.

The keys of the computer reach the operating system as well: {key:copy} and {key:paste} work from the keyboard as with the mouse.

## COPY, PASTE AND CLEAR WHAT
<!-- rows: MM-X11 @d7f942 -->

The machine's super copy and super clear choose the parts of a track to take. The editor has the same in its **what** menus.

![The Copy what window](shot:mm-copy-what)

1. Click the **Pattern** tab and pick a track that has notes.
2. Click the chevron beside **Paste** over the roll and choose **Copy…**, or press {key:copy-what}.
3. Tick the parts to take: **Notes**, **Slide**, **Swing**, **Arp**, **Transpose**, **Machine + sound** and the others in the list. Click **Copy**.
4. Pick the other track on the rail.
5. Click the chevron again and choose **Paste…**, or press {key:paste-what}. Click **Paste into 1 track**. The parts you ticked are the first track's.
6. Press {key:undo}. The whole paste is one undo step.

To clear parts, press {key:clear-what}, tick **Notes** alone, and click **Clear**. The notes go and the slides stay.

## DROP A FILE ON THE WINDOW
<!-- rows: MM-X12 @6d7e0c -->

Drop a SysEx file on the window of the editor, and the import window opens with a preview of it. It is the same as **IMPORT SYSEX…** in the engine menu. See "FILE" in chapter 19.

1. Drag a .syx file from your computer onto the window of the editor. The import window opens with the preview of the file.
2. To leave it, click **Cancel**. The window closes and nothing is sent.

## SYSEX IMPORT WITH A PREVIEW
<!-- rows: MM-X13 @3fc927 -->

The machine takes a SysEx dump without showing you what is in it. The editor lets you look inside the file before it sends anything.

1. Choose **IMPORT SYSEX…** in the engine menu.
2. Read the preview. It has a tab for each kind and a grid of the slots.
3. Tick the kinds you want, and choose where each one goes with the **Place** row.
4. Click **Import**, or **Verify only** to compare without writing. A report says what happened to each slot.

The tick **Read back and compare** beside **Verify only** decides whether the import reads the slots back after it sends them. The full procedure is in "FILE" in chapter 19.

## NOTES FROM A MIDI KEYBOARD LIGHT THE TRACK
<!-- rows: MM-X14 @4d05b2 -->

The track you play lights up. The number of the track on the rail and its light on **Mix** show it while a note is held.

1. Click the **Perform** tab.
2. Hold a key of the keyboard on the page with the mouse. The key is lit. Let go and it goes dark.
3. Hold [A] on the computer keyboard. Its key is lit while you hold it.
4. Play a MIDI keyboard on a channel the machine plays. The keys of the notes you hold are lit, and each goes dark when you let go of it. On a channel the machine does not play, none is lit.

## THE SELECTED TRACK FOLLOWS THE LAST TRACK PLAYED
<!-- rows: MM-X26 @dde272 -->

The machine has no such function. With it on, the track you select changes to the last synth track you played from a MIDI keyboard. It is off until you turn it on, and the project keeps the choice.

1. Open the engine menu and choose **FOLLOW PLAYED TRACK**. The state at its right changes from OFF to ON.
2. Play a MIDI keyboard on the channel of track 4. Track 4 is selected.
3. Play it on a channel no synth track plays. The selection stays where it was.
4. Choose the entry again to turn it off.

A track's channel is the base channel plus the track's number, inside the CHANNEL SPAN of the global. The keys of the computer keyboard never move the selection. With the HW MIDI engine it does nothing, since the port then carries the machine's own MIDI. While a question is open, or LEARN waits for its note, the selection stays where it is.

## A DUMP FROM THE DAW WITHOUT SYSEX RECV
<!-- rows: MM-X28 @42337f -->

The machine takes a kit, pattern, song or global dump only on GLOBAL > FILE > SYSEX RECV. The editor's **AUTO RECEIVE** takes it on any screen, as the Machinedrum does: a dump that reaches the editor on its MIDI in (a MIDI track in the DAW, a Max for Live device, a librarian sending to the standalone) lands on the machine by itself. It is on until you turn it off, and the project keeps the choice. A project saved by 0.8 or earlier has it on.

1. Send a kit, pattern, song or global dump from the DAW to the editor. The editor opens SYSEX RECV on the machine, sends the dump as **IMPORT SYSEX…** does, and goes back to the main screen a few seconds later. A message names what went.
2. Press {key:undo} to put back what the dump replaced. A burst of dumps is one step.
3. To have the machine's own behaviour (a dump outside SYSEX RECV is dropped), open the engine menu and choose **AUTO RECEIVE**. The state at its right changes from ON to OFF. Choose it again to turn it back on.

The machine plays on while it takes the dump. A dump into the kit that plays replaces your unsaved edits of that kit, as on the machine. With the HW MIDI engine it does nothing: open SYSEX RECV on the machine yourself.

## THE CPU METER AND THE SPEED-UPS
<!-- rows: MM-X15 @9cd295 -->

The machine has no such function. The emulation needs processor time, and the CPU meter at the right of the top bar, after the version, shows how much of the audio time it takes.

![The CPU meter](shot:mm-cpu-details)

1. Press {key:play-stop}. While the machine plays, the meter moves.
2. Click the meter. Its details open under it: the average, the worst block, the speed of the machine, the rate and block size, the speed-ups, and whether the editor runs native or under Rosetta.
3. Press [ESC] to close the details.

The speed-ups make the emulation use less time. The sound stays nearly the same: they do not aim at the same signal to the last bit. They are on by default. To switch them, choose **Speed-ups** in the editor's menu, under **Help** and **Developer**, or in the details of the meter. One part of them changes at the next start of the editor. **Speed-ups (each)…** in the details lists every one of them to switch alone.

### What to expect

On one Mac with Apple silicon, the ROM engine took about 25 % of the audio time while a pattern played, and the built-in engine about 2 %. Other computers differ. Intel Macs, Windows and Linux are not measured yet. If the sound breaks up, use a larger block size or the built-in engine.

## THE OUTPUT METER AND VOLUME
<!-- rows: MM-X16 @97a60e -->

At the right end of the LCD, two bars show the level of the left and right outputs, and a volume line sits beside them.

![The output meter and volume](shot:mm-lcd)

1. Drag the volume line down. A readout under the LCD says the level while it changes, for example -6 dB, and goes a moment after you let go.
2. Scroll a notch up. The volume rises by 1 dB.
3. Drag it to the foot to switch the output off.
4. Double-click it to put it back to 0 dB.
5. Press {key:play-stop}. The bars follow the peaks of the output.

## THE EDITOR'S MENU
<!-- rows: MM-X17 @bea6bb -->

Right-click the empty part of the header, or the track rail. The editor's menu opens, with the editor and its version as its title. It holds the zoom of the page, the updates and **Help**. Under **Help** are the log folder, **Save Diagnostics…** and the **Developer** switches. **Save Diagnostics…** asks where to save and writes one zip: the editor's log, its version and your system, your audio and MIDI setup, the editor's settings and the last performance capture, never a ROM, the machine's memory, a project or a sample. Send that zip with a bug report. It also works when the page does not start: right-click the empty window.

1. Right-click the header. The menu opens.
2. Move to **Zoom** and press the right arrow. Its steps open, with the first one focused. Click a step. The menu closes and the page zooms.
3. Right-click again. **Zoom** names the new step.
4. Choose **Updates**, then **Check Daily**. Open **Updates** again: the tick of **Check Daily** has turned.
5. Press [ESC] to close a submenu. Press [ESC] again to close the menu.

The keys {key:zoom-in}, {key:zoom-out} and {key:zoom-reset} zoom as well.

## THE KEYBOARD VIEW
<!-- rows: MM-X18 @5e9968 -->

The keyboard view shows a drawn keyboard with the words of each key, and a search.

1. Press [?], or click the **?** key in the top bar. The view and the list of keys open.
2. Look for a key, or type in the search to find it.
3. Press {key:keys-help-close} to close it.

## THE COMPUTER KEYBOARD PLAYS
<!-- rows: MM-X19 @be07ca -->

The letter keys play the selected track from any workspace.

1. Click the **Pattern** tab and pick track 1 on the rail.
2. Press [A]. Track 1 plays a note.
3. Press [W], [T] and [P] for the black keys. [A] and [S] are still the white keys C and D.
4. Press {key:octave-down} or {key:octave-up} to move the octave, and {key:velocity-down} or {key:velocity-up} for the velocity.

On the Monomachine Editor [T] is a black key, so tap tempo is [B].

## THE FIRMWARE BY EM

There is an unofficial firmware for the Monomachine, made by em and not by Elektron. It is a patch of OS 1.32B (build 26910). The editor can run it beside the original. The editor does not include it and does not offer it for download: you need your own OS 1.32B image and the patch file that em published.

1. Choose **LOAD ROM** in the engine menu. Your OS 1.32B image must be in place.
2. Choose the patch, a `.zip` file. The editor puts it on a copy of your image. Your OS 1.32B file is not changed.
3. The machine starts on the new firmware. **LOAD ROM** lists both. Click the other one to change.

With this firmware each track of a pattern can have a length and a speed of its own. On the **Pattern** page <LEN> and <SPD> read MIX where the tracks differ, and the tip lists the value of each track. A click on <LEN> or <SPD> sets all tracks. A new speed starts at the next PLAY or the next pattern change.

- The editor cannot set the length or the speed of one track alone, or the speeds 1/2X, 1/4X and 1/8X. It shows them, and copies them with the pattern.
- It shows them for the pattern that plays, not for the others.
- **Export SysEx…** does not hold them.
- There are 12 songs in place of 24, because the firmware uses the space of the others.
- The firmware keeps a machine memory of its own.
- Open a project on the firmware that saved it. On OS 1.32B its songs 13 to 24 would hold data of this firmware.

## ABLETON LINK
<!-- rows: MM-X29 @730939 -->

The Monomachine has no such function. With Ableton Link the editor, the Machinedrum Editor, Live and other Link apps on your network share one tempo and one beat, and start and stop together. The function is in the standalone apps. A plug-in follows its host.

1. Click <TEMPO> in the LCD. The **TEMPO** window opens.
2. In the **Sync** row click **LINK**. The LCD shows LINK and the number of other apps it has found. On a narrow window it shows a light only.
3. Do the same in the other editor. In Live, switch on Link and **Start Stop Sync** in the settings.
4. Press {key:play-stop} in one of them. The others start with it. The machine starts at the next bar.
5. To leave, click **INT** or **EXT** in the **Sync** row. The machine gets its own clock settings back.

LINK stays on until you switch it off. macOS asks once for access to the local network. Allow it, or the apps cannot find each other.

While LINK is on there is no pause and no tempo nudge, and you cannot play from a row of a song. The tempo changes of a song are ignored. The patterns and songs of the two editors do not follow each other.

NOTE: LINK does not work with the **HW MIDI** engine. The key is off there and says why.

## TAP TEMPO
<!-- rows: MM-X20 @01c5fb -->

Tap a key to the beat and the editor takes the tempo you tap.

1. Press {key:tap-tempo} five times, about half a second apart. The tempo follows, for example 119 BPM.
2. {key:tap-tempo-shift} does the same. The key works on every workspace.

The tempo is the average of your last taps.

## PATTERN QUEUE AND CHOOSER
<!-- rows: MM-X21 @16d11e -->

The pattern chooser shows all 128 patterns, A01 to H16, in eight banks, with each pattern's length and the kit it recalls. Empty ones read EMPTY.

![The pattern chooser](shot:mm-pattern-chooser)

1. Hold [⌥] and click the pattern field of the LCD. The chooser opens.
2. Press a letter, A to H, or click a bank key. The selection moves to that bank.
3. Click a pattern. The machine goes to it, and loads its kit.
4. Press [ESC] to close the chooser.

While the machine plays, a pattern you choose is queued. Click **›** on the LCD and the next pattern waits. It starts at the end of the pattern you hear. Hold [⇧] and click to go at once. With the machine stopped, a click goes there at once.

In the chooser you can copy a pattern, clear it and paste a copy of another into it. Each is one undo step, and a clear asks first.

## KIT AND SONG SLOTS
<!-- rows: MM-X22 @5a28da -->

The kit library and the song slots work with the same keys: load, copy, paste, rename and clear a slot. Each can be undone.

![The song slots](shot:e2e-mm-song-slots)

### Kits

1. Hold [⌥] and click <KIT> on the LCD. The kit library opens.
2. Click a kit. It loads. Hold [⌥] and click to select a slot without loading it.
3. Click **Copy**, hold [⌥] and click another slot, and click **Paste**. Press {key:undo} and the slot is back as it was.
4. Click the name of the selected slot, type a name and press [ENTER]. The editor asks before it writes. Or press {key:lib-rename}.
5. Press {key:lib-clear} and answer the question. The slot is cleared. A kit you leave without saving is kept as the UNDO KIT.
6. Press [ESC] to close the library.

### Songs

1. Click the **Song** tab.
2. Click a slot to select it. Click **Load** to give its song to the machine.
3. Click the name of the selected song, or press {key:song-slot-rename}, type a name and press [ENTER].
4. Click **Copy**, select another slot and click **Paste**. No question is asked. You can also drag a slot onto another to copy it.
5. Select a slot, choose **Save to…**, type a name and press [ENTER]. The machine's song goes into that slot.
6. Click **Clear**. The editor asks first. Answer it, and the slot is empty. {key:undo} brings the song back.

## PIANO ROLL
<!-- rows: MM-X23 @8451a9 -->

The roll on **Pattern** draws notes with a length and moves them. There is no mode to switch: it always draws. It writes the same step data as the machine's own entry.

![The piano roll](shot:mm-roll-draw)

1. Click the **Pattern** tab and pick a track.
2. Click the key with the note on it, over the roll, until it reads 1/16.
3. Click an empty cell. A note of that length is there, and a NOTE OFF on the step after it, so that it does not run into the next note.
4. Click it to 1/8 and click another cell. The note is two steps long.
5. Drag the end of a note over more steps to make it longer. It then lasts up to the next note.
6. To paint, press an empty cell and drag sideways. Every step you cross gets a note at that pitch. Hold [⌥] and drag over them to erase them. Each paint or erase is one undo step.
7. Drag the body of a note four steps right. It moves, with its NOTE OFF. Drag it up or down to change its pitch.
8. Click the note to delete it. Its NOTE OFF goes too, and the note before it runs on.
9. Hold [⌘] and drag over steps to select them, then press {key:delete} to remove what is selected.
10. Press {key:undo} for each step you took.

The keys at the left of the roll play the track. A key is lit while you hold it with the mouse, with the computer keyboard or with a MIDI keyboard, as on **Perform**.

In the **Trans** tab, click a key of its keyboard to set the transpose of the track. On a MIDI track the length is a number of ticks: a 1/16 note is 6, and three steps are 18.

## WHAT YOU DRAW IS WHAT PLAYS
<!-- rows: MM-X24 @4a402a -->

What you enter in the sequencer is what the machine plays. The notes you draw reach the machine, and when you clear the pattern the machine plays silence.

![Four notes drawn in an empty pattern](shot:mm-real-sequence-drawn)

1. Click the **Pattern** tab.
2. Click the pattern field of the LCD and pick a pattern with no notes.
3. Pick track 1 in the rail.
4. Click four cells of the piano roll. Each click draws a note.
5. Press {key:play-stop} and let the pattern run. The position moves through the pattern and the output is not silent.
6. Press {key:play-stop} to stop. Press {key:clear-pattern}. The pattern is cleared and the notes are gone.

7. Press {key:play-stop} again. The position moves through the pattern and the machine plays silence.

## MIDI LEARN
<!-- rows: MM-X27 @f977df -->

The Monomachine has no such function. With MIDI Learn a knob or fader of your controller moves any value of the editor, on any track. The machine's own CC map stays for everything you do not map.

1. Click the **Control** key in the Setup group, right of **Learn**, or press [6]. Click it again to leave.
2. Press **Learn** (L). The key lights.
3. Click a value, for example the **DEC** of the amplifier on track 1.
4. Turn a knob on your controller from one end to the other and back. The mapping is made, and the knob now moves that value.
5. To reverse a mapping, select it in the list and click the INV key. To remove it, click the × key.
6. Press [ESC] to leave Learn.

Every value of the page can be learned. Values that belong to no track are learned too: the **tempo**, the **master tune** on the Global page, the five values of the **multi envelope** on the Perform tab and the **SWG** value of the playing pattern. So are the **transpose** of the pattern and of each track (with its scale and key), everything of the **arpeggiator** (play, mode, range, speed, octave jump, length, the envelope switches and the value of each of its steps), the **assign** table of each synth track (the page, destination and amount of every row, and mirror, HPF and LPF) and every value of the six **MIDI tracks** (the MIDI page, the four CC numbers and the channel). Click one in Learn as you would a track value. On the Control page they have a column of their own, **FX**, at the right of the matrix. To add one without learning, choose **Global values** in the first list under **Add**, then the value in the second. A learned CC moves the value as a click on the page does, and a turn of a knob is one undo step. A choice, such as an arpeggiator mode or an assign page, is learned over its entries: the CC spreads across the list. The effects of a synth track are on its EFX page and are learned like any other track value. Names cannot be learned.

A button that sends 127 and 0 is learned as the highest and lowest value. A value takes control changes only. A project holds 128 mappings at most, and they are saved with it. A learned CC wins over the machine's own CC on that channel: the page says what it hides, for example "Overrides the machine's CC 21 on channel 1: T1 DEC", and removing the mapping gives the CC back. Learn is off while the **HW MIDI** engine is in use, and the page says why.

### Press the editor's keys from a pad

A pad, a button or a key of your controller can press a key of the editor.

1. Press **Learn**.
2. Click the key on the page: play, record, the arrows beside the pattern's name, or a track's mute.
3. Press the pad once. A message names the note or the CC, its channel and the key.

Play starts and stops. A mute goes on with one press and off with the next. On the Control page the list **Global values** holds more of them: **PLAY** and **STOP** apart, **PATTERN 1** to **PATTERN 16** of the bank that plays, and **T1 SELECT** to **M6 SELECT**, which show that track on the page.

A pad that presses a key of the editor no longer plays the machine with that note. The INV key makes a button act on its release. A note has no INV key.
