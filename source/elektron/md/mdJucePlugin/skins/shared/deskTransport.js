"use strict";
/* The transport beyond PLAY and STOP, both editors (wave 2, doc/modern-ux/DESIGN-machine-menus.md §2): the ▶ key's menu,
   the TEMPO pop-up under the LCD's tempo, and the words and numbers they share. Nothing here knows a machine: each page
   gives a host with its own commands.
     The ▶ menu (right-click ▶, or the ▾ in its corner, so nothing is only behind a right-click): Play / Stop, Pause /
     Continue, Record, Panic, each with its key. menuItems(state, host) is the list (pure); openMenu(x, y, state, host)
     shows it (deskMenu.js). state: {playing, paused, rec, step, can: {pause, record, stepRecord, panic}, reasons: {name: words}}.
     host: play(), stop(), pauseToggle(), record(), panic(), recordLabel, stepRecord() (optional: the MM's STEP RECORDING). Paused, the first entry is Stop (it ends the
     pause) and the second Continue.
     The TEMPO pop-up (the machine's TEMPO menu): BPM − / + (⇧: a tenth), TAP, NUDGE −10 % / +10 % while held (the keys -
     and = too), "Change on release" (the tempo drag sends at the release; ⌥-drag the tempo does it once), the sync line.
     openTempo(anchor, host): host.bpm() the tempo shown, set(bpm), nudge(pct) (0 = let go), tap(), refused() the reason
     the tempo cannot be set here or "" (a DAW sets it), sync: {text: () => words, html?: () => markup, click?(action),
     global?: () => void}.
     Ableton Link (the standalone app only; its "link" message, doc/modern-ux/data-contract.md): setLink(message, send) keeps
     it, and the sync line becomes INT | EXT | LINK with the number of other apps and, while it is on, "Start and stop
     together". The host adds sync.ext() (TEMPO IN is external) and sync.setExt(on). Without the message (a plug-in, the
     web page) the sync line is the host's own. linkSlot() is the LCD's sync slot while it is on: {text, tip} or null.
     delayed() / setDelayed(on): "Change on release", remembered in this browser only (a convenience, nothing breaks
     without it). nudged(bpm, pct) and clampBpm(v) are the numbers. Plain DOM, ES2020. */
