"use strict";
/* The phone version: one list of tracks and one Undo for both machines. The two stay apart underneath (kits, SysEx and saved work are
   the hardware's); on the screen there are only tracks, drums first, then synths, and U.mach follows the one that is chosen.
   A track is on the list when a pattern with the kit that plays has steps on it, or when it was added by hand; it stays there for
   as long as that kit is used, so that it doesn't go away under a finger. A track by name: "machine.number", "0.8". */
const KINDS = ["drums", "synths"];
const Tracks = {
	START: [[0, 1, 8], [0]],	/* what an empty beat begins with */
	kept: {},	/* "machine.kit" -> [tracks], Choices keeps it */
	seen: new WeakMap(),	/* a pattern document -> its tracks that have steps, as bits */
	key: i => i + "." + models[i].kit,
	bits(d, p) { const x = d.d.patterns[p]; if (!x) return 0; let b = this.seen.get(x); if (b == null) { b = 0; d.pattern(p).tracks.forEach((t, n) => { if ((d.mm ? t.trig : t.trigs).length) b |= 1 << n; }); this.seen.set(x, b); } return b; },
	/* steps on it in any pattern with this kit; but: not counting that pattern */
	played(i, but = -1) { const d = models[i]; let b = 0; for (let p = 0; p < 128; p++) if (p !== but && (d.d.patterns[p] || {}).kit === d.kit) b |= this.bits(d, p); return b; },
	of(i) {
		const d = models[i]; if (!d.ready) return [];
		const l = this.kept[this.key(i)] = this.kept[this.key(i)] || [], b = this.played(i) | this.bits(d, d.pat);
		for (let t = 0; t < d.tracks; t++) if (b >> t & 1 && !l.includes(t) && !d.unused(t)) l.push(t);
		return Array.from({ length: d.tracks }, (_, t) => t).filter(t => l.includes(t) && (!d.unused(t) || b >> t & 1) || i === U.mach && t === U.ms[i].tr);
	},
	/* [machine, track], the whole list */
	get list() {
		if (!models.some(d => d.ready)) return [];
		if (models.every((d, i) => d.ready && !(this.kept[this.key(i)] || []).length && !this.played(i))) this.START.forEach((l, i) => { this.kept[this.key(i)] = l.filter(t => !models[i].unused(t) || i); });
		return [0, 1].flatMap(i => this.of(i).map(t => [i, t]));
	},
	/* the first time, or after another project: a track that is on the list is the chosen one */
	settle() { const l = this.list.filter(([i, t]) => (this.kept[this.key(i)] || []).includes(t)); if (l.length && !l.some(([i, t]) => i === U.mach && t === S().tr)) { [U.mach, U.ms[l[0][0]].tr] = l[0]; } },
	/* their names on the list; the same name twice gets numbers. Made once for each picture (paintNow) */
	named: null,
	names() { if (this.named) return this.named; const l = this.list.map(([i, t]) => [i + "." + t, models[i].title(t)]), n = {}, at = {}; for (const [, x] of l) n[x] = (n[x] || 0) + 1; return this.named = new Map(l.map(([k, x]) => [k, n[x] > 1 ? `${x} ${at[x] = (at[x] || 0) + 1}` : x])); },
	name(i, t) { return this.names().get(i + "." + t) || models[i].title(t); },
	/* the short one of the line of tracks: SAW 1 */
	label(i, t, l = this.list) { const d = models[i], n = d.unused(t) ? "Empty" : d.short(t), same = l.filter(([j, u]) => j === i && !d.unused(u) && d.short(u) === n); return n + (same.length > 1 ? " " + (same.findIndex(x => x[1] === t) + 1) : ""); },
	add(i, t) { const k = this.key(i), l = this.kept[k] = this.kept[k] || []; if (!l.includes(t)) l.push(t); Choices.save(); },
	/* a kit's place got other sounds: its list starts anew */
	forget(i, k) { if (k != null) delete this.kept[i + "." + k]; },
	clear() { this.kept = {}; },
	/* sixteen synth tracks or six (Extra effects): what was made of the documents is made again, and the chosen one is there */
	turned() { this.seen = new WeakMap(); models[1].cache = {}; if (U.ms[1].tr >= models[1].tracks) U.ms[1].tr = 0; },
	/* the other machine's track: what is on the screen stays, the controls become that machine's */
	choose(i, t) {
		if (i !== U.mach) { quiet(); Keep.drop(); U.mach = i; machines[i].sound(); }
		const s = S(); if (s.tr !== t) { s.tr = t; s.lane = s.sel = -1; s.note = null; s.trail = []; s.hold = -1; s.also = []; }
		return s;
	},
	/* the kits of the other machine were on the screen for a while (Acts.kitsOf): the chosen track again */
	from: null, home() { if (this.from == null) return; U.mach = this.from; this.from = null; },
	next(dir) { const l = this.list, n = l.findIndex(([i, t]) => i === U.mach && t === S().tr); return l[(n + dir + l.length) % l.length] || [U.mach, S().tr]; },
	/* ---- Add ---- */
	/* tracks that are not on the list: with a sound of the kit on them, or free for a new one */
	rest(i) { const d = models[i], on = this.of(i), l = d.ready ? Array.from({ length: d.tracks }, (_, t) => t).filter(t => !on.includes(t)) : []; const plain = t => d.unused(t) || d.mm && d.machine(t) === "GND-SIN"; return { has: l.filter(t => !plain(t)), free: l.filter(plain) }; },
	html() {
		const tile = (v, ic, n, more = "") => btn("addTrack", v, `${ico(ic, 24, 1.6, 24)}<span>${esc(n)}</span>${more}`, "tile", "Add " + n);
		return [0, 1].map(i => {
			const d = models[i]; if (!d.ready) return "";
			const { has, free } = this.rest(i), all = d.d.catalogue.sounds || [], full = !has.length && !free.length;
			const kinds = free.length ? Sounds.KINDS[i].filter(([k]) => all.some(s => s.kind === k) && (!i || !d.wide || !Layers.there(d) || Layers.GROUPS.includes(k))) : [];
			return `<section class="${i ? "mm" : "md"}"><h3>${i ? "Synths" : "Drums"} <i>${NAMES[i]}</i></h3>${full ? `<p>All ${d.tracks} tracks are in use.</p>` : ""}<div class="tiles">${i ? "" : btn("mic", "new", `<i class="recd"></i><span>Record</span>`, "tile", "Record a sample")}${has.map(t => tile(`${i}.${t}`, d.icon(t), d.title(t))).join("")}${kinds.map(([k, n, m]) => tile(`${i}.new.${k}`, ICONS[i ? "mm" : "md"](m), n)).join("")}</div></section>`;
		}).join("");
	},
	async put(v) {
		const [m, a, kind] = v.split("."), i = +m, d = models[i];
		U.sheet = "";
		if (a !== "new") { this.add(i, +a); this.choose(i, +a); hear(+a); paint(); say(`${d.title(+a).toUpperCase()} ADDED`); return; }
		const t = this.rest(i).free[0], all = d.d.catalogue.sounds; if (t == null) return;
		const n = all.findIndex(s => s.kind === kind);
		const r = await machines[i].send({ op: "soundPut", n, k: d.kit, t }); if (!r.ok) return;
		this.add(i, t); this.choose(i, t); S().sec = i ? "flt" : "syn"; Sounds.kind[i] = kind;
		if (i) Layers.last.delete(d.kit + ":" + t);
		paint(); hear(t); say(`${all[n].name.toUpperCase()}. TAP ITS NAME FOR ANOTHER`);
	},
	/* off the list again: its steps in this pattern go (Undo brings them back), the kit keeps the sound */
	async remove() {
		const i = U.mach, d = D(), t = S().tr; U.menu = false; U.sheet = "";
		if (this.played(i, d.pat) >> t & 1) { paint(); say("OTHER PATTERNS PLAY IT TOO. CLEAR ITS STEPS THERE"); return; }
		const [j, u] = this.next(this.list[0][0] === i && this.list[0][1] === t ? 1 : -1);
		if (j === i && u === t) { paint(); say("THE LAST TRACK STAYS"); return; }
		if (d.marks(t).trig.size) { const r = await mc().send({ op: "trackClear", p: d.pat, k: d.kit, t, what: [d.mm ? "notes" : "trigs", "slide", "locks"].concat(d.mm ? [] : ["accent"]), force: true }); if (!r.ok) return; }
		const k = this.key(i); this.kept[k] = (this.kept[k] || []).filter(x => x !== t);
		const name = d.title(t).toUpperCase(); this.choose(j, u); Choices.save(); paint(); say(`${name} IS OFF THE LIST`);
	}
};

