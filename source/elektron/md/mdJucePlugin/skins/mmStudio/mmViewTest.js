"use strict";
/* The Monomachine Editor page's documents and view (DESIGN-UNIFY.md phase 1), on the page as the plug-in loads it
   (deskBridge.js, deskDocs.js, deskOverlay.js, deskDrop.js, mmAdapter.js, the generated mmMockup.js, mmConvert.js,
   mmView.js) on a stand-in DOM that answers everything and does nothing, with the plug-in's messages played in:
   - derive: the view of the fixture's documents (mmViewFixture.json) is what the adapter before phase 1 showed
     (golden values captured once from its applyPending), and the background read of other slots costs nothing;
   - echoes by command id: an edit intent sent (DESIGN-UNIFY.md 4.1: every gesture), an older document arrives, the
     page keeps what it showed; the result arrives, the view is the core's; a keyed send that replaces a waiting one
     keeps its id (one entry); a song row, a sound, a paste (the page's copy of the core's clipboard) are shown at
     once; the library's slot ops are intents with nothing to show, and what they would lose the plug-in asks;
     the page never sends a whole document ("set");
   - the intent cases (doc/modern-ux/intent-cases.json, run on the core by mmDeskTest): MmView.writes of each case's
     commands (in order, a paste from the page's copy) over the view of its documents is the view of the documents
     after them;
   - a refused command shows the documents' value again;
   - the mutes, POLY and the tempo: the page's value until the command is answered (Overlay), then the machine
     document's (the core says the expected value until memory shows it, mmDeskTest); a later change on the
     machine's panel shows;
   - no clock in the page: the adapter reads no time;
   - the plug-in's notices (codex review 2026-10): a notice's key, the dialog's and the update banner's, answers that
     notice by its number (noticeAnswer's notice), the request's own id apart; a refused answer is not shown.
     The Rosetta notice (mdRosettaNotice.h): "Don't show again" first, OK last; closed another way it answers OK.
   - files dropped on the window (shared/deskDrop.js through the adapter's Drop.host): a .syx opens its import window,
     a ROM is asked about while the machine runs, samples are said to have no place on a Monomachine.
     node mmViewTest.js */
const fs = require("fs"), path = require("path");
const SK = path.join(__dirname, ".."), R = path.join(__dirname, "../../../../../..");
let failures = 0;
const check = (ok, what) => { console.log((ok ? "  ok   " : "  FAIL ") + what); if (!ok) failures++; };
const fixture = JSON.parse(fs.readFileSync(path.join(__dirname, "mmViewFixture.json"), "utf8"));
const catalogue = JSON.parse(fs.readFileSync(path.join(R, "doc/modern-ux/mm-catalogue.json"), "utf8"));
const FILES = ["shared/deskBridge.js", "shared/deskDocs.js", "shared/deskOverlay.js", "shared/deskDrop.js",
	"mmStudio/mmAdapter.js", "mmStudio/mmMockup.js",
	"mmStudio/mmConvert.js", "mmStudio/mmView.js"].map(f => path.join(SK, f));

/* ---- the page on a stand-in: every unknown name is "any" (callable, constructible, every property any); timers
   run when the test says; the bridge's dev transport collects what the page sends ---- */
function page(elements = {}) {	/* elements: what a test puts behind a selector; every other one answers "any" */
	const any = new Proxy(function () { }, {
		get: (t, k) => k === Symbol.toPrimitive ? () => 0 : k === Symbol.iterator ? function* () { } : k === "length" ? 0 : any,
		apply: () => any, construct: () => any, has: () => false, set: () => true });
	const timers = [], sent = [], win = {}, frames = { n: 0 }, on = {};
	const doc = { addEventListener: (type, f) => { (on[type] = on[type] || []).push(f); }, querySelector: q => elements[q] || any };
	/* an event at the document's listeners, in their order, until one stops it */
	const fire = (type, e) => { let stopped = false; e = Object.assign({ prevented: false, preventDefault() { e.prevented = true; }, stopPropagation() { },
		stopImmediatePropagation() { stopped = true; } }, e); for (const f of on[type] || []) { f(e); if (stopped) break; } return e; };
	const windowP = new Proxy(win, { get: (t, k) => k in t ? t[k] : /EventListener$/.test(String(k)) ? () => { } : undefined,
		set: (t, k, v) => { t[k] = v; return true; }, has: (t, k) => k in t });
	win.gmDev = batch => sent.push(...JSON.parse(JSON.stringify(batch)));
	const real = { Math, JSON, Object, Array, String, Number, Boolean, Set, Map, WeakMap, WeakSet, Symbol, Promise, Date, RegExp, Error, TypeError, parseInt,
		parseFloat, isNaN, isFinite, Uint8Array, Int8Array, Uint16Array, Int16Array, Uint32Array, Int32Array, Float32Array, Float64Array, DataView, ArrayBuffer,
		console, encodeURIComponent, decodeURIComponent, Infinity, NaN, undefined, URLSearchParams, structuredClone,
		atob: s => Buffer.from(s, "base64").toString("binary"), location: { hash: "", search: "", protocol: "http:" }, window: windowP,
		setTimeout: f => { timers.push(f); return timers.length; }, clearTimeout: () => { }, setInterval: () => 0, clearInterval: () => { },
		queueMicrotask: f => timers.push(f), performance: { now: () => 0 },
		/* the frames the page asks for (redraw: every canvas), counted; run at once */
		document: new Proxy(any, { get: (t, k) => k in doc ? doc[k] : any[k] }),
		requestAnimationFrame: f => { frames.n++; f(0); return 0; }, cancelAnimationFrame: () => { } };
	const scope = new Proxy({}, {
		has: () => true,
		get: (t, k) => k === Symbol.unscopables ? undefined : k in t ? t[k] : k in real ? real[k] : any,
		set: (t, k, v) => { t[k] = v; return true; } });
	/* the mockup calls MMHost.start() at its end, before mmConvert.js and mmView.js are there (later scripts in the
	   plug-in, where start() waits for them): here it is held until they are */
	const hold = "\n;const __start = window.MMHost.start; window.MMHost.start = () => { };\n";
	const src = FILES.map(f => fs.readFileSync(f, "utf8").replace(/^"use strict";/, "") + (/mmAdapter/.test(f) ? hold : "")).join("\n;\n")
		+ "\n;__start();\nreturn { S: () => S, Overlay, MmView, MmConvert, docStore, storeDoc, MM_SEAM, Dlg, Banner, mockup: { " +
			"mutApply, genLive, genEnd, setMachine, songAction, secAction, setSel, clearSel, selCut, selDuplicate, selTrigs, selMark, selMove, selGrow, stepMenuItems, Keys, HOST, " +
			"rollAdd, rollLen, rollRemove, editSpan, setRollLen, selMoveTo, selClear, pitchSel, rollDelNote, noteSpans, vis, " +
			"ccRows, mapsOf, srcById, rowIdOf, learnedText, overrideLine, applyMaps, tgtLabel, learnBind, trk, LIB, kitCopy, patCopy, startRename, drawLib, paceOf, paceTip, clip: () => LCLIP } };";
	const out = new Function("scope", "with (scope) {\n" + src + "\n}")(scope);
	const run = () => { for (let n = 0; timers.length && n < 10000; n++) timers.shift()(); };
	run();
	return Object.assign(out, { win, sent, run, frames, fire, host: win.MMHost, recv: msgs => { win.gm.recv(msgs); run(); } });
}
const plain = v => JSON.parse(JSON.stringify(v, (k, x) => x instanceof Set ? [...x].sort((a, b) => a - b) : x instanceof Map ? [...x] : x === Infinity ? "inf" : x));
/* the page's document members, as the golden values hold them */
function members(S) {
	const T = t => ({ m: t.m, name: t.name, v: t.v, lev: t.lev, out: t.out, inp: t.inp, trigpos: t.trigpos, port: t.port, leg: t.leg, assign: t.assign,
		cc: t.cc, ch: t.ch, mute: t.mute, steps: t.steps, slide: t.slide, swing: t.swing, arp: t.arp, tr: t.tr });
	return plain({ tracks: S.tracks.map(T), midi: S.midi.map(T), locks: S.locks, len: S.len, mult: S.mult, swingAmt: S.swingAmt, patTrn: S.patTrn,
		routing: S.routing, multi: S.multi, menv: S.menv, song: S.song, songs: S.songs, mmap: S.mmap, bpm: S.bpm, pat: S.pat, kit: S.kit, kitState: S.kitState,
		workName: S.workName, mode: S.mode, queued: S.queued, plays: S.plays, patKit: S.patKit, patInfo: S.patInfo,
		kits: S.kits.map(k => ({ name: k.name, empty: k.empty, has: !!k.data })) });
}
function firstDiff(a, b, at = "") {
	if (JSON.stringify(a) === JSON.stringify(b)) return null;
	if (a && b && typeof a === "object" && typeof b === "object")
		for (const k of new Set([...Object.keys(a), ...Object.keys(b)])) { const d = firstDiff(a[k], b[k], at + "." + k); if (d) return d; }
	return at + ": " + String(JSON.stringify(a)).slice(0, 60) + " vs " + String(JSON.stringify(b)).slice(0, 60);
}
const copy = o => JSON.parse(JSON.stringify(o));
const machine = (patch = {}) => Object.assign(copy(fixture.machine), patch);
const docMsg = (kind, slot) => fixture.docs.find(m => m.kind === kind && m.slot === slot);
/* a page with the fixture's documents shown */
function loaded(elements) {
	const p = page(elements);
	p.recv([{ type: "catalogue", doc: catalogue }]);
	p.recv([{ type: "machine", doc: fixture.machine }]);
	p.recv(fixture.docs);
	p.sent.length = 0;
	return p;
}
const lastOp = (p, op) => [...p.sent].reverse().find(m => m.op === op);
const result = (m, ok = true, errors = []) => ({ type: "result", id: m.id, op: m.op, ok, errors });

/* ---- the seam as data (src/53-seam.js, review finding 16): the loaded page's host and view are its lists ---- */
{
	const p = page(), sorted = a => [...a].sort().join();
	check(sorted(Object.keys(p.host)) === sorted(p.MM_SEAM.host), "window.MMHost implements exactly the seam's host calls (53-seam.js)");
	check(sorted(Object.keys(p.win.MMView)) === sorted(p.MM_SEAM.view), "window.MMView gives exactly the seam's view members (53-seam.js)");
}

