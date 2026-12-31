"use strict";
/* The phone version: the mutes of both machines on one page (Mix, Mutes). A tap mutes, a held key is heard alone for as long as
   it is held; with "On the bar" what is tapped waits and goes to both machines half a step before the next bar. Our engine
   keeps a solo beside the mutes, so the mutes stay the person's or the song row's. */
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
	allOn() { this.end(); this.send([0, 1].flatMap(i => models[i].ready ? Array.from({ length: models[i].tracks }, (_, t) => [i, t, false]) : []).filter(([i, t]) => models[i].unused(t))); const l = this.all().map(([i, t]) => [i, t, false]); if (!this.later()) { this.wait.clear(); this.send(l); say("ALL TRACKS ON"); return; } this.wait.clear(); for (const [i, t] of l) if (this.muted(i, t)) this.wait.set(this.key(i, t), false); this.count(); },
	/* ---- solo ---- one for both machines: a machine with a solo track plays only that one (its engine keeps the solo, soloSet, also in
	   the project), a machine without one is silent as a whole. No mute changes */
	holds(i) { return [...this.solo].some(k => k.startsWith(i + ".")); },
	/* silent because the solo is on the other machine */
	out(i) { return this.solo.size > 0 && !this.holds(i); },
	/* not heard, by a mute or the solo: such a track looks dim on every page; the Mute keys show the own mute. A track that records the others keeps its mute in a solo: that is its recording */
	silent(i, t) { return this.out(i) || (this.holds(i) && (i || !/^RAM-R/.test(models[i].machine(t))) ? !this.solo.has(this.key(i, t)) : this.muted(i, t)); },
	hush() { machines.forEach((m, i) => m.hush(U.quiet[i] || this.out(i))); },
	/* mutes: the person's; the engine takes them when a solo begins */
	tell(i) {
		const tracks = [...this.solo].map(k => k.split(".").map(Number)).filter(([m]) => m === i).map(([, t]) => t).sort((a, b) => a - b);
		machines[i].send({ op: "soloSet", tracks, mutes: tracks.length ? Array.from({ length: models[i].tracks }, (_, t) => t).filter(t => this.muted(i, t)) : [] }); Wav.muted++;
	},
	say() { say([...this.solo].map(k => { const [i, t] = k.split(".").map(Number); return `${models[i].short(t)} ${t + 1}`; }).slice(0, 3).join(" + ") + " ALONE", true); },
	alone(k, on) {
		this.solo[on ? "add" : "delete"](k);
		this.tell(+k.split(".")[0]); this.hush(); if (this.solo.size) this.say(); else Lcd.clear(); paint();
	},
	end() { if (!this.solo.size) return; const l = [0, 1].filter(i => this.holds(i)); this.solo.clear(); l.forEach(i => this.tell(i)); this.hush(); Lcd.clear(); paint(); },
	/* another project comes in: nothing of the solo goes with it */
	forget() { U.soloKey = false; this.end(); },
	/* the project's solo, when it is opened (six Monomachine tracks, six for MIDI, ten more) */
	take(m, { tracks = [] }) {
		const i = machines.indexOf(m);
		for (const k of [...this.solo]) if (k.startsWith(i + ".")) this.solo.delete(k);
		(i ? tracks.filter(t => t < 6 || t > 11).map(t => t > 11 ? t - 6 : t) : tracks).forEach(t => this.solo.add(this.key(i, t)));
		U.soloKey = this.solo.size > 0; this.hush(); paint();
	},
	/* M: the own mute, which counts once a solo ends */
	mark(i, t) {
		const on = !this.muted(i, t); this.send([[i, t, on]]);
		if (this.solo.size) say(`${models[i].short(t)} ${t + 1} ${on ? "MUTED" : "ON"} WHEN SOLO ENDS`);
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
			return `<div class="mh fix"><h2>${NAMES[i]}</h2><span>${this.out(i) ? 0 : used.filter(t => !this.silent(i, t)).length} of ${used.length}</span></div><div class="fill g4 g4x4">${l.map(t => {
				if (d.unused(t)) return `<span class="mk none"><b>${t + 1}</b></span>`;
				const k = this.key(i, t), m = this.silent(i, t), w = this.wait.has(k);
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