/* One order for the two machines' undo steps. A machine only says how many it has; here is which one had the newest. key: the gesture
   that made it. Steps of one gesture on both (the tempo) go together. */
const Order = {
	list: [], gone: [], LIMIT: 200,	/* a machine holds no more (deskHistory.h) */
	/* machine i has `is` steps now, it had `was`; key: the gesture of the command before */
	count(i, was, is, key) {
		if (is < was) { for (let n = this.list.length - 1; n >= 0; n--) if (this.list[n].i === i && this.list[n].n > is) this.gone.push(...this.list.splice(n, 1)); return; }
		if (is === was) { const e = this.last(i); if (is < this.LIMIT || !key || !e || e.key === key) return; for (const x of this.list) if (x.i === i) x.n--; this.list = this.list.filter(x => x.n > 0); was--; }
		for (let n = was + 1; n <= is; n++) {
			const back = machines[i].again > 0 ? this.gone.map(e => e.i).lastIndexOf(i) : -1;
			if (back >= 0) { machines[i].again--; const [e] = this.gone.splice(back, 1); this.list.push({ i, n, key: e.key }); }
			else { this.gone = this.gone.filter(e => e.i !== i); this.list.push({ i, n, key: n === is ? key || 0 : 0 }); }
		}
	},
	/* the newest step that can still be taken back, of one machine or of any. floor: steps that nobody made (Sync.even) */
	last(i) { for (let n = this.list.length - 1; n >= 0; n--) { const e = this.list[n]; if ((i == null || e.i === i) && !e.going && e.n > (machines[e.i].floor || 0)) return e; } return null; },
	/* the same gesture's step on the other machine */
	twin(e) { return e.key ? this.list.find(x => x.i !== e.i && x.key === e.key && !x.going && x === this.last(x.i)) : null; },
	/* a step that a machine makes by itself after the other one's (the shared tempo) belongs to that one */
	get key() { const e = this.last(); if (!e) return 0; return e.key = e.key || mc().gesture(); },
	clear() { this.list = []; this.gone = []; }
};

