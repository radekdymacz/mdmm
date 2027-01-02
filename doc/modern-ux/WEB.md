# The editors in a browser

Both editors run in a web page on our own engine (`source/elektron/native`). There is no ROM in it and it takes none: the
ROM engine stays in the desktop app. Each editor is **one HTML file** that opens with a double-click and needs no server and no
internet. Nothing here is published by a script; putting it on a site is a separate decision.

    source <emsdk>/emsdk_env.sh
    node scripts/mdmm-web.mjs                    # temp/web-pages/Machinedrum Editor.html, Monomachine Editor.html,
                                                 # Machinedrum and Monomachine Editor.html, Phone Editor.html
    node scripts/mdmm-web-test.mjs               # the module alone, in node: about 5 s
    node scripts/mdmm-web-sampler-test.cjs       # the Sampler page's PLAY by its sound, and its layout: under two minutes
    node scripts/mdmm-web-sampler-page-test.cjs  # the Sampler page by hand: every key, drag and drop: under two minutes
    node scripts/mdmm-web-steps-test.cjs         # one Undo, In the beat, Erase what no kit plays: under a minute
    node scripts/mdmm-web-library-test.cjs       # its library: files, folders, search, trim, favourites, the copy, a reload: about a minute
    node scripts/mdmm-web-mic-test.cjs           # Record on the Sampler page, with a pretended microphone: under a minute
    node scripts/mdmm-web-wav-test.mjs           # Export as WAV, in node: under a minute
    node scripts/mdmm-web-midi-test.mjs          # what a MIDI port's messages do, in node: at once
    node scripts/mdmm-web-page-test.cjs md       # the page in Chromium (Playwright): about a minute; also mm
    node scripts/mdmm-web-pair-test.cjs          # the page with both editors: about two minutes
    node scripts/mdmm-web-phone-test.cjs         # the phone page, with touches
    node scripts/mdmm-web-kept-test.cjs          # what both pages keep: a page closed at once, two tabs, a full store, damaged files: about four minutes
    node scripts/mdmm-web-extras-test.cjs        # the setting EXTRA EFFECTS off and on in all four pages: about two minutes

## How it is made

    the page (skins/, as it is)  <- gm.recv / gmDev ->  mdmmWeb.js + the desk (C++)  <- packets ->  the machine (C++), audio worklet

- **The page** is the plug-in's, unchanged. `deskBridge.js` sees `window.gmDev` and takes it for its host.
- **The desk** (`webDesk.cpp`) is the plug-in's own core (`mdDesk`, `mmDesk`, `deskHost`) with `webDesk` in the place of the plug-in's
  session: SysEx files, samples, meters. It runs in the page.
- **The machine** (`webMachine.cpp`) is `mdNative::Machinedrum` or `Monomachine`. It runs in the audio worklet.
- Both are one WebAssembly module in two instances. They share no memory (that would need special headers from a server): they
  send each other packets (`webWire.h`) over the worklet's port.
- **`page/mdmmWeb.js`** does what the window does in the desktop editor: the start,
  the AUDIO / MIDI panel, Web MIDI, file choosers, downloads, dropped files, zoom, the right-click menu, and what is kept.

A new command of the page that the window handles needs its answer in `webDesk.cpp` (`act`) or `mdmmWeb.js` (`own`). Without one
it is refused with a reason, never lost silently.

## The start

The page opens by itself. A browser gives no sound before the first click or key, so until then the audio context stands still and the
page's clock drives the machine (`tick` to the worklet), unheard: the editor loads, shows and edits as always. The first click or key,
whatever it is for, starts the sound. In a browser that does not run the worklet at all before a click, the start-up picture asks for one
after five seconds.

## Both editors in one page

