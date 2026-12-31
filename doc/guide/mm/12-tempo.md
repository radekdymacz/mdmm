# 12. Tempo
<!-- summary: Set the tempo by hand or by tapping, and follow a DAW or an external clock. -->

## TEMPO
<!-- rows: MM-193 MM-199 @131b5d -->

The tempo is global. A pattern does not store it, so changing the pattern never changes the tempo. A song row can carry a tempo of its own (see chapter 17, "Set a tempo for a row"). A row that has a tempo shows it as a number on its cell in the arrangement.

The **Tempo** field of the LCD shows the tempo in BPM with one decimal. It is on every workspace.

## THE TEMPO SCREEN
<!-- rows: MM-194 MM-195 MM-196 @fecb8e -->

You set the tempo in the **Tempo** field itself, from 30 to 300 BPM, or in the **TEMPO** window that a click on the field opens.

- Drag the field up or down. Each pixel is half a BPM. Hold [⇧] to change it a tenth of a BPM at a time.
- Click the field and press [↑] or [↓] to change it by 1 BPM. Hold [⇧] for a tenth.

The decimal part is kept, so 120.5 is a tempo.

Click the field without dragging to open the **TEMPO** window, the machine's tempo screen:

- **−** and **+** change the tempo by 1 BPM, or a tenth with [⇧].
- **TAP** taps the tempo.
- **NUDGE** shifts the tempo for a moment, as [LEFT] and [RIGHT] on the machine. Press and hold **−10 %** or **+10 %**. The tempo is 10 % slower or faster while you hold it, and goes back when you let go. The keys {key:tempo-nudge} do the same while held.
- **Change on release** holds a dragged tempo back until you let go of the field, as [FUNCTION] held does on the machine. The field shows the new tempo while you drag and the machine takes it at the release.
- **Sync** **INT** and **EXT** choose the machine's own tempo or MIDI clock, as <TEMPO IN> in GLOBAL. **Sync in GLOBAL** opens the GLOBAL panel. The standalone app has a third key, **LINK**: see "ABLETON LINK" in chapter 24.

Press [Esc] or click outside the window to close it.

TIP: Hold [⌥] while you drag the field to change the tempo at the release once, without the tick.

NOTE: In a DAW, with **Tempo in** on EXT, the machine follows the tempo of the DAW and the field refuses edits. The page says "The DAW sets the tempo. Change it there."

## TAP TEMPO
<!-- rows: MM-197 @463ab0 -->

1. Press {key:tap-tempo-shift} in time with the music. It works on every workspace.
2. After the second tap the tempo is set and the page shows it, for example Tap tempo: 128.0 BPM.

The tempo is the average of the last five taps. A pause of two seconds starts the count again.

[B] taps on every workspace.

## CLICK AND COUNT-IN

The click is a metronome in the editor. The machine has none. You hear it on every beat while the machine plays, higher on the first beat of a bar. No recording and no sample has it.

1. Click the tempo field to open the **TEMPO** window.
2. Click **Click**. {key:click} does the same on every page.
3. Click **Count-in** to hear four beats before a live recording.
4. Start a live recording while the machine stands. The record key counts 4, 3, 2, 1, then the recording starts.

Press the record key or play again while it counts to give it up.

Click **First hit** to start a recording with your first hit. The record key then blinks and waits. The first letter key or pad you play starts the recording, on step 1.

While a live recording plays, an eraser key stands beside the play key. Hold it to take out the notes of the selected track as they pass. [DELETE] does the same.

The right-click menu of the play key has the three switches too. The editor remembers them.

NOTE: The machine starts at the bar of a DAW, of Ableton Link or of a MIDI clock when it follows one. **Count-in** and **First hit** are off then.

## EXTERNAL SYNCHRONISATION
<!-- rows: MM-198 @35e91f -->

The machine runs on its own clock or follows a MIDI clock. The setting is in the **GLOBAL** panel.

1. Click **Global** in the top bar.
2. In the **Sync** card, click **EXT** beside **Tempo in** to follow a MIDI clock, or **INT** for the machine's own tempo.
3. Click **ON** beside **Ctrl in** if the machine should also follow MIDI start and stop.

The **Sync** keys **INT** and **EXT** of the **TEMPO** window set **Tempo in** too.

In a DAW a new plug-in sets **Tempo in** to EXT and **Ctrl in** to ON itself, and the machine follows the host. Set **Tempo in** to INT to run the machine on its own clock in the DAW: the tempo edits again, and the DAW's tempo and transport no longer reach the machine. EXT follows the DAW again. The project keeps the choice. See chapter 19, "Control out 2" and "Control in", for the other settings of the card.
