# Monomachine Editor data contract, version 2

Monomachine SFX-6 / SFX-60 OS 1.32B only. The plain-data boundary between the
Monomachine Editor page and the machine, on the same design as the MD's
([data-contract.md](data-contract.md)). The machine-readable form is
[mm-data-contract.schema.json](mm-data-contract.schema.json) (JSON Schema
2020-12). The C++ lives in the pure `elektronData` library: `mmPattern`,
`mmKit`, `mmSong`, `mmGlobal` (codecs), `mmJson` and `mmValidate` (contract),
`mmMachines`, `mmCommands`, `mmDump` (wire form).

## 1. Layers

| Layer | Code | In / out |
|---|---|---|
| Wire | `mmDump` | SysEx <-> `{command, version, revision, position, raw}`: 7-bit packing and the firmware's run-length form, byte-exact |
| Codec | `mmPattern`, `mmKit`, `mmSong`, `mmGlobal` | raw payload <-> plain values. One layout function per document decodes and encodes, so the two cannot drift |
| Contract | `mmJson` + `mmValidate` | values <-> JSON documents, plus the hardware limits |
| Transport | `mmDataLink` / `mmDesk` (MM-P2) | values and commands in, SysEx out; the SYSEX RECV session |
| UI | the Monomachine Editor page | JSON documents only |

Rules, as for the MD:
- The UI never sees bytes and the transport never sees JSON text.
- `fromJson` rebuilds the value, validates it and lists every problem with a JSON path.
- **The firmware stores whatever it is sent on SYSEX RECV**, invalid values included (a pattern with length 90, multiplier 7 and a lock mask without a row was stored verbatim, MM-P1-RESULT §6). `validate` is the only guard.

## 2. Versioning

