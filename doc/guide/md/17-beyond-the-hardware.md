# 17. Beyond the hardware
<!-- summary: What the editor does that the Machinedrum itself does not have, or does in its own way. -->

The editor plays your Machinedrum ROM or its own built-in engine, and adds a few things around them. This chapter describes them.

## TWO ENGINES

The editor has two engines. **EMU OS 1.63** runs the real Machinedrum operating system from your ROM. **NATIVE ENGINE (BUILT-IN)** is our own engine. It needs no ROM and is part of the editor. It has the same machines, controls and pages, so everything you see works in the same way.

The built-in engine sounds close to the original. It is not the same to the last detail, so play a project through before you change its engine. It also uses much less of the processor.

1. Open the engine menu, from the engine's name at the left of the LCD.
2. Choose **NATIVE ENGINE (BUILT-IN)**. The LCD reads NATIVE ENGINE.
3. Choose **EMU OS 1.63** to go back to your ROM.

If you have edits that are still on their way to the machine, the change waits for them. Each engine keeps its own kits, patterns and songs, so a change of engine takes nothing with it and loses nothing. The project remembers which engine it plays. With a ROM in place and no choice made, the editor plays the ROM.

To use the ROM for the first time, choose **LOAD ROM** in the engine menu. See the installation guide. When you remove the ROM, the built-in engine plays.

### What the built-in engine does not do

- **UNDO KIT** is off. The editor's own undo works as with the ROM.
- The machine's own LCD screens and menus do not exist, so a control that would press the machine's keys for you is off. It says why.
- The +Drive and OS X.14 belong to the ROM engine.

## EXTRA EFFECTS ON OR OFF

On the Machinedrum the editor adds one thing to the sound that the machine does not have: the app modulators **App LFO** and **Random** on the **Control** page. They are on. For the instrument as it was made, open the engine menu and choose **EXTRA EFFECTS**. The state at its right changes from ON to OFF. The modulators are then not on the page and move nothing. The project keeps them, and they are back when you turn it on again.

It is your setting and not the project's. On the web pages the same switch goes for the Monomachine, which has more of its own: see chapter 24 of its guide.

## MACHINE MEMORY
<!-- rows: MD-X01 @152d0b -->

A Machinedrum keeps what you save when you switch it off: its kits, patterns, songs, globals and samples stay in its memory. The editor does the same. When you save on the machine, the editor writes what you saved to a file on your computer, slot by slot. A new session starts from factory memory with the saved slots put back in.

Only a save writes the file: a kit, pattern, song or global stored into its slot. That is SAVE KIT, a change to a pattern (the machine stores pattern edits as you make them), SAVE SONG, a change to a global, a SysEx dump the machine takes in. A sample you load in the Sampler is a save too, written once the machine has stored it. It makes no difference whether you save in the editor or on the machine's own keys. The editor writes the file a second or two after the save. Turning a knob, automation from a DAW and changes to the kit that plays that you have not saved write nothing, and neither does playing. A tempo change is saved with its global, as on the machine; in a DAW, where the machine follows the DAW's tempo, the tempo is never saved.

A new session is a new plug-in in a DAW project, a new DAW project, or a start of the standalone editor. It has every slot you saved, wherever you saved it. The standalone editor also keeps the kit that played when you quit it, with its unsaved changes.

NOTE: A DAW project keeps its own memory. When you open a saved project, the machine starts with the memory of that project, not with the file. A save you then make in that project goes to the file too, and only the slot you saved.

### Start from factory memory

1. Choose **RESET MACHINE…** in the engine menu, the drop-down at the left of the LCD.
2. Click **Start from factory memory…**. The editor asks a second time. **Cancel** leaves the saved memory as it is.
3. Click **Start from factory memory**. The machine restarts with its factory memory, as on a new install, and the saved memory file is deleted. This takes a few seconds.

New sessions now start from factory memory until you save again. The reset has no undo: click **Export SysEx…** in the question first to keep a way back.

### Turn it off

Choose **KEEP MEMORY** in the engine menu. The state at its right changes from ON to OFF, and new sessions start from factory memory. The editor no longer writes the file. The file stays, so when you turn it on again, new sessions start with the memory you saved before.

