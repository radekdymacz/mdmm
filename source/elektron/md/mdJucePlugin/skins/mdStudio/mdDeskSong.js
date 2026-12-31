"use strict";
/* Song: the song slots (deskSongSlots.js, the host below), the palette (PATTERN goes to the pattern, CHAIN numbers
   the machine's own chain, SONG adds to the song), the selected row's inspector (not with CHAIN) and the arrangement
   grid. Dragging pads and rows onto the grid is mdDeskGestures.js's. */

/* ===== Song ===== */
function patLen(p) { return lengthOfPattern(p); }
function hasPat(p) { const d = Docs.patterns[p]; return !!d && d.tracks.some(t => t.trigs.length); }
const rowLen = r => r.len ?? (patLen(r.pat) - (r.ofs || 0));
const songSum = () => songLength(V.song, V.bpm, rowLen, r => stepLong(Docs.patterns[r.pat]?.tempoMultiplier), n => n - 1);
function songSteps() { return songSum().steps; }
function songTime() { return minutes(songSum().seconds); }
function loopOf(i) { return V.song.findIndex((r, k) => r.type === "loop" && k > i && r.to <= i); }
function songCmd(op, args, optimistic) { cmd(op, Object.assign({ s: V.songSlot }, args), undefined, optimistic); }
/* row i becomes r (a view row): sent, and shown at once */
function rowSet(i, r, g) { songCmd("rowSet", { i, row: rowToContract(r, patLen), ...(g ? { g } : {}) }, [[["song", i], r]]); }
/* its tempo (undefined: keep), with the song's first row in the same step where it needs one (FirstTempo) */
function rowTempo(i, bpm) {
	const f = FirstTempo.edit(V.song, V.songSlot, i, bpm, V.bpm), g = f && Bridge.gesture(), r = V.song[i];
	if (f) rowSet(f[0], { ...V.song[f[0]], bpm: f[1] }, g);
	rowSet(i, { ...r, bpm }, g);
}
/* One palette and one switch, PATTERN · CHAIN · SONG (S.songPick): what the machine plays and what a pad click does.
   PATTERN: the pad goes to that pattern (queued, ⇧: now; the machine is in PATTERN mode). CHAIN: the pad is numbered
   into the machine's own chain (live, one bank, loops; chainFooter). SONG: the pad is added after the selected row of
   the song (stored, any bank, loops and jumps; heard after STOP + reload; the machine is in SONG mode). A key sets the
   machine's mode too (seqMode); a mode the machine reports (the LCD's PLAY key) moves the switch (songModeSync). */
S.songPick = null; S.songModeSeen = undefined; S.songMore = false; S.chainDraft = []; S.chainTimer = 0; S.chainSent = false; S.chainWas = false; S.chainOwnEnd = false; S.chainPending = null; S.chainWaitFrom = 0; S.modeSentAt = -1e9; S.modeWanted = false;
const SONG_PICKS = [["pattern", "Pattern"], ["chain", "Chain"], ["song", "Song"]];
/* B-162: the machine's chain ended without the page (a pattern pick, the LCD): the pads start over and the CHAIN key goes back to
   PATTERN, as the screen would otherwise say CHAIN over a machine that plays one pattern. Not while the page's own chain or Clear
   is on its way (chainPending: until the machine shows it, 4 s at most), and not for the page's own Clear (chainOwnEnd: CHAIN stays, the pads are empty). */