`source/elektron/web/pair`: the two editors as they are, each in its own frame of one page, with a tab each along the top (or the
key **`**; `#md` and `#mm` in the address open one). A tab's light is on while its machine plays. The page around them, `pair.js`, owns
what they share: the module, one audio context with a limiter, the tabs, and what they do together. An editor asks it through
`MDMM_WEB.pair`, which a page with one editor does not have. Both machines are always on; a MIDI keyboard plays the one in front.

The keyboard is always the front editor's, from the start: the hidden frame is `inert`, and `keyboard()` in `pair.js` gives back what it takes all the same.

On a tablet a finger paints steps; held still on a step it opens the step's menu (`mdmmWeb.js`: the press waits until it moves, lifts or is held).

A site that shows the page in a frame can draw the tabs in a bar of its own, with `postMessage`: `{mdmm:"bar", on:false}` hides these,
`{mdmm:"show", side:0|1}` changes, `{mdmm:"look", dark:true|false}` sets the light or dark look of both editors (each keeps it); the page sends
`{mdmm:"tabs", names, front, playing:[MD, MM], looks:[{paper, ink}, …], dark}` (`dark`: the editor in front) on every change and as an answer to `bar`.

**In sync** is on at first. Its setting is in the TEMPO window under SYNC (MD + MM), in the engine menu under Settings and in the
right-click menu. With it:

- One tempo, one start, stop and pause. The commands for both machines go to the worklet as one, so they start in the same block.
  The Monomachine takes an edit for up to a second and plays only after it (`free()` in `pair.js`): both wait, then start once.
- A pattern chosen on one is chosen on both. While they play, both change where the longer pattern (length by speed) ends: the machine with the
  shorter one gets its command late, and both show the choice at once. Of equal length, or stopped: together.
- One question for unsaved kit edits, whichever machine has them, before anything changes.
- A chain goes to both only when each of its patterns lasts as long on one as on the other (length and speed). While they play patterns of different length
  the longer one gets it first and the other when their ends meet (`Sync.wait`), as with a tapped pattern. A machine in song mode takes no patterns from the other.
  PLAY after a stop starts a chain from its first pattern on both: the old chain is cleared and set again before (`rechain`).
  PATTERN on the SONG page, and a pick of the pattern that already plays, end a chain on both. The Machinedrum forgets its chain in
  a song, the Monomachine keeps it: when the song mode ends, one that only the other machine still has goes too (`songMode`).
- The sounds chosen for a new beat (a sound set, Same sounds, Surprise me, Empty) are chosen for both machines, and one Undo takes them back on both.
  A set is heard at once: a bar on both together when stopped, from the next beat on while the new, empty beat plays.
- Undo while a machine records live (`deskCore/deskTake.h`, `LiveTake`): one step for each round of the pattern, on the machine in front only, and
  never past the start of the take (`history.take`), also in the count-in. A step made on both waits while the other machine records. After Stop
  the rounds are still steps of their own.
- The mute pads (MUTES) hold both machines' tracks in both editors, the Machinedrum's first; on the bar waits for the end of the longer pattern.
- One solo for both, with the sync off too (`solos`): a machine without an S is silent while the other one has one (`soloSet` with `elsewhere`), its tracks
  are dim (`S.soloAway`) and the display says SOLO ON THE MACHINEDRUM. An S there adds a track, M/S off there ends it. A WAV file has the same.
  A held pad plays its track alone, over both machines. "On the bar" and the open pads are one choice for both editors.
- The click is one switch for both, and one machine clicks: the one in front, or the other where that one is silent. With the count-in on, a live
  recording lets both machines count its four beats, heard from the recording one, and both start on the next (`click` in pair.js, elektronData/mdClick.h).
  Any transport key in either editor gives it up. A sound that is being tried (the Sounds window) is kept when the other tab comes to the front.
  First hit starts is one switch too: the first key played in the editor whose record key waits starts both, and `record` carries it (t, vel, pitch).
  Its noteOff waits until the machine has begun (`hitOn` in pair.js).
- One song for both: a row added, copied, changed, moved or taken out goes into the same song of the other machine as long as the two songs have the
  same rows (kind, pattern, target). Repeats, tempo and the part of the pattern go along, so that a row lasts equally long on both: the shorter
  pattern repeats. Where the lengths don't meet, each gets the smallest count with which both end together (32 and 48 steps: three and two), and
  the count goes in those steps. Mutes and transposes stay the machine's own. One Undo takes the row back on both. Two songs that differ are edited alone, and
  the page says so once. Song mode, choosing a song (1 to 24) and PLAY from a row go to both too, but not where one of the two songs is empty.
  Songs 25 to 32 are the Machinedrum's: the answer to loading one says that the Monomachine stays on its song. After "Save them, then play" both start once, when both kits are saved.
- Paste and Clear in a pattern's menu stay on their own machine: the other one's steps are out of sight.

**Files with both machines.** EXPORT SYSEX has "Both in one file", chosen at first while the two are in sync: each desk writes its part with
the same choice (kinds and ranges, cut to the slots it has) and the page joins them. Every message names its machine (`F0 00 20 3C 02` or
`03`), so a real machine passes over the other's part. A `.syx` that comes in is split the same way: each editor gets its messages, in its own
import window, and one Import sends both; a file of one machine opens in that machine's tab. A project file has both machines
(`version: 2`, `machines`); one of a single machine still opens, on its machine. The pages with one editor take their own machine out of either.

The store has the same names as in the pages with one editor, so work from those is there. Don't keep both kinds open at once: the last
one to save wins.

## The phone version

`Phone Editor.html` (source: `source/elektron/web/phone`) is a second page on the same module: **both** machines in one page, with
a layout for one hand. There is no switch between them: the page has one list of tracks, and the chosen track's machine decides which
controls it shows. `#md` or `#mm` in the address picks the machine of the first chosen track. Four instances of the module run in it: a
desk and a machine each. Without an audio worklet the machine runs on the page's own thread instead.

- `phoneHost.js`: the sound, the store, and one `Machine` each: the desk, the packets, commands (`send`), values under a finger
  (`turn`, one command a frame), files. The page sends the desktop editors' own commands and never changes a document itself.
- `phoneModel.js`: one way to read both machines (tracks, sounds, locks, notes), on the desktop editors' tables (`MDX`, `MMX`:
  their files, each set in a function by `scripts/mdmm-web.mjs`). `phoneGraphs.js`: the curves and icons.
