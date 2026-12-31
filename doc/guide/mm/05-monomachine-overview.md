# 5. Monomachine overview
<!-- summary: Six synth tracks, the sequencer, the MIDI tracks, and the keyboard modes poly, multi trig and multi map. -->

The Monomachine has six synth tracks. Each track has its own machine, filter, amp, effects, delay and three LFOs. The sequencer plays the six tracks from one pattern, and six MIDI tracks beside them. The keyboard can play the tracks one at a time, all together, or as a trigger for patterns.

## SIX INDIVIDUAL TRACKS
<!-- rows: MM-084 @c7d5fc -->

The six tracks are independent. A kit holds a machine for each and a full set of parameters. In the editor:

- The track rail at the left lists the tracks T1 to T6 with their machines.
- The **Kit** workspace edits the selected track.
- The **Mix** workspace shows the six tracks side by side, each with its own level, pan and routing.

Chapter 6 describes the machines and kits.

## SIX TRACK SEQUENCING
<!-- rows: MM-085 @c5a94e -->

A pattern holds the notes, the envelope trigs and the parameter locks of the six tracks. The **Pattern** workspace edits them: a piano roll for notes, with small marks on the notes for envelope trigs, slide, swing and locks, and a lock lane for the parameters. Chapters 10 to 15 describe the sequencer.

![The Pattern workspace](shot:mm-sequence-workspace)

## MIDI SEQUENCING
<!-- rows: MM-086 @f0bab4 -->

Six more tracks in each pattern send MIDI notes. Click **MIDI** in the track rail of the **Pattern** workspace to edit them. The rail then lists M1 to M6, each with its MIDI channel. The **Kit** workspace shows the MIDI page of the selected MIDI track: note length and velocity, pitch bend and program change, and four controllers. Chapter 16 describes the MIDI sequencer.

1. Click **Pattern**, pick track 1 in the rail.
2. Click **MIDI**. The rail lists M1 to M6, each with its own roll.
3. Click a note into each of the six MIDI tracks. Only that track changes: no other MIDI track and no synth track.
4. Hold [⇧] and click another pitch on a note of M1. The step holds a chord, and all its notes share one length.

![The MIDI tracks in the Pattern workspace](shot:mm-midi-roll)

## POLY MODE
<!-- rows: MM-087 @f2f4d7 -->

In poly mode all six synth engines play one track, the track in focus, so it has six voices. The other five tracks are silent, and so are notes sent on their MIDI channels.

1. Go to the **Perform** workspace ({key:workspace-4}).
2. Select the track with the keys T1 to T6 beside the joystick.
3. In the **Keyboard** bar, click **Poly**. The editor presses the [TRACK] key of that track on the machine, so the track you see is the track that plays.
4. Play the keyboard. The machine also takes the notes of the track on its own MIDI channel and on the auto channel.

![Poly mode on track 3](shot:mm-perform-poly)

The line under the keyboard modes names the poly track and says that the others are silent. Its key beside the joystick and its lamp under the keyboard read ×6. The keys and lamps of the other tracks dim, and so do their rows in the rail on **Pattern** and **Kit**.

Select another synth track, beside the joystick or in the rail of another workspace, and poly mode moves to it. The first chord on the new track can sound as one note. The chords after it sound in full. A MIDI track selected in the rail leaves poly mode where it is.

The editor follows the machine: press [TRACK] on the machine in poly mode, or switch poly mode on there, and that track is selected and shown as the poly track. If the machine is busy taking a dump, the editor cannot press [TRACK]: the page says so and keeps the track the machine plays.

On the **Perform** workspace the <MODE> field in the second line of the LCD reads POLY while the mode is on. Click **Auto track** to leave it.

NOTE: Over a MIDI cable the editor cannot press [TRACK]. Press it on the machine: poly mode plays the track in focus there.

On the built-in engine, which has 16 tracks, the other tracks play on. A chord uses the tracks that have no notes in the pattern, 7 to 16 first, with the sound of the poly track; the sounds of those tracks in the kit stay as they are. A chord has up to six notes, fewer when fewer tracks are free. The × number on the poly track says how many.

### The scale grid

The scale grid puts pads in the place of the keyboard. Every pad is a note of one scale, so no pad sounds wrong.

1. Click **Perform**. In the **Keyboard** bar, click **Scale**.
2. Choose the key and the scale beside it. The key note has a red line. A pad one row up is a fourth higher.
3. Play the pads. Drag over them to go from note to note.
4. Play the letter keys. [A] to [L] are the notes of the scale from the key note up. [W] to [P] are the same notes an octave higher.
5. Click **Chord**. A pad now plays three notes of the scale. This is poly mode, so on our own engine the chord sounds on tracks that are free in the pattern, and the other tracks play on. With the machine's ROM the other tracks are silent.

Click **Scale** again to bring the keyboard back. The grid is there in **Auto track** and **Poly**.

## MULTI TRIG MODE
<!-- rows: MM-088 @64cd90 -->

In multi trig mode one source plays all six tracks, as if they were one large mono synth. Click **Multi trig** in the **Keyboard** bar. The mode takes its notes on MIDI channel 7.

Multi trig has four settings. Choose one with the keys beside the modes, above the keyboard:

| Setting | What the keyboard does |
|---|---|
| **ALL TRK** | each note plays all six tracks; each track keeps its own arpeggiator |
| **SPLIT KEY** | keys from the split point play the tracks from **Upper from** to T6; keys below play the tracks before it |
| **SEQ START** | each note restarts the pattern, transposed from C-4 |
| **SEQ TRNSP** | the first note starts the pattern; later notes only transpose it |

In **SPLIT KEY** mode, drag the split marker on the keyboard to move the split point, and click **−** or **+** beside **Upper from** to set the first track of the upper zone. In the two sequencer settings, the **Timing** stepper sets when the change happens: DIRECT, or one of the values from 1/16 to 32/16.

### Multi envelope

The **Multi envelope** card of the **Perform** workspace holds an ADSR that works on top of every track's own envelope. It has the values ATK, DEC, SUS, REL and PORT. Drag the dots in the plot or the value boxes. For no effect, set ATK to 0 and DEC, SUS and REL to 127. SPLIT KEY does not use it.

## MULTI MAP MODE
<!-- rows: MM-089 @a3ee1a -->

In multi map mode key ranges of the keyboard start patterns. Click **Multi map** in the **Keyboard** bar. The mode takes its notes on MIDI channel 8.

The **Multi map** card lists the ranges. Each row has:

- the range of keys, its upper key set with **−** and **+**;
- the pattern to start, or CUR for the current pattern;
- OFS, the first step to play, and LEN, the number of steps. LEN needs an offset first;
- TRN, the transpose;
- the timing, which waits for a bar line.

Click **Split selected range** to add a range. Click the × on a row to delete it. The keyboard shows the ranges as bands with the pattern names. The ranges are stored in the global slot.

## FIGURE 1
<!-- rows: MM-090 @06f3fe -->

The manual's overview figure shows how the tracks, effects and outputs join. The **Mix** workspace draws this as a signal graph: a node for each track with its machine, three buses AB, CD and EF below, and the outputs at the right. Click a node to select its strip.

![The routing graph](shot:e2e-mm-mix-routing)