function chainSync() {
	const c = chainDoc(), act = !!(c && c.active), p = S.chainPending;
	/* a send waits for the machine to show it (a slow host: while it still applies the keys, tx, the wait goes on) */
	if (p && (act && p.patterns ? JSON.stringify(c.patterns) === JSON.stringify(p.patterns) : !p.patterns && !act)) S.chainPending = null;
	else if (p && performance.now() > p.until) { if (machineState().desk?.tx && performance.now() - (p.born ??= performance.now() - 4000) < 12000) p.until = performance.now() + 1000; else S.chainPending = null; }
	if (act && !S.chainWas) { S.chainOwnEnd = false; if (S.songPick === "pattern" && !p) S.songPick = "chain"; }	/* PATTERN ends a chain: one that is there now was made elsewhere */
	if (S.chainWas && !act && !S.chainTimer && !S.chainPending) {
		S.chainDraft = []; S.chainSent = false;
		if (!S.chainOwnEnd && S.songPick === "chain") S.songPick = "pattern";
		S.chainOwnEnd = false;
	}
	/* a chain the machine plays that the pads do not show (made elsewhere, or kept while another key was lit): the pads show it */
	else if (act && !S.chainTimer && !S.chainPending) {
		/* only a chain of the bank the page shows: the draft of another bank is filtered away by renderSong, a refill would render every tick */
		const mine = c.patterns.every(p => p >> 4 === S.bank) ? c.patterns : [];
		if (JSON.stringify(S.chainDraft) !== JSON.stringify(mine)) S.chainDraft = mine.slice();
	}
	S.chainWas = act || (S.chainWas && !c);
}
/* the machine's chain changes between renders (the LCD, a pick): watched on its own clock, a render only when the page has to change */
setInterval(() => { if (S.ws !== "song") { chainSync(); return; } const k = S.songPick + S.chainDraft.join(); songModeSync(); if (k !== S.songPick + S.chainDraft.join()) render(); }, 300);
function songModeSync() {
	chainSync();
	const sm = V.songMode;
	if (!SONG_PICKS.some(([k]) => k === S.songPick)) S.songPick = sm === true ? "song" : chainDoc()?.active && sm === false ? "chain" : "pattern";
	if (S.songModeSeen !== sm) {
		S.songModeSeen = sm;
		/* B-162: a report of the mode before the one just asked for (SONG, then CHAIN at once: SONG's answer comes late) is not the person's choice */
		if (performance.now() - S.modeSentAt < 2000 && sm !== S.modeWanted) { }
		else if (sm === true) S.songPick = "song"; else if (sm === false && S.songPick === "song") S.songPick = chainDoc()?.active ? "chain" : "pattern";
	}
	else if (sm != null && performance.now() - S.modeSentAt > 2000 && (S.songPick === "song") !== (sm === true)) S.songPick = sm ? "song" : chainDoc()?.active ? "chain" : "pattern";
}
/* B-072: every key sends the mode, as the PATTERN | SONG switch did before 0.6: V.songMode is the view of the last
   render and the machine's answer to a key just pressed may not be in it yet (SONG, then PATTERN at once: PATTERN
   sent nothing, the machine stayed in SONG mode and the switch went back to SONG) */
SongMarks.watch(() => document.getElementById("tl"));
function songPickSet(v) {
	/* B-162: a chain still waiting for its 150 ms (chainSoon) is not sent into the other mode: its keys are PATTERN mode's gesture */
	if (v !== "chain" && S.chainTimer) {
		/* a pending Back/Clear that ends the chain still goes out (page and machine agree); an unsent chain is dropped */
		const wasClear = canDo(V, "chains") && S.chainDraft.length < 2 && (chainDoc()?.active || S.chainSent);
		clearTimeout(S.chainTimer); S.chainTimer = 0; S.chainWaitFrom = 0;
		if (wasClear) { S.chainOwnEnd = true; S.chainPending = { until: performance.now() + 4000 }; cmd("chainClear"); S.chainSent = false; }
		S.chainDraft = [];
	}
	S.songPick = v; S.modeSentAt = performance.now(); S.modeWanted = v === "song";
	cmd("seqMode", { song: v === "song" });
	if (v === "pattern") chainEnd();
	render();
}
/* PATTERN, and a pick of the pattern that already plays: the machine's chain ends (its own gesture for it is that pattern's key) */
function chainEnd() {
	if (!canDo(V, "chains") || !(chainDoc()?.active || S.chainSent)) return;
	if (S.songPick === "chain") S.songPick = "pattern";
	S.chainDraft = []; S.chainOwnEnd = true; S.chainPending = { until: performance.now() + 4000 }; cmd("chainClear"); S.chainSent = false;
}
function chainDoc() { const d = machineState().desk || {}; return d.chain || null; }
/* Every pad (and BACK) chains at once: the pads are sent as the machine's chain 150 ms after the last
   click (the latest wins; the desk also holds a chain back while the keys of the one before are on
   their way, MdMachine::cmdChain). Fewer than two pads: the chain the machine plays ends. */
