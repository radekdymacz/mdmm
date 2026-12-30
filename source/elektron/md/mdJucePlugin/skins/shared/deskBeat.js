"use strict";
/* New beat and Duplicate (1.0, the journey review's proposals 1 and 3), both editors, by the phone version's rules:
     The next free pattern after the current one (no trig in it), and the first kit with no machine on any track, not by its
     name. New beat gets the kit as it sounds now, as a copy of its own; other sounds are chosen on the shelf (deskShelf.js):
     one of the engine's sound sets (command kitStarter; set n is the same pair on both machines), the kit of the pattern before,
     another kit of the machine, or none.
     Duplicate copies the steps too. Without a free kit it shares the kit, and says so. In CLASSIC (Machinedrum) patterns
     recall no kit: only the pattern is taken.
     Unsaved changes of the kit are saved first, so the beat it comes from keeps them.
     New beat switches at once; Duplicate, while the machine plays, at the end of the pattern. Until then the page already
     shows and edits the copy (at(), which the pages read the current pattern through), and a change of a sound goes into
     the copy's kit.
     One Undo right after it takes everything back and returns to the pattern before; so does the next one with the beat before that.
   Everything is the machine's own commands (saveKit, kitCopyTo, patCopyTo, patternKit, select), one undo step.
     Beat.connect({ kits, name (a kit name's length), loadOp, now(), pattern(p), kit(k), settled(kind, slot), settle(), mark(), say(text), changed() })
       now() -> {pat (the machine's), queued, playing, song (SONG mode), kit, edited, links (patterns recall kits), undo (steps), waiting}
       pattern(p) -> {loaded, has}   kit(k) -> {loaded, free, name}
       sets() -> [{name, kit}], the engine's sound sets (the catalogue's starters); not there: none
       clock() -> {playing, rec, step, ms}, line -> [[step, steps long, start(), end()]]: what is played to hear the chosen sounds; not there: nothing
       mark() -> the kit as it sounds now, as something to compare   settle() -> ms a dump takes to the machine after the page has its document
     Beat.partner: the page with both editors sets it, so that both machines take the same pattern: {free(p), start(copy, p), undone(), busy(), patternMode(),
     sounds(what), chosen(), hear(late), sets()}: what is chosen for the new beat (as in pick) is chosen for the other machine's too, and chosen() says that both have it
   Plain DOM, ES2020. */