- `phoneUi.js`: state, painting, gestures, playing and recording. `phonePages.js`: what each page shows, what its keys do.
  `phoneStart.js`: the start, after every other file.
- One list of tracks (`Tracks` in `phoneTracks.js`): drums, then synths, `"machine.track"` by name. A track is on it when a pattern with
  the kit that plays has steps on it, or when Add put it there; it stays as long as the kit is used (`Choices` keeps it). Up to seven
  stand in one row, more in two that slide, drums above synths. An empty beat begins with three drums and a synth. "Remove track" clears
  its steps in this pattern and leaves the sound in the kit. `U.mach` is the machine of the chosen track (`Tracks.choose`).
  Underneath the machines stay apart: kits, patterns, SysEx and kept work are the hardware's.
- One Undo (`Order` in `phoneTracks.js`): each machine has its own steps, `Order` knows which one had the newest. Steps of one gesture on
  both (tempo, a bar more, a pattern pasted: `Acts.two`) go together.
- Undo after the page was closed (`Past` in `phonePast.js`): the last 30 steps are kept as the documents before and after them, beside the
  work. They are used only by a tap, after the desks' own steps, and only while every document is exactly as the step left it; else they
  go and the work stays. A new beat, a new song or a copy ends what is kept.
- The Monomachine's 16 tracks: the phone counts tracks 0-15. `Sixteen` (`phoneModel.js`) makes one document of the first six and the
  ten in `more`; `Machine.wire` (`phoneHost.js`) turns 6-15 into the desk's 12-21 in every command.
- `phoneTools.js`: the desktop editors' tools as sheets: copy, paste and clear for steps, sounds, kits, songs and rows; rotate, transpose,
  spread evenly, accent amount, arpeggiator, glide, song rows, samples. Left out: MIDI and SysEx (Safari on iPhone has no Web MIDI),
  the Monomachine's MIDI tracks and multi trig, separate outputs, the app's own modulators.
- Sync (`Sync` in `phoneUi.js`, always on): play, stop, tempo and pattern go to both machines. While they play, a pattern comes on
  both at the end of the one that lasts longer; tapped again, now. Mix > Master plays the drums or the synths only (`hush`).