### Two editors at once

Two Machinedrum editors open at the same time, in one DAW project or in two, share the same file. Each writes the slots it saves and leaves the others. When two editors save the same slot, the last save wins.

### When the file cannot be used

The file is written in one step, so a crash leaves the old memory or the new one. If the file is damaged, the machine starts from factory memory and the editor says so. It keeps the file beside the new one as machine-memory.unusable with the date and time in its name, and your next save writes a new memory file. If the file was written by a newer editor, the editor leaves it as it is and saves nothing over it. It says so; move the file away to save again.

If the editor cannot write the file, because the disk is full or the folder is read only, it says so and keeps the old file. It tries again at your next save and when it closes. Your saves stay in the session. The standalone editor starts with them next time, not with the old file, and writes them then.

The file is machine-memory.bin in the memory folder of the editor's data folder: Documents/Gearmulator Preview/Machinedrum/memory. It holds the slots you saved and the samples you loaded, nothing else. Samples saved with another ROM are kept in a file of their own when you save a sample with this one. It holds no firmware.

## FACTORY SONGS PLAY
<!-- rows: MD-X02 @8aa428 -->

The songs of factory memory are in the editor, and they play. The arrangement follows what the machine plays. See "LOAD SONG" in chapter 9.

1. Click the **Song** tab.
2. Click a slot that holds a song, such as UW DEMO, and click **Load**.
3. Click **SONG** over the pattern palette. The machine is in song mode.
4. Press {key:play-stop}. The step moves, and the song goes on from row to row. The output is not silent.
5. Press {key:play-stop} again. The song stops.

## FACTORY PATTERNS PLAY
<!-- rows: MD-X03 @fb73fc -->

The patterns of factory memory are in the editor, and they play. See "PATTERN QUEUE AND CHOOSER" below.

1. Hold [⌥] and click the pattern on the LCD. The chooser opens.
2. Click a pattern that holds trigs. The kit of the pattern loads with it.
3. Press {key:play-stop}. The step moves through the pattern and the output is not silent.
4. Press {key:play-stop} again, and choose another pattern the same way.

## WHAT YOU DRAW PLAYS
<!-- rows: MD-X24 @750cad -->

What you draw in the grid is what the machine plays. Four trigs drawn in an empty pattern sound when you press play, a cleared pattern plays silence, and an undo brings the trigs back.

![Four trigs drawn on track 1 of an empty pattern](shot:md-real-sequence-drawn)

1. Click the **Pattern** tab.
2. Click the pattern on the LCD and choose a pattern with no trigs.
3. Pick a track on the rail.
4. Click four steps on that track. Each becomes a trig.
5. Press {key:play-stop}. The position moves through the pattern and the track sounds.
6. Press [⌥] [DELETE]. The pattern is cleared.

7. Press {key:play-stop} again. The position moves and nothing sounds.
8. Press [⌘] [Z] once. The four trigs are back, and they play again.

## GEN ROLLS A RHYTHM
<!-- rows: MD-X04 @e50e7b -->

The machine has no such function: you set every hit by hand. **GEN** writes a rhythm for a track from a few settings. It writes ordinary trigs, so you can edit the result as any other.

1. Click the **Pattern** tab and pick a track on the rail.
2. Click the die over the grid. The **GEN** window opens and names the track.
3. Choose **EUCLID**, which spreads the hits evenly, or **RANDOM**.
4. Drag a value, or click it: **Hits**, **Steps**, **Rotate** and **Accent** for EUCLID. The trigs change as you work, and you can play the pattern meanwhile.
5. Click **R** for a new variation. The round arrow sets the values that suit the track's machine.
6. Click **Done** to keep the rhythm, or **Cancel** to put the old steps back.

{key:randomise-track} rolls a new variation without the window, and {key:randomise-all} rolls every track. Everything you do in the window is one undo step.

Tick **Keep** in the window and {key:randomise-all} leaves the track alone. A die with a lock in the rail marks a kept track. Point at another track in the rail and its die shows: click it to open the window for that track.

## MUTATE CHANGES A SOUND
<!-- rows: MD-X05 @16ebd1 -->

