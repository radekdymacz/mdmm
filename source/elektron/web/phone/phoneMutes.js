"use strict";
/* The phone version: the mutes of both machines on one page (Mix, Mutes). A tap mutes, a held key is heard alone for as long as
   it is held; with "On the bar" what is tapped waits and goes to both machines half a step before the next bar. A machine
   knows only mutes: solo mutes the others and brings the own mutes back afterwards. */
const Mutes = {
	HOLD: 250,
	said: new Map(),	/* what a machine was just told: it says so itself a moment later */
	wait: new Map(),	/* on the bar: "machine.track" -> muted */
	solo: new Set(), base: null, timer: 0,
	key: (i, t) => i + "." + t,
	muted(i, t) { const q = this.said.get(this.key(i, t)); return q && performance.now() - q.at < 700 ? q.on : models[i].muted(t); },
	/* the tracks that count: with a machine on them */
	all() { return models.flatMap((d, i) => d.ready ? Array.from({ length: d.tracks }, (_, t) => [i, t]).filter(([, t]) => !d.unused(t)) : []); },
	send(list) {
		Wav.muted++;
		list = list.filter(([i, t, on]) => this.muted(i, t) !== on);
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
	allOn() { this.end(); const l = this.all().map(([i, t]) => [i, t, false]); if (!this.later()) { this.wait.clear(); this.send(l); say("ALL TRACKS ON"); return; } this.wait.clear(); for (const [i, t] of l) if (this.muted(i, t)) this.wait.set(this.key(i, t), false); this.count(); },
	/* ---- solo ---- */
	alone(k, on) {
		if (on && !this.base) this.base = new Map(this.all().map(([i, t]) => [this.key(i, t), this.muted(i, t)]));
		this.solo[on ? "add" : "delete"](k);
		if (!this.solo.size) { this.end(); return; }
		/* a track that records the others keeps its mute: that is its recording */
		this.send(this.all().filter(([i, t]) => i || !/^RAM-R/.test(models[i].machine(t))).map(([i, t]) => [i, t, !this.solo.has(this.key(i, t))]));
		say([...this.solo].map(k => { const [i, t] = k.split(".").map(Number); return `${models[i].short(t)} ${t + 1}`; }).slice(0, 3).join(" + ") + " ALONE", true); Choices.save(); paint();
	},
	/* the page was closed while a track was alone: the own mutes again */
	back() { if (!models.every(d => d.ready)) return; const l = U.soloWas; U.soloWas = null; this.send(l.map(([k, on]) => [...k.split(".").map(Number), on])); Choices.save(); },
	forget() { this.solo.clear(); this.base = null; U.soloKey = false; Choices.save(); },
	end() { setTimeout(() => Choices.save()); const b = this.base; this.solo.clear(); this.base = null; if (!b) return; this.send([...b].map(([k, on]) => [...k.split(".").map(Number), on])); Lcd.clear(); },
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
			return `<div class="mh fix"><h2>${NAMES[i]}</h2><span>${used.filter(t => !this.muted(i, t)).length} of ${used.length}</span></div><div class="fill g4 g4x4">${l.map(t => {
				if (d.unused(t)) return `<span class="mk none"><b>${t + 1}</b></span>`;
				const k = this.key(i, t), m = this.muted(i, t), w = this.wait.has(k);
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
