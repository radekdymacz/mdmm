"use strict";
/* New beat and Duplicate (deskBeat.js, both editors): the rules (which pattern, which kit, which name), then the flow against
   a small machine of its own: what is sent, in which order, as one undo step; what the page shows while the copy waits; Undo;
   no free kit; CLASSIC; the partner of the page with both editors. On the real pages: the journeys *-beat-*.
     node deskBeatTest.js */
let failures = 0;
const check = (ok, what) => { console.log((ok ? "  ok   " : "  FAIL ") + what); if (!ok) failures++; };
const { Beat } = require("./deskBeat.js");
const sleep = ms => new Promise(r => setTimeout(r, ms));

/* ----- the rules ----- */
const pats = has => p => ({ loaded: true, has: has.includes(p) });
check(Beat.nextFree(0, pats([0, 1, 2])) === 3, "the next free pattern after the current one");
check(Beat.nextFree(126, pats([126, 127, 0])) === 1, "after H16 it goes on at A01");
check(Beat.nextFree(0, pats([0]), p => p !== 1) === 2, "both machines: free on the other one as well");
check(Beat.nextFree(5, () => ({ loaded: true, has: true })) === null, "none free: null");
check(Beat.nextFree(0, p => ({ loaded: p > 2, has: false })) === 3, "a pattern not read yet is not taken");
check(Beat.freeKit(4, k => ({ loaded: true, free: k === 2 })) === 2 && Beat.freeKit(4, () => ({ loaded: true, free: false })) === null, "the first kit without machines, or none");
check(Beat.kitNameFor(69, "CLUBBING", 16) === "E06 CLUBBING" && Beat.kitNameFor(69, "E05 CLUBBING", 16) === "E06 CLUBBING", "the copy's name says its pattern, once");
check(Beat.kitNameFor(3, "OWN SAWS", 11) === "A04 OWN SAW" && Beat.kitNameFor(3, "", 11) === "A04", "cut to the machine's length");

/* ----- a machine of 128 patterns and 8 kits ----- */
function machine(o = {}) {
	const m = { pat: 0, queued: null, playing: false, edited: false, links: true, undo: 0, sent: [], said: [], kits: [["CLUB"], ["TWO"], null, null, null, null, null, null], pats: {}, last: null, steps: [], ...o };
	m.pats[0] = { kit: 0, n: 4 }; m.kit = 0; m.work = "CLUB";
	const load = k => { m.kit = k; m.work = m.kits[k] ? m.kits[k][0] : ""; m.edited = false; }, go = p => { m.pat = p; m.queued = null; if (m.links && m.pats[p]) load(m.pats[p].kit); };
	m.end = () => { if (m.queued != null) go(m.queued); Beat.follow(); };
	m.ops = {
		saveKit: () => { m.kits[m.kit] = [m.work]; m.edited = false; }, kitCopyTo: a => { m.kits[a.to] = [a.name ?? (a.from === m.kit ? m.work : m.kits[a.from][0])]; if (a.to === m.kit) load(a.to); }, kitRename: a => { m.kits[a.k] = [a.name]; },
		kitStarter: a => { m.kits[a.k] = [a.name]; if (a.k === m.kit) load(a.k); }, kitClear: a => { m.kits[a.k] = a.name ? [a.name] : null; if (a.k === m.kit) load(a.k); }, kitName: a => { m.work = a.name; m.edited = true; }, patCopyTo: a => { m.pats[a.to] = { ...m.pats[a.from] }; },
		patternKit: a => { m.pats[a.p] = { n: 0, ...m.pats[a.p], kit: a.v }; }, select: a => { if (a.now || !m.playing) go(a.p); else m.queued = a.p; }, kitLoad: a => load(a.k),
		undo: () => { const s = m.steps.pop(); if (s) { m.kits = s.kits; m.pats = s.pats; m.undo--; } }
	};
	global.Bridge = { n: 0, gesture() { return ++this.n; }, send(a, opt) {
		m.sent.push(a);
		if (!["undo", "select", "saveKit", "kitLoad"].includes(a.op)) { if (a.g == null || a.g !== m.last) { m.steps.push({ kits: [...m.kits], pats: JSON.parse(JSON.stringify(m.pats)) }); m.undo++; } m.last = a.g; }
		m.ops[a.op](a); setTimeout(() => opt.onResult({ ok: true, errors: [] }), 0);
	} };
	Beat.connect({ sets: () => [{ name: "Club", kit: "TRX" }, { name: "Dark", kit: "LOW" }], kits: 8, name: 16, loadOp: "kitLoad", now: () => ({ pat: m.pat, queued: m.queued, playing: m.playing, song: m.song, kit: m.kit, edited: m.edited, links: m.links, undo: m.undo, take: m.take ?? null, own: true, waiting: 0 }),
		pattern: p => ({ loaded: true, has: !!m.pats[p]?.n }), kit: k => ({ loaded: true, free: k !== m.kit && !m.kits[k], name: k === m.kit ? m.work : m.kits[k]?.[0] || "" }),
		settled: () => true, settle: () => 0, mark: () => m.work, say: t => m.said.push(t), changed() {} });
	return m;
}
const ops = m => m.sent.map(a => a.op).join(" ");

