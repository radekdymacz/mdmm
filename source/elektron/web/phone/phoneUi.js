"use strict";
/* The phone version's screens, part 1: what is on the screen (state), how it gets there (paint), the display, playing,
   recording, and every gesture. Part 2 (phonePages.js) draws the pages. A page is a string of HTML; paint() makes the
   screen like it, element by element, so an element under a finger stays the same element. What moves with the music
   (the playing step, hits) is set on the elements directly (live()), never through a page's string. */
const $ = s => document.querySelector(s), $$ = s => document.querySelectorAll(s);
const esc = s => String(s).replace(/[&<>"]/g, c => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" })[c]);
const ico = (d, s = 20, w = 1.7, vb = 16) => `<svg class="i" aria-hidden="true" viewBox="0 0 ${vb} ${vb}" width="${s}" height="${s}" stroke-width="${w}"><path d="${d}"/></svg>`;
const line = (d, w = 3, c = "currentColor") => `<svg class="g" aria-hidden="true" viewBox="0 0 200 100" preserveAspectRatio="none"><path d="${d}" stroke="${c}" stroke-width="${w}"/></svg>`;
const NAMES = ["Machinedrum", "Monomachine"], calm = () => matchMedia("(prefers-reduced-motion: reduce)").matches;

/* the desktop editors' tables name knobs as they are; each machine's own choices on the screen live here. The person sees one list of
   tracks (phoneTracks.js): what is about the place in the pattern or the song is the same for both */
const fresh = mm => ({ tr: 0, sec: mm ? "flt" : "syn", sel: -1, lane: -1, at: -1, hold: -1, also: [], over: 0, bar: 0, view: "steps", way: "pads", tool: "trig", roll: false, bend: false, lfo: 0, fx: 0, mx: -1, my: -1, trail: [], note: null, bank: -1, kits: -1, chain: null, rec: false,
	root: 0, scale: "Minor", hex: false, chord: false, arp: false, arpWay: 0, rate: 1, oct: mm ? 3 : 0, roll0: null, row: 0 });
const U = { mach: 0, top: "seq", song: "rows", grip: null, page: "", sheet: "", drawer: "pats", menu: false, sync: true, click: false, count: false, first: false, onBar: false, soloKey: false, mix: "levels", quiet: [false, false], swiped: "", ms: [fresh(false), fresh(true)] };
for (const k of ["view", "bar", "bank", "row", "chain", "rec"]) Object.defineProperty(U.ms[1], k, { enumerable: true, get: () => U.ms[0][k], set: v => { U.ms[0][k] = v; } });
const machines = [], models = [];
const S = () => U.ms[U.mach], D = () => models[U.mach], mc = () => machines[U.mach], isMM = () => U.mach === 1;
/* the four places, and the pages behind them. The chosen track is the same in all of them */
const TOPS = ["seq", "sound", "mix", "song"], UP = { chan: "", master: "", sampler: "", pick: "" };
/* the whole screen: the bar round the page has the page's colour. As an app from the home screen, an iPhone that lets the page
   under its status bar gives it a height that is too short by that bar; the page then takes the rest itself */
const Screen = {
	colour() { const c = getComputedStyle(app).getPropertyValue("--bg").trim(); document.documentElement.style.background = document.body.style.background = c; document.querySelector("meta[name=theme-color]").content = c; },
	fit() {
		const p = document.createElement("div"); p.style.cssText = "position:fixed;visibility:hidden;padding-top:env(safe-area-inset-top,0px)"; document.body.append(p);
		const top = p.offsetHeight, short = screen.height - document.documentElement.clientHeight; p.remove();
		document.documentElement.classList.toggle("short", top > 19 && innerHeight > innerWidth && innerWidth === screen.width && Math.abs(short - top) < 5);
	}
};
const landscape = () => innerWidth > innerHeight && innerHeight <= 560;

/* choices that stay between visits (the music itself: phoneHost.js) */
const Choices = {
	keys: ["tr", "sec", "over", "roll", "bend", "mx", "my", "root", "scale", "hex", "chord", "arp", "arpWay", "rate", "oct"],
	load() { try { const k = JSON.parse(localStorage.getItem("mdmm-phone") || "{}"); (k.ms || []).forEach((o, i) => { for (const n of this.keys) if (o && o[n] !== undefined) U.ms[i][n] = o[n]; }); if (k.mach === 1) U.mach = 1; if (k.tracks) Tracks.kept = k.tracks; for (const n of ["click", "count", "first", "onBar"]) U[n] = !!k[n]; if (k.mix === "mutes") U.mix = k.mix; if (k.wav) U.wav = k.wav; U.quiet = (k.quiet || [false, false]).map(Boolean); if (U.quiet[0] && U.quiet[1]) U.quiet = [false, false]; } catch (_) { /* none */ } },
	save() { try { localStorage.setItem("mdmm-phone", JSON.stringify({ mach: U.mach, tracks: Tracks.kept, click: U.click, count: U.count, first: U.first, onBar: U.onBar, wav: U.wav, mix: U.mix, quiet: U.quiet, ms: U.ms.map(s => Object.fromEntries(this.keys.map(n => [n, s[n]]))) })); } catch (_) { /* a page without storage */ } }
};

/* light or dark: one key sets both machines, and the computer's pages of the same site have the same choice (their names for it). Until
   it is pressed the page is light */
const Look = {
	names: [["mddesk.plate", "mk1", "mk2"], ["mmeditor.plate", "mk2", "mk2d"]], now: [null, null],
	load() { this.now = this.names.map(([k, light, dark]) => { try { const v = localStorage.getItem(k); return v === light ? true : v === dark ? false : null; } catch (_) { return null; } }); },
	light() { return this.now[0] ?? this.now[1] ?? true; },
	set(on) { this.now = [on, on]; this.names.forEach(([k, light, dark]) => { try { localStorage.setItem(k, on ? light : dark); } catch (_) { /* a page without storage */ } }); paint(); }
};

/* ---------- the screen ---------- */
function same(el, to) {
	for (const a of [...el.attributes]) if (!to.hasAttribute(a.name)) el.removeAttribute(a.name);
	for (const a of to.attributes) if (el.getAttribute(a.name) !== a.value) el.setAttribute(a.name, a.value);
	children(el, to);
}
function children(el, to) {
	let a = el.firstChild, b = to.firstChild;
	while (b) {
		const next = b.nextSibling;
		if (!a) { el.appendChild(b); b = next; continue; }
		const after = a.nextSibling;
		if (a.nodeType !== b.nodeType || a.nodeName !== b.nodeName || (a.nodeType === 1 && a.getAttribute("data-k") !== b.getAttribute("data-k"))) el.replaceChild(b, a);
		else if (a.nodeType === 1) { if (a.nodeName === "svg" ? a.outerHTML !== b.outerHTML : true) same(a, b); }
		else if (a.nodeValue !== b.nodeValue) a.nodeValue = b.nodeValue;
		a = after; b = next;
	}
	while (a) { const n = a.nextSibling; el.removeChild(a); a = n; }
}
const shown = new Map();
function put(sel, html) {
	if (shown.get(sel) === html) return false;
	shown.set(sel, html);
	const t = document.createElement("template");
	t.innerHTML = html;
	children($(sel), t.content);
	return true;
}
let queued = 0;
function paint() { if (!queued) queued = requestAnimationFrame(() => { queued = 0; paintNow(); }); }
function paintNow() {
	const app = $("#app"), land = landscape();
	const cls = [isMM() ? "mm" : "md", Look.light() ? "lt" : "dk", land ? "land" : "", Keep.on && !recording() ? "keeping" : ""].filter(Boolean).join(" ");
	if (app.className !== cls) { app.className = cls; Screen.colour(); }
	const s = S(), d = D(); Tracks.named = null;
	s.tr = clamp(s.tr, 0, d.tracks - 1);
	put("#top", Pages.header());
	put("#page", d.ready ? land ? Pages.wide() : Pages[U.page || U.top]() : `<p class="fill c" style="font:500 18px var(--sans)">Starting the ${NAMES[U.mach]}…</p>`);
	if (put("#lcd", lcdHtml())) Lcd.fit();
	put("#tabs", Pages.tabs());
	put("#over", Pages.over());
	live(true);
	Pages.after(); Time.even();
}
/* another page: it grows out of the place touched; a track or a tab comes from its side */
function go(page, set, how) {
	const from = U.page, into = !how && page !== from ? (page && (UP[page] === from || !from) ? "in" : "out") : how;
	quiet();
	Tracks.home(); U.page = page; U.menu = false; U.sheet = ""; U.grip = null; for (const s of U.ms) { s.hold = -1; s.also = []; } U.swiped = "";
	if (set) Object.assign(S(), set);
	Lcd.clear();
	if (page !== from) { shown.delete("#page"); $("#page").textContent = ""; }
	paintNow(); Choices.save();
	move(into);
}
function move(how) {
	const el = $("#page");
	if (!el.animate || calm() || !how) { if (el.animate && how) el.animate([{ opacity: .4 }, { opacity: 1 }], 120); return; }
	const ease = "cubic-bezier(.2,.85,.25,1)", r = el.getBoundingClientRect(), o = `${Math.round((at.x ?? innerWidth / 2) - r.left)}px ${Math.round((at.y ?? innerHeight / 2) - r.top)}px`;
	if (how === "in") el.animate([{ transform: "scale(.25)", opacity: 0, transformOrigin: o }, { opacity: 1, offset: .4, transformOrigin: o }, { transform: "none", opacity: 1, transformOrigin: o }], { duration: 340, easing: ease });
	else if (how === "out") el.animate([{ transform: "scale(1.08)", opacity: .2 }, { transform: "none", opacity: 1 }], { duration: 240, easing: ease });
	else el.animate([{ transform: `translateX(${how === "left" ? 70 : -70}px)`, opacity: 0 }, { transform: "none", opacity: 1 }], { duration: 260, easing: ease });
}
const at = { x: null, y: null };	/* the last touch */

/* ---------- the display ---------- */
const Lcd = {
	text: "", timer: 0, held: false,
	/* hold: while the finger is down; else it goes after two seconds */
	say(t, hold) { this.text = t; clearTimeout(this.timer); this.held = !!hold; this.wide = 0; if (!hold) this.timer = setTimeout(() => this.clear(), 2000); put("#lcd", lcdHtml()); this.fit(); if (U.sheet) put("#over", Pages.over()); live(true); },
	/* one line if it fits beside the keys, else two small ones, else as small as it takes */
	wide: 0,
	fit() { const e = $("#lcd .ms"), k = $("#lcd [data-d=kits]"); if (k) { k.style.fontSize = ""; for (let n = 11; n > 8 && k.scrollWidth > k.clientWidth; n--) k.style.fontSize = n + "px"; } if (!e || !this.text) return; const over = () => e.scrollWidth > e.clientWidth || e.scrollHeight > 34; for (let n = this.wide + 1; n < 4 && over(); n++) { this.wide = n; put("#lcd", lcdHtml()); } },
	letGo() { if (this.held) this.say(this.text); },
	clear() { clearTimeout(this.timer); if (this.text) { this.text = ""; this.held = false; paint(); } }
};
/* Mix > Levels: how loud each track is now, drawn past the pages' strings. Both machines are asked, only while the page
   shows; the desk forgets it on "ready", so it is asked again when nothing comes. No tracks in the answer: no meters */