- `"schema"` is `mm-desk/pattern`, `mm-desk/kit`, `mm-desk/song`, `mm-desk/global` or `mm-desk/machine`.
- **Version 2 (P6):** the pattern, kit, song and global documents carry what the firmware stores and the editor passes through untouched under one member, `firmware`: `firmware.format` and the undecoded bytes (version 1's `hidden` members). A second engine then inherits nothing of OS 1.32B's layout by accident. Readers take version 1 too (`format` and `hidden` at the top level). The machine document stays version 1.
- Readers ignore members they do not know; adding an optional member keeps the version; renaming or re-meaning one makes it the next.
- The machine document's `contract` (2) is the page protocol's version (`MmModel::contractVersion`, written into the schema as a `const` by `mmDeskTest --write-schema`); it follows the rule above.
- Commands (`$defs/command`) are closed: an undeclared argument is refused. What the plug-in writes (the documents, the machine document, the messages) is open for readers (`"additionalProperties": true` where the members are listed); the tests hold our own writer to what it declares by closing those again (`json::Schema::closedForWriter`), as data-contract.md 2 says.
- `firmware.format.version` / `revision` are the firmware's own dump format bytes: pattern 6/1, kit 2/1, song 2/1, global 3/1.
- The schema's `$defs/message` is every message the plug-in sends the page and `$defs/command` every command the page may send; `command` is generated from the command table (`mmDesk::commandTable`, `mmDeskTest --write-schema`), and the unit and firmware tests check every published message and every command they send against them.

## 3. Units and conventions

- **Firmware units** everywhere, so value -> JSON -> value is lossless for every dump.
- Steps, tracks, rows, slots, pages and parameters are 0-based; the screen shows them 1-based.
- A step set is a list of steps (`"amp": [0, 4, 8]`).
- Bytes that are not understood yet ride in `firmware` (version 1: `hidden`) as hex (`"x54e": "ffffffff"`) or as runs `[[index, "hex"], ...]` against a default (lock rows and note pool entries past their counts, which hold firmware residue in factory patterns). The UI passes `firmware` back untouched.
- Names: `name` is the 7-bit text up to the first NUL; `nameBytes` (hex) is present as well when the bytes are not just that text padded with NULs (factory empty songs start with 0xff). When `nameBytes` is present it wins.

| Field | Firmware unit | Display |
|---|---|---|
| `pattern.swingAmount` | 0-30 | 50-80 % (`mmSwingPercent`) |
| `pattern.multiplier` | named | `1X` `2X` `3/4X` `3/2X` |
| `arp.speed` | 0-127 | ×(speed + 1); 5 = ×6 = one 16th |
| `arp.range` | 0-8 | range + 1 octaves (the RNGE knob stops at 0 and 8: measured, 0.3.5) |
| `arp.steps[]` | 0x40 + offset, 255 muted | offset in semitones (the ±24 range is the mockup's; the firmware's is not measured) |
| `kit.tracks[].assign.add` | signed | as is |
| `song.rows[].repeats` | 0-63 | plays repeats + 1 times (the editor shows repeats + 1) |
| `song.rows[].tempo` | BPM, `null` = keep | BPM |
| `global.masterTune` | tenths of Hz | 4400 = 440.0 Hz |
| notes | MIDI note number | C-4 = 60 (the MM names notes the manual's way) |

## 4. Documents

### 4.1 `mm-desk/pattern` (slot 0-127, A01-H16)

One pattern holds the six synth tracks and the six MIDI sequencer tracks.

| Member | Meaning | Evidence |
|---|---|---|
| `length` | total steps 2-64 (SCALE SETUP) | panel |
| `multiplier`, `swingAmount`, `patternTranspose`, `kit` | the pattern's settings; `kit` is the kit it plays (LOAD KIT and SAVE KIT write it) | panel, live |
| `tracks[t].trig` | steps that hold a trig. A trig can be trigless (no amp/filter/lfo) or pitchless (no note) | panel |
| `tracks[t].amp` / `filter` / `lfo` | the three trig tracks (TRIG SELECT) | panel |
| `tracks[t].noteOff` | NOTE OFF steps (FUNCTION + TRIG) | panel |
| `tracks[t].notes` | `[step, note]` for steps with a pitch | panel, MIDI |
| `tracks[t].chord` + `chordNotes` | chord steps; the extra notes are `[track, step, note]` entries (the base note stays in `notes`) | MIDI |
| `tracks[t].slide` / `swing` | slide and swing tracks (default swing: every 2nd 16th) | panel |
| `tracks[t].transpose` / `scale` / `key` | TRANSPOSE: semitones, 0 --- 1 FIX 2 MAJ 3 MIN, key 0-11 | panel |
| `tracks[t].arp` | ARPEGGIATOR: `play` (TRUE UP DOWN CYCLE RND), `ojmp` (bits 3-6 of the play byte, as the firmware reads it), `mode` (OFF KEY SID ADD), `range`, `speed`, `trigs` (bit 0 AMP, 1 FLT, 2 LFO), `length`, 16 rhythm/offset `steps`. | panel |
| `midiTracks[t]` | the MIDI sequencer: `trig`, `note` (steps with notes), `noteOff`, `slide`, `swing`, transpose, `arp` (no trig switches) | panel, MIDI |
| `midiNotes` | `[track, step, note]`, one entry per note: a chord is several entries on the same step. Up to 400. The firmware keeps them in (step, track) order | panel, MIDI |
| `locks` | `{track, page, param, steps: [[step, value]]}`. Page 0-7 = SYN AMP FLT EFX LF1 LF2 LF3 MIDI (a MIDI track's LEN and VEL are page 7 of the same track number). **At most 62 per pattern, pooled over all tracks.** In (track, page, param) order: the firmware keeps its rows sorted that way | panel |

Note length and velocity of a MIDI note are locks of LEN and VEL (page 7), as on
the machine. Synth tracks have neither: a note sounds until the next trig or a
NOTE OFF.

### 4.2 `mm-desk/kit` (slot 0-127)

| Member | Meaning | Evidence |
|---|---|---|
| `name` | up to 11 characters (0x55) | live |
| `levels[6]` | track levels (CC 7) | live |
| `tracks[t].machine` | the 0x5B id; `machineName` is the manual's name. 22 machines; DPRO-DDRW (32) and DPRO-DENS (33) are MKII only. REC-PLAY (40, `own` in the catalogue) is our engine's: on T7-T16 and as a sound B only (4.7) | live |
| `tracks[t].pages[8][8]` | SYN AMP FLT EFX LF1 LF2 LF3 (CC 48-119) and the MIDI page (LEN VEL PB PCHG CC1-4). The parameter names are `mmParamName`, read from the firmware's own screens | live, panel |
| `tracks[t].outputs` | bus bits AB 1, CD 2, EF 4 (0x5C) | live |
| `tracks[t].input` | 0 NEIGHBOR, 1 INP A, 2 INP B, 3 INP A+B, 4-6 BUS AB/CD/EF; null: none chosen (as the panel leaves a track it assigns a machine to; an FX machine then hears no input). Only FX machines take one: `input` on another machine is refused (0x5C sets only its outputs). Stored as the firmware's 0x5C does: routing byte bit 3 a bus (which: the bus word at 0x1ce), bit 4 an audio input in bits 6-7 (elektronData `mmKitInput`) | factory set, 0x5C |
| `tracks[t].assign` | ASSIGN: `page`, `dest`, `add` for 6 sources x 2 rows: JOY R/L, JOY L, JOY U, JOY D, VELOCITY, KEY TRACKING. `add` is signed | panel (knobs A-H, every tab) |
| `tracks[t].trigPos` | TRIG POS: the track that forwards its notes, `null` = --- | panel |
| `trackMasks` | per-track bits: JOY mirror (0x1d0), key tracking HPF / LPF, PORTAMENTO (set = ALWAYS, clear = ONLY LEGATO), LEGATO AMP / FLT / LFO. **Corrected in MM-P4:** MM-P1 had inferred mirror/hpf/lpf at 0x2aa-0x2ac; the panel shows 0x2aa LPF, 0x2ab HPF, 0x2ac PORTAMENTO | panel (every bit) |
| `multiTrig` | MULTI TRIG: `mode` 0 ALL TRK, 1 SPLIT KEY, 2 SEQ START, 3 SEQ TRNSP; `timing` 0 DIRECT, 1/16 2/16 4/16 8/16 16/16 32/16; `splitKey` (note, the first key of the upper zone); `splitTrack` (0-based, the first upper track) | panel (MM-P4) |
| `tracks[t].multiEnv[6]` | MULTI ENV: ATK DEC SUS REL PORT and one more (NRPN 0x40-0x45 on the track). The factory set has the same values on all six tracks | live (NRPN and a kit diff) |
| `tracks[t].extra`, `firmware.x1cd`, `firmware.x1d1` | not decoded, kept | |

**The working kit** (the one that plays, unsaved edits included) is the kit's raw
payload in patch RAM at `0x700028`. A kit dump writes the stored slot only; LOAD
KIT makes it the working kit (MM-P0 §2).

### 4.3 `mm-desk/song` (slot 0-23)

`rows` runs up to and including the first `end` (at most 200 rows). The bytes
after it ride in `hidden.rowsAfterEnd`.

| Member | Meaning | Evidence |
|---|---|---|
| `kind` | `pattern`, `end` (pattern 255), or `loop` / `jump` / `halt` (pattern 254; the kind follows from `target` against the row index, as the manual describes) | song editor |
| `pattern`, `repeats`, `offset`, `length`, `transpose`, `tempo` | the row (REP, OF LN, TRN, XTRA BPM) | song editor |
| `target`, `repeats` on a loop | the row to go back to, and the count (0 = infinite) | song editor |
| `mutes` | synth track mutes, bit t | song editor |
| `trackTranspose[6]` | per synth track (TR1-TR6) | song editor (TR1) |
| `midiMutes`, `midiTranspose[6]` | the MIDI tracks' versions, by position | inferred |
| `x3`, `x21` | not decoded, kept (`x3` is row byte 1; the loop's target is row byte 3, B-038) | |

### 4.4 `mm-desk/global` (slot 0-7)

| Member | Meaning | Evidence |
|---|---|---|
| `channels` | auto track, base, span, multi trig, multi map (0-based; OFF 127). Track t takes its CCs, mute and notes on base + t while t < span and base + t is 0-14 (channel 16 reaches no track); span 0, a 2008 backup's, gives no track one (B-051, `mmDeskFirmwareTest spanprobe`) | the MIDI CHANNELS screen's values; firmware |
| `routingMode` | `3xSTEREO+AB=MIX`, `3xSTEREO`, `6xMONO` | panel |
| `masterTune` | tenths of Hz | panel |
| `midiSeq.channels`, `midiSeq.ccs` | the MIDI sequencer tracks' channels and CL1-4 CC numbers | factory set (10-15; 1 2 7 10) |
| `multiMap` | 6 fields x 32 ranges: upper key; pattern (255 = CUR); offset (255 = ---); length; transpose (signed byte); timing (0 DIR, 1 2 4 8 16 32). Unused ranges repeat the last upper key | panel (MULTIMAP EDIT, MM-P4) |
| `controlOut` | `clock` 1 sends MIDI clock (0x0b), `transport` 1 sends Start/Stop (0x0a), `programChange` not 0 sends a program change on the base channel (0x0c); missing in older documents (then `x07` holds all eleven bytes) | firmware (`mmDeskFirmwareTest globalprobe`, B-051) |
| `controlIn` | CONTROL IN: `tempoSync` 0 INTERNAL, 1 EXT MIDI CLK; `transport` 0 IGNORE, 1 ACCEPT (MIDI Start/Stop). A DAW's plug-in sets both (P7, `followHost`) | panel (MM-P4) |
| `control`, `firmware` | CONTROL OUT1/OUT2 and the rest, kept | |

A dump writes the stored global slot; the active global takes it only when its slot is made
active again (SET ACTIVE GLOBAL, 0x56), and not while the machine is on SYSEX RECV. The desk
sends 0x56 once the active slot's dump is read back and the panel is back on the main screen;
over HW MIDI once more before PLAY (the person may still have been on SYSEX RECV).

### 4.5 `mm-desk/machine` (read-only, from the desk, MM-P2)

The machine state the page shows, published by `mmDesk::Desk` whenever it changes:

| Member | Meaning |
|---|---|
| `contract` | The page protocol's version (2; section 2) |
| `engine` | `missing` (no ROM), `unsupported` (not OS 1.32B), `loading`, `booting` (the firmware's start-up screen), `ready` (the main screen came) |
| `pattern.current`, `pattern.queued` | from the status replies; a LOAD PATTERN while playing is queued until the pattern end |
| `kit.current`, `kit.working` | the kit slot, and `clean` / `edited`: the working kit in patch RAM against the stored slot |
| `song.current`, `song.songMode` | the current song; song mode when known |
| `global` | the active global slot |
| `mutes` | MM-P4: `synth` and `midi`, bit t = track t muted, from RAM (the MUTE window and CC 3; made on the machine's panel too); `null` where the engine cannot read them (HW MIDI) |
| `poly` | MM-P4: POLY, the machine's audio mode (status 0x20); `null` until it answers |
| `focus` | 0.6 wave 9: the synth track in focus, its TRACK key (status 0x22, asked with the other statuses), the track POLY plays; the track a `poly` with `t` pressed until the machine shows it; `null` until it answers |
| `polyVoices` | how many notes a chord of the track in focus can have, before POLY is pressed: 6 on the machine. Our own engine plays a chord on the tracks that have no notes in the pattern (7 to 16 first, elektronData/mmVoices.h) while the others play on, so fewer when fewer are free |
| `tempo` | BPM from RAM; `null` while it is not a tempo yet (boot) |

`mutes`, `poly` and `tempo` are memory's, but a value the page set (`mute`, `muteMidi`, `poly`, `tempo`) is
said from the moment the command is taken (so before its result) until memory shows it; memory that still
disagrees after the engine's `settleMs` (1.5 s) wins, so a change on the machine's panel shows
(DESIGN-UNIFY.md 4.4, `deskCore::FieldExpectation`). The page matches its echoes by command id, never by time.
| `desk` | MM-P8: `chain` (the firmware's pattern chain from RAM: `active`, `next`, `patterns`; `null` where not readable, HW MIDI) and `bankGroup` (0 A-D, 1 E-H, -1 unknown) |
| `recv` | the SYSEX RECV session: `state` (`idle`, `toMain`, `entering`, `parked`, `leaving`, `failed`; over HW MIDI `idle` or `waitingUser`), `waiting` (HW MIDI: messages that wait for the person to open SYSEX RECV, sent by `hwSend`), `sending` (dumps in flight), `received` / `errors` (the firmware's own counters) |
| `loading` | `done` / `total` documents read (288); `done` includes `failed`, the slots whose read was given up after its retries (no reply) |
| `roundTripMs`, `error` | the last dump's send-to-read-back time; the last problem, if any |

Other messages to the page: `doc` (`kind`, `slot`, `pending` = sent but not yet
read back, `working` = the current kit's working copy, `doc`), `telemetry` (`step`,
`playing`, `pattern`: the pattern that plays, on our own engine, else `null`, at most every 25 ms, `record`: `off`, `grid`, `live` or `null`, and `songRow`: the song
row the sequencer plays, 0-based, RAM 0x2bdba1, or `null` where the engine cannot read it; the
transport is only here, never in the machine document), `host` (`bpm`, `follows`: in a DAW the host's
tempo, also while it is stopped; see the Machinedrum's data-contract.md, B-030), `link` (Ableton Link in the standalone app; the same file), `audioRun` (B-035: the host's
audio calls and the machine's speed while it starts; see data-contract.md), `cpuLoad` (I-018: the top bar's CPU meter and its popover, every 250 ms; see data-contract.md), `outputLevel` (I-021: the LCD's output meter and volume, every 250 ms; set with `outputGain`; see data-contract.md), `midiIn` (0.6: a note on from outside; the MM page does not read it; see data-contract.md), `mixLevels` (0.8, I-032: the output pair meters on the Mix page, every 40 ms between `mixMeters` on and off; see data-contract.md), `midiStats` (0.8: the MIDI monitor's counts once a second; the page does not read it yet; see data-contract.md), `midiHeld` (0.6, B-062, I-002: the notes held from outside, lit on the Perform keyboard; see data-contract.md), `lcd` (the firmware's 128 x 64 LCD as 2048 hex
digits, row by row, MSB = left pixel, while the engine is not ready),
`catalogue` (the machines, the fixed pages, the enumerations, and since B-049 `ampEnvelope`: the AMPLIFICATION
envelope's times per value 0-127 as OS 1.32B plays them, measured: `attackMs`, `holdSixteenths`, `fallMs` for DEC and
REL, null at 127; `elektronData::mmAmp*`, held against the firmware by `mmDeskFirmwareTest ampenv`), `learn` and
`result` (`op`, `id`, `ok`, `errors`, `note`).

Edit intents (DESIGN-UNIFY.md 4.1, `mmDesk/mmDeskEdit.cpp`): every edit the page makes, in small steps, applied by the
core to its own documents (so a step the machine recorded meanwhile stays). Pattern edits name the pattern (`p`); the
kit edits the kit that plays (`k`, its working kit); the song edits a song (`s`, any of the 24); the global edits the
active global; the library's ops name their slots. A track `t` of a pattern edit is 0-11: the six synth tracks, then
the six MIDI sequencer tracks. Values in firmware units.
- Mix: `level`, `route` (`out`: AB 1, CD 2, EF 4), `input`, `param` (`page` 0-6 a synth track's, 7 a MIDI track's MIDI
  page), `trigPos`, `legato`, `portamento`, `routing`, `midiTrack` (`ch`, `cc`).
- GLOBAL › MIDI (B-051): `globalMidi` (`base`, `auto`, `multiTrig`, `multiMap`: a channel 0-15, null OFF; `span` 0-16;
  `clockIn`, `transportIn`, `clockOut`, `transportOut`, `programChangeOut`), the active global's MIDI CHANNELS, CONTROL IN and
  OUT; `globalReset`, the active global becomes the factory one (`elektronData::mmFactoryGlobal`, measured); the machine
  command `globalSlot {slot}` makes a slot active (0x56).
- Sequence: `step` (`v`: null, `{off:true}` or `{n, a, f, l, notrig?}`), `slide`, `swingStep`, `lock` (`v` null
  clears), `clearLane`, `clearLocks`, `clearPattern`, `steps` (a range of tracks made exactly the rows given: the
  generators), `rotate`, `doublePattern`, `length`, `speed`, `swing` (percent), `transpose`, `arp` (`field`, `v`, `i`
  for a rhythm/offset step), `clearSteps`, `copySteps`, `pasteSteps` (the core's clipboard).
- Sound and Perform (the kit that plays): `machine` (`model`: the SysEx 0x5B id; the SYN page starts at the machine's
  defaults, without `keepFx` the other pages at their neutral values; a processing machine on a track that had none
  listens, INP A+B on track 1, the neighbour elsewhere, with AMP DEC and REL at 127), `clearSound` (GND-SIN at its
  start), `copySound` / `pasteSound` (the machine and its seven pages, the core's clipboard), `params` (`values`:
  `[[t, page, i, v]...]`, MUTATE and a screen's handle), `assign` (`src` 0-5 and `row` 0-1 with `page`, `dest`, `add`
  -64..63; `mirror`, `hpf`, `lpf`), `multiEnv` (`i`, `v`: every track's copy), `multiTrig` (`mode`, `splitKey`,
  `splitTrack` 0-5, `timing`), `kitName` (the kit that plays, live).
- The MULTI MAP (the active global): `multiMap` (`i`, `hi`, `pat` 255 CUR, `ofs` 255 ---, `len`, `trn` -64..63, `tim`),
  `multiMapSplit` (`i`: the range splits at its middle key, the lower half a copy), `multiMapDelete` (`i`: the last
  range then reaches the top key). The ranges past the last in use repeat its upper key.
- Song (`s`): `rowSet` (`i`, `row`: a contract row), `rowInsert`, `rowDelete`, `rowMove` (`from`, `to`), `copyRow`,
  `pasteRow`, as the Machinedrum's (`deskCore/deskEdits.h`): loop, jump and halt targets follow their rows, END stays
  last, 200 rows; the bytes after END stay where they are.
- The library (stored slots): `kitCopy`, `kitPaste`, `kitCopyTo` (`from`, `to`), `kitClear`, `kitRename` (a stored
  kit; `kitName` renames the kit that plays; `soundPut` {k, t, n} puts finished sound n of `catalogue.sounds` onto a track, T7-T16 too), `patCopy`, `patPaste`, `patCopyTo`, `patClear`, `kitStarter` (`k`, `set`,
  `name`: a sound set's kit, `catalogue.starters`), as the Machinedrum's.
  A copy of the kit that plays copies what it sounds like; a kit written into its slot is loaded too (LOAD KIT). A
  cleared kit is six GND-SIN tracks at their start without a name; a cleared pattern has no notes, slides or locks
  (length, speed, swing, arpeggiator, transposes and its kit link stay). The machine asks first (`clearSlot`;
  `overwriteSlot` over a kit with a name, the kit that plays or a pattern with trigs); the page sends it again with
  `force`.

The schema's `$defs/command` says each one's arguments; `doc/modern-ux/intent-cases.json` is the executable spec of
what they do. Every edit carries `g`: the edits of one gesture are one undo step. `set` (`kind`, `doc`: a whole
document) is the intent of an import or a restore (the plug-in's own); the page sends none.

Commands from the page: `ready`, `set` (`kind`, `doc`), `load` (`kind`, `slot`),
`select` (`p`), `loadKit` / `saveKit` (`k`), `loadSong` / `saveSong` (`s`),
`tempo` (`bpm`), `play`, `stop`, `mute` (`t`, `on`), `muteMidi` (`t`, `on`: the MUTE window),
`poly` (`on`, `t`: TRACK t first), `record` (`mode`: `off`, `grid`, `live`), `hwSend` (HW MIDI: the machine is on
SYSEX RECV), `followHost`, `revealRomFolder`, `recheckFirmware`, and the `learn*` family. The
schema's `$defs/command` is generated from the command tables (`mmDeskTest --write-schema`).
`chain` (`patterns`) and `chainClear`: see Chaining below.
`noteOn` (`t` 0-5, `vel` 1-127, `pitch`) and `noteOff` (`t`, `pitch`; without it every note of the track):
the page's keyboard (the home row, the piano roll's and the transpose keyboard's keys), the note intent
both editors share (data-contract.md, the keyboard). The core sends synth track t's MIDI note 48 + pitch
(C3 is pitch 0, -48 to 79) on the track's own channel (the active global's base + t, while t is below
CHANNEL SPAN; else refused with the reason, as without a global). The note off goes where its note on
went; a second `noteOn` of a sounding pitch ends it first; other pitches sound together (POLY). Notes
change no document. The on-screen keyboard's MULTI TRIG / MULTI MAP keys and the joystick still go as
the plug-in's `midi` messages. Over HW MIDI `play` asks first (`transportIgnore`) while the active global's CONTROL IN TRANSPORT
is IGNORE; confirmed, it writes TRANSPORT ACCEPT (a global dump, so it waits for SYSEX RECV).

### 4.6 Tracks 7-16 (our own engine only)

`capabilities.values.tracks` is 16 on our engine and 6 on the ROM and HW MIDI. The document's six-track part never changes;
the rest is in `more`, absent while nothing is on it: `more[0]` is T7-T12 and `more[1]` T13-T16 (its last two tracks are not used).

- Pattern and kit: a layer has the members of a document's tracks, with 62 lock rows and 192 chord notes of its own.
- Song row: `more: [{mutes, trackTranspose[6]}, ...]`.
- Machine document: `mutes.more`, bit n = track 12 + n; `focus` can be 12-21.
- A track number in an edit, a command and the page: 0-5 synth, 6-11 MIDI, **12-21 = T7-T16** (`mmLayers.h`).
- SysEx: a plain dump is T1-T6. All of a document is our own message `F0 7D 4D 4D <kind> ... F7`; a machine ignores it, and an
  export for the machine leaves it out and says so (`leftOut`).
- The engine's state keeps the plain dump in its chunk (`D`, `K`, `G`) and the full one after it in the small letter, so a
  version from before the layers plays T1-T6.

### 4.7 Sound B (our own engine only)

Every synth track can have a second sound, B: a machine with pages and a level of its own that plays the track's notes,
mixed with the track's own sound (A) by BLEND. In a kit's `more` three more layers follow T7-T16's while a track has one:
`more[2]` to `more[4]` hold the sounds B of tracks 1-6, 7-12 and 13-16. Without one a kit has the two layers, as before.

- A sound B's number in `level`, `param`, `params`, `machine`, `legato`, `portamento`, `assign`, `copySound`, `pasteSound`,
  `soundPut`, `clearSound` and `revertTrack`: **24 + the track's place (0-15)** (`mmSecondOf`). Its outputs, its input and its
  notes are the track's; an FX machine is refused.
- Its MIDI page (`page` 7, which it has no other use for) holds `[on, BLEND, movement, speed, DRIVE, WIDE, SPACE, VOICES]`. BLEND 0
  is only A, 127 only B. VOICES 0-5: how many more notes the track plays at once, spread from left to right; the kit has 16
  for all its tracks, the first tracks get theirs first. Keys held together on a track with VOICES 0 are a chord too, on voices
  that are left (the kit stays as it is), but not with PORT, with LEGATO AMP off, an arpeggiator or TRIG POS; recording that chord
  sets VOICES. The track under the fingers gets its voices before the others. DRIVE, WIDE (chorus) and SPACE (reverb) go for both sounds, also while B is off.
- Its multi envelope (`page` 8, six values) is the texture of both sounds: `[NOISE, KIND, BREATHE, RATE, VARY, WEAR]`. KIND 0-15
  are the named noises, 16 mains hum, 17-127 made mixes of crackle, hiss and hum. BREATHE and RATE: the level goes to and fro.
  VARY: every note starts a little differently. WEAR: tape. SPACE is a plate.
- REC-PLAY (40) plays recordings (`native/recordings`): REC which of its sounds, STRT where it starts, RAND how far each note's start
  strays, LOOP the length of the loop (0: once), KEY how much the note moves the pitch, REV backwards.
  It plays on T7-T16 and as a sound B: T1-T6's sound A goes to a real Monomachine, which has no such machine.
- `soundMake {k, t, group, seed}` puts a new sound of a group (pads brass plucks keys organs leads bass) onto a track, the
  same for the same seed. `soundSet {k, t, data}` puts one the page has saved: 256 hex digits, A's machine and seven pages,
  B's the same, then B's MIDI page and texture. The catalogue's `sounds` of these groups carry that text as `values`,
  and a few have `alone`: VOL of A and of B when only one of them goes onto a side of a track. On our engine a finished sound
  also brings its KEY LP and HP bits (`soundPut`, `soundMake`, `soundSet` when A changes), one with a sound B its portamento
  and legato bits too.
- Copying or putting a sound onto a track brings its sound B, or takes the one there away. Step locks move sound A.

### 4.8 Extra effects off

`{"op":"extras","on":true|false}` (the engine menu's EXTRA EFFECTS, both editors) switches what this editor added to the sound:
4.6, 4.7 (also the finished sounds with a sound B, chords of held keys and REC-PLAY) and the app modulators. It is the person's
setting: the apps and plug-ins keep it in their settings (`extraEffects`), the web pages in the browser (`mdmm extras`), never in
a project or a SysEx file. `capabilities.values` says `extras` "on" or "off". Off, `tracks` is "6", and `extrasUsed` says what the
working kit and the pattern that plays have of it ("sound B or effects on T1, T3; notes on T7"), left out when nothing. Every
document keeps its `more` layers and nothing is written for the switch. The Machinedrum's documents have only `extras`.

## 5. Hardware limits (`validate`)

| Document | Limit |
|---|---|
| pattern | slot 0-127; length 2-64; multiplier 0-3; kit 0-127; swing 0-30; transposes -64..63; scale 0-3, key 0-11; arp play 0-4, mode 0-3, range 0-8, length 1-16, trigs 0-7; notes 0-127 (a note on a step without its trig is kept: OS 1.32B takes it, old backups hold it); **lock rows = locked parameters ≤ 62**, lock values 0-127; MIDI notes ≤ 400, chord notes ≤ 192, tracks 0-5 |
| kit | slot 0-127; levels and page values 0-127; an OS 1.32 machine; input 0-6 or none; trigPos a track or none (OS 1.32B keeps one on its own track as none: measured); assign page/dest 0-127 |
| song | slot 0-23; pattern 0-127, LOOP or END; pattern rows: repeats 0-63, 1 ≤ length ≤ 64, offset < length, tempo 30-300 or keep; loops: target < 200 |
| global | slot 0-7; channels 0-15 or off; span 0-16 (0 in an OS 1.x backup); routing mode 0-2 |

Every factory dump and every programmed read-back validates clean (575 documents).

## 6. C++ API

```cpp
#include "elektronData/mmJson.h"      // mmPatternToJson / mmPatternFromJson, kit, song, global
#include "elektronData/mmValidate.h"  // validate(...)
#include "elektronData/mmPattern.h"   // decodeMmPattern / encodeMmPattern, mmLockParams

std::vector<std::string> errors;
auto pattern = elektronData::mmPatternFromJson(*elektronData::json::parse(text), errors);
if(pattern)
	send(elektronData::encodeMmPattern(*pattern));	// on SYSEX RECV
```

`mmDataCorpusTest [--json <dir>] <dir>` checks byte-exact, JSON-exact and valid on every MM dump under a directory.

**Recording (0.6 wave 7).** `record` (telemetry) is also `step`: STEP RECORDING (STOP held + RECORD, manual 1-50;
RAM 0x2bff05, `mmEditorProbeFirmwareTest recording`), with `stepAt`, the step the next note writes (RAM 0x2bff09).
`record {mode: "step", t}` enters it with TRACK t in focus (it writes that track only); again while in it, it only
moves the focus. `stepKey {key}` is LEFT, RIGHT (a rest) or ENTER (clear the step). `liveErase {t, on}` holds EXIT while
LIVE RECORDING plays: the machine erases track t's notes as they pass (manual 1-49). All of them are the machine's keys:
refused over HW MIDI (the `gridRecord` capability's reason).

**The pattern that plays.** Our own engine tells the desk its pattern with every look (`mmDesk::Telemetry::pattern`), and the desk asks for the
status when it changes, so `pattern.current` follows a chain or a song at once. The ROM gives none: the desk asks once a second.

**Song playhead (0.3.5).** `songRow` (telemetry) is the song row the Monomachine plays, one byte at
RAM 0x2bdba1 (`md::MmTelemetry::g_songRowAddress`; found with `mmEditorProbeFirmwareTest songrow`,
checked by `mmDeskFirmwareTest songrow`: at every pass the row's pattern is the one the machine
reports by status, a repeated row shows twice, a loop goes back). A LOOP row is never the row. As on the
Machinedrum the desk publishes the row heard (`deskCore::SongRowHeard`: the byte at PLAY and at each wrap
of the playhead), so a byte that queues the next row early never moves the mark before the pass ends. It is
the machine's only while `song.songMode` is true and the machine plays; the page marks a row only
then, without a render. A LOOP row's target is row byte 3, the Machinedrum row's order (B-038: it was taken to be byte 1, and the machine
went back to row 1 whatever it said; `mmDeskFirmwareTest songloop` plays loops to rows 3, 2 and 1).

**Chaining (MM-P8).** `machine.desk.chain` is the firmware's own pattern chain (manual 1-46: hold
BANK, press the TRIG keys), read from RAM (`md::MmTelemetry`, measured with
`mmEditorProbeFirmwareTest chain`): 0x2bc2c4 active, 0x2bc2c8 the next entry, 0x2bc2cc the length,
0x2bc2d0 + 4 n the patterns, 32-bit big-endian; BANK GROUP is 0x70000b. `{"op":"chain","patterns":[...]}`
checks the machine's rules (at least two, one bank, each once), switches to pattern mode first
(SET STATUS 0x10 = 0: in song mode the firmware keeps the chain but plays the song, measured), presses
BANK GROUP when the chain is in the other half and then BANK + the TRIG keys
(`DevicePort::pressBankTrigs`). Unlike the Machinedrum, a SysEx LOAD PATTERN does **not** end the
chain (the pattern plays once, then the chain goes on, measured); a pick (BANK + one TRIG) or STOP
twice does. So `select` while a chain plays asks first (`breakChain`) and, confirmed, ends it with the
pick's own keys before the LOAD PATTERN; `chainClear` is the pick of the pattern that plays. While the
desk's keys are on their way (or the panel is on its way to or from SYSEX RECV) the latest `chain` /
`chainClear` waits (one at a time, the latest wins). A chain the machine now holds drops a queued pick.
Over HW MIDI `capabilities.chains` is false: Appendix C has no message for chaining or for the keys.
The Song page's palette has ARRANGE | CHAIN; its header says what plays: `SONG nn` in song mode, else
`CHAIN A03»A05` while a chain is active, else `PATTERN A06`.