(async () => {
	let m = machine(), b = await Beat.newBeat();
	check(ops(m) === "kitCopyTo patternKit select" && m.undo === 1, "New beat: " + ops(m) + ", one undo step");
	check(m.pat === 1 && m.kit === 2 && m.work === "A02 CLUB" && !m.pats[1].n, "it plays the empty A02 with a copy of the kit");
	check(Beat.fresh() === b, "its sounds can be chosen");
	await Beat.sounds(1);
	check(m.kit === 2 && m.work === "A02 TWO" && !m.edited && m.kits[1][0] === "TWO", "other sounds: a copy as well, saved");
	check(!/kitName|kitRename|saveKit/.test(ops(m)), "the copy brings its name: a name sent after it could land late and leave the kit edited");
	await Beat.sounds(null);
	check(m.work === "A02" && !m.edited && !/kitName/.test(ops(m)), "no sounds: an empty kit, named without a change of the kit that plays");
	await Beat.pick(1);
	check(m.work === "A02 DARK" && !m.edited && m.sent.some(a => a.op === "kitStarter" && a.set === 1) && b.chosen === 1, "a sound set, under its own name");
	check(await Beat.pick(7) === false, "a set that is not there: nothing");
	const one = Beat.sounds(0), two = Beat.sounds(1); await one; await two; for (let i = 0; i < 100 && Beat.busy; i++) await sleep(20);
	check(m.work === "A02 TWO", "a sound clicked while the one before loads: the last one clicked wins");

	m = machine(); await Beat.newBeat(); await Beat.sounds(1); await Beat.sounds(null); const plain = [];
	for (let i = 0; i < 4 && m.undo; i++) { if (!Beat.undo()) { plain.push(1); m.ops.undo(); } await sleep(150); }
	check(plain.length > 0, "Undo takes the chosen sounds back first"); check(m.pat === 0 && m.undo === 0 && m.sent.some(a => a.op === "select" && a.p === 0), "then the new beat, back in the pattern before");

	m = machine({ edited: true }); await Beat.newBeat();
	check(ops(m).startsWith("saveKit kitCopyTo"), "an edited kit is saved before it is left");
	check(Beat.undo() === true, "Undo right after it is Beat's"); await sleep(200);
	check(m.pat === 0 && m.kit === 0 && !m.pats[1] && !m.kits[2], "one Undo: back in A01, the pattern and the kit are empty again");
	check(Beat.undo() === false, "the next Undo is the page's");

	m = machine({ playing: true }); await Beat.duplicate();
	check(ops(m) === "kitCopyTo patCopyTo patternKit select" && m.undo === 1 && m.sent[3].now === false, "Duplicate while it plays: " + ops(m) + ", at the pattern's end");
	check(m.pat === 0 && Beat.at(0) === 1 && Beat.waiting === 1 && Beat.at(7) === 7, "until then the page shows the copy");
	m.work = "TURNED"; m.edited = true; Beat.follow(); await sleep(200); const n = m.sent.length; Beat.follow(); await sleep(200);
	check(m.kits[2][0] === "A02 TURNED" && m.sent.length === n, "a sound turned meanwhile goes into the copy's kit, once");
	m.end();
	check(m.pat === 1 && Beat.waiting === null && m.pats[1].n === 4 && m.kit === 2, "the copy plays with its own kit");

	m = machine({ playing: true }); await Beat.duplicate(); m.end(); await sleep(40); m.pat = 0; m.queued = null; await sleep(120);
	check(m.queued === 1 && Beat.waiting === 1, "a switch the machine dropped is asked for again");
	m.end(); await sleep(800);

	m = machine(); m.kits = m.kits.map((k, i) => k || ["K" + i]); await Beat.newBeat();
	check(ops(m) === "patternKit select" && m.pats[1].kit === 0 && m.kit === 0, "no free kit: it shares the kit"); await sleep(1900);
	check(m.said.some(t => /NO FREE KIT: A02 SHARES K01/.test(t)), "and says so");
	m = machine({ links: false }); await Beat.newBeat();
	check(ops(m) === "select", "CLASSIC, where patterns recall no kit: only the pattern");

	m = machine(); const heard = [];
	m = machine({ song: true }); m.ops.seqMode = a => { m.song = a.song; };
	await Beat.newBeat(); check(m.sent[0].op === "seqMode" && m.sent[0].song === false && m.pat === 1, "SONG mode: PATTERN mode first, then the new beat");

	Beat.partner = { free: p => p !== 1, start: (c, p) => heard.push([c, p]), undone: () => heard.push("undo") };
	await Beat.duplicate(); check(m.pat === 2 && heard[0]?.[0] === true && heard[0]?.[1] === 2, "with a partner: free on both, and the partner takes the same pattern");
	m = machine(); const said = []; Object.assign(Beat.partner, { free: () => true, sounds: w => { said.push(w); return Promise.resolve(true); }, chosen: () => { said.push("both"); } });
	await Beat.newBeat(); await Beat.pick(0); await Beat.pick("empty"); await Beat.pick("same"); await Beat.pick("surprise"); await Beat.sounds(null, true);
	check(said.join() === "0,both,empty,both,same,both,surprise,both", "the partner gets the same choice of sounds: " + said); heard.length = 1;
	Beat.undo(); await sleep(150); while (m.undo && !Beat.undo()) m.ops.undo(); check(heard[1] === "undo", "its Undo as well"); await sleep(200); Beat.partner = null;
	/* another project starts: a step in it with the same number is not the beat's */
	const news = (undoCount, redoCount) => Beat.counted({ type: "machine", doc: { history: { undoCount, redoCount } } });
	m = machine(); await Beat.newBeat(); news(1, 0); const mine = Beat.fresh(); news(0, 0); check(mine && !Beat.fresh() && !Beat.undo(), "a new project: Undo there knows nothing of the beat before it");
	m = machine(); await Beat.newBeat(); news(1, 0); news(0, 1); news(1, 0); check(!!Beat.fresh(), "undone and done again: it still does");
	/* a take that is recorded: Undo stays inside it, so it is the machine's own */
	m = machine(); await Beat.newBeat(); m.take = 0; check(!Beat.undo() && !Beat.redo(), "while a take is recorded: the machine's own Undo and Redo");
	m.take = null; global.DeskClick = { counting: () => true }; m.said.length = 0; check(Beat.undo() && m.pat === 1 && m.said.join() === "NOTHING MORE IN THIS TAKE" && Beat.redo(), "in the count-in: nothing in the take yet"); delete global.DeskClick;
	Beat.partner = { free: () => true, start() {}, undone() {}, taking: () => true }; m.said.length = 0; check(Beat.undo() && m.said.join() === "STOP RECORDING, THEN UNDO" && !!Beat.fresh(), "the other machine records: the beat stays on both"); Beat.partner = null;
	if (failures) { console.log(`${failures} FAILED`); process.exit(1); }
	console.log("deskBeatTest: all passed");
})();