const DeskTransport = (() => {
	const NUDGE = 10;
	const KEY = "desk.tempoDelayed";
	const esc = s => String(s).replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;").replace(/"/g, "&quot;");
	const clampBpm = v => Math.max(30, Math.min(300, Math.round(v * 10) / 10));
	/* the tempo while a nudge is held: pct % off, to a tenth of a BPM */
	const nudged = (bpm, pct) => clampBpm(bpm * (100 + pct) / 100);

	/* ---- the ▶ menu (pure list) ---- */
	function menuItems(st, h) {
		const can = st.can || {}, why = st.reasons || {};
		const items = [
			{ id: "play", label: st.playing || st.paused ? "Stop" : "Play", key: "Space", enabled: can.transport !== false, run: () => st.playing || st.paused ? h.stop() : h.play() },
			{ id: "pause", label: st.paused ? "Continue" : "Pause", key: "⇧Space", enabled: can.transport !== false && (st.playing || st.paused), run: () => h.pauseToggle() },
			{ id: "record", label: h.recordLabel || "Record", key: "⌥Space", enabled: can.record !== false, run: () => h.record() },
			/* wave 7, the Monomachine only (a host with stepRecord): STEP RECORDING, while stopped */
			...(h.stepRecord ? [{ id: "steprecord", label: st.step ? "Step record: done" : "Step record", key: "⇧-click ●", enabled: can.stepRecord !== false && (!!st.step || !(st.playing || st.paused)), run: () => h.stepRecord() }] : []),
			/* a machine with TRIG keys to press (the MM's own OS): GRID RECORDING, while stopped */
			...(h.gridRecord ? [{ id: "gridrecord", label: "Grid record", enabled: can.stepRecord !== false && !(st.playing || st.paused || st.rec || st.step), run: () => h.gridRecord() }] : []),
			"-",
			{ id: "click", label: "Click", checked: !!DeskClick.click, key: "⇧C", run: () => DeskClick.set("click", !DeskClick.click) },
			{ id: "countin", label: "Count-in", checked: !!DeskClick.count, enabled: !DeskClick.refused(), run: () => DeskClick.set("count", !DeskClick.count) },
			{ id: "firsthit", label: "First hit starts", checked: !!DeskClick.first, enabled: !DeskClick.follows(), run: () => DeskClick.set("first", !DeskClick.first) },
			"-",
			{ id: "panic", label: "Panic: all voices off", key: "⌘.", enabled: can.panic !== false, run: () => h.panic() }
		];
		if (can.panic === false && why.panic) items.push({ note: why.panic });
		return items;
	}
	function openMenu(x, y, st, h) {
		if (typeof DeskMenu !== "undefined") DeskMenu.open(menuItems(st, h), x, y, { title: "Transport" });
	}

	/* ---- "Change on release" (this browser only) ---- */
	function delayed() { try { return localStorage.getItem(KEY) === "1"; } catch (_) { return false; } }
	function setDelayed(on) { try { localStorage.setItem(KEY, on ? "1" : "0"); } catch (_) { } }

	/* ---- Ableton Link ---- */
	let link = null, linkSend = null;
	function setLink(m, send) { link = m; linkSend = send; draw(); }
	const linkOn = () => !!(link && link.on);
	const others = n => n ? `${n} other app${n > 1 ? "s" : ""}` : "no other app yet";
	function linkSlot() {
		if (!linkOn()) return null;
		return { text: link.waiting ? "Bar.." : link.peers ? "Link " + link.peers : "Link",
			tip: `Ableton Link: ${others(link.peers)}. ` + (link.waiting ? "Starts at the next bar." : "Tempo and beat are shared; click the tempo to change it.") };
	}
	function linkHtml() {
		const ext = !!host.sync?.ext?.(), at = linkOn() ? "link" : ext ? "ext" : "int", no = link.available === false;
		const key = (id, label, tip, off) => `<button data-tp="link:${id}" aria-pressed="${at === id}"${off ? " disabled" : ""} title="${esc(tip)}">${label}</button>`;
		return `<span class="seg">${key("int", "INT", "The machine's own tempo")}${key("ext", "EXT", "Follows MIDI clock (GLOBAL › Sync › Tempo in)")}`
			+ `${key("link", "LINK", no ? link.reason : "Ableton Link: tempo, beat and start / stop shared with Live and other Link apps on this network", no)}</span>`;
	}
	function linkClick(a) {
		const at = linkOn() ? "link" : host.sync?.ext?.() ? "ext" : "int";
		if (a === at) return;
		if (a === "link") linkSend({ op: "link", on: true, bpm: clampBpm(+host.bpm() || 120) });
		else if (linkOn()) linkSend({ op: "link", on: false, ext: a === "ext" });
		else host.sync?.setExt?.(a === "ext");
		setTimeout(draw, 0);
	}

	/* ---- the TEMPO pop-up ---- */
	let pop = null, host = null, anchorEl = null, held = 0, typed = false;
	const q = s => pop && pop.querySelector(s);
	function draw() {
		if (!pop || !host) return;
		const why = host.refused ? host.refused() : "", v = q("#tpv"), now = (+host.bpm() || 0).toFixed(1);
		if (v) { v.disabled = !!why; if (!typed && v.value !== now) { const all = document.activeElement === v; v.value = now; if (all) v.select(); } }	/* a number being typed stays */
		pop.querySelectorAll("[data-tp]").forEach(b => { if (b.dataset.tp !== "close" && b.dataset.tp !== "glob") { b.disabled = !!why; b.title = why || b.dataset.title || ""; } });
		pop.querySelectorAll("[data-ck]").forEach(b => { const c = b.dataset.ck === "count"; b.setAttribute("aria-pressed", String(DeskClick[b.dataset.ck]));
			if (b.dataset.ck === "first") { b.disabled = !!DeskClick.follows(); b.title = DeskClick.follows() || "First hit starts: ● waits, and the first key or pad you play starts the recording, on step 1"; }
			if (c) { b.disabled = !!DeskClick.refused(); b.title = DeskClick.refused() || "Four clicks, then a live recording starts (when the machine stands). ■ or ● gives it up"; } });
		if (linkOn() && !why) pop.querySelectorAll('[data-tp^="n"]').forEach(b => { b.disabled = true; b.title = "Link shares the tempo with the others: no nudge while it is on"; });
		/* only when it changed: a message between a press and its click must not replace the key */
		const s = q(".tsync"), row = host.sync ? syncRow() : ""; if (s && row !== s.dataset.row) { s.innerHTML = row; s.dataset.row = row; }
		const l = q(".tlink"); if (l) { l.hidden = !linkOn(); const c = l.querySelector("input"); if (c && link) c.checked = !!link.startStop; const n = l.querySelector(".hold"); if (n && link) n.textContent = others(link.peers); }
	}
	function syncRow() {
		const s = host.sync || {};
		return `<span class="ilab">Sync</span>${link ? linkHtml() : s.html ? s.html() : `<span class="note">${esc(s.text ? s.text() : "")}</span>`}`
			+ (s.global ? `<button data-tp="glob" class="tglob" title="GLOBAL › Sync: where the tempo comes from">Sync in GLOBAL →</button>` : "");
	}
	function place() {
		if (!pop || !anchorEl) return;
		const r = anchorEl.getBoundingClientRect(), w = pop.offsetWidth || 390, vw = document.documentElement.clientWidth || innerWidth;
		const left = Math.max(12, Math.min(vw - w - 12, r.left + r.width / 2 - 40));
		pop.style.left = left + "px"; pop.style.top = (r.bottom + 12) + "px";
		pop.style.setProperty("--ax", Math.max(10, r.left + r.width / 2 - left - 7) + "px");
	}
	function openTempo(anchor, h) {
		closeTempo();
		host = h; anchorEl = anchor;
		pop = document.createElement("div");
		pop.className = "tempopop"; pop.id = "tempopop"; pop.setAttribute("role", "dialog"); pop.setAttribute("aria-label", "Tempo");
		pop.innerHTML = `<div class="th1"><span class="cap">Tempo</span><span class="note">the machine's TEMPO menu</span><button class="libx" data-tp="close" aria-label="Close" title="Close (Esc)">${rowIcon("close")}</button></div>
			<div class="bpmrow"><input class="bpmbig" id="tpv" type="text" inputmode="decimal" autocomplete="off" spellcheck="false" maxlength="6" aria-label="Tempo in BPM" title="Type a tempo from 30 to 300, then Enter"><small>BPM</small>
				<button class="sq" data-tp="-1" data-title="−1 BPM (⇧: −0.1)" aria-label="Slower">−</button><button class="sq" data-tp="1" data-title="+1 BPM (⇧: +0.1)" aria-label="Faster">+</button>
				<button class="tap" data-tp="tap" data-title="Tap the tempo (also ⇧B): four taps or more set it">TAP</button></div>
			<div class="tr"><span class="ilab">Nudge</span><button data-tp="n-" data-title="Hold: 10 % slower while held (key -)">◂ −10 %<kbd>-</kbd></button><button data-tp="n+" data-title="Hold: 10 % faster while held (key =)">+10 % ▸<kbd>=</kbd></button><span class="hold">hold; let go = back</span></div>
			<label class="tr"><input type="checkbox" id="tpdelay"${delayed() ? " checked" : ""}> Change on release <span class="hold">⌥-drag the tempo: once</span></label>
			<div class="tr tclick"><span class="ilab">Click</span><button data-ck="click" title="A click on every beat while the machine plays; no recording has it (⇧C)">${rowIcon("click")}Click</button><button data-ck="count">${rowIcon("countin")}Count-in</button><button data-ck="first">${rowIcon("trig")}First hit</button></div>
			<div class="tr tsync"></div>
			<label class="tr tlink" hidden title="PLAY and STOP here start and stop the other apps, and theirs this machine, at the bar. In Live, switch on Start Stop Sync in its Link settings too"><span class="ilab"></span><input type="checkbox" id="tplinkss"> Start and stop together <span class="hold"></span></label>
			<div class="tnote">The tempo is global on the machine: a pattern does not store it, a song row can.</div>`;
		document.body.appendChild(pop);
		typed = false; field(q("#tpv"));
		anchor.closest(".f")?.classList.add("tempof");
		anchor.setAttribute("aria-expanded", "true");
		draw(); place();
		pop.addEventListener("click", e => {
			const ck = e.target.closest("[data-ck]"); if (ck?.dataset.ck && !ck.disabled) { const w = ck.dataset.ck; DeskClick.set(w, !DeskClick[w]); draw(); return; }
			const b = e.target.closest("[data-tp]"); if (!b || b.disabled) return;
			const a = b.dataset.tp;
			if (a === "close") { closeTempo(); return; }
			if (a === "glob") { closeTempo(); host.sync?.global?.(); return; }
			if (a === "tap") { host.tap(); setTimeout(draw, 0); return; }
			if (a === "-1" || a === "1") { host.set(clampBpm(+host.bpm() + (+a) * (e.shiftKey ? .1 : 1))); setTimeout(draw, 0); return; }
			if (a.startsWith("link:")) { linkClick(a.slice(5)); return; }
			if (a.startsWith("sync:")) host.sync?.click?.(a.slice(5));
		});
		pop.addEventListener("change", e => { if (e.target.id === "tpdelay") setDelayed(e.target.checked); if (e.target.id === "tplinkss") linkSend?.({ op: "link", startStop: e.target.checked }); });
		pop.addEventListener("pointerdown", e => { const b = e.target.closest('[data-tp="n-"],[data-tp="n+"]'); if (b && !b.disabled) nudge(b.dataset.tp === "n+" ? NUDGE : -NUDGE, b); });
		for (const ev of ["pointerup", "pointerleave", "pointercancel"]) pop.addEventListener(ev, () => { if (held && !keyHeld) nudge(0); });
		/* the number is ready to be typed over; on a touch screen it waits for its tap, or the keyboard would cover the page */
		setTimeout(() => { const v = pop && q("#tpv"); if (!v) return; if (v.disabled || matchMedia("(pointer: coarse)").matches) q('[data-tp="tap"]')?.focus({ preventScroll: true }); else { v.focus({ preventScroll: true }); v.select(); } }, 0);
		return pop;
	}
	/* the number as a field: digits go in, Enter sets it, ↑ ↓ one BPM (⇧: 0.1). The window's own keys work from it too: Space taps, - and = nudge.
	   No other key reaches the page behind */
	function field(v) {
		const set = bpm => { typed = false; host.set(clampBpm(bpm)); setTimeout(() => { draw(); if (pop && document.activeElement === v) v.select(); }, 0); };
		v.addEventListener("keydown", e => {
			const mod = e.metaKey || e.ctrlKey || e.altKey;
			if (e.key === "Tab" || mod) { if (e.key !== "Tab") e.stopPropagation(); return; }
			e.stopPropagation();
			if (e.key === "Enter") { e.preventDefault(); const x = readBpm(v.value); if (typed && x != null) set(x); else { typed = false; draw(); v.select(); } }
			else if (e.key === "ArrowUp" || e.key === "ArrowDown") { e.preventDefault(); set(+host.bpm() + (e.key === "ArrowUp" ? 1 : -1) * (e.shiftKey ? .1 : 1)); }
			else if (e.key === " ") { e.preventDefault(); if (!e.repeat) { typed = false; host.tap(); setTimeout(draw, 0); } }
			else if (e.key === "-" || e.key === "=") { e.preventDefault(); if (!e.repeat) { typed = false; nudgeKey(e.key, host, e.code); } }
			else if (e.key.length === 1 && !/[\d.,]/.test(e.key)) e.preventDefault();
		});
		v.addEventListener("input", () => { typed = true; });
		v.addEventListener("blur", () => { typed = false; draw(); });	/* left without Enter: as it was */
	}
	/* a typed tempo as a number, "120,5" too; null: none */
	const readBpm = s => { const m = /^\s*(\d+(?:[.,]\d*)?|[.,]\d+)\s*$/.exec(String(s)); return m ? +m[1].replace(",", ".") : null; };
	function closeTempo() {
		if (held) nudge(0);
		if (!pop) return;
		pop.remove(); pop = null;
		anchorEl?.closest(".f")?.classList.remove("tempof");
		anchorEl?.setAttribute("aria-expanded", "false");
	}
	const tempoShown = () => !!pop;
	/* a nudge held (pct, the button) or let go (0); the host sends it, the pop-up shows it */
	let keyHeld = "", codeHeld = "";
	function nudge(pct, btn) {
		if (pct === held || (pct && linkOn())) return;
		held = pct;
		pop?.querySelectorAll(".nudging").forEach(x => x.classList.remove("nudging"));
		if (btn) btn.classList.add("nudging");
		host?.nudge(pct);
		setTimeout(draw, 0);
	}
	/* the keys - and = held: a nudge while down (the page's key map says when they are free), let go at the key's release,
	   known by its place too: with Shift pressed meanwhile = comes up as + */
	function nudgeKey(key, h, code) {
		if (keyHeld) return;
		if (!pop) host = h;
		keyHeld = key; codeHeld = code || "";
		nudge(key === "=" ? NUDGE : -NUDGE, q(key === "=" ? '[data-tp="n+"]' : '[data-tp="n-"]'));
	}
	if (typeof document !== "undefined") {
		document.addEventListener("keyup", e => { if (keyHeld && (e.key === keyHeld || (codeHeld && e.code === codeHeld))) { keyHeld = ""; nudge(0); } }, true);
		addEventListener("blur", () => { if (keyHeld) { keyHeld = ""; nudge(0); } });
		document.addEventListener("keydown", e => { if (pop && e.key === "Escape") { e.preventDefault(); e.stopImmediatePropagation(); closeTempo(); } }, true);
		document.addEventListener("pointerdown", e => { if (pop && !pop.contains(e.target) && !(anchorEl && anchorEl.contains(e.target))) closeTempo(); }, true);
		document.addEventListener("keydown", e => { if (e.key === "Escape" && !e.defaultPrevented && DeskClick.armed && !e.target.closest?.("input,textarea,select")) { e.preventDefault(); DeskClick.key(); } });	/* First hit starts, given up */
		addEventListener("resize", () => place());
	}

	/* A press on the tempo that does not move is a click (it opens the pop-up); one that moves is the drag. */
	function bindClick(el, open) {
		let d = null;
		el.addEventListener("pointerdown", e => { d = { x: e.clientX, y: e.clientY }; }, true);
		el.addEventListener("pointermove", e => { if (d && (Math.abs(e.clientY - d.y) > 2 || Math.abs(e.clientX - d.x) > 2)) d.moved = true; }, true);
		el.addEventListener("pointerup", e => { const was = d; d = null; if (was && !was.moved && Math.abs(e.clientY - was.y) < 3 && Math.abs(e.clientX - was.x) < 3) setTimeout(open, 0); }, true);
	}

	return { menuItems, openMenu, openTempo, closeTempo, tempoShown, refreshTempo: draw, nudgeKey, nudgeHeld: () => held, bindClick, delayed, setDelayed, nudged, clampBpm, readBpm, NUDGE, setLink, linkOn, linkSlot };
})();
/* The click and the count-in, both editors (the TEMPO pop-up's row, the ▶ menu, ⇧C). The click is the machine's own
   (elektronData/mdClick.h: mixed in after it, so nothing records it); here it is told what to do with one message,
   {op: "click", on, ticks} and {op: "click", count, bpm}. All of it hangs on the bridge: before(message) sees each command on
   its way, so every key and menu that starts a recording gets the count-in, and any transport command gives it up.
     connect({send, playing, recording, ready, mult, bpm, hostTempo, ext, changed}): hostTempo() a DAW and ext() a MIDI clock
     start the machine, as Link does: then there is no count-in (refused() says why).
     even() tells the machine what changed (the page's top bar calls it when it draws). Both switches are this browser's. */