The machine has no such function. **MUTATE**, at the top right of the **Kit** workspace, nudges the sound of the selected track at random. The keys **SYN**, **FX** and **RTG** choose what moves: the synthesis, the effects or the routing. **Amount** says how far. A mutation is one undo step.

![MUTATE on the Kit workspace with only the effects chip lit](shot:e2e-md-gen-mutate-scope)

1. Click the **Kit** tab and pick a track on the rail.
2. Beside **MUTATE**, switch **FX** on and **SYN** off. Only the effects move.
3. Raise the amount by one step.
4. Click the die, **Randomise**. The effect values of the track change and the synth values stay.
5. Press [⌘] [Z]. The sound is as it was.

To move one group of values only, click its title, for example **Filter**. The group joins what **MUTATE** moves. Click the title again to take it out.

To mutate and roll together, pick a drum track on the **Pattern** workspace and press {key:randomise-track} until the rhythm changes. Then click the **Kit** tab and the die. Click **Undo** once: the sound is back. Click it again: the rhythm is back.

## CLEAR
<!-- rows: MD-X25 @4f0603 -->

When you play with a sound, the round arrow at the top of **Kit** puts the selected track back as the kit's slot stores it. Its name is **Clear** to the kit's saved sound. The bin beside **Copy** is another key: see "CLEAR MACHINE" in chapter 3. It restores the machine, every value, the level, the LFO and the two relations of that track. The other tracks, the master effects and the kit name stay as they are. The kit library's **Reload** loads the whole kit again. The arrow does one track.

1. Click the **Kit** tab and pick a track on the rail.
2. Turn a few knobs. The arrow turns on.
3. Click the arrow. The values are the stored ones, and the key is off again.
4. Press {key:undo}. Your edits are back, and the key is on.

The arrow is off while the track is as stored. Saving the kit makes the saved sound the stored one.

## SOLO
<!-- rows: MD-X06 @1198c3 -->

Solo plays one track alone. The mutes you had come back when you let go.

![The Mix workspace with some tracks muted and one soloed](shot:e2e-md-mix-mute-solo)

1. Click the **Mix** tab.
2. Drag across the **M** keys of four tracks. All four are muted.
3. Click **S** on another track. That track plays alone.
4. Click **S** again. The solo ends, and the four mutes are still set.

The solo is saved with the project, in the DAW and in the standalone editor. Open the project again and the solo is on, the other tracks are muted, and the mutes you had before the solo come back when you end it.

## UNDO AND REDO
<!-- rows: MD-X07 @afa099 -->

The machine cannot take an edit back. In the editor every edit can be taken back and done again, across kits, patterns and songs.

![The UNDO and REDO keys in the top bar](shot:e2e-md-top-undo-redo)

1. Click an empty step on the **Pattern** workspace. It becomes a trig.
2. Press {key:undo}. The trig goes.
3. Press {key:redo}. The trig is back.
4. Click **Undo**, the arrow to the left in the top bar, to take it back again, and **Redo** to put it back.

A drag, a paint or a run of rotates is one step. Each typed value is one step. A SysEx import and the Empty reset are one step each: **Undo** writes back the kits, patterns and songs they overwrote. A global is not put back (chapters 10 and 12).

## TYPED VALUES
<!-- rows: MD-X08 @76814e -->

Type a value into a knob instead of turning it.

![A typed value in the Kit workspace](shot:e2e-md-sound-type-value)

1. Click the **Kit** tab and pick a track on the rail.
2. Click a value box with [⌘] held, or focus it and press [ENTER]. A field opens over the box with the value it shows.
3. Type a value and press [ENTER]. The box shows it, and the machine has it.
4. A value out of range, such as 128, is refused. The field stays open and nothing is sent.
5. Press [ESC] to close the field. The value is as it was.

With a value focused, the up and down arrow keys step it. Each typed value is one undo step.

## THE STEP MENU
<!-- rows: MD-X09 @ea5076 -->

Right-click a step, or select it and click the **⋯** on it, for its menu: accent or slide, copy, paste and fill.