function chainSoon() {
	clearTimeout(S.chainTimer);
	S.chainTimer = setTimeout(chainFire, 150);
}
/* in SONG mode the chain gesture is not the machine's: right after SONG, then CHAIN the machine may not have left it yet; wait for it (2 s) */
function chainFire() {
	S.chainTimer = 0;
	if (!canDo(V, "chains") || S.songPick !== "chain") return;
	if (V.songMode === true) {
		S.chainWaitFrom ||= performance.now();
		if (performance.now() - S.chainWaitFrom < 2000) { S.chainTimer = setTimeout(chainFire, 150); return; }
		S.chainWaitFrom = 0; toast("The machine is still in SONG mode: the chain was not sent. Click a pad again."); return;
	}
	S.chainWaitFrom = 0;
	const d = S.chainDraft.slice(), c = chainDoc();
	if (d.length >= 2) { if (!(c && c.active && c.patterns.length === d.length && c.patterns.every((p, i) => p === d[i]))) { S.chainPending = { patterns: d, until: performance.now() + 4000 }; cmd("chain", { patterns: d }); S.chainSent = true; } }
	else if ((c && c.active) || S.chainSent) { S.chainOwnEnd = !!(c && c.active); S.chainPending = { until: performance.now() + 4000 }; cmd("chainClear"); S.chainSent = false; }
}
function chainFooter() {
	const c = chainDoc(), bn = "ABCDEFGH"[S.bank], d = S.chainDraft;
	const known = !!c, active = known && c.active && c.patterns.length > 0;
	const playing = V.pat, list = active ? c.patterns : [], at = list.indexOf(playing), next = active ? list[(at + 1) % list.length] : null;
	/* what the engine can do (machine.capabilities.chains, with its reason) */
	const can = canDo(V, "chains"), why = V.caps.reasons.chains || "";
	/* what plays is the What plays card's (whatPlays); here: the pads' own state and the gestures */
	const state = !can ? why : !known ? "The chain is not readable on this firmware." : active ? `The machine plays the chain${at >= 0 && V.playing ? `: now ${patName(playing)}, next ${patName(next)}` : ""}.` : "";
	return chainRows(d, bn, active, state);
}
const CHAIN_HELP = "Each pad chains at once: the machine plays them in order and loops. One bank, each pattern once. Picking a pattern ends the chain; editing its patterns does not.";
function chainRows(d, bn, active, state) {
	return `<div class="chainfoot">${state ? `<div class="irow"><span class="ilab"></span><span class="note">${state}</span></div>` : ""}
  <div class="irow"><span class="ilab"></span><span class="chainacts"><button data-chain="undo"${d.length ? "" : " disabled"} title="Takes the last pad out and chains the rest at once">Back</button><button class="danger" data-chain="clear"${active || d.length ? "" : " disabled"} title="LOAD PATTERN of the current pattern: the machine's way to end a chain. The pads start over">Clear</button></span>
  ${d.length === 1 ? `<span class="note">One more pad and the machine plays the chain.</span>` : ""}</div></div>`;
}
function renderSong() {
	songModeSync();
	/* another song (the slots, the LCD, the machine): the selection stays inside it */
	S.songSel = Math.max(0, Math.min(S.songSel, V.song.length - 1));
	const sel = V.song[S.songSel] || V.song[0], pick = S.songPick, chain = pick === "chain", plays = playsOf(Docs);
	/* a chain is one bank's: another bank starts the draft over */
	S.chainDraft = S.chainDraft.filter(p => p >> 4 === S.bank);
	const pad = p => {
		const info = `${patName(p)}<small>${Docs.patterns[p] ? (hasPat(p) ? patLen(p) : "") : "…"}</small>`;
		if (pick === "pattern") return `<button class="padd ${hasPat(p) ? "has" : ""}${p === V.pat ? " cur" : ""}${p === V.queued && p !== V.pat ? " q" : ""}" data-patgo="${p}" draggable="true" title="${patName(p)}: click queues it (⇧-click: now). Playing, the machine switches at the pattern end.">${info}</button>`;
		if (!chain) return `<button class="padd ${hasPat(p) ? "has" : ""} ${!sel.type && sel.pat === p ? "cur" : ""}" data-addpat="${p}" draggable="true" title="Drag into the arrangement. Click adds after the selected row.">${info}</button>`;
		const n = S.chainDraft.indexOf(p);
		return `<button class="padd ${hasPat(p) ? "has" : ""}${n >= 0 ? " in" : ""}" data-chainpad="${p}" draggable="true" title="${patName(p)}${n >= 0 ? ": number " + (n + 1) + " in the chain. Click takes it out, and the machine plays the rest." : ". Click adds it: the machine plays the chain at once."}">${info}${n >= 0 ? `<em>${n + 1}</em>` : ""}</button>`;
	};
	const hint = { pattern: "A pad click goes to that pattern (queued; ⇧-click now). The machine plays patterns.",
		song: `A pad click adds a row after row ${String(S.songSel + 1).padStart(3, "0")} (or drag it onto the grid). The machine plays the song.` }[pick] || "";
	const tip = { chain: "The machine plays its own chain (live, one bank, loops). Clear it in CHAIN, or pick a pattern.", song: `SONG mode: the machine plays the song${V.songReload && V.playing ? " as it was at the start: your edits are heard from the next start" : ""}.`, pattern: "PATTERN mode: the machine plays this pattern and stays on it." }[plays.kind];
	const palette = `<div class="chainrow playsline"><span class="lcdchip playschip ${plays.kind}" id="songPlays" title="${tip}">${playsText()}</span></div>
  <div class="banks">${[..."ABCDEFGH"].map((b, k) => `<button class="bank ${k === S.bank ? "on" : ""}" data-bank="${k}"><i class="led"></i>${b}</button>`).join("")}</div>
  <div class="pgridp">${Array.from({ length: 16 }, (_, k) => pad(S.bank * 16 + k)).join("")}</div>
  ${chain ? chainFooter() : ""}`;
	const head = `<header class="phead"><h3>Patterns</h3>${helpDot(chain ? CHAIN_HELP : hint)}</header><div class="pmodekeys" data-set="songpick" role="group" aria-label="What the machine plays, and what a pad click does">${SONG_PICKS.map(([v, t]) => `<button class="pkey" data-v="${v}" aria-pressed="${pick === v}"><i class="led"></i><span>${t}</span></button>`).join("")}</div>`;
	let insp = "";
	if (!sel.type) {
		const L = patLen(sel.pat), o = sel.ofs || 0, ln = rowLen(sel);
		insp = `<div class="irow"><span class="ilab">Row</span><span class="lcdchip">${String(S.songSel + 1).padStart(3, "0")} · ${patName(sel.pat)}</span>
    <span class="stepper"><button data-step="pat" data-d="-1" aria-label="Previous pattern">‹</button><button data-step="pat" data-d="1" aria-label="Next pattern">›</button></span></div>
   <div class="irow"><span class="ilab">Repeat</span><span class="stepper"><button data-step="rep" data-d="-1">−</button><b class="mono">${sel.rep}</b><button data-step="rep" data-d="1">+</button></span></div>
   <div class="irow"><span class="ilab">Tempo</span><button class="ptog ${sel.bpm ? "" : "on"}" data-bpmkeep="1" title="Keep: the row uses the tempo before it"><i class="led"></i>Keep</button>
    ${sel.bpm ? `<span class="stepper"><button data-step="bpm" data-d="-1">−</button><input class="mono stepnum" id="rowbpm" inputmode="numeric" maxlength="3" value="${sel.bpm}" aria-label="Tempo of the row, 30 to 300 BPM"><button data-step="bpm" data-d="1">+</button></span>` : ""}</div>
   <div class="irow"><span class="ilab"></span><button class="ptog morebtn ${S.songMore ? "on" : ""}" data-rowmore="1" aria-expanded="${S.songMore}" title="Play part of the pattern, or mute tracks for this row"><i class="led"></i>More<small>${[sel.ofs || sel.len ? `part ${o + 1}–${o + ln}` : "", (sel.mutes || []).length ? `${sel.mutes.length} muted` : ""].filter(Boolean).map(x => " · " + x).join("") || " · part, mutes"}</small></button></div>
   ${S.songMore ? `   <div class="irow"><span class="ilab">Part</span><div class="partbar" style="grid-template-columns:repeat(${L},1fr)">${Array.from({ length: L }, (_, k) => `<i class="${k >= o && k < o + ln ? "on" : ""} ${k % 16 === 0 && k ? "pg" : ""}"></i>`).join("")}</div></div>
   <div class="irow"><span class="ilab"></span><span class="stepper"><span class="ilab">Start</span><button data-step="ofs" data-d="-1">−</button><b class="mono">${o + 1}</b><button data-step="ofs" data-d="1">+</button></span>
    <span class="stepper"><span class="ilab">Length</span><button data-step="len" data-d="-1">−</button><b class="mono">${ln}</b><button data-step="len" data-d="1">+</button></span>
    <button class="ptog ${sel.ofs || sel.len ? "" : "on"}" data-fullpat="1"><i class="led"></i>Whole pattern</button></div>
   <div class="irow"><span class="ilab">Mutes</span><div class="mkeys">${Array.from({ length: 16 }, (_, k) => `<button class="mkey ${(sel.mutes || []).includes(k) ? "off" : ""}" data-rowmute="${k}" title="Track ${k + 1} ${V.tracks[k].m}">${k + 1}</button>`).join("")}</div></div>` : ""}`;
	}
	else if (sel.type === "end") insp = `<div class="irow"><span class="ilab">Row</span><span class="lcdchip" title="The song stops here. Add patterns before it from the pads.">${String(S.songSel + 1).padStart(3, "0")} · END</span></div>`;
	else insp = `<div class="irow"><span class="ilab">Command${helpDot(sel.type === "loop" ? "Loops can be nested. Forever loops are good live: pick the next row while it plays." : sel.type === "jump" ? "Jumps the song pointer to another row." : "Pauses playback until you pick a row to go on from.")}</span><span class="seg" data-set="loopkind">${["loop", "jump", "halt"].map(k => `<button data-v="${k}" aria-pressed="${sel.type === k}">${k.toUpperCase()}</button>`).join("")}</span></div>
   ${sel.type !== "halt" ? `<div class="irow"><span class="ilab">${sel.type === "loop" ? "Back to" : "Jump to"}</span><span class="stepper"><button data-step="to" data-d="-1">−</button><b class="mono">${String(sel.to + 1).padStart(3, "0")}</b><button data-step="to" data-d="1">+</button></span></div>` : ""}
   ${sel.type === "loop" ? `<div class="irow"><span class="ilab">Times</span><span class="stepper"><button data-step="count" data-d="-1">−</button><b class="mono">${sel.count === Infinity ? "∞" : sel.count}</b><button data-step="count" data-d="1">+</button></span><button class="ptog ${sel.count === Infinity ? "on" : ""}" data-inf="1"><i class="led"></i>Forever</button></div>` : ""}`;
	const mode = (V.songMode === true ? "songmode" : V.songMode === false ? "patmode" : "") + (V.songMode === true && V.playing ? " songplaying" : "");
	$("#main").innerHTML = `<div class="songui lay2 withlib ${mode}">${SongSlots.html()}<div class="songleft"><section class="card whatplays ${V.songMode === true ? "song" : V.songMode === false ? "pattern" : ""} ${chain ? "chainmode" : ""}">${head}${palette}</section>
   ${!chain ? `<section class="card"><header><h3 title="The row selected in the arrangement">Selected</h3><span class="rowacts">${iconKey("playfrom", "Play from here", "SONG mode, the row from its first step (Enter)", 'data-rowact="from"')}${iconKey("left", "Move left", "", 'data-rowact="up"')}${iconKey("right", "Move right", "", 'data-rowact="down"')}${SecKeys.some("copy", "paste")}${iconKey("dup", "Duplicate", "the same row again, after this one", 'data-rowact="dup"')}${iconKey("loop", "Add loop", "a loop row after this one", 'data-rowact="loop"')}${iconKey("clear", "Delete row", "(Delete)", 'data-rowact="del"', "danger")}</span></header><div class="insp">${insp}</div></section>` : ""}</div>
  <section class="card arrcard"><header><h3>Arrangement</h3>${SongLoop.key(V.song)}<span class="arrstate" id="arrstate">${arrState()}</span><span class="note">${V.song.length} of 256 rows</span>${helpDot("Drag patterns onto the grid. Drag a row to move it. Right-click a row for its actions. Delete removes it.")}</header>
    <div class="durbar" title="Song shape by time (length × repeats); in SONG mode it fills up to the row that plays">${V.song.map((r, i) => r.type ? `<i class="db dbm" data-i="${i}"></i>` : `<i class="db ${i === S.songSel ? "sel" : ""}" data-row="${i}" data-i="${i}" style="flex:${rowLen(r) * r.rep} 1 0"></i>`).join("")}</div>
    <div class="slotgrid" id="tl">${Array.from({ length: 16 }, (_, line) => `<span class="sglab">${String(line * 16 + 1).padStart(3, "0")}</span>${Array.from({ length: 16 }, (_, c) => {
		const i = line * 16 + c, r = V.song[i];
		if (!r) return `<div class="scell empty" data-i="${i}"></div>`;
		const cls = `scell ${i === S.songSel ? "sel" : ""} ${r.type ? "cmd " + r.type : ""} ${!r.type && loopOf(i) >= 0 ? "inloop" : ""}`;
		const txt = r.type === "end" ? "END" : r.type === "loop" ? `↺${String(r.to + 1).padStart(3, "0")}` : r.type === "jump" ? `→${String(r.to + 1).padStart(3, "0")}` : r.type === "halt" ? "HALT" : patName(r.pat);
		const mk = SongMarks.marks(r, "md");
		const sub = r.type === "loop" ? (r.count === Infinity ? "∞" : "×" + r.count) : !r.type ? `${r.rep > 1 ? "×" + r.rep : ""}${mk.any ? (r.rep > 1 ? " " : "") + SongMarks.html(r, "md") : ""}${r.ofs || r.len ? "~" : ""}` : "";
		return `<button class="${cls}" data-row="${i}" data-i="${i}" draggable="${r.type === "end" ? "false" : "true"}" title="Row ${String(i + 1).padStart(3, "0")}${r.type ? "" : " · " + patName(r.pat) + " ×" + r.rep + " · " + rowLen(r) + " steps" + (mk.any ? "\n" + mk.title + " · click the marks: Row > More" : "")}"><b>${txt}</b><small>${sub}</small></button>`;
	}).join("")}`).join("")}</div></section></div>`;
	markSongRow(true);
	SongSlots.afterRender();
	SongMarks.fit(document.getElementById("tl"));
}
/* The song slots (deskSongSlots.js): the host. Every slot is the desk's document (it loads all the songs in the
   background); Load is the machine's LOAD SONG, Save its SAVE SONG into the song's slot, and the rest are the
   library's slot ops (songCopy, songPaste, songCopyTo, songClear, songRename): a slot write is a dump, so the song
   is stored at once, and the machine loads it when it is stopped (0.3.5: an edit of the machine's song is loaded
   again by the desk, MdMachine::pumpSongReload; Reload song only where the desk cannot see the transport, HW MIDI).
   "Save to..." is the machine's song, named, written into another slot. */
