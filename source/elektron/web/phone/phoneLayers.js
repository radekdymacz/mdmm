"use strict";
/* The phone version: a Monomachine track's two sounds on our own engine (mm-data-contract.md 4.7). A is the track's own, B plays the
   same notes, BLEND goes from one to the other; twelve values go over both. In the phone's numbers sound B of track t is 16 + t:
   the model reads and writes it like a track, with two pages more (7: BLEND and what goes with it, 8: the texture).
   On the screen: one strip at the foot of Play and Sound, under the thumb. On Sound its keys choose what the page shows: A + B
   (the finished sound and the twelve values), or A or B alone (the machine's own pages, one step behind). */
const Layers = {
	ON: 56, BLEND: 57, VOICES: 63, NOISE: 64, KIND: 65,
	NAMES: ["On", "Blend", "Drift", "Every", "Drive", "Chorus", "Reverb", "Voices", "Noise", "Type", "Breathe", "Every", "Vary", "Tape"],
	FULL: { 58: "Drift, A to B by itself", 59: "Drift, one way and back", 63: "Voices, notes at once", 65: "Type of the noise", 67: "Breathe, one breath" },
	/* the twelve, four to a row: a value stands beside its time or its kind */
	OVER: [63, 60, 61, 62, 64, 65, 66, 67, 68, 69, 58, 59],
	NOISES: ["TAPE", "VINYL", "DUST", "RAIN", "SHORE", "AIR", "FIRE", "DIGI", "CASS", "ROOM", "RADIO", "CLOTH", "LEAF", "PAPER", "STEAM", "SPARK", "HUM"],
	/* a roll of the twelve stays musical; the voices are left alone */
	ROLL: { 60: [0, 60], 61: [20, 110], 62: [20, 100], 64: [8, 64], 65: [0, 127], 66: [10, 80], 67: [20, 75], 68: [10, 80], 69: [5, 60], 58: [0, 60], 59: [10, 64] },
	GROUPS: ["pads", "brass", "plucks", "keys", "organs", "leads", "bass"],
	secs(hz) { const s = 1 / hz; return (s < 10 ? s.toFixed(1) : Math.round(s)) + " s"; },
	fmt(pid, v) { return pid === this.BLEND ? v === 0 ? "A" : v === 127 ? "B" : Math.round(v / 1.27) + "%" : pid === this.VOICES ? String(v + 1) : pid === this.KIND ? this.NOISES[v] || "#" + (v - 16) : pid === 59 ? this.secs(.03 * 2 ** (v / 16)) : pid === 67 ? this.secs(.02 * 2 ** (v * 8.64 / 127)) : String(v); },
	/* does this machine have them */
	there(d = D()) { return d.wide && !!d.d.catalogue && (d.d.catalogue.sounds || []).some(s => s.kind === "pads"); },
	on(t = S().tr) { return this.there() && D().val(16 + t, this.ON) > 0; },
	/* what the Sound page shows: "" both, "a", "b" */
	get side() { return !this.there() ? "a" : U.top !== "sound" ? "" : S().side === "b" && !this.on() ? "" : S().side || ""; },
	/* the track that an edit on the Sound page goes to */
	get t() { return this.there() && this.side === "b" ? 16 + S().tr : S().tr; },
	turn(on, g = mc().gesture()) { const d = D(), t = S().tr; return mc().send({ op: "param", k: d.kit, t: 16 + t, page: 7, i: 0, v: on ? 1 : 0, g }); },

	/* ---- a whole sound as text (soundSet): A's machine and seven pages, B's, then pages 7 and 8, two hex digits a value ---- */
	A: [0, 114], B: [114, 228], MIX: 228,
	hex: l => l.map(v => (v & 127).toString(16).padStart(2, "0")).join(""),
	data(t = S().tr) { const K = D().K, a = K && K.tracks[t], b = K && K.tracks[16 + t]; if (!a || !b) return ""; const s = this.hex([a.machine, ...a.pages.slice(0, 7).flat(), b.machine, ...b.pages.flat()]); return s.length === 256 ? s : ""; },
	/* the finished sounds and one's own: {name, group, from, n | data}. One's own are kept with the computer page's, under its name */
	STORE: "mmeditor.sounds", kept: { user: [], fav: [] },
	load() { try { const v = JSON.parse(localStorage.getItem(this.STORE) || "null"); if (v && Array.isArray(v.user)) this.kept = { user: v.user.filter(x => x && typeof x.name === "string" && /^[0-9a-f]{256}$/.test(x.data)), fav: Array.isArray(v.fav) ? v.fav : [] }; } catch (_) { /* none */ } },
	keep() { try { localStorage.setItem(this.STORE, JSON.stringify(this.kept)); return true; } catch (_) { return false; } },
	get list() { const l = D().d.catalogue.sounds || []; return [...l.map((s, n) => ({ name: s.name, group: s.kind, from: s.from, n, whole: this.GROUPS.includes(s.kind) })), ...this.kept.user.map(u => ({ name: u.name, group: "user", from: "Yours", data: u.data, whole: true }))]; },
	/* the parts of all of them, for one side: {name, group, part, m: the machine's number, from} */
	parts() {
		const l = D().d.catalogue.sounds || [], key = l.length + "|" + this.kept.user.map(u => u.name + u.data).join(); if (this.partsOf === key) return this.all;
		const M = D().d.catalogue.machines, id = new Map(M.map(m => [m.name, m.id])), name = new Map(M.map(m => [m.id, m.name])); this.partsOf = key; this.all = []; this.exact = new Map();
		const add = (n, group, part, from) => { if (this.exact.has(part)) return; const m = parseInt(part.slice(0, 2), 16); if (!name.has(m)) return; const s = { name: n, group, part, m, from: from || name.get(m) }; this.exact.set(part, s); this.all.push(s); };
		/* some are far louder or softer by themselves than in their finished sound: the list has them with a VOL of their own, both ways have the name */
		const one = (n, group, part, v) => { const own = v ? part.slice(0, 28) + this.hex([v]) + part.slice(30) : part; add(n, group, own); if (!this.exact.has(part) && this.exact.has(own)) this.exact.set(part, this.exact.get(own)); };
		const both = (n, group, x, [a, b] = []) => { one(n, group, x.slice(...this.A), a); if (x.slice(this.MIX, this.MIX + 2) !== "00") one(n + " 2", group, x.slice(...this.B), b); };
		for (const s of l) if (this.GROUPS.includes(s.kind)) both(s.name, s.kind, this.hex([id.get(s.machine) || 0]) + s.values, s.alone);
		for (const s of l) if (!this.GROUPS.includes(s.kind) && (s.values || "").length === 112) add(s.name, s.kind, this.hex([id.get(s.machine) || 0]) + s.values);
		for (const u of this.kept.user) both(u.name, "user", u.data);
		return this.all;
	},
	/* an effect works on the tracks around it: A only. Our own machines are not among a Monomachine's six: B, or tracks 7-16 */
	plays(m, side = this.side, t = S().tr) { const x = D().d.catalogue.machines.find(x => x.id === m) || {}; return !(x.fx && side === "b") && !(x.own && side !== "b" && t < 6); },
	partList(group) { return this.parts().filter(s => s.group === group && this.plays(s.m)); },
	/* what is on the track now: {x: the sound, same: as it was chosen}. A changed one keeps its name while its machines stay */
	last: new Map(),
	now(side = this.side) {
		const d = D(), t = S().tr, x = this.data(t), key = d.kit + ":" + t + side; if (!x) return { x: null, same: false };
		const cut = side ? x.slice(...(side === "a" ? this.A : this.B)) : x; this.parts();
		let s = null;
		if (side) s = this.exact.get(cut);
		else { const M = d.d.catalogue.sounds || [], i = M.findIndex(s => s.machine === d.machine(t) && (s.values === x.slice(2) || !this.GROUPS.includes(s.kind) && !this.on(t) && s.values === x.slice(2, 114))); s = i >= 0 ? this.list[i] : this.list.find(s => s.data === x); }
		if (s) { this.last.set(key, { x: s, m: this.machines(x, side) }); return { x: s, same: true }; }
		const l = this.last.get(key);
		if (l && l.m === this.machines(x, side)) { if (l.data === undefined && l.fresh) l.data = x; return { x: l.x, same: l.data === x }; }
		return { x: null, same: false };
	},
	machines(x, side) { return side === "b" ? x.slice(114, 116) : side ? x.slice(0, 2) : x.slice(0, 2) + x.slice(114, 116); },
	label(side = this.side) { const { x, same } = this.now(side), d = D(), t = S().tr; return { name: x ? x.name : d.machine(side === "b" ? 16 + t : t) + (!side && this.on(t) ? " + " + d.short(16 + t) : ""), changed: !!x && !same }; },

	/* ---- putting one on the track. A choice is silent: the keys below, or the beat, play it ---- */
	session: null,
	/* everything tried on one track is one undo step */
	gesture() { const d = D(), t = S().tr, w = this.session; if (w && w.t === t && w.k === d.kit) return w; const g = mc().gesture(); return this.session = { t, k: d.kit, g, was: this.data(t), tried: false }; },
	async put(c, x, side = "") {
		const w = this.gesture(); if (!w.was) { say("THE SOUND IS NOT READ YET"); return { ok: false }; }
		const key = w.k + ":" + w.t + side, r = await mc().send({ ...c, k: w.k, t: w.t, g: w.g }); if (!r.ok) return r;
		w.tried = true;
		for (let i = 0; i < 40 && this.data(w.t) === w.seen; i++) await new Promise(ok => setTimeout(ok, 10));
		const now = w.seen = this.data(w.t); this.last.set(key, { x, m: this.machines(now, side), data: now }); if (!side) for (const s of ["a", "b"]) this.last.delete(key + s);
		S().sel = S().lane = -1; say(x.name); paint(); return r;
	},
	choose(x) { return this.put(x.data ? { op: "soundSet", data: x.data } : { op: "soundPut", n: x.n }, x); },
	choosePart(x, side = this.side) { let s = this.data(); if (!s) return; const [a, b] = side === "b" ? this.B : this.A; s = s.slice(0, a) + x.part + s.slice(b); if (side === "b") s = s.slice(0, this.MIX) + "01" + s.slice(this.MIX + 2); return this.put({ op: "soundSet", data: s }, x, side); },
	step(by) {
		const side = this.side, { x } = this.now(side), g = x ? x.group : "pads", l = side ? this.partList(g) : this.list.filter(s => s.group === g); if (!l.length) return;
		const i = l.findIndex(s => x && (side ? s.part === x.part : s.name === x.name)), y = l[i < 0 ? by > 0 ? 0 : l.length - 1 : (i + by + l.length) % l.length];
		return side ? this.choosePart(y, side) : this.choose(y);
	},
	FIRST: "SLOW DUSTY PALE WARM BROKEN DISTANT FADED HOLLOW GOLDEN SILENT CROOKED TENDER RUSTY FROZEN SLEEPY LOST PAPER VELVET WILD GENTLE BURNT SUNKEN LONELY SILVER HEAVY SOFT STRANGE BLUE LATE OPEN".split(" "),
	LAST: "RIVER WINDOW GARDEN ENGINE LETTER STATION MIRROR FOREST CANDLE HARVEST SIGNAL OCEAN CORNER WINTER MACHINE ORCHARD FEVER SHADOW TEMPLE SUMMER CARAVAN METRO VALLEY LANTERN BALLROOM ISLAND ATLAS MEMORY COMET KITCHEN".split(" "),
	pick: l => l[Math.floor(Math.random() * l.length)],
	/* a new one nobody has heard, of the group that is open */
	fresh(group) { const x = this.now("").x, g = [group, x && x.group].find(k => this.GROUPS.includes(k)) || "pads"; return this.put({ op: "soundMake", group: g, seed: Math.floor(Math.random() * 2147483647) }, { name: this.pick(this.FIRST) + " " + this.pick(this.LAST), group: g, from: "New", fresh: true, whole: true }); },
	/* any sound for one side; all twelve values */
	any() { this.session = null; const l = this.parts().filter(s => this.plays(s.m) && (this.side === "b" || s.m !== 2));	/* plain noise is no sound A */ return this.choosePart(this.pick(l)); },
	roll() { const d = D(), t = 16 + S().tr, g = mc().gesture(); this.session = null; return d.setMany(Object.entries(this.ROLL).map(([p, [a, b]]) => [t, +p, a + Math.floor(Math.random() * (b - a + 1))]), g).then(r => { if (r.ok) say("ANOTHER ROOM, NOISE AND TAPE"); }); },
	save() {
		const x = this.data(), { x: was } = this.now(""), taken = n => this.list.some(s => s.name === n); if (!x) return;
		let name = was ? was.name : this.pick(this.FIRST) + " " + this.pick(this.LAST); const base = name; for (let i = 2; taken(name); i++) name = `${base.replace(/ V\d+$/, "")} V${i}`;	/* "NAME 2" is a sound's B */
		Tools.askName("Name of the sound", name, 24, "machine", n => {
			n = n.trim().toUpperCase(); if (!n) return; if (taken(n)) { say("THERE IS A SOUND WITH THIS NAME"); return; }
			this.kept.user.push({ name: n, group: was && this.GROUPS.includes(was.group) ? was.group : "pads", data: x }); const ok = this.keep();
			Sounds.tab = "sounds"; Sounds.kind[1] = "user"; say(ok ? `SAVED IN YOURS: ${n}` : "THIS PAGE KEEPS NOTHING ONCE IT IS CLOSED"); paint();
		});
	},
	drop() { const { x } = this.now(""); if (!x || x.group !== "user") return; this.kept.user = this.kept.user.filter(u => u.name !== x.name); this.kept.fav = this.kept.fav.filter(n => n !== x.name); this.keep(); this.last.clear(); say(`${x.name} IS OUT OF YOURS. IT STAYS ON THE TRACK`); paint(); },

	/* ---- the screen ---- */
	strip(sound) {
		if (!this.there()) return "";
		const t = S().tr, on = this.on(t), id = `p.${16 + t}.${this.BLEND}`, v = D().val(16 + t, this.BLEND), side = this.side, n = this.label("");
		const keys = sound === "land" ? "" : sound ? `<div class="seg lay" role="group" aria-label="What the page shows">${[["", "A+B"], ["a", "A"], ["b", "B"]].map(([k, w]) => btn("side", k, w, side === k ? "on" : k === "b" && !on ? "none" : "", k ? `Sound ${w} alone` : "Both sounds together", `aria-pressed="${side === k}"`)).join("")}</div>`
			: `<button type="button" class="key pn" data-a="sheet" data-v="machine" aria-label="Choose a sound, ${esc(n.name)}"><b>${esc(n.name)}</b>${ico(K.drop, 13, 2.4)}</button>`;
		const rib = on ? `<button type="button" class="rib t" data-g="blend" data-v="${id}" aria-label="Blend of sound A and sound B, ${this.fmt(this.BLEND, v)}"><b>A</b><span class="rt"><i style="left:${(v / 1.27).toFixed(1)}%"></i></span><b>B</b></button>`
			: `<button type="button" class="rib off" data-a="secondOn">${ico(K.plus, 16)}Add sound B</button>`;
		return `<div class="row fix bl">${keys}${rib}</div>`;
	},
	/* the sound's name with the one before and after it, at the same place for A + B, A and B */
	head() {
		const side = this.side, n = this.label(side), k = (a, i, w, l) => btn(a, "", ico(i, 18) + w, "key", l);
		return `<div class="row fix ph1">${btn("soundStep", -1, ico(K.left, 18), "key c st", "The sound before")}<button type="button" class="key pn" data-a="sheet" data-v="machine" aria-label="Choose a sound, ${esc(n.name)}${n.changed ? ", changed" : ""}"><b>${esc(n.name)}</b>${n.changed ? '<i class="ud"></i>' : ""}${ico(K.drop, 13, 2.4)}</button>${btn("soundStep", 1, ico(K.right, 18), "key c st", "The next sound")}${side ? k("soundAny", K.dice, "Any", "Any sound for " + side.toUpperCase()) : k("soundNew", K.plus, "New", "A new sound nobody has heard")}${side === "" ? k("overRoll", K.dice, "Roll", "Roll these values, not the voices") : side === "b" ? k("secondOff", K.mute, "Off", "Sound B off, its settings stay") : `<span class="key gone"></span>`}</div>`;
	},
	both() { const t = S().tr; return `<div class="fill g4 g4x3">${this.OVER.map(p => pad(`p.${16 + t}.${p}`)).join("")}</div>`; },
	/* the sounds over the page: finished ones by what they are played as, or the parts of them for A or B alone; and the machines */
	open() { this.session = null; const { x } = this.now(); Sounds.kind[1] = x && (x.whole || x.group === "user" || this.side) ? x.group : "pads"; },
	sheet() {
		const d = D(), side = this.side, T = this.t, t = S().tr, M = d.d.catalogue.machines, kind = Sounds.kind[1], w = this.session, tried = w && w.tried && w.t === t && w.k === d.kit, sounds = Sounds.tab === "sounds", { x, same } = this.now();
		const all = side ? this.parts() : this.list, names = [...Sounds.KINDS[1].filter(([k]) => this.GROUPS.includes(k)), ["user", "Yours", ""], ...Sounds.KINDS[1].filter(([k]) => !this.GROUPS.includes(k))].filter(([k]) => k === "user" || all.some(s => s.group === k));
		let body;
		if (sounds) body = `<div class="hs row fix" style="gap:6px" data-at="on" data-k="lk${side}${t}">${names.map(([k, n, m]) => btn("soundKind", k, ico(m ? ICONS.mm(m) : K.keep, 22, 1.5, m ? 24 : 16) + n, "chip" + (kind === k ? " on" : ""), "", `aria-pressed="${kind === k}"`)).join("")}</div><div class="fill scroll lays" data-at="on" data-k="ls${side}${kind}${t}">${all.map((s, i) => { if (s.group !== kind || side && !this.plays(s.m)) return ""; const on = !!x && same && (side ? s.part === x.part : s.name === x.name); return btn("layer", i, `<b>${esc(s.name)}</b><i>${esc(s.from)}</i>`, "snd" + (on ? " on" : ""), "", `aria-pressed="${on}"`); }).join("") || `<p>Save keeps what is on the track here.</p>`}</div>`;
		else {
			const fam = new Map(), cur = d.machine(T);
			for (const m of M) if (this.plays(m.id) && !["INP", "MID"].includes(m.family)) { if (!fam.has(m.family)) fam.set(m.family, []); fam.get(m.family).push(m); }
			body = `<div class="fill scroll" data-at="on" data-k="lm${side}">${[...fam].map(([f, l]) => `<h3 style="margin:10px 0 6px">${Sounds.FAMILIES[f] || Sounds.FAMILIES[f.replace("+", "")] || (f === "REC" ? "Recordings" : f)}</h3><div class="g4" style="grid-template-columns:repeat(3,minmax(0,1fr))">${l.map(m => btn("layerMachine", m.id, ico(ICONS.mm(m.name), 20, 1.6, 24) + Sounds.words(m.name), "op" + (m.name === cur ? " on" : ""), m.name)).join("")}</div>`).join("")}</div>`;
		}
		const k = (a, i, n, x = "", c = "") => btn(a, "", ico(i, 18, 2) + n, "key" + c, "", x), what = side ? "Sound " + side.toUpperCase() : "Sounds";
		return `<div class="sheet drw bt sn" role="dialog" aria-label="${what}, track ${t + 1}" data-k="machine"><div class="row fix" style="gap:8px"><div class="fill">${seg("soundTab", [["sounds", what], ["machines", side ? "Machines" : "A's machine"]], sounds ? "sounds" : "machines")}</div>${btn("close", "", ico(K.drop, 22, 2), "x c", "Close")}</div>${body}${this.keys()}<div class="keys fix">${k("soundBack", K.undo, "Put back", tried ? "" : "disabled")}${side ? k("soundAny", K.dice, "Any") : k("soundNew", K.plus, "New")}${!side && x && same && x.group === "user" ? k("soundDrop", K.bin, "Remove") : k("soundSave", K.save, "Save")}${k("close", K.ok, "Keep", "", " on")}</div></div>`;
	},
	async back() { const w = this.session; if (!w || !w.tried) return; await mc().send({ op: "soundSet", k: w.k, t: w.t, data: w.was, g: w.g }); this.session = null; say("AS IT WAS"); paint(); },
	async machine(id) { const w = this.gesture(), T = this.t, r = await mc().send({ op: "machine", model: id, k: w.k, t: T, g: w.g }); if (!r.ok) return; w.tried = true; S().sel = S().lane = -1; say(`${w.t + 1}${this.side.toUpperCase()} ${(D().d.catalogue.machines.find(m => m.id === id) || {}).name}`); paint(); },
	/* eight keys of the scale: what is chosen here can be played here */
	keys() { const s = S(), a = SCALES[s.scale], n = 8; return `<div class="grid fix kb" data-g="grid" role="group" aria-label="Keys">${Array.from({ length: n }, (_, d) => { const x = Pages.deg(d), i = a[d % a.length]; return `<button type="button" class="cell${i === 0 ? " root" : i === 7 ? " fifth" : ""}" data-d="${d}" data-n="${x}" aria-label="${noteName(x)}" style="left:${d * 100 / n}%;top:0;width:${100 / n}%;height:100%"><i>${i === 0 ? noteName(x) : noteName(x).replace(/-?\d+$/, "")}</i></button>`; }).join("")}</div>`; }
};
/* BLEND: from A to B with one thumb. It moves with the finger from where it is, so a touch alone changes nothing; a tap gives the exact number */
G.blend = {
	down(e, el) { const v = value(el.dataset.v); el.classList.add("hold2"); say("BLEND " + v.fmt(v.get()), true); return { v, id: el.dataset.v, el, x: e.clientX, from: v.get(), w: el.querySelector(".rt").clientWidth, g: 0 }; },
	move(e, p) {
		if (!p.g) { if (Math.abs(e.clientX - p.x) < 4) return; p.g = mc().gesture(); p.x = e.clientX; return; }
		const x = clamp(Math.round(p.from + (e.clientX - p.x) / p.w * 127)); if (x === p.last) return;
		p.last = x; p.v.set(x, p.g); say("BLEND " + p.v.fmt(x), true);
	},
	up(e, p) { p.el.classList.remove("hold2"); Lcd.letGo(); if (!p.g) Acts.openVal(p.id); }
};
Object.assign(Acts, {
	side(v) { const s = S(); if (v === "b" && !Layers.on()) Layers.turn(true); s.side = v || ""; s.sel = s.at = -1; Layers.session = null; paint(); },
	secondOn() { return Layers.turn(true).then(r => { if (r.ok) say("SOUND B PLAYS TOO"); }); },
	secondOff() { S().side = ""; return Layers.turn(false).then(r => { if (r.ok) say("SOUND B OFF. ITS SETTINGS STAY"); }); },
	soundStep(v) { return Layers.step(+v); }, soundNew() { return Layers.fresh(Sounds.kind[1]); }, soundAny() { return Layers.any(); }, overRoll() { return Layers.roll(); },
	layer(v) { const s = (Layers.side ? Layers.parts() : Layers.list)[+v]; if (s) return Layers.side ? Layers.choosePart(s) : Layers.choose(s); }, layerMachine(v) { return Layers.machine(+v); },
	soundSave() { Layers.save(); }, soundDrop() { Layers.drop(); }
});
Layers.load();
