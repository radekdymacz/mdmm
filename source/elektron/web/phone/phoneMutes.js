"use strict";
/* The phone version: the mutes of both machines on one page (Mix, Mutes). A tap mutes, a held key is heard alone for as long as
   it is held; with "On the bar" what is tapped waits and goes to both machines half a step before the next bar. A machine
   knows only mutes: solo mutes the others and brings the own mutes back afterwards. */
const Mutes = {
	HOLD: 250,
	said: new Map(),	/* what a machine was just told: it says so itself a moment later */
	wait: new Map(),	/* on the bar: "machine.track" -> muted */
	solo: new Set(), timer: 0,
	key: (i, t) => i + "." + t,
	muted(i, t) { const q = this.said.get(this.key(i, t)); return q && performance.now() - q.at < 700 ? q.on : models[i].muted(t); },
	/* the tracks that count: with a machine on them */
	all() { return models.flatMap((d, i) => d.ready ? Array.from({ length: d.tracks }, (_, t) => [i, t]).filter(([, t]) => !d.unused(t)) : []); },
	send(list, all) {
		Wav.muted++;
		if (!all) list = list.filter(([i, t, on]) => this.muted(i, t) !== on);
		if (!list.length) return;
		for (const [i, t, on] of list) this.said.set(this.key(i, t), { on, at: performance.now() });
		Machine.together(list.map(([i, t, on]) => [machines[i], { op: "mute", t, on }]));
		setTimeout(paint, 750); paint();
	},
	tap(i, t) {
		const k = this.key(i, t), name = `${models[i].short(t)} ${t + 1}`;
		if (U.soloKey) { this.alone(k, !this.solo.has(k)); return; }
		if (this.solo.size) { this.alone(k, true); return; }
		const on = !(this.wait.has(k) ? this.wait.get(k) : this.muted(i, t));
		if (!this.later()) { this.send([[i, t, on]]); say(`${name} ${on ? "MUTED" : "ON"}`); return; }
		if (on === this.muted(i, t)) this.wait.delete(k); else this.wait.set(k, on);
		this.count();
	},
	later() { return U.onBar && models.some(d => d.playing); },
	count() { if (this.wait.size) say(`${this.wait.size} WAIT${this.wait.size === 1 ? "S" : ""} FOR THE BAR`, true); else Lcd.clear(); paint(); },
	allOn() { this.end(); this.send([0, 1].flatMap(i => this.every(i)).filter(([i, t]) => models[i].unused(t)).map(([i, t]) => [i, t, false])); const l = this.all().map(([i, t]) => [i, t, false]); if (!this.later()) { this.wait.clear(); this.send(l); say("ALL TRACKS ON"); return; } this.wait.clear(); for (const [i, t] of l) if (this.muted(i, t)) this.wait.set(this.key(i, t), false); this.count(); },
	/* ---- solo ---- one for both machines: on a machine with a solo track the others are muted, a machine without one is silent as a
	   whole and keeps its mutes. own[i]: the mutes the person (or a song's row) has under the solo. The desk keeps both in the project,
	   {tracks, mutes} a machine, as the computer's page has them, and says them again when one is opened */
	own: [null, null],
	holds(i) { return this.own[i] !== null; },
	/* silent because the solo is on the other machine */
	out(i) { return this.solo.size > 0 && !this.holds(i); },
	/* a track that records the others keeps its mute: that is its recording */
	free: (i, t) => !i && /^RAM-R/.test(models[i].machine(t)),
	mine(i, t) { return this.holds(i) && !this.free(i, t) ? this.own[i].has(t) : this.muted(i, t); },
	machine(i) { return this.all().filter(([m, t]) => m === i && !this.free(m, t)); },
	hush() { machines.forEach((m, i) => m.hush(U.quiet[i] || this.out(i))); },
	tell(i) { const l = this.holds(i) ? [[...this.solo].map(k => k.split(".").map(Number)).filter(([m]) => m === i).map(([, t]) => t), [...this.own[i]]] : [[], []], [tracks, mutes] = l.map(x => x.sort((a, b) => a - b)); machines[i].send({ op: "soloSet", tracks, mutes }); },
	say() { say([...this.solo].map(k => { const [i, t] = k.split(".").map(Number); return `${models[i].short(t)} ${t + 1}`; }).slice(0, 3).join(" + ") + " ALONE", true); },
	alone(k, on) {
		const [i, t] = k.split(".").map(Number);
		if (on && !this.holds(i)) this.own[i] = new Set(Array.from({ length: models[i].tracks }, (_, x) => x).filter(x => this.muted(i, x)));
		this.solo[on ? "add" : "delete"](k);
		if (!this.solo.size) { this.end(); return; }
		if (![...this.solo].some(x => x.startsWith(i + "."))) this.give(i);
		else this.send(this.machine(i).map(([, x]) => [i, x, !this.solo.has(this.key(i, x))]));
		this.hush(); this.tell(i); this.say(); paint();
	},
	/* the own mutes of a machine again */
	give(i) { const o = this.own[i]; this.own[i] = null; if (o) this.send(this.every(i).map(([, t]) => [i, t, o.has(t)])); },
	/* all sixteen: another page may have muted those with nothing on them too */
	every(i) { return models[i].ready ? Array.from({ length: models[i].tracks }, (_, t) => [i, t]).filter(([, t]) => !this.free(i, t)) : []; },
	end() { const held = this.solo.size; this.solo.clear(); for (const i of [0, 1]) if (this.holds(i)) { this.give(i); this.tell(i); } this.hush(); if (held) { Lcd.clear(); paint(); } },
	/* another project comes in: nothing of the solo goes with it */
	forget() { this.solo.clear(); U.soloKey = false; for (const i of [0, 1]) if (this.holds(i)) { this.own[i] = null; this.tell(i); } this.hush(); },
	/* the project's solo, when it is opened (six Monomachine tracks, six for MIDI, ten more) */
	take(m, { tracks = [], mutes = [] }) {
		const i = machines.indexOf(m), n = l => i ? l.filter(t => t < 6 || t > 11).map(t => t > 11 ? t - 6 : t) : l;
		for (const k of [...this.solo]) if (k.startsWith(i + ".")) this.solo.delete(k);
		n(tracks).forEach(t => this.solo.add(this.key(i, t))); this.own[i] = n(tracks).length ? new Set(n(mutes)) : null;
		U.soloKey = this.solo.size > 0; this.hush(); paint();
	},
	/* M while a solo holds: only the own mute */
	mark(i, t) {
		if (!this.holds(i) || this.free(i, t)) { const on = !this.muted(i, t); this.send([[i, t, on]]); return; }
		const o = this.own[i], on = !o.has(t); o[on ? "add" : "delete"](t); this.tell(i); paint(); say(`${models[i].short(t)} ${t + 1} ${on ? "MUTED" : "ON"} WHEN SOLO ENDS`);
	},
	/* a song's row brings its mutes: they are the own ones now, and the solo is laid over them again */
	rows: [-1, -1],
	row(i, k) {
		if (this.rows[i] === k) return; this.rows[i] = k;
		const d = models[i], r = k >= 0 && this.holds(i) && d.rows[k]; if (!r || r.kind !== "pattern") return;
		this.own[i] = new Set(Array.from({ length: d.tracks }, (_, t) => t).filter(t => i ? Sixteen.muted(r, t) : (r.mutes || []).includes(t)));
		this.send(this.machine(i).map(([, t]) => [i, t, !this.solo.has(this.key(i, t))]), true); this.tell(i);
	},
	/* the machine plays what the solo says, also after a project or a kit came in */
	watch() {
		const now = performance.now(), l = [0, 1].flatMap(i => this.holds(i) && models[i].ready ? this.machine(i).map(([, t]) => [i, t, !this.solo.has(this.key(i, t))]).filter(([, t, on]) => { const q = this.said.get(this.key(i, t)); return models[i].muted(t) !== on && !(q && now - q.at < 700); }) : []);
		if (l.length) this.send(l, true);
	},
	/* ---- the bar: every 16 steps of the longer pattern, and its end ---- */
	step(i, st) {
		if (!this.wait.size || this.timer) return;
		const long = d => d.playing ? d.len * stepMs(d) : 0, lead = long(models[1 - i]) > long(models[i]) ? 1 - i : i, d = models[i];
		if (st < 0) { if (!models.some(x => x.playing)) this.go(); return; }
		if (lead === i && ((st + 1) % 16 === 0 || st + 1 === d.len)) this.timer = setTimeout(() => this.go(), stepMs(d) * .5);
	},
	go() { clearTimeout(this.timer); this.timer = 0; const l = [...this.wait].map(([k, on]) => [...k.split(".").map(Number), on]); this.wait.clear(); this.send(l); Lcd.clear(); },
	/* ---- the page ---- */
	html() {
		const box = i => {
			const d = models[i]; if (!d.ready) return "";
			const l = Array.from({ length: d.tracks }, (_, t) => t), used = l.filter(t => !d.unused(t));
			return `<div class="mh fix"><h2>${NAMES[i]}</h2><span>${this.out(i) ? 0 : used.filter(t => !this.muted(i, t)).length} of ${used.length}</span></div><div class="fill g4 g4x4">${l.map(t => {
				if (d.unused(t)) return `<span class="mk none"><b>${t + 1}</b></span>`;
				const k = this.key(i, t), m = this.muted(i, t) || this.out(i), w = this.wait.has(k);
				return `<button type="button" class="mk${m ? " off" : ""}${w ? " wait" : ""}${this.solo.has(k) ? " solo" : ""}" data-g="mute" data-m="${i}" data-mt="${t}" aria-pressed="${m}" aria-label="${m ? "Unmute" : "Mute"} ${NAMES[i]} track ${t + 1}, ${esc(d.machine(t))}"><span class="f" style="height:${(d.level(t) / 1.27).toFixed(0)}%"></span><span class="a"><b>${t + 1}</b>${ico(m ? K.mute : d.icon(t), 20, 1.5, m ? 16 : 24)}</span><i>${esc(d.machine(t))}</i></button>`;
			}).join("")}</div>`;
		}, key = (a, ic, n, on, label) => btn(a, "", ico(ic, 18) + n, "op" + (on ? " on" : ""), label, on == null ? "" : `aria-pressed="${on}"`);
		return `${box(0)}${box(1)}<div class="keys fix">${key("onBar", K.bar, "On the bar", U.onBar, "Mutes wait for the next bar")}${key("soloKey", K.solo, "Solo", !!U.soloKey, "A tap plays a track alone")}${key("allOn", K.vol, "All on", null, "Every track of both machines on")}</div>`;
	}
};
G.mute = {
	down(e, el) {
		const i = +el.dataset.m, t = +el.dataset.mt, k = Mutes.key(i, t), p = { el, i, t, k, x: e.clientX, y: e.clientY };
		el.classList.add("down");
		if (Mutes.solo.size && !U.soloKey) { p.held = true; Mutes.alone(k, true); }
		else if (!U.soloKey) p.timer = setTimeout(() => { p.held = true; Mutes.alone(k, true); }, Mutes.HOLD);
		return p;
	},
	move(e, p) { if (!p.held && Math.hypot(e.clientX - p.x, e.clientY - p.y) > 40) { clearTimeout(p.timer); p.gone = true; } },
	up(e, p) { clearTimeout(p.timer); p.el.classList.remove("down"); if (p.held) Mutes.alone(p.k, false); else if (!p.gone) Mutes.tap(p.i, p.t); }
};