/* a slot never written holds the battery RAM's bytes for a name (DEL 0x7f): no name (kitNameText, as the kits) */
const songDocName = d => d ? kitNameText(d.name) : "";
const songDocRows = d => d && d.rows ? d.rows.filter(r => r.kind !== "end").length : 0;
/* under the chip: the HW MIDI's reload, else a line about the song being edited */
function songNote() {
	const manual = (machineState().desk || {}).telemetry === false;
	return V.songReload && manual ? `<div class="songwarn"><span class="lcdchip warnchip">Edits heard after STOP + reload</span><button class="cream" data-reloadsong="1">Reload song</button></div>`
		: `<div class="slnote note">${V.songReload && V.songMode === true && V.playing ? "Edits heard from the next start · " : ""}${songRows()} rows · ${Math.round(songSteps() / 16)} bars · ${songTime()}</div>`;
}
SongSlots.init({
	model: () => ({ count: 32, nameMax: 16, cur: V.songSlot, edited: !!V.songReload, playing: !!V.playing, clip: V.clipboard.song ?? null, note: songNote(),
		slots: Array.from({ length: 32 }, (_, i) => Docs.songs[i] ? { loaded: true, name: songDocName(Docs.songs[i]), rows: songDocRows(Docs.songs[i]) } : { loaded: false }) }),
	load: s => cmd("selectSong", { s }),
	save: () => cmd("saveSong"),
	saveTo: (s, name) => cmd("songCopyTo", { from: V.songSlot, to: s, name }),
	copy: s => cmd("songCopy", { s }),
	paste: s => cmd("songPaste", { s }),
	clear: s => cmd("songClear", { s }),
	rename: (s, name) => cmd("songRename", { s, name }),
	copyTo: (from, to) => cmd("songCopyTo", { from, to }),
	redraw: () => render() });