const Meters = {
	FLOOR: 48, FALL: 40,	/* dB in view; dB a second */
	on: false, at: [0, 0], frame: 0, last: 0, to: [[], []], db: [[], []],
	get shown() { return U.top === "mix" && !U.page && U.mix !== "mutes" && !document.hidden; },
	want() {
		const on = this.shown, now = performance.now();
		if (on !== this.on) { this.on = on; if (!on) for (const m of machines) if (m.desk) m.send({ op: "mixMeters", on: false }); this.at = [-1e9, -1e9]; this.to = [[], []]; this.db = [[], []]; }
		if (on) machines.forEach((m, i) => { if (models[i].ready && now - this.at[i] > 1500) { this.at[i] = now; m.send({ op: "mixMeters", on: true }); } });
	},
	hear(m, tracks) {
		if (!this.on || !tracks) return;
		const i = machines.indexOf(m), db = this.db[i]; if (m.quiet) tracks = tracks.map(() => -96);
		this.at[i] = performance.now(); this.to[i] = tracks; tracks.forEach((x, t) => { if (!(db[t] >= x)) db[t] = x; });
		if (!this.frame) { this.last = this.at[i]; this.frame = requestAnimationFrame(() => this.draw()); }
	},
	draw() {
		const now = performance.now(), fall = Math.min(.1, (now - this.last) / 1000) * this.FALL; this.last = now; this.frame = 0;
		let moves = false;
		for (const e of $$("#page [data-mt]")) {
			const [i, t] = e.dataset.mt.split("."), x = this.db[i][t] ?? -96, v = Math.max(0, Math.min(1, 1 + x / this.FLOOR)).toFixed(3);
			if (e._v !== v) { e._v = v; e.style.setProperty("--l", v); }
			if (x > -this.FLOOR) moves = true;
		}
		this.db = this.db.map((l, i) => l.map((x, t) => Math.max(x - fall, now - this.at[i] < 300 ? this.to[i][t] : -96)));
		if (moves && this.on) this.frame = requestAnimationFrame(() => this.draw());
	}
};
const say = (t, hold) => Lcd.say(t, hold);
/* the two machines on different patterns: said once it lasts, not while one of them is a moment later */
const Apart = {
	since: 0,
	get text() {
		const [a, b] = models;
		if (!U.sync || !a.ready || !b.ready || a.now === b.now || models.some(d => d.ahead || d.chosen !== d.now)) { this.since = 0; return ""; }
		if (!this.since) { this.since = performance.now(); setTimeout(paint, 1200); }
		return performance.now() - this.since < 1000 ? "" : `DRUMS ${patName(a.now)}  SYNTHS ${patName(b.now)}`;
	}
};
/* a mark at what has changes that are not saved */
const unsaved = d => d.edited ? '<i class="ud" role="img" aria-label="changed, not saved"></i>' : "";
function lcdHtml() {
	const d = D(), s = S(), on = d.playing || Time.counting, q = d.queued;
	const kit = d.kitName ? "K" + String(d.kit + 1).padStart(2, "0") + " " + d.kitName : "KIT " + (d.kit + 1);
	const mid = Lcd.text ? `<span class="ms${["", " two", " two s", " two xs"][Lcd.wide || 0]}">${esc(Lcd.text)}</span>`
		: `<span class="l1"><span data-d="pats">${patName(d.pat)}${d.songMode ? " S" : ""}</span><span class="bt"><i></i><i></i><i></i><i></i><span class="ps">--.--</span></span></span><span class="l2"><span data-d="kits">${d.pat !== d.now ? patName(d.now) + " STILL PLAYS" : q >= 0 && q !== d.pat ? "NEXT " + patName(q) : Apart.text || unsaved(d) + esc(kit)}</span><span data-d="time">${Math.round(d.bpm * 10) / 10} BPM</span></span>`;
	return `<button class="pl c" type="button" data-a="play" aria-label="${on ? "Stop" : Song.shown && Song.count ? "Play the song" : "Play"}"><svg viewBox="0 0 20 20" width="22" height="22" aria-hidden="true"><path d="${on ? "M3 3h14v14H3z" : "M4 2 18 10 4 18z"}" fill="currentColor"/></svg></button>
<div class="lcd row"><button class="tx" type="button" data-a="display" aria-label="Pattern, kit and tempo">${mid}</button>${recording() ? `<button class="er c" type="button" data-g="erase" aria-label="Erase: hold it, and the track's hits go as they pass">${ico(K.erase, 20)}</button>` : ""}</div>
<button class="rc c${s.rec ? " on" : ""}" type="button" data-a="rec" aria-label="Record" aria-pressed="${s.rec}"><i></i></button>`;
}

/* ---------- what moves with the music ---------- */
let lastStep = -1, stepAt = 0;
function live(again) {
	Meters.want();
	const d = D(), st = d.step, s = S();
	if (!Lcd.text) {
		const ps = $("#lcd .ps"), t = st < 0 ? "--.--" : String((st >> 4) + 1).padStart(2, "0") + "." + String((st & 15) + 1).padStart(2, "0");
		if (ps && ps.textContent !== t) ps.textContent = t;
		$$("#lcd .bt i").forEach((e, i) => e.classList.toggle("on", st >= 0 && ((st >> 2) & 3) === i));
	}
	for (const e of $$("#page [data-s]")) e.classList.toggle("now", st >= 0 && +e.dataset.s === st);
	const ph = $("#page .ph"); if (ph) { ph.style.left = Pages.KEYS + st * Pages.SW + "px"; ph.style.display = st < 0 ? "none" : ""; }
	if (again) for (const p of Touch.pads.values()) { const e = $(`#page [data-t="${p.t}"].pad`); if (e) { e.classList.add("down"); if (p.bent) e.classList.add("bent"); } }
	if (again) for (const q of Touch.by.values()) if (q.kind === "val") q.el.classList.add("hold2");
	if (d.ready && isMM()) {
		const held = new Set(Touch.held()), now = new Set(st >= 0 && !Mutes.silent(1, s.tr) ? d.notes(s.tr).filter(n => st >= n.s && st < n.s + n.len).map(n => n.n) : []);
		for (const e of $$("#page .cell, #over .cell")) { const n = +e.dataset.n, on = held.has(n); e.classList.toggle("on", on); e.classList.toggle("echo", !on && now.has(n)); }
	}
	follow(st);
	for (const e of $$('#page [data-a="bar"]')) e.classList.toggle("runs", st >= 0 && +e.dataset.v === st >> 4);
	const strip = d.songMode && d.playing && d.d.telemetry && $("#page .strip"); if (strip && +strip.dataset.row !== d.d.telemetry.songRow) paint();
	if (d.songMode) { const now = Song.shown ? Song.playing() : -1; for (const e of $$("#page [data-row-now]")) e.classList.toggle("now", +e.dataset.rowNow === now); }
}
/* Sound while it plays: a locked value shows the playing step's, as long as it is heard (to the track's next hit), then its own again.
   A value under a finger shows its own: that is what the finger changes */
function follow(st) {
	const d = D(), els = U.top === "sound" && !U.page && S().at < 0 ? $$('#page .ln[data-v^="p."]') : []; if (!els.length || !d.ready) return;
	const t = S().tr, l = d.locks(t), on = d.marks(t).trig, any = s => on.has(s) || d.mm && [...l.values()].some(x => x.has(s)); let s = Mutes.silent(U.mach, t) ? -1 : st;
	while (s >= 0 && !any(s)) s--;
	const fingers = [...Touch.by.values()], held = new Set(fingers.filter(q => q.kind === "val").map(q => q.p.id)), drawn = fingers.some(q => q.kind === "curve");
	const shown = id => { const [, a, b] = id.split(".").map(Number); return s < 0 || a !== t || drawn || held.has(id) || !l.has(b) ? null : l.get(b).get(s) ?? null; };
	let turned = false;
	for (const e of els) {
		const x = shown(e.dataset.v); if (x == null && !e._lk) continue;
		const v = value(e.dataset.v), y = x ?? v.get(), f = v.fmt(y), n = e.querySelector(".v"); e._lk = x != null; turned = true;
		if (n.textContent !== f) n.textContent = f;
		e.querySelector(".br u").style.cssText = lineBar(v, y);
	}
	const c = turned && Pages.curveNow, box = c && $('#page [data-g="curve"]'); if (!box) return;
	const v = c.ids.map(value), g = graph(c.ed, v.map((x, i) => shown(c.ids[i]) ?? x.get()), v.map(x => x.name.split(" ").pop())), pts = box.querySelectorAll(".pt");
	box.querySelector("path").setAttribute("d", g.d); g.pts.forEach((p, i) => { if (pts[i]) pts[i].style.cssText = `left:${p.x.toFixed(1)}%;top:${p.y.toFixed(1)}%`; });
}
/* m.beat: when a step began, as a clock that runs evenly. The news of a step comes some ms late, never early: an early one counts more */
function beat(m, d, st) {
	const ms = stepMs(d), n = performance.now();
	if (st < 0) { m.beat = null; return; }
	if (m.beat == null) { m.beat = n; return; }
	const k = Math.round((n - m.beat) / ms), off = n - m.beat - k * ms;
	m.beat = Math.abs(off) > .35 * ms ? n : m.beat + k * ms + off * (off < 0 ? .5 : .05);
}
/* how fast a roll and the arpeggio go: their name and how many steps each hit takes */
const RATES = [["1/8", 2], ["1/16", 1], ["1/32", .5], ["1/16T", 2 / 3]], rate = () => (RATES[S().rate] || RATES[1])[1];
/* the hits of a roll, on the pattern's own beats while it plays, else even from the first hit; answers with what ends it */
function rolling(run) {
	let at = performance.now(), timer = 0;
	const next = () => {
		const d = D(), m = mc(), one = stepMs(d), ms = one * rate(), now = performance.now(), from = m.beat - Math.max(0, m.wasStep) % 4 * one;	/* the beat this step is in */
		at = d.playing && m.beat != null ? from + (Math.floor((at - from) / ms + .5) + 1) * ms : at + ms;
		if (at < now - ms) at = now;	/* the page slept */
		timer = setTimeout(() => { run(); next(); }, Math.max(0, at - now));
	};
	next();
	return () => clearTimeout(timer);
}
/* a new step: the tracks that play on it light up */
function onStep(m, t) {
	const i = machines.indexOf(m), d = models[i];
	Sync.row(d, t.playing && d.songMode ? t.songRow : -1);
	const st = t.playing ? t.step : -1;
	if (m.wasStep === st && m.wasOn === t.playing) return;
	if (m.wasOn !== t.playing) paint();
	Take.step(m, st); m.wasStep = st; m.wasOn = t.playing; Take.watch(); m.stepAt = performance.now(); beat(m, d, st);
	Sync.step(); Mutes.step(i, st);
	if (st >= 0 && d.ready && !Mutes.out(i)) for (const e of $$(`#page [data-tk^="${i}."]`)) { const tr = +e.dataset.tk.split(".")[1]; if (d.marks(tr).trig.has(st) && !Mutes.silent(i, tr)) flash(e); }
	if (i !== U.mach) return;
	Time.step(st); Song.tick(d, t);
	live();
}
function flash(e) {
	const c = "hit";
	e.classList.add(c); clearTimeout(e._f); e._f = setTimeout(() => e.classList.remove(c), 110);
}

/* ---------- time: a hit between two steps goes to the nearest one ---------- */
const stepMs = d => 15000 / d.bpm / ({ "2X": 2, "3/4X": .75, "3/2X": 1.5 }[d.P && (d.P.tempoMultiplier || d.P.multiplier)] || 1);
/* {s: the step, wait: ms until it is over (a trig written before its step is played would sound twice)} */
function nearStep() {
	const d = D(), m = mc(), ms = stepMs(d), f = (performance.now() - (m.stepAt || 0)) / ms;
	if (!d.playing) return { s: 0, wait: 0 };
	return f > .55 && f < 1.5 ? { s: (d.step + 1) % d.len, wait: Math.max(0, (1 - f) * ms) + 40 } : { s: Math.max(0, d.step), wait: 0 };
}
const later = (ms, run) => ms > 0 ? setTimeout(run, ms) : run();
/* a take is one undo step for each round of the pattern (16 steps at least), and a rest ends a step too. While a machine records, Undo
   stays inside the take: `takeFrom`, the undo steps there were when it began, or right after a new beat in it */
