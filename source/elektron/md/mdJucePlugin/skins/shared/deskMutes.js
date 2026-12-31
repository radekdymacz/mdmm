"use strict";
/* The mute pads (1.0), both editors: one big pad a track in the strip under the top bar, where the shelf's patterns and kits
   stand (deskShelf.js shows this page of it for the MUTES key over the rail and for Shift+M). Made for fingers: every
   pointer has its own pad, so four fingers change four tracks.
     A tap mutes or unmutes. Holding a pad (HOLD ms) is a solo for as long as it is held, over both machines; two held pads are two solos. What
     was muted before is muted after it.
     AT ONCE: a tap acts at once. ON THE BAR: while the machine plays, taps wait (the pads blink) and go out together just
     before the pattern starts over, so all of them are heard from step 1; a second tap takes one back. With two machines
     the longer pattern's end counts.
     ALL ON takes off every mute and every solo.
   The page gives its machine as a face:
     MutePads.connect({ name, tracks(), ready(), mute([[t, on], ...]), solo(tracks), allOn(), clock() })
       tracks() -> [{name, tip, muted, solo, can, empty}]   muted, solo: as the person set them; empty: nothing on it (its pad is dim)   solo: the soloed tracks, [] ends it
       clock() -> {playing, step, len, ms}   the step that plays, the pattern's length and one step's time
     MutePads.step()   the page says every step
       quiet() -> true while the solo is on the other machine: nothing here is heard; away(on, name) says so (a page with both)
     MutePads.others()   lets go of the other machine's solo
     MutePads.join(other, first)   a page with both machines gives each editor the other one's face (MutePads.face): the strip
       then holds both, first says that the other one stands at the left. MutePads.changed() on the
       other's page draws this one, and follow(on) takes its choice of when.
   Plain DOM, ES2020. The part without a page (Mute logic below) is tested by deskMutesTest.js. */
