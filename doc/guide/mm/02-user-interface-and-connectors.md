# 2. User interface and connectors
<!-- summary: The Monomachine's panel, keyboard and sockets, and where each control is on the editor's page. -->

The Monomachine has a front panel of keys and knobs, an LCD, a keyboard on the SFX-6 and a row of sockets at the back. The editor has none of these as pictures. Its page holds the same functions as controls of its own, and this chapter names, for each part of the machine, the control that does its job.

Two engines can play underneath. With your ROM, the editor runs the machine's own firmware, OS 1.32B. Without a ROM, the editor plays its own built-in engine. The page is the same for both. This guide describes the ROM engine. See "TWO ENGINES" in chapter 24 for what is different in the built-in one.

The page has a top bar and a body. The top bar holds the workspace tabs, the LCD with its two lines, the **Undo** and **Redo** arrows and the **Global** key. The MKI / MKII plate is in the engine menu of the LCD. The body shows the track rail on the left and the workspace on the right.

![The Monomachine Editor](shot:mm-page-overview)

The workspaces are **Pattern**, **Kit**, **Mix**, **Perform** and **Song**. Press {key:workspace-1} to {key:workspace-5} to go to one. A sixth workspace, **Control**, appears only when the plug-in has MIDI mapping on, and it is pressed with {key:workspace-6}.

## ICONS AND HELP

Many keys are an icon. Rest the pointer on one to read its name and its shortcut. This guide calls each key by that name.

| Icon | Name |
|---|---|
| two sheets | **Copy** |
| a clipboard | **Paste** |
| a bin | **Clear** or **Delete** |
| a chevron beside the clipboard | the menu **Copy…**, **Paste…**, **Clear…** |
| a die | **GEN** on Pattern, **Randomise** on Kit, **Random** on Perform |
| curved arrows | **Undo** and **Redo** |

**Copy**, **Clear** and **Paste** sit beside what they act on: over the roll on **Pattern**, over the sound on **Kit**, beside the assign rows on **Perform**, and on **Song** over the slots and beside the selected row. A round **?** beside a title opens a short help text. Messages show for a moment on the lower line of the LCD.

## MASTER VOLUME AND LCD
<!-- rows: MM-012 MM-013 @428894 -->

The machine has one master volume knob. In the editor it is the volume line at the right end of the LCD. See "THE OUTPUT METER AND VOLUME" in chapter 24.

The LCD of the machine is the **LCD** in the top bar. It holds the fields <TEMPO>, <POSITION>, <PATTERN>, <KIT> and <LOCKS>, the record and play keys, and a second line of fields that changes with the workspace. Chapter 3 describes it.

{gap:MM-013}The machine's own screen is not shown after start-up. What it would show is spread over the page.{/gap}

## LEVEL AND DATA ENTRY
<!-- rows: MM-014 MM-015 MM-016 @1dfae8 -->

On the machine the LEVEL knob sets the level of the selected track and the eight DATA ENTRY knobs set the parameters of the page shown. In the editor every parameter is a value box.

- LEVEL is the **LEVEL** fader of each track in the **Mix** workspace.

To set the level of a track:

1. Click **Mix**.
2. Drag the **LEVEL** fader of the track. The level follows the fader.
3. Press {key:undo}. The fader goes back to where it was.

- A value box changes when you drag it up or down, or sideways. Each pixel of drag is one step.
- Turn the mouse wheel over a value box to step it, one step a notch.
- Click a value box and press the arrow keys to step it ({key:value-up-down}).
- Double-click a value box to set it to its default.
- Hold [⌘] and click a value box to type its value, or press [ENTER] on a value box that has the focus. Type the value and press [ENTER], or press [ESC] to leave it as it was. A box that shows names takes a name, for example SAW for an LFO's wave, in small or capital letters. **PAN** takes L12, C or R5. A value the box cannot show is refused, and the field says what it takes. Each typed value is one undo step.

To type a value:

1. Click **Kit** and pick a track in the rail.
2. Hold [⌘] and click a value box. A field opens over it with the value it shows.
3. Type a value and press [ENTER]. The box shows it and the machine has it.
4. Hold [⌘] and click the box again and type 999. The field stays and refuses the value.
5. Press [ESC]. The field closes and the value is as it was.
6. Double-click the box to set its default, then press {key:undo} to take the default back. Press {key:undo} once more to take back the typed value in one step.

The machine's accelerated edit, where you press a knob and turn it for larger steps, is a different gesture here. Hold [⇧] while you drag for fine steps, a quarter as fast. Hold [⇧] while you turn the wheel, or press Page Up or Page Down on a focused value, to step by ten.

## DATA PAGE
<!-- rows: MM-017 MM-018 @ddd2a0 -->

The machine has seven DATA pages for each track: SYN, AMP, FLT, EFX, LF1, LF2 and LF3. It shows one at a time on its eight knobs. The **Kit** workspace shows every page of the selected track at once, in groups of a few values. The **Pattern** workspace has the page tabs SYN, AMP, FLT, EFX, LF1, LF2 and LF3 in the track rail. They choose the parameters the lock lane edits.

Pressing both DATA PAGE keys on the machine opens the multi envelope. In the editor the multi envelope is the card at the lower right of the **Perform** workspace. What it shapes depends on the multi trig mode of the kit, which the card names: see chapter 9.

![The Multi envelope card in the Perform workspace](shot:mm-perform-menv)

To see what the multi envelope shapes:

1. Click **Perform**. With the keys on **Auto track**, the **Multi envelope** card names the multi trig mode of the kit and says to choose **Multi trig**.
2. Click **Multi trig**, then the mode SPLIT KEY. The card says the envelope has no effect there.
3. Click ALL TRK. The card says it shapes the multi trig notes and when it silences every track.
4. Click SEQ START. The card says it shapes the pattern that a multi trig note starts.
5. Click the first mode again, then **Auto track**.

## TRACK KEYS
<!-- rows: MM-019 MM-020 MM-021 @4f8ecc -->

The six TRACK keys select the track you edit.

- Click a track in the rail at the left of the page.
- Press {key:track-prev-next} to select the track before or after.
- In the **Mix** workspace, click the track's node in the routing graph.
- Play the track from a MIDI controller with **FOLLOW PLAYED TRACK** on in the engine menu. See "THE SELECTED TRACK FOLLOWS THE LAST TRACK PLAYED" in chapter 24.

To mute a track, click **M** in its rail row or press {key:mute-track}. Click **S** to solo it. Drag across several **M** keys to mute or unmute each track you cross as the first one became.

To prepare mutes, hold [⇧] and click **M** on the tracks. Each track shows + or X for the change it will make. The changes apply when you let go of [⇧]. This is the machine's mute window.

- {key:mute-all} mutes every track. When none is audible it unmutes every track.
- {key:unmute-all} unmutes and unsolos every track. The **M/S off** key at the head of the rail does the same.
- The **Mutes** card of the **Perform** workspace lists all twelve tracks, T1 to T6 and M1 to M6.

A muted track dims in the rail. The selected track is lit.

To mute and solo tracks:

1. Click **Mix**, then click **M** on track 1. The track is muted. Click **M** again to unmute it.
2. Click **S** on track 3. The other synth tracks are muted. Click **S** again and the mutes are as before.
3. Drag across the **M** keys of tracks 1 to 3. Each track you cross changes as the first one did.
4. On the keyboard press {key:mute-track}: the selected track is muted. Press it again to unmute it. Press {key:mute-all} to mute every synth track and {key:unmute-all} to unmute every track.
5. Click **M/S off** in the rail to unmute and unsolo every track.

NOTE: Mutes act on notes. A sound that already plays rings out.

## TEMPO KEY
<!-- rows: MM-022 MM-023 @04f58f -->

The <TEMPO> field of the LCD is the tempo window of the machine. Drag it up or down: a pixel is half a beat per minute, and [⇧] makes it a tenth. With the field focused, the arrow keys step it.

To tap a tempo, press {key:tap-tempo-shift}. The editor uses the average of your last taps. A plain {key:tap-tempo} taps too.

1. Press {key:tap-tempo} five times, about half a second apart.
2. <TEMPO> follows your taps.