const Take = {
	g: 0, last: 0, round: 0, mach: -1, rub: null,
	/* the round a hit belongs to now: one that comes early, for step 1, is the next one's; before the start it is the first one's */
	at() { const d = D(), m = mc(); return d.playing ? m.starts * 1e5 + Math.floor((m.rounds + (nearStep().s < d.step ? 1 : 0)) / Math.ceil(16 / d.len)) : ((m.starts || 0) + 1) * 1e5; },
	id() {
		this.watch(); const n = performance.now(), same = this.mach === U.mach, r = same ? Math.max(this.at(), this.round) : this.at();
		/* Erase: one press is one step, however long it is held (each press has a set of its own) */
		if (Time.erase ? Time.erase !== this.rub : !same || n - this.last > 2500 || r !== this.round) this.g = mc().gesture();
		this.rub = Time.erase;
		this.round = r; this.mach = U.mach; this.last = n; return this.g;
	},
	/* a new step of the machine: its rounds since the start */
	step(m, st) { if (st < 0) return; if (!m.wasOn) { m.starts = (m.starts || 0) + 1; m.rounds = 0; } else if (st < m.wasStep) m.rounds++; },
	watch() { machines.forEach((m, i) => { const on = U.ms[i].rec && (models[i].playing || Time.going || Time.counting); if (on && !m.taking) m.takeFrom = Undos(i); m.taking = on; }); },
	/* a new beat or a copy in the middle of it: what was before stays out of reach */
	anew(who) { for (const i of who) if (machines[i].taking) machines[i].takeFrom = Undos(i); },
	/* nothing of the take is left to undo; undoing: undos still on their way */
	over(i, n) { const m = machines[i]; return m.taking && n <= m.takeFrom; }
};
Words.take = () => Take.g;
const recording = () => S().rec && (D().playing || Time.going || Time.near);

/* ---------- transport ---------- */
/* Both machines as one: they start and stop together, on the same sample, and have one tempo. */
const Sync = {
	bpm: 0, timer: 0, turn: 0,
	get other() { return machines[1 - U.mach]; },
	/* a machine's documents changed: a tempo that one of them got (a song row, undo, a project) goes to the other */
	changed() { if (U.sync && !this.timer) this.again(250); },	/* not put off by the next change: at the start they come for ten seconds */
	again(ms) { clearTimeout(this.timer); this.timer = setTimeout(() => this.even(), ms); },
	/* a tempo counts as new only when a machine's own number moved: one that is still on its way to the shared tempo is not
	   news. The first shared tempo is the Machinedrum's (the Monomachine starts at 120 whatever its content) */
	seen: [0, 0], hold: 0, lead: 0,
	even() {
		clearTimeout(this.timer); this.timer = 0;
		if (!U.sync) return;
		if (!models.every((m, i) => m.ready && machines[i].node && m.tempo)) { this.again(500); return; }	/* still starting */
		const wait = this.hold - performance.now();
		if (wait > 0) { this.again(wait); return; }	/* a finger is on it */
		const b = models.map(m => Math.round(m.tempo)), news = i => this.seen[i] && b[i] !== this.seen[i] && b[i] !== this.bpm;
		if (!this.bpm) this.bpm = b[this.lead]; else for (const i of [1 - U.mach, U.mach]) if (news(i)) this.bpm = b[i];
		this.seen = b;
		const late = b.map((x, i) => i).filter(i => b[i] !== this.bpm);
		for (const i of late) { const m = machines[i], was = Undos(i); m.send({ op: "tempo", bpm: this.bpm, g: Order.key }).then(() => { if (was <= (m.floor || 0)) m.floor = Undos(i); }); }	/* floor: a step nobody made is none to undo */
		if (late.length) this.again(800);
	},
	/* a row of the Machinedrum's song begins: with a tempo of its own, that is the tempo from there on, on both */
	row(d, i) {
		if (d.mm || d.rowNow === i) return;
		d.rowNow = i;
		const r = i >= 0 && d.song && d.song.rows[i];
		if (r && r.tempo && r.tempo !== d.tempo) { d.m.rowTempo = r.tempo; this.even(); paint(); }
	},
	/* the Monomachine takes no transport key while an edit is on its way into it, and its desk says so: both wait, or one would start alone */
	async free() {
		/* a desk holds a song's PLAY back for half a second after its kit was saved, and lets it go by itself: both would start apart */
		const busy = () => machines.some((m, i) => models[i].songMode && performance.now() - (m.savedAt || -1e4) < 530);
		for (let i = 0; i < 80 && busy(); i++) await new Promise(ok => setTimeout(ok, 25));
		for (let i = 0; i < 60; i++) { const r = await machines[1].send({ op: "stop" }); if (!r.ok || !/taking an edit/.test(r.note || "")) return; await new Promise(ok => setTimeout(ok, 25)); }
	},
	/* op: the command for the machine on the screen; the other one plays or stops with it, from the top.
	   first: commands for both that a stop would undo (a chain), sent right before each start.
	   now: without the bar that a recording can start with (Time) */
	async run(op, first, now) {
		if (op.op !== "playFrom") Song.twin = -1;
		if (["play", "playFrom"].includes(op.op) && !op.force) {	/* a song brings the kits of its rows */
			const who = [0, 1].filter(i => (U.sync || i === U.mach) && (models[i].songMode || (op.op === "playFrom" && (i === U.mach || Song.one || Song.twin >= 0))) && models[i].edited && models[i].rows.some(r => r.kind === "pattern" && models[i].kitOf(r.pattern) !== models[i].kit));
			if (who.length) { const { id, ...c } = op; this.asks(who, "the song brings other kits", "play", () => this.run({ ...c, force: true }, first, now)); return { ok: false, errors: [] }; }
		}
		/* PLAY with a chain on: from its first pattern, on each machine that has it (the stop before a start ends the Monomachine's) */
		if (op.op === "play" && !first) {
			const l = [U.mach, 1 - U.mach].filter(i => (U.sync || i === U.mach) && models[i].chains && !models[i].songMode).map(i => [i, models[i].chains]);
			if (!op.force && l.length && this.loses(l.map(x => x[0]), l[0][1], () => this.run({ ...op, force: true }, first, now))) return { ok: false, errors: [] };
			if (l.length) { first = l.map(([i, patterns]) => [machines[i], { op: "chain", patterns, force: true }]); this.drop(); }
		}
		const m = mc(), o = this.other, on = op.op !== "stop", turn = ++this.turn; let count = on && !now && U.count && S().rec ? 1 : 0;
		const lead = async l => { const n = count, bpm = this.bpm || D().bpm, r = await Machine.together(l, n ? bpm : 0); if (n && !Machine.late) { count = 0; Time.start(bpm); } return r; };
		if (!on) Time.cancel();
		if (!U.sync) { if (first) await m.send(first[0][1]); return count ? (await lead([[m, op]]))[0] : m.send(op); }
		await o.sound();
		for (let i = 0; on && i < 100 && !machines.every(x => x.up); i++) { if (!i) say("STARTING", true); await new Promise(ok => setTimeout(ok, 50)); if (turn !== this.turn) return { ok: false }; }
		const md = models[0]; if (on && md.songMode && md.song) this.row(md, op.op === "playFrom" ? U.mach === 0 || Song.one ? op.i : Math.max(0, Song.twin) : 0);
		this.even();
		if (on && models.some(d => d.playing)) { await Machine.together(machines.map(x => [x, { op: "stop" }])); await new Promise(ok => setTimeout(ok, 40)); }
		if (on && !(Time.going && !machines[1].unsent.size)) { /* a first hit sounds already: that stop would cut it */ await this.free(); if (turn !== this.turn) return { ok: false }; }
		let late = false;	/* a machine took the command but plays only once an edit is in */
		const twin = op.op === "playFrom" && (Song.one || Song.twin >= 0) ? { op: "playFrom", i: Song.one ? op.i : Song.twin, force: true } : { op: "play", force: true };
		const go = async () => {
			if (first) {	/* a chain that was on goes first: else PLAY would come before the new one, and start in the middle */
				const of = first.map(([x, c]) => [models[machines.indexOf(x)], c.patterns]), until = async ok => { for (let i = 0; i < 120 && !of.every(ok); i++) await new Promise(ok => setTimeout(ok, 25)); };
				if (of.some(([d]) => d.chain)) { await Machine.together(first.filter((x, i) => of[i][0].chain).map(([x]) => [x, { op: "chainClear" }])); await until(([d]) => !d.chain); }
				await Machine.together(first); await until(([d, l]) => d.chain && d.now === l[0]);
			}
			const l = await lead([[m, op], [o, on ? twin : { op: "stop" }]]);
			late = l.some(x => /taking an edit/.test(x.note || ""));
			return l;
		}, r = (await go())[0];
		while (Time.counting && turn === this.turn) await new Promise(ok => setTimeout(ok, 20));
		await new Promise(ok => setTimeout(ok, 30));
		if (on && U.sheet === "ask" && U.asker === m) {	/* it asks first (the Monomachine: TRANSPORT): the other one waits for the answer */
			o.send({ op: "stop" }); const q = U.ask;
			U.ask = { ...q, run: async v => { for (const { id, ...c } of v < 0 ? [] : q.alternatives[v].first || []) if (!(await m.send(c)).ok) return; if (v < 0) { const { id, ...c } = q.command; op = { ...c, force: true }; } await this.run(op); } };
			return r;
		}
		/* in its first second a machine can miss the command: both start again, until both play or someone presses a key */
		for (let i = 0, n = 0; on && r.ok && i < 6 && n < 40; late ? n++ : i++) {
			if (!late) await new Promise(ok => setTimeout(ok, 350));	/* one that waits is called back at once, before it starts alone */
			if (turn !== this.turn || !late && models.every(d => d.playing)) break;
			if (late || models.some(d => d.playing)) { await Machine.together(machines.map(x => [x, { op: "stop" }])); await new Promise(ok => setTimeout(ok, 60)); }
			if (late) await this.free();
			if (turn !== this.turn) break;
			await go();
		}
		return r;
	},
	get both() { return U.sync && models.every((d, i) => d.ready && machines[i].up && !d.songMode); },
	/* the same pattern on both. While they play, a pattern changes at its end: the machine with the longer one gets the command now,
	   the other one when both ends are the same moment */
	wait: null,
	/* unsaved sounds that one of these patterns would replace, on these machines: asks first, then runs; answers if it asked */
	loses(who, list, run) {
		const lose = who.filter(i => models[i].edited && list.some(p => models[i].kitOf(p) !== models[i].kit));
		if (!lose.length) return false;
		this.asks(lose, list.length > 1 ? "the chain brings other kits" : `${patName(list[0])} brings its own kit`, "change", run);
		return true;
	},
	asks(lose, why, then, run) {
		const names = lose.map(i => `${NAMES[i]}: ${esc(models[i].kitName || "kit " + (models[i].kit + 1))}`).join("<br>");
		askFirst(mc(), { message: `You changed these sounds, and ${why}:<br><b>${names}</b>`, alternatives: [{ label: `Save them, then ${then}` }], confirm: `${then[0].toUpperCase()}${then.slice(1)} without saving`,
			run: async v => { if (v >= 0) for (const i of lose) await machines[i].send({ op: "saveKit" }); run(); } });
	},
	/* patterns one after the other: on both machines where their lengths are the same: a chain holds each pattern once (the machines' rule), so the shorter one
	   can't be repeated. A song's rows can do it */
	/* the chain ends: a tapped pattern, or its key */
	get chained() { return (this.both ? models : [D()]).some(d => d.chains); },
	async unchain(who = this.both ? [0, 1] : [U.mach]) {
		this.drop();
		const l = who.filter(i => models[i].chain);
		await Promise.all(l.map(i => machines[i].send({ op: "chainClear" })));
		for (let n = 0; n < 40 && l.some(i => models[i].chain); n++) await new Promise(ok => setTimeout(ok, 25));
	},
	/* what a tap on a pattern did, for the display */
	news(p) { const off = this.songOff ? "SONG OFF. " : "", d = D(); this.songOff = false; if (d.playing && d.pat !== p) say(`${off}NEXT ${patName(p)}${off ? "" : ". AGAIN: NOW"}`); else if (off) say(off + patName(p)); },
	async chain(l, sure) {
		const c = { op: "chain", patterns: l.slice(0, 16), ...(sure ? { force: true } : {}) }, long = d => c.patterns.map(p => { const x = d.d.patterns[p]; return x ? Math.round(x.length * stepMs({ bpm: 120, P: x })) : 0; }).join(), both = (this.both || Song.both) && long(models[0]) === long(models[1]);
		/* one machine alone would leave the other behind: only where that one has nothing to play */
		const plays = [0, 1].filter(i => c.patterns.some(p => !models[i].empty(p)));
		if (!both && plays.length > 1) { say("THEIR LENGTHS DIFFER. A SONG FITS THEM"); return; }
		if (!both && plays.length && plays[0] !== U.mach) { const l1 = Tracks.of(plays[0]); Tracks.choose(plays[0], l1[0] ?? 0); }
		if (!sure && this.loses(both ? [0, 1] : [U.mach], c.patterns, () => this.chain(l, true))) return;
		if (!await Beats.noSong()) return;
		const all = machines.map(m => [m, c]), on = D().playing;
		this.drop();
		/* a chain starts where the pattern that plays ends: the longer one hears of it first, as in pattern() */
		const t = models.map(d => d.len * stepMs(d)), apart = on && both && models.every(d => d.playing) && Math.abs(t[0] - t[1]) >= 5, lead = t[0] > t[1] ? 0 : 1;
		if (apart) { models[1 - lead].next = l[0]; this.wait = { lead, cmd: c }; }
		const r = !on ? await this.run({ op: "play" }, both ? all : [[mc(), c]]) : apart ? await machines[lead].send(c) : both ? (await Machine.together(all))[U.mach] : await mc().send(c);
		if (apart) { if (r.ok) this.step(); else this.drop(); paint(); }
		if (!r.ok) return;
		say("CHAIN " + l.map(patName).slice(0, 4).join(" "));
	},
	async pattern(p, sure, at1) {
		if (this.chained) await this.unchain();
		const song = (Song.both ? models : [D()]).some(d => d.songMode);	/* this.both is no while a song is on */
		if (song && Song.both && !sure && this.loses([0, 1], [p], () => selectPattern2(p, at1))) return false;
		/* a song picks the patterns itself: it ends, and the pattern comes as usual */
		this.songOff = song; if (song && !await Beats.noSong()) return false;
		/* the pattern that waits, tapped again: now (at1: now in any case) */
		const now = D().playing && (at1 || !song && D().queued === p), cmd = { op: "select", p, ...(sure ? { force: true } : {}) };
		const pick = l => { for (const d of l) d.picked = { p, at: performance.now() }; };
		if (!this.both) { pick([D()]); return (await mc().send(now ? { ...cmd, now: true } : cmd)).ok; }
		if (!sure && this.loses([0, 1], [p], () => selectPattern2(p, at1))) return false;
		this.drop(); pick(models);
		const t = models.map(d => d.len * stepMs(d));
		if (now) {
			await Machine.together(machines.map(m => [m, { op: "stop" }])); await new Promise(ok => setTimeout(ok, 60));
			const r = await Machine.together(machines.map(m => [m, cmd])); await new Promise(ok => setTimeout(ok, 120));
			await this.run({ op: "play" });
			return r[U.mach].ok;
		}
		if (!models.every(d => d.playing) || Math.abs(t[0] - t[1]) < 5) return (await Machine.together(machines.map(m => [m, cmd])))[U.mach].ok;
		const lead = t[0] > t[1] ? 0 : 1;
		models[1 - lead].next = p; this.wait = { lead, cmd };
		const r = await machines[lead].send(cmd);
		this.step(); paint();
		return r.ok;
	},
	drop() { this.wait = null; for (const d of models) d.next = null; },
	step() {
		if (!this.wait) return;
		const { lead, cmd } = this.wait, rest = d => (d.len - Math.max(0, d.step)) * stepMs(d), a = models[lead], b = models[1 - lead];
		if (a.playing && b.playing && rest(b) < rest(a) - 1.01 * stepMs(a)) return;
		this.wait = null;
		machines[1 - lead].send(cmd).then(() => setTimeout(() => { if (!this.wait) b.next = null; }, 300));
	},
};
const selectPattern2 = (p, now) => Sync.pattern(p, true, now).then(ok => { if (ok) Sync.news(p); });
const askFirst = (m, q) => { if (q.message) q = { ...q, message: q.message.replace(/^Reload (<b>.*?<\/b>) from the machine\?/, "Go back to $1 as it was saved?") }; Object.assign(U, { before: U.sheet === "pattern" ? U.sheet : "", ask: q, asker: m, sheet: "ask", menu: false }); Lcd.clear(); paint(); };
const transport = (on, now) => Sync.run({ op: on ? "play" : "stop" }, null, now);
/* EDIT ALL off: each track gets its own accents, slides or swing, with what sounded before kept */
function ownMarks(kind, g) {
	const d = D(), P = d.P;
	if (d.mm || kind === "trig" || P[kind].editAll !== 1) return;
	const all = P[kind].steps;
	mc().send({ op: "markMode", p: d.pat, mark: kind, all: false, g });
	for (let t = 0; t < 16; t++) { const has = new Set(P.tracks[t].trigs), was = new Set(P.tracks[t][kind]); for (let s = 0; s < P.length; s++) { const on = has.has(s) && all.includes(s); if (has.has(s) && on !== was.has(s)) d.mark(kind, t, s, on, g); } }
}
function toggleMark(kind, t, s, g = mc().gesture()) {
	const d = D(), m = d.marks(t), on = !m[kind].has(s);
	if (kind !== "trig") { if (!m.trig.has(s)) { if (!d.mm) d.mark("trig", t, s, true, g); } ownMarks(kind, g); }
	d.mark(kind, t, s, on, g);
	return on;
}

