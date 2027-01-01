"use strict";
/* The phone version: whole beats on both machines at once. A new beat with a kit of its own (from the sound sets the engine
   starts with, desk command kitStarter), a copy of a beat with a copy of its sounds, and one Undo that takes either back on
   both. A machine that is not in sync gets it alone. */
const Beats = {
	SHORT: { Analogue: "ANALOG", Physical: "PHYS" },	/* a Monomachine kit's name has 11 letters */
	/* the kits' names say which beat they belong to: "E01 CLUB" */
	kitName(i, p, name) { return `${patName(p)} ${(this.SHORT[name] || name || "").replace(/^[A-H]\d\d /, "").replace(/[^ -~]/g, "").trim().toUpperCase()}`.trim().slice(0, i ? 11 : 16).trim(); },
	get who() { return Sync.both ? [0, 1] : [U.mach]; },
	/* the kits and patterns are all read some seconds after the start */
	async read(who) {
		const all = i => Object.keys(models[i].d.patterns).length >= 128 && Object.keys(models[i].d.kits).length >= (i ? 128 : 64);
		for (let n = 0; n < 300 && !who.every(all); n++) { if (!n) say("READING THE PATTERNS", true); await new Promise(r => setTimeout(r, 100)); }
		return who.every(all);
	},
	/* empty, and not a place that a song already plays: what is made in it would come up there too */
	freePattern(who, from) {
		const sung = new Set(who.flatMap(i => Object.keys(models[i].d.songs).flatMap(n => (Song.rows(i, +n) || []).filter(r => r.kind === "pattern").map(r => r.pattern))));
		return Array.from({ length: 127 }, (_, i) => (from + 1 + i) % 128).find(p => !sung.has(p) && who.every(i => models[i].empty(p) && models[i].queued !== p)) ?? null;
	},
	/* the first kit with no machine in it that no beat uses; its name doesn't count (free kits have odd ones). A beat is one on both
	   machines: steps on the other one alone keep this one's kit too */
	freeKit(i) {
		const d = models[i], used = new Set([d.kit]);
		for (let p = 0; p < 128; p++) if (models.some(x => (x === d || x.pattern(p)) && !x.empty(p))) used.add(d.kitOf(p));
		for (let k = 0; k < (d.mm ? 128 : 64); k++) if (!used.has(k) && d.kitEmpty(k)) return k;
		return null;
	},
	/* ---- one Undo for what was done on both: steps = {name, from, who, marks: [undo steps each machine had right after it]} ---- */
	steps: [],
	/* kits: the ones that played before */
	done(name, from, p, who, gs, kits) { this.steps.push({ name, from, p, who, gs, kits, marks: who.map(Undos) }); { const s = this.steps[this.steps.length - 1]; queueMicrotask(() => Past.beat(s)); } if (p !== from) Take.anew(who); if (this.steps.length > 30) this.steps.shift(); },
	/* the same step grew (another sound set for the new beat) */
	grew() { const s = this.steps[this.steps.length - 1]; if (s) { s.marks = s.who.map(Undos); if (s.p !== s.from) Take.anew(s.who); } },
	/* m: the machine with the newest step. true: Undo was one of these and is taken care of */
	undo(m) {
		if (this.backing) { this.more++; return true; }	/* the one before is still at work: this one comes after it */
		while (this.steps.length && this.steps[this.steps.length - 1].who.some((i, j) => Undos(i) < this.steps[this.steps.length - 1].marks[j])) this.steps.pop();	/* undone in another way */
		const s = this.steps[this.steps.length - 1], at = s ? s.who.indexOf(m) : -1;
		/* what went only into the other machine from here is this Undo's too, until something else is done here */
		const there = s && at < 0 && s.here && Undos(m) === s.here[m];
		if (!there && (at < 0 || Undos(m) !== s.marks[at])) return false;
		const late = s.who.find((i, j) => Undos(i) > s.marks[j]);
		if (late != null) { say(`UNDO THE ${NAMES[late].toUpperCase()}'S CHANGES FIRST`); return true; }
		this.steps.pop();
		this.backing = true; this.more = 0;
		this.back(s).finally(() => { this.backing = false; const n = this.more; this.more = 0; for (let i = 0; i < n; i++) Acts.undo(); });
		return true;
	},
	/* the step that Undo took back last, once more on both */
	gone: [],
	redo(m) {
		const s = this.gone[this.gone.length - 1];
		if (this.backing) return true;
		if (!s || !s.who.includes(m) && !(s.here && Undos(m) === s.here[m])) return false;
		if (!s.who.every((i, j) => Undos(i) === s.marks[j] - 1 && models[i].canRedo)) { if (Undos(m) === s.marks[s.who.indexOf(m)] - 1) this.gone.pop(); return false; }
		this.gone.pop(); this.backing = true; this.more = 0;
		(async () => {
			await Song.to(s, 1);
			for (const i of s.who) machines[i].again = 1;
			const r = await Promise.all(s.who.map(i => machines[i].send({ op: "redo" })));
			if (!r.every(x => x.ok)) return;
			this.steps.push(s); await this.counted(s, 0);
			if (s.plain) { paint(); say(`AGAIN: ${s.name}`); return; }
			const k = s.who.map(i => models[i].kitOf(s.p));
			await this.landed(s.who, s.p, k);
			this.bank(-1);
			if (await Sync.pattern(s.p, true, s.name !== "COPY")) await this.arrive(s.who, s.p, k);
			paint(); say(`${s.name} AGAIN: ${patName(s.p)}`);
		})().finally(() => { this.backing = false; });
		return true;
	},
	/* the machines say how many steps they have a moment after they took one back */
	async counted(s, less) { for (let n = 0; n < 40 && !s.who.every((i, j) => Undos(i) === s.marks[j] - less); n++) await new Promise(r => setTimeout(r, 25)); },
	bank(b) { for (const s of U.ms) s.bank = b; },
	async back(s) {
		if (s.plain) { const r = await Promise.all(s.who.map(i => machines[i].send({ op: "undo" }))); await this.counted(s, 1); await Song.to(s, 0); paint(); if (r.every(x => x.ok)) { this.gone.push(s); say(`UNDONE: ${s.name}`); } return; }	/* a row of the song, on both */
		const ds = s.who.map(i => models[i]);
		if (U.sheet === "beat") Acts.close();
		if (ds.some(d => d.now !== s.from || d.queued >= 0)) {
			this.lead(null);
			/* off the pattern first, then its kit and steps go: the kit that plays is never emptied */
			await Sync.pattern(s.from, true, ds.some(d => d.now !== s.from));
			for (let n = 0; n < 60 && !ds.every(d => d.now === s.from && d.queued < 0); n++) await new Promise(r => setTimeout(r, 50));
		}
		/* with extended patterns off a pattern brings no kit: the one from before again, the new beat's is empty in a moment */
		await Promise.all(s.who.map((i, j) => s.kits && s.kits[j] !== models[i].kit && models[i].kitOf(s.p) === models[i].kit ? machines[i].send(i ? { op: "loadKit", k: s.kits[j], force: true } : { op: "kitLoad", k: s.kits[j], force: true }) : null));
		const r = await Promise.all(s.who.map(i => machines[i].send({ op: "undo" })));
		await this.counted(s, 1); await Song.to(s, 0);
		this.bank(-1); paint();
		if (r.every(x => x.ok)) this.gone.push(s);
		if (r.every(x => x.ok)) say(`${s.name} UNDONE. BACK TO ${patName(s.from)}`);
	},
	/* ---- a new beat ---- */
	now: null,	/* the one the sheet is about: {p, from, who, g: [], k: [], fromKit: [], set, mix} */
	last: 0,	/* the set the next one starts with */
	sets(i) { const c = models[i].d.catalogue; return c && c.starters || []; },
	get names() { return this.sets(U.mach).map((s, n) => ({ ...s, both: [0, 1].map(i => this.sets(i)[n]) })); },
	/* a song that is on picks the patterns itself: off, on both, as tapping a pattern needs it */
	async noSong() {
		const l = (U.sync ? [0, 1] : [U.mach]).filter(i => models[i].songMode);
		if (!l.length) return true;
		await Promise.all(l.map(i => machines[i].send({ op: "seqMode", song: false })));
		for (let n = 0; n < 60 && l.some(i => models[i].songMode); n++) await new Promise(r => setTimeout(r, 50));
		if (!l.some(i => models[i].songMode)) { await Sync.unchain(l); return true; }
		say("SONG MODE IS ON. TURN IT OFF FIRST"); return false;
	},
	/* part: {name, add(p, who, g), text(p), songs}: it also becomes a row of the song, in the same undo step (Song.fresh, Song.part) */
	async fresh(part) {
		if (this.busy) return;
		this.busy = true;
		try {
			if (!await this.noSong()) return;
			const who = this.who, from = D().now;
			if (!await this.read(who)) { say("STILL READING. TRY AGAIN"); return; }
			const p = this.freePattern(who, from);
			if (p == null) { say("NO EMPTY PATTERN LEFT"); return; }
			const pick = { p, at: performance.now(), hold: true }, ds = who.map(i => models[i]);
			this.lead(null);
			ds.forEach(d => { d.picked = pick; }); paint();
			const k = who.map(i => this.freeKit(i)), g = who.map(i => machines[i].gesture()), fromKit = ds.map(d => d.kit), poor = who.filter((_, j) => k[j] == null);
			/* the beat it comes from keeps its sounds: its kit is left as it is heard */
			await Promise.all(who.map((i, j) => ds[j].edited ? machines[i].send({ op: "saveKit" }) : null));
			who.forEach((i, j) => Tracks.forget(i, k[j]));
			this.now = { p, from, who, g, k, fromKit, set: -1 };
			const set = this.names.length ? Math.min(this.last, this.names.length - 1) : -1;
			const ok = await Promise.all(who.map(async (i, j) => {
				const m = machines[i];
				if (k[j] == null) return (await m.send({ op: "patternKit", p, v: fromKit[j], g: g[j] })).ok;	/* no kit left: it shares the sounds */
				const r = await this.sound(j, set);
				return r.ok && (await m.send({ op: "patternKit", p, v: k[j], g: g[j] })).ok;
			}));
			if (part && ok.every(Boolean)) ok.push(await part.add(p, who, g));
			this.now.set = set;
			if (!ok.every(Boolean)) { ds.forEach(d => { d.picked = null; }); this.now = null; return; }
			this.done(part ? part.name : "NEW BEAT", from, p, who, g, fromKit);
			if (part && part.songs) this.steps[this.steps.length - 1].songs = part.songs;
			await this.landed(who, p, k);
			/* while something plays it starts now: steps tapped before the old pattern ends would go into that one */
			const there = await Sync.pattern(p, true, true);
			ds.forEach(d => { if (d.picked === pick) d.picked = null; });
			if (!there) return;
			await this.arrive(who, p, k);
			if (D().now !== p) return;
			U.top = "seq"; Tracks.settle(); go("", { view: "steps", at: -1, note: null, hold: -1, bank: p >> 4, bar: 0 });
			if (set >= 0) { U.sheet = "beat"; paint(); this.hear(); }
			say(poor.length ? `${patName(p)} SHARES ${patName(from)}'S SOUNDS: NO FREE KIT` : part ? part.text(p) : `NEW BEAT IN ${patName(p)}`);
		} finally { this.busy = false; }
	},
	/* the kit and the pattern are in the machines: one that takes an edit still takes no key */
	async landed(who, p, k) { for (let n = 0; n < 60 && who.some((i, j) => machines[i].unsent.has("kit:" + k[j]) || machines[i].unsent.has("pattern:" + p)); n++) await new Promise(r => setTimeout(r, 25)); },
	/* the pattern plays, with its kit: a machine in CLASSIC mode, or a slow phone, needs the kit loaded by itself */
	async arrive(who, p, k) {
		const none = (d, x) => !!x && x.tracks.every(t => d.mm ? t.machine === 1 : !t.model), hollow = (d, k) => none(d, d.K) && !d.kitEmpty(k);	/* loaded before its sounds were in the slot */
		for (let n = 0; n < 80; n++) {
			const late = who.filter((i, j) => models[i].now !== p || k[j] != null && (models[i].kit !== k[j] || !models[i].K || hollow(models[i], k[j])));
			if (!late.length) return;
			if (n && n % 20 === 0) for (const i of late) { const j = who.indexOf(i); if (models[i].now === p) machines[i].send(i ? { op: "loadKit", k: k[j] } : { op: "kitLoad", k: k[j] }); }
			await new Promise(r => setTimeout(r, 50));
		}
	},
	/* the sounds of the beat in the sheet: a set's number, "same" or "empty". All in the new beat's one undo step */
	sound(j, what) {
		const b = this.now, i = b.who[j], m = machines[i], c = { k: b.k[j], g: b.g[j], force: true };
		if (what === "same" || what === -1) return m.send({ op: "kitCopyTo", from: b.fromKit[j], to: b.k[j], g: b.g[j], force: true, name: this.kitName(i, b.p, this.title(i, b.fromKit[j])) });
		if (what === "empty") return m.send({ op: "kitClear", ...c, name: patName(b.p) });
		return m.send({ op: "kitStarter", ...c, set: what, name: this.kitName(i, b.p, this.sets(i)[what].name) });
	},
	title(i, k) { const x = models[i].d.kits[k]; return x ? x.name : ""; },
	async choose(v) {
		const b = this.now, n = this.names.length;
		if (!b || b.k.every(k => k == null)) return;
		this.quiet();
		let what = /^\d+$/.test(v) ? b.who.map(() => +v) : b.who.map(() => v);
		if (v === "mix") {	/* a set for each machine, not the pair that is there */
			const other = not => { let r; do r = Math.floor(Math.random() * n); while (n > 1 && r === not); return r; }, had = b.mix || [b.set, b.set];
			what = b.who.map((_, j) => other(had[j]));
			b.mix = what;
		} else b.mix = null;
		b.set = v === "mix" ? "mix" : /^\d+$/.test(v) ? +v : v;
		if (typeof b.set === "number") this.last = b.set;
		paint();
		/* its own changes since are a step of their own: then the sounds are a new step too */
		const grows = b.who.every((i, j) => { const s = this.steps[this.steps.length - 1]; return s && s.p === b.p && Undos(i) === s.marks[j]; });
		if (!grows) b.g = b.who.map(i => machines[i].gesture());
		const turn = this.turn = (this.turn || 0) + 1, r = await Promise.all(what.map((w, j) => b.k[j] == null ? { ok: true } : this.sound(j, w)));
		if (turn !== this.turn) return;
		if (grows) this.grew();
		if (!r.every(x => x.ok)) return;
		say(v === "same" ? `THE SOUNDS OF ${patName(b.from)}` : v === "empty" ? "EMPTY KITS. TAP SOUND TO CHOOSE" : v === "mix" ? what.map((w, j) => this.sets(b.who[j])[w].name.toUpperCase()).join(" + ") : this.names[+v].name.toUpperCase());
		await this.landed(b.who, b.p, b.k);	/* the preview's first notes would still have the old sounds */
		if (turn === this.turn && v !== "empty") this.hear();
	},
	/* a bar of the sounds, at once when nothing plays, from the next beat on while the new beat plays and is still empty: kick, snare and hats, and a line on the Monomachine's first track */
	timers: [],
	quiet() { this.timers.splice(0).forEach(clearTimeout); if (this.note != null) { models[1].noteOff(0, this.note); this.note = null; } },
	hear() {
		const b = this.now; this.quiet();
		const runs = models.some(d => d.playing), i0 = b && b.who.includes(U.mach) ? U.mach : 0, d0 = models[i0];
		if (!b || runs && !b.who.every(i => models[i].now === b.p && models[i].empty(b.p))) return;
		const st = stepMs(models[b.who[0]]), ok = i => models[i].playing === runs && (!runs || models[i].empty(b.p));
		let late = 220;
		if (runs && d0.playing) { const ms = stepMs(d0); late = (4 - d0.step % 4) * ms - (performance.now() - machines[i0].stepAt); while (late < 60) late += 4 * ms; }
		const at = (n, f) => this.timers.push(setTimeout(f, late + n * st));
		if (b.who.includes(0)) for (const [t, vel, l] of [[0, 1, [0, 6, 10]], [1, .9, [4, 12]], [8, .6, [2, 6, 10, 14]]]) for (const n of l) at(n, () => { if (ok(0)) models[0].noteOn(t, vel); });
		if (b.who.includes(1)) [[0, 36, 2], [3, 48, 1], [6, 36, 2], [10, 43, 1], [12, 39, 3]].forEach(([n, note, l]) => { at(n, () => { if (ok(1)) { models[1].noteOn(0, .8, note); this.note = note; } }); at(n + l * .9, () => { models[1].noteOff(0, note); if (this.note === note) this.note = null; }); });
	},
	/* ---- a copy of the beat, with a copy of its sounds, that takes over when this one ends ---- */
	/* ahead: the copy waits for the end of the pattern it came from. The screen shows it already, and steps go into it; a sound
	   that is changed meanwhile is copied into it too, or the change would go with the old kit */
	lead(a) { for (const d of models) d.ahead = null; for (const m of machines) m.follow = null; if (a) for (const [i, k] of a.kits) { models[i].ahead = { p: a.p, from: a.from, at: performance.now() }; if (k != null) machines[i].follow = this.follower(i, k, a.p); } },
	follower(i, k, p) {
		const m = machines[i], d = models[i]; let timer = 0;
		return { change(g) { clearTimeout(timer); timer = setTimeout(() => { if (m.follow && d.ahead && d.kit !== k) m.post({ op: "kitCopyTo", from: d.kit, to: k, g, force: true, name: Beats.kitName(i, p, d.kitName) }); }, 60); } };
	},
	async copy() {
		if (this.busy) return;
		this.busy = true;
		try {
			if (!await this.noSong()) return;
			const who = this.who, ds = who.map(i => models[i]), from = D().chosen;
			if (who.every(i => models[i].empty(from))) { say(`${patName(from)} IS EMPTY`); return; }
			if (!await this.read(who)) { say("STILL READING. TRY AGAIN"); return; }
			const p = this.freePattern(who, from);
			if (p == null) { say("NO EMPTY PATTERN LEFT"); return; }
			await Promise.all(who.map((i, j) => ds[j].edited && ds[j].kitOf(from) === ds[j].kit ? machines[i].send({ op: "saveKit" }) : null));
			const k = who.map(i => this.freeKit(i)), g = who.map(i => machines[i].gesture());
			who.forEach((i, j) => { Tracks.forget(i, k[j]); if (k[j] != null) Tracks.kept[i + "." + k[j]] = [...(Tracks.kept[i + "." + ds[j].kitOf(from)] || [])]; });
			const ok = await Promise.all(who.map(async (i, j) => {
				const m = machines[i], src = ds[j].kitOf(from), c = { g: g[j], force: true };
				if (k[j] != null && !(await m.send({ op: "kitCopyTo", from: src, to: k[j], ...c, name: this.kitName(i, p, src === ds[j].kit ? ds[j].kitName : this.title(i, src)) })).ok) return false;
				if (!(await m.send({ op: "patCopyTo", from, to: p, ...c })).ok) return false;
				return k[j] == null || (await m.send({ op: "patternKit", p, v: k[j], ...c })).ok;
			}));
			if (!ok.every(Boolean)) return;
			this.done("COPY", D().now, p, who, g, ds.map(d => d.kit));
			S().bank = p >> 4;
			await this.landed(who, p, k);	/* else the copy would start with the kit that its place had before */
			const text = k.some(x => x == null) ? `${patName(p)} SHARES ${patName(from)}'S SOUNDS: NO FREE KIT` : `${patName(p)} IS A COPY OF ${patName(from)}`;
			if (!ds.some(d => d.songMode)) {
				const waits = ds.some(d => d.playing) && from === D().now;
				if (waits) this.lead({ p, from, kits: who.map((i, j) => [i, k[j]]) });
				if (!await Sync.pattern(p, true)) this.lead(null);
				else if (!waits) this.arrive(who, p, k);
			}
			paint(); say(text);
		} finally { this.busy = false; }
	}
};
Object.assign(Acts, {
	newBeat() { return Beats.fresh(); },
	copyBeat() { return Beats.copy(); },
	beat(v) { const b = Beats.now; if (b && !Sync.both === (b.who.length > 1)) { Acts.close(); return; } if (/^\d+$/.test(v) && b && b.set === +v) { Beats.hear(); return; } Beats.choose(v); }
});
/* "New beat": the sound sets, over the display and under the tracks, which stay in reach to hear each sound */
Pages.beat = function () {
	const b = Beats.now, one = b && b.who.length === 1, sets = Beats.names;
	if (!b) return "";
	const tile = (s, i) => btn("beat", i, `<span class="row"><b>${esc(s.name)}</b>${ico(b.set === i ? K.vol : K.hear, 18)}</span><i>${esc((one ? [s.kit] : s.both.map(x => x && x.kit || "")).map(x => x.replace(/^OWN /, "")).join(" + "))}</i>`, "set" + (b.set === i ? " on" : ""), `${s.name}, ${b.set === i ? "chosen, tap to hear it again" : "take these sounds"}`, `aria-pressed="${b.set === i}"`);
	return `<div class="sheet drw bt" role="dialog" aria-label="Sounds for the new beat" data-k="beat"><header><h2>New beat <em>${patName(b.p)}</em></h2>${btn("close", "", ico(K.ok, 24, 2), "x c", "Done")}</header><div class="fill sets${sets.length > 4 ? "" : " few"}">${sets.map(tile).join("")}</div><div class="keys fix">${[["mix", K.dice, "Surprise me"], ["same", K.copy, "Same sounds"], ["empty", K.empty, "Empty"]].map(([v, ic, n]) => btn("beat", v, ico(ic, 18) + n, "op" + (b.set === v ? " on" : ""), "", `aria-pressed="${b.set === v}"`)).join("")}</div></div>`;
};