1. Click the **Pattern** tab and pick a track on the rail.
2. Click an empty step to make a trig.
3. Right-click the step. Its menu opens. The **⋯** on the selected step opens the same menu.
4. Choose **Accent**. The step is an accent.
5. Right-click the step again and choose **Copy**.
6. Right-click an empty step and choose **Paste here**. The trig lands there.
7. Right-click an empty step and choose **Fill every 2nd from here**. Every second step from there comes on. {key:undo} takes it back.

## SELECT, COPY AND PASTE STEPS
<!-- rows: MD-X10 @8e906d -->

Select steps with the mouse, then copy, paste and clear them, on one track or on several. [⌘] click a step to select it, [⌘] drag to select a block. Use **Copy**, **Clear** and **Paste** over the grid, or {key:copy} and {key:paste} on the keyboard. See "NOTE COPY" in chapter 8.

1. Click the **Pattern** tab and pick a track on the rail.
2. [⌘] click a step with a trig. It is selected.
3. Press {key:copy}, or click **Copy** over the grid.
4. [⌘] click an empty step of the same track.
5. Press {key:paste}, or click **Paste**. The trig lands on the selected step.
6. [⌘] drag from step 1 of a track to step 4 of the next. The block is selected.
7. Press {key:duplicate}. The block appears again on steps 5 to 8.
8. Click **Clear**. The selected block is cleared and nothing else.
9. Press [ESC]. The selection goes.
10. Press {key:undo} three times. Both tracks are as they were.

To paste into several tracks, copy a track and click the headers of two other tracks with [⇧] held. Press {key:paste}: both tracks get the steps, and one {key:undo} takes both back.

## COPY, PASTE AND CLEAR WHAT
<!-- rows: MD-X11 @e33e53 -->

A copy, a paste or a clear can take only part of what a step holds. The menu under the chevron beside **Paste** chooses: trigs, locks, the sound, or the whole track. The keys {key:copy-what}, {key:paste-what} and {key:clear-what} open it from the keyboard.

## DROP A FILE ON THE WINDOW
<!-- rows: MD-X12 @1ce61e -->

Drop a SysEx file on the editor to open it in the import preview. On the Machinedrum you can drop a WAV or AIFF sample on the **Sampler** too. Drag and drop works on macOS only. See "GENERAL SYSEX RECEIVE" in chapter 10 and "SPECIFIC PLACE SAMPLE RECEIVE" in chapter 11.

To open a SysEx file:

1. Drag the .syx file onto the editor window. The **Import SysEx** panel opens with the preview of the file.
2. Click **Cancel**. The panel closes and nothing is sent.

To load a sample:

1. Click the **Sampler** tab.
2. Click an empty ROM slot.
3. Drag the WAV file onto the waveform of the slot. The editor sends it, and the slot holds the sample.

## SYSEX IMPORT WITH A PREVIEW
<!-- rows: MD-X13 @9e13a0 -->

Choose **IMPORT SYSEX…** in the engine menu to look inside a SysEx file before you send it. You tick the kinds, choose where each goes and read the report. The steps are in "GENERAL SYSEX RECEIVE" in chapter 10. The tick **Read back and compare** at the foot of the panel decides whether the import reads the slots back after it sends them.

## MIDI NOTE LIGHTS
<!-- rows: MD-X14 @9da4be -->

The track you play from a MIDI keyboard lights on the track rail and in the mixer.

![The track rail and the mixer light of a track that plays](shot:e2e-md-sound-note-light)

1. Click the **Kit** tab.
2. Play the note of track 3 from a MIDI keyboard on a channel other than the base channel. No track lights.
3. Play it on the base channel. The number of track 3 on the rail lights for a moment, then goes out.
4. Click the **Mix** tab and play track 3 again. Its light on the strip lights and no other does.

The notes that play each track are set in "MAP EDITOR" in chapter 10.

## THE SELECTED TRACK FOLLOWS THE LAST TRACK PLAYED
<!-- rows: MD-X26 @b03b3e -->

The machine has no such function. With it on, the track you select changes to the last track you played from a MIDI keyboard. It is off until you turn it on, and the project keeps the choice.