/* ---------- keep: what was played without recording can still go into the pattern ---------- */
const Keep = {
	list: [], timer: 0, on: false,
	add(q) {
		const now = performance.now(), last = this.list[this.list.length - 1];
		if (this.list.length && (this.mach !== U.mach || now - last.at > 2500)) this.list = [];
		this.mach = U.mach; this.list.push({ at: now, s: D().playing ? nearStep().s : -1, len: 1, ...q });
		if (this.list.length > 64) this.list.shift();
		clearTimeout(this.timer); this.timer = setTimeout(() => this.drop(), 10000);
		if (!this.on && this.list.length > 1) { this.on = true; paint(); }
	},
	drop() { this.list = []; clearTimeout(this.timer); if (this.on) { this.on = false; paint(); } },
	take() {
		const d = D(), L = d.len, ms = stepMs(d), l = this.list, t0 = l.length ? l[0].at : 0, g = mc().gesture(), free = l.every(q => q.s < 0);
		const step = q => q.s >= 0 ? q.s : Math.round((q.at - t0) / ms) % L;
		if (d.mm) { const by = new Map(); for (const q of l) { const s = step(q), k = q.t + "." + s, o = by.get(k); if (o) { if (S().chord && !o.n.includes(q.n)) o.n.push(q.n); else if (!S().chord) o.n = [q.n]; o.len = Math.max(o.len, q.len); } else by.set(k, { t: q.t, s, n: [q.n], len: q.len }); } for (const o of by.values()) d.putNote(o.t, o.s, o.n, o.len, g); }
		else { if (l.some(q => q.v > .93)) ownMarks("accent", g); for (const q of l) { d.mark("trig", q.t, step(q), true, g); if (q.v > .93) d.mark("accent", q.t, step(q), true, g); } }
		this.drop(); say("KEPT. UNDO TAKES IT BACK");
		if (free && !d.playing) transport(true);
	}
};

/* ---------- playing ---------- */
function hit(t, v) {
	const d = D();
	if (!d.mm && Time.waiting) Time.first();
	d.noteOn(t, .35 + .65 * v);
	if (d.mm) return;
	if (recording()) { const n = nearStep(), g = Take.id(); later(n.wait, () => Time.after(() => { d.mark("trig", t, n.s, true, g); if (v > .93) { ownMarks("accent", g); d.mark("accent", t, n.s, true, g); } })); }
	else Keep.add({ t, v });
}
function recNote(t, notes, from, ms) {
	const d = D(), len = clamp(Math.round(ms / stepMs(d)), 1, 32);
	if (recording()) { const g = Take.id(); Time.after(() => d.putNote(t, Math.max(0, from), notes, len, g)); }
	else for (const n of notes) Keep.add({ t, n, len, at: performance.now() - ms, ...(d.playing ? { s: from } : {}) });
}
const ARPS = ["Up", "Down", "Random"];
const Arp = {
	end: null, n: 0,
	/* while the pattern plays it follows its steps; else it has its own clock */
	start() { this.n = 0; this.hit(); if (this.end) this.end(); this.end = rolling(() => { if (this.running && isMM()) this.hit(); }); },
	stop() { if (this.end) this.end(); this.end = null; if (this.last != null) { D().noteOff(this.tr, this.last); this.last = null; } },
	get running() { return S().arp && Touch.grid.size > 0; },
	hit() {
		const s = S(), d = D(), l = [...new Set([...Touch.grid.values()].flatMap(p => p.notes))].sort((a, b) => a - b);
		if (this.last != null) d.noteOff(this.tr, this.last);
		this.last = null;
		if (!l.length) return;
		if (l.length === 1) l.push(l[0] + 12);
		const way = ARPS[s.arpWay || 0], i = this.n++, n = way === "Up" ? l[i % l.length] : way === "Down" ? l[l.length - 1 - i % l.length] : l[Math.floor(Math.random() * l.length)];
		this.tr = s.tr; this.last = n; d.noteOn(s.tr, .85, n);
		if (recording()) { const q = nearStep(), g = Take.id(); later(q.wait, () => d.putNote(s.tr, q.s, [n], Math.max(1, Math.round(rate())), g)); } else Keep.add({ t: s.tr, n });
	}
};
/* everything held is let go: another page, another machine */
function quiet() {
	clearTimeout(Peek.late);
	/* the finger may still be there: what it does from now on is nothing */
	for (const p of Touch.pads.values()) { if (p.stop) p.stop(); p.stop = null; p.el.classList.remove("down", "bent"); if (p.rub) Time.pad(null, p.t); else if (isMM() && p.n != null) D().noteOff(p.t, p.n); }
	for (const p of Touch.grid.values()) for (const n of p.notes) D().noteOff(p.t, n);
	Arp.stop(); Bend.end(); if (Touch.xy) Touch.xy(); clearTimeout(Touch.stepTimer);
	Touch.pads.clear(); Touch.grid.clear();
	for (const q of Touch.by.values()) if (/^(pads|grid|xy)$/.test(q.kind)) q.g = { move() { }, up() { } };
	/* a key held alone ends; what the Solo key chose stays until that key is tapped again */
	if (!Mutes.solo.size) U.soloKey = false; else if (U.soloKey) Lcd.letGo(); else Mutes.end();
}
/* a held pad pushed sideways turns the two values chosen on Move, for as long as the finger is there */
const Bend = {
	on: null,
	/* the low-pass filter and its resonance, until something else is chosen: the high-pass only thins the sound */
	pair() { const s = S(), d = D(), all = d.all(s.tr), has = p => all.includes(p); const x = has(s.mx) ? s.mx : d.mm ? 17 : 13, y = has(s.my) ? s.my : d.mm ? 19 : 14; return [x, y]; },
	move(t, dx, dy) {
		const d = D();
		if (!this.on || this.on.t !== t) { this.end(); const [x, y] = this.pair(); this.on = { t, x, y, x0: d.val(t, x), y0: d.val(t, y), at: 0, m: U.mach }; }
		const b = this.on, vx = clamp(Math.round(b.x0 + dx * .8)), vy = clamp(Math.round(b.y0 + dy * .8));
		if (vx !== b.vx) { d.live(t, b.x, b.vx = vx); } if (vy !== b.vy) { d.live(t, b.y, b.vy = vy); }
		say(`${d.name(t, b.x)} ${d.fmt(t, b.x, vx)}  ${d.name(t, b.y)} ${d.fmt(t, b.y, vy)}`, true);
		if (recording() && d.step !== b.wrote && (d.mm || d.marks(t).trig.has(d.step))) { b.wrote = d.step; const g = Take.id(); d.lock(t, b.x, d.step, vx, g); d.lock(t, b.y, d.step, vy, g); }
	},
	end() { const b = this.on; if (!b) return; this.on = null; const d = models[b.m]; d.live(b.t, b.x, b.x0); d.live(b.t, b.y, b.y0); Lcd.letGo(); }
};

