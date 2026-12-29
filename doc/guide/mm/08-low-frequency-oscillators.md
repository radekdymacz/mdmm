# 8. Low frequency oscillators
<!-- summary: The three LFOs of each track: where they point, when they start, their shape, speed and depth. -->

Each synth track has three LFOs. An LFO moves one parameter of the track, or of the pitch, in a repeating shape. The three LFOs of a track are independent, and an LFO can move a parameter of another LFO.

The LFOs are the bottom row of the **Kit** workspace. Each has its own group, titled **LFO 1**, **LFO 2** and **LFO 3**. A group holds, from the top:

- a picture of the LFO across the pattern (two bars at least), with ticks where the LFO is triggered and the locks of the track on the LFO's parameters shown, see "LFO and parameter locks" below;
- the target: **PAGE** and **DEST** selects, with the **TRIG** keys beside them;
- eleven keys for the shape;
- four value boxes: MULT, SPD, INTL and DPTH.

The group is marked off while its depth is 0.

![The LFO groups](shot:mm-sound-lfos)

## LFO
<!-- rows: MM-135 @1f957e -->

An LFO needs a target. Its target is a page and a destination on that page.

### Choose a target

1. Select the track and go to the **Kit** workspace ({key:workspace-2}).
2. In the LFO's group, open the **PAGE** select. It lists PTCH, SYN, AMP, FLT, EFX, LF1, LF2, LF3 and MIDI.
3. Open the **DEST** select and choose the parameter. It lists the parameters of the page. For PTCH it lists eight ranges: 1/12, 2/12, 7/12, 1OCT, 2OCT, 4OCT, 8OCT and 16OCT. For LF1 to LF3 the parameters are those of the other LFOs. For MIDI they are the parameters of the MIDI page.
4. Set DPTH, the depth, above 0.

Changing the page sets the destination back to the first entry.

### Route by dragging

The LFO's name at the head of the group (**LFO 1**, **LFO 2** or **LFO 3**) is a handle. Drag it onto any value box on the page. The value boxes that can be a target are marked while you drag. Drop the handle on one. The editor sets PAGE and DEST to that value, and gives the depth a start value of 32 if it was 0. A note names the LFO and the value it now moves.

## TRIG
<!-- rows: MM-136 @f9e532 -->

The **TRIG** keys set how the LFO starts.

| Key | What the LFO does |
|---|---|
| FREE | runs on without being restarted |
| TRIG | starts again on each trig |
| HOLD | holds the value it has when a trig comes |
| ONE | plays one cycle after a trig |
| HALF | plays half a cycle after a trig |

Which steps trigger the LFO is set in the sequencer: see "LFO trigs" below.

## WAVE
<!-- rows: MM-137 @17fcf4 -->

Eleven keys, each with a small picture, choose the shape. They are, in order: TRI, ITRI, SAW, ISAW, SQR, ISQR, EXP, IEXP, RMP, IRMP and RND. Click a key to choose a shape. The picture of the LFO redraws.

| Shape | One cycle |
|---|---|
| TRI | from the middle up to the top, down to the bottom, back to the middle |
| SAW | rises from the bottom to the top, then drops |
| SQR | half a cycle at the top, half at the bottom |
| EXP | starts at the top and falls towards the middle, fast at first |
| RMP | rises from the middle to the top in half a cycle, then rests in the middle |
| RND | eight random steps |

ITRI, ISAW, ISQR, IEXP and IRMP are the same shapes upside down.

## MULT
<!-- rows: MM-138 @9dbb04 -->

MULT multiplies the speed. Its values are 1X, 2X, 4X, 8X, 16X, 32X and 64X.

## SPD
<!-- rows: MM-139 @ba6f4b -->

SPD sets the speed of the LFO, in time with the tempo. MULT multiplies it. Drag the value box.

With MULT at 1X, SPD 64 gives one cycle in two bars and SPD 32 one cycle in four bars. Each step of MULT halves the time. At SPD 0 the LFO stands still.

## INTL
<!-- rows: MM-140 @b72954 -->

INTL is the interlace of the LFO. It switches the effect of the LFO on and off in turn, in time with the tempo. While it is off, the target has its own value. Drag the value box.

At 0 the LFO is always on. At 1 it is on for two beats and off for two beats. At 2 it is one beat of each, at 8 one step of each. A higher value switches faster. A trig that triggers the LFO starts it switched on.

## DPTH
<!-- rows: MM-141 @e437fd -->

DPTH is the depth: how far the LFO moves its target. At 0 the LFO does nothing and its group reads off. Drag the value box.

## LAYERING
<!-- rows: MM-142 @23f3ff -->

Two LFOs can move the same target, and their movements add. The name of a value that an LFO moves is in the display's colour. Hover over the value to read which LFOs move it.

## LFO AND PARAMETER LOCKS

The picture of an LFO follows the locks of the selected track. A lock on TRIG, WAVE, MULT, SPD, INTL or DPTH of this LFO (set in the lock lane of the **Pattern** workspace, page LF1, LF2 or LF3) changes the LFO for the length of its step only: the LFO runs on at that step's speed, in that step's shape and depth, and goes back to its own values at the next step. The picture draws that. A step with such a lock is shaded, its tick is taller, and the label under the title names the locked parameters. A lock on a step that has no trig does nothing, and the picture ignores it. The picture is drawn again when you open the **Kit** workspace or change a value there.

## LFO TRIGS
<!-- rows: MM-143 @ff5866 -->

The sequencer triggers the LFOs on its own. A trig with its LFO trig on triggers the LFOs of the track at that step. It matters for the TRIG, HOLD, ONE and HALF keys. In the **Pattern** workspace right-click the step and choose **Envelopes**, then **LFO**, to switch it. A note without its LFO trig shows the letters of the envelopes it does fire.

## SHARED LFOS
<!-- rows: MM-144 @3b9e4e -->

A MIDI track shares its three LFOs with the synth track of the same number. M1 shares with T1, and so on. An LFO that has PAGE set to MIDI moves the MIDI page.

On a MIDI track, the **Kit** workspace shows the MIDI page, and in the place of the LFO groups a note says which synth track they belong to. Click **Open T1 LFOs** (with the number of the track) to go to them.