1. Open the engine menu and choose **FOLLOW PLAYED TRACK**. The state at its right changes from OFF to ON.
2. Play the note of track 5 from a MIDI keyboard on the base channel. Track 5 is selected.
3. Play the note of another track on a channel outside the four base channels. The selection stays where it was.
4. Choose the entry again to turn it off.

The notes that play each track are set in "MAP EDITOR" in chapter 10. The keys of the computer keyboard and the audition of a sample never move the selection. Following replaces a selection of several tracks with the one track played. While a question is open, or LEARN waits for its note, the selection stays where it is.

## MIDI LEARN: A CONTROLLER KNOB MOVES A VALUE
<!-- rows: MD-X27 @69b036 -->

The machine has no such function. A knob or fader on a MIDI controller can move any sound parameter of any track. The mappings belong to the project. They are saved with it and come back when you open it.

1. Click the **Control** key in the Setup group, right of **Learn**, or press [6]. Click it again to leave. The matrix lists the eight knob rows, every learned CC and the app modulators against the 16 tracks.
2. Click **LEARN** in the top bar, or press [L].
3. Click any value on the page, for example DEC on the Kit page. The value shows the learn mark.
4. Turn a knob on your controller both ways. The line in the inspector on the Control page counts the values seen: 0 of 2, then 1 of 2.
5. The second value completes it. A message names the CC, its channel and the target. The Control page opens the row of that CC with the new mapping.
6. Press [ESC] to leave LEARN.

A button is learned the same way: press it and release it. It sends its highest value when pressed and its lowest when released. **Inv** turns that round. A value takes no note. The notes that play each track are set in "MAP EDITOR" in chapter 10.

### Press the editor's keys from a pad

A pad, a button or a key of your controller can press a key of the editor.

1. Click **LEARN**.
2. Click the key on the page: play, record, the arrows beside the pattern's name, or the **M** of a track.
3. Press the pad once. A message names the note or the CC, its channel and the key.

Play starts and stops. A mute goes on with one press and off with the next. On the Control page the list **Global values** holds more of them: **PLAY** and **STOP** apart, **PATTERN 1** to **PATTERN 16** of the bank that plays, and **T1 SELECT** to **T16 SELECT**, which show that track on the page.

A pad that presses a key of the editor no longer plays the machine with that note. To play the tracks from pads, use "MAP EDITOR" in chapter 10: the machine then times the notes itself. **Inv** makes a button act on its release. A note has no **Inv**.

### Values that belong to no track

Every value the page lets you edit can be learned. That includes the four master effects on the Mix page (**Rhythm Echo**, **Gate Box**, **Master EQ** and **Dynamix**, eight values each), the **tempo**, in the Pattern tab the **SWG** and **ACC** values of the playing pattern and, on the Kit tab, the LFO page of the selected track: the two shapes **SHP1** and **SHP2**, **UPDTE** and the LFO's target, a track and one of its parameters. Click one in LEARN, as you would a sound value. On the Control page they have a column of their own, **FX**, at the right of the matrix. To add one without learning, choose **Global values** in the first list under **Add**, then the value in the second.

A learned CC moves the value as a click on the page does: the machine, the page and **Undo** agree. A turn of a knob is one undo step. The CC spreads over the value's own range, so a knob covers 30 to 300 on the tempo, 50 to 80 on the swing and 0 to 15 on the accent. A relative knob steps by one.

A choice is learned the same way: the CC spreads over the entries of the list. A knob turned through its travel steps an LFO through its six shapes, or through FREE, TRIG and HOLD. The LFO's speed, depth and shape mix are sound values of the track and are learned as before.

You cannot learn names, or a machine, a mute group or an output.

### Add a mapping without learning

Select a row of the matrix. Under **Add** choose a track and a parameter, then click **Add target**. The same row can move several targets. A knob row listens on any channel. A CC learned from a controller listens on the channel it came on, and its row says which. The stepper on a knob row changes the CC that knob sends. Its targets follow in the same edit.

### Knob 1 to 8 in a DAW