Object.assign(Acts, {
	track(v) {
		const [i, t] = v.split(".").map(Number); U.from = "";
		const s = Tracks.choose(i, t); s.at = -1; s.lane = s.sel = -1; s.hold = -1; s.also = []; s.note = null; s.trail = []; U.grip = null;
		if (!D().playing) hear(t, true); paint(); Choices.save();
		if (Mutes.out(i)) Mutes.say(); else if (U.quiet[i]) say(`THE ${KINDS[i].toUpperCase()} ARE SILENT, SEE MIX`);
	},
	addTrack(v) { return Tracks.put(v); }, dropTrack() { return Tracks.remove(); },
	/* what an undo step was, and where, when that is not the pattern on the screen */
	undone(i, n) { const m = machines[i], w = m.labels[n], p = m.places[n], far = p != null && p !== models[i].pat && !(w || "").includes(patName(p)); return (far ? " IN " + patName(p) : "") + (w ? ": " + w : ""); },
	undo(v) {
		Take.watch();
		const taking = machines.some(m => m.taking);
		/* the newest hit is still on its way: this Undo is for it too */
		if (taking && v !== "now") { const n = performance.now() - Take.last; if (n < 200) { setTimeout(() => Acts.undo("now"), 200 - n); return; } }
		const e = Order.last();
		if (taking && (!e || Take.over(e.i, e.n))) { say("NOTHING MORE IN THIS TAKE"); return; }
		if (taking) Take.last = 0;
		if (!e) { if (Beats.backing) Beats.undo(U.mach); else Past.undo().then(did => { if (!did) say("NOTHING TO UNDO"); }); return; }
		if (Beats.undo(e.i)) return;
		const two = Order.twin(e), w = Acts.undone(e.i, e.n);
		for (const x of two ? [e, two] : [e]) { x.going = true; machines[x.i].send({ op: "undo" }).then(r => { if (!r.ok) x.going = false; else if (x === e) say("UNDONE" + w.toUpperCase()); }); }
	},
	redo() {
		U.menu = false;
		if (Past.undone.length) { paint(); Past.redo().then(did => { if (!did) say("NOTHING TO REDO"); }); return; }
		const e = Order.gone[Order.gone.length - 1] || [0, 1].filter(i => models[i].canRedo).map(i => ({ i, key: 0 }))[0];
		if (!e) { paint(); say("NOTHING TO REDO"); return; }
		if (Beats.redo(e.i)) { paint(); return; }
		const two = e.key && Order.gone.find(x => x.i !== e.i && x.key === e.key), w = Acts.undone(e.i, Undos(e.i) + 1);
		for (const x of two ? [e, two] : [e]) { const m = machines[x.i]; m.again = (m.again || 0) + 1; m.send({ op: "redo" }).then(r => { if (!r.ok) m.again = 0; else if (x === e) say(w ? "AGAIN" + w : "REDO"); }); }
		paint();
	}
});
