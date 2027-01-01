"use strict";
/* The browser version's own sample: Record on the Sampler page (mdStudio/mdDeskSampler.js shows its keys once this script is there;
   the apps have no such script, so no key). The microphone or the chosen sound input is a take: its silence is left out, start and end
   are dragged on the display, it is heard as it will be, and it goes as a WAV through the way of Load sample… into the chosen ROM slot.
   A slot that holds a sample is asked about first; Undo sample brings the old one back. The take stays here until the next one, also when the
   dialog is closed. Taken over from the phone page (phone/phoneSampler.js). Its parts:
     SampleMic.connect({ctx(), load(slot, name, bytes)})  mdmmWeb.js: the page's sound and the way into the desk
     SampleMic.open(slot)                                 the dialog (#micpop) for ROM slot 0 to 47
     SampleMic.loaded(m)                                  the desk's sampleLoad message
     trim, piece, wav, move                               pure, for the test */
const SampleMic = (() => {
	const RATE = 44100, MOST = 20, LEAST = 441, $ = s => document.querySelector(s), clamp = (v, a, z) => Math.max(a, Math.min(z, v));
	let host = null, pop = null, state = "", bad = "", take = null, slot = 0, turn = 0, level = 0, done = null, sent = null, input = "", inputs = [], heard = null;
	/* ---- the take (pure) ---- */
	/* from where it is first heard to where it is last heard, no longer than fits; null: nothing was heard */
	function trim(pcm, most) {
		const W = 220, peaks = []; let top = 0;	/* 5 ms */
		for (let i = 0; i < pcm.length; i += W) { let m = 0; for (let j = i; j < Math.min(pcm.length, i + W); j++) m = Math.max(m, Math.abs(pcm[j])); peaks.push(m); top = Math.max(top, m); }
		if (top < .002) return null;
		const loud = v => v > top * .06, from = Math.max(0, peaks.findIndex(loud) - 1) * W, end = (peaks.length - [...peaks].reverse().findIndex(loud) + 8) * W;
		return { from, to: Math.min(pcm.length, Math.max(from + LEAST, end), from + Math.max(LEAST, Math.floor(most))) };
	}
	/* what goes to the machine: the piece, as loud as it can be, without a click at its ends */
	function piece({ pcm, from, to }) {
		const x = pcm.slice(from, to), n = x.length, f = Math.max(1, Math.min(88, n >> 2)); let top = 0; for (const v of x) top = Math.max(top, Math.abs(v));
		const g = Math.min(.95 / Math.max(top, 1e-5), 50); for (let i = 0; i < n; i++) x[i] *= g * Math.min(1, from ? i / f : 1, (n - 1 - i) / f); return x;
	}
	function wav(x) {
		const b = new ArrayBuffer(44 + x.length * 2), v = new DataView(b), s = (o, t) => { for (let i = 0; i < t.length; i++) v.setUint8(o + i, t.charCodeAt(i)); };
		s(0, "RIFF"); v.setUint32(4, 36 + x.length * 2, true); s(8, "WAVEfmt "); v.setUint32(16, 16, true); v.setUint16(20, 1, true); v.setUint16(22, 1, true); v.setUint32(24, RATE, true); v.setUint32(28, RATE * 2, true); v.setUint16(32, 2, true); v.setUint16(34, 16, true); s(36, "data"); v.setUint32(40, x.length * 2, true);
		for (let i = 0; i < x.length; i++) v.setInt16(44 + i * 2, Math.round(clamp(x[i], -1, 1) * 32767), true); return new Uint8Array(b);
	}
	/* an end to a new place. The piece is never longer than what fits: the other end comes along */
	function move(t, end, at, most) {
		const n = t.pcm.length, least = Math.min(LEAST, n); most = Math.max(least, Math.floor(most)); at = Math.round(at);
		if (end) { t.to = clamp(at, least, n); t.from = clamp(t.from, Math.max(0, t.to - most), t.to - least); } else { t.from = clamp(at, 0, n - least); t.to = clamp(t.to, t.from + least, Math.min(n, t.from + most)); }
	}
	/* ---- the slot ---- */
	const bank = () => smpBank(), code = () => romCode(slot + 1);
	/* seconds that fit into that slot; four are kept for the recorders, as the desk counts (mdDesk.cpp, sampleRoom) */
	const room = () => { const b = bank(); return b ? clamp((b.capacity - b.rom.reduce((n, x) => n + (x.slot === slot ? 0 : x.length), 0)) / RATE - 4, 0, MOST) : MOST; };
	const named = () => { const has = bank() ? bank().rom.map(x => (x.name || "").trim()) : []; for (let i = 1; i < 10; i++) if (!has.includes("REC" + i)) return "REC" + i; return "REC"; };
	const clean = t => t.toUpperCase().replace(/[^A-Z0-9]/g, "").slice(0, 4);
	/* ---- recording ---- */
	async function start() {
		if (state) return;
		if (!(navigator.mediaDevices && navigator.mediaDevices.getUserMedia)) { bad = "This browser gives the page no microphone here. The page has to be opened over https."; draw(); return; }
		if (room() < .05) { bad = `The sample memory is full: erase a sample, or choose a slot with a long one to replace.`; draw(); return; }
		const mine = ++turn; state = "ask"; bad = ""; hush(); draw();
		let stream = null, ctx = null;
		const off = async () => { if (stream) stream.getTracks().forEach(t => { t.onended = null; t.stop(); }); if (ctx) await ctx.close().catch(() => { }); stream = ctx = null; };
		try {
			if (V.playing) cmd("stop", {});	/* or the microphone hears the beat from the speakers */
			/* without the browser's work for calls: it takes music for noise */
			const plain = { echoCancellation: false, noiseSuppression: false, autoGainControl: false };
			stream = await navigator.mediaDevices.getUserMedia({ audio: input ? { ...plain, deviceId: { exact: input } } : plain });
			if (mine !== turn) { await off(); return; }
			ctx = new AudioContext();	/* the input's own rate: not every browser joins two */
			await ctx.resume();
			const parts = [], most = Math.max(1, room()) * ctx.sampleRate; let n = 0, shown = 0;
			const hear = x => {
				if (state !== "on" || mine !== turn) return;
				parts.push(x); n += x.length; for (const v of x) level = Math.max(level * .9997, Math.abs(v));
				if (n - shown > ctx.sampleRate / 20) { shown = n; show(n / ctx.sampleRate, n / most); }
				if (n >= most) stop();
			};
			let node;
			try {
				const text = `registerProcessor("mdmm-mic",class extends AudioWorkletProcessor{process(i){const x=i[0];if(x&&x[0]){const o=new Float32Array(x[0]);if(x.length>1)for(let n=0;n<o.length;n++)o[n]=(o[n]+x[1][n])/2;this.port.postMessage(o,[o.buffer]);}return true;}})`;
				await host.worklet(ctx, text);
				node = new AudioWorkletNode(ctx, "mdmm-mic", { numberOfInputs: 1, numberOfOutputs: 1 }); node.port.onmessage = e => hear(e.data);
			} catch (_) { node = ctx.createScriptProcessor(2048, 1, 1); node.onaudioprocess = e => hear(new Float32Array(e.inputBuffer.getChannelData(0))); }
			ctx.createMediaStreamSource(stream).connect(node); node.connect(ctx.destination);	/* it gives silence; without an end nothing would ask it */
			inputs = (await navigator.mediaDevices.enumerateDevices().catch(() => [])).filter(d => d.kind === "audioinput" && d.deviceId && d.label);
			if (mine !== turn) { await off(); return; }
			level = 0; state = "on"; draw();
			/* until the key, the longest length, or an input that goes away */
			await new Promise(ok => { done = ok; stream.getTracks().forEach(t => { t.onended = ok; }); });
			done = null; state = "busy"; draw(); const rate = ctx.sampleRate; await off();
			const all = new Float32Array(n); let at = 0; for (const x of parts) { all.set(x, at); at += x.length; }
			const pcm = await even(all.subarray(0, Math.max(0, n - Math.round(rate * .06))), rate), ends = trim(pcm, room() * RATE);	/* without the click on Stop */
			if (ends) take = { pcm, name: named(), ...ends };
			else bad = pcm.length ? "Nothing was heard. Check the input and its level, then record again." : "That was too short. Record again.";
		} catch (e) {
			await off(); done = null; if (mine !== turn) return;
			const no = e && e.name;
			if (no === "OverconstrainedError") input = "";
			bad = no === "NotAllowedError" || no === "SecurityError" ? "The microphone is not allowed for this page. Allow it in the browser (beside the address), then click Record again."
				: no === "NotFoundError" || no === "OverconstrainedError" ? "That sound input is not there. Connect one, then click Record again." : "The input did not start. Close other programs that use it, then click Record again.";
			if (!/^(NotAllowed|NotFound|Overconstrained)Error$/.test(no)) console.warn("[desk] microphone:", e);
		}
		state = ""; draw();
	}
	function stop() { if (done) done(); else if (state === "ask") { turn++; state = ""; draw(); } }
	async function even(x, rate) {
		if (rate === RATE || !x.length) return x;
		const o = new OfflineAudioContext(1, Math.max(1, Math.ceil(x.length * RATE / rate)), RATE), b = o.createBuffer(1, x.length, rate), s = o.createBufferSource();
		b.copyToChannel(x, 0); s.buffer = b; s.connect(o.destination); s.start(); return (await o.startRendering()).getChannelData(0);
	}
	function show(t, part) {
		const e = $("#mictime"), l = $("#miclevel"), b = $("#micbar"); if (!e) return;
		e.textContent = t.toFixed(1) + " s"; b.style.width = part * 100 + "%"; l.style.width = clamp(1 + 20 * Math.log10(Math.max(level, 1e-3)) / 60, 0, 1) * 100 + "%";
	}
	/* ---- heard as it will be ---- */
	function hush() { if (heard) { heard.onended = null; try { heard.stop(); } catch (_) { /* it is over */ } } heard = null; }
	function listen() {
		if (heard) { hush(); face(); return; }
		const ctx = host.ctx(), x = piece(take); if (!ctx) return;
		ctx.resume().catch(() => { });
		const b = ctx.createBuffer(1, x.length, RATE), s = heard = ctx.createBufferSource(), g = ctx.createGain(); g.gain.value = .3;	/* as a full track plays it (webMachine.cpp) */
		b.copyToChannel(x, 0); s.buffer = b; s.connect(g); g.connect(ctx.destination); s.onended = () => { if (heard === s) { heard = null; face(); } }; s.start(); face();
	}
	function face() { const b = pop.querySelector('[data-mic="listen"]'); if (b) { b.textContent = heard ? "Stop" : "Listen"; b.setAttribute("aria-pressed", String(!!heard)); } }
	/* ---- into the machine ---- */
	async function put(track, sure) {
		if (!take || state || !bank()) return;
		const x = bank().rom[slot];
		if (!take.name) take.name = named();
		if (smpLoad && smpLoad.state === "sending") { bad = "A sample is on its way. Wait a moment, then save again."; draw(); return; }
		if (room() < .05) { bad = "The sample memory is full: erase a sample, or choose a slot with a long one to replace."; draw(); return; }
		if (!x.empty && !sure) {
			ask(`Replace ${code()}${x.name ? " " + DeskText(x.name.trim()) : ""}? Every track that plays it gets the new sample. Undo sample brings the old one back.`, [["Replace", "danger", () => put(track, true)], ["Cancel", "", () => { }]]);
			return;
		}
		move(take, 1, take.to, room() * RATE); state = "send"; bad = ""; hush(); draw();
		const at = slot, into = S.sel, r = await new Promise(ok => { sent = ok; host.load(at, take.name + ".wav", wav(piece(take))); setTimeout(() => ok({ state: "late", text: "The sample did not arrive in time. Look at the slot, then try again." }), 60000); });
		sent = null; state = "";
		if (r.state !== "done") { bad = r.text || "The sample did not go in. Try again."; draw(); return; }
		take = null; pop.hidden = true; S.smpSlot = "ROM" + (at + 1);
		if (track) { S.sel = into; S.keepFx = true; setMachine(romCode(at + 1)); toast(`Track ${into + 1} now plays ${romCode(at + 1)}.`); }
		scheduleRender();
	}
	/* ---- the dialog ---- */
	const DeskText = t => t.replace(/[&<>"]/g, c => `&#${c.charCodeAt(0)};`);
	const key = (what, label, cls = "", extra = "") => `<button type="button" class="${cls}" data-mic="${what}" ${extra}>${label}</button>`;
	function draw() {
		if (!pop) return;
		const on = state === "on", has = take && !state, b = bank(), x = b && b.rom[slot], len = has ? (take.to - take.from) / RATE : 0;
		if (state === "send") pop.dataset.busy = "1"; else delete pop.dataset.busy;
		const chooser = inputs.length > 1 && !state ? `<label class="micin"><span class="ilab">Input</span><select id="micin">${[["", "The browser's choice"], ...inputs.filter(d => d.deviceId !== "default").map(d => [d.deviceId, d.label])].map(([v, t]) => `<option value="${DeskText(v)}"${v === input ? " selected" : ""}>${DeskText(t)}</option>`).join("")}</select></label>` : "";
		const lcd = on ? `<div class="miclcd on"><b id="mictime">0.0 s</b><span>of ${room().toFixed(0)} s</span><i class="miclev"><u id="miclevel"></u></i><i class="micbar"><u id="micbar"></u></i></div>`
			: has ? `<div class="miclcd wave"><canvas></canvas><i class="out a"></i><i class="out z"></i>${["Start", "End"].map((n, i) => `<button type="button" class="mich ${i ? "z" : "a"}" data-end="${i}" role="slider" aria-label="${n}" aria-valuemin="0" title="${n}: drag, or the arrow keys (Shift: finer)"></button>`).join("")}</div>`
				: `<div class="miclcd"><span>${state === "ask" ? "Waiting for the microphone: allow it in the browser" : state === "busy" ? "One moment" : state === "send" ? `Into ${code()}` : `Up to ${room().toFixed(0)} s`}</span></div>`;
		pop.innerHTML = `<div class="libhead"><span class="cap">Record a sample</span><span class="lcdchip">${code()}${x && !x.empty ? " · " + DeskText((x.name || "in use").trim()) : " · empty"}</span>${key("close", typeof rowIcon === "function" ? rowIcon("close") : "Close", "libx", `aria-label="Close" title="Close (Esc)"${state === "send" ? " disabled" : ""}`)}</div>
			${lcd}
			<p class="micsay" role="status">${bad ? DeskText(bad) : on ? "Recording. The beat is stopped." : has ? `<span id="miclen"></span>` : state ? "" : "Silence before and after is left out. A beat that plays is stopped."}</p>
			${chooser}
			${has ? `<label class="micname"><span class="ilab">Name</span><input id="micname" value="${DeskText(take.name)}" spellcheck="false" autocomplete="off" aria-label="Name, up to 4 letters"></label>` : ""}
			<div class="micfoot">${on ? key("stop", "<i class=\"sq\"></i>Stop", "rec") : key("start", `<i class="dot"></i>${take ? "Record again" : "Record"}`, has ? "" : "rec", state ? "disabled" : "")}${has ? key("listen", "Listen", "", 'aria-pressed="false"') : ""}<span class="grow"></span>${has ? key("track", `Save and put on track ${S.sel + 1}`, "", `title="Into ${code()}, and track ${S.sel + 1} plays it"`) + key("save", `Save in ${code()}`, "cream") : ""}</div>`;
		if (has) ends();
		if (!pop.hidden && !pop.contains(document.activeElement)) { const f = pop.querySelector(on ? '[data-mic="stop"]' : has ? '[data-mic="save"]' : '[data-mic="start"]:not(:disabled)'); if (f) f.focus({ preventScroll: true }); }
	}
	function ends() {
		const box = pop.querySelector(".miclcd.wave"), c = box && box.querySelector("canvas"); if (!c) return;
		const n = take.pcm.length, pc = v => v / n * 100 + "%", h = box.querySelectorAll(".mich");
		[take.from, take.to].forEach((v, i) => { h[i].style.left = pc(v); h[i].setAttribute("aria-valuemax", (n / RATE).toFixed(2)); h[i].setAttribute("aria-valuenow", (v / RATE).toFixed(2)); });
		box.querySelector(".out.a").style.width = pc(take.from); box.querySelector(".out.z").style.width = pc(n - take.to);
		$("#miclen").textContent = `${((take.to - take.from) / RATE).toFixed(2)} s of ${(n / RATE).toFixed(2)} s. Drag the start and the end.`;
		const dpr = devicePixelRatio || 1, W = Math.round(c.clientWidth * dpr), H = Math.round(c.clientHeight * dpr); if (!W || (c.width === W && c.dataset.drawn)) return;
		c.width = W; c.height = H; c.dataset.drawn = "1"; const g = c.getContext("2d"), col = Math.max(1, Math.round(W / (3 * dpr))); let top = .01; const l = [];
		for (let i = 0; i < col; i++) { let lo = 0, hi = 0; for (let j = Math.floor(i * n / col), e = Math.max(j + 1, Math.floor((i + 1) * n / col)); j < e; j++) { const v = take.pcm[j]; if (v < lo) lo = v; if (v > hi) hi = v; } l.push([lo, hi]); top = Math.max(top, -lo, hi); }
		g.fillStyle = cssv("--ink"); l.forEach(([lo, hi], i) => { const x = Math.round(i * W / col), y = Math.round(H / 2 - hi / top * H * .44); g.fillRect(x, y, Math.round((i + 1) * W / col) - x, Math.max(Math.round(dpr), Math.round((hi - lo) / top * H * .44))); });
	}
	function close() { if (!pop || state === "send") return; if (state === "on") { stop(); return; } if (state === "ask") stop(); hush(); pop.hidden = true; }
	function make() {
		pop = document.createElement("div"); pop.id = "micpop"; pop.className = "libpop micpop"; pop.hidden = true; pop.setAttribute("role", "dialog"); pop.setAttribute("aria-label", "Record a sample"); document.body.appendChild(pop);
		pop.addEventListener("click", e => {
			const b = e.target.closest("[data-mic]"); if (!b || b.disabled) return;
			({ close, start, stop, listen, save: () => put(false), track: () => put(true) })[b.dataset.mic]();
		});
		let held = null;
		pop.addEventListener("pointerdown", e => {
			const box = e.target.closest(".miclcd.wave"); if (!box || e.button) return;
			const r = box.getBoundingClientRect(), at = (e.clientX - r.left) / r.width * take.pcm.length, h = e.target.closest(".mich");
			held = { box, end: h ? +h.dataset.end : Math.abs(at - take.from) < Math.abs(at - take.to) ? 0 : 1, id: e.pointerId }; box.setPointerCapture(e.pointerId);
			box.querySelectorAll(".mich")[held.end].focus({ preventScroll: true }); if (!h) shift(at); e.preventDefault();
		});
		const shift = at => { hush(); face(); move(take, held.end, at, room() * RATE); ends(); };
		pop.addEventListener("pointermove", e => { if (!held || !take) return; if (!e.buttons) { held = null; return; } const r = held.box.getBoundingClientRect(); shift((e.clientX - r.left) / r.width * take.pcm.length); });
		for (const t of ["pointerup", "pointercancel"]) pop.addEventListener(t, () => { held = null; });
		pop.addEventListener("keydown", e => {
			const h = e.target.closest(".mich"), d = { ArrowLeft: -1, ArrowDown: -1, ArrowRight: 1, ArrowUp: 1 }[e.key];
			if (h && d) { e.preventDefault(); e.stopPropagation(); hush(); face(); move(take, +h.dataset.end, take[+h.dataset.end ? "to" : "from"] + d * take.pcm.length / (e.shiftKey ? 1000 : 100), room() * RATE); ends(); }
			else if (e.target.id === "micname") { e.stopPropagation(); if (e.key === "Enter") { e.preventDefault(); e.target.blur(); pop.querySelector('[data-mic="save"]').focus(); } else if (e.key === "Escape") { e.preventDefault(); close(); } }
		});
		pop.addEventListener("input", e => { if (e.target.id === "micname") { const at = e.target.selectionStart; e.target.value = take.name = clean(e.target.value); e.target.setSelectionRange(at, at); } });
		pop.addEventListener("change", e => { if (e.target.id === "micin") input = e.target.value; });
	}
	if (typeof document !== "undefined") {
		window.closeMic = close;	/* Esc (deskModal.js) */
		document.addEventListener("DOMContentLoaded", make);	/* before the dialogs are watched */
		addEventListener("resize", () => { if (pop && !pop.hidden && take && !state) ends(); });
	}
	return {
		connect(h) { host = h; }, close, trim, piece, wav, move,
		open(n) { if (!host || !pop) return; if (state) { pop.hidden = false; return; } slot = n; bad = ""; pop.hidden = false; if (take) move(take, 1, take.to, room() * RATE); draw(); },
		loaded(m) { if (sent && m.slot === slot && m.state !== "sending") sent(m); },
		get state() { return { state, bad, slot, level, take: take && { name: take.name, from: take.from, to: take.to, length: take.pcm.length } }; }
	};
})();
if (typeof module !== "undefined") module.exports = { SampleMic };