- Delay: a pad plays on touch, nothing is held back, and the end of the mix (`mdmm-limit` in `mdmmWorklet.js`) looks ahead by
  nothing; the browser's own compressor would add 6 ms. Settings shows what the browser says it adds after that.
  Keys that lose nothing (`QUICK`: tracks, Play, record, tabs) act when the finger lands, a step lights and sounds then and is written when
  the finger goes. The sound's clock stands still until both machines are made (`Sound.begin`): Safari adds each buffer that comes late to
  the delay of all that follows (WebKit's RemoteAudioDestination).
- Home Screen: `Home` (phoneStart.js) tells the steps, in the menu and in Settings, and is gone once the page runs from there.
- The page stands still (`still()`): Safari ignores `user-scalable=no`, so a touch only scrolls what can scroll that way.
- Kept work: under the same names as the desktop pages, so on the same site a phone and a desktop window of **one browser** share it.
- Every value is a line (`ln`): drag it sideways or up and down, tap for the exact number; locks, steps and the arpeggio's notes are pads
  that fill (`pad`). The chord key uses the Monomachine's POLY mode:
  a chord's notes play on tracks that have none in the pattern, up to `polyVoices` of them, and the others play on.
- Locks: the row above the grid names the value the steps change (`Pages.lanes`: the usual ones, a dot on those with locks; All opens every
  value and the shapes). A step dragged while nothing plays is heard as the pattern will play it (`Peek`, phoneUi.js): the
  step's values go to the engine with the hit (`MdOwnHit`, `MmOwn::Hit`), so the track itself keeps its own. While it plays, the Sound page shows the
  playing step's locked values (`follow`) until the track's next hit. After STOP the first hit by hand has the track's own values: the
  engine keeps a step's locks until the next trig, and that is the one (`m_stepValues` in both machines).
- Four places at the bottom: **Sequencer** (the start: steps, or notes of a synth; Locks; Pads, which are the note grid of a synth),
  **Sound** (its name opens the sounds; with record on, a drag while playing writes locks), **Mix** (levels and mutes of all tracks;
  a line's picture mutes, its name opens the channel) and **Song** (the song's rows, or patterns). A tap on the display opens the
  drawer: patterns, kits, tempo. What is rare is in sheets: the dots at the top right, the dots in Pads.
- What is held has its tools in the row under the grid, until Done: a step (accent, swing, slide, delete, its values; tap more steps to
  add them), and with `data-hold` (`Grip`) a track, a bar or a pattern.
- The tracks are one line (`Pages.trackKeys`): up to seven fit, more slide, drums first, synths behind a thin rule with their icons in blue, Add
  always at the end. The line fades where it goes on, stays where it stood on another page, and brings the chosen track into view.
- A quick sideways swipe over the steps or the locks goes 16 steps on or back (`Flick`), to the last bar and no further. On Steps a finger that
  moves slowly, rests first, or goes up and down draws steps as before, and so does every drag in a pattern of one bar.
- Swipes (`Swipe`): over the name the next track, over the display another pattern, over the patterns another bank, over a song row its
  Delete key, on an inner page back.
- **Both machines play together**: one tempo, one start. Their packets carry a meeting's
  number, and the worklets take them in the same block (`together` in `page/mdmmWorklet.js`).
- New beats and copies (`phoneBeats.js`): New beat takes the next pattern that is empty on both machines and the first kit without a
  machine on each (its name doesn't count), writes a sound set's kit there (`kitStarter`, `catalogue.starters`), links the pattern to
  it and goes there at once. Duplicate copies the pattern and its kit as it sounds; the copy takes over when the pattern ends. Until
  then it is on the screen already (`Model.pat`; `Model.now` is the one that plays): steps go into it, and a changed sound is copied
  into its kit. No free kit: both share one, and the display says so. Each is one undo step on each machine, and one Undo takes it
  back on both, after leaving the pattern.
- Tempo and recording (`phoneTime.js`): Tap (the average of up to five taps, new after 2 s), a click, a count-in of one bar and "first
  hit starts" are in the drawer's Tempo tab. Click and count-in are made inside the machine's worklet (`elektronData/mdClick.h`,
  packets Click, CountIn and Later in `webWire.h`), so they are on the machine's own clock and never in a recording or a resample; only
  the machine in front clicks. A step is heard 2 to 8 ms after it begins, as on the original, so a click strikes where the step's trigs
  are heard (`trigDelay`), and after a count-in each machine starts that much earlier. While it records, the display has Erase: held, the chosen track's hits go as they pass.
- Roll and the arpeggio have a speed (1/8, 1/16, 1/32, 1/16 triplet), on the playing pattern's beats. Chord is for the fingers: switched off,
  POLY stays on while a chord is written in any pattern. A chain holds each pattern once, so patterns of different length chain on
  the machine in front only.
- One visit to a value's sheet, and one recording, is one undo step. A message is shrunk until it fits the display.
- Mutes (`phoneMutes.js`, Mix > Mutes): every track on the list, several fingers at once; hold one to hear it alone. On the bar:
  what is tapped waits and goes to both machines half a step before the bar of the longer pattern.
- A sample of one's own (`phoneSampler.js`, `Mic`; in Add a track, in a drum's sounds under Samples, and in the Sampler): the microphone or
  any sound file the phone can play, up to 20 s. Its silence is left out, start and end are dragged, it is made as loud as it can be, and
  goes as a WAV through the same way as a loaded file into the first free slot and onto a drum track. A slot in use asks first. An iPhone
  gives no microphone to a page that said "playback" and plays softly or through the ear piece while it is on, so the beat stops, the
  machines' sound stands still, and `navigator.audioSession` changes before and after. A site has to allow it
  (`Permissions-Policy: microphone=(self)`), and the page needs https. The Monomachine has no sampler: drum tracks only.