/* ---- em's OS: LEN and SPD say what the tracks play, MIX where they differ; an edit sets all of them ---- */
{
	const p = loaded(), S = p.S(), { paceOf, paceTip } = p.mockup;
	check(paceOf("lengths", S.len) === S.len && paceOf("speeds", S.mult) === S.mult && !paceTip("lengths"), "OS 1.32B: the pattern's own");
	const play = (lengths, speeds) => p.recv([{ type: "machine", doc: machine({ pattern: Object.assign({}, fixture.machine.pattern, { tracks: { lengths, speeds } }) }) }]);
	play(Array(12).fill(32), Array(12).fill("1/2X"));
	check(paceOf("lengths", S.len) === 32 && paceOf("speeds", S.mult) === "1/2X" && !paceTip("speeds"), "all tracks alike: that length and speed, also one OS 1.32B has not");
	play([48, ...Array(11).fill(32)], Array(12).fill("2X"));
	check(paceOf("lengths", S.len) === "MIX" && /T1 48, T2 32.*M6 32/.test(paceTip("lengths")) && paceOf("speeds", S.mult) === "2X", "lengths that differ: MIX, and each track's in the tip");
	p.host.intent("length", { v: 24 }); p.run();
	check(S.len === 24 && paceOf("lengths", S.len) === 24, "a new length shows at once, for all of them");
}

/* ---- derive: what the adapter before phase 1 showed ---- */
{
	const p = loaded(), S = p.S();
	const d = firstDiff(members(S), fixture.golden);
	check(!d, "derived from the fixture's documents: the page's members are the golden ones" + (d ? " (" + d + ")" : ""));
	check(S.tracks[0].mute && !S.tracks[1].mute && S.tracks[2].mute && S.midi[1].mute && S.bpm === 121.5 && S.pat === 0 && S.kit === 0,
		"the machine's mutes (T1 T3 M2), tempo and current slots");
	/* the store as the adapter keeps it: deriving twice from the same documents shares the members (show is cheap) */
	const store = p.docStore([{ kind: "pattern", at: "patterns" }, { kind: "kit", at: "kits" }, { kind: "song", at: "songs" },
		{ kind: "global", at: "globals" }, { kind: "workingKit", working: "workingKit" }]);
	const docs = { patterns: {}, kits: {}, songs: {}, globals: {}, workingKit: null, sources: {}, machine: fixture.machine };
	fixture.docs.forEach(m => p.storeDoc(docs, m, store));
	const a = p.MmView.derive(docs), b = p.MmView.derive(Object.assign({}, docs, { patterns: Object.assign({ 77: docMsg("pattern", 1).doc }, docs.patterns) }));
	check(a.ready && a.tracks.length === 6 && a.midi.length === 6 && a.tracks[0].steps === b.tracks[0].steps && a.locks === b.locks && a.tracks[0].v === b.tracks[0].v,
		"another slot's document (the background read): the current members are the same values, not derived again");
	const none = p.MmView.derive({ patterns: {}, kits: {}, songs: {}, globals: {}, workingKit: null, sources: {}, machine: fixture.machine });
	check(!none.ready && none.tracks === undefined && none.pat === 0 && none.bpm === 121.5, "without the current pattern and kit: the machine's members only");
	const edited = p.MmView.derive(docs, { songEdit: 1 });
	check(edited.songSlot === 1 && edited.song === undefined && edited.songs.slot === 1 && edited.songs.current === 2, "the song the Song workspace edits (not read yet: none)");
	/* B-030: in a DAW whose clock the machine follows (CONTROL IN TEMPO SYNC external), TEMPO is the host's */
	const g = docs.globals[1];
	if (g) {
		const follow = Object.assign({}, docs, { globals: Object.assign({}, docs.globals, { 1: Object.assign({}, g, { controlIn: Object.assign({}, g.controlIn, { tempoSync: 1 }) }) }) });
		const own = Object.assign({}, docs, { globals: Object.assign({}, docs.globals, { 1: Object.assign({}, g, { controlIn: Object.assign({}, g.controlIn, { tempoSync: 0 }) }) }) });
		const host = { type: "host", bpm: 72, follows: true };
		const daw = p.MmView.derive(follow, { host });
		check(daw.bpm === 72 && daw.hostTempo === true, "the machine follows the DAW: TEMPO is the host's 72 (" + daw.bpm + "), marked");
		check(p.MmView.derive(own, { host }).bpm === 121.5 && !p.MmView.derive(own, { host }).hostTempo, "TEMPO SYNC internal: the machine's own tempo");
		const linked = p.MmView.derive(own, { link: { type: "link", on: true, bpm: 126.4 } });
		check(linked.bpm === 126.4 && !linked.hostTempo, "Ableton Link on: the session's tempo, and it can be set here (" + linked.bpm + ")");
		check(p.MmView.derive(follow, { host: Object.assign({}, host, { follows: false }) }).bpm === 121.5, "a host that is not followed (the standalone): the machine's tempo");
		check(p.MmView.derive(follow).bpm === 121.5, "no host message: the machine's tempo");
	} else check(false, "the fixture has the active global 2");
}

/* ---- echoes by command id ---- */
{
	const p = loaded(), S = p.S();
	const old = S.swingAmt;
	S.swingAmt = 66;
	p.host.intent("swing", { v: 66 });
	p.run();
	const sw = lastOp(p, "swing");
	check(sw && sw.v === 66 && sw.p === 0 && sw.g > 0 && !("doc" in sw) && p.Overlay.size() === 1,
		"a gesture's intent: the op with p and g (no document), shown at once (one Overlay entry)");
	p.recv([docMsg("pattern", 0)]);
	check(S.swingAmt === 66, "an older document of that pattern arrives: the page keeps what it showed");
	p.recv([{ type: "machine", doc: machine({ tempo: 121.5 }) }]);
	check(S.swingAmt === 66, "a machine document arrives: still the page's");
	const taken = copy(docMsg("pattern", 0).doc);
	taken.swingAmount = 16;
	p.recv([{ type: "doc", kind: "pattern", slot: 0, source: "dump", pending: true, doc: taken }, result(sw)]);
	check(S.swingAmt === 66 && p.Overlay.size() === 0, "the core's document, then the result: the entry leaves, the view is the core's (the same)");
	const later = copy(taken);
	later.swingAmount = 12;
	p.recv([{ type: "doc", kind: "pattern", slot: 0, source: "dump", doc: later }]);
	check(S.swingAmt === 62, "answered: a newer document from the machine shows (" + old + " -> 66 -> " + S.swingAmt + ")");

	/* a keyed send that replaces a waiting one keeps its id: one entry, the latest value */
	p.host.intent("length", { v: 32 });
	p.host.intent("length", { v: 48 });
	const before = p.sent.length;
	p.run();
	const lens = p.sent.slice(before).filter(m => m.op === "length");
	check(lens.length === 1 && lens[0].v === 48 && p.Overlay.size() === 1 && S.len === 48, "a drag: one intent a frame, the latest, one entry, shown at once");
	p.recv([docMsg("pattern", 0)]);
	check(S.len === 48, "an older document under the drag: the page keeps its length");
	const len48 = copy(later);
	len48.length = 48;
	p.recv([{ type: "doc", kind: "pattern", slot: 0, source: "dump", doc: len48 }, result(lens[0])]);
	check(S.len === 48 && p.Overlay.size() === 0, "answered: the core's length");

	/* a refused intent: the documents' value shows again */
	const patTrn = S.patTrn;
	S.patTrn = 90;
	p.host.intent("transpose", { v: 26 });
	p.run();
	p.recv([result(lastOp(p, "transpose"), false, ["The machine did not take it."])]);
	check(S.patTrn === patTrn && p.Overlay.size() === 0, `a refused intent: the page shows the documents again (PTRN ${patTrn} -> 90 -> ${S.patTrn})`);

	/* the lost update (DESIGN-UNIFY.md 1): an intent carries only what the gesture changed, never the page's copy of
	   the pattern, so a step the machine recorded meanwhile is not overwritten (mmDeskFirmwareTest record) */
	p.host.intent("step", { t: 0, s: 2, v: { n: [47], a: 1, f: 1, l: 1 } });
	p.run();
	const st = lastOp(p, "step");
	check(st && st.t === 0 && st.s === 2 && st.v.n[0] === 47 && !p.sent.some(m => m.op === "set" && m.kind === "pattern"), "a step: its own intent, no pattern document");
	check(JSON.stringify(S.tracks[0].steps[2]) === JSON.stringify({ a: 1, f: 1, l: 1, n: [47] }), "shown at once, from the intent alone (the page's own state was not changed)");
	p.recv([result(st, false, ["no"])]);

	/* the kit that plays: a level intent names the kit that plays (k), shown at once */
	p.host.intent("level", { t: 3, v: 11 });
	p.run();
	const lev = lastOp(p, "level");
	check(lev && lev.k === 0 && lev.t === 3 && S.tracks[3].lev === 11, "a level: k is the kit that plays; the view shows it at once");
	p.recv([result(lev, false, ["no"])]);
	check(S.tracks[3].lev !== 11, "refused: the kit's level again");

	/* a song row (the Song workspace edits the machine's song, S3): rowSet with s and the row in the song's units, shown
	   at once (the page's row as the view holds it) */
	const row0 = copy(S.song[0]);
	p.host.intent("rowSet", { i: 0, row: Object.assign({}, row0, { rep: 5 }) });
	p.run();
	const rs = lastOp(p, "rowSet");
	check(rs && rs.s === 2 && rs.i === 0 && rs.row.repeats === 4 && rs.row.kind === "pattern" && !("p" in rs) && S.song[0].rep === 5,
		"a song row: rowSet {s, i, row} in the song's units (REP 5 is repeats 4), shown at once");
	p.recv([result(rs, false, ["no"])]);
	check(S.song[0].rep === row0.rep, "refused: the song's row again");

	/* a sound: the machine intent names the kit that plays; its start values and the processing machine's input show at once */
	p.host.intent("machine", { t: 2, model: 13, keepFx: false });
	p.run();
	const mc = lastOp(p, "machine");
	check(mc && mc.k === 0 && mc.model === 13 && S.tracks[2].m === "FX-REVERB" && S.tracks[2].v.AMP[2] === 64 && S.tracks[2].v.AMP[3] === 64 && S.tracks[2].v.FLT[1] === 127 && S.tracks[2].inp === "NEIBOR",
		"a machine: k, the machine's id; FX-REVERB with its start values, shown at once");
	p.recv([result(mc, false, ["no"])]);

	/* a paste shows at once from the page's copy of the core's clipboard (its own copy command's) */
	p.host.intent("copySteps", { t: 0, from: 0, to: 4 });
	p.host.intent("pasteSteps", { t: 3, from: 8, to: 12 });
	p.run();
	const cp = lastOp(p, "copySteps"), ps = lastOp(p, "pasteSteps");
	check(cp && ps && ps.p === 0 && JSON.stringify(S.tracks[3].steps.slice(8, 12)) === JSON.stringify(S.tracks[0].steps.slice(0, 4)),
		"copySteps then pasteSteps: the core's clipboard, the paste shown at once from the page's copy");
	p.recv([result(cp), result(ps, false, ["no"])]);

	/* the library's slot ops: intents with nothing to show (the slots come as documents); the plug-in asks */
	p.host.library("kitCopyTo", { from: 1, to: 0 });
	p.run();
	const kc = lastOp(p, "kitCopyTo");
	check(kc && kc.from === 1 && kc.to === 0 && !("k" in kc) && kc.g > 0 && p.Overlay.size() === 0, "a library op: its own arguments and g, nothing shown before the result");
	check(!p.sent.some(m => m.op === "set"), "no gesture sent a whole document");
}