/* ---------- a value under a finger. data-v: "p.t.pid" the sound, "k.t.pid.s" a lock, "l.t" a level, "x.fx.i" a master effect, "t" tempo, "n" length, "w" swing ---------- */
function value(id) {
	/* "0:..." or "1:...": of that machine, whichever track is chosen */
	if (id[1] === ":") { const was = U.mach, i = +id[0]; U.mach = i; try { const v = value(id.slice(2)), t = id.slice(2, 4) === "l." ? +id.slice(4) : -1; if (v) v.sel = t < 0 ? null : () => { if (U.mach !== i || S().tr !== t) { Tracks.choose(i, t); paint(); } }; return v; } finally { U.mach = was; } }
	if (id[0] === "z") return Tools.value(id);	/* phoneTools.js */
	const [kind, a, b, c] = id.split("."), d = D(), t = +a, pid = +b, s = +c, m = mc();
	switch (kind) {
	case "p": return { name: d.name(t, pid), full: d.full(t, pid), title: d.full(t, pid), get: () => d.val(t, pid), set: (v, g) => d.set(t, pid, v, g), fmt: v => d.fmt(t, pid, v), signed: d.signed(t, pid), choices: d.enumOf(t, pid), ...(t > 15 && pid === Layers.VOICES ? { max: 5, k: .06 } : {}), sel: () => { if (pid < 56 && S().sel !== pid) { S().sel = pid; paint(); } } };
	case "k": return { name: `STEP ${s + 1} ${d.name(t, pid)}`, full: `STEP ${s + 1} ${d.full(t, pid)}`, title: `${d.full(t, pid)}, step ${s + 1}`, get: () => d.lockAt(t, pid, s) ?? d.val(t, pid), set: (v, g) => d.lock(t, pid, s, v, g, true), fmt: v => d.fmt(t, pid, v), signed: d.signed(t, pid), choices: d.enumOf(t, pid), locked: d.lockAt(t, pid, s) != null, off: () => d.lock(t, pid, s, null) };
	case "l": return { name: `${t + 1} ${d.machine(t)} LEVEL`, title: d.machine(t) + " level", get: () => d.level(t), set: (v, g) => d.setLevel(t, v, g), fmt: String, sel: () => { if (S().tr !== t) { S().tr = t; paint(); } } };
	case "x": { const f = MASTER[t]; return { name: f[1].toUpperCase() + " " + f[4][pid], title: f[2] + " " + f[4][pid], get: () => d.K.masterFx[f[0]][pid], set: (v, g) => m.turn(id, { op: "masterFx", k: d.kit, fx: f[0], i: pid, v, g }), fmt: v => f[0] === "eq" && [1, 3, 5].includes(pid) ? (v > 64 ? "+" : "") + (v - 64) : String(v), signed: f[0] === "eq" && [1, 3, 5].includes(pid) }; }
	case "t": return { name: "TEMPO", get: () => Math.round(d.bpm), set: (v, g) => { m.turn(id, { op: "tempo", bpm: v, g }); const o = machines[1 - U.mach]; if (U.sync && o.node) { Sync.bpm = v; Sync.hold = performance.now() + 700; Sync.changed(); o.turn(id, { op: "tempo", bpm: v, g }); } }, fmt: v => v + " BPM", min: 30, max: 300 };
	case "n": return { name: "LENGTH", get: () => d.len, set: (v, g) => { if (!d.mm && v > d.P.totalLength) m.turn("tl", { op: "totalLength", p: d.pat, v: Math.ceil(v / 16) * 16, g }); m.turn(id, { op: "length", p: d.pat, v, g }); }, fmt: v => v + " STEPS", min: d.mm ? 2 : 1, max: 64 };
	case "w": return { name: "SWING", get: () => 50 + (d.mm ? d.P.swingAmount || 0 : Math.round((d.P.swingAmount || 0) * 50 / 16383)), set: (v, g) => m.turn(id, { op: "swing", p: d.pat, v, g }), fmt: v => v + " %", min: 50, max: 80 };
	}
	return null;
}
/* the pad for it. o: {n: its name, sel, grey, k: another key, cls, s: a step, blank: no number} */
function pad(id, o = {}) {
	const v = value(id), x = v.get(), lo = v.min ?? 0, hi = v.max ?? 127, u = (x - lo) / (hi - lo) * 100, f = v.fmt(x);
	const fill = v.signed ? `bottom:${Math.min(50, u).toFixed(1)}%;height:${Math.max(1.6, Math.abs(u - 50)).toFixed(1)}%` : `bottom:0;height:${u.toFixed(1)}%`;
	/* a lock's number never lies across the edge of the fill: above a low one, inside a high one */
	const inside = o.tap === "lock" && !o.grey && !v.signed && u > 42, clear = v.signed ? u < 50 ? "bottom:calc(50% + 6px)" : "bottom:calc(50% - 26px)" : inside ? "" : `bottom:calc(${u.toFixed(1)}% + 6px)`;
	return `<button type="button" class="val t ${inside ? "hi " : ""}${o.cls || ""}${o.sel ? " sel" : ""}${o.grey ? " grey" : ""}" data-g="val" data-v="${id}"${o.s != null ? ` data-s="${o.s}"` : ""}${o.tap ? ` data-tap="${o.tap}"` : ""} ${o.attr || ""} aria-label="${esc((o.n || v.name) + " " + f)}"><span class="f" style="${fill}"></span><span class="n">${o.html || esc(o.n ?? v.name)}</span>${o.curve ? `<span class="cu">${line(o.curve, 1.6)}</span>` : ""}<span class="v${f.length > 5 ? " long" : ""}"${o.tap === "lock" ? ` style="${clear}"` : ""}>${o.blank ? "" : o.v || esc(f)}</span>${o.mt != null ? `<i class="mt" data-mt="${o.mt}" aria-hidden="true"></i>` : ""}</button>`;
}

function lineBar(v, x) {
	const lo = v.min ?? 0, u = clamp((x - lo) / ((v.max ?? 127) - lo) * 100, 0, 100);
	return v.signed ? `left:${Math.min(50, u).toFixed(1)}%;width:${Math.max(1.5, Math.abs(u - 50)).toFixed(1)}%` : `width:${u.toFixed(1)}%`;
}
/* a value as a line: its name, its number and how far it goes, dragged sideways or up. o as pad's; tag: a mark before the name */
function ln(id, o = {}) {
	const v = value(id), x = v.get(), f = v.fmt(x), bar = lineBar(v, x);
	return `<button type="button" class="ln t ${o.cls || ""}${o.sel ? " sel" : ""}${o.grey ? " grey" : ""}" data-g="val" data-v="${id}"${o.tap ? ` data-tap="${o.tap}"` : ""} ${o.attr || ""} aria-label="${esc((o.n || v.name) + " " + f)}"><span class="n">${o.tag || ""}${esc(o.n ?? words(v.full || v.name))}</span><em class="v">${o.v || esc(f)}</em><i class="br"><u style="${bar}"></u>${o.mt ? `<b class="mt" data-mt="${o.mt}" aria-hidden="true"></b>` : ""}</i></button>`;
}
/* the full names, as long as half a phone is wide */
const words = n => n.replace("Amplitude modulation", "AM").replace(/ [Ff]requency$/, " freq").replace(/^Envelope to /, "Env to ").replace(/^(High|Low)-pass filter Q$/, "$1-pass Q").replace(/^Delay time modulation /, "Time mod ").replace("Sample rate reduction", "Sample rate").replace("Pitch ramp", "Ramp").replace(/ level$/, "").replace("Extended", "Ext.");