const MutePads = (() => {
	const HOLD = 250, LEAD = [45, 90];
	/* When this pass of the pattern began (ms), from the steps the page reports. A page in the background reports late and only
	   every few steps, never early: so the earliest answer of one pass is the true one (an answer
	   4 steps off is another start). was: {step, ms, start} or null */
	function began(was, step, ms, now) {
		const start = now - step * ms;
		return { step, ms, start: was && step > was.step && ms === was.ms && start - was.start < 4 * ms ? Math.min(was.start, start) : start };
	}
	/* how long to wait until the change goes out: a little before the pattern starts over; null: nothing plays */
	function wait(c, now) {
		if (!c || !c.playing || !(c.len > 0) || !(c.ms > 0) || c.start == null) return null;
		const pass = c.len * c.ms, left = pass - ((now - c.start) % pass + pass) % pass, lead = Math.min(LEAD[1], Math.max(LEAD[0], c.ms * 0.6));
		return Math.max(0, left - lead);
	}
	/* the clock that counts: the longest pattern of the machines that play */
	const longest = clocks => clocks.filter(c => c && c.playing && c.len > 0).sort((a, b) => b.len * b.ms - a.len * a.ms)[0] || null;
	let faces = [], own = null, raw = null, el = null, onBar = false, timer = 0, others = () => { };
	const waiting = new Map(), held = new Map(), pads = new Map();	/* "face:track" -> on; pointer -> what it holds; pads by key */
	const set = (e, k, v) => { if (e.getAttribute(k) !== v) e.setAttribute(k, v); };
	const text = (e, v) => { if (e.textContent !== v) e.textContent = v; };
	const clocks = () => faces.map(f => f.clock());
	const playing = () => clocks().some(c => c.playing);
	const split = key => key.split(":").map(Number);
	/* the changes, a machine at a time in one go */
	function send(changes) {
		faces.forEach((f, m) => { const list = changes.filter(([key]) => split(key)[0] === m).map(([key, on]) => [split(key)[1], on]); if (list.length) f.mute(list); });
		draw();
	}
	function flush() { clearTimeout(timer); timer = 0; const w = [...waiting]; waiting.clear(); if (w.length) send(w); else draw(); }
	function tap(key) {
		const [m, t] = split(key), tr = faces[m].tracks()[t]; if (!tr || !tr.can || !faces[m].ready()) return;
		if (onBar && playing()) { if (waiting.has(key)) waiting.delete(key); else waiting.set(key, !tr.muted); draw(); step(); return; }
		send([[key, !tr.muted]]);
	}
	/* the held pads are the solo of all machines, over the ones that were there before the first finger. A page with both machines
	   keeps the one without a solo silent (web/pair/pair.js): a held track plays alone */
	const base = new Map();
	function hold() {
		const solo = [...held.values()].filter(h => h.solo).map(h => split(h.key));
		faces.forEach((f, m) => {
			const mine = solo.filter(k => k[0] === m).map(k => k[1]), now = f.tracks().flatMap((x, t) => x.solo ? [t] : []);
			if (mine.length || solo.length && now.length) { if (!base.has(m)) base.set(m, now); f.solo([...new Set(mine)]); }
			else if (!solo.length && base.has(m)) { f.solo(base.get(m)); base.delete(m); }
		});
		draw();
	}
	function down(e) {
		const p = e.target.closest("[data-mtpad]"); if (!p || p.disabled || e.button > 0 || e.ctrlKey) return;
		const key = p.dataset.mtpad, h = { key, solo: false }; try { p.setPointerCapture(e.pointerId); } catch (_) { /* a pointer made by a test */ }
		held.set(e.pointerId, h); p.classList.add("down"); h.t = setTimeout(() => { h.solo = true; hold(); }, HOLD);
	}
	function up(e) {
		const h = held.get(e.pointerId); if (!h) return; held.delete(e.pointerId); clearTimeout(h.t); const p = pads.get(h.key); if (p) p.b.classList.remove("down");
		if (h.solo) hold(); else if (e.type === "pointerup") tap(h.key);
	}
	/* a window that loses the pointer or the focus: no solo stays behind */
	function release() { let any = false; for (const h of held.values()) { clearTimeout(h.t); any = any || h.solo; const p = pads.get(h.key); if (p) p.b.classList.remove("down"); } held.clear(); if (any) hold(); }
	function click(e) {
		const t = e.target.closest("button"); if (!t || t.disabled) return;
		if (t.dataset.mtwhen) { follow(t.dataset.mtwhen === "bar"); others(onBar); }
		else if ("mton" in t.dataset) { waiting.clear(); clearTimeout(timer); timer = 0; faces.forEach(f => { if (f.tracks().some(x => x.muted || x.solo)) f.allOn(); }); draw(); }
		else if (t.dataset.mtpad && !e.detail) tap(t.dataset.mtpad);	/* the keyboard's click; a pointer's is up() */
	}
	/* at once or on the bar: one choice, also for the other editor */
	function follow(on) { if (on != null) onBar = on; if (!onBar && waiting.size) flush(); else draw(); }
	const esc = s => String(s).replace(/[&<>"]/g, c => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c]));
	let shape = "";
	function build() {
		const keys = `<div class="shbanks shmode" role="group" aria-label="When a mute acts"><button type="button" data-mtwhen="once" aria-pressed="true" title="A tap acts at once">At once</button><button type="button" data-mtwhen="bar" aria-pressed="false" title="While the machine plays, taps wait and act together when the pattern starts over">On the bar</button></div>`
			+ `<button type="button" class="shall" data-mton title="Take off every mute and every solo">All on</button>`;
		el.innerHTML = faces.map((f, m) => `<section class="shgroup" aria-label="${esc(f.name)} mutes"><header><span class="cap">${esc(f.name)}</span>${m ? "" : `<span class="shnote">Tap: mute · Hold: solo</span>`}<span class="shgap"></span>${m === faces.length - 1 ? keys : ""}</header><div class="shpads">`
			+ f.tracks().map((_, t) => `<button type="button" class="shpad shmute" data-mtpad="${m}:${t}"><span class="shtop"><b>${t + 1}</b><small></small></span><span class="shname"></span></button>`).join("") + "</div></section>").join("");
		el.classList.toggle("one", faces.length === 1); pads.clear();
		for (const b of el.querySelectorAll("[data-mtpad]")) pads.set(b.dataset.mtpad, { b, sub: b.querySelector("small"), name: b.querySelector(".shname") });
	}
	function draw() {
		if (!el || el.hidden || !own) return;
		const now = faces.map(f => f.tracks().length).join(); if (now !== shape) { release(); waiting.clear(); shape = now; build(); }
		const soloing = faces.map(f => !!f.quiet?.() || f.tracks().some(x => x.solo));
		faces.forEach((f, m) => { const ready = f.ready(); f.tracks().forEach((x, t) => {
			const o = pads.get(m + ":" + t); if (!o) return; const w = waiting.get(m + ":" + t);
			text(o.name, x.name); text(o.sub, w != null ? (w ? "mutes" : "comes in") : x.solo ? "solo" : x.muted ? "muted" : "");
			const c = "shpad shmute" + (x.muted ? " mt" : "") + (x.solo ? " so" : "") + (soloing[m] && !x.solo ? " under" : "") + (x.empty ? " none" : "") + (w != null ? " q" : "") + (o.b.classList.contains("down") ? " down" : "");
			if (o.b.className !== c) o.b.className = c; o.b.disabled = !ready || !x.can;
			set(o.b, "aria-pressed", String(x.muted)); set(o.b, "aria-label", `Track ${t + 1} ${x.name}: ${x.muted ? "muted" : "on"}`); set(o.b, "title", x.tip || x.name);
		}); });
		for (const b of el.querySelectorAll("[data-mtwhen]")) set(b, "aria-pressed", String((b.dataset.mtwhen === "bar") === onBar));
		const all = el.querySelector("[data-mton]"); if (all) all.disabled = !waiting.size && !faces.some(f => f.tracks().some(x => x.muted || x.solo));
	}
	/* every step of a page: where its pattern is; the waiting changes get their time again (a tempo change moves it). A machine that
	   stopped lets them go at once */
	let run = null;
	function step() {
		const c = own && raw(); run = c && c.playing && c.step >= 0 ? (run && run.step === c.step && run.ms === c.ms ? run : began(run, c.step, c.ms, Date.now())) : null;
		if (!waiting.size) return;
		const l = longest(clocks()); if (!l) { flush(); return; }
		const ms = wait(l, Date.now()); if (ms != null) { clearTimeout(timer); timer = setTimeout(flush, ms); }
	}
	function connect(face) {
		raw = face.clock; own = Object.assign({}, face, { clock: () => Object.assign(raw(), { start: run ? run.start : null }) }); faces = [own]; el = document.querySelector("#shmutes"); if (!el) return;
		el.addEventListener("pointerdown", down); for (const t of ["pointerup", "pointercancel"]) el.addEventListener(t, up);
		el.addEventListener("click", click); el.addEventListener("contextmenu", e => e.preventDefault()); addEventListener("blur", release);
		document.addEventListener("click", e => { if (e.target.closest("#mutekey")) Shelf.press("mutes", null, !e.detail); });	/* the key over the rail */
	}
	function join(other, first, tell) { faces = other ? (first ? [other, own] : [own, other]) : [own]; others = tell || (() => { }); shape = ""; draw(); }
	/* the page's own mutes changed: this strip, and the other editor's when there are two */
	function changed() { if (raw && !raw().playing) run = null; if (waiting.size && !playing()) flush(); draw(); others(); }
	const letGo = () => { for (const f of faces) if (f !== own && f.tracks().some(x => x.solo)) f.solo([]); };
	return { connect, join, others: letGo, draw, follow, changed, step, release, wait, began, longest, get face() { return own; }, get waiting() { return waiting.size; } };
})();
if (typeof module !== "undefined") module.exports = { MutePads }; else window.MutePads = MutePads;