/* the arrangement's header and frame: the mode and the transport apart (PLAYING only while the song really plays) */
function arrState() { return V.songMode === true ? (V.playing ? "Playing" : "Stopped") : V.songMode === false ? "Not playing" : ""; }
/* a row to another place; a loop's target goes with its row, but a song that goes round still starts at row 1: one undo step */
function songMove(from, to) {
	const g = Bridge.gesture(), l = SongLoop.row(V.song);
	songCmd("rowMove", { from, to, g });
	if (l >= 0 && from !== l && to !== l && (from === 0 || to === 0)) songCmd("rowSet", { i: l, row: rowToContract(V.song[l], patLen), g });
}
function songAction(a) {
	const i = S.songSel, r = V.song[i];
	if (a === "from") { playFromRow(i); return; }
	if (a === "del") { if (r.type === "end") return; songCmd("rowDelete", { i }); S.songSel = Math.max(0, Math.min(i, V.song.length - 2)); }
	if (a === "dup" && !r.type) { songCmd("rowInsert", { i: i + 1, row: rowToContract(r, patLen) }); S.songSel = i + 1; }
	if (a === "up" && i > 0 && r.type !== "end") { songMove(i, i - 1); S.songSel = i - 1; }
	if (a === "down" && i < V.song.length - 2 && r.type !== "end") { songMove(i, i + 1); S.songSel = i + 1; }
	if (a === "loop") { const at = r.type === "end" ? i : i + 1; songCmd("rowInsert", { i: at, row: { kind: "loop", target: Math.max(0, at - 1), repeats: 1 } }); S.songSel = at; }
}
function songStep(k, d) {
	const r = { ...V.song[S.songSel] };
	if (k === "pat") r.pat = (r.pat + d + 128) % 128;
	if (k === "rep") r.rep = Math.max(1, Math.min(64, r.rep + d));
	if (k === "bpm") { rowTempo(S.songSel, Math.max(30, Math.min(300, (r.bpm || Math.round(V.bpm)) + d))); render(); return; }
	if (k === "ofs") { const L = patLen(r.pat); r.ofs = Math.max(0, Math.min(L - 1, (r.ofs || 0) + d)); if (r.len == null) r.len = L - r.ofs; if (r.ofs + r.len > L) r.len = L - r.ofs; }
	if (k === "len") { const L = patLen(r.pat); r.len = Math.max(1, Math.min(L - (r.ofs || 0), rowLen(r) + d)); }
	if (k === "to") r.to = Math.max(r.type === "jump" ? S.songSel + 1 : 0, Math.min(r.type === "loop" ? S.songSel - 1 : V.song.length - 1, r.to + d));
	/* The firmware plays a loop repeats + 1 times and 0 is infinite, so a finite loop plays at least twice. */
	if (k === "count") r.count = r.count === Infinity ? (d < 0 ? 64 : Infinity) : Math.max(2, Math.min(64, r.count + d));
	rowSet(S.songSel, r); render();
}
/* where a dragged pad or row lands (the drag: mdDeskGestures.js) */
function dropTarget(el) { const c = el?.closest?.(".scell"); if (!c) return null; const i = +c.dataset.i, endI = V.song.length - 1; return i < endI ? { i, mode: "onto" } : { i: endI, mode: "append" }; }
function showTarget(t) {
	$$(".scell.over,.scell.appendto").forEach(x => x.classList.remove("over", "appendto")); if (!t) return;
	const c = document.querySelector(`.scell[data-i="${t.mode === "append" ? V.song.length : t.i}"]`); c && c.classList.add(t.mode === "append" ? "appendto" : "over");
}