/* ---------- gestures: data-g names one; the pointer that starts it keeps it ---------- */
const Touch = {
	pads: new Map(), grid: new Map(), by: new Map(), xy: null, stepTimer: 0,
	held() { return S().arp ? Arp.last != null ? [Arp.last] : [] : [...this.grid.values()].flatMap(p => p.notes); }
};
const StepWords = {
	one: (kind, s, on) => `${kind === "trig" ? "STEP" : kind.toUpperCase()} ${s + 1} ${on ? "ON" : "OFF"}${kind === "swing" && on && value("w").get() === 50 ? ". 50 % IS NO SWING" : ""}`,
	many: (kind, n, on) => `${kind === "trig" ? "" : kind.toUpperCase() + " ON "}${n} STEPS${kind === "trig" ? on ? " ON" : " OFF" : on ? "" : " OFF"}`.replace(/^(\w+) ON (.*) OFF$/, "$1 OFF $2")
};
const G = {
	/* the sixteen pads, or the track keys: several fingers, sliding from one to the next, louder near a pad's top */
	pads: {
		find(e, box) {
			for (const p of box.querySelectorAll("[data-t]")) { const r = p.getBoundingClientRect(); if (e.clientX >= r.left - 3 && e.clientX <= r.right + 3 && e.clientY >= r.top - 3 && e.clientY <= r.bottom + 3) return { el: p, t: +p.dataset.t, v: clamp(1.02 - (e.clientY - r.top) / r.height * .6, .3, 1) }; }
			return null;
		},
		down(e, box) {
			const q = this.find(e, box); if (!q) return null;
			const p = { t: q.t, el: q.el, v: q.v, x: e.clientX, y: e.clientY };
			Touch.pads.set(e.pointerId, p);
			this.strike(p);
			if (S().roll && !isMM() && !Time.erase) p.stop = rolling(() => { hit(p.t, p.v); flash(p.el); });
			return p;
		},
		strike(p) {
			const s = S(), d = D();
			p.el.classList.add("down");
			if (Time.pad(p.t)) { p.rub = true; return; }
			if (d.mm) { p.n = 12 * (s.oct + 1) + s.root; d.noteOn(p.t, .4 + .6 * p.v, p.n); } else hit(p.t, p.v);
			if (s.tr !== p.t) { s.tr = p.t; s.sel = s.lane = s.at = -1; s.note = null; paint(); Choices.save(); }
			if (!d.silent(p.t)) say(d.machine(p.t) + (d.muted(p.t) ? "  MUTED" : Mutes.silent(U.mach, p.t) ? "  SILENT: SOLO" : ""));
		},
		move(e, p, box) {
			const q = this.find(e, box);
			if (S().bend && !isMM()) { const dx = e.clientX - p.x, dy = p.y - e.clientY; if (p.bent || Math.hypot(dx, dy) > 12) { p.bent = true; p.el.classList.add("bent"); Bend.move(p.t, dx, dy); } return; }
			if (!q) return;
			p.v = q.v;
			if (q.t === p.t) return;
			p.el.classList.remove("down");
			if (p.rub) Time.pad(null, p.t); else if (isMM()) D().noteOff(p.t, p.n);
			p.t = q.t; p.el = q.el; this.strike(p);
		},
		up(e, p) { if (p.stop) p.stop(); p.el.classList.remove("down", "bent"); Touch.pads.delete(e.pointerId); if (p.rub) { Time.pad(null, p.t); return; } if (isMM()) D().noteOff(p.t, p.n); else D().noteOff(p.t); Touch.pads.delete(e.pointerId); if (p.bent) Bend.end(); }
	},
	/* the note grid: held as long as the finger is, a slide glides, higher in a pad is brighter */
	grid: {
		find(e, box) {
			let b = null, m = 1e9;
			for (const c of box.querySelectorAll(".cell")) { const r = c.getBoundingClientRect(), k = Math.hypot(e.clientX - r.left - r.width / 2, e.clientY - r.top - r.height / 2); if (k < m) { m = k; b = { d: +c.dataset.d, v: clamp(1 - (e.clientY - r.top) / r.height, 0, 1), far: k > r.width }; } }
			return b && !b.far ? b : null;
		},
		down(e, box) {
			const q = this.find(e, box); if (!q) return null;
			const s = S(), d = D(), notes = Pages.notesOf(q.d), p = { t: s.tr, d: q.d, notes, v: q.v, y: e.clientY, at: performance.now(), from: -1 };
			if (Time.waiting) Time.first();
			if (d.playing || recording()) p.from = nearStep().s;
			const first = !Touch.grid.size;
			Touch.grid.set(e.pointerId, p);
			if (s.arp) { if (first) Arp.start(); } else for (const n of notes) d.noteOn(p.t, .45 + .55 * q.v, n);
			if (!d.silent(p.t)) say(notes.map(noteName).join(" "), true); live();
			return p;
		},
		move(e, p, box) {
			const q = this.find(e, box), s = S(), d = D(); if (!q) return;
			if (q.d === p.d) {
				const dy = p.y - e.clientY, w = 17;
				if (!s.arp && (p.lit || Math.abs(dy) > 14)) { if (p.lit == null) { p.lit = true; p.w0 = d.val(p.t, w); } const v = clamp(Math.round(p.w0 + dy)); if (v !== p.wv) d.live(p.t, w, p.wv = v); }
				return;
			}
			const was = p.notes; this.write(p);
			p.d = q.d; p.notes = Pages.notesOf(q.d); p.at = performance.now(); p.from = d.playing ? nearStep().s : -1; p.y = p.lit ? p.y : e.clientY;
			if (!s.arp) { for (const n of p.notes) d.noteOn(p.t, .45 + .55 * q.v, n); for (const n of was) if (!p.notes.includes(n)) d.noteOff(p.t, n); }
			if (!d.silent(p.t)) say(p.notes.map(noteName).join(" "), true); live();
		},
		write(p) { if (!S().arp) recNote(p.t, p.notes, p.from, performance.now() - p.at); },
		up(e, p) {
			Touch.grid.delete(e.pointerId);
			if (p.lit) D().live(p.t, 17, p.w0);
			if (S().arp) { if (!Touch.grid.size) Arp.stop(); } else { for (const n of p.notes) D().noteOff(p.t, n); this.write(p); }
			Lcd.letGo(); live();
		}
	},
	/* a value: drag up or down, tap for the exact number. In Locks a tap switches the lock */
	val: {
		get fingers() { return [...Touch.by.values()].filter(q => q.kind === "val").map(q => q.p); },
		says: v => (v.full || v.name).toUpperCase(),
		down(e, el) {
			const id = el.dataset.v, v = value(id); if (!v) return null;
			if (el.classList.contains("no")) return { el, id, v, no: true, x: e.clientX, y: e.clientY };	/* nothing to drag, but a place to swipe from */
			if (v.sel) v.sel();
			el.classList.add("hold2");
			say(`${this.says(v, id)} ${v.fmt(v.get())}`, true);
			const p = { el, id, v, from: v.start ? v.start(v.get()) : v.get(), y: e.clientY, x: e.clientX, wide: el.classList.contains("ln") ? (v.max ?? 127) - (v.min ?? 0) : 0, k: v.k || Math.min(1.4, ((v.max ?? 127) - (v.min ?? 0)) / (el.classList.contains("ln") ? 90 : el.clientHeight)), g: 0, last: null };
			if (id[0] === "p") p.every = setInterval(() => { if (p.rec && recording()) this.write(p, p.last); }, 20);	/* a finger that rests still writes */
			return p;
		},
		move(e, p) {
			const dy = p.y - e.clientY, dx = e.clientX - p.x;
			if (p.flick) { Flick.move(e, p); return; }
			if (!p.g && p.el.dataset.tap === "lock") {	/* up and down the value, sideways another bar */
				if (Math.abs(dx) >= Math.abs(dy)) { if (Math.abs(dx) >= 14 && this.fingers.length === 1 && Flick.bars() > 1) { p.el.classList.remove("hold2"); Lcd.letGo(); Flick.start(e, p); } return; }
				if (p.no) return;
			}
			if (!p.g) {
				const side = p.wide && Math.abs(dx) > Math.abs(dy); if (Math.abs(side ? dx : dy) < 5) return;
				if (side) { p.side = true; p.k = p.v.k || p.wide / p.el.clientWidth; }	/* a line goes with the finger */
				p.g = (this.fingers.find(q => q.g) || {}).g || mc().gesture(); p.y = e.clientY; p.x = e.clientX; return;
			}
			const x = clamp(Math.round(p.from + (p.side ? dx : p.y - e.clientY) * p.k), p.v.min ?? 0, p.v.max ?? 127);
			if (p.id[0] === "p" && recording() && +p.id.split(".")[1] < 16) { this.write(p, x); return; }	/* a lock moves sound A */
			if (x === p.last) return;
			p.last = x; p.v.set(x, p.g);
			const two = this.fingers.filter(q => q !== p && q.last != null);	/* another finger on another value */
			say(two.length ? [...two, p].slice(-2).map(q => `${q.v.name} ${q.v.fmt(q.last)}`).join("  ") : `${this.says(p.v, p.id)} ${p.v.fmt(x)}`, true);
			if (p.id[0] === "k") Peek.hear(p.id, x);
		},
		/* recording: the drag is heard at once and becomes a lock on every step that passes; the sound itself stays */
		write(p, x) {
			const d = D(), [, t, pid] = p.id.split(".").map(Number), st = d.step;
			if (x !== p.last) { p.last = x; d.live(t, pid, x); say(`${p.v.name} ${p.v.fmt(x)} REC`, true); }
			p.rec = { t, pid };
			if (st >= 0 && st !== p.wrote && (d.mm || d.marks(t).trig.has(st))) { p.wrote = st; d.lock(t, pid, st, x, Take.id()); }
		},
		up(e, p) {
			p.el.classList.remove("hold2"); clearInterval(p.every);
			if (p.flick) { Flick.end(e, p); return; }
			if (p.no) { if (Math.hypot(e.clientX - p.x, e.clientY - p.y) < 14) say(`STEP ${+p.id.split(".")[3] + 1} HAS NO TRIG`); return; }
			if (p.rec) { D().live(p.rec.t, p.rec.pid, p.from); Lcd.letGo(); return; }
			if (p.g) { Lcd.letGo(); if (p.id[0] === "p" && U.top === "sound") hear(+p.id.split(".")[1] % 24); return; }
			if (p.el.dataset.tap === "lock") { const [, t, pid, s] = p.id.split(".").map(Number), d = D(); if (p.v.locked) { d.lock(t, pid, s, null); say(`STEP ${s + 1} LOCK OFF`); } else { d.lock(t, pid, s, p.v.get()); say(`${p.v.name} ${p.v.fmt(p.v.get())}`); Peek.hear(p.id, p.v.get()); } return; }
			if (p.el.dataset.tap === "none") { Lcd.letGo(); return; }
			if (p.el.dataset.tap === "level") { Lcd.letGo(); if (this.fingers.length) return; const r = p.el.getBoundingClientRect(), x = e.clientX - r.left, [i, t] = [+p.id[0], +p.id.slice(4)]; if (x < 30) Mutes.mark(i, t); else if (x > r.width - 56) Acts.openVal(p.id); else { Tracks.choose(i, t); Acts.page("chan"); } return; }
			Lcd.letGo(); if (this.fingers.length) return; Acts.openVal(p.id);
		}
	},
	/* the picture of a group: its handles */
	curve: {
		down(e, el) {
			const c = Pages.curveNow; if (!c || !c.pts.length) return null;
			const r = el.getBoundingClientRect(), x = (e.clientX - r.left) / r.width * 100, y = (e.clientY - r.top - 22) / (r.height - 22) * 100;
			const pt = c.pts.reduce((a, b) => Math.hypot(b.x - x, (b.y - y) * .5) < Math.hypot(a.x - x, (a.y - y) * .5) ? b : a), vx = pt.kx == null ? null : value(c.ids[pt.kx]), vy = pt.ky == null ? null : value(c.ids[pt.ky]), one = pt.ky != null && pt.kx === pt.ky;	/* one value: sideways and up */
			return { vx: one ? null : vx, vy, one: one ? 127 / r.width : 0, x: e.clientX, y: e.clientY, x0: vx && vx.get(), y0: vy && vy.get(), g: 0 };
		},
		move(e, p) {
			const dx = e.clientX - p.x, dy = p.y - e.clientY;
			if (!p.g) { if (Math.hypot(dx, dy) < 5) return; p.g = mc().gesture(); }
			const t = [];
			if (p.vx && p.vx !== p.vy) { const v = clamp(Math.round(p.x0 + dx * .5)); p.vx.set(v, p.g); t.push(`${p.vx.name} ${p.vx.fmt(v)}`); }
			if (p.vy) { const v = clamp(Math.round(p.y0 + dx * p.one + dy * .9)); p.vy.set(v, p.g); t.push(`${p.vy.name} ${p.vy.fmt(v)}`); }
			say(t.join("  "), true);
		},
		up(e, p) { Lcd.letGo(); if (p.g && U.top === "sound" && !D().playing) hear(S().tr); }
	},
	/* Move and Joystick: two values under one finger; while recording they become locks */
	xy: {
		down(e, el) {
			const s = S(), d = D(), p = { el, g: mc().gesture(), stick: el.dataset.stick === "1" };
			s.trail = []; p.t = s.tr;
			this.move(e, p, el);
			if (p.stick) return p;
			const N = [0, 7, 12, 15, 12, 7, 3, 10]; let n = 0;
			const note = () => { if (d.playing) return; const k = 12 * (s.oct + 1) + s.root + N[n++ % 8]; if (p.n != null) d.noteOff(p.t, p.n); p.n = d.mm ? k : 0; d.noteOn(p.t, .85, k); };
			const first = setTimeout(note, 25), more = setInterval(note, stepMs(d) * 2);
			Touch.xy = () => { clearTimeout(first); clearInterval(more); Touch.xy = null; if (p.n != null) d.noteOff(p.t, d.mm ? p.n : undefined); p.n = null; };
			return p;
		},
		move(e, p, el) {
			const r = el.getBoundingClientRect(), d = D(), s = S(), x = clamp((e.clientX - r.left) / r.width, 0, 1), y = clamp(1 - (e.clientY - r.top) / r.height, 0, 1);
			if (p.stick) { Stick.set(p.t, x * 2 - 1, y * 2 - 1); return; }
			const [a, b] = Bend.pair(), vx = Math.round(x * 127), vy = Math.round(y * 127);
			if (recording()) { const st = d.step; if (d.mm || d.marks(p.t).trig.has(st)) { const g = Take.id(); d.lock(p.t, a, st, vx, g, true); d.lock(p.t, b, st, vy, g, true); } d.live(p.t, a, vx); d.live(p.t, b, vy); s.xyNow = [vx, vy]; p.back = p.back || [a, b, d.val(p.t, a), d.val(p.t, b)]; }
			else { s.xyNow = null; d.set(p.t, a, vx, p.g); d.set(p.t, b, vy, p.g); }
			s.trail.push([vx, vy]); if (s.trail.length > 28) s.trail.shift();
			say(`${d.name(p.t, a)} ${d.fmt(p.t, a, vx)}  ${d.name(p.t, b)} ${d.fmt(p.t, b, vy)}`, true); paint();
		},
		up(e, p) { const d = D(); if (p.stick) { Stick.set(p.t, 0, 0); return; } if (Touch.xy) Touch.xy(); if (p.back) { d.live(p.t, p.back[0], p.back[2]); d.live(p.t, p.back[1], p.back[3]); S().xyNow = null; } Lcd.letGo(); paint(); }
	},
	/* a step: tap for the tool; a drag paints. Held, its marks and values stand below, until Done (Pages.tools): a tap then takes
	   another step there, or gives it the mark that was chosen */
	step: {
		down(e, el) {
			const s = +el.dataset.s, p = { s, el, done: new Set(), y: e.clientY, x: e.clientX, at: performance.now() }, d = D();
			/* seen and heard when the finger lands; the pattern gets it when it goes, for a held step only opens its tools */
			el.classList.add("pr");
			if (S().hold < 0 && s < d.len && !d.marks(S().tr).trig.has(s)) { p.lit = true; el.classList.add("on"); hear(S().tr, true); }
			Touch.stepTimer = setTimeout(() => { p.held = true; this.dark(p); if (s < D().len) { const q = S(); q.hold = s; q.also = []; q.told = true; U.grip = null; paint(); say(`STEP ${s + 1}. TAP MORE STEPS TO ADD THEM`); } }, 380);
			return p;
		},
		move(e, p) {
			if (p.held) return;
			if (p.flick) { Flick.move(e, p); return; }
			/* sideways at once: another bar. After a rest, slowly, or up and down: the steps on the way */
			if (!p.g && Flick.bars() > 1 && performance.now() - p.at < 220) {
				const x = Math.abs(e.clientX - p.x), y = Math.abs(e.clientY - p.y); if (Math.max(x, y) < 14) return;
				if (x > y) { clearTimeout(Touch.stepTimer); this.dark(p); if (p.lit) hushed(S().tr); Flick.start(e, p); return; }
			}
			const el = document.elementFromPoint(e.clientX, e.clientY), b = el && el.closest("[data-g=step]");
			if (!b || (b === p.el && !p.g)) return;
			clearTimeout(Touch.stepTimer);
			if (!p.g) { p.g = mc().gesture(); this.apply(p, p.s); }
			this.apply(p, +b.dataset.s);
		},
		dark(p) { p.el.classList.remove("pr"); if (p.lit) p.el.classList.remove("on"); },
		apply(p, s) {
			if (p.done.has(s) || s >= D().len) return;
			p.done.add(s);
			const t = S().tr, kind = "trig", d = D();
			if (S().hold >= 0) { this.choose(p, s); return; }
			if (p.on == null) { p.g = p.g || mc().gesture(); p.on = toggleMark(kind, t, s, p.g); if (p.on && !p.lit) hear(t); say(StepWords.one(kind, s, p.on)); }
			else { if (d.marks(t)[kind].has(s) !== p.on) d.mark(kind, t, s, p.on, p.g); say(StepWords.many(kind, p.done.size, p.on), true); }
		},
		up(e, p) { const s = S(); clearTimeout(Touch.stepTimer); p.el.classList.remove("pr"); if (p.held) return; if (p.flick) { Flick.end(e, p); return; } if (!p.g) this.apply(p, p.s); if (s.hold >= 0) return; Lcd.letGo(); if (p.on && !s.told && D().marks(s.tr).trig.size >= 3) { s.told = true; setTimeout(() => say("HOLD A STEP: ACCENT, VALUES"), 700); } },
		/* while a step is held in the row below, a tap on another one adds it to the choice, or takes it out */
		choose(p, s) {
			const q = S(), d = D(), l = [q.hold, ...q.also], in1 = l.includes(s); if (p.on == null) p.on = !in1; if (p.on === in1) return;
			if (p.on) { if (!d.marks(q.tr).trig.has(s)) { d.mark("trig", q.tr, s, true, p.g || mc().gesture()); hear(q.tr); } l.push(s); } else l.splice(l.indexOf(s), 1);
			q.hold = l.length ? l[0] : -1; q.also = l.slice(1); paint(); say(!l.length ? "" : l.length === 1 ? `STEP ${l[0] + 1}` : `${l.length} STEPS`);
		}
	},
	/* the whole pattern, held sideways, all tracks: a tap or a drag along a track; up and down the list moves */
	cell: {
		down(e, el) { const [i, t, s] = el.dataset.v.split(".").map(Number); if (U.mach !== i) { quiet(); U.mach = i; } return { t, s, x: e.clientX, el, done: new Set() }; },
		move(e, p) {
			if (!p.g && Math.abs(e.clientX - p.x) < 8) return;
			const row = p.el.parentElement.getBoundingClientRect(), n = Math.min(15, Math.max(0, Math.floor((e.clientX - row.left) / row.width * 16)));
			if (!p.g) this.apply(p, p.s);
			const to = (p.s & ~15) + n, last = p.at ?? p.s; for (let i = Math.min(last, to); i <= Math.max(last, to); i++) this.apply(p, i); p.at = to;
		},
		apply(p, s) {
			const d = D(); if (p.done.has(s) || s >= d.len) return; p.done.add(s);
			if (!p.g) { p.g = mc().gesture(); p.on = !d.marks(p.t).trig.has(s); this.n = 12 * (S().oct + 1) + S().root; if (S().tr !== p.t) { S().tr = p.t; S().sel = S().lane = S().at = -1; } if (p.on) hear(p.t); }
			if (d.marks(p.t).trig.has(s) !== p.on) { if (d.mm) d.setStep(p.t, s, p.on ? { n: [this.n], a: true, f: true, l: true } : null, p.g); else d.mark("trig", p.t, s, p.on, p.g); }
			say(`${d.title(p.t).toUpperCase()}  ${p.done.size > 1 ? StepWords.many("trig", p.done.size, p.on) : StepWords.one("trig", s, p.on)}`, true);
		},
		up(e, p) { if (!p.g) this.apply(p, p.s); Lcd.letGo(); paint(); }
	},
	/* a note of the roll: drag it, drag its end; the change goes when the finger does */
	note: {
		down(e, el) {
			const s = S(), i = +el.dataset.i, q = D().notes(s.tr)[i]; if (!q) return null;
			const r = el.getBoundingClientRect();
			s.note = { s: q.s, i: q.i }; hearNote(s.tr, q.n); paint();
			return { q, el, x: e.clientX, y: e.clientY, end: r.right - e.clientX < Math.min(18, r.width * .4), to: { ...q } };
		},
		move(e, p) {
			const d = D(), dx = Math.round((e.clientX - p.x) / Pages.SW), dy = Math.round((p.y - e.clientY) / 28), q = p.q, was = p.to.n;
			p.to = p.end ? { ...q, len: clamp(q.len + dx, 1, d.len - q.s) } : { ...q, s: clamp(q.s + dx, 0, d.len - 1), n: clamp(q.n + dy, 12, 119) };
			p.moved = p.moved || dx || dy;
			if (p.to.n !== was) hearNote(S().tr, p.to.n);
			S().drag = p.moved ? { from: q, to: p.to } : null;
			const next = d.notes(S().tr).filter(x => x.s !== q.s && x.s > p.to.s).map(x => x.s), len = Math.min(p.to.len, d.len - p.to.s, ...next.map(x => x - p.to.s));	/* the next note ends it */
			say(`${noteName(p.to.n)} STEP ${p.to.s + 1} LENGTH ${len}${len < p.to.len ? ". THEN THE NEXT NOTE" : ""}`, true); paint();
		},
		up(e, p) {
			const s = S(), d = D(), a = p.q, b = p.to; s.drag = null; Lcd.letGo();
			if (p.moved && (a.s !== b.s || a.n !== b.n || a.len !== b.len)) {
				const g = mc().gesture(), all = d.notes(s.tr).filter(x => x.s === a.s).map(x => x.i === a.i ? b.n : x.n);
				if (a.s !== b.s) d.setStep(s.tr, a.s, null, g);
				if (a.off >= 0) d.setStep(s.tr, a.off, null, g);
				d.putNote(s.tr, b.s, [...new Set(all)], b.len, g);
				s.note = { s: b.s, i: a.i };
			}
			paint();
		}
	}
};
const Stick = {
	x: 0, y: 0,
	set(t, x, y) { const d = D(), b = clamp(Math.round(8192 + x * 8191), 0, 16383); d.toTrack(t, 0xe0, b & 127, b >> 7); d.toTrack(t, 0xb0, 1, Math.round(Math.max(0, y) * 127)); d.toTrack(t, 0xb0, 2, Math.round(Math.max(0, -y) * 127)); this.x = x; this.y = y; const k = $("#page .xy .dot"); if (k) { k.style.left = 50 + x * 42 + "%"; k.style.top = 50 - y * 42 + "%"; } if (x || y) say(`X ${Math.round(x * 127)}  Y ${Math.round(y * 127)}`, true); else Lcd.letGo(); }
};
/* the track once, to hear a change while nothing plays */
let heardAt = 0;
/* now: nothing is on its way to the machine that this note should have */
function hear(t, now) {
	const d = D(); if (d.playing || performance.now() - heardAt < 90) return;
	heardAt = performance.now(); const n = 12 * (S().oct + 1) + S().root, go = () => { d.noteOn(t, .85, n); if (d.mm) setTimeout(() => d.noteOff(t, n), 180); };
	if (now) go(); else setTimeout(go, 25);
}
/* one step as the pattern will play it, with all its locks, while nothing plays: the values go with the hit (MdOwnHit, MmOwn::Hit),
   the track keeps its own. v: the value under the finger, which the pattern may not have yet */