The plug-in has eight host parameters, **Knob 1** to **Knob 8**, after the tracks' parameters. Each is one knob row. Map one to a Rack macro or a control surface such as Push 2, or draw its automation: it moves the row's targets as the knob's CC would. A CC on a knob row moves the host parameter too, so the DAW can learn it from a turn and record it. The value of a knob is not saved with the project. Its targets are.

### When a mapping hides the machine's own CC

The machine answers many CCs on the four channels from its base channel. A mapping on the same channel and CC wins: the machine no longer hears that CC. The inspector says so under the mapping, for example: Overrides the machine's CC 21 on channel 1: T1 DEC. Remove the mapping and the machine's CC works again. A mapping on a channel the machine does not use hides nothing.

### The count and what was left out

The line under the matrix header counts the mappings against the most a project holds, 128. At 128 **Add target** is off until you remove one. When a project opens with mappings that could not be kept, for example a track that no longer exists, a message says how many, and the Control page lists each reason under the matrix header.

### With the HW MIDI engine

With the HW MIDI engine the plug-in's MIDI in is the machine's own MIDI out, so there is nothing to learn from. The Control page says so under the matrix header, LEARN stays off, and the mappings are kept for when you choose the emulator again.

## THE CPU METER AND THE SPEED-UPS
<!-- rows: MD-X15 @ca9b71 -->

The machine has no such function. A meter after the version in the top bar shows how much of the audio time the emulation takes. Click the meter for its details: the average, the worst block, the machine's speed and the speed-ups. The speed-ups are switched in the Developer menu, under Help.

1. Look at the meter after the version in the top bar. It reads a share of the audio time.
2. Press {key:play-stop}. While the machine plays, the meter moves.
3. Click the meter. Its details open under it: the average, the worst block, the machine's speed, the rate and block size, and the speed-ups.
4. The details follow the meter while they are open. Press [ESC] to close them.
5. Open the editor's menu (see below), then **Help**, then **Developer**, and choose **Speed-ups**. The tick turns, and the machine runs with the speed-ups off. Choose it again to turn them on. One part of them changes at the next start of the editor.
6. In the details of the meter, **Speed-ups (each)…** lists every lever. Switch one off and on again.

The speed-ups make the emulation use less time. The sound stays nearly the same: they do not aim at the same signal to the last bit. They are on by default.

### What to expect

On one Mac with Apple silicon, the ROM engine took about 20 % of the audio time while a pattern played, and the built-in engine about 2 %. Other computers differ. Intel Macs, Windows and Linux are not measured yet. If the sound breaks up, use a larger block size or the built-in engine.

## THE OUTPUT METER AND VOLUME
<!-- rows: MD-X16 @5888f9 -->

Two bars and a volume line sit at the right end of the LCD. The bars show the left and right peaks of the output. The line sets the volume of the editor.

![The output meter and volume at the end of the LCD](shot:md-lcd)

1. Drag the meter down. The volume falls, and the readout under the LCD says so while it changes. The readout goes a moment after.
2. Scroll up one notch to raise it by 1 dB.
3. Drag it to the foot to turn the output off.
4. Double-click the meter to go back to 0 dB.
5. Press {key:play-stop}. The bars follow the sound.

## THE EDITOR'S MENU
<!-- rows: MD-X17 @4b7ee6 -->

A right-click menu holds the zoom, the updates and the developer switches.

1. Right-click an empty part of the header, or the track rail. The menu opens with the editor's name and version.
2. Focus **Zoom** and press the right arrow key. Its steps open.
3. Click a step. The menu closes and the page zooms. Open the menu again: **Zoom** names the new step.
4. Click **Updates**, then **Check Daily**. Open **Updates** again: the tick has turned.
5. Press [ESC] to close a submenu, and [ESC] again to close the menu.

### Save Diagnostics

**Save Diagnostics…** in the **Help** part of the same menu writes one zip to send with a bug report. The editor asks where to save it. The zip holds the editor's log, its version and your system, your audio and MIDI setup, the editor's settings and the last performance capture. It never holds a ROM, the machine's memory, a project or a sample.

It also works when the page does not start: right-click the empty window.

## THE KEYBOARD VIEW
<!-- rows: MD-X18 @297ddb -->

The keyboard view draws the computer keyboard with the words of each key and a search.

