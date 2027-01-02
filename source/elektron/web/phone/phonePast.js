"use strict";
/* The phone version: Undo after the page was closed. The desks keep their steps in memory only, so each step is also kept here as what
   it did: every document before and after it. Undo takes the desks' own steps first; when they have none left, a kept one is sent back
   as documents, and that is a new step in the desk, which Order does not show (floor).
   Nothing happens by itself: a kept step is only used by a tap, and only if every document is still exactly as the step left it. If one
   is not (another page, a file, a page that was ended before it kept everything), the kept steps are gone, never the work.
   A new beat, a new song or a copy is where it ends: those go back to another pattern too, which a document does not say. */
const Past = {
	MOST: 30, MS: 1500, steps: [], undone: [], loose: [{}, {}], after: [0, 0], calm: [0, 0], timer: 0, busy: false, ready: false, groups: Date.now(),
	get key() { return machines[0].key + " undo"; },
	get on() { return this.ready && machines.every(m => m.key && m.kept.on); },
	/* ---- what the desks do ---- */
	/* a document changed in machine i. The number of steps comes a moment later, or came already */
	note(i, kind, slot, was, is, pending) {
		if (this.busy || machines[i].returning || performance.now() < this.calm[i] || JSON.stringify(was) === JSON.stringify(is)) return;
		const k = kind + ":" + slot, x = this.loose[i][k]; if (x) { x.after = is; x.pending ||= pending; } else this.loose[i][k] = { kind, slot, before: was, after: is, pending };
		clearTimeout(this.after[i]); this.after[i] = setTimeout(() => this.join(i), 120);
	},
	/* no new step: the same gesture went on. What a machine changed by itself is only followed where the step has it */
	join(i) {
		const l = Object.values(this.loose[i]), e = this.top(i); this.loose[i] = {}; if (!l.length || !e || !e.n) return;
		for (const c of l) { const x = e.changes.find(x => x.kind === c.kind && x.slot === c.slot); if (x) x.after = c.after; else if (c.pending) e.changes.push(c); }
		this.keep();
	},
	top(i) { for (let n = this.steps.length - 1; n >= 0; n--) if (this.steps[n].i === i) return this.steps[n]; return null; },
	/* machine i has `is` steps now, it had `was` (Machine.hear) */
	count(i, was, is, key) {
		if (this.busy || machines[i].returning) return;
		if (is < was) { this.calm[i] = performance.now() + 250; this.loose[i] = {}; this.steps = this.steps.filter(e => e.i !== i || !e.n || e.n <= is); this.keep(); return; }
		const m = machines[i], l = Object.values(this.loose[i]); this.loose[i] = {}; clearTimeout(this.after[i]);
		if (is === was) { const e = this.top(i); if (e && e.key === key) { for (const c of l) this.loose[i][c.kind + ":" + c.slot] = c; this.join(i); return; } for (const x of this.steps) if (x.i === i && x.n) x.n--; }
		this.undone = [];
		this.steps.push({ i, n: is, key: key || 0, label: m.labels[is] || "", place: m.places[is] ?? null, changes: l });
		if (this.steps.length > this.MOST) this.steps.splice(0, this.steps.length - this.MOST);
		this.keep();
	},
	/* a step of Beats: a song's row is one step on both, the others end what is kept */
	beat(s) { if (!s.plain) { this.clear(); return; } const g = ++this.groups; for (const i of s.who) { const e = this.top(i); if (e && e.n) { e.group = g; e.label = s.name; e.place = null; } } this.keep(); },
	clear() { this.steps = []; this.undone = []; this.loose = [{}, {}]; this.keep(); },
	/* ---- kept between visits ---- */
	keep() { if (this.on && !this.timer) this.timer = setTimeout(() => this.write(), this.MS); },
	write() { clearTimeout(this.timer); this.timer = 0; if (this.on && !machines.some(m => m.box && m.box.why === "other")) Store.put(this.key, this.steps.length ? { version: 1, steps: this.steps } : null); },
	async load() {
		try { const k = await Store.get(this.key); if (k && k.version === 1 && !this.steps.length && machines.every(m => m.kept.on)) this.steps = k.steps.map(e => ({ ...e, n: 0 })); } catch (_) { /* then there are none */ }
		this.ready = true;
	},
	/* ---- back and again ---- */
	now(i, c) { const D = models[i].d; if (c.kind === "workingKit") return D.workingKit && D.workingKit.slot === c.slot ? D.workingKit.doc : null; return D[c.kind + "s"][c.slot] || null; },
	/* the step and, if it was made on both, the other machine's. Only what the desks no longer have */
	take(list) {
		const e = list[list.length - 1]; if (!e || e.n) return [];
		const x = list.slice(0, -1).reverse().find(x => x.i !== e.i); return x && !x.n && (e.group ? x.group === e.group : e.key && x.key === e.key) ? [e, x] : [e];
	},
	async go(from, to, a, b, said) {
		if (this.busy) return true;
		if (machines.some(m => m.returning)) { say("STILL OPENING YOUR LAST WORK"); return true; }
		const l = this.take(from); if (!l.length) return false;
		for (const e of l) for (const c of e.changes) {
			const is = this.now(e.i, c);
			if (!is && c.kind === "workingKit" && models[e.i].d.workingKit) { say(`${said} NEEDS KIT ${c.slot + 1}. CHOOSE IT FIRST`); return true; }
			if (!is) { say("STILL READING. TRY AGAIN"); return true; }
			if (JSON.stringify(is) !== JSON.stringify(c[a])) { this.clear(); return false; }
		}
		this.busy = true;
		try {
			for (const e of l) {
				const m = machines[e.i], g = m.gesture(), d = models[e.i], had = Undos(e.i); let sent = 0;
				for (const c of a === "after" ? [...e.changes].reverse() : e.changes) if ((await m.send({ op: "set", kind: c.kind, doc: c[b], g, force: true })).ok) sent++;
				for (let n = 0; n < 40 && sent && Undos(e.i) === had; n++) await new Promise(r => setTimeout(r, 25));
				m.floor = Undos(e.i);
				if (sent < e.changes.length) { this.clear(); say("NOT ALL OF IT WENT BACK"); return true; }
				if (!d.playing) m.ask();
			}
			await new Promise(r => setTimeout(r, 150));	/* what the desks say about it is no new step */
			from.splice(0, from.length, ...from.filter(e => !l.includes(e))); to.push(...[...l].reverse());
			const e = l[0], far = e.place != null && e.place !== models[e.i].pat ? " IN " + patName(e.place) : "";
			say((said === "UNDO" ? "UNDONE" : "AGAIN") + (far + (e.label ? ": " + e.label : "")).toUpperCase());
		} finally { this.loose = [{}, {}]; this.busy = false; this.keep(); paint(); }
		return true;
	},
	undo() { return this.go(this.steps, this.undone, "after", "before", "UNDO"); },
	redo() { return this.undone.length ? this.go(this.undone, this.steps, "before", "after", "REDO") : Promise.resolve(false); }
};