- Sounds (`phoneSounds.js`, the name at the top of Sequencer and Sound): the tracks of the kits the machine starts with, by kind (`catalogue.sounds`,
  `soundPut`; `mdNative/nativeSounds.h`), beside the list of machines. The sheet stays open, all that is tried on a track is one undo step,
  Put back takes it back. The track keeps its LEVEL; sounds more than 9 dB from the middle one get a nearer VOL,
  and seven that stay nearly silent at any VOL are left out.
- The Song page is the rows, the patterns to add under them and nothing else. A tap on the song's name renames it. Songs opens the list
  (`Song.library`): a tap opens one, also while another plays; New song at its top (`Song.fresh`: the next song that is empty on both, with a
  new beat as its first row: an empty pattern that no song uses and a kit of its own; one Undo); rename, copy, paste and clear at the
  open one. New among the patterns (`Song.part`) is the same as the next row. A row has a key for how often it plays; its sheet shows the
  pattern and the times, the rest is under More, "Start again at the end" in the menu.
- PLAY plays what is on the screen: the song on the Song page, on every other page the pattern. Only while something plays the Song page
  has a key to go to the song, or to loop the pattern (`Song.mode`).
- One song (`phoneSong.js`): in sync each row is written to both machines' current songs at the same place, so no new kind of song is
  needed. Each pattern of a row repeats until both end together, as on the computer (32 and 48 steps: three and two). A row that gets a
  tempo gives the song's first row the one that plays, or the second round would start in the last row's. Two songs
  that differ (the original demos) are one list too, side by side by time (`Song.merged`): a new row wherever a row of either begins. They
  play as they are. The first change asks, then writes that list into an empty number of both (`Song.join`) and goes on with the change; the
  two songs stay. Loops with a count are written out; the shorter song goes round, or is silent, until the longer one ends. Where the speeds
  of the two don't share a step the drums' rows are used. With nothing on one machine the other's rows are both's, without a question.
  Choosing a song moves both machines, whatever the two songs hold (the Machinedrum's 25 to 32 are its own).
- The project is one file with both machines, version 2, the same as the computer's page with both editors. The engine's whole state is
  asked for once a minute while it plays; every document that changes in between goes into a journal in the same store 0.3 s later
  (`Machine.noteChange`), and back in with `set` after a forced end. It belongs to one kept state (`base`) and is dropped with another.
  A change of the chosen pattern goes in too (`pat`), also when no document changed. A page that is hidden writes it at once.
  The pattern alone also goes to `localStorage` at once (`KeptStore.pattern`, the same for the phone and the computer), for a tab that is closed; the newest of the two counts.
- What the pages say and mark: a sheet over the display repeats the display's line in its head; a dot means a kit that is not
  saved; a dot under a bar's number: the track has steps there; "MD A03  MM A01" stands in the display while the machines differ. Full
  value names come from `ValueNames` (shared with the desktop pages) where it is loaded, else the short ones.
- A tapped pattern or a chain ends a song that is on (`Beats.noSong`), as New beat does.
- PLAY with a chain on starts it from its first pattern on both (`Sync.run`): the stop before a start ends the Monomachine's, so the old
  chain is cleared and PLAY waits until the new one is in.
- Ending the song ("Loop this pattern") ends a chain on both too (`Song.loop`), after the song is off: the Monomachine keeps a chain behind a song that never played.
- Chains: play starts what was chosen, a lit Chain key or one tapped pattern ends it; each pattern once, one bank, as the desks want.
- The roll opens at the notes of the track (`Pages.roll`); the bar keys under it follow its place. Two values can be turned with
  two fingers and are one Undo. Sideways, a drag along a track of the whole pattern paints steps (`G.cell`).
- The Monomachine's two sounds (`phoneLayers.js`, mm-data-contract.md 4.7). In the phone's numbers sound B of track t is 16 + t, with
  pages 7 (BLEND and what goes with it) and 8 (the texture) after the machine's seven. BLEND stands under the note grid and on Sound;
  Sound shows A + B, A or B. A chosen sound is silent: the keys under the list play it. One's own sounds are the computer page's
  (`mmeditor.sounds`). Chords stay on their track, without POLY, and a written chord raises VOICES.
- Light and dark (`Look`): the sun or moon key at the top right sets the page. The choice is the computer pages' own (`mddesk.plate`,
  `mmeditor.plate`), so pages of one site share it. Until someone chooses, the page is light. In
  phone.css `.dk` and `.lt` are the look, `.md` and `.mm` the machine (display, fill, accent).