NOTE: In a DAW the host sets the tempo. The field is marked and refuses an edit, with a note that says to change it in the DAW. **Tempo in** INT in GLOBAL gives the machine its own clock (chapter 12).

## FUNCTION KEY
<!-- rows: MM-024 @8df7bf -->

The machine's [FUNCTION] key gives the other keys a second job. The editor has no such key. The second jobs are separate controls on the page, or they follow a modifier key of your computer. Hold [⌥] and the keys it changes do their wider job: **Clear** on **Pattern** then clears the whole pattern, for example.

## KIT AND SONG KEYS
<!-- rows: MM-025 MM-026 @d2a720 -->

On the machine [KIT] opens the kit menu. In the editor hold [⌥] and click the <KIT> field of the LCD to open the kit library. Chapter 6 describes it.

1. Hold [⌥] and click <KIT> on the LCD. The kit library opens.
2. Click another kit. It loads.
3. Click the first kit again, then press {key:close-dialog}.

![The kit library](shot:mm-kit-library)
 The **Song** workspace ({key:workspace-5}) is the song menu: see chapter 17.

[FUNCTION] + [KIT] opens the global menu. In the editor open it in one of three ways:

- click **Global** in the top bar;
- choose **GLOBAL…** in the engine menu, the drop-down at the left of the LCD;
- press the GLOBAL link in the **AUDIO / MIDI** panel.

The GLOBAL page opens over the workspace. It holds the eight global slots and the Control, Sync, Routing, Audio and Control out 1 settings, the master tune among them. {key:close-global} goes back to the workspace. Chapter 19 describes it.

1. Click **Global** in the top bar. The GLOBAL page opens under the top bar, over the workspace.
2. Click the **Mix** tab. The page closes and **Mix** shows.

## TRIG KEYS
<!-- rows: MM-027 MM-028 MM-029 MM-030 @440f39 -->

The sixteen TRIG keys play notes and set trigs. In the editor:

- The keys {key:piano-white} play the selected synth track, from any workspace. They are the white keys C to D. {key:piano-black} are the black keys above them.
- Press {key:octave-down} or {key:octave-up} to move the octave down or up, from −4 to +6. The A key then plays any note from MIDI 0 to 120, and the keys above it stop at 127. Press {key:velocity-down} or {key:velocity-up} to step the velocity through 20, 40, 60, 80, 100 and 127.
- The on-screen keyboard in the **Perform** workspace plays notes by click or drag.
- Clicking in the piano roll of the **Pattern** workspace plays the pitch.

To set a trig on a step, as the TRIG keys do in grid mode, click the piano roll, or open the step menu (the ⋯ on a selected step, or a right-click).

On the machine, [BANK] + [TRIG] picks a pattern. In the editor hold [⌥] and click the <PATTERN> field of the LCD for the pattern chooser, or the **‹** and **›** keys beside it. Chapter 4 describes picking.

1. Click **›** beside <PATTERN>. The next pattern is selected.
2. Click **‹**. The pattern before it is selected again.

To play notes from the keyboard:

1. Click **Pattern** and pick track 1 in the rail.
2. Press [A]. Track 1 plays.
3. Press [W], [T] and [P]. They play C♯, F♯ and the D♯ an octave up from the [A] key's C. [A] and [S] still play C and D.

## PATTERN AND SONG KEY
<!-- rows: MM-031 MM-032 @b3739c -->

[PATTERN/SONG] switches between playing a pattern and playing a song. Click <PLAY> in the second line of the LCD. It reads PAT or SONG, what the machine reports, and each click switches. The **Song** workspace has the same switch.

[FUNCTION] + [PATTERN/SONG] switches POLY mode. In the editor the **Perform** workspace has a **Poly** key in the **Keyboard** bar. Poly mode plays the track selected on the machine with [TRACK]; the editor presses that key for the track you select. Chapter 5 describes poly mode.

1. Click **Perform**.
2. Click the key of track 3 of the **Assign** card, then click **Poly**. The machine's poly mode is on, on track 3.
3. Click the key of track 5. Poly mode moves to track 5.
4. Click **Auto track** to switch poly mode off.

To switch between pattern and song:

1. Click **Song**.
2. Click the **SONG** key. The machine reports song mode.
3. Click the **PATTERN** key. The machine reports pattern mode.

## ENTER, EXIT AND ARROW KEYS
<!-- rows: MM-033 MM-034 @e2f686 -->

The machine's [ENTER/YES] and [EXIT/NO] confirm and cancel. The editor asks in dialogs on the page: answer with the dialog's buttons, and close one with {key:close-dialog}.

The arrow keys of the machine move the cursor and set the octave of the TRIG keys. In the editor {key:value-left-right} and {key:value-up-down} step a focused value, and {key:octave-down} and {key:octave-up} set the octave of the note keys.

## BANK KEYS
<!-- rows: MM-035 MM-036 MM-037 MM-038 @711bcf -->

The machine's BANK GROUP and BANK keys choose the pattern bank. The pattern chooser shows all eight banks A to H at once. Press {key:lib-bank} inside it to jump to a bank.

![The pattern chooser](shot:mm-pattern-chooser)

1. Hold [⌥] and click <PATTERN> on the LCD. The chooser lists the 128 patterns A01 to H16, with the eight bank keys A to H.
2. Each tile gives the length of its pattern and the kit it recalls. An empty pattern reads EMPTY.
3. Press [D], then [E], then click the key of bank G. The selection moves into that bank each time.
4. Click a pattern that recalls another kit. The machine loads that kit.

[FUNCTION] + [BANK GROUP] opens the mute window: it is the **Mutes** card in **Perform**, and the prepared mutes described above.

The keys that open the secondary windows, ARP, TRANSPOSE, SWING and SLIDE, are as follows.

- **Arp** and **Trans** are tabs over the lock lane in the **Pattern** workspace. The **Kit** workspace has keys that go to them.
- Swing is **Swing** in the step menu of the **Pattern** workspace, and the <SWG> field of the LCD's second line.
- Slide is **Slide** in the step menu of the **Pattern** workspace.

## RECORD, PLAY AND STOP
<!-- rows: MM-039 MM-040 MM-041 MM-042 MM-043 MM-044 @33ac94 -->

The record and play keys are at the left of the LCD.

- Press {key:play-stop} or click the play key. The machine plays. Press it again to stop. After clicking in the piano roll, wait for the pattern to reach the machine. If the editor says the panel is busy, press the key again.
- Click the record key, or press {key:record}, to start live recording, the machine's [REC] + [PLAY]. Press it again to stop recording.

To record live:

1. Click **Pattern** and pick track 1 in the rail.
2. Press {key:record}. The machine plays and records.
3. Play [A], [S] and [D]. The machine records the notes.
4. Click the record key to switch recording off, then stop the machine.

With the machine's own operating system, choose **Grid record** in the play key's menu to switch grid recording on. It is not needed to edit steps with the mouse. Hold [⇧] and click the record key while the machine is stopped to start step recording, the machine's [STOP] + [REC]. The key shows STEP. See "Step recording" in chapter 11.

1. Click **Pattern** and pick a synth track whose first step is empty.
2. Hold [⇧] and click the record key while the machine is stopped. The cursor sits on step 1.
3. Press [A]. The note is written to step 1 and the cursor moves on.
4. Press [→] for a rest. The cursor moves to step 3.
5. Press [←] twice to go back to step 1, then press {key:delete}. Step 1 is cleared and the cursor moves on.
6. Press [ESC] to finish.

On a MIDI track the same click starts step recording without a track key: [ESC] ends it and the editor goes back to the synth tracks.

![Step recording](shot:e2e-mm-seq-step-record)

On the machine a second press of [PLAY] pauses. In the editor:

1. Hold [⇧] and click the play key, or press {key:pause}. The machine holds its step. The play key blinks and <POSITION> keeps the step.
2. Click the play key, or press {key:pause} again. The machine goes on from the step it held.
3. To end the pause instead, choose **Stop** in the transport menu. <POSITION> reads --.--.

The transport menu has Play or Stop, Pause or Continue, Live record and Panic, each with its key. Right-click the play key to open it. With the play key focused, Shift+F10 or the menu key opens it too.

