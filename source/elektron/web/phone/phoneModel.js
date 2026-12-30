"use strict";
/* The phone version's model: one set of questions for both machines, answered from the documents (phoneHost.js), and the
   contract's commands behind each change. A value is named by its track and one number, pid: the Machinedrum's kit
   parameter 0-23; the Monomachine's page * 8 + slot, pages 0-6. MDX and MMX are the desktop editors' own tables. */
const NOTE = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"], NOTE_FLAT = ["C", "D♭", "D", "E♭", "E", "F", "G♭", "G", "A♭", "A", "B♭", "B"];
const patName = p => "ABCDEFGH"[p >> 4] + String((p & 15) + 1).padStart(2, "0");

class Model {
	constructor(machine) { this.m = machine; this.mm = machine.mm; this.tracks = machine.mm ? 6 : 16; this.cat = null; }
	get d() { return this.m.docs; }
	get ready() { return !!(this.P && this.K && this.d.catalogue); }
	get M() { return this.d.machine || {}; }
	get edited() { return !!this.M.kit && this.M.kit.working === "edited"; }
	get pat() { return this.M.pattern ? this.M.pattern.current : 0; }
	/* next: what this machine gets when the other one's pattern ends with its own (Sync) */
	get queued() { if (this.next != null && this.next !== this.pat) return this.next; const q = this.M.desk && this.M.desk.queued != null ? this.M.desk.queued : this.M.pattern && this.M.pattern.queued; return q == null ? -1 : q; }
	get kit() { return this.M.kit && this.M.kit.current != null ? this.M.kit.current : 0; }
	get P() { return this.d.patterns[this.pat]; }
	get K() { const w = this.d.workingKit; return w && w.slot === this.kit ? w.doc : this.d.kits[this.kit]; }
	get kitName() { return this.K ? (this.K.name || "").trim() : ""; }
	get len() { const p = this.P; return p ? (this.mm ? p.length : p.length) : 16; }
	get playing() { const t = this.d.telemetry; return !!(t && t.playing); }
	get step() { const t = this.d.telemetry; return t && t.playing ? t.step : -1; }
	get songMode() { const s = this.mm ? this.M.song && this.M.song.songMode : this.M.songMode; return !!s; }
	get songSlot() { return this.M.song && this.M.song.current != null ? this.M.song.current : 0; }
	get song() { return this.d.songs[this.songSlot]; }
	get rows() { const s = this.song; if (!s) return []; const e = s.rows.findIndex(r => r.kind === "end"); return e < 0 ? s.rows : s.rows.slice(0, e); }
	/* nothing to hear in it */
	empty(p) { const x = this.d.patterns[p]; return !!x && !x.tracks.some(t => (this.mm ? t.trig : t.trigs).length); }
	kitOf(p) { const x = this.d.patterns[p]; return x ? x.kit : null; }
	/* never made: no name to read, and every track as the machine leaves it */
	kitEmpty(k) { const x = this.d.kits[k]; return !!x && !/[!-~]/.test(x.name || "") && x.tracks.every(t => this.mm ? t.machine === 1 : !t.model); }
	get tempo() { return (this.mm ? this.M.tempo : this.d.global && this.d.global.tempo) || 0; }	/* 0: not read yet */
	get bpm() { return this.tempo || 120; }
	get poly() { return !!this.M.poly; }
	get canUndo() { return !!(this.M.history && this.M.history.undo); }
	get canRedo() { return !!(this.M.history && this.M.history.redo); }
	/* ---- tracks ---- */
	machine(t) { const k = this.K && this.K.tracks[t]; return k ? (this.mm ? k.machineName : k.machine) || "GND-EMPTY" : ""; }
	icon(t) { return ICONS[this.mm ? "mm" : "md"](this.machine(t)); }
	short(t) { const m = this.machine(t); const [a, ...b] = m.split(/[-+]/), n = b.join("-"); return !n ? m : this.mm && /^\d/.test(n) ? a : n; }
	muted(t) { return this.mm ? !!((this.M.mutes ? this.M.mutes.synth : 0) >> t & 1) : !!(this.M.desk && this.M.desk.mutes || []).includes(t); }
	level(t) { return this.K ? this.mm ? this.K.levels[t] : this.K.tracks[t].level : 0; }
	mute(t, on) { return this.m.send({ op: "mute", t, on }); }
	setLevel(t, v, g) { this.m.turn("lev" + t, { op: "level", k: this.kit, t, v, g }); }
	/* ---- values ---- */
	index() {
		if (!this.mm && this.d.catalogue && !this.cat) this.cat = MDX.catalogueIndex(this.d.catalogue);
		if (this.mm && this.d.catalogue && !this.byName) this.byName = Object.fromEntries(this.d.catalogue.machines.map(m => [m.name, m]));
	}
	/* the parts of the sound: [id, name] */
	get secs() { return this.mm ? [["syn", "Synth"], ["amp", "Amp"], ["flt", "Filter"], ["efx", "Effects"]] : [["syn", "Synth"], ["fx", "Effects"], ["rt", "Routing"]]; }
	names(t) {
		this.index();
		if (!this.mm) return MDX.slots(this.machine(t), this.cat);
		const c = this.byName && this.byName[this.machine(t)], f = this.d.catalogue ? this.d.catalogue.fixedPages : [];
		return [...(c ? c.synth : Array(8).fill("")), ...f.slice(0, 6).flat()];
	}
	name(t, pid) { return (this.names(t)[pid] || "").split("·").pop(); }
	val(t, pid) {
		const k = this.K && this.K.tracks[t];
		if (!k) return 0;
		return (this.mm ? k.pages[pid >> 3][pid & 7] : pid < 8 ? k.synth[pid] : pid < 16 ? k.effects[pid - 8] : k.routing[pid - 16]) ?? 0;
	}
	enumOf(t, pid) {
		if (!this.mm) return null;
		const pg = pid >> 3, i = pid & 7;
		if (pg === 0) { const c = this.byName && this.byName[this.machine(t)]; return c && c.enums[i] || null; }
		if (pg < 4) return null;
		const l = this.d.catalogue.lfo;
		if (i === 0) return l.pages; if (i === 1) return this.dests(t, pg); if (i === 2) return l.trigs; if (i === 3) return l.waves; if (i === 4) return l.mults;
		return null;
	}
	/* a Monomachine LFO's destinations: the values of the page it points at */
	dests(t, pg) {
		const l = this.d.catalogue.lfo, page = this.ix(this.val(t, pg * 8), l.pages.length);
		if (page === 0) return l.pitchDests;
		if (page < 8) return this.names(t).slice((page - 1) * 8, page * 8).map((n, i) => n || "—" + (i + 1));
		return this.d.catalogue.fixedPages[6];
	}
	ix(v, n) { return Math.min(n - 1, Math.floor(v * n / 128)); }
	raw(i, n) { return Math.min(127, Math.ceil(i * 128 / n)); }
	signed(t, pid) { const n = this.name(t, pid); return this.mm ? MMX.SIGNED.has(n) && (pid >> 3 !== 0 || n === "TUNE") : ["PAN", "EQG", "BEND", "PB", "MBAL", "IBAL"].includes(n); }
	fmt(t, pid, v) {
		const e = this.enumOf(t, pid);
		if (e) return String(e[this.ix(v, e.length)]);
		if (this.mm && pid < 8) { const tab = MMX.TAB[this.machine(t) + "." + this.name(t, pid)]; if (tab) return MMX.tabAt(tab, v).t; }
		return this.signed(t, pid) ? (v > 64 ? "+" : "") + (v - 64) : String(v);
	}
	set(t, pid, v, g) { this.m.turn("p" + t + "." + pid, this.mm ? { op: "param", k: this.kit, t, page: pid >> 3, i: pid & 7, v, g } : { op: "param", k: this.kit, t, i: pid, v, g }); }
	setMany(list, g) { return this.m.send({ op: "params", k: this.kit, g, values: list.map(([t, pid, v]) => this.mm ? [t, pid >> 3, pid & 7, v] : [t, pid, v]) }); }
	/* the value while a finger bends it: a control change, no undo step */
	live(t, pid, v) {
		if (this.mm) { const g = this.d.global; this.m.midi(0xb0 | ((g ? g.channels.base : 0) + t) & 15, MMX.CCBASE[pid >> 3] + (pid & 7), v); }
		else { const b = this.d.global && this.d.global.baseChannel != null ? this.d.global.baseChannel : 0; this.m.midi(0xb0 | (b + (t >> 2)) & 15, [16, 40, 72, 96][t & 3] + pid, v); }
	}
	/* a part's values in groups: [{t: title, ed: its drawing, k: [pid]}] */
	groups(t, sec) {
		this.index();
		if (!this.d.catalogue || !this.K) return [];
		const all = this.names(t);
		if (this.mm) {
			const g = MMX.mmSoundGroups(this.machine(t)), pg = { syn: 0, amp: 1, flt: 2, efx: 3 }[sec];
			return g ? g[["SYN", "AMP", "FLT", "EFX"][pg]].map(x => ({ t: x.title, ed: x.ed, k: x.idx.map(i => pg * 8 + i) })) : [];
		}
		if (sec === "syn") {
			const left = new Set(all.slice(0, 8).map((n, i) => n ? i : -1).filter(i => i >= 0)), out = [], bare = all.map(n => (n || "").split("·").pop());
			for (const x of MDX.synTable(this.machine(t), this.cat)) {
				const k = x.knobs.map(n => bare.indexOf(n)).filter(i => i >= 0 && i < 8 && left.has(i));
				k.forEach(i => left.delete(i));
				if (k.length) out.push({ t: x.title, ed: x.ed, k });
			}
			if (left.size) out.push({ t: "Synthesis", ed: null, k: [...left] });
			return out;
		}
		const out = new Map();
		for (let i = sec === "fx" ? 8 : 16; i < (sec === "fx" ? 16 : 24); i++) {
			const n = this.name(t, i); if (!n) continue;
			const [key, title, ed] = ["LFOS", "LFOD", "LFOM"].includes(n) ? ["lfo", "LFO amount", null] : MDX.fxrtKey(n, sec);
			if (!out.has(key)) out.set(key, { t: title, ed, k: [] });
			out.get(key).k.push(i);
		}
		return [...out.values()];
	}
	group(t, pid) { for (const [s] of this.secs) for (const g of this.groups(t, s)) if (g.k.includes(pid)) return g; return null; }
	/* a page's eight places as the machine has them: [pid or -1] */
	places(t, sec) { const a = this.names(t), from = this.mm ? { syn: 0, amp: 8, flt: 16, efx: 24 }[sec] : { syn: 0, fx: 8, rt: 16 }[sec]; return Array.from({ length: 8 }, (_, i) => a[from + i] ? from + i : -1); }
	all(t) { return this.secs.flatMap(([s]) => this.places(t, s)).filter(p => p >= 0); }
	/* ---- steps ---- */
	memo(name, make) { const P = this.P, K = this.K, c = this.cache = this.cache || {}; if (this.cacheP !== P || this.cacheK !== K) { this.cache = {}; this.cacheP = P; this.cacheK = K; } return this.cache[name] = this.cache[name] || make(); }
	marks(t) {
		return this.memo("marks" + t, () => {
			const P = this.P;
			if (!P) return { trig: new Set(), accent: new Set(), slide: new Set(), swing: new Set(), off: new Set() };
			const x = P.tracks[t];
			if (this.mm) return { trig: new Set(x.trig), slide: new Set(x.slide), swing: new Set(x.swing), off: new Set(x.noteOff), accent: new Set() };
			const of = k => new Set(P[k].editAll === 1 ? P[k].steps : x[k]);
			return { trig: new Set(x.trigs), accent: of("accent"), slide: of("slide"), swing: of("swing"), off: new Set() };
		});
	}
	mark(kind, t, s, on, g) { return this.m.send({ op: kind === "swing" ? "swingStep" : kind, p: this.pat, t, s, on, g }); }
	/* the locks of a track: Map(pid -> Map(step -> value)) */
	locks(t) {
		return this.memo("locks" + t, () => {
			const out = new Map();
			for (const l of (this.P && this.P.locks) || []) if (l.track === t) out.set(this.mm ? l.page * 8 + l.param : l.param, new Map(l.steps));
			return out;
		});
	}
	lockAt(t, pid, s) { const l = this.locks(t).get(pid); return l ? l.get(s) : undefined; }
	lock(t, pid, s, v, g, turn) {
		const m = this.mm ? { op: "lock", p: this.pat, t, page: pid >> 3, i: pid & 7, s, v, g } : { op: "lock", p: this.pat, t, i: pid, s, v, g };
		if (turn) this.m.turn("l" + t + "." + pid + "." + s, m); else this.m.send(m);
	}
	clearLane(t, pid) { return this.m.send(this.mm ? { op: "clearLane", p: this.pat, t, page: pid >> 3, i: pid & 7 } : { op: "clearLane", p: this.pat, t, i: pid }); }
	/* ---- notes (Monomachine): [{s, i, n, len, off}] i: the note's place in a chord, off: the NOTE OFF's step */
	notes(t) {
		return this.memo("notes" + t, () => {
			if (!this.P) return [];
			const x = this.P.tracks[t], N = new Map(x.notes), len = this.len, m = this.marks(t), C = {}, out = [];
			for (const [ct, s, n] of this.P.chordNotes) if (ct === t) (C[s] = C[s] || []).push(n);
			for (const s of [...m.trig].sort((a, b) => a - b)) {
				let e = s + 1; while (e < len && !m.trig.has(e) && !m.off.has(e)) e++;
				const off = e < len && m.off.has(e) ? e : -1;
				[N.get(s), ...(new Set(x.chord).has(s) ? C[s] || [] : [])].forEach((n, i) => { if (n != null) out.push({ s, i, n, len: e - s, off }); });
			}
			return out;
		});
	}
	stepAt(t, s) {
		const x = this.P.tracks[t], m = this.marks(t);
		if (m.off.has(s)) return { off: true };
		if (!m.trig.has(s)) return null;
		const n = this.notes(t).filter(q => q.s === s).map(q => q.n);
		return { n, a: x.amp.includes(s), f: x.filter.includes(s), l: x.lfo.includes(s) };
	}
	setStep(t, s, v, g) { return this.m.send({ op: "step", p: this.pat, t, s, v, g }); }
	/* notes from step s for len steps: its NOTE OFF goes after them, where nothing else stands */
	putNote(t, s, n, len, g) {
		const L = this.len, m = this.marks(t);
		s = clamp(s, 0, L - 1);
		for (let e = s + 1; e < Math.min(L, s + len); e++) if (m.off.has(e)) this.setStep(t, e, null, g);
		this.setStep(t, s, { n, a: true, f: true, l: true }, g);
		const e = s + len;
		if (e < L && !m.trig.has(e) && !m.off.has(e)) this.setStep(t, e, { off: true }, g);
	}
	dropNote(t, q, g) {
		const rest = this.notes(t).filter(x => x.s === q.s && x.i !== q.i).map(x => x.n);
		if (rest.length) { const v = this.stepAt(t, q.s); v.n = rest; this.setStep(t, q.s, v, g); return; }
		this.setStep(t, q.s, null, g);
		if (q.off >= 0) this.setStep(t, q.off, null, g);
	}
	/* ---- playing ---- */
	noteOn(t, vel, n) { const v = clamp(Math.round(vel * 127), 1, 127); return this.mm ? this.m.send({ op: "noteOn", t, vel: v, pitch: (n ?? 48) - 48 }) : this.m.send({ op: "noteOn", t, vel: v, pitch: 0 }); }
	noteOff(t, n) { return this.m.send(this.mm ? { op: "noteOff", t, ...(n == null ? {} : { pitch: n - 48 }) } : { op: "noteOff", t, pitch: 0 }); }
}