- Undo while recording (`Take`): one step for each round of the pattern (of 16 steps at least); a hit played early for step 1 is the next
  round's, and 2.5 s of rest or Erase end a step too. Until Stop or Record off, Undo stays inside the take, or after a new beat made in it.
  One press of Erase is one step. Undo names the pattern when it is not the one on the screen (`places`).
- Meters (`Meters` in `phoneUi.js`): Mix asks both machines for `mixLevels` and draws `tracks`; the ROM sends none, so none show.
- Export as WAV (`Wav` in `phoneFiles.js`): a sheet in Files on `page/mdmmRender.js`. It goes on while the sheet is closed. The ready
  file waits for a tap, because an iPhone opens its share sheet only on one. `Wav.old`: the beat is another one than in
  the ready file; the sheet says so. The Solo key's solo stays on other pages (an S on
  the Mix tab) and in the project, as the computer's page keeps it (`soloSet`, `setup.solo`). Our
  engine keeps the solo beside the mutes, so the page changes no mute for it and a song's row can't break it. A machine without a solo
  track is silenced at its output (`hush`).
- As an app: Safari on an iPhone gives a page the whole screen only from the home screen (Share, Add to Home Screen), where it keeps
  its own work, apart from Safari's. The icon and the tags are in the page; no manifest is needed. To start **without a network** a site
  serves `phone-sw.js` beside the page, puts `<meta name="mdmm-offline" content="1">` in its head, and allows it in its policy
  (`worker-src 'self'`, `connect-src 'self'`).
- Not in it: MIDI, SysEx, the lock and control editors, MM MIDI tracks; the desktop pages have them.
  Tested in Chromium with touches (`scripts/mdmm-web-phone-test.cjs`); the first version also ran on a real iPhone.

## What is kept

`web/page/mdmmKept.js`, the same for the computer's pages and the phone's, in the browser's IndexedDB, per editor:

- the machine's whole state and the editor's setup, every 5 s when something changed, also while it plays, and when the page is hidden.
  The machine writes its state in parts, a few per audio block, so the sound goes on, but it takes a second or more;