On the machine a double press of [STOP] rewinds the pattern and silences the notes. In the editor this is **Panic**.

1. Press the play key. The machine plays.
2. Right-click the play key. The transport menu opens with **Panic** in it.
3. Click **Panic**. Every note goes off and the machine stops.

Right-click the play key for the same menu, or press {key:panic}. The editor sends All Notes Off on the channel of each track and stops the machine. The notes fade out with their release.

NOTE: Over a MIDI cable the pause is MIDI Stop and Continue, which the Monomachine takes only with <TRANSPORT> set to ACCEPT (GLOBAL, CONTROL IN). The editor asks to set it the first time.

COPY, CLEAR and PASTE are the icons **Copy**, **Clear** and **Paste** on the workspace, with {key:copy}, {key:delete} and {key:paste}. What they act on depends on the workspace:

| Workspace | They act on |
|---|---|
| **Pattern** | the selected steps, or else the page of steps shown |
| **Kit** | the machine of the selected synth track, with all seven DATA pages |
| **Perform** | the assign tabs of the selected track |
| **Song** | the selected song row |

{key:clear-pattern} on **Pattern** clears the whole pattern. Clicking **Clear** with [⌥] held does the same.

To copy and paste steps:

1. Click **Pattern**. Click a note with [⌘] held to select it.
2. Press {key:copy}, or click **Copy** over the roll.
3. Click an empty step with [⌘] held, then press {key:paste}, or click **Paste**. The note lands at the selected step.
4. With nothing selected, {key:delete} clears nothing. Click **Clear** to clear the page shown.
5. Press {key:undo} twice to put the track back as it was.

To paste the same steps into several tracks, select the steps, press {key:copy} and press [ESC]. Shift-click the headers of the tracks to mark them and press {key:paste}. Each marked track gets the copied steps.

## SCALE KEY
<!-- rows: MM-045 MM-046 @e83b74 -->

The machine's [SCALE] key shows one page of 16 steps. In the editor the page keys **1** to **4** are over the roll in the **Pattern** workspace, one for each page the pattern has. The light on the page that plays is on.

1. Click **Pattern**, then click **2**. The roll shows the second page of 16 steps.
2. Press {key:page-prev-next} to go to the page before or after.
3. Click **All** to show every step again.

![The pages of a pattern](shot:e2e-mm-seq-pages)

[FUNCTION] + [SCALE] opens the scale set-up. In the editor its fields are in the LCD's second line on **Pattern**: <LEN> sets the pattern length and <SPD> the speed. Click a field to step it. Chapter 11 describes both.

1. Click <SPD> on the LCD four times. It reads 1X, 2X, 3/4X and 3/2X in turn.
2. Click **×2** on the LCD. The pattern doubles and the new pages copy the first.

## TRIG SELECT KEY
<!-- rows: MM-047 MM-048 @565969 -->

On the machine [TRIG SELECT] chooses which trig track the TRIG keys edit: AMP, FILTER, LFO or ALL. In the editor you choose the envelopes of a trig in the step menu of the **Pattern** workspace: **Envelopes**, then **Amp**, **Filter** or **LFO**. On a selection it sets every trig in it. A note that fires only some envelopes shows their letters on its bar. A trig that fires none is trigless.

[FUNCTION] + [TRIG SELECT] edits the MIDI tracks. In the editor use the **Synth** and **MIDI** keys in the track rail, or the <SEQ> field in the LCD, to change between the six synth tracks and the six MIDI tracks.

1. Click **Pattern**, pick track 1 and click **MIDI**. The rail shows the MIDI tracks M1 to M6, each with its own roll.
2. Click a note into each of the six MIDI tracks. Only that track changes.

![The MIDI tracks](shot:mm-midi-roll)

## THE KEYBOARD (SFX-6)
<!-- rows: MM-049 MM-050 MM-051 MM-052 MM-053 MM-054 @742a64 -->

The SFX-6 has a keyboard and a joystick. The editor has the same functions on the **Perform** workspace.