const Peek = {
	late: 0,
	hear(id, v) {
		const [, t, pid, s] = id.split(".").map(Number), d = D(); clearTimeout(this.late);
		if (d.playing || t > 15) { hear(t); return; }
		if (performance.now() - heardAt < 90) { const m = U.mach; this.late = setTimeout(() => { if (U.mach === m) this.hear(id, v); }, 95); return; }	/* the last value of a drag is always heard */
		const at = new Map([...d.locks(t)].filter(([, l]) => l.has(s)).map(([p, l]) => [p, l.get(s)])); at.set(pid, v);
		mc().midi(0xf0, 0x7d, 0x4d, ...(d.mm ? [0x4d, 12, t < 6 ? t : t + 6, ...[...at].flatMap(([p, x]) => [p >> 3, p & 7, x])] : [0x44, 2, t, ...[...at].flat()]), 0xf7);
		hear(t, true);
	}
};
function hearNote(t, n) { const d = D(); if (d.playing) return; d.noteOn(t, .85, n); setTimeout(() => d.noteOff(t, n), 180); }
const noteName = n => (isFlat(S().root, S().scale) ? NOTE_FLAT : NOTE)[((n % 12) + 12) % 12] + (Math.floor(n / 12) - 1);

/* a swipe over the steps or the locks: the grid goes with the finger, then the next 16 steps come, or the ones before. It ends at the last bar */
const Flick = {
	bars: () => U.top === "seq" && !U.page && !landscape() ? Math.ceil(D().len / 16) : 0,
	grid: () => $("#page .g4x4"),
	to: dx => { const b = S().bar + (dx < 0 ? 1 : -1); return b >= 0 && b < Flick.bars() ? b : -1; },
	start(e, p) { p.flick = true; this.move(e, p); },
	move(e, p) { const g = this.grid(), dx = e.clientX - p.x; if (g) g.style.transform = `translateX(${(dx * (this.to(dx) < 0 ? .12 : .4)).toFixed(1)}px)`; },
	end(e, p, cancelled) {
		const g = this.grid(), dx = e.clientX - p.x, b = cancelled || Math.abs(dx) < 36 ? -1 : this.to(dx), was = g ? g.style.transform : ""; if (g) g.style.transform = "";
		const go = (a, o) => { const x = this.grid(); if (x && x.animate && !calm()) x.animate([{ transform: a, opacity: o }, { transform: "none", opacity: 1 }], { duration: 220, easing: "cubic-bezier(.2,.85,.25,1)" }); };
		if (b < 0) { go(was || "none", 1); return; }
		Acts.bar(b); paintNow(); go(`translateX(${dx < 0 ? 90 : -90}px)`, .2); say(`STEPS ${b * 16 + 1} TO ${Math.min(D().len, b * 16 + 16)}`);
	}
};
/* a hit that turned out to be a swipe ends: the same track again, without volume. Drums only */
function hushed(t) { if (D().playing) return; mc().midi(0xf0, 0x7d, 0x4d, 0x44, 2, t, 17, 0, 0xf7); D().noteOn(t, .01, 60); }