1. Press {key:keys-help}, or click **?** in the top bar. The keyboard view opens.
2. Click the [⌥] / [FN] layer to see the keys of that layer.
3. Click a key on the drawn keyboard. Its job is written in words.
4. Type "undo" in the search. The key [⌘] [Z] is marked and the list keeps the undo keys.
5. Press [ESC] to close it.

## THE COMPUTER KEYBOARD PLAYS
<!-- rows: MD-X19 @7969ed -->

The two rows of letter keys play the machine, on any workspace. They start as 16 pads. Press [P] for a piano that plays the selected track.

A click on a track on the rail selects it and plays it once.

### 16 pads, one per track

Each letter key plays its own track.

1. Press the keys Q, W, E, R, T, Y, U and I for tracks 1 to 8. Press the row below, A, S, D, F, G, H, J and K, for tracks 9 to 16.
2. While you record, each key writes a trig on its track.
3. Press [P] for the piano, or open the engine menu and choose **COMPUTER KEYS**. Press [P] again for the pads.

The pads go by the place of the keys, so they lie the same on every keyboard layout. While they are on, [R] and [T] are pads: tap the tempo with [B]. The selection stays where it is. The choice is kept on this computer, not in the project.

## +DRIVE

The Machinedrum MKII can have a +Drive: storage for snapshots of the whole machine and for banks of samples. The editor emulates one for each project.

1. Open the engine menu and choose **+DRIVE…**. The **+Drive** panel opens.
2. Click **Create +Drive**. The drive is made and formatted while the machine plays on. If a pattern plays, the drive is there when you press [STOP].

![The +Drive panel](shot:md-plus-drive)

The panel lists 128 **Snapshots** and 128 **Sample banks**. The slot marked IN USE is the one the machine works on.

- **Select** a slot with a click or the arrow keys.
- **Rename** it: click the name of the selected slot and type, up to eight characters. [ENTER] or a click elsewhere keeps the name, [ESC] does not.
- **Load** (or [ENTER]) puts the snapshot in the machine: every kit, pattern and song and the settings. It asks first, and can save the snapshot in use before. A sample bank loads without a question.
- **Save here** puts what the machine holds now in the selected snapshot.
- **Copy** and **Paste** copy a slot. **Lock** protects it: a locked slot cannot be saved to, renamed or cleared. **Clear** (or [DELETE]) empties it.
- **Machine's screen** shows the machine's own +Drive screens and the keys for them, instead of the lists.

The drive is part of the project: it is saved and loaded with it, and another project does not see it. A project with a +Drive takes more space, as much as the panel says is used.

- **Save to file…** writes the drive to an .mdpd file. **Load from file…** puts the drive of such a file in the project, in place of the one there.
- **Remove…** deletes the drive and all it holds from the project. It asks first. You cannot undo it.

NOTE: The +Drive needs Machinedrum OS 1.63. When you open a project with a +Drive on OS X.14, the drive stays in the project, but the machine does not see it. You can still save it to a file or remove it.

NOTE: Version 0.9.1 of the editor cannot read a project with a +Drive. It says so and starts without the project's kits, patterns and songs. Do not save the project there: that would replace them. To go back to 0.9.1, remove the drive here and save the project first.

## MACHINEDRUM OS X.14

X.14 is a later version of the Machinedrum's operating system, made by users of the machine. The editor can run it beside OS 1.63. No firmware is included with the editor: you need your own OS 1.63 image and the published X.14 update file.

1. Choose **LOAD ROM** in the engine menu. Your OS 1.63 image must be in place.
2. Choose the X.14 update, a `.zip` or `.syx` file. The editor puts the update on a copy of your image and keeps the copy as **Machinedrum OS X.14**. Your OS 1.63 file is not changed.
3. The machine starts on X.14. **LOAD ROM** lists both. Click the other one to change.

X.14 has machines of its own and eleven LFO shapes in place of six. A **TONAL** key makes **PTCH** move in quarter tones on the machines that allow it. All of this appears on the page when X.14 runs.