const Beat = (() => {
	const PATTERNS = 128, two = n => String(n).padStart(2, "0"), sleep = ms => new Promise(r => setTimeout(r, ms));
	let host = null, busy = false, last = null, before = [], wait = null, partner = null, again = 0, next = null;
	const patName = p => "ABCDEFGH"[p >> 4] + two((p & 15) + 1);

	/* ----- pure: which pattern, which kit, which name ----- */
	function nextFree(from, pattern, also) {
		for (let i = 1; i < PATTERNS; i++) { const p = (from + i) % PATTERNS, d = pattern(p); if (d.loaded && !d.has && (!also || also(p))) return p; }
		return null;
	}
	function freeKit(count, kit) { for (let k = 0; k < count; k++) { const d = kit(k); if (d.loaded && d.free) return k; } return null; }
	/* "E06 CLUBBING": the pattern before the kit's own name, without the pattern of the beat it came from */
	function kitNameFor(p, name, max) { return `${patName(p)} ${String(name || "").replace(/^[A-H](0[1-9]|1[0-6])( |$)/, "")}`.trim().slice(0, max).trimEnd(); }

	/* ----- the machine ----- */
	const send = (op, args) => new Promise(r => Bridge.send(Object.assign({ op }, args), { onResult: r }));
	const until = async (test, ms) => { const end = Date.now() + ms; while (!test()) { if (Date.now() > end) return false; await sleep(20); } return true; };
	async function all(list) { for (const [op, args] of list) { const r = await send(op, args); if (!r.ok) { host.say((r.errors || [])[0] || "The machine did not take it."); return false; } } return true; }
	/* the first seconds after the start: what is free is known when every slot was read (a real machine takes minutes: then
	   what is known so far decides) */
	async function read() {
		const done = () => Array.from({ length: PATTERNS }, (_, p) => p).every(p => host.pattern(p).loaded) && Array.from({ length: host.kits }, (_, k) => k).every(k => host.kit(k).loaded);
		if (done()) return;
		host.say("READING THE KITS"); await until(done, 15000);
	}
	/* the pattern the page shows and edits while p plays: the copy that waits for the pattern's end */
	const at = p => wait && wait.from === p ? wait.to : p;

	/* a song that is on picks the patterns itself: off first, on both machines */
	async function patternMode(alone) {
		if (!alone && partner?.patternMode && !await partner.patternMode()) return false;
		if (!host.now().song) return true;
		const r = await send("seqMode", { song: false });
		if (r.ok && await until(() => !host.now().song, 3000)) return true;
		host.say("SONG MODE IS ON: NO NEW PATTERN"); return false;
	}

	async function start(copy, to, alone) {
		if (!host || busy) return null;
		busy = true;
		try { await read(); if (!await patternMode(alone)) return null; } finally { busy = false; }
		const n = host.now();
		if (to == null) to = nextFree(n.pat, host.pattern, !alone && partner ? partner.free : null);
		if (to == null) { host.say("NO FREE PATTERN LEFT"); return null; }
		busy = true;
		const g = Bridge.gesture(), from = n.pat, k = n.links ? freeKit(host.kits, host.kit) : null, name = host.kit(n.kit).name;
		if (!alone && partner) partner.start(copy, to);
		try {
			const list = [];
			if (n.links && n.edited) list.push(["saveKit", { g }]);
			if (k != null) list.push(["kitCopyTo", { from: n.kit, to: k, g, name: kitNameFor(to, name, host.name) }]);
			if (copy) list.push(["patCopyTo", { from, to, g }]);
			if (n.links) list.push(["patternKit", { p: to, v: k != null ? k : n.kit, g }]);
			if (!await all(list)) return null;
			/* a dump goes to the machine behind its command: not before it is there */
			await until(() => host.settled("pattern", to) && (k == null || host.settled("kit", k)), 2000);
			await sleep(host.settle());
			if (list.some(([op]) => op !== "saveKit")) await until(() => host.now().undo > n.undo, 600);	/* the count comes a little later */
			if (last) before.push(last);
			last = { from, to, k, links: n.links, source: n.kit, copy, name: kitNameFor(to, name, host.name), undo: host.now().undo, g };
			if (host.now().waiting) { host.say(`${patName(to)} WAITS FOR SYSEX RECV`); return last; }
			if (copy && n.playing) { wait = { from, to, k, since: Date.now() }; host.changed(); }
			const r = await send("select", { p: to, now: !copy });
			if (!r.ok) { wait = null; host.changed(); host.say((r.errors || [])[0] || "The machine did not switch."); return last; }
			host.say(copy ? `${patName(to)} IS A COPY OF ${patName(from)}` : `NEW BEAT ${patName(to)}`);
			if (n.links && k == null) setTimeout(() => host.say(`NO FREE KIT: ${patName(to)} SHARES K${two(n.kit + 1)}`), 1800);
			if (copy && n.playing) landed(last);
			if (k != null) arrive(last);
			return last;
		} finally { busy = false; }
	}
	/* a slow machine: the pattern was there before its kit */
	async function arrive(b) {
		if (!await until(() => host.now().pat === b.to || last !== b, 60000) || last !== b) return;
		for (let i = 0; i < 3; i++) {
			await sleep(400);
			const n = host.now(); if (last !== b || b.chosen != null || n.pat !== b.to || n.kit === b.k && host.kit(b.k).name === b.name) return;
			await send(host.loadOp, { k: b.k, force: true });
		}
	}
	/* a switch asked for in the last moment before the pattern's end can fall back to the pattern before, with nothing queued: asked again */
	async function landed(b) {
		if (!await until(() => host.now().pat === b.to || last !== b, 60000) || last !== b) return;
		if (!await until(() => host.now().pat === b.from || last !== b, 700) || last !== b || host.now().queued != null) return;
		wait = { from: b.from, to: b.to, k: b.k, since: Date.now() }; host.changed();
		await send("select", { p: b.to, now: false });
	}
	/* the page says that the machine's documents changed */
	function follow() {
		if (!wait) return;
		const n = host.now();
		if (n.pat !== wait.from || !n.playing && n.queued == null && Date.now() - wait.since > 500 || n.queued != null && n.queued !== wait.to) { wait = null; clearTimeout(again); again = 0; host.changed(); return; }
		/* a sound turned while the copy waits: it is the copy's */
		if (wait.k == null || !n.edited) return;
		const mark = host.mark();
		if (mark === wait.mark) return;	/* the copy has it */
		wait.mark = mark; clearTimeout(again);
		again = setTimeout(async () => {
			again = 0; const w = wait; if (!w || !host.now().edited) return;
			const g = Bridge.gesture(), name = kitNameFor(w.to, host.kit(host.now().kit).name, host.name);
			await send("kitCopyTo", { from: host.now().kit, to: w.k, g, force: true, name });
		}, 120);
	}

	/* ----- its sounds, chosen on the shelf right after New beat ----- */
	/* the beat whose sounds can be chosen: the last one made, while it is the one that plays */
	const fresh = () => { const b = last; return host && b && !b.copy && b.k != null && host.now().pat === b.to ? b : null; };
	const sets = () => host && host.sets && host.sets() || [];
	/* what: a set's number, "same", "surprise" or "empty" */
	function pick(what, alone) { const b = fresh(); return !b ? false : what === "surprise" ? surprise(undefined, alone) : sounds(what === "same" ? b.source : what === "empty" ? null : { set: what }, alone); }
	/* from: a kit's slot; {set}: a sound set; null: no machine on any track */
	async function sounds(from, alone) {
		const b = fresh(), set = from && typeof from === "object" ? from.set : null; if (!b || set != null && !sets()[set]) return false;
		const what = from == null ? "empty" : set != null ? set : from === b.source ? "same" : "surprise";
		b.chosen = what; b.kit = what === "surprise" ? from : null; host.changed();
		if (busy) { next = { b, from, alone }; return true; }	/* the last one clicked, once the one before is there */
		busy = true; quiet(); let done = false;
		const other = !alone && partner?.sounds ? partner.sounds(what) : null;
		try {
			const g = Bridge.gesture(), name = from == null ? "" : set != null ? sets()[set].name.toUpperCase() : host.kit(from).name, own = kitNameFor(b.to, name, host.name), to = { g, force: true, name: own };
			const ok = await all([set != null ? ["kitStarter", { k: b.k, set, ...to }] : from == null ? ["kitClear", { k: b.k, ...to }] : ["kitCopyTo", { from, to: b.k, ...to }]]);
			if (!ok) return false;
			/* the machine loads the copy, with its own name, a moment later. All of it is done to the stored kit: a change of the one that
			   plays would stay after an Undo */
			const now = () => host.kit(b.k).name.trim();
			if (!await until(() => now() === own && !host.now().edited, 2500)) { await send(host.loadOp, { k: b.k, force: true }); await until(() => now() === own, 2500); }
			await sleep(60);
			if (host.now().edited) for (let i = 0; i < 3; i++) { await until(() => now() === own, 800); await sleep(80); await send("saveKit", {}); if (await until(() => !host.now().edited && now() === own, 1000)) break; }
			host.changed();
			done = true;
			return true;
		} finally {
			if (other) { await other; await partner?.chosen?.(); }
			busy = false; const n = next; next = null;
			if (n && n.b === fresh()) sounds(n.from, n.alone); else if (done && !alone && what !== "empty") hear();
		}
	}
	/* a bar of the chosen sounds: at once when nothing plays, from the next beat on while the new beat plays and is still empty.
	   With a partner both machines start in the same moment (late: ms from now, given by the other one) */
	const timers = [], on = new Map();
	function quiet() { for (const t of timers.splice(0)) clearTimeout(t); for (const off of [...on.values()]) off(); }
	function hear(late) {
		quiet();
		const b = fresh(), c = b && host.clock && host.clock(); if (!c || c.rec || c.playing && host.pattern(b.to).has) return;	/* a recording would take it in */
		const ok = () => { const x = host.clock(); return fresh() === b && !x.rec && x.playing === c.playing && !(x.playing && host.pattern(b.to).has); };
		const go = late => { for (const [n, len, start, end] of host.line) timers.push(setTimeout(() => {
			if (!ok()) return;
			const off = () => { if (on.get(n) !== off) return; on.delete(n); end(); };
			start(); on.set(n, off); timers.push(setTimeout(off, len * c.ms));
		}, late + n * c.ms)); };
		if (late != null) { go(late); return; }
		const first = late => { partner?.hear?.(late); go(late); };
		if (!c.playing) { first(60); return; }
		const beat = was => { const s = host.clock().step; if (!ok()) return; if (s !== was && s % 4 === 0) first(0); else timers.push(setTimeout(beat, 8, s)); };
		beat(c.step);
	}
	/* Surprise me: another kit of the machine */
	function surprise(random = Math.random, alone = false) {
		const b = fresh(); if (!b) return false;
		const list = Array.from({ length: host.kits }, (_, k) => k).filter(k => { const d = host.kit(k); return k !== b.k && k !== b.source && k !== b.kit && d.loaded && !d.free; });
		return list.length ? sounds(list[Math.floor(random() * list.length)], alone) : false;
	}

	/* ----- Undo: true when it was New beat's or Duplicate's (the page then sends no undo of its own) ----- */
	function undo(alone) {
		if (busy || !alone && partner?.busy?.()) { if (!alone) host.say("ONE MOMENT: THE BEAT IS STILL BEING MADE"); return true; }	/* the machine's own undo would take back half of it */
		if (!host) return false;
		while (last && last.undo > host.now().undo) last = before.pop() || null;	/* taken back in another way */
		const b = last; if (!b || host.now().undo !== b.undo) return false;
		last = before.pop() || null; busy = true;	/* the beat before it can be taken back too */
		if (!alone && partner) partner.undone();
		(async () => {
			try {
				const n = host.now();
				wait = null; host.changed();
				if (n.pat === b.to || n.queued === b.to) {
					await send("select", { p: b.from, now: n.pat === b.to, force: true });
					await until(() => { const m = host.now(); return m.pat === b.from && m.queued !== b.to; }, 4000);
				}
				const r = await send("undo", {});
				host.say(r.ok ? `${patName(b.to)} IS GONE. BACK IN ${patName(b.from)}` : (r.errors || [])[0] || "The machine did not take it.");
			} finally { busy = false; host.changed(); }
		})();
		return true;
	}

	/* for a partner: is the pattern free here, and a word on this page */
	const free = p => { const d = host && host.pattern(p); return !!d && d.loaded && !d.has; };

	return { connect(h) { host = h; }, free, say: t => host.say(t), patternMode: () => patternMode(true), start, newBeat: () => start(false), duplicate: () => start(true), sets, pick, hear, sounds, surprise, fresh, undo, at, follow,
		get waiting() { return wait ? wait.to : null; }, get busy() { return busy; }, get on() { return !!host; }, set partner(p) { partner = p; }, get partner() { return partner; }, nextFree, freeKit, kitNameFor, patName };
})();
if (typeof module !== "undefined") module.exports = { Beat };
