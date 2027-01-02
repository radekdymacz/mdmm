/* ===== Host (P6): the seam between this UI and what plays it =====
   In the plug-in, mmAdapter.js sets window.MMHost before this script runs, and the real machine
   plays: its transport, its library, its undo and its questions (in C++). A host implements every
   call below (sync-mmstudio-skin.py checks both ways); the mockup hands those actions to it.
   Without one (the browser mockup) the demo host plays the edits (mm-mockup/demo/54-demo.js, DESIGN-UNIFY.md
   4.6: the same intents, shown through their writes over the example's documents, and snapshot
   undo) and the mockup's example engine the rest: a local clock, a pretend boot, its library and
   its own questions.
     start()                          the page is up
     intent(op, args)                 a gesture's edit as the machine's intent (edit(), 60-ui.js; DESIGN-UNIFY.md
                                      4.1): the op and its arguments in the contract's vocabulary, knob and lock
                                      values and song rows in the page's units; the host sends it with the
                                      gesture's id and shows its effect at once
     commit()                         the gesture ended: the next intent is another undo step
     library(op, args)                the library's slot ops (kitCopy, kitPaste, kitCopyTo, kitClear, kitRename,
                                      patCopy, patPaste, patCopyTo, patClear): intents of the host's machine, which
                                      asks before one loses something; without it the example engine's library
     undo(), redo(), history()        undo lives with the host; history() = {undo, redo} counts
     playing(), settled(kind, slot), kitMark(), working(), starters(), hear(pitch, on), redraw()   for New beat and Duplicate (deskBeat.js): the pattern the machine plays, whether a
                                      slot's document is the machine's (not on its way), the kit as it sounds now (to compare, and its document), and the view shown again
     togglePlay(), ownsClock          the machine is the sequencer
     selectPattern(p, now)            LOAD PATTERN (now: STOP, LOAD PATTERN, PLAY)
     kit(op, k)                       "save" | "load" | "saveAs" | "reload" | "undo" (the machine's UNDO KIT, MM-102)
     tempo(bpm), mutes(state)         the machine's tempo; the tracks' mutes or solos changed (synth and MIDI); state {solo, mutes}: the soloed tracks and, while one holds, the person's mutes (kept with the project)
     keyMode(mode, t)                 the keyboard mode changed ("normal" | "multi" | "map" | "poly"): POLY
                                      is the machine's audio mode, on track t (0-5: its TRACK key; again with
                                      another t while in POLY: POLY moves there)
     record(live)                     true (the RECORD key, Alt+Space): LIVE RECORDING, also when stopped; "grid"
                                      (the ▶ menu): GRID RECORDING; while one runs: off
     loadSong(slot)                   LOAD SONG: the song slots' Load makes slot the machine's song, the one
                                      the Song workspace edits
     saveSong()                       SAVE SONG: the machine's song into its slot (the song slots' Save)
     chain(patterns), chainClear()    MM-P8: the Song palette's CHAIN: the machine's own pattern chain (one
                                      bank, each pattern once, played in order and looped), and its end; what
                                      the machine then plays comes back through MMView.show
     waiting(), sendNow()             HW MIDI: how many messages wait for the machine's SYSEX RECV, and the
                                      person says it is there (the pattern field's SEND n dialog)
     sounds()                         the machine's finished sounds: {name, kind, from, machine} each (deskSounds.js)
     waves()                          the DigiPRO waves as the engine plays them: {original, single: S01-S32 and the one behind, digipro:
                                      D01-D64, sid: [MIX], 128 points a cycle, drums: DPRO-BBOX's 24, highest and lowest of 128
                                      parts each, rec: how loud REC-PLAY's recordings are, 64 hex bytes each} (deskWaves.h); null: there are none
     keepSounds(all)                  the person's own sounds, for the plug-in's file ({user, fav, gone, goneFav}; without: read it), which
                                      comes back through MMView.setSounds; false: there is no file, the browser keeps them
     selected(t)                      the synth track the page has selected, after every drawing (a MIDI keyboard plays it)
     soundValues(t)                   track t's 56 values as the kit document has them, page by page
     playKey(note), keyUp(), joy(xy)  the keyboard (a key pressed, the keys let go) and the joystick
     noteOn(t, pitch, vel),           the home row, the piano roll's and the transpose keyboard's keys: the
     noteOff(t, pitch)                note intent, as on the MD (synth track t, pitch semitones from C3; the
                                      core plays it on the track's own MIDI channel)
     learning(on), learnTarget(target), learnBind(target, cc)
                                      LEARN on or off, the value clicked, the knob row pressed for it (1-8): that row's CC
     learnAdd({cc, ch, t, pg, i}), learnInvert(index), learnRemove(index)
                                      the CC rows' Add target, Inv and x: the plug-in's mappings, by index in the learn
                                      document; the document comes back through MMView.setLearn
     knobTurn(k, v)                   knob row k (0-7) dragged to v on the Control page: the plug-in's host parameter
                                      Knob k+1 shows it (a DAW maps or records it); the page moves the targets itself
     modulators(setup)                the Control workspace's app sources or links changed: the
                                      host's engine runs them ({sources, links}, ctlSetup()); it
                                      shows their moving values with MMView.setModulation
     notes                            the host's words for the Control sources ({ccSource, appSource})
     engine(kind), firstRun(), bootScreen(on), renderPst(), engineLabels, menu(x, y) (the editor's menu at that point: the host draws it with DeskMenu, I-008)
     syxChoose(), syxExport(request), syxStart(kinds, skip, {placeAt, checkOnly, readBack}), syxStop(), syxPlace(placeAt), syxExportInfo(),
     machineReset(how)   SysEx import and export (P7, B-019; 0.6: SPECIFIC place, VERIFY ONLY, kinds and ranges, Reset machine…): the host's file
                                      dialogs; the preview and progress come back through MMView
     removeRom(info)   REMOVE in the LOAD ROM card (moves the image to the "removed" folder; nothing is deleted)
     useRom(name)   Use <name> in the LOAD ROM card: this instance runs that image of the ROM folder
     romManage()   LOAD ROM in the engine menu (a host shows which firmware runs, ADD, USE and REMOVE; none: the start-up card)
     follow()       I-003: the engine menu's FOLLOW PLAYED TRACK on / off; the state comes back with MMView.setFollow, and the
                                      host selects the track a MIDI controller played with MMView.selectTrack
     autoReceive()  I-070: the engine menu's AUTO RECEIVE on / off; the state comes back with MMView.setAutoReceive
     extras(on)     the engine menu's EXTRA EFFECTS; the state comes back with the machine's capabilities (MMView.setExtras)
     memory(what)   I-024: "keep" (the engine menu's KEEP MEMORY on / off) or "factory" (RESET MACHINE…'s Start from
                                      factory memory, asked by the panel); the state comes back with MMView.setMemory
     chooseRom(), revealRom(), recheck()   the start-up card's keys (P7): the native file chooser for the
                                      firmware, the ROM folder, look again (the page never reads the ROM)
     audioDoc(), audioSend(command), audioMeter(on)   the AUDIO / MIDI panel's devices
     mixMeters(on)                    I-032: the Mix page's output meters: on while the page shows Mix (and the window is
                                      visible), off when it leaves; the host then feeds MMView.mixLevels(message)
     globalSlot(n)                    GLOBAL's slot keys: make global slot n (0-7) the active one (B-051)
     waveList(again), waveChoose(w), waveLoad(), waveRename(w, name), waveCopy(from, to), waveErase(w | -1), waveUndo(),
     waveSendNow()                    0.9 wave 2, the GLOBAL page's DigiPRO card (118-digipro.js): the 64 user waveforms
                                      read (again), a file for a Load into position w (the host's chooser; its preview
                                      comes back through MMView.setWaveFile), the change asked, the card's undo, HW MIDI's
                                      Send; the list comes back through MMView.setWaves
     transport(op, args, done)        wave 2, the transport beyond PLAY and STOP: op pause | resume | stop | panic |
                                      playFrom {i} (a song row) | nudge {pct} (the tempo pct % off while held, 0 =
                                      back); done(ok) once the machine answered (128-transport.js). Wave 7: record
                                      {mode: "step", t} (STEP RECORDING, TRACK t in focus), stepKey {key: left | right
                                      | clear}, liveErase {t, on} (EXIT held while LIVE RECORDING plays); the host gives
                                      the cursor back with setRecord(mode, stepAt)
   The view's side, for a host: window.MMView (130-main.js): values to read; show(view), the one
   writer of the state's document members (the machine's documents as the host derives them,
   DESIGN-UNIFY.md phase 1: the current pattern and kit, song, global, tempo, mutes, POLY, what
   plays); setters for the rest (the library's other slots, the LCD picture, the held key, the
   pattern field's RECV state, the engine words, RECORD state); and disable(capability, reason)
   for what the host's engine cannot do (NA_SEL maps each capability to its controls, NA_INFO
   lists those with none). */
const HOST=window.MMHost||window.MMDemoHost||{};
/* the example engine's own changes to the state shown (no intent): the browser mockup's demo host's view follows
   them (window.MMDemoHost, mm-mockup/demo/54-demo.js; never in the plug-in) */
function demoRebase(step){if(window.MMDemoHost)window.MMDemoHost.rebase(step)}
/* the plug-in's host implements every call of the seam (53-seam.js) */
if(window.MMHost){const miss=MM_SEAM.host.filter(k=>!(k in window.MMHost));if(miss.length)console.warn("MMHost lacks "+miss.join(", ")+" (53-seam.js)")}