/* the Machinedrum's master effects as the phone shows them */
const MASTER = [["rhythmEcho", "Echo", "Rhythm echo", "delay", ["TIME", "MOD", "MFRQ", "FB", "FILTF", "FILTW", "MONO", "LEV"]], ["gateBox", "Gate", "Gate box", "env", ["DVOL", "PRED", "DEC", "DAMP", "HP", "LP", "GATE", "LEV"]],
	["eq", "EQ", "Master EQ", "eq3", ["LF", "LG", "HF", "HG", "PF", "PG", "PQ", "GAIN"]], ["dynamix", "Dynamix", "Dynamix", "comp", ["ATCK", "REL", "TRHD", "RTIO", "KNEE", "HP", "OUTG", "MIX"]]];
/* the scales a grid can be in: steps of a semitone from the key */
const SCALES = { Minor: [0, 2, 3, 5, 7, 8, 10], Major: [0, 2, 4, 5, 7, 9, 11], Dorian: [0, 2, 3, 5, 7, 9, 10], Phrygian: [0, 1, 3, 5, 7, 8, 10], Lydian: [0, 2, 4, 6, 7, 9, 11], Harmonic: [0, 2, 3, 5, 7, 8, 11],
	"Minor 5": [0, 3, 5, 7, 10], "Major 5": [0, 2, 4, 7, 9], Blues: [0, 3, 5, 6, 7, 10], "All notes": [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11] };
const isFlat = (root, scale) => [5, 10, 3, 8, 1].includes((root + ({ Major: 0, Lydian: 7, Dorian: 10, Phrygian: 8, "Major 5": 0 }[scale] ?? 3)) % 12);