/* a swipe where no gesture lives: the title changes the track, the display the pattern, an inner page goes back. The page itself never moves with the finger */
const Swipe = {
	p: null,
	down(e) {
		const c = q => e.target.closest && e.target.closest(q);
		this.p = U.sheet || U.menu || c("[data-g],.hs,.roll") ? null : { id: e.pointerId, x: e.clientX, y: e.clientY, row: c("[data-row]"), zone: c("[data-bank]") ? "bank" : c("#page .g4x4") ? "grid" : c("#lcd") ? "lcd" : c("#top") ? "top" : "page" };
	},
	move(e) {
		const p = this.p; if (!p || e.pointerId !== p.id) return;
		const dx = e.clientX - p.x, dy = e.clientY - p.y;
		if (!p.on) { if (Math.abs(dy) > 14 && Math.abs(dy) > Math.abs(dx)) { this.p = null; return; } if (Math.abs(dx) < 12) return; p.on = true; if (p.zone === "grid" && Flick.bars() > 1) Flick.start(e, p); }
		if (p.flick) { Flick.move(e, p); return; }
		if (p.row) { const li = p.row.querySelector(".li"); if (li) { li.style.transition = "none"; li.style.transform = `translateX(${clamp(dx + (U.swiped === p.row.dataset.row ? -88 : 0), -96, 0)}px)`; } }
	},
	up(e, cancelled) {
		const p = this.p; this.p = null;
		if (!p || !p.on) return;
		blockClick();
		if (p.flick) { Flick.end(e, p, cancelled); return; }
		const dx = e.clientX - p.x, far = Math.abs(dx) > 44 && !cancelled, dir = dx < 0 ? 1 : -1;
		if (p.row) { const li = p.row.querySelector(".li"); U.swiped = far ? dir > 0 ? p.row.dataset.row : "" : U.swiped; if (li) { li.style.transition = ""; li.style.transform = ""; } shown.delete("#page"); paint(); return; }
		if (!far || landscape()) return;
		if (p.zone === "lcd") { selectPattern(clamp(D().pat + dir, 0, 127)); return; }
		if (p.zone === "top") { if (U.page ? U.page === "chan" : ["seq", "sound"].includes(U.top)) nextTrack(dir); return; }
		if (U.page) { if (dir < 0) go(UP[U.page]); return; }
		if (p.zone === "bank") { S().bank = (Pages.bank() + dir + 8) % 8; paintNow(); move(dir > 0 ? "left" : "right"); return; }
	}
};
/* one rule for the app: a held track, bar or pattern has its tools in the row under the grid (a held step has its own, G.step) */
const Grip = {
	p: null,
	down(e) {
		const el = !U.sheet && !U.menu && e.target.closest && e.target.closest("[data-hold]"); clearTimeout(this.timer); this.p = null; if (!el) return;
		this.p = { x: e.clientX, y: e.clientY, id: e.pointerId };
		this.timer = setTimeout(() => { Swipe.p = null; this.p.done = true; this.take(el.dataset.hold, el.dataset.v); }, 400);
	},
	move(e) { const p = this.p; if (p && p.id === e.pointerId && !p.done && Math.hypot(e.clientX - p.x, e.clientY - p.y) > 9) { clearTimeout(this.timer); this.p = null; } },
	up() { clearTimeout(this.timer); if (this.p && this.p.done) blockClick(); this.p = null; },
	take(kind, v) {
		if (kind === "track") { const [i, t] = v.split(".").map(Number); Tracks.choose(i, t); say(Tracks.name(i, t).toUpperCase()); }
		else if (kind === "bar") { U.allTracks = false; Acts.bar(v); say(`BAR ${+v + 1} OF ${Tracks.name(U.mach, S().tr).toUpperCase()}`); }
		else say(`PATTERN ${patName(+v)}`);
		S().hold = -1; S().also = []; S().note = null; U.grip = { kind, v }; paint();
	},
	html() {
		const g = U.grip, k = (a, n, on, c = "") => btn(a, g.kind === "pattern" ? g.v : "", n, "q " + c + (on ? "lit" : ""), "", on == null ? "" : `aria-pressed="${!!on}"`); if (!g) return "";
		const key = U.mach + "." + S().tr, rest = g.kind === "track" ? k("mute", "Mute", Mutes.muted(U.mach, S().tr)) + k("gripSolo", "Solo", Mutes.solo.has(key)) + k("copyTrack", "Copy") + k("pasteTrack", "Paste") + k("clearTrack", "Clear")
			: g.kind === "bar" ? k("stCopy", "Copy") + k("stPaste", "Paste") + k("stNext", "Repeat") + k("stClear", "Clear") : k("copyPat", "Copy") + k("pastePat", "Paste") + k("clearPat", "Clear");
		return `<div class="rw fix tl">${rest}${btn("gripDone", "", "Done", "q ink")}</div>`;
	}
};
function nextTrack(dir) {
	const [i, t] = Tracks.next(dir); Tracks.choose(i, t);
	go(U.page, { sel: -1, lane: -1, at: -1, note: null, trail: [] }, dir > 0 ? "left" : "right");
}
function selectPattern(p, now) { return Sync.pattern(p, false, now).then(ok => { if (ok && (!now || Sync.songOff)) Sync.news(p); return ok; }); }
const Undos = i => models[i].M.history ? models[i].M.history.undoCount : 0;
/* a tapped pattern. Where it is empty and its own kit is empty too, it gets the sounds that play now (the machine would go silent) */
async function startBeat(p, now) {
	const from = D().now, who = Beats.who, pick = { p, at: performance.now(), hold: true };
	for (const i of who) models[i].picked = pick;
	Beats.lead(null); paint();
	let got = [], ok = false;
	try { got = await Promise.all(who.map(i => carryKit(i, p))); await Beats.landed(who, p, got); if (models[who[0]].picked === pick) ok = await selectPattern(p, now); }	/* another one tapped meanwhile: that one */
	finally { for (const i of who) if (models[i].picked === pick) models[i].picked = null; }
	const copied = who.filter((_, j) => got[j] != null);
	if (copied.length) Beats.done("SOUNDS", from, p, copied);
	if (ok && copied.length) Beats.arrive(who, p, got);
	return ok;
}
async function carryKit(i, p) {
	const m = machines[i], d = models[i], k = d.kitOf(p);
	if (k == null || k === d.kit || !d.empty(p)) return null;
	if (!d.d.kits[k] && i === U.mach) { say("READING THE KITS", true); for (let n = 0; n < 150 && !d.d.kits[k]; n++) await new Promise(r => setTimeout(r, 100)); }	/* the first seconds after the start */
	if (!d.kitEmpty(k)) return null;
	const g = m.gesture();
	if (d.edited) await m.send({ op: "saveKit" });	/* the beat it comes from keeps its sounds as well */
	await m.send({ op: "kitCopyTo", from: d.kit, to: k, g, force: true, name: Beats.kitName(i, p, d.kitName) });
	return k;
}
let blocked = 0, mine = false;	/* mine: the last touch was a gesture, so the click it leaves behind is not for what it opened */
function blockClick() { blocked = performance.now() + 60; }

/* The page stands still like an app's: nothing drags it, zooms it or makes it bounce. Safari takes no user-scalable=no and
   gives a drag that a list has no use for to the page, so a touch only moves what can really scroll that way. */
function still() {
	const hard = { passive: false }, stop = e => { if (e.cancelable) e.preventDefault(); };
	for (const n of ["gesturestart", "gesturechange", "gestureend"]) document.addEventListener(n, stop, hard);
	let from = null;
	document.addEventListener("touchstart", e => {
		const t = e.touches[0], c = q => e.target.closest && e.target.closest(q), g = c("[data-g]");
		from = { x: t.clientX, y: t.clientY, box: c(".scroll,.hs,.roll"), ok: null };
		/* a second finger zooms, a finger on a pad or a value plays it, one from the screen's side goes back a page */
		if (e.touches.length > 1 || c(".tools .val") || (g && g.dataset.g !== "note" && !from.box) || ((t.clientX < 22 || t.clientX > innerWidth - 22) && !c("button,input,a,[data-a]"))) stop(e);
	}, hard);
	document.addEventListener("touchmove", e => {
		if (!from || e.touches.length > 1 || !from.box) { stop(e); return; }
		if (from.ok == null) {
			const b = from.box, dx = e.touches[0].clientX - from.x, dy = e.touches[0].clientY - from.y, can = (at, size, all, d) => all > size + 1 && (d > 0 ? at > 0 : at < all - size - 1);
			if (!dx && !dy) return;
			from.ok = Math.abs(dx) > Math.abs(dy) ? !b.classList.contains("scroll") && can(b.scrollLeft, b.clientWidth, b.scrollWidth, dx) : !b.classList.contains("hs") && can(b.scrollTop, b.clientHeight, b.scrollHeight, dy);
		}
		if (!from.ok) stop(e);
	}, hard);
	/* the keyboard pushes the page up: back when it is gone */
	addEventListener("scroll", () => { if ((scrollX || scrollY) && !(document.activeElement && document.activeElement.matches("input"))) scrollTo(0, 0); });
	document.addEventListener("focusout", () => setTimeout(() => scrollTo(0, 0), 60));
}

/* keys that act when the finger lands, as an instrument's do. The others wait for the finger to go: what loses something, what opens a
   sheet, what has another meaning when it is held, and everything in a list that can be scrolled from there */
const QUICK = new Set(["track", "play", "rec", "top", "view", "songTab", "mixTab", "bar", "sec", "soundTab"]);
function quickKey(e) {
	const el = e.target.closest && e.target.closest("[data-a]"); if (!el || !QUICK.has(el.dataset.a) || el.disabled || e.button) return null;
	for (let b = el.closest(".hs,.scroll"); b; b = b.parentElement && b.parentElement.closest(".hs,.scroll")) if (b.classList.contains("hs") ? b.scrollWidth > b.clientWidth + 1 : b.scrollHeight > b.clientHeight + 1) return null;
	return el;
}
function pointers() {
	let acted = false;	/* the click that this touch leaves behind has been answered */
	const app = $("#app"), by = Touch.by;
	const pads = new Set(["pads", "grid", "mute"]);
	app.addEventListener("pointerdown", e => {
		Sound.wake();
		at.x = e.clientX; at.y = e.clientY;
		const el = e.target.closest && e.target.closest("[data-g]");
		mine = !!el;
		Swipe.down(e); Grip.down(e);
		const key = el ? null : quickKey(e); acted = !!key;
		if (key) { Acts[key.dataset.a](key.dataset.v, key, e); return; }
		if (!el || (e.pointerType === "mouse" && e.button)) return;
		const kind = el.dataset.g, g = G[kind];
		if (!pads.has(kind) && [...by.values()].some(q => !pads.has(q.kind) && !(kind === "val" && q.kind === "val"))) return;	/* several values, else one thing at a time */
		const p = g.down(e, el);
		if (!p) return;
		by.set(e.pointerId, { kind, g, p, el });
		try { el.setPointerCapture(e.pointerId); } catch (_) { /* it went away */ }
		if (kind !== "note") e.preventDefault();
	});
	app.addEventListener("pointermove", e => {
		const q = by.get(e.pointerId);
		if (q) { q.g.move(e, q.p, q.el); return; }
		Swipe.move(e); Grip.move(e);
	});
	const end = cancelled => e => {
		const q = by.get(e.pointerId);
		if (q) { by.delete(e.pointerId); if (cancelled && q.kind !== "pads" && q.kind !== "grid" && q.kind !== "xy" && q.kind !== "erase" && q.kind !== "mute") { clearTimeout(Touch.stepTimer); q.el.classList.remove("hold2"); if (q.kind === "step") q.g.dark(q.p); if (q.p.flick) Flick.end(e, q.p, true); clearInterval(q.p.every); Lcd.letGo(); S().drag = null; paint(); } else q.g.up(e, q.p); return; }
		Grip.up(); Swipe.up(e, cancelled);
	};
	app.addEventListener("pointerup", end(false));
	app.addEventListener("pointercancel", end(true));
	app.addEventListener("click", e => {
		const el = e.target.closest("[data-a]");
		if (e.detail && acted) { acted = false; return; }
		if (el && e.detail && (mine || performance.now() < blocked)) return;
		if (el) { Acts[el.dataset.a](el.dataset.v, el, e); return; }
		/* a keyboard or VoiceOver press on something that is dragged */
		const g = e.detail === 0 && e.target.closest("[data-g]");
		if (g) { const r = g.getBoundingClientRect(), f = { clientX: r.left + r.width / 2, clientY: r.top + r.height / 3, pointerId: -1 }; const t = e.target.closest("[data-t],.cell"); if (t) { const q = t.getBoundingClientRect(); f.clientX = q.left + q.width / 2; f.clientY = q.top + q.height / 3; } const k = G[g.dataset.g], p = k.down(f, g); if (p) setTimeout(() => k.up(f, p, g), 150); }
	});
	app.addEventListener("keydown", e => {
		const el = e.target.closest && e.target.closest("[data-g=val]"), up = { ArrowUp: 1, ArrowRight: 1, ArrowDown: -1, ArrowLeft: -1 }[e.key];
		if (el && up) { e.preventDefault(); const v = value(el.dataset.v), x = clamp((v.start ? v.start(v.get()) : v.get()) + up * (e.shiftKey ? 10 : 1), v.min ?? 0, v.max ?? 127); v.set(x, 0); say(`${v.name} ${v.fmt(x)}`); }
		else if (e.key === " " && e.target === document.body) Acts.play();
	});
	addEventListener("contextmenu", e => e.preventDefault());
	still();
	document.addEventListener("dblclick", e => e.preventDefault());
}