- X.14 reads the kits and projects of OS 1.63. OS 1.63 cannot read those of X.14.
- A project you made on OS 1.63 goes along when you change to X.14. When you change back, OS 1.63 has the project it had before.
- X.14 keeps a machine memory of its own. The first time, it takes over what OS 1.63 had saved. It never writes into the memory of OS 1.63.
- With both images in the folder and no choice in the project, OS 1.63 runs.

## ABLETON LINK
<!-- rows: MD-X28 @25bde4 -->

The Machinedrum has no such function. With Ableton Link the editor, the Monomachine Editor, Live and other Link apps on your network share one tempo and one beat, and start and stop together. The function is in the standalone apps. A plug-in follows its host.

1. Click <TEMPO> in the LCD. The **TEMPO** window opens.
2. In the **Sync** row click **LINK**. The LCD shows LINK and the number of other apps it has found. On a narrow window it shows a light only.
3. Do the same in the other editor. In Live, switch on Link and **Start Stop Sync** in the settings.
4. Press {key:play-stop} in one of them. The others start with it. The machine starts at the next bar.
5. To leave, click **INT** or **EXT** in the **Sync** row. The machine gets its own clock settings back.

LINK stays on until you switch it off. macOS asks once for access to the local network. Allow it, or the apps cannot find each other.

While LINK is on there is no pause and no tempo nudge, and you cannot play from a row of a song. The tempo changes of a song are ignored. The patterns and songs of the two editors do not follow each other.

NOTE: LINK does not work with the **HW MIDI** engine. The key is off there and says why.

## TAP TEMPO
<!-- rows: MD-X20 @124c24 -->

Tap a key to the beat to set the tempo.

1. Press [B] or [T] five times in time. Or press {key:tap-tempo-shift}, which taps on every workspace.
2. The tempo field takes the tempo you tapped. Taps half a second apart read about 119 beats per minute.

See "TAP TEMPO" in chapter 8.

## PATTERN QUEUE AND CHOOSER
<!-- rows: MD-X21 @c89c1c -->

Pick any of the 128 patterns from the chooser. A pattern chosen while the machine plays waits for the end of the pattern that plays.

![The pattern chooser](shot:md-pattern-chooser)

1. Hold [⌥] and click the pattern on the LCD. The chooser shows 8 banks of 16. A slot with no trigs says EMPTY. Every other slot gives its length and kit.
2. Press a bank letter, or click the key of a bank. The selection moves to that bank.
3. Click a pattern. With the machine stopped, it switches at once.
4. Press {key:play-stop}. While it plays, click **›** on the LCD. The next pattern is queued, and it starts at the end of the one that plays.
5. Move to a pattern with trigs and click **Copy**. Move to another and click **Clear**. Its tile says EMPTY. Click **Paste**. The slot has the steps and the kit link of the copy.
6. Press {key:undo} twice to bring the slot back. Press [ESC] to close the chooser.

## KIT AND SONG SLOTS
<!-- rows: MD-X22 @740aec -->

The kit library and the song slots load, copy, paste, rename and clear a slot. Each is one undo step.

![The kit library](shot:md-kit-library)

### Kit slots

1. Hold [⌥] and click <KIT> on the LCD. The kit library opens.
2. Click a slot with [⌥] held. It is selected and not loaded.
3. Click **Copy**. [⌥] click another slot and click **Paste**. Answer **Overwrite** when the editor asks.
4. Press {key:undo}. The slot is back.
5. To rename, click the name of the selected slot, type a name, press [ENTER] and answer the question.
6. To clear, select a slot and press [DELETE]. It is cleared as the machine clears it. {key:undo} brings it back.

### Song slots

1. Click the **Song** tab. Click an empty song slot. It is selected, and the machine's song stays.
2. Click **Load** to make the machine play that slot's song.
3. Press [F2], type a name and press [ENTER]. The slot is named.
4. Click **Copy**, select another slot and click **Paste**. The song is there, with no question.
5. Drag a slot onto an empty one to copy it.
6. Select a slot and click **Save to…**, type a name and press [ENTER]. The machine's song is saved there.
7. Click **Clear**. The editor asks first. Answer **Clear song**. The slot is empty and quiet.
8. Press {key:undo}. The song is back. Press {key:redo} to empty it again.