/* ---- the page's own gestures are intents (DESIGN-UNIFY.md phases 4 and 5): MUTATE, GEN, the machine picker, a song
   row and the Kit page's CLEAR, through the mockup's functions; one gesture each ---- */
{
	const p = loaded(), S = p.S(), M = p.mockup;
	const sentOps = from => p.sent.slice(from).filter(m => m.op && !["ready", "audio"].includes(m.op));
	S.ws = "sound"; S.sel = 0;
	let at = p.sent.length;
	M.mutApply(false); p.run();
	const mu = sentOps(at);
	check(mu.length === 1 && mu[0].op === "params" && mu[0].k === 0 && mu[0].values.length > 0 && mu[0].values.every(([t]) => t === 0),
		"MUTATE: one params intent of the values it moved (track 1), in the kit that plays");
	M.genEnd(); p.host.commit();
	at = p.sent.length;
	M.setMachine("SID-6581"); p.run();
	const mc = sentOps(at);
	check(mc[0] && mc[0].op === "machine" && mc[0].model === 3 && mc.slice(1).every(m => m.op === "clearLane" && m.g === mc[0].g), "the machine picker: a machine intent (and its SYN lock lanes cleared, the same gesture)");
	p.host.commit();
	at = p.sent.length;
	M.secAction("clear"); p.run();
	check(sentOps(at).map(m => m.op).join() === "clearSound", "Kit's CLEAR: clearSound");
	p.host.commit();
	S.ws = "seq"; S.sel = 0;
	at = p.sent.length;
	M.genLive(false); p.run();
	const gn = sentOps(at);
	check(gn.length === 1 && gn[0].op === "steps" && gn[0].p === 0 && gn[0].rows.length === 1, "GEN: one steps intent of the range it wrote");
	M.genEnd(); p.host.commit();
	S.ws = "song"; S.songSel = 0;
	at = p.sent.length;
	M.songAction("dup"); p.run();
	const sg = sentOps(at);
	check(sg.length === 1 && sg[0].op === "rowInsert" && sg[0].s === 2 && sg[0].i === 1 && sg[0].row.kind, "a song row duplicated: rowInsert {s, i, row} in the song's units");
	check(!p.sent.some(m => m.op === "set"), "none of them sent a whole document");
}