- a **journal** of the documents (patterns, kits, songs, the kit that plays, the computer's global too) that changed since that state,
  0.2 to 0.3 s after a change. A page that is closed this instant writes it to `localStorage`, which needs no time. At the next start
  they go back in with `set` (`bringBack`); the whole state then has them;
- a project that was opened, or a new one, at once.

**Two tabs.** Each goes on from the state it found (`at`). When another tab has put work there meanwhile, this one doesn't write over it: it
says that the other tab keeps the work, and offers to keep its own or to load the newest. A tab nobody worked in says nothing.
What a tab only brought back from the journal stays the work of the tab that wrote it, and a pattern chosen there is nobody's, so neither stops
the tab that is worked in. With both editors in one page the File menu says "kept" only when both machines are, and names the one that isn't.
**A store that refuses** (full, not allowed): the page says so once, and the File menu no longer says that the work is kept, until a write
goes through again. **A damaged project** is refused before it replaces anything (`mdmm_state_whole`: the block, and every document's checksum).

MAIN's level is kept too, and goes into a project file. The chosen pattern is kept on its own at once (`Keep.follow`, `KeptStore.pattern`), and chosen again at the start when the state is older; the phone page shares it.
KEEP MEMORY: OFF starts from factory memory each time.

New project…, Open project…, Save and Save as… work on a `.mdmmweb` file (JSON: `format`, `version`, `machines`: the same states and
setups; the page with both editors keeps both machines in one file). Chrome and Edge write into the same file again (Cmd/Ctrl+S;
Shift: Save as; Cmd/Ctrl+O: Open); a browser without that file access downloads a new one. New and Open ask first when there is work
that no file holds. The desktop app does not read these files yet.

## The Sampler page

The browser version has a Sampler page of its own (`web/page/mdmmSampler.js`, `.css`; the apps keep theirs). `mdDeskSampler.js` hands the
page over when `SamplerPage` is there, and keeps the audition, the loading, the clipboard, the RAM steps and the words, which the new page uses.

- Left: the track list of PATTERN and KIT. Orange numbers: the tracks that play the chosen slot. Middle: the chosen sample (display with
  start, end, hold and decay, eight values), the 48 slots, RAM 1 to 4. Right: Library, Record, RAM.
- Sizes: sixteen columns beside the track list (display 8, values 4, right side 4), the slots twelve across on the first twelve. Nothing
  moves from slot to slot; the page test measures it at four window sizes.
- The markup is written once (`SHELL`), then only what is different (`put`). A slot's place follows the selected track.
- A slot is replaced or erased at once, with Undo sample; it asks only when another kit plays it (`kitsOf`).
- Our own engine erases a slot with a sample of no length (`Profile::emptySlots`), since it has no panel whose keys could be pressed.
- Undo (key and Ctrl/Cmd+Z) takes back the newest step, a sample's or the work's (`SamplerPage.steps`). Filling an empty slot is no step yet.
- A slot that no track plays has its own eight values (`own`, kept in the browser under `mdmm-slot-values`): turned, dragged on the wave, heard
  with PLAY. A track that gets the sample takes them; a slot that loses its track keeps the track's. They are not in the kit before that.
- RAM 1 to 4: the engine hands out what was recorded (`mdmm_desk_sample(1, slot)`), when the recorder rests or, in a loop without a rest, when the
  next take starts. So the wave, PLAY, Export WAV and Keep as a sample (the library and the first empty slot) work as for a slot.
- **One Undo** (`web/page/mdmmSteps.js`, `StepList`): the Undo and Redo keys take back the newest step on any page, the document's, a slot's or the
  values of a sample on no track. The document keeps its own list (its counts tell this one); the slots' samples are kept here, before and after, up
  to 40 MB. `together()` makes one step of a sound into a slot and onto a track, of Erase all and of Erase what no kit plays. The apps keep "Undo sample".
- **In the beat** (key in the library's foot): a click or an arrow key puts the sound on the selected track at once, while the beat plays. It takes the
  track's own slot when no other track or kit plays that one, else an empty slot. Put back (Esc), Keep (Enter); anything else that is done keeps it. One step.
- **Erase what no kit plays** (key beside the memory): asks first, with the names; only when all 64 kits are read.

### The library

`web/page/mdmmLibrary.js` keeps the sounds (`SoundLibrary`), `mdmmSampler.js` shows them. They belong to this browser on this computer, not to
the project: a project holds what its 48 slots hold.

- The store: IndexedDB `mdmm-sounds` with `sounds` (name, folder, kind, length, rate, trim, star, wave), `audio` (16-bit mono, by id) and
  `marks` (kind, star and trim of sounds that are not ours to change). Other tabs hear of changes over a `BroadcastChannel`. At the first
  own sound the page asks the browser to keep the store (`storage.persist`); Safari may still empty it after seven days without a visit.
  Without a store the sounds last as long as the page, and the page says so. More than fits is refused with a reason.
- Where sounds come from: recordings (kept as soon as they end), files and folders (keys, or dropped anywhere on the page; WAV, AIFF, what
  the browser can decode, SysEx and zip), the starter sounds, and the machine's own samples in a page that has them (`mdmm_rom`).
  WAV and AIFF are read by our own code, sample for sample; stereo is mixed to mono, and a sound has at most two minutes.
- The kind (kick, snare...) is guessed from the name and can be changed. The search takes words from name, folder and kind.
- "Save a copy" writes a zip of WAV files with `sounds.json`; adding that zip brings everything back, on any computer.
- Into a slot or onto a track goes the chosen piece (Start to End). A track gets the first empty slot, or one that has the sound already.

The starter sounds (356, made with our own engines) are not in this repository. A site serves them in the folder `starter-sounds/` beside
the page: `sounds.json` and one FLAC a kind. They are fetched only when the Sampler page is first opened; without them, or from a file on
the disk, the library simply has none.

### Record

`web/page/mdmmMic.js` takes up to 20 s from the microphone or a sound input. The beat stops, silence is left out, start and end can be
dragged in the small display, and the piece is made as loud as it can be and goes as a WAV through the same way as a loaded file. A site has
to allow it (`Permissions-Policy: microphone=(self)`), and the page needs https. A recording goes into the library.
An app would need the input in its window: WebView2 and WKWebView ask the host for it, and on the Mac the app's Info.plist needs
`NSMicrophoneUsageDescription`; in a plug-in the DAW's own permission counts.

## PLAY on the Sampler page

The big PLAY plays the slot as the track under Playback plays it (`noteOn`, `audTrack` in `mdDeskSampler.js`): its values, effects and
level. PTCH bends what sounds; the engine reads the other values at a note's start, so the page plays the sample again when one is
turned, while it sounds and up to 2 s after. No track, a muted one or a live recording: `audition` with the
eight values (the slot's own or the track's), which the engine's own sample player renders (`Machinedrum::samplePlayed`),
mixed at .3: as loud as a track with VOL and LEV at 127 plays it (`webMachine.cpp`), so the two don't differ by 16 dB or more.
`scripts/mdmm-web-sampler-test.cjs` listens to it, and checks that nothing on the page moves from slot to slot.

## Export as WAV

File menu, "Export as WAV…": the pattern (1, 2, 4 or 8 times) or the song, both machines in one file or each alone, as a loop or
with the last sounds. Stereo, 44.1 kHz, 24 bit, with unsaved sounds, mutes, levels and master effects; without the click and the
count-in. The sheet is `skins/shared/deskFiles.js` (it shows where the host says `wav: true`), the sound `page/mdmmRender.js`.

- It makes an instance of the module of its own, gives it the state a project would keep, and renders on the page's thread in parts
  of 24 ms. The machines that play are not asked for anything but that state. The phone page carries the same file.
- The length comes from the documents (pattern lengths, speeds, the song's rows and tempos), to the sample.
- Loop: a pattern plays once more than asked, the first time is left out, and the first 10 ms go over from what follows the end. In a
  song, and where two patterns don't end together, the ring-out is laid over the start. A song that goes round for ever is there once.
- Ring out: until it is quiet (-80 dB), 20 s at most, then faded.
- The delay between a step and its sound is left out (`HEARD`). A change in the engine's voice start shows in the test.
- The two machines keep the balance of their volumes; the file goes through the same limiter as the page's sound.
- The limits: one file for each track is not there; the desktop apps don't have it yet.

## Good to know

- 44.1 kHz always (the engine's rate); the browser resamples for the device. Only the main outputs A and B are heard.
- Chrome refuses a `blob:` worklet script in a page opened from a file and takes a `data:` one; the script tries both.
- The worklet has no fine clock: the CPU meter adds up whole milliseconds over a second.
- MIDI in (`web/page/mdmmMidiIn.js`): on the Monomachine a keyboard plays the track the page has selected, whatever its channel, with
  velocity, the sustain pedal (CC 64), the bend and the wheel (the joystick); a controller's other knobs change nothing. AUDIO / MIDI has
  BY CHANNEL for the machine's own way. The same key from two ports within 40 ms is one key, and one port's clock counts at a time.
- Sound in hand: the page asks for 20 ms (`latencyHint`), so that a block that takes longer is no crackle, and ends in a limiter
  (`mdmm-limit`). The engine is built with vector code (`-msimd128`): Chrome, Edge and Firefox since 2021, Safari since 16.4.
- Too slow for every voice: the worklet tells the Monomachine 20 times a second how much of the time the sound took, both machines
  of a page together (`Monomachine::setLoad`; the phone page counts a fifth more, its blocks are shorter). Near all of it chords play fewer voices: those let go longest ago fade out in 20 ms,
  then the oldest keys of the largest chord; a track keeps its last voice. They come back as the load falls. WAV export plays all.
- A viewer that refuses worklet scripts (some apps' file previews): the single-machine page runs the machine on its own thread, with more latency.
- Safari has no Web MIDI. The panel says so.

## Not there yet

MIDI Learn and plug-in parameters, SysEx from a MIDI port, more than two outputs, desktop projects, editing a real machine over
MIDI.

## With the originals' sound and songs

The build takes in `originalSamples/`, `originalTables/` and `originalContent/` of `source/elektron/native` when they are there, as the
desktop build does (their scripts: `scripts/mdmm-original-*.py`), and says so at its end. Such pages hold Elektron's data and are for that
computer only: use `--out` for a folder that no one publishes, and do not send them.

On a computer without Emscripten, node alone is enough. The pages are compiled elsewhere with a place for the data and none of it inside:

    node scripts/mdmm-web.mjs --slots                       # anywhere: temp/web-slots-pages
    node scripts/mdmm-web-original.mjs --pages DIR --out DIR   # where the three folders are
    node scripts/mdmm-web-test.mjs "DIR/Machinedrum Editor.html"

The engine reads its table slots at the start then (`webOriginal.h`, `mdNative/nativeOriginalData.h`): `--slots` sets
`MDMM_ORIGINAL_SLOTS`, which makes them plain arrays. The apps and plug-ins are built the same way (`source/elektron/native/PROVENANCE.md`).
The data is one block with a version, a size and a
checksum. A page whose tables are not exactly the ones it was built for refuses to start and names the table.