const DeskClick = (() => {
	const TICKS = { "1X": 6, "2X": 3, "3/2X": 4, "3/4X": 8 }, BEATS = 4;
	let host = null, sent = "", until = 0, timers = [];
	const read = k => { try { return localStorage.getItem("desk." + k) === "1"; } catch (_) { return false; } };
	const state = { click: read("click"), count: read("countIn"), first: read("firstHit") }, KEYS = { click: "click", count: "countIn", first: "firstHit" };
	const now = () => typeof performance !== "undefined" ? performance.now() : Date.now();
	const counting = () => now() < until;
	const show = n => { const r = typeof document !== "undefined" && document.querySelector("#rec"); if (r) { if (n) r.dataset.count = n; else delete r.dataset.count; } };
	function even() {
		if (!host) return;
		risen();
		if (!host.ready()) { sent = ""; return; }
		const ticks = TICKS[host.mult()] || 6, k = state.click ? "on " + ticks : "";
		if (k === sent) return;
		sent = k; host.send({ op: "click", on: state.click, ticks });
	}
	function set(what, on) {
		state[what] = !!on;
		try { localStorage.setItem("desk." + KEYS[what], on ? "1" : "0"); } catch (_) { }
		if (what === "click") even();
		if (what === "first") disarm();
		host?.changed?.();
	}
	/* something else starts the machine: then neither a count-in nor a first hit has a place */
	const follows = () => !host ? "" : host.hostTempo() ? "The DAW starts the machine." : DeskTransport.linkOn() ? "Link starts the machine at the bar." : host.ext() ? "The machine follows a MIDI clock." : "";
	/* why a count-in has no place */
	const refused = () => follows() ? follows() + " No count-in." : typeof window !== "undefined" && window.MDMM_WEB?.pair && !window.MDMM_WEB.pair.countIn ? "Not yet on the page with both machines." : "";
	function over() { until = 0; timers.forEach(clearTimeout); timers = []; show(0); }
	/* First hit starts: ● only waits (armed); the first key or pad the hand plays (hit(), right before its noteOn) starts the
	   recording and is its step 1: one command, {op: "record", t, vel, pitch}, so nothing comes between. ▶ starts it without one */
	let armed = false, hand = false, first = null, recAt = -1e9, rises = false, risesAt = 0;
	const lamp = () => { if (typeof document !== "undefined") document.querySelector("#rec")?.classList.toggle("armed", armed); };
	function disarm() { if (!armed) return; armed = false; lamp(); }
	/* the ● key: true when it was only armed, or let go of */
	function key() {
		if (!host || !host.ready()) return false;
		if (armed) { disarm(); host.say?.("Recording off."); return true; }
		if (!state.first || host.playing() || host.recording() || counting() || follows()) return false;
		armed = true; lamp(); host.say?.("Recording: the first hit starts."); return true;
	}
	const hit = () => { hand = armed; };
	/* ▶ within two seconds of ●, the machines' own order: the recording goes on */
	const justRec = () => { risen(); return now() - recAt < 2000 || rises && !!host?.playing() && now() - risesAt < 4000; };	/* the last: it plays, REC is on its way */
	/* a recording that waited for the machine (an edit on its way): a second from when it runs, if that is later. Asked by ▶ too:
	   the page may not have been drawn since */
	function risen() { if (!rises || !host?.recording()) return; rises = false; if (now() - risesAt < 10000) recAt = Math.max(recAt, now() - 1000); }
	const live = () => ({ op: "record", ...(host.live || {}) });
	/* a command on its way to the machine; what comes back goes instead of it */
	function before(m) {
		if (!host || m.op === "click") return m;
		const byHand = hand; hand = false;
		if (first && m.op === "noteOff" && m.t === first.t && m.pitch === first.pitch) {
			/* its key is up before the machine runs: the note ends a little later, never before it began */
			const left = 120 - (now() - first.at); first = null;
			if (left > 0) { const { id, ...off } = m; setTimeout(() => host.send(off), left); return { op: "click", count: 0, ...(id != null ? { id } : {}) }; }
		}
		if (armed) {
			if (m.op === "noteOn" && byHand) {
				disarm(); even(); recAt = risesAt = now(); rises = true; first = { t: m.t, pitch: m.pitch, at: now() };
				return { ...m, ...live() };
			}
			if (m.op === "play") m = { ...m, ...live() };
			if (["play", "record", "stop", "panic", "playFrom", "pause", "resume"].includes(m.op)) disarm();
		}
		const starts = m.op === "record" && (!m.mode || m.mode === "live");
		if (m.op === "record") { rises = starts && !host.recording() && !counting(); recAt = rises ? now() : -1e9; risesAt = now(); }
		if (m.op === "stop" || m.op === "panic") rises = false;
		if (counting()) {
			if (!["play", "record", "stop", "pause", "resume", "playFrom", "panic"].includes(m.op)) return m;
			over(); host.send({ op: "click", count: 0 });
			return m.op === "panic" ? m : { op: "stop" };
		}
		if (["play", "resume", "playFrom", "record"].includes(m.op)) even();
		if (!starts || !state.count || host.playing() || host.recording() || refused()) return m;
		const bpm = Math.max(30, Math.min(300, +host.bpm() || 120)), beat = 60000 / bpm;
		over(); until = now() + BEATS * beat; host.send({ op: "click", count: BEATS, bpm });
		for (let i = 0; i < BEATS; i++) timers.push(setTimeout(() => show(BEATS - i), i * beat));
		timers.push(setTimeout(over, BEATS * beat));
		return m;
	}
	function connect(h) { host = h; even(); }
	return { connect, even, before, set, refused, follows, counting, key, hit, justRec, get armed() { return armed; }, get first() { return state.first; }, get click() { return state.click; }, get count() { return state.count; } };
})();
/* The Erase key beside ▶, there only while a live recording plays (body.liverec): held, it is the Delete key held: the
   selected track's hits go as they pass. down and up: the page's own (eraseDown, eraseUp). */
function eraseKey(down, up) {
	const play = document.getElementById("play"); if (!play) return;
	const b = document.createElement("button");
	b.type = "button"; b.id = "erasekey"; b.className = "lt"; b.title = "Hold: the selected track's hits go as they play (Delete)"; b.setAttribute("aria-label", "Erase: hold");
	b.innerHTML = rowIcon("erase");
	play.after(b);
	let held = false;
	const off = () => { if (!held) return; held = false; b.classList.remove("held"); up(); };
	b.addEventListener("pointerdown", e => { if (e.button) return; e.preventDefault(); held = true; b.classList.add("held"); try { b.setPointerCapture(e.pointerId); } catch (_) { } down({ repeat: false }); });
	for (const ev of ["pointerup", "pointercancel", "lostpointercapture"]) b.addEventListener(ev, off);
}
if (typeof module !== "undefined") module.exports = { DeskTransport, DeskClick };