/* ---- the mutes, POLY and the tempo: the page's until answered, then the machine document's ---- */
{
	const p = loaded(), S = p.S();
	S.tracks[1].mute = true;
	p.host.mutes();
	const mutes = p.sent.filter(m => m.op === "mute");
	check(mutes.length === 1 && mutes[0].t === 1 && mutes[0].on === true, "mute T2: only that track is sent (the others are the machine's already)");
	p.recv([{ type: "machine", doc: machine() }]);
	check(S.tracks[1].mute === true, "a machine document from before the command: T2 stays muted");
	p.recv([{ type: "machine", doc: machine({ mutes: { synth: 7, midi: 2 } }) }, result(mutes[0])]);
	check(S.tracks[1].mute === true && p.Overlay.size() === 0, "the core says it (expected), then the result: the machine's, muted");
	p.recv([{ type: "machine", doc: machine({ mutes: { synth: 5, midi: 2 } }) }]);
	check(S.tracks[1].mute === false, "a press on the machine's panel unmutes T2: it shows");
	S.tracks[1].mute = true;
	p.host.mutes();
	const again = p.sent.filter(m => m.op === "mute").pop();
	p.recv([result(again, false, ["no"])]);
	check(S.tracks[1].mute === false, "a refused mute: the machine's again");

	/* a solo drives the mutes: the machine's then are the solo's, not the page's own mutes */
	p.sent.length = 0;
	S.tracks[4].solo = true;
	p.host.mutes();
	const soloed = p.sent.filter(m => m.op === "mute").map(m => m.t + ":" + m.on).join(" ");
	p.recv([{ type: "machine", doc: machine({ mutes: { synth: 0b101111, midi: 2 } }) }]);
	check(soloed === "1:true 3:true 5:true" && S.tracks[1].mute === false && S.tracks[3].mute === false, "solo T5: the others are muted on the machine, the page's own mutes stay");

	S.mode = "poly";
	p.host.keyMode("poly");
	const poly = p.sent.filter(m => m.op === "poly").pop();
	p.recv([{ type: "machine", doc: machine({ poly: false }) }]);
	check(poly && poly.on === true && S.mode === "poly", "POLY: sent; a machine document from before it: still POLY");
	p.recv([{ type: "machine", doc: machine({ poly: true }) }, result(poly)]);
	p.recv([{ type: "machine", doc: machine({ poly: false }) }]);
	check(S.mode === "normal", "answered; then the machine leaves POLY: the keyboard is normal again");

	S.bpm = 133;
	p.host.tempo(133);
	p.run();
	const tempo = p.sent.filter(m => m.op === "tempo").pop();
	p.recv([{ type: "machine", doc: machine({ tempo: 121.5 }) }]);
	check(tempo && S.bpm === 133, "tempo: sent; the machine's old tempo arrives: still 133");
	p.recv([{ type: "machine", doc: machine({ tempo: 133 }) }, result(tempo)]);
	p.recv([{ type: "machine", doc: machine({ tempo: 125 }) }]);
	check(S.bpm === 125, "answered; then the machine's own tempo shows");
	check(![FILES[3], FILES[6]].some(f => /performance\.now|Date\.now|setInterval/.test(fs.readFileSync(f, "utf8").replace(/\/\*[\s\S]*?\*\//g, ""))),
		"no clock in the adapter or the view (no time read, no interval): echoes by id, never by time");
}

/* ---- a reset: the engine changed, the documents start over ---- */
{
	const p = loaded(), S = p.S();
	S.swingAmt = 70;
	p.host.intent("swing", { v: 70 });
	p.run();
	p.recv([{ type: "reset" }]);
	check(p.Overlay.size() === 0, "a reset: nothing of the old engine waits");
	p.recv([{ type: "machine", doc: fixture.machine }]);
	p.recv(fixture.docs);
	check(S.swingAmt === fixture.golden.swingAmt, "the documents again: the view is theirs");
}
/* ---- a reset leaves nothing of the old engine on screen, and no modSet waiting (release review 2026-10-04, code-js S5) ---- */
{
	const fresh = page().S(), p = loaded(), S = p.S();
	const steps = s => JSON.stringify(plain(s.tracks.map(t => t.steps))), kit = s => s.tracks.map(t => t.m).join();
	check(steps(S) !== steps(fresh), "the fixture's pattern is on screen before the reset");
	p.recv([{ type: "reset" }]);
	check(steps(S) === steps(fresh) && kit(S) === kit(fresh) && S.workName === "", "after the reset (no machine yet: HW MIDI connecting) the old engine's pattern and kit are gone, as at the start");
	/* the Control workspace is not the machine's: a CC link and a MIDI track's target survive the reset (a machine
	   restart sends no mod message to bring them back) */
	{
		const c = loaded(), C = c.S();
		C.ctl.sources.push({ id: "L7", kind: "lfo", label: "LFO 7", val: 64, SHAPE: 0, RATE: "1/4", DEPTH: 50 });
		C.ctl.links.push({ src: "L7", t: 0, pid: "SYN.1", min: 10, max: 90, curve: "exp", inv: true }, { src: "L7", t: 6, pid: "MID.0", min: 0, max: 127, curve: "lin", inv: false });
		const before = JSON.stringify({ s: C.ctl.sources, l: C.ctl.links });
		c.recv([{ type: "reset" }]);
		const after = c.S().ctl;
		check(JSON.stringify({ s: after.sources, l: after.links }) === before, "a reset keeps the Control workspace: the app LFO's links (min, max, curve) and the track 7 target are there");
	}
	/* a modSet on its way when the engine changes is never answered: the new engine's setup is taken */
	const q = loaded(), Q = q.S();
	const setup = { sources: [{ id: "L1", kind: "lfo", label: "LFO 1", SHAPE: 0, RATE: "1/4", DEPTH: 80 }], links: [] };
	q.host.modulators(setup); q.run();
	check(q.sent.some(m => m.op === "modSet"), "a modSet is on its way");
	q.recv([{ type: "reset" }]);
	const theirs = { schema: "mm-desk/modulators", version: 1, sources: [{ id: "R9", label: "RND 9", kind: "random", shape: 0, rate: "1", depth: 100, smooth: 40 }], links: [] };
	q.recv([{ type: "mod", doc: theirs, values: [64], ccPerSecond: 0 }]);
	check(q.win.MMView.ctlSetup().sources.some(x => x.id === "R9"), "after the reset the plug-in's setup is taken (the old modSet no longer holds it off)");
	/* the same when the machine goes from not ready to ready */
	const r = loaded();
	r.host.modulators(setup); r.run();
	r.recv([{ type: "machine", doc: machine({ input: false }) }, { type: "machine", doc: machine({ input: true }) }]);
	r.recv([{ type: "mod", doc: theirs, values: [64], ccPerSecond: 0 }]);
	check(r.win.MMView.ctlSetup().sources.some(x => x.id === "R9"), "not ready -> ready: the plug-in's setup is taken");
}

/* ---- 0.8 MIDI Learn L5: the CC rows are the plug-in's mappings (the learn document); no links of the page's own ---- */
{
	const mp = (index, t, pg, i, cc, ch, o = {}) => Object.assign({ index, t, pg, i, name: "x", cc, ch, mode: "Absolute", invert: false, overrides: [] }, o);
	const limits = { tracks: 6, max: 128, params: [...Array(7).keys()].flatMap(pg => [...Array(8).keys()].map(i => ({ pg, i, name: "p" }))).concat([{ pg: 7, i: 0, name: "Level" }]) };
	const learnDoc = (mappings, o = {}) => Object.assign({ enabled: true, mappings, learning: null, limits }, o);
	const p = loaded(), S = p.S(), M = p.mockup;
	p.recv([{ type: "learn", doc: learnDoc([mp(0, 2, 2, 0, 21, 255), mp(1, 0, 2, 1, 21, 255), mp(2, 1, 7, 0, 22, 255, { invert: true }), mp(3, 0, 2, 1, 73, 1, { overrides: [{ ch: 1, t: 1, pg: 2, i: 1 }, { ch: 2, t: 2, pg: 2, i: 1 }] })]) }]);
	const rows = M.ccRows();
	check(rows.length === 9 && rows[8].id === "x1:73" && rows[8].label === "CC 73 ch 2" && rows[0].cc === 21 && rows.slice(0, 8).every(r => r.ch === 255), "the CC rows: the eight knob rows, then the CC learned on one channel");
	check(M.mapsOf("cc21").length === 2 && M.mapsOf("cc22").length === 1 && M.mapsOf("x1:73").length === 1 && M.mapsOf("cc23").length === 0, "each row shows the mappings of its CC and channel");
	check(S.ctl.links.length === 0, "the page keeps no links of its own for the CC rows");
	check(M.tgtLabel(S.ctl.doc.mappings[2]) === "T2 LEVEL" && /^T3 FLT /.test(M.tgtLabel(S.ctl.doc.mappings[0])), "a target is named by the page: the level, and the track's FLT value (the document's name is the plug-in's)");
	check(M.overrideLine(S.ctl.doc.mappings[3]).startsWith("Overrides the machine's CC 73 on channel 2: T2 FLT ") && M.overrideLine(S.ctl.doc.mappings[3]).includes("; on channel 3: T3 FLT "), "what a mapping hides, one line");
	check(M.overrideLine(S.ctl.doc.mappings[0]) === "" && M.learnedText(S.ctl.doc.mappings[0]).startsWith("Learned CC 21 on any channel: T3 FLT ") && M.learnedText(S.ctl.doc.mappings[3]).includes("Overrides the machine's CC 73"), "the learned toast names the CC, the channel, the target and what it hides");
	/* progress, completion, paused */
	S.learn = true; S.learnT = { t: 2, pid: "FLT.0" };
	const ms = S.ctl.doc.mappings;
	p.recv([{ type: "learn", doc: learnDoc(ms, { learning: { t: 2, pg: 2, i: 0, name: "x", got: 1, need: 2 } }) }]);
	check(S.ctl.doc.learning.got === 1 && S.learnT, "progress: 1 of 2, the value still waits");
	p.recv([{ type: "learn", doc: learnDoc([...ms, mp(4, 2, 2, 0, 30, 255)]) }]);
	check(S.learnT === null && S.ctl.doc.mappings.length === 5, "a learn completes: the value no longer waits");
	S.learn = true; S.learnT = { t: 2, pid: "FLT.0" };
	p.recv([{ type: "learn", doc: learnDoc(ms, { paused: "MIDI learn is off with the HW MIDI engine." }) }]);
	check(S.learn === false && S.learnT === null && S.ctl.doc.paused, "paused (HW MIDI engine): LEARN is left");
	p.recv([{ type: "learn", doc: learnDoc(ms, { left: ["$.mappings[3]: track 17 is outside 1..6"] }) }]);
	check(S.ctl.left.includes("track 17"), "what a project load left out is kept for the page");
	/* LEARN's digits: the knob row's own CC, whatever it is set to */
	S.ctl.sources[2].cc = 40;
	S.learn = true; S.learnT = { t: 1, pid: "SYN.3" }; p.sent.length = 0;
	M.learnBind(3); p.run();
	const add = lastOp(p, "learnAdd");
	check(add && add.cc === 40 && add.t === 1 && add.pg === 0 && add.i === 3 && add.ch === undefined && p.sent.some(m => m.op === "learnCancel") && S.ctl.links.length === 0,
		"digit 3 adds the knob row 3's CC (40, not 23) on any channel, and no link of the page's own: " + JSON.stringify(add));
	S.ctl.sources[2].cc = 23;
	/* Add target, Inv and x go to the plug-in by index; a channel-specific row adds on its channel */
	p.sent.length = 0;
	p.host.learnAdd({ cc: 73, ch: 1, t: 0, pg: 2, i: 4 }); p.host.learnAdd({ cc: 21, ch: 255, t: 0, pg: 7, i: 0 }); p.host.learnInvert(2); p.host.learnRemove(1); p.run();
	check(p.sent.filter(m => m.op === "learnAdd").map(m => m.ch).join() === "1," && lastOp(p, "learnInvert").index === 2 && lastOp(p, "learnRemove").index === 1,
		"Add target (on the row's channel, or any), Inv and x are the plug-in's learnAdd, learnInvert and learnRemove");
	/* the on-screen knob row drives its mappings: absolute, Inv turns it round, a level goes as the level intent */
	const T = M.trk;
	M.srcById("cc21").val = 127; M.srcById("cc22").val = 127;
	M.applyMaps("cc21"); M.applyMaps("cc22");
	check(T(2).v.FLT[0] === 127 && T(1).lev === 0 && T(0).v.FLT[1] === 127, "knob row 1 at 127 moves its targets to the top; knob row 2 (Inv) takes the level to 0");
	M.srcById("cc21").val = 0; M.applyMaps("cc21");
	check(T(2).v.FLT[0] === 0, "and back to 0");
	/* the old project case: a page-only knob link from no source is left out of the modulators, said in the log */
	const q = loaded(), logged = [], log0 = console.log; console.log = (...a) => logged.push(a.join(" "));
	const old = { schema: "mm-desk/modulators", version: 1, sources: [{ id: "L1", label: "LFO 1", kind: "lfo", shape: 0, rate: "1/4", depth: 100, smooth: 30 }],
		links: [{ source: "cc21", track: 0, param: 17, min: 0, max: 127, curve: "lin", invert: false }, { source: "L1", track: 0, param: 17, min: 0, max: 127, curve: "lin", invert: false }] };
	try { q.recv([{ type: "mod", doc: old, values: [64], ccPerSecond: 0 }]); } finally { console.log = log0; }
	const setup = q.win.MMView.ctlSetup();
	check(setup.links.length === 1 && setup.links[0].src === "L1" && q.S().ctl.links.every(l => l.src === "L1"), "an old project's knob link (a source the setup does not have) is left out; the LFO's link loads");
	check(logged.some(l => /1 link\(s\) from no source left out/.test(l)), "and the log says so: " + logged.filter(l => /link/.test(l)).join(" | "));
}

/* ---- B-174: read-back of a replaced kit updates its library name, while a partial import leaves
   the other stored slots alone. The working kit changes only with its own document. ---- */
{
	const p = loaded(), S = p.S(), base = fixture.docs.find(m => m.kind === "kit");
	const kit = (slot, name) => {
		const m = copy(base); m.slot = m.doc.slot = slot; m.doc.name = name;
		delete m.doc.nameBytes;
		return m;
	};
	p.recv([kit(120, "BEFORE"), kit(121, "KEEP")]);
	p.recv([kit(120, "AFTER")]);
	check(S.kits[120].name === "AFTER" && S.kits[121].name === "KEEP",
		"a kit read-back replaces its old library name without clearing untouched import slots");
}

/* ---- B-173: distinct imported pitches survive the document -> page -> track-edit path. A MIDI pool entry
   whose note bit is clear is residue, not a pitch to add on the next edit. ---- */
{
	const p = loaded(), S = p.S(), pat = copy(docMsg("pattern", S.pat));
	const positions = [0, 4, 8], synth = [36, 55, 79], midi = [48, 67, 91];
	const t = pat.doc.tracks[0], m = pat.doc.midiTracks[0];
	Object.assign(t, { trig: positions, amp: positions, filter: positions, lfo: positions, noteOff: [],
		notes: positions.map((s, i) => [s, synth[i]]), chord: [4] });
	Object.assign(m, { trig: [...positions, 12], note: positions, noteOff: [] });
	pat.doc.chordNotes = [[0, 4, 59], [0, 4, 62]];
	pat.doc.midiNotes = [...positions.map((s, i) => [0, s, midi[i]]), [0, 4, 71], [0, 12, 99]];
	p.recv([pat]);
	check(positions.map(s => S.tracks[0].steps[s].n[0]).join() === synth.join()
		&& JSON.stringify(S.tracks[0].steps[4].n) === "[55,59,62]", "imported synth pitches and chord notes stay distinct");
	check(positions.map(s => S.midi[0].steps[s].n[0]).join() === midi.join()
		&& JSON.stringify(S.midi[0].steps[4].n) === "[67,71]", "imported MIDI pitches and chord notes stay distinct");
	check(S.midi[0].steps[12] && !S.midi[0].steps[12].n, "a MIDI trig without the note bit does not show stale pool pitches");
	p.sent.length = 0;
	p.mockup.editSpan(6, new Set([0, 4, 8, 12]), true);
	p.run();
	const out = lastOp(p, "steps"), steps = out && new Map(out.rows[0].steps);
	check(steps && positions.every((s, i) => steps.get(s).n[0] === midi[i])
		&& JSON.stringify(steps.get(4).n) === "[67,71]" && !steps.get(12).n,
		"a track edit keeps the distinct MIDI pitches and does not turn pool residue into a note");
}

/* ---- B-179: with the arpeggiator on, a new note in the roll is held to the next trig (no NOTE OFF), as the machine's
   TRIG key writes it: a 1/16 note's NOTE OFF released the firmware's arpeggiator after one note, so a single note
   did not repeat. Arpeggiator off: the draw length as before. ---- */
{
	const p = loaded(), S = p.S(), M = p.mockup;
	const take = () => { p.run(); const o = p.sent.filter(m => /Steps|steps|step$/.test(m.op || "")); p.sent.length = 0; return o; };
	S.ws = "seq"; S.sel = 0; S.len = 16;
	const T = () => S.tracks[0], arp0 = T().arp;
	const clear = () => { T().steps = Array(64).fill(null); M.editSpan(0, new Set([...Array(16).keys()]), true); take(); };
	clear();
	M.setRollLen(1);
	T().arp = { ...arp0, MODE: 0 };
	let a = M.rollAdd(0, 4, 50); M.editSpan(0, a.touched, a.lock);
	let o = take();
	check(!!T().steps[5]?.off && o.length === 1 && JSON.stringify(o[0].rows[0].steps).includes('[5,{"off":true}]'),
		"arpeggiator OFF: a new 1/16 note gets its NOTE OFF on the next step: " + JSON.stringify(o.map(m => m.rows && m.rows[0].steps)));
	clear();
	T().arp = { ...arp0, MODE: 1, SPD: 6, len: 8, rhy: Array(16).fill(true), ofs: Array(16).fill(0) };
	a = M.rollAdd(0, 4, 50); M.editSpan(0, a.touched, a.lock);
	o = take();
	check(T().steps.slice(0, S.len).every(st => !st?.off) && o.length === 1 && !JSON.stringify(o[0].rows[0].steps).includes("off"),
		"arpeggiator KEY: the new note has no NOTE OFF, the firmware holds it to the next trig: " + JSON.stringify(o.map(m => m.rows && m.rows[0].steps)));
	const sp = M.noteSpans(0).find(x => x.s === 4);
	check(sp && sp.e - sp.s >= 2, "and its span runs on, so the arpeggiator repeats the single note: " + JSON.stringify(sp && { s: sp.s, e: sp.e, wrap: sp.wrap }));
	T().arp = { ...T().arp, MODE: 2 };
	a = M.rollAdd(0, 10, 52); M.editSpan(0, a.touched, a.lock);
	o = take();
	check(T().steps.slice(0, S.len).every(st => !st?.off), "arpeggiator SID: no NOTE OFF either (SID still needs a chord to start, as the manual says)");
	T().arp = arp0;
	clear();
}

/* ---- I-007, I-010 (0.5 slice 3): the piano roll's notes with their lengths, as the core's intents ---- */
{
	const p = loaded(), S = p.S(), M = p.mockup;
	/* the draw length is for a track whose arpeggiator is off: the fixture's pattern plays T1's in KEY (B-179 holds
	   those notes to the next trig) */
	{ const pat = copy(docMsg("pattern", S.pat)); pat.doc.tracks[0].arp.mode = 0; p.recv([pat]); p.sent.length = 0; }
	check(S.tracks[0].arp.MODE === 0, "the roll's T1 arpeggiator is off for the draw-length checks");
	const args = m => m.op + " " + JSON.stringify(Object.fromEntries(Object.entries(m).filter(([k]) => !["op", "id", "g", "p"].includes(k))));
	const take = () => { p.run(); const o = p.sent.filter(m => /Steps|steps|step$|lock/.test(m.op || "")); p.sent.length = 0; return o; };
	const T = () => S.tracks[0], N = n => ({ n: [n], a: 1, f: 1, l: 1 }), all = new Set([...Array(16).keys()]);
	/* the view's steps change only by intents (each shows the view again from the documents and its own writes) */
	const put = (t, map) => { const tr = t < 6 ? S.tracks[t] : S.midi[t - 6]; for (const [s, v] of Object.entries(map)) tr.steps[+s] = v; M.editSpan(t, new Set(Object.keys(map).map(Number)), true); take(); };
	S.ws = "seq"; S.sel = 0; S.len = 16;
	put(0, Object.fromEntries([...all].map(s => [s, null])));
	M.setRollLen(2);
	let a = M.rollAdd(0, 4, 50); M.editSpan(0, a.touched, a.lock);
	let o = take();
	check(o.length === 1 && args(o[0]) === 'steps {"from":4,"to":7,"rows":[{"t":0,"steps":[[4,{"a":1,"f":1,"l":1,"n":[50]}],[6,{"off":true}]],"slide":[]}]}',
		"a new note of 1/8: its trig and a NOTE OFF two steps later, one steps intent: " + o.map(args).join("; "));
	check(!!T().steps[4]?.n && !!T().steps[6]?.off, "the view shows them after the intent");
	put(0, { 8: N(52) });
	let r = M.rollLen(0, 4, 9); M.editSpan(0, new Set([4, ...r.touched]), r.lock);
	o = take();
	check(r.L === 4 && !T().steps[6] && o.length === 1 && args(o[0]) === 'steps {"from":4,"to":7,"rows":[{"t":0,"steps":[[4,{"a":1,"f":1,"l":1,"n":[50]}]],"slide":[]}]}',
		"dragged longer than the room: up to the next trig on 9, the NOTE OFF on 7 gone: " + o.map(args).join("; "));
	const ch = M.rollRemove(0, 8); M.editSpan(0, new Set(ch), true);
	o = take();
	check(!T().steps[8] && o.length === 1 && JSON.stringify(o[0].rows[0].steps) === '[]',
		"a removed note the note on 5 ran into (I-037): gone, and no NOTE OFF in its place: " + o.map(args).join("; "));
	const sp = M.noteSpans(0).find(x => x.s === 4);
	check(sp && (sp.e > 8 || sp.wrap > 0), "the note before runs on through the gap, as the machine plays it: " + JSON.stringify(sp && { s: sp.s, e: sp.e, wrap: sp.wrap }));
	/* a NOTE OFF is a step of its own: removing the note it closed leaves it (the machine's way) */
	put(0, { 4: N(50), 8: N(52), 10: { off: 1 } });
	const ch2 = M.rollRemove(0, 8); M.editSpan(0, new Set(ch2), true);
	o = take();
	check(!T().steps[8] && T().steps[10]?.off && o.length === 1, "removing a note keeps the NOTE OFF on 11 (nothing else changes): " + o.map(args).join("; "));
	/* a chord: deleting one pitch of the step keeps the step; the last one takes the step */
	put(0, { 4: { n: [50, 54], a: 1, f: 1, l: 1 }, 10: null });
	M.rollDelNote(0, { s: 4, k: 1 });
	check(JSON.stringify(T().steps[4].n) === "[50]", "a chord note deleted: the other pitch stays on the step");
	M.rollDelNote(0, { s: 4, k: 0 }); M.editSpan(0, new Set([4]), true); take();
	check(!T().steps[4], "the last pitch deleted: the step is empty");
	/* I-036: Delete on a selected note (selClear) writes nothing but the clear, no NOTE OFF before it */
	put(0, { 4: N(50), 8: N(52) });
	M.setSel({ t: 0, n: 1, from: 8, to: 9 }); take();
	M.selClear();
	o = take();
	check(o.length === 1 && args(o[0]) === 'clearSteps {"t":0,"n":1,"from":8,"to":9}', "Delete on a selected note: clearSteps only, the note before keeps sounding (I-037): " + o.map(args).join("; "));
	M.clearSel();
	put(0, { 4: null, 8: null });
	/* I-036: ↑ / ↓ with exactly one note selected change its pitch, ⇧ an octave; each press its own undo step (the key's release commits) */
	put(0, { 4: N(50), 8: N(52) });
	M.setSel({ t: 0, n: 1, from: 4, to: 5 }); take();
	const up = M.Keys.byId("note-pitch"), oct = M.Keys.byId("note-octave"), mv = M.Keys.byId("track-prev-next");
	check(!!up && !!oct && !!M.pitchSel() && M.pitchSel().s === 4 && up.keys.includes("ArrowUp") && oct.mod === "shift", "one note selected: the pitch keys have it (the keys' when() is pitchSel and selKeys)");
	up.run({ key: "ArrowUp" });
	o = take();
	check(T().steps[4].n[0] === 51 && o.length === 1 && args(o[0]) === 'step {"t":0,"s":4,"v":{"a":1,"f":1,"l":1,"n":[51]}}' && JSON.stringify(S.stepSel) === '{"t":0,"n":1,"from":4,"to":5}',
		"ArrowUp: a semitone up, one step intent, the note stays selected: " + o.map(args).join("; "));
	p.host.commit(); take();
	up.run({ key: "ArrowDown" }); const d1 = take(); p.host.commit(); up.run({ key: "ArrowDown" }); const d2 = take();
	check(T().steps[4].n[0] === 49 && d1.length === 1 && d2.length === 1 && d1[0].g !== d2[0].g, "ArrowDown twice (the key released between): two semitones down, one intent each, each its own undo step (gesture): " + [...d1, ...d2].map(m => args(m) + " g" + m.g).join("; "));
	/* a held key repeats: the note follows, and the hold is one undo step (the commit comes with the key's release) */
	p.host.commit(); take();
	const base = T().steps[4].n[0];
	for (let k = 0; k < 3; k++) { up.run({ key: "ArrowUp", repeat: k > 0 }); p.run(); }
	const held = p.sent.filter(m => /step$/.test(m.op || "")); p.sent.length = 0;
	check(T().steps[4].n[0] === base + 3 && held.length === 3 && held.every(m => m.g === held[0].g), "a held ↑ (three repeats): the note is three semitones up, all under one gesture (one undo step): " + held.map(m => "g" + m.g).join(","));
	up.run({ key: "ArrowDown" }); up.run({ key: "ArrowDown" }); up.run({ key: "ArrowDown" }); take(); p.host.commit();
	oct.run({ key: "ArrowUp" });
	check(T().steps[4].n[0] === 61, "Shift+ArrowUp: an octave up");
	take();
	S.tracks[0].steps[4].n = [127]; oct.run({ key: "ArrowUp" });
	check(T().steps[4].n[0] === 127 && !take().length, "at the top of the range it stays (nothing sent)");
	T().steps[4].n = [50];
	/* a selection with no note, or two notes: the keys stay the track move */
	M.setSel({ t: 0, n: 1, from: 5, to: 8 });
	check(!M.pitchSel(), "no note in the selection: the pitch keys are off (↑ / ↓ move the track)");
	M.setSel({ t: 0, n: 1, from: 4, to: 9 });
	check(!M.pitchSel(), "two notes selected: off, too");
	M.setSel({ t: 0, n: 2, from: 4, to: 5 });
	check(!M.pitchSel(), "a note on two tracks selected: off");
	M.clearSel();
	check(!M.pitchSel(), "no selection: off");
	put(0, { 4: null, 8: null });
	put(0, { 14: N(48), 2: { off: 1 } });
	const w = M.noteSpans(0).find(x => x.s === 14);
	check(w && w.e === 16 && w.wrap === 2, "a note on step 15 of 16 with a NOTE OFF on step 3: drawn to the end and on at the start (two steps), as the machine plays it");
	put(0, { 14: null, 2: null });
	M.setSel({ t: 0, n: 1, from: 4, to: 9 }); take();
	M.selMoveTo(10);
	o = take();
	check(o.length === 2 && args(o[0]) === 'copyStepsTo {"t":0,"n":1,"from":4,"to":9,"at":10,"dt":0}' && args(o[1]) === 'clearSteps {"t":0,"n":1,"from":4,"to":9}' && o[0].g === o[1].g
		&& JSON.stringify(S.stepSel) === '{"t":0,"n":1,"from":10,"to":15}', "a drag of the selection moves it: copyStepsTo, then the steps it left cleared, one gesture; the selection where it landed: " + o.map(args).join("; "));
	/* MIDI: LEN 6 a step */
	S.sel = 6; put(6, Object.fromEntries([...all].map(s => [s, null])));
	M.setRollLen(3);
	a = M.rollAdd(6, 0, 60); M.editSpan(6, a.touched, a.lock);
	o = take();
	const kit = S.midi[0].v.MID[0];
	check((kit === 18 ? !S.locks.get("6|MID.0")?.has(0) : S.locks.get("6|MID.0")?.get(0) === 18) && o.length === 1 && o[0].rows[0].steps.length === 1
		&& JSON.stringify(o[0].rows[0].locks) === (kit === 18 ? "[]" : "[[7,0,0,18]]"), "a MIDI note of 3/16: LEN 18 on its step (6 a step, measured), no NOTE OFF (kit LEN " + kit + "): " + o.map(args).join("; "));
	r = M.rollLen(6, 0, 16); M.editSpan(6, new Set([0, ...r.touched]), r.lock);
	o = take();
	check((kit === 96 ? !S.locks.get("6|MID.0")?.has(0) : S.locks.get("6|MID.0")?.get(0) === 96) && o.length === 1, "16 steps: LEN 96 (no lock when the kit has it): " + o.map(args).join("; "));
	r = M.rollLen(6, 0, 24); M.editSpan(6, new Set([0, ...r.touched]), r.lock);
	o = take();
	check(r.L === 16 && o.length === 1, "longer than the pattern's 16 steps on a one-note track: up to where it comes round (16 steps)");
	/* the roll has no Draw key; B taps the tempo on every workspace */
	const tap = M.Keys.byId("tap-tempo");
	check(!M.Keys.byId("roll-draw") && !M.Keys.byId("roll-box") && tap && tap.keys[0] === "B", "no Draw key; B taps the tempo");
}

/* ---- K7 (DESIGN-step-selection.md §7): selected steps send the core's block intents, as the Machinedrum page does ---- */
{
	const p = loaded(), S = p.S(), M = p.mockup;
	const sentOps = () => p.sent.filter(m => /Steps|steps|slide|step$/.test(m.op || ""));
	const args = m => m.op + " " + JSON.stringify(Object.fromEntries(Object.entries(m).filter(([k]) => !["op", "id", "g", "p"].includes(k))));
	const take = () => { p.run(); const o = sentOps(); p.sent.length = 0; return o; };
	S.ws = "seq"; S.sel = 0;
	M.setSel({ t: 0, n: 1, from: 2, to: 3 }); take();
	M.secAction("copy");
	let o = take();
	check(o.length === 1 && args(o[0]) === 'copySteps {"t":0,"n":1,"from":2,"to":3}' && o[0].p === S.pat, "a selected step and ⌘C (the LCD's COPY): copySteps of that step: " + o.map(args).join("; "));
	M.setSel({ t: 1, n: 1, from: 6, to: 7 });
	M.secAction("paste");
	o = take();
	check(o.length === 1 && args(o[0]) === 'pasteSteps {"t":1,"from":6}' && JSON.stringify(S.stepSel) === '{"t":1,"n":1,"from":6,"to":7}', "another step selected and ⌘V: pasteSteps there; the selection is what landed: " + o.map(args).join("; "));
	M.setSel({ t: 0, n: 2, from: 0, to: 4 });
	M.selDuplicate();
	o = take();
	check(o.length === 1 && args(o[0]) === 'copyStepsTo {"t":0,"n":2,"from":0,"to":4,"at":4,"dt":0}' && S.stepSel.from === 4 && S.stepSel.to === 8, "⌘D: copyStepsTo right after the block, the selection on the copy: " + o.map(args).join("; "));
	M.selCut();
	o = take();
	/* I-037: T2's note on step 4 ran into its trig on 8 (cut): no NOTE OFF is written where the block was, the note before runs on */
	check(o.length === 2 && args(o[0]) === 'copySteps {"t":0,"n":2,"from":4,"to":8}' && args(o[1]) === 'clearSteps {"t":0,"n":2,"from":4,"to":8}'
		&& o[0].g === o[1].g, "⌘X: copySteps then clearSteps in one gesture (one undo step), no NOTE OFF written (the note before runs on through the gap): " + o.map(args).join("; "));
	M.setSel({ t: 6, n: 1, from: 0, to: 1 });
	M.secAction("paste");
	check(!take().length, "a synth block onto a MIDI track: nothing sent (it says so)");
	M.secAction("clear");
	o = take();
	check(o.length === 1 && args(o[0]) === 'clearSteps {"t":6,"n":1,"from":0,"to":1}', "the LCD's CLR with a selection: clearSteps of it: " + o.map(args).join("; "));
	M.clearSel();
	M.Keys.byId("delete").run();
	check(!take().length && !S.stepSel, "Delete with nothing selected clears nothing (D3)");
	/* 0.5.1, decision A: copied steps (a selection) pasted with nothing selected, or into marked tracks, put down only
	   the copied steps (no "to": the core pastes the block's own length), as the Machinedrum; COPY PAGE stays a page */
	M.setSel({ t: 0, n: 1, from: 2, to: 4 }); M.secAction("copy"); take(); M.clearSel();
	const [va, vb] = M.vis();
	S.sel = 1; M.secAction("paste");
	o = take();
	check(o.length === 1 && args(o[0]) === `pasteSteps {"t":1,"from":${va}}`, "two copied steps, nothing selected, ⌘V: pasteSteps of the block alone at the page's first step, no \"to\": " + o.map(args).join("; "));
	S.marks.add(2); S.marks.add(3); M.secAction("paste");
	o = take();
	check(o.length === 2 && args(o[0]) === `pasteSteps {"t":2,"from":${va}}` && args(o[1]) === `pasteSteps {"t":3,"from":${va}}`, "into two marked tracks: the block alone on each, no \"to\": " + o.map(args).join("; "));
	S.marks.clear();
	M.setSel({ t: 0, n: 2, from: 0, to: 2 }); M.secAction("copy"); take(); M.clearSel();
	S.sel = 3; M.secAction("paste");
	o = take();
	check(o.length === 1 && args(o[0]) === `pasteSteps {"t":3,"from":${va}}`, "a copied block of two tracks, nothing selected: pasteSteps from the selected track, its own size: " + o.map(args).join("; "));
	S.sel = 0; M.secAction("copy"); take();
	S.sel = 2; M.secAction("paste");
	o = take();
	check(o.length === 1 && args(o[0]) === `pasteSteps {"t":2,"from":${va},"to":${vb}}`, "COPY PAGE (nothing selected) then ⌘V: still the page, \"to\" its end: " + o.map(args).join("; "));
	S.marks.add(4); M.secAction("paste");
	o = take();
	check(o.length === 1 && args(o[0]) === `pasteSteps {"t":4,"from":${va},"to":${vb}}`, "a copied page into a marked track: the page: " + o.map(args).join("; "));
	S.marks.clear();
	M.setSel({ t: 0, n: 1, from: 0, to: 2 }); S.tracks[0].steps[0] = null; S.tracks[0].steps[1] = null;
	M.selTrigs();
	o = take();
	check(o.length === 1 && o[0].op === "steps" && o[0].rows[0].steps.length === 2 && o[0].from === 0 && o[0].to === 2, "Enter: notes on the selected empty steps, one steps intent: " + o.map(args).join("; "));
	M.selMove(0, 1);
	check(JSON.stringify(S.stepSel) === '{"t":0,"n":1,"from":1,"to":3}', "→ moves the selection a step: " + JSON.stringify(S.stepSel));
	M.selGrow(1);
	check(JSON.stringify(S.stepSel) === '{"t":0,"n":1,"from":1,"to":4}', "⇧→ extends it: " + JSON.stringify(S.stepSel));
	M.selMove(1, 0);
	check(S.stepSel.t === 1 && S.sel === 1, "↓ moves a one-track selection a track; the selected track follows");
	M.setSel({ t: 5, n: 1, from: 0, to: 1 }); M.selMove(1, 0);
	check(S.stepSel.t === 5, "↓ stays on the side shown (T6 is the last synth track)");
	const ids = items => items.filter(i => typeof i !== "string").map(i => i.id).join(" ");
	M.setSel({ t: 0, n: 1, from: 0, to: 1 }); S.tracks[0].steps[0] = { n: [48], a: 1, f: 1, l: 1 };
	check(ids(M.stepMenuItems(0, 0, 50)) === "sel-trigs step-note-off step-trigless step-pitchless step-env step-slide step-swing step-chord copy cut paste duplicate delete clear-step-locks step-fill-2 step-fill-4", "the step menu on a synth note (roll, another pitch): " + ids(M.stepMenuItems(0, 0, 50)));
	/* B-152: step menu > Pitchless trig: the trig and its envelopes stay, the note goes (the step intent without n); again: the
	   track's last pitch back; on an empty step: a pitchless trig with all three envelopes */
	{
		const pick = (t, s) => M.stepMenuItems(t, s).find(i => i.id === "step-pitchless");
		take(); pick(0, 0).run(); let q = take();
		check(q.length === 1 && q[0].op === "steps" && JSON.stringify(q[0].rows[0].steps) === '[[0,{"a":1,"f":1,"l":1}]]' && S.tracks[0].steps[0].n === undefined && pick(0, 0).checked,
			"Pitchless trig on a note: one steps intent, the trig with its envelopes and no note; the item ticked: " + q.map(args).join("; "));
		pick(0, 0).run(); q = take();
		check(q.length === 1 && q[0].rows[0].steps[0][1].n?.length === 1 && !pick(0, 0).checked, "again: the note back (the track's last pitch): " + q.map(args).join("; "));
		S.tracks[0].steps[1] = null; M.setSel({ t: 0, n: 1, from: 1, to: 2 }); pick(0, 1).run(); q = take();
		check(q.length === 1 && JSON.stringify(q[0].rows[0].steps) === '[[1,{"a":1,"f":1,"l":1}]]', "on an empty step: a pitchless trig, all three envelopes: " + q.map(args).join("; "));
		S.tracks[0].steps[1] = { n: [50], a: 0, f: 0, l: 0 }; pick(0, 1).run(); q = take();
		check(JSON.stringify(q[0].rows[0].steps) === '[[1,{"a":1,"f":1,"l":1}]]', "a trigless trig made pitchless gets its envelopes (a trig with neither is no step): " + q.map(args).join("; "));
		M.setSel({ t: 6, n: 1, from: 0, to: 1 }); check(!M.stepMenuItems(6, 0).some(i => i.id === "step-pitchless"), "a MIDI track has no Pitchless trig");
		/* a range whose trigs are all pitchless switches off in one choice, empty steps in it or not */
		S.tracks[0].steps[0] = { a: 1, f: 1, l: 1 }; S.tracks[0].steps[1] = null; M.setSel({ t: 0, n: 1, from: 0, to: 2 });
		check(pick(0, 0).checked, "a range of pitchless trigs and an empty step is ticked");
		pick(0, 0).run(); q = take();
		check(q.length === 1 && q[0].rows[0].steps.length === 1 && q[0].rows[0].steps[0][0] === 0 && q[0].rows[0].steps[0][1].n?.length === 1, "...and one choice switches it off, the empty step stays empty: " + q.map(args).join("; "));
		S.tracks[0].steps[1] = null; M.setSel({ t: 0, n: 1, from: 0, to: 1 }); S.tracks[0].steps[0] = { n: [48], a: 1, f: 1, l: 1 };
	}
	check(ids(M.stepMenuItems(6, 0)) === "sel-trigs step-note-off step-slide step-swing copy cut paste duplicate delete clear-step-locks step-fill-2 step-fill-4", "on a MIDI track: no trigless, no pitchless, no envelopes, no chord without a pitch");
	const k = M.Keys.byId("cut"), dup = M.Keys.byId("duplicate"), all = M.Keys.byId("select-all");
	check(k && k.mod === "cmd" && dup && dup.mod === "cmd" && all && all.mod === "cmd" && M.Keys.byId("step-menu") && !M.Keys.byId("roll-fill-2"), "the keys: ⌘X ⌘D ⌘A and the step menu (the fill moved there from ⌘-click)");
	all.run();
	check(JSON.stringify(S.stepSel) === JSON.stringify({ t: 0, n: 6, from: 0, to: S.len }), "⌘A: every step of the six tracks shown: " + JSON.stringify(S.stepSel));
	M.Keys.byId("deselect").run();
	check(!S.stepSel, "Esc: no selection");
}

/* ---- the intent cases: the page's optimistic writes are the core's edit (DESIGN-UNIFY.md 4.2); sixteen: the ones on
   T7-T12 of our own engine (mm16), on the same documents with their layers ---- */
for (const sixteen of [false, true]) {
	const file = JSON.parse(fs.readFileSync(path.join(R, "doc/modern-ux/intent-cases.json"), "utf8"));
	const cases = sixteen ? { docs: file.mm.docs, given: [...file.mm.given, ...file.mm16.given], cases: file.mm16.cases } : file.mm;
	const host = sixteen ? machine({ capabilities: Object.assign({}, fixture.machine.capabilities, { values: { ...(fixture.machine.capabilities || {}).values, tracks: "16" } }) }) : fixture.machine;
	const p = loaded();
	const setIn = (o, at, v) => { let x = o; at.slice(0, -1).forEach(k => { x = x[k]; }); x[at[at.length - 1]] = v; };
	const patched = (docs, entries) => { const d = copy(docs); for (const [name, at, v] of entries) if (at.length) setIn(d[name], at, copy(v)); else d[name] = copy(v); return d; };
	const base = patched(cases.docs, cases.given);
	/* the cases' documents by name, as the page stores them (the schema says the kind) */
	const AT = { "mm-desk/pattern": "patterns", "mm-desk/kit": "kits", "mm-desk/song": "songs", "mm-desk/global": "globals" };
	const docsOf = j => {
		const d = { patterns: {}, kits: {}, songs: {}, globals: {}, workingKit: { slot: j.workingKit.slot, doc: j.workingKit }, sources: {}, machine: host };
		for (const [name, doc] of Object.entries(j)) if (name !== "workingKit") d[AT[doc.schema]][doc.slot] = doc;
		return d;
	};
	/* the view's members an edit can change, in one form (Sets and Maps sorted, object keys sorted) */
	const canon = x => x instanceof Set ? { set: [...x].sort((a, b) => a - b) } : x instanceof Map ? { map: [...x].sort(([a], [b]) => a < b ? -1 : a > b ? 1 : 0).map(([k, y]) => [k, canon(y)]) }
		: Array.isArray(x) ? x.map(canon) : x && typeof x === "object" ? Object.fromEntries(Object.keys(x).sort().map(k => [k, canon(x[k])])) : x;
	const shown = v => canon({ tracks: v.tracks, midi: v.midi, locks: v.locks, len: v.len, mult: v.mult, swingAmt: v.swingAmt, patTrn: v.patTrn, routing: v.routing,
		menv: v.menv, multi: v.multi, workName: v.workName, song: v.song, mmap: v.mmap });
	let ran = 0, optimistic = 0;
	for (const c of cases.cases) {
		if (c.refused || c.optimistic === false) continue;
		ran++;
		/* each command over the view the ones before it made (Overlay), a paste from the page's copy of the clipboard */
		let v = p.MmView.own(p.MmView.derive(docsOf(base))), clip = null, any = false;
		for (const cmd of c.commands || [c.command]) {
			clip = p.MmView.copied(v, cmd) || clip;
			const w = p.MmView.writes(v, cmd, clip);
			any = any || w.length > 0;
			p.Overlay.clear();
			p.Overlay.add(1, w);
			v = p.Overlay.over(p.MmView.own(structuredClone(v)));
		}
		p.Overlay.clear();
		const want = p.MmView.derive(docsOf(patched(base, c.after)));
		if (c.after.length) optimistic++;
		const d = firstDiff(JSON.parse(JSON.stringify(shown(v))), JSON.parse(JSON.stringify(shown(want))));
		check(!d && any === (c.after.length > 0), "writes: " + c.name + (d ? " (" + d + ")" : any ? "" : " (no writes)"));
	}
	check(ran >= (sixteen ? 45 : 75) && optimistic >= (sixteen ? 45 : 70), `every intent case the view can show was checked (${ran}, ${optimistic} with writes)`);
	check(p.MmView.derive(docsOf(base)).ready, "the derive of the cases' documents is the machine's view (ready)");
}

/* ---- B-036: the playhead's cost per step on the Sequence page (as the Machinedrum Editor's B-014): no canvas redrawn
   per step, the same step twice is nothing ---- */
{
	const p = page(), S = p.S(), V = p.win.MMView;
	S.ws = "seq";
	V.setPlaying(true); p.run();
	p.frames.n = 0;
	for (let s = 0; s < 32; s++) { V.setStep(s); V.setStep(s); p.run(); }
	check(p.frames.n === 0, `32 steps playing: ${p.frames.n} canvas redraws (none: only the soft playhead moves)`);
	V.setPlaying(false); p.run();
}

/* ---- the plug-in's notices over the real bridge (codex review 2026-10: Bridge.send's request id had replaced the
   notice's number since 0.3.0, so no key reached the plug-in): the dialog's and the banner's answers name
   the notice ---- */
{
	const p = loaded(), items = [], banners = [], toasts = [];
	/* the dialog's queue: the item the adapter asks (its cancel is its last key) */
	p.Dlg.show = item => items.push(item);
	p.Banner.show = (m, answer) => banners.push({ m, answer });
	p.win.MMView.toast = t => toasts.push(t);
	p.recv([{ type: "notice", id: 41, title: "Overwrite K05?", text: "", buttons: ["Overwrite", "Cancel"] }]);
	check(items.length === 1 && items[0].notice, "a notice is a dialog item the plug-in waits on");
	p.sent.length = 0;
	items[0].cancel();
	const a = p.sent.find(m => m.op === "noticeAnswer");
	check(a && a.notice === 41 && a.button === 1 && typeof a.id === "number" && a.id !== 41,
		"closed another way, the notice is answered by its last key: notice 41, the request's own id apart: "
		+ JSON.stringify(a));
	p.recv([{ type: "notice", id: 42, title: "Update available: 9.9.9", text: "", buttons: ["Update", "Later"],
		modal: false }]);
	check(banners.length === 1 && banners[0].m.id === 42 && items.length === 1,
		"\"modal\": false is the banner, not the dialog");
	p.sent.length = 0;
	banners[0].answer(0);
	const b = p.sent.find(m => m.op === "noticeAnswer");
	check(b && b.notice === 42 && b.button === 0 && b.id !== 42, "Update on the banner answers notice 42: "
		+ JSON.stringify(b));
	p.recv([{ type: "result", op: "noticeAnswer", id: b.id, ok: false,
		errors: ["notice 42 is not waiting for an answer"], note: "" }]);
	check(toasts.length === 0, "a refused answer shows nothing (the log only)");
	/* Rosetta (mdRosettaNotice.h): "Don't show again" first, OK last. Closed another way (Esc, a click outside) the
	   page answers with the last key, OK, which keeps nothing; only its own key sends the first button, which
	   the plug-in keeps */
	const asked = [];
	p.win.MMView.ask = (html, btns, cls, item) => asked.push({ html, btns, item });
	const rosetta = { type: "notice", id: 43, title: "Running under Rosetta",
		text: "This is the Intel version of the editor running translated on an Apple silicon Mac. It uses about " +
		"twice the CPU.", buttons: ["Don't show again", "OK"] };
	p.recv([rosetta]);
	check(asked.length === 1 && /uses about twice the CPU/.test(asked[0].html) && asked[0].item.notice
		&& asked[0].btns.length === 2
		&& asked[0].btns[0][0] === "Don't show again" && asked[0].btns[1][0] === "OK",
			"the Rosetta notice is a dialog the plug-in waits on: its text, Don't show again and OK");
	p.sent.length = 0;
	asked[0].item.cancel();
	const closedRosetta = p.sent.find(m => m.op === "noticeAnswer");
	check(closedRosetta && closedRosetta.notice === 43 && closedRosetta.button === 1,
		"closed another way: answered by OK, the last key (nothing is kept): " + JSON.stringify(closedRosetta));
	p.recv([Object.assign({}, rosetta, { id: 44 })]);
	p.sent.length = 0;
	asked[1].btns[0][2]();
	const neverRosetta = p.sent.find(m => m.op === "noticeAnswer");
	check(neverRosetta && neverRosetta.notice === 44 && neverRosetta.button === 0,
		"Don't show again answers its own notice with button 0 (the plug-in keeps it): "
		+ JSON.stringify(neverRosetta));
}

/* ---- files dropped on the window (shared/deskDrop.js, the adapter's Drop.host) ---- */
{
	const p = loaded(), asked = [], toasts = [];
	p.win.MMView.toast = t => toasts.push(t);
	p.win.MMView.ask = (html, btns) => asked.push({ html, btns });
	p.recv([{ type: "drop", drop: 4, items: [{ n: 0, kind: "sample", name: "kick.wav" },
		{ n: 1, kind: "sysex", name: "kits.syx" }, { n: 2, kind: "unknown", name: "a.txt" }], x: 10, y: 20 }]);
	const drops = p.sent.filter(m => /^drop/.test(m.op));
	check(drops.length === 1 && drops[0].op === "dropSyx" && drops[0].drop === 4 && drops[0].n === 1,
		"a .syx among a sample and a text file: dropSyx {drop 4, n 1} only: " + JSON.stringify(drops));
	check(toasts.length === 1 && /^The Monomachine has no samples\. Not a ROM .*: a\.txt\.$/.test(toasts[0]),
		"one toast: no samples on a Monomachine, the text file named: " + toasts.join(" | "));
	p.sent.length = 0;
	p.recv([{ type: "drop", drop: 5, items: [{ n: 0, kind: "rom", name: "mm.bin" }], x: 0, y: 0 }]);
	check(!p.sent.some(m => m.op === "dropRom") && asked.length === 1
		&& /Install <b>mm\.bin<\/b> as the firmware\?/.test(asked[0].html),
		"a ROM while the machine runs: asked first");
	asked[0].btns.find(b => b[0] === "Install")[2]();
	p.run();
	check(p.sent.some(m => m.op === "dropRom" && m.drop === 5 && m.n === 0), "Install: dropRom {drop 5, n 0}");
}

/* ---- codex review 2026-12: RECORD as the machine is in it: the light in every recording mode, the guards ("Wait until
   live recording stops") in LIVE RECORDING only ---- */
{
	const el = () => { const a = { on: {}, attr: {} }; return Object.assign(a, { classList: { toggle: (c, v) => { a.on[c] = v; } }, setAttribute: (n, v) => { a.attr[n] = v; },
		querySelector: () => null, insertAdjacentHTML() { } }); };
	const key = el(), led = el(), p = loaded({ "#rec": key, "#recled": led }), S = p.S(), toasts = [];
	p.win.MMView.toast = t => toasts.push(t);
	const record = mode => { p.recv([{ type: "telemetry", playing: mode === "live", step: 0, record: mode }]); return [led.on.on, key.attr["aria-pressed"], !!S.rec].join(); };
	check(record("grid") === "true,true,false", "GRID RECORDING: the light is on, no guard: " + record("grid"));
	check(record("live") === "true,true,true", "LIVE RECORDING: the light is on, the guards wait: " + record("live"));
	check(record("step") === "true,true,false", "STEP RECORDING: the light is on, no guard: " + record("step"));
	check(record("off") === "false,false,false", "RECORD off: the light is off: " + record("off"));
}

/* ---- codex review 2026-12: Enter on a button of the library presses that button, on a slot it loads the slot ---- */
{
	const p = loaded(), LIB = p.mockup.LIB, dlg = { hidden: true };
	const at = slot => ({ id: "", closest: q => (/:not\(\.ls\)/.test(q) ? !slot : slot && /\.ls/.test(q)) ? {} : null });
	const enter = slot => { p.sent.length = 0; const e = p.fire("keydown", { key: "Enter", code: "Enter", target: at(slot) }); p.run(); return e; };
	Object.assign(LIB, { open: "kit", sel: 7 });
	let e = enter(false);
	check(!e.prevented && !p.sent.some(m => /load/i.test(m.op)), "Enter on a button beside the kits: its click, no kit loaded: " + JSON.stringify(p.sent.map(m => m.op)));
	e = enter(true);
	check(e.prevented && p.sent.some(m => m.op === "loadKit" && m.k === 7), "Enter on a kit's slot loads it: " + JSON.stringify(p.sent.map(m => m.op)));
	Object.assign(LIB, { open: "pat", sel: 9 });
	e = enter(false);
	check(!e.prevented && !p.sent.some(m => m.op === "select"), "the pattern chooser's buttons too: " + JSON.stringify(p.sent.map(m => m.op)));
	/* the Kit list open over the chooser: its keys are its own, no pattern is chosen, moved or cleared behind it */
	const option = { id: "", closest: q => /#kpop/.test(q) ? {} : null };
	const open = (key, list) => { const kpop = { contains: () => true, querySelector: () => null, setAttribute() { } }, q = loaded({ "#dlg": { hidden: true }, "#kpop": kpop });
		kpop.hidden = !list; Object.assign(q.mockup.LIB, { open: "pat", sel: 9 }); q.sent.length = 0;
		const ev = q.fire("keydown", { key, code: key, target: option, metaKey: false, ctrlKey: false, altKey: false }); q.run();
		return JSON.stringify([q.mockup.LIB.sel, q.mockup.LIB.open, q.sent.map(m => m.op)]); };
	check(open("ArrowDown", false) !== '[9,"pat",[]]', "no list open: an arrow moves the chooser's slot: " + open("ArrowDown", false));
	for (const key of ["ArrowDown", "Enter", "Delete", "b"])
		check(open(key, true) === '[9,"pat",[]]', "the Kit list open, " + key + ": the chooser stays as it is: " + open(key, true));
}

/* ---- codex review 2026-12: a copy the machine refused is not called copied, and the copy before it stays ---- */
{
	const p = loaded(), toasts = [], M = p.mockup;
	p.win.MMView.toast = t => toasts.push(t);
	M.kitCopy(2);
	check(lastOp(p, "kitCopy").k === 2 && M.clip().from === 2 && !toasts.length, "Copy goes to the machine; the page says nothing yet: " + toasts);
	p.recv([Object.assign(result(lastOp(p, "kitCopy")), { note: "Copied K03 X" })]);
	check(M.clip().from === 2 && toasts.join() === "Copied K03 X", "taken: the machine's words: " + toasts);
	M.kitCopy(5);
	p.recv([result(lastOp(p, "kitCopy"), false, ["kit K06 is not loaded yet"])]);
	check(M.clip().from === 2 && toasts.slice(1).every(t => t === "kit K06 is not loaded yet") && toasts.length > 1, "refused: the reason, and Paste keeps the copy before: " + toasts);
	M.patCopy(3);
	check(M.clip().type === "pat", "a pattern's copy");
	p.recv([result(lastOp(p, "patCopy"), false, ["not loaded"])]);
	check(M.clip().type === "kit" && M.clip().from === 2, "refused too: the kit stays copied");
}

/* ---- a slot read from the machine while a kit is renamed: the typed name and the caret stay ---- */
{
	const inp = () => ({ value: "OLD", selectionStart: 0, selectionEnd: 3, focus() { }, select() { this.all = true; }, setSelectionRange(a, b) { this.selectionStart = a; this.selectionEnd = b; } });
	const els = { "#lsin": inp() }, p = loaded(els), LIB = p.mockup.LIB;
	let was = null;	/* the list drawn again: another input */
	els["#libpop"] = { dataset: {}, firstChild: {}, querySelectorAll: () => [], querySelector: () => null, contains: () => true, setAttribute() { }, set innerHTML(html) { was = els["#lsin"]; els["#lsin"] = inp(); } };
	Object.assign(LIB, { open: "kit", sel: 7 });
	p.mockup.startRename(7);
	check(els["#lsin"].all, "Rename: the name is selected");
	Object.assign(els["#lsin"], { value: "NEW NA", selectionStart: 6, selectionEnd: 6 });
	p.S().kits[40].name = "ARRIVED"; p.mockup.drawLib();
	const fresh = els["#lsin"];
	check(fresh !== was && fresh.value === "NEW NA" && fresh.selectionStart === 6 && !fresh.all, "another slot arrives: the typed text stays: " + fresh.value);
}

/* ---- a song read from the machine: only the Song page, which lists the songs, is drawn again ---- */
{
	let main = 0;	/* how often the page's middle is written */
	const any = new Proxy(function () { }, { get: (t, k) => k === Symbol.toPrimitive ? () => 0 : k === Symbol.iterator ? function* () { } : k === "length" ? 0 : any, apply: () => any,
		set: (t, k) => { if (k === "innerHTML") main++; return true; } });
	const p = loaded({ "#main": any }), names = [];
	const song = n => Object.assign({}, docMsg("song", 2), { slot: n, doc: Object.assign(copy(docMsg("song", 2).doc), { position: n, name: "S" + n }) });
	const draws = (ws, n) => { p.S().ws = ws; main = 0; p.recv([song(n)]); names.push(p.S().songs.names[n]); return main; };
	const seq = draws("seq", 11), page = draws("song", 12);
	check(seq === 0 && page > 0 && names.join() === "S11,S12", "a song arrives: no draw on Sequence, one on Song, its name kept: " + seq + " " + page + " " + names);
}

/* ---- "Load the edits, then save": the forced save goes only when the load was taken (the transport can start while asked) ---- */
{
	const p = loaded(), asked = [], toasts = [];
	Object.assign(p.win.MMView, { ask: (html, btns) => asked.push(btns), toast: t => toasts.push(t) });
	const ask = { type: "ask", ask: "overwriteSlot", message: "S01 was edited here", confirm: "Save the machine's song", command: { op: "saveSong", s: 0, id: 5 },
		alternatives: [{ label: "Load the edits, then save", first: [{ op: "loadSong", s: 0 }] }] };
	const press = () => { p.sent.length = 0; p.recv([ask]); asked[asked.length - 1][0][2](); p.run(); return p.sent.map(m => m.op).join(); };
	check(press() === "loadSong", "the load goes first, alone: " + p.sent.map(m => m.op));
	p.recv([result(p.sent[0], false, ["Stop first"])]);
	check(p.sent.map(m => m.op).join() === "loadSong" && toasts.join() === "Stop first", "the load refused: no save, and it says why: " + p.sent.map(m => m.op) + " " + toasts);
	press();
	p.recv([result(p.sent[0])]);
	check(p.sent.map(m => m.op).join() === "loadSong,saveSong" && p.sent[1].force === true, "the load taken: then the save: " + JSON.stringify(p.sent));
}

/* ---- a kit's document: every other pattern that plays the kit is shown again, with the kit converted once ---- */
{
	const p = loaded(), shown = [], C = p.MmConvert, toPage = C.kitToPage;
	const pat = slot => Object.assign({}, docMsg("pattern", 0), { slot, doc: Object.assign(copy(docMsg("pattern", 0).doc), { kit: 1 }) });
	p.recv([pat(100), pat(101), pat(102)]);
	let kits = 0;
	C.kitToPage = (...a) => { kits++; return toPage(...a); };
	const set = p.win.MMView.setPatternSlot;
	p.win.MMView.setPatternSlot = (n, x) => { shown.push([n, x]); set(n, x); };
	p.recv([docMsg("kit", 1)]);
	const want = JSON.stringify(plain(C.patternToPage(pat(100).doc, toPage(docMsg("kit", 1).doc, docMsg("global", fixture.machine.global.current).doc))));
	const three = shown.filter(([n]) => n >= 100);
	check(three.length === 3 && three.every(([, x]) => JSON.stringify(plain(x.data)) === want), "a kit's document: the three other patterns of that kit are shown again (" + three.length + ")");
	check(kits <= 3, "the kit is converted once for them, not once a pattern: " + kits + " conversions");
}

console.log(failures ? `mmViewTest: ${failures} failure(s)` : "mmViewTest: PASS");
process.exit(failures ? 1 : 0);
