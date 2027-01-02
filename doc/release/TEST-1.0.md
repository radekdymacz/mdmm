# 1.0: what a person tests before the tag

The rest runs without a person (doc/release/LOCAL-GATE.md, CI.md). Each line: the action, then what you should see. Write the result behind it; Help > Save Diagnostics keeps the log.

## 1. A real Machinedrum and a real Monomachine over MIDI (gate row F1, 30 minutes each)

Work on a copy: first send yourself a full SysEx backup from the machine. Connect MIDI in and out, both ways, no other gear on the bus. In the editor's engine menu choose HW MIDI, and the machine's ports in AUDIO / MIDI.

What runs without a machine: `nativeCableTest` and `mdHwMidiCableTest` put a stand-in machine (our own engine) at the far end of a MIDI cable that loses, cuts, damages, doubles and delays messages, pulls the cable and plugs it in again, and turn knobs on both sides. These steps are for what only the real machine shows: its own timing, its own controller messages, its SYSEX RECV screen and your MIDI interface.

1. **Connect.** The card "Connecting" goes, and the display shows the machine's own pattern, kit and tempo.
2. **Reconnect.** Pull the MIDI cable for 10 seconds, then plug it in: the editor says that no machine answers, then comes back by itself.
3. **Edit from the editor.** Turn five knobs on three tracks, place four trigs and one lock: you hear each on the machine, and its own screen shows the same values.
4. **Edit on the machine.** Turn two knobs on the machine, then turn another knob of the same track in the editor: the editor shows all three, and the first two don't jump back. Load another kit on the machine: the editor follows. Knobs need the machine's own controller messages switched on in its GLOBAL menu.
5. **Mutes.** Mute three tracks in the editor: the machine mutes them. Machinedrum: unmute one on the machine, and both agree. Monomachine: a mute made on the machine is not shown in the editor; that is a known limit.
6. **Transport.** PLAY and STOP from the editor, then tempo up and down: the machine follows, without a jump back.
7. **Save and load.** SAVE KIT and SAVE PATTERN from the editor, switch the machine to another pattern and back: the edits are there.
8. **A long transfer.** Import one pattern bank with a SysEx file: it ends, and the machine answers the panel after it.
9. **Monomachine MKII only.** In GLOBAL, DigiPRO, read the waveforms while you do nothing else. The machine must not hang (B-195). If it does, note what its screen shows and switch it off and on.
10. **Global.** Import a GLOBAL slot, then check on the machine that its MIDI channels are still yours.

All pass: HW MIDI loses its "beta". One fails: the engine keeps "beta", and the guide names what failed.

## 2. Sound (15 minutes)

1. With your ROM, play a pattern you know well on each editor for two minutes, with the smallest buffer you use: no clicks.
2. Switch to NATIVE ENGINE and play demo patterns 1 to 5 on each: the same songs, close in sound.
3. Both editors open at the same time, both playing: no clicks.
4. If you own the machine: the same pattern on it and on the ROM engine, one after the other.

## 3. Your own work (10 minutes)

1. Open a project made with 0.9.1: kits, patterns, songs and settings are there.
2. Change something, save, quit, open again: it is there.
3. Machinedrum: add a +Drive, save a snapshot, change the pattern, load the snapshot.

## Other systems, by testers

One person each, with the package, 15 minutes: open the standalone and the VST3 in their DAW, play 5 minutes at 128 frames, Save Diagnostics, send the zip.

| System | Who | Result |
|---|---|---|
| macOS on Intel | open | |
| Windows 10 or 11 | open | |
| Linux with Wayland or an NVIDIA card (B-201, B-172) | open | |
