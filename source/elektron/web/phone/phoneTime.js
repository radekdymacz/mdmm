"use strict";
/* The phone version: time. Tap tempo, the click, a bar before a recording starts, a first hit that starts it, and Erase.
   The click is the machine's own (elektronData/mdClick.h, in the audio thread, after the machine: nothing records it); here
   it is only told what to do. Packets: webWire.h, toMachine Click, CountIn and Later. */
const Time = {
	TICKS: { "1X": 6, "2X": 3, "3/2X": 4, "3/4X": 8 },
	/* ---- the click: from the machine on the screen, or the other one where that one is silent ---- */
	sent: ["", ""],
	even() {
		const front = U.quiet[U.mach] ? 1 - U.mach : U.mach;
		machines.forEach((m, i) => {
			const d = models[i], P = d.d.patterns[d.now], n = this.TICKS[P && (P.tempoMultiplier || P.multiplier)] || 6, on = U.click && i === front ? 1 : 0, k = on + "." + n;
			if (!m.node || this.sent[i] === k) return;
			this.sent[i] = k; m.toMachine([Uint8Array.of(72, on, n)]);
		});
	},
	/* ---- the bar before a recording ---- */
	from: 0, until: 0, turn: 0, beats: [],
	get counting() { return performance.now() < this.until; },
	/* packets that start the machines, on a count-in: they wait inside the machines, and both let go on the same sample */
	hold(packets, i, bpm) {
		const c = new Uint8Array(7); c[0] = 74; c[1] = 4; c[2] = i === (U.quiet[U.mach] ? 1 - U.mach : U.mach) ? 1 : 0;
		new DataView(c.buffer).setUint32(3, Math.round(44100 * 60 / bpm), true);
		return [c, ...packets.map(p => { const l = new Uint8Array(p.length + 1); l[0] = 76; l.set(p, 1); return l; })];
	},
	start(bpm) {
		const ms = 60000 / bpm, now = performance.now(); this.from = now; this.until = now + 4 * ms + 30;
		this.beats.forEach(clearTimeout); this.beats = [4, 3, 2, 1].map((n, i) => setTimeout(() => { say(`RECORDING IN ${n}`, true); }, i * ms));
		this.beats.push(setTimeout(() => { say("RECORDING"); }, 4 * ms));
		paint();
	},
	/* the wait is given up: what was held goes in, and the stop right after it */
	cancel() { if (!this.counting) return; this.until = 0; this.later = []; this.beats.forEach(clearTimeout); Lcd.clear(); for (const m of machines) m.toMachine([new Uint8Array(7).fill(74, 0, 1)]); },
	/* ---- a first hit that starts: heard at once, written on step 1 after that step has played, so it doesn't sound twice ---- */
	going: false, later: [],
	get waiting() { return !!U.first && S().rec && !D().playing && !this.counting && !this.going; },
	first() { this.going = true; Keep.drop(); say("RECORDING"); transport(true, true).then(r => { if (!r || !r.ok) this.done(); else setTimeout(() => this.done(), 1500); }); },
	/* the last half step of the count-in already belongs to step 1 */
	get near() { return this.counting && this.until - performance.now() < .6 * stepMs(D()) + 30; },
	/* write now, or once step 1 is over */
	after(run) { if (this.going || this.counting) this.later.push(run); else run(); },
	done() { this.going = false; for (const f of this.later.splice(0)) f(); },
	/* ---- tap tempo: the average of up to five taps; two seconds without one begin anew ---- */
	taps: [],
	tap() {
		const n = performance.now(), l = this.taps;
		if (l.length && n - l[l.length - 1] > 2000) l.length = 0;
		l.push(n); if (l.length > 5) l.shift();
		clearTimeout(this.tapEnd); this.tapEnd = setTimeout(() => { l.length = 0; paint(); }, 2000);
		if (l.length > 1) {
			const bpm = clamp(Math.round(60000 * (l.length - 1) / (n - l[0])), 30, 300);
			value("t").set(bpm, this.tapG); say("TAPPED " + bpm);
		} else { this.tapG = mc().gesture(); say("TAP ON"); }
		paint();
	},
	keys() {
		const on = (f, ic, n, label) => btn("time", f, ico(ic, 18) + `<span>${n}</span>`, "op" + (U[f] ? " on" : ""), label, `aria-pressed="${!!U[f]}"`), n = Math.min(4, this.taps.length);
		return `<button type="button" class="tapk" data-g="tap" aria-label="Tap the tempo">Tap<span>${"<i class=\"on\"></i>".repeat(n)}${"<i></i>".repeat(4 - n)}</span></button><div class="keys fix tk3">${on("click", K.click, "Click", "Click on every beat")}${on("count", K.count, "Count-in", "A bar of clicks before a recording")}${on("first", K.first, "First hit starts", "The first hit starts the recording")}</div>`;
	},
	/* ---- Erase: while it is held, what the chosen track (or the pads that are held with it) plays goes, step by step ---- */
	erase: null,
	rub(i, t = S().tr) {
		const d = D(), m = d.marks(t); if (i < 0 || i >= d.len) return;
		if (d.mm) { if (m.trig.has(i) || m.off.has(i)) d.setStep(t, i, null, Take.id()); } else if (m.trig.has(i)) d.mark("trig", t, i, false, Take.id());
	},
	step(st) {
		if (st >= 1 && (this.going || this.later.length)) { this.until = 0; this.done(); }
		if (!this.erase || st < 0) return; const l = this.erase.size ? this.erase : [S().tr];
		for (const t of l) this.rub((st + 1) % D().len, t);
	},
	/* pads that are held with Erase: those tracks instead of the chosen one */
	pad(t, was) { if (!this.erase) return false; if (was != null) this.erase.delete(was); if (t != null) { this.erase.add(t); this.rub(nearStep().s, t); say(`ERASING TRACK ${t + 1}`, true); } return true; }
};
G.tap = { down(e, el) { el.classList.add("down"); Time.tap(); return { el }; }, move() { }, up(e, p) { p.el.classList.remove("down"); } };
G.erase = {
	down(e, el) { el.classList.add("down"); Time.erase = new Set(); Take.last = 0; Time.rub(nearStep().s); say(`ERASING TRACK ${S().tr + 1}`, true); return { el, at: performance.now() }; },
	move() { }, up(e, p) { p.el.classList.remove("down"); Time.erase = null; Take.last = 0; if (performance.now() - p.at < 250) say("HOLD IT: HITS GO AS THEY PASS"); else Lcd.letGo(); }
};