/* the Song's clicks (the router's, mdDeskRender.js CLICKS): true when the click was theirs */
function clickSong(e) {
	if (S.ws !== "song") return false;
	if (e.target.closest("[data-songloop]")) { const i = SongLoop.row(V.song); if (i >= 0) songCmd("rowDelete", { i }); else songCmd("rowInsert", { i: V.song.length - 1, row: rowToContract({ type: "loop", to: 0, count: Infinity }, patLen) }); return true; }
	const bk = e.target.closest("[data-bank]"); if (bk) { S.bank = +bk.dataset.bank; render(); return true; }
	const pk = e.target.closest('[data-set="songpick"] button[data-v]'); if (pk) { songPickSet(pk.dataset.v); return true; }
	const pg = e.target.closest("[data-patgo]"); if (pg) { const p = +pg.dataset.patgo; if (e.shiftKey) cmd("select", { p, now: true }); else goPattern(p); return true; }
	const cp = e.target.closest("[data-chainpad]"); if (cp) { if (cp.disabled) return true; const n = +cp.dataset.chainpad, i = S.chainDraft.indexOf(n); if (i >= 0) S.chainDraft.splice(i, 1); else if (S.chainDraft.length < 16) S.chainDraft.push(n); chainSoon(); render(); return true; }
	const ca = e.target.closest("[data-chain]"); if (ca) {
		if (ca.disabled) return true;
		if (ca.dataset.chain === "undo") { S.chainDraft.pop(); chainSoon(); render(); }
		else if (ca.dataset.chain === "clear") { clearTimeout(S.chainTimer); S.chainTimer = 0; S.chainWaitFrom = 0; S.chainDraft = []; if (chainDoc()?.active || S.chainSent) { S.chainOwnEnd = !!chainDoc()?.active; S.chainPending = { until: performance.now() + 4000 }; cmd("chainClear"); S.chainSent = false; } render(); }
		return true;
	}
	const rmk = e.target.closest("[data-rowmarks]"); if (rmk) { S.songSel = +rmk.closest(".scell").dataset.row; S.songMore = true; render(); return true; }
	if (e.target.closest("[data-rowmore]")) { S.songMore = !S.songMore; render(); return true; }
	const ap = e.target.closest("[data-addpat]"); if (ap) { if (V.song.length >= 256) { toast("A song holds 256 rows."); return true; } const at = SongLoop.next(V.song, S.songSel); songCmd("rowInsert", { i: at, row: rowToContract({ pat: +ap.dataset.addpat, rep: 1 }, patLen) }); S.songSel = at; return true; }
	const rw = e.target.closest(".scell:not(.empty),.db[data-row]"); if (rw) { S.songSel = +rw.dataset.row; render(); return true; }
	const ra = e.target.closest("[data-rowact]"); if (ra) { songAction(ra.dataset.rowact); return true; }
	const stp = e.target.closest("[data-step]"); if (stp) { songStep(stp.dataset.step, +stp.dataset.d * (e.shiftKey ? 10 : 1)); return true; }
	const mk = e.target.closest("[data-rowmute]"); if (mk) { const r = V.song[S.songSel], k = +mk.dataset.rowmute, m = r.mutes || []; rowSet(S.songSel, { ...r, mutes: m.includes(k) ? m.filter(x => x !== k) : [...m, k] }); render(); return true; }
	if (e.target.closest("[data-bpmkeep]")) { const r = V.song[S.songSel]; rowTempo(S.songSel, r.bpm ? undefined : Math.round(V.bpm)); render(); return true; }
	if (e.target.closest("[data-fullpat]")) { const { ofs, len, ...r } = V.song[S.songSel]; rowSet(S.songSel, r); render(); return true; }
	if (e.target.closest("[data-inf]")) { const r = V.song[S.songSel]; rowSet(S.songSel, { ...r, count: r.count === Infinity ? 2 : Infinity }); render(); return true; }
	return false;
}
document.addEventListener("change", e => { if (e.target.id !== "rowbpm") return; const v = Math.round(+e.target.value), r = V.song[S.songSel]; if (v && v !== r.bpm) rowTempo(S.songSel, Math.max(30, Math.min(300, v))); render(); });
/* a right-click on a row: its actions (songRowMenu, shared/deskGenBar.js); on the time bar above too; on a pattern's pad the shelf's menu (deskShelf.js) */
document.addEventListener("contextmenu", e => {
	const pd = e.target.closest?.(".songui .pgridp .padd"); if (pd && S.ws === "song") {
		e.preventDefault(); const p = +(pd.dataset.addpat ?? pd.dataset.patgo ?? pd.dataset.chainpad);
		Shelf.slotMenu(e, pd, "pat", p, "addpat" in pd.dataset ? [{ id: "song-add", label: "Add to the song", run: () => document.querySelector(`[data-addpat="${p}"]`)?.click() }] : []); return;
	}
	const c = S.ws === "song" && e.target.closest?.("#tl .scell[data-row],.durbar .db[data-row]"); if (!c) return;
	const i = +c.dataset.row, r = V.song[i]; if (!r) return;
	S.songSel = i; render();
	songRowMenu(e, { end: r.type === "end", cmd: !!r.type, first: i === 0, last: i >= V.song.length - 2 }, `Row ${String(i + 1).padStart(3, "0")}`, songAction);
});