- The keyboard at the foot plays notes. The bar above it has four modes: **Auto track**, **Multi trig**, **Multi map** and **Poly**.
- The big square at the left is the joystick. Drag the stick. It springs back when you let go. On the machine's tabletop models it sends pitch bend, CC 1 and CC 2. The icons beside it are **Hold**, **Random**, **Region** and **Mirror**. **Hold** keeps the stick where it is. **Random** moves the stick by itself inside a region that you draw with **Region**.
- The rows of **Joystick · Assign** say what the stick moves: see chapter 9.
- The **Octave** stepper moves the on-screen keyboard over all 128 notes, from MIDI 0 up to 127.
- **Follow** moves the keyboard to the octave of a note you play. It moves only for a note outside the four octaves shown, and only when no other key is held. A click on the keys never moves it. Press **Follow** again to turn it off. The Octave stepper works as before.

To use the Perform keyboard and joystick:

1. Click **Perform**, then click a key of the keyboard. The note goes to the machine.
2. Hold a key with the mouse. It is lit. Let go and no key is lit.
3. Drag the joystick and let go. The moves reach the machine and the stick springs back.
   Click **Hold** and drag the stick again. When you let go, the stick stays where it is and the machine keeps the value. Click **Hold** again. The stick returns to the middle.
   Click **Region**, drag a rectangle on the pad and click **Region** again. Click **Random**. The stick moves by itself inside the rectangle. The **Speed** stepper sets how fast it moves, from 1 to 10. Click **Random** again, press STOP or press Panic to end it. STOP and **Random** return the stick to the middle, and Panic also ends **Hold**.
   Play a note with a MIDI keyboard that lies outside the four octaves shown. With **Follow** lit, the keyboard moves to its octave.
4. Click **Multi trig**, then SPLIT KEY. Click the first mode again, then **Auto track**.
5. Click **Multi map**, then **Edit Multi map…**. The map table opens in its own window. Click **Split selected range** to add a range, and click **×** on the new range to take it away.

The computer keys play notes too: {key:piano-white} and {key:piano-black}. A key of the on-screen keyboard is lit while you hold it: with the mouse, with the computer keys, or on a MIDI keyboard connected to the editor (the MIDI input of the standalone, or the MIDI track of the plug-in in your DAW). The piano roll shows the pitches the machine plays.

## REAR PANEL
<!-- rows: MM-055 MM-056 MM-057 MM-058 MM-059 @0cc8d3 -->

Power, the voltage selector and the fuse belong to the hardware. The editor has no counterpart.

### MIDI sockets

The standalone editor has the **AUDIO / MIDI** panel for its MIDI. Press {key:audio-settings} or choose **AUDIO/MIDI…** in the engine menu. The **MIDI** card lists the inputs, with a light for each that is on, and an output. A button pairs a Bluetooth MIDI device. No MIDI input is on until you switch it on there. The list follows the system: a device plugged in or out appears or goes at once, and an input or output you had chosen comes back when its device returns. The **Monitor** row counts what came in and went out. A red line under the output warns when a virtual bus, such as an IAC bus, is both an input and the output: switch the input off or send to another bus. See "MIDI and sync" in the installation guide.

In a plug-in the host routes MIDI. The machine's own MIDI out, which carries notes, controllers, program changes, pitch bend, pressure and clock, reaches the plug-in's MIDI output. Its SysEx never does.

{gap:MM-056}The editor has no MIDI THRU.{/gap}

### Audio inputs and outputs

The audio the host gives the plug-in goes to the machine's inputs. In the **Mix** workspace the strip of each FX machine has an input menu, the last row over **M** and **S**: NEIBOR, INP A, INP B, INP AB or a bus. This is where you choose which input the machine reads.

Each track has the output keys AB, CD and EF. The routing keys under the strips set the global routing: 3xSTEREO, 3xSTEREO + AB = MIX or 6xMONO. A multi-output VST3 host receives the extra pairs. Other hosts receive the main pair.

The headphone output has no counterpart. It is a copy of the AB pair.

## CONNECTING
<!-- rows: MM-060 @4c91b0 -->

Mounting, cabling, cleaning and the battery are matters for the hardware. The editor needs no cable. It plays its built-in engine at once, and runs the machine's own firmware when you give it your ROM.
