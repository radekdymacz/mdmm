"use strict";
/* The Sampler (the UW's ROM and RAM machines): the slots in the rail, a RAM slot's set-up, take, steps and
   chops, a ROM slot's waveform and every ROM slot as a tile; the samples' waveforms (overview and detail),
   the audition, a sample file on its way to a ROM slot, and the sample screens of the Kit page. The chop
   drag is mdDeskGestures.js's. */

/* ===== Sampler (UW): real kit machines, pattern locks, recorder mutes, sample names (0x73) and P9:
   the slots' own waveforms (md-desk/samples, from the emulated machine's memory: ROM slots from flash,
   RAM buffers from the DSP) and a WAV or AIFF into a ROM slot (chooseSample: the plug-in reads the file
   and sends it as SDS; sampleLoad says how it goes). A real Machinedrum cannot send its sample audio
   (capabilities.sampleAudio). Not possible from here: a file into a RAM slot. 0.9, the sample manager (doc/release/0.9/
   md-sample-manager.md): copy, paste, RAM to ROM and undo of a slot's samples (sampleCopy, samplePaste, ramToRom,
   sampleUndo; sampleHistory says what the clipboard and the undo hold), export as WAV (sampleExport), the memory
   line and the sizes. ===== */
const NA = {
	ramLoad: "A file goes into a ROM slot. A RAM slot holds only what RAM-R records.",
	memory: "Sample memory in use: a real Machinedrum does not report it over MIDI.",
	names: "Sample names: a real Machinedrum takes a new name (Rename) but never reports names, so only the names sent this session are shown." };
/* P9: the slots as the plug-in read them (Docs.samples), or why there is nothing to draw. */
/* the browser version has a page of its own (web/page/mdmmSampler.js): the slots once, the chosen one above them, recording and RAM at
   the right. It uses what is here: the audition, the loading, the clipboard, the steps, the words. The apps keep this page */
const newSampler = () => typeof SamplerPage !== "undefined";
const smpBank = () => canDo(V, "sampleAudio") ? Docs.samples : null;
function smpSlotOf(kind, i) { const b = smpBank(); return b ? b[kind][i] : null; }
/* the sample slot machine m plays or records (["rom", 0-47], ["ram", 0-3]), or null */
function smpOfMachine(m) { return machineFacts(m, Cat).slot; }
function smpWhy(at) {
	if (!canDo(V, "sampleAudio")) return V.caps.reasons.sampleAudio || "This engine cannot read the samples.";
	if (!Docs.samples) return "Reading the samples from the machine…";
	if (at && at[0] === "ram" && !Docs.samples.ramReadable) return Docs.samples.ramReason;
	return "";
}
function smpTime(s) { return s && !s.empty && s.rate ? (s.length / s.rate).toFixed(2) + " s" : ""; }
const smpKb = s => Math.max(1, Math.round(s.length * 2 / 1024));	/* 16-bit mono, as the machine stores a ROM sample */
function smpInfo(s) { return !s ? "" : s.empty ? "empty" : `${smpTime(s)} · ${smpKb(s)} KB · ${s.length} samples · ${s.rate} Hz${s.loop ? " · loops" : ""}`; }
/* the memory as the editor counts it: the ROM slots and the four RAM buffers share the DSP's sample memory; free is
   what is left of it (the machine's own figure is not reported over MIDI) */
function smpMemory(b) {
	const ram = b.ramReadable ? b.ram.reduce((n, x) => n + x.length, 0) : 0, used = b.used + ram, free = Math.max(0, b.capacity - used);
	return { used, free, pct: Math.round(free / b.capacity * 100), text: `${(used / 44100).toFixed(1)} s used · ${(free / 44100).toFixed(1)} s free (${Math.round(free / b.capacity * 100)} %)` };
}
/* 0.9: the sample manager's clipboard and last undo step (sampleHistory) and the export's result (sampleExport) */
let smpHist = { clip: null, undo: null };
function onSampleHistory(m) { smpHist = m; if (S.ws === "sampler") scheduleRender(); }
function onSampleExport(m) { toast(m.text); }
/* 0.9: Erase (sampleErase): the machine's own keys pressed by the plug-in; running until done, stopped (nothing erased) or failed */
let smpErase = null;
function onSampleErase(m) {
	smpErase = m; if (m.state !== "running" && !(ownSteps() && m.state === "done")) toast(m.text);	/* the browser version says it itself */
	/* a step that did not find its screen: what the plug-in saw (hashes, then the LCD as the firmware probe dumps it) into the log */
	if (m.seen) { Bridge.log("sampleErase " + m.state + ": " + m.seen); (m.lcd || []).forEach(r => Bridge.log("sampleErase LCD |" + r)); }
	if (S.ws === "sampler") scheduleRender();
}
const smpErasing = () => !!smpErase && smpErase.state === "running";
const smpAt = v => { const [bank, slot] = String(v).split(":"); return [bank, +slot]; };
const smpName = (bank, i) => bank === "ram" ? "RAM " + (i + 1) : romCode(i + 1);
function smpClipChip() {
	const c = smpHist.clip; if (!c) return `<span class="note smpclip">Nothing copied</span>`;
	return `<span class="note smpclip" title="The sample clipboard: a snapshot taken at Copy.">Copied: ${smpName(c.bank, c.slot)}${c.name ? " " + c.name : ""} · ${(c.length / (c.rate || 1)).toFixed(2)} s</span>`;
}
/* the manager's keys: each is off with its reason (the engine's, an empty slot, nothing copied, a sample on its way) */
function smpKey(attr, value, label, tip, why) {
	return `<button data-${attr}="${value}" ${why ? `disabled title="${why}"` : `title="${tip}"`}>${label}</button>`;
}
function smpManagerBar(bank, i, sending) {
	const s = smpSlotOf(bank, i), name = smpName(bank, i), why = smpWhy([bank, i]), none = why || (!s || s.empty ? name + " holds no sample." : "");
	const paste = !canDo(V, "sampleLoad") ? "" : sending ? "A sample is on its way." : !smpHist.clip ? "Nothing is copied. Copy a slot first." : "";
	const u = smpHist.undo;
	return `<div class="slotbar smpbar">${smpKey("smpcopy", bank + ":" + i, "Copy", `Copy ${name}'s sample to the sample clipboard (a snapshot: a RAM take is copied as it is now).`, none)}`
		+ (bank === "rom" ? smpKey("smppaste", i, "Paste", `Send the copied sample to ${name}. It replaces what the slot holds (Undo sample brings it back). Loop points are not sent.`, paste) : "")
		+ (bank === "ram" ? smpKey("ramrom", i, "Keep as ROM…", `Send ${name}'s take to a ROM slot, so it is kept when the power is off. The other RAM slots stay as they are.`, none || (sending ? "A sample is on its way." : "")) : "")
		+ smpKey("smpexport", bank + ":" + i, "Export WAV", `Save ${name}'s sample as a WAV file (16-bit mono, the slot's own rate).`, none)
		+ (bank === "rom" ? smpKey("smpexportsyx", i, "Export SysEx", `Save ${name}'s sample as the SysEx file the machine's own SEND makes (SDS), with its slot in it: sent back with ORG it lands in the same slot.`, none) : "")
		+ (bank === "ram" ? smpKey("smpexportall", "ram", "Export all RAM…", "Save every RAM slot that holds a take as a WAV file, into a folder you choose.", why) : "")
		+ (bank === "rom" ? smpKey("smpundo", "1", "Undo sample", u ? `Undo: ${u.what}. The sample it replaced is sent back to ${romCode(u.slot + 1)} (${u.depth} step${u.depth === 1 ? "" : "s"}).` : "", !canDo(V, "sampleLoad") ? "" : sending ? "A sample is on its way." : u ? "" : "Nothing to undo: a paste, a RAM to ROM copy, a rename or a load over a sample can be undone.") : "")
		+ (bank === "rom" ? smpKey("smperase", i, smpErasing() ? "Erasing…" : "Erase", `Erase ${name} on the machine: the editor presses its SAMPLE MGR keys, so leave the machine alone meanwhile. Undo sample brings the sample back.`, none || (smpErasing() ? "An erase is on its way." : sending ? "A sample is on its way." : "")) : "")
		+ smpClipChip() + `</div>`;
}
/* P9: the slots' detail (sampleWave), asked for once per slot and width, dropped with every new bank. */
const Waves = new Map(), WavesAsked = new Map();
function waveOf(at, s, cols) {
	const key = at.join(":"), held = Waves.get(key), want = waveWant(held, s, cols);
	if (want && waveWant(WavesAsked.get(key), s, cols)) { WavesAsked.set(key, { bins: want, length: s.length }); cmd("sampleWave", { bank: at[0], slot: at[1], bins: want }); }
	return held && held.length === s.length ? held : null;
}
function onSampleWave(m) {
	const key = m.bank + ":" + m.slot; Waves.delete(key); Waves.set(key, m);
	while (Waves.size > 8) Waves.delete(Waves.keys().next().value);
	redraw();
}
/* A detail bin every few CSS pixels: a solid wave with its shape (a bin a pixel is a thin zigzag). */
const WAVE_CSS_PX = 3;
/* The slot's waveform across the canvas: one min/max bar a device pixel column (the detail when it is
   here, the overview until then), dim outside [from, to]. */
function peaksWave(g, W, H, at, s, from, to, color, dim) {
	const dpr = devicePixelRatio || 1, cols = Math.max(1, Math.round(W * dpr)), px = 1 / dpr, mid = H / 2 + 6, half = H / 2 - 14;
	const d = waveOf(at, s, Math.round(W / WAVE_CSS_PX)), col = d ? waveColumns(d.peaks, d.scale, cols) : waveColumns(s.peaks, 127, cols);
	const snap = y => Math.round(y * dpr) / dpr, lo = Math.min(from, to), hi = Math.max(from, to);
	for (let x = 0; x < cols; x++) {
		const u = (x + .5) / cols; g.fillStyle = u >= lo && u <= hi ? color : dim;
		const y0 = snap(mid - col[2 * x + 1] * half), y1 = snap(mid - col[2 * x] * half); g.fillRect(x * px, y0, px, Math.max(px, y1 - y0));
	}
}
/* Draw slot at (kind, i), or say why not. True when a waveform was drawn. */
function drawSlot(g, W, H, at, from, to, dim) {
	const why = smpWhy(at); if (why) { label(g, why.length > 70 ? why.slice(0, 68) + "…" : why); return false; }
	const s = smpSlotOf(at[0], at[1]); if (!s || s.empty) { label(g, "Empty"); return false; }
	peaksWave(g, W, H, at, s, from, to, cssv("--ink"), dim); return true;
}
/* P9: the audition: a slot heard once from the starton the plug-in's own output (the emulator mixes it
   in, so a DAW hears it). One at a time; it stops when its waveform leaves the page (another slot,
   track or workspace). {"type":"audition"} says playing, then stopped; the playhead moves from the
   sample's rate here, never from a stream. */
let Aud = null, audRaf = 0;
const audKey = at => at[0] + ":" + at[1];
/* t: the track that plays the slot. Its PLAY is the track's own note, with the values it has now (pitch, decay, start, end, retrig…,
   effects and level); without a track, or with one that is muted, it is the plain sample. */
function audBtn(at, t) {
	const s = at && smpSlotOf(at[0], at[1]), why = at ? smpWhy(at) : "", track = at && t != null && t >= 0, on = Aud && at && Aud.key === audKey(at) && Aud.t === (track ? t : null) && !Aud.over;
	const na = why || (!s || s.empty ? "The slot is empty." : "");
	return `<button class="aud" data-aud="${at ? audKey(at) : ""}" ${track ? `data-audt="${t}"` : ""} aria-pressed="${!!on}" ${na ? `disabled title="${na}"` : `title="${audTitle(on, track ? t : null)}"`}>${audFace(on && !track)}</button>`;
}
const audTitle = (on, t) => t != null ? `Play: as track ${t + 1} plays it, with the values it has now. Turn a value to hear it again. A muted track: the plain sample` : on ? "Stop" : "Play the sample from the start, without a track's values. One that loops goes on until Stop";
const audT = b => b.dataset.audt == null ? null : +b.dataset.audt, audIs = b => !!Aud && Aud.key === b.dataset.aud && Aud.t === audT(b);
const audFace = on => on ? `<svg viewBox="0 0 8 8" aria-hidden="true"><rect x="1" y="1" width="6" height="6"/></svg>STOP` : `<svg viewBox="0 0 8 8" aria-hidden="true"><path d="M1.5 1v6l5.5-3z"/></svg>PLAY`;
/* a waveform canvas with its audition button and playhead */
const waveBox = (canvas, at, t) => `<div class="wavebox">${canvas}${audBtn(at, t)}<i class="audph" aria-hidden="true" hidden></i></div>`;
function onAudition(m) {
	const key = m.bank + ":" + m.slot;
	if (Aud && Aud.t != null) return;	/* a track's note took its place */
	if (m.state === "playing") Aud = { key, t: null, t0: performance.now(), length: m.length, rate: m.rate, loop: smpSlotOf(m.bank, m.slot)?.loop, own: Aud && Aud.key === key ? Aud.own : null, last: Aud ? Aud.last : 0 };
	else if (Aud && Aud.key === key) Aud = null;
	syncAud();
}
function toggleAud(b) {
	const key = b.dataset.aud, [bank, slot] = key.split(":"), t = audT(b);
	if (t != null && !V.rec && audible(t)) { audTrack(key, t, () => audPlain(key, bank, +slot)); return; }
	if (Aud && Aud.t == null && Aud.key === key) { cmd("auditionStop", {}); Aud = null; syncAud(); return; }
	audPlain(key, bank, +slot);
}
/* as the track plays it; each press plays it again. PTCH bends what sounds; the engine reads the other values when a note starts,
   so a change of them plays it again, while it sounds and for AUD_MORE ms after (a short sample is over before a value is turned). A track that can't be played so (the engine's reason) leaves the plain sample. */
function audTrack(key, t, plain) {
	const [bank, slot] = key.split(":"), s = smpSlotOf(bank, +slot); if (!s) return;
	if (Aud && Aud.t == null) cmd("auditionStop", {});
	const now = performance.now(), a = Aud = { key, t, at: now, last: now, sig: audSig(t), ptch: V.tracks[t]?.syn?.PTCH, pos: 0, length: s.length, rate: s.rate };
	Bridge.send({ op: "noteOn", t, vel: 127 /* a plain step's */, pitch: 0 }, { onResult: r => { if (r && !r.ok && Aud === a) { Aud = null; plain(); } } });
	clearTimeout(audNote.off); audNote.off = setTimeout(() => Bridge.send({ op: "noteOff", t, pitch: 0 }), 400);
	syncAud();
}
const AUD_MORE = 2000, audSig = t => { const y = V.tracks[t]?.syn; return y ? SMPL.slice(1).map(k => y[k]).join() : ""; };
/* a frame of a track's note: true while it goes on */
function audFollow(a, now) {
	const sig = audSig(a.t), ptch = V.tracks[a.t]?.syn?.PTCH;
	if (sig !== a.sig || (a.over && ptch !== a.ptch)) a.change = now;
	a.sig = sig; a.ptch = ptch;
	if (a.change && !V.rec && (now - a.change > 90 || now - a.last > 250)) { audTrack(a.key, a.t, () => { }); return; }
	if (!a.over) { a.u = audTrackAt(a, now); if (a.u == null) { a.over = now; a.u = 1; syncAud(); } }
	else if (now - a.over > (V.playing ? 0 : AUD_MORE) && !a.change) { Aud = null; syncAud(); }
}
/* where a track's note is, 0..1 of the slot, by the values it has now; null once it is over. The retrigs start over: no playhead */
function audTrackAt(a, now) {
	const y = V.tracks[a.t]?.syn; if (!y || y.STRT == null) return null;
	const [bank, slot] = a.key.split(":"), law = v => bank === "rom" && +slot < 24 ? (v / 127) ** 2 : v / 127;	/* ROM-01 to 24 start and end finer at the front, as on the machine */
	const from = law(y.STRT), to = law(y.END), len = Math.abs(to - from);
	a.pos += (now - a.at) / 1000 * a.rate * 2 ** ((y.PTCH - 64) / 64 * 2) / a.length; a.at = now;
	return a.pos >= len ? null : y.RTRG ? -1 : from + Math.sign(to - from) * a.pos;
}
function audPlain(key, bank, slot) {
	const s = smpSlotOf(bank, slot); if (!s) return;
	const own = newSampler() ? SamplerPage.played([bank, slot]) : null;	/* the values of a sample on no track, or on one that can't be heard now */
	Aud = { key, t: null, t0: performance.now(), length: s.length, rate: s.rate, loop: s.loop, own, last: performance.now() };
	cmd("audition", own ? { bank, slot, values: own } : { bank, slot }, undefined, undefined, r => { if (!r.ok && Aud && Aud.key === key) { Aud = null; syncAud(); } });
	syncAud();
}
/* the buttons' faces and the playheads, without a render */
function syncAud() {
	for (const b of $$("[data-aud]")) {
		const on = audIs(b) && !Aud.over, t = audT(b); if (b.getAttribute("aria-pressed") === String(on)) continue;
		b.setAttribute("aria-pressed", String(on)); b.innerHTML = audFace(on && t == null); if (!b.disabled) b.title = audTitle(on, t);
	}
	if (Aud && !audRaf) audRaf = requestAnimationFrame(audTick);
	if (!Aud) for (const p of $$(".audph")) p.hidden = true;
}
function audTick() {
	audRaf = 0; if (!Aud) return;
	const now = performance.now(), track = Aud.t != null; if (track) audFollow(Aud, now); if (!Aud) return;
	if (!track && newSampler() && SamplerPage.follow(Aud, now)) return;
	const u = track ? Aud.u ?? 0 : Aud.own ? SamplerPage.playhead(Aud, now - Aud.t0) : auditionAt(Aud, now - Aud.t0);
	for (const b of $$("[data-aud]")) { const p = (b.closest(".wavebox,.romtile") || b.parentElement).querySelector(".audph"); if (!p) continue; p.hidden = !audIs(b) || u >= 1 || u < 0; p.style.width = (u * 100).toFixed(2) + "%"; }
	if (!audRaf && (track || Aud.own || u < 1)) audRaf = requestAnimationFrame(audTick);
}
/* after a render: an audition whose waveform is gone (or can no longer play) stops */
function audKeep() {
	if (Aud && !$$("[data-aud]").some(b => audIs(b) && !b.disabled)) { if (Aud.t == null) cmd("auditionStop", {}); Aud = null; }
	syncAud();
}
/* P9: the sample on its way to a ROM slot (sampleLoad), shown on that slot's card. */
let smpLoad = null;
function onSampleLoad(m) {
	smpLoad = m; if (newSampler()) SamplerPage.loaded(m);
	if (m.state !== "sending") { if (m.state !== "done" || !newSampler() || S.ws !== "sampler") toast(m.text); if (m.state === "done") smpLoad.doneAt = Date.now(); }
	if (m.state !== "sending" && smpDropWait === m.slot) nextSmpDrop();
	if (S.ws === "sampler") scheduleRender();
}
/* Samples dropped on the window (shared/deskDrop.js): into the ROM slot they were dropped on (a tile, a slot key),
   else the selected one, and the slots after it, one file after another: the machine takes one SDS transfer at a
   time, so the next goes when sampleLoad says the one before ended (done, failed or cancelled). One file goes at once,
   as Load sample… does; several are asked about first (each replaces what its slot holds). The words for the drop's
   toast, or "". */
let smpDrops = [], smpDropWait = null;
function smpDropSlot(x, y) {
	const el = typeof document.elementFromPoint === "function" ? document.elementFromPoint(x, y) : null;
	const on = el && el.closest ? el.closest("[data-romtile],[data-smpload],.slotk.rom") : null;
	if (on) return +(on.dataset.romtile || on.dataset.smpload || on.dataset.slot.slice(3)) - 1;
	return S.smpSlot.startsWith("ROM") ? +S.smpSlot.slice(3) - 1 : -1;
}
function dropSamples(drop, items, x, y) {
	if (S.ws !== "sampler") return "Open the Sampler and select a ROM slot, then drop the samples.";
	if (!canDo(V, "sampleLoad")) return V.caps.reasons.sampleLoad || "This engine cannot load samples.";
	if (smpDrops.length || smpDropWait != null || (smpLoad && smpLoad.state === "sending"))
		return "A sample is on its way: drop the next ones when it is in.";
	const first = smpDropSlot(x, y);
	if (first < 0) return "Select a ROM slot, then drop the samples: a RAM slot holds only what RAM-R records.";
	const fit = items.slice(0, 48 - first), left = items.length - fit.length;
	const go = () => { smpDrops = fit.map((it, i) => ({ drop, n: it.n, slot: first + i })); nextSmpDrop(); };
	if (fit.length === 1) go();
	else ask(`Load ${fit.length} samples into ${romCode(first + 1)} to ${romCode(first + fit.length)}? `
		+ "Each replaces what its slot holds.",
		[["Load", "danger", go], ["Cancel", "", () => { }]]);
	return left ? `ROM-48 is the last slot: ${left} sample${left === 1 ? "" : "s"} not loaded.` : "";
}
function nextSmpDrop() {
	const d = smpDrops.shift(); smpDropWait = d ? d.slot : null; if (!d) return;
	cmd("dropSample", { drop: d.drop, n: d.n, slot: d.slot }, undefined, undefined,
		r => { if (!r.ok) { smpDrops = []; smpDropWait = null; } });
}
/* its line under the waveform has a place of its own, so the page stays still when it comes and goes */
function smpLoadCard(k) {
	const m = smpLoad; if (!m || (m.slot !== k - 1 && m.state !== "sending")) return "";
	const f = m.total ? Math.round(m.sent / m.total * 100) : 0;
	if (m.state === "sending") return `<span class="ilab">Sending</span><div class="meter" style="flex:1"><div class="row"><span>${m.file} → ${romCode(k)} · ${m.name}${m.handshake === false ? " · no handshake" : ""}</span><b>${f}%</b></div><div class="bar"><i style="--f:${f}%"></i></div></div><button data-smpstop="1" title="Stop sending (SDS CANCEL)">Stop</button>`;
	const all = [m.text, ...(m.notes || [])].join(" ").replace(/"/g, "&quot;");
	return `<span class="ilab">${m.state === "done" ? "Loaded" : m.state === "cancelled" ? "Stopped" : "Not loaded"}</span><span class="note" title="${all}">${all}</span>`;
}
const recTrack = n => V.tracks.findIndex(t => t.m === "RAM-R" + n), playTrack = n => V.tracks.findIndex(t => t.m === "RAM-P" + n);
/* Names the user sent this session (0x73). A real machine cannot report them; the emulated one's are
   read with its samples (Docs.samples) and win. */
const SENT_NAMES = {};
ED.sample = {
	to: toTrack("syn"),
	draw(g, W, H) {
		const tr = V.tracks[S.sel], y = tr.syn, f = machineFacts(tr.m, Cat), n = f.player ? f.slot[1] + 1 : 0; grid(g, W, H);
		const a = y.STRT / 127, b = y.END / 127, rev = b < a;
		if (!drawSlot(g, W, H, smpOfMachine(tr.m), a, b, inkA(0.26))) return;
		const m = V.locks.get(lk(S.sel, "STRT")); if (m) { g.strokeStyle = cssv("--ink"); g.lineWidth = 1; g.font = "10px Silkscreen, monospace"; g.fillStyle = cssv("--ink");
			[...m.entries()].sort((p, q) => p[1] - q[1]).forEach(([st, v]) => { const x = Math.round(v / 127 * W) + .5; g.beginPath(); g.moveTo(x, 22); g.lineTo(x, H - 4); g.stroke(); g.fillText(st + 1, x + 2, H - 6); }); }
		const at = smpOfMachine(tr.m), s = smpSlotOf(at[0], at[1]);
		label(g, (n ? `RAM-P${n} · plays RAM-R${n}` : `${tr.m}${s.name ? " · " + s.name : ""}`) + " · " + smpTime(s) + (rev ? " · reversed" : ""));
	},
	handles(W, H) { const y = V.tracks[S.sel].syn; return [{ x: y.STRT / 127 * W, y: H - 14, k: "STRT", c: cssv("--ink"), drag: x => ({ STRT: clamp(Math.round(x / W * 127)) }) }, { x: y.END / 127 * W, y: 30, k: "END", c: cssv("--ink"), drag: x => ({ END: clamp(Math.round(x / W * 127)) }) }]; }
};
ED.rec = {
	to: toTrack("syn"),
	draw(g, W, H) {
		const tr = V.tracks[S.sel], n = machineFacts(tr.m, Cat).slot[1] + 1, R = tr.syn, len = R.LEN / 127; grid(g, W, H);
		const s = smpSlotOf("ram", n - 1);
		if (!smpWhy(["ram", n - 1]) && s && !s.empty) peaksWave(g, W, H, ["ram", n - 1], s, 0, 1, cssv("--ink"), "transparent"); g.fillStyle = inkA(0.3); g.fillRect(len * W, 0, W - len * W, H);
		g.fillStyle = cssv("--ink"); g.font = "10px Silkscreen, monospace"; for (let k = 0; k <= 32; k += 4) { const x = k / 32 * W; g.fillText(k ? k + "" : "", x + 2, H - 4); }
		label(g, `capture ${Math.round(R.LEN / 4)} steps · RATE ${R.RATE}${s && !s.empty ? " · last take " + smpTime(s) : ""}`);
	},
	handles(W, H) { const R = V.tracks[S.sel].syn; return [{ x: R.LEN / 127 * W, y: H / 2, k: "LEN", c: cssv("--ink"), drag: x => ({ LEN: clamp(Math.round(x / W * 127)) }) }]; }
};
ED.slot = {
	to: c => { const p = playTrack(+c.dataset.n); return p < 0 ? null : { t: p, g: "syn" }; },
	draw(g, W, H, c) {
		const n = +c.dataset.n, p = playTrack(n); grid(g, W, H);
		const y = p >= 0 ? V.tracks[p].syn : { STRT: 0, END: 127 }; const a = y.STRT / 127, b = y.END / 127;
		if (!drawSlot(g, W, H, ["ram", n - 1], a, b, inkA(0.26))) return;
		const m = p >= 0 && V.locks.get(lk(p, "STRT")); if (m) { g.strokeStyle = cssv("--ink"); [...m.values()].forEach(v => { const x = Math.round(v / 127 * W) + .5; g.beginPath(); g.moveTo(x, 20); g.lineTo(x, H - 2); g.stroke(); }); }
		label(g, `RAM-R${n} take · ${smpInfo(smpSlotOf("ram", n - 1))}`);
	},
	handles(W, H, c) { const p = playTrack(+c.dataset.n); if (p < 0) return []; const y = V.tracks[p].syn; return [{ x: y.STRT / 127 * W, y: H - 12, k: "STRT", c: cssv("--ink"), drag: x => ({ STRT: clamp(Math.round(x / W * 127)) }) }, { x: y.END / 127 * W, y: 26, k: "END", c: cssv("--ink"), drag: x => ({ END: clamp(Math.round(x / W * 127)) }) }]; }
};
function chopInner(p, s) {
	const t = V.tracks[p]; if (!t.trigs[s]) return ""; const st = V.locks.get(lk(p, "STRT"))?.get(s), en = V.locks.get(lk(p, "END"))?.get(s), rt = V.locks.get(lk(p, "RTRG"))?.get(s);
	const v = st ?? t.syn.STRT, rev = (en ?? t.syn.END) < v; return `<span class="cpn">${Math.floor(v / 8) + 1}</span><span class="cpfx">${rev ? "REV" : ""}${rt ? " RTRG" : ""}</span>`;
}

/* a sample's name, typed in place: Enter or a click elsewhere sends it, Esc leaves it; the page's renders wait (mdDeskRender.js interacting) */
let smpNaming = false;
function smpNameEdit(el, k) {
	const old = romName(k), i = document.createElement("input"); let done = false;
	i.id = "rname"; i.className = "lsin rnamein"; i.maxLength = 4; i.value = old; i.spellcheck = false; i.autocomplete = "off"; i.setAttribute("aria-label", `Name of ${romCode(k)}, up to 4 letters`);
	const end = keep => {
		if (done) return; done = true; smpNaming = false;
		const v = i.value.toUpperCase().trim(); if (keep && v && v !== old) cmd("sampleName", { slot: k - 1, name: v });
		i.replaceWith(el); render();
	};
	i.addEventListener("keydown", e => { e.stopPropagation(); if (e.key === "Enter" || e.key === "Escape") { e.preventDefault(); end(e.key === "Enter"); } });
	i.addEventListener("blur", () => setTimeout(() => end(true), 200));
	smpNaming = true; el.replaceWith(i); i.focus({ preventScroll: true }); i.select();
}
const romName = k => smpSlotOf("rom", k - 1)?.name || SENT_NAMES[k] || ""; const romCode = k => "ROM-" + String(k).padStart(2, "0");
function players(n) { return V.tracks.map((t, i) => t.m === "RAM-P" + n ? i : -1).filter(i => i >= 0); }
function slotState(n) { const r = recTrack(n); if (r < 0) return "none"; if (S.capture[n]) return "cap"; return V.tracks[r].mute ? "frozen" : "live"; }
const STATE_TXT = { none: "not in kit", live: "live", frozen: "frozen", cap: "capturing" };
function renderSlots() {
	$("#rail").innerHTML = `<div class="railhead">Slots</div>
 <div class="slotsec"><div class="scap">RAM${helpDot("Lost at power-off")}</div>${[1, 2, 3, 4].map(n => { const st = slotState(n), r = recTrack(n);
		return `<button class="slotk ram st-${st}" data-slot="RAM${n}" aria-pressed="${S.smpSlot === "RAM" + n}"><i class="led"></i><b>RAM ${n}</b><span>${STATE_TXT[st]}${r >= 0 ? " · R" + (r + 1) : ""}</span></button>`; }).join("")}
 <div class="scap">ROM · kept · 48 slots</div><div class="romgrid">${Array.from({ length: 48 }, (_, i) => { const k = i + 1;
		const used = V.tracks.map((t, i) => t.m === romCode(k) ? i + 1 : 0).filter(Boolean), s = smpSlotOf("rom", i);
		return `<button class="slotk rom ${used.length ? "has" : ""}" data-slot="ROM${k}" aria-pressed="${S.smpSlot === "ROM" + k}" ${s && s.empty ? 'style="opacity:.55"' : ""} data-say="${romCode(k)}${romName(k) ? " · " + romName(k) + (s ? "" : " (sent this session)") : ""}${s ? " · " + smpInfo(s) : ""}${used.length ? " · played by track " + used.join(", ") : ""}">${romName(k) || String(k).padStart(2, "0")}</button>`; }).join("")}</div><div class="slotsay" id="slotsay" aria-live="off"></div>
 ${smpBank() ? "" : `<div class="scap" title="${NA.names + " " + NA.memory}">${smpWhy() || ""}</div>`}</div>`;
}
/* what a small ROM key holds: on a line under the keys, as a tip would cover the keys below and the tiles */
if (typeof document !== "undefined" && document.addEventListener) for (const t of ["mouseover", "focusin"]) document.addEventListener(t, e => {
	const out = $("#slotsay"); if (!out) return;
	const b = e.target.closest?.(".slotk.rom"); out.textContent = b ? b.dataset.say : "";
});
/* P4: an empty RAM slot is one call to action. It shows what changes (which machines are replaced,
   which trigs stay), does it as one undo step, and then the recorder is ready below. */
function setupTracks() {
	let r = S.smpRec ?? 12, p = S.smpPlay ?? 13;
	if (p === r) p = (r + 1) % 16;
	return [r, p];
}
function setupCard(n) {
	const [rt, pt] = setupTracks(), R = V.tracks[rt], P = V.tracks[pt];
	const rtr = R.trigs.slice(0, V.len).filter(Boolean).length, ptr = P.trigs.slice(0, V.len).filter(Boolean).length;
	const pl = k => k + " trig" + (k === 1 ? "" : "s"), choice = rtr > 1 || (rtr === 1 && !R.trigs[0]), once = S.smpOnce && rtr;
	/* one side of the flow: its track (the LCD window between ‹ ›), the machine it changes, its trigs; the
	   option row is always there (hidden when there is no choice), so stepping never moves anything */
	const side = (w, cap, t, from, to, trigs, opt, tip) => `<div class="spside" title="${tip}">
    <div class="sphead"><span class="ilab">${cap}</span><small>track</small></div>
    <div class="sptrk"><button data-setupt="${w}" data-d="-1" aria-label="Previous ${cap.toLowerCase()} track">‹</button><b class="sptn" aria-live="polite">${String(t + 1).padStart(2, "0")}</b><button data-setupt="${w}" data-d="1" aria-label="Next ${cap.toLowerCase()} track">›</button></div>
    <div class="spmach"><span class="from" title="${from}">${from}</span><i aria-hidden="true">→</i><b>${to}</b></div>
    <div class="sptrig">${trigs}</div>
    <div class="spopt">${opt}</div></div>`;
	const recTrig = !rtr ? "no trig · one goes on step 1" : once ? `${pl(rtr)} cleared · one on step 1` : `${pl(rtr)} · records on ${rtr > 1 ? "each" : "it"}`;
	const recOpt = `<span class="seg" ${choice ? "" : 'style="visibility:hidden" aria-hidden="true"'}><button data-smponce="0" aria-pressed="${!S.smpOnce}" ${choice ? "" : 'tabindex="-1"'} title="The recorder keeps its trigs and records on each">Keep</button><button data-smponce="1" aria-pressed="${!!S.smpOnce}" ${choice ? "" : 'tabindex="-1"'} title="Clear the recorder's trigs and put one on step 1: it records once a loop">Once, on step 1</button></span>`;
	const playTrig = ptr ? `${pl(ptr)} · plays on ${ptr > 1 ? "each" : "it"}` : "no trig · add them in the chop grid";
	const fx = S.keepFx ? "effects and routing kept · " : "";
	return `<section class="card smpsetup"><header><h3>Set up sampling · RAM ${n}</h3>${helpDot("One track records, one plays. "+"The recorder samples the main mix with its track's VOL at 0, so it never records itself.")}</header>
  <div class="spflow">
   ${side("r", "Recorder", rt, R.m, "RAM-R" + n, recTrig, recOpt, `Track ${rt + 1}'s machine (${R.m}) becomes RAM-R${n}: it records into RAM ${n} on its trigs.`)}
   <div class="spbuf" aria-hidden="true"><i class="ln"></i><b>RAM ${n}</b><small>buffer</small><i class="ln"></i></div>
   ${side("p", "Player", pt, P.m, "RAM-P" + n, playTrig, "", `Track ${pt + 1}'s machine (${P.m}) becomes RAM-P${n}: it plays what RAM ${n} holds on its trigs.`)}
  </div>
  <div class="spgo"><button class="cream" data-setupgo="${n}">Set up sampling</button><span class="note" title="Both tracks' machines are replaced${S.keepFx ? " (effects and routing kept)" : ""}${once ? `; track ${rt + 1}'s trigs are cleared` : "; no trig is cleared"}. Undo takes it all back.">One undo step · ${fx}${once ? `track ${rt + 1}'s trigs cleared` : "no trig cleared"}</span></div>
</section>`;
}
/* The recorder's source, from its levels: MLEV/MBAL = the machine's own mix, ILEV/IBAL = inputs A/B. */
/* Manual A-15: MLEV/ILEV 0 records "as is", -64 records nothing (stored 64 and 0); the balances are
   -64..+63 (stored 0..127, 64 = centre). */
const SOURCES = [["main", "Main mix", { MLEV: 64, MBAL: 64, ILEV: 0, IBAL: 64 }], ["a", "Input A", { MLEV: 0, MBAL: 64, ILEV: 64, IBAL: 0 }],
	["b", "Input B", { MLEV: 0, MBAL: 64, ILEV: 64, IBAL: 127 }], ["ab", "A + B", { MLEV: 0, MBAL: 64, ILEV: 64, IBAL: 64 }]];
/* A recorder that samples the machine's own mix (MLEV above 0) is itself in that mix: what it records comes out of its
   track and goes back into what it records, a feedback loop (heard: mdDeskFirmwareTest recordermix, +8 dB). Its track's
   VOL at 0 takes it out of the main mix and its recording goes on; an input source gives its VOL back. recVol keeps
   the VOL it had, per track. */
const recVol = {};
const samplesMix = t => (V.tracks[t].syn.MLEV ?? 0) > 0;
function recorderOutOfMix(t, mix) {
	const vol = V.tracks[t].rt.VOL;
	if (mix && vol !== 0) { recVol[t] = vol; sendParam(t, "rt", "VOL", 0); }
	else if (!mix && vol === 0 && recVol[t] != null) { sendParam(t, "rt", "VOL", recVol[t]); delete recVol[t]; }
}
const OUT_OF_MIX = "VOL 0: the recorder is out of the main mix while it samples it, or its own sound would go back into what it records. An input as the source gives VOL back.";
function sourceOf(t) { const y = V.tracks[t].syn; const hit = SOURCES.find(([, , v]) => Object.keys(v).every(k => y[k] === v[k])); return hit ? hit[0] : "custom"; }
/* The Main mix key carries the VOL 0 hint as its tooltip (and a muted flag when the recorder is in the mix it samples), so the
   source row sits in the card's header line and the faders of Source and Playback start on the same line. */
const mixHint = t => !samplesMix(t) ? OUT_OF_MIX : V.tracks[t].rt.VOL === 0 ? "VOL 0: out of the main mix while it samples it. " + OUT_OF_MIX : "Samples the main mix and is in it: its own sound goes back into the recording. Main mix sets its VOL to 0.";
function sourceSeg(t) { const cur = sourceOf(t); return `<span class="seg srcseg">${SOURCES.map(([id, label]) => `<button data-recsrc="${id}" data-t="${t}" aria-pressed="${cur === id}"${id === "main" ? ` title="${mixHint(t)}"${samplesMix(t) && V.tracks[t].rt.VOL !== 0 ? ' class="recmix"' : ""}` : ""}>${label}</button>`).join("")}</span>${cur === "custom" ? `<span class="note">custom levels</span>` : ""}`; }
/* RAM-R LEN and RATE in the manual's units (A-15). LEN: "each parameter value is ¼ of step", 127 records
   2 bars (the tutorial: 64 = one bar); the time is at the pattern's tempo and speed. RATE: the manual says
   only that turning it down lowers the quality, 127 = maximum quality (the tutorial); it gives no rate per
   value, so below 127 the raw value stands. The rate a take was recorded at is the machine's own (the DSP
   table, Docs.samples), shown with the take. */
const lenSteps = v => v >= 127 ? 32 : v / 4;
function stepsTxt(st) { const w = Math.floor(st), q = ["", "¼", "½", "¾"][Math.round((st - w) * 4)]; return (w || !q ? String(w) : "") + q; }
const UNITS = {
	len: v => { const st = lenSteps(v), sec = st * stepMs() / 1000;
		return [st && st % 16 === 0 ? st / 16 + (st === 16 ? " bar" : " bars") : stepsTxt(st) + " st",
			`LEN ${v}: records ${stepsTxt(st)} step${st === 1 ? "" : "s"}, ${sec.toFixed(2)} s at ${(+V.bpm || 120).toFixed(1)} BPM ${V.mult} (manual A-15: each value is ¼ step, 127 = 2 bars)`]; },
	rate: v => [v >= 127 ? "full" : "reduced", `RATE ${v}: ${v >= 127 ? "maximum recording quality" : "below 127 the recording quality is lower"} (manual A-15). The manual gives no sample rate per value; the take's own rate shows under Playback.`]
};
/* The RAM view's steps are the Sequence's grid: its ruler, its keys (stepCls), its page control (pageCtl, the
   same S.page / S.viewAll / S.follow), one row for the recorder's trigs and one for the player's chops. */
const smpLab = (t, what, cls = "") => `<span class="srlab ${cls}" title="${what} · track ${t + 1} · ${V.tracks[t].m}"><b>${what}</b><small><em>${t + 1}</em>${V.tracks[t].m}</small></span>`;
const smpCols = () => `var(--srlab) ${cols()}`;
/* Every ROM slot as a tile: its overview wave (no detail asked), number, name, lit when this kit plays
   it, faint when empty, its own audition key; an empty one offers Load sample…. A click selects it. */
function romTiles(sel, sending) {
	const b = smpBank(), why = smpWhy(), inKit = new Set(V.tracks.map(t => t.m));
	const used = b ? b.rom.filter(s => !s.empty).length : null;
	return `<section class="card"><header><h3>ROM slots</h3><span class="smpmem" title="${b ? "Sample memory as the editor counts it: the ROM slots and the four RAM buffers share it. The machine's own figure is not reported over MIDI." : ""}">${used != null ? `${used} of 48 hold a sample · ${smpMemory(b).text} · ` : ""}lit: used by this kit${why ? " · " + why : ""}</span>${smpKey("smpexportall", "rom", "Export all…", "Save every ROM slot that holds a sample as a WAV file, into a folder you choose.", why)}${smpKey("smpexportallsyx", "rom", "Export all SysEx…", "Save every ROM slot that holds a sample as a SysEx file with its slot in it, into a folder you choose.", why)}${smpKey("smperaseall", "rom", "Erase all…", "Erase every ROM slot on the machine with its own SAMPLE MGR keys. It cannot be undone: export what you want to keep first.", why || (smpErasing() ? "An erase is on its way." : b && !b.rom.some(x => !x.empty) ? "Every ROM slot is empty." : ""))}</header>
  <div class="romtiles">${Array.from({ length: 48 }, (_, i) => {
		const k = i + 1, s = b ? b.rom[i] : null, code = romCode(k), name = romName(k), empty = !!(s && s.empty), lit = inKit.has(code);
		const face = s && !empty ? `<canvas class="tw" data-k="${k}" aria-hidden="true"></canvas>` : empty ? `<span class="twno">empty</span>` : "";
		const act = empty ? `<button class="twload" data-smpload="${k}" ${sending ? "disabled" : ""} title="Choose a WAV or AIFF file for ${code}">Load…</button>` : audBtn(["rom", i]);
		return `<div class="romtile ${lit ? "has" : ""} ${empty ? "empty" : ""} ${s ? "" : "nowave"}"><button class="twsel" data-romtile="${k}" aria-pressed="${sel === k}" aria-label="${code}${name ? " · " + name : ""}${s ? " · " + smpInfo(s) : ""}${lit ? " · used by this kit" : ""}"><span class="twhead"><i class="led ${lit ? "on" : ""}"></i><b>${String(k).padStart(2, "0")}</b><span>${name}</span><small>${smpTime(s)}</small></span>${face}</button>${act}<i class="audph" aria-hidden="true" hidden></i></div>`;
	}).join("")}</div></section>`;
}
/* a tile's wave: the overview at a bin every WAVE_CSS_PX (the detail view's solid look), drawn again only
   when the slot, the size or the plate changed */
function drawTile(c) {
	if (newSampler()) { SamplerPage.tile(c); return; }
	const dpr = devicePixelRatio || 1, W = c.clientWidth, H = c.clientHeight, s = smpSlotOf("rom", +c.dataset.k - 1); if (!W || !H || !s || s.empty) return;
	const ink = cssv("--ink"), sig = [W, H, dpr, ink, s.length, s.peaks.length, s.peaks[0], s.peaks[s.peaks.length >> 1]].join(":"); if (c._sig === sig) return; c._sig = sig;
	c.width = Math.round(W * dpr); c.height = Math.round(H * dpr);
	const g = c.getContext("2d"); g.setTransform(1, 0, 0, 1, 0, 0); g.clearRect(0, 0, c.width, c.height); g.fillStyle = ink;
	const n = Math.max(1, Math.round(W / WAVE_CSS_PX)), col = waveColumns(s.peaks, 127, n), mid = c.height / 2, half = c.height / 2 - Math.round(2 * dpr);
	for (let x = 0; x < c.width; x++) { const j = Math.min(n - 1, Math.floor(x * n / c.width)), y0 = Math.round(mid - col[2 * j + 1] * half), y1 = Math.round(mid - col[2 * j] * half); g.fillRect(x, y0, 1, Math.max(1, y1 - y0)); }
}
/* the tab opens on the sample of the selected track, else (the first time) on the kit's first one */
function smpOpen() {
	const slot = t => { const m = V.tracks[t]?.m || "", rom = /^ROM-(\d+)$/.exec(m), ram = /^RAM-[RP](\d)$/.exec(m); return rom ? "ROM" + +rom[1] : ram ? "RAM" + ram[1] : ""; };
	const own = slot(S.sel), first = S.smpSlot ? "" : V.tracks.map((_, t) => slot(t)).find(Boolean);
	S.smpSlot = own || S.smpSlot || first || "RAM1";
	S.chopTrack = null;
}
function renderSampler() {
	if (newSampler()) { SamplerPage.render(); return; }
	document.documentElement.classList.toggle("viewall", !!S.viewAll); const id = S.smpSlot; let h = "", ram = false;
	if (id.startsWith("RAM")) {
		const n = +id.slice(3), r = recTrack(n), ps = players(n), st = slotState(n);
		if (!V.midi) { h = `<div class="smpempty"><div class="edblank big">${V.lifecycle === "unsupported" ? "This firmware is not MD OS 1.63 UW: the Sampler needs the UW's ROM and RAM machines." : "The machine is not running yet. The Sampler works with the UW machine once it is ready."}</div></div>`; }
		else if (r < 0) h = setupCard(n);
		else {
			if (S.chopTrack == null || !ps.includes(S.chopTrack)) S.chopTrack = ps.includes(S.sel) ? S.sel : ps[0] ?? null; const p = S.chopTrack, at = ["ram", n - 1], take = smpSlotOf("ram", n - 1);
			const plays = ps.length ? ps.map(i => i + 1).join(", ") : "none";
			const pTrigs = p != null ? V.tracks[p].trigs.slice(0, V.len).filter(Boolean).length : 0; const tk = `${take ? (take.empty ? "empty: nothing recorded yet" : smpInfo(take)) : smpWhy(at) || "not read"} · ${pTrigs} trig${pTrigs === 1 ? "" : "s"}`.replace(/"/g, "&quot;");
			/* the slot (its state, its take and audition key on one bar above the take), the steps (where the recorder
			   records, where the player plays and from where), then the recorder's and the player's values side by side */
			ram = true; h = `<section class="card ramtop"><header><h3>RAM ${n} · RAM-R${n} → RAM-P${n}</h3><span>record track ${r + 1} · play track ${plays}</span></header>
    <div class="wavebox ramwave"><div class="slotbar"><span class="stbox st-${st}"><i class="led"></i>${STATE_TXT[st]}</span>
     <button class="${st === "live" ? "cream" : ""}" data-slotmode="live" aria-pressed="${st === "live"}" title="Record again on every loop (unmutes the recorder track)">Live</button>
     <button class="${st === "frozen" ? "cream" : ""}" data-slotmode="frozen" aria-pressed="${st === "frozen"}" title="Mute the recorder track and keep this take">Freeze</button>
     <button class="rec" data-capture="${n}" title="Record one loop, then freeze">Capture next loop</button>
     <span class="grow"></span><span class="note ramna" title="${NA.ramLoad}">RAM holds only what RAM-R records: no file load</span>${audBtn(at, p)}</div>
     <div class="wavecv"><canvas class="ed smpwave" data-ed="slot" data-n="${n}" aria-label="Captured audio with start and end markers"></canvas><i class="audph" aria-hidden="true" hidden></i></div></div></section>
   <section class="card smpman"><header><h3>Keep and export</h3><span>RAM ${n} · the take as it is now</span></header>${smpManagerBar("ram", n - 1, smpLoad && smpLoad.state === "sending")}</section>
   <section class="card ramsteps"><header><h3>Steps</h3><span class="chophead">${ps.length > 1 ? ps.map(i => `<button class="${i === p ? "cream" : ""}" data-choptrk="${i}">Track ${i + 1}</button>`).join("") : ""}</span></header>
    <div class="seq smpseq"><div class="r" style="grid-template-columns:${smpCols()}"><span></span>${steps().map(s => `<div class="rul ${s % 16 === 0 && s !== vis()[0] ? "gap" : ""}">${s % 4 === 0 ? s + 1 : ""}</div>`).join("")}</div>
     <div class="r" id="recon" data-r="${r}" style="grid-template-columns:${smpCols()}">${smpLab(r, "Record on", "rec")}${steps().map(s => `<button class="${stepCls(r, s)}" data-rc="${s}" aria-pressed="${V.tracks[r].trigs[s]}" aria-label="Record on step ${s + 1}"></button>`).join("")}</div>
     ${p != null ? `<div class="r" id="chop" data-p="${p}" style="grid-template-columns:${smpCols()}">${smpLab(p, "Chop")}${steps().map(s => `<button class="${stepCls(p, s)}" data-cp="${s}" aria-pressed="${V.tracks[p].trigs[s]}" aria-label="Chop step ${s + 1}">${chopInner(p, s)}</button>`).join("")}</div>` : `<div class="r" style="grid-template-columns:var(--srlab) minmax(0,1fr)"><span class="srlab"><b>Chop</b></span><div class="edblank">No track plays RAM-P${n}. Put RAM-P${n} on a track in Kit.</div></div>`}</div>
    <div class="seqfoot"><span></span><div class="legend"><span><i class="lg on"></i>Trig: click</span>${p != null ? `<span>Chop slice: drag up / down</span><span>Reverse: alt-click</span><span>Retrig: shift-click</span>` : ""}<span><i class="lg on lk"></i>Has locks</span></div>${pageCtl()}</div></section>
   <div class="smp2"><section class="card"><header class="smph"><h3>Source</h3>${sourceSeg(r)}<span>recorder · track ${r + 1}</span></header><div class="ctl four">${RAMR.map(k => pc("syn", k, { t: r, unit: k === "LEN" ? "len" : k === "RATE" ? "rate" : "" })).join("")}</div></section>
    ${p != null ? `<section class="card"><header class="smph"><h3>Playback</h3><span class="pbtake" title="${tk}"><span class="ilab">Take</span> ${tk}</span><span>player · track ${p + 1}</span></header><div class="ctl four">${SMPL.map(k => pc("syn", k, { t: p })).join("")}</div></section>` : ""}</div>`;
		}
	}
	else {
		const k = +id.slice(3), code = romCode(k), users = V.tracks.map((t, i) => t.m === code ? i : -1).filter(i => i >= 0), u = users.includes(S.sel) ? S.sel : users[0];
		const s = smpSlotOf("rom", k - 1), sending = smpLoad && smpLoad.state === "sending";
		/* The selected slot on top (its waveform, its actions, the playback of the track that plays it),
		   every ROM slot under it (romTiles). */
		h = `<section class="card romsel"><header><h3>${code} <button class="nameedit note" data-rename="${k}" title="Click to rename ${code}: 4 letters. The sample stays the same.">${s && s.name ? s.name : romName(k) ? "sent: " + romName(k) : "no name"}</button></h3><span title="${s ? "" : NA.names}">${s ? smpInfo(s) : smpWhy() || ""}</span></header>
   <div class="romtop"><div class="romwave">${waveBox(`<canvas class="ed smpwave" data-ed="rom" data-k="${k}" aria-label="${code} waveform"></canvas>`, ["rom", k - 1], u)}<div class="rommsg" role="status">${smpLoadCard(k)}</div></div>
    <div class="romside"><div class="slotbar romuse"><span class="note">${users.length ? "Used by " + users.map(i => "track " + (i + 1)).join(", ") : "Not used in this kit"}</span></div>
     <div class="slotbar"><button class="cream" data-romput="${k}">Put on track ${S.sel + 1}</button><button data-smpload="${k}" ${sending ? "disabled" : ""} title="Choose a WAV or AIFF file for ${code}. It becomes mono, 16-bit, and is cut if the memory is full. It replaces what the slot holds.">Load sample…</button></div>
     ${smpManagerBar("rom", k - 1, sending)}
     ${u != null ? `<div class="romplay"><div class="cap">Playback · track ${u + 1}</div><div class="ctl four">${SMPL.map(q => pc("syn", q, { t: u })).join("")}</div></div>` : `<div class="romplay"><div class="cap">Playback</div><span class="note">No track in this kit plays ${code}. Put it on a track to set its pitch, decay, start and end here.</span></div>`}</div></div></section>
   ${romTiles(k, sending)}`;
	}
	/* .setup: the page is the set-up card alone (a class, not :has(): macOS 12's WebKit 15 has none, B-054) */
	$("#main").innerHTML = `<div class="smpmain ${ram ? "ram" : ""}${/^\s*<section class="card smpsetup"/.test(h) ? " setup" : ""}">${h}</div>`; syncControls(); redraw();
}
ED.rom = {
	draw(g, W, H, c) {
		const k = +c.dataset.k; grid(g, W, H);
		if (drawSlot(g, W, H, ["rom", k - 1], 0, 1, "transparent")) { const s = smpSlotOf("rom", k - 1); label(g, romCode(k) + (s.name ? " · " + s.name : "") + " · " + smpInfo(s)); }
	}, handles: () => []
};

/* the Sampler's clicks (the router's, mdDeskRender.js CLICKS): true when the click was theirs. First the RAM
   view's steps, the set-up card and the ROM names; then (after the page control) the slots and their keys. */
function clickSamplerSteps(e) {
	const rc = e.target.closest("[data-rc]"); if (rc) {
		const r = +$("#recon").dataset.r, s = +rc.dataset.rc, on = !V.tracks[r].trigs[s];
		cmd("trig", { p: V.pat, t: r, s, on }, undefined, [[["tracks", r, "trigs", s], on], ...(on ? [] : clearStep(r, s))]);
		renderTop(); rc.className = stepCls(r, s); rc.setAttribute("aria-pressed", on); return true;
	}
	const cp = e.target.closest("[data-cp]"); if (cp) {
		if (cp.dataset.moved) { cp.dataset.moved = ""; return true; } const p = +$("#chop").dataset.p, s = +cp.dataset.cp, t = V.tracks[p];
		if (t.trigs[s] && e.altKey) { const st = V.locks.get(lk(p, "STRT"))?.get(s) ?? t.syn.STRT, en = V.locks.get(lk(p, "END"))?.get(s); if (en != null && en < st) eraseLock(p, "END", s); else setLock(p, "END", s, Math.max(0, st - 8)); }
		else if (t.trigs[s] && e.shiftKey) { const r = V.locks.get(lk(p, "RTRG"))?.get(s); if (r) { eraseLock(p, "RTRG", s); eraseLock(p, "RTIM", s); } else { setLock(p, "RTRG", s, 20); setLock(p, "RTIM", s, 10); } }
		else { const on = !t.trigs[s]; cmd("trig", { p: V.pat, t: p, s, on }, undefined, [[["tracks", p, "trigs", s], on], ...(on ? [] : clearStep(p, s))]); if (on) setLock(p, "STRT", s, t.syn.STRT); }
		renderTop(); cp.className = stepCls(p, s); cp.setAttribute("aria-pressed", t.trigs[s]); cp.innerHTML = chopInner(p, s); redraw(); return true;
	}
	const stt = e.target.closest("[data-setupt]"); if (stt) {
		const [r, p] = setupTracks(), d = +stt.dataset.d;
		if (stt.dataset.setupt === "r") { S.smpRec = (r + d + 16) % 16; if (S.smpRec === p) S.smpRec = (S.smpRec + d + 16) % 16; }
		else { S.smpPlay = (p + d + 16) % 16; if (S.smpPlay === r) S.smpPlay = (S.smpPlay + d + 16) % 16; }
		render(); return true;
	}
	const sgo = e.target.closest("[data-setupgo]"); if (sgo) {
		const n = sgo.dataset.setupgo, [r, p] = setupTracks(), noTrig = !V.tracks[r].trigs.slice(0, V.len).some(Boolean);
		Gesture.begin();	/* one undo step */
		setMachine("RAM-R" + n, r); setMachine("RAM-P" + n, p);
		/* the main mix as the source, the recorder out of it (recorderOutOfMix) */
		Object.entries(SOURCES[0][2]).forEach(([k, v]) => sendParam(r, "syn", k, v));
		if (newSampler()) sendParam(r, "syn", "LEN", V.len >= 32 ? 127 : V.len * 4);	/* one loop of the pattern, 2 bars at most: nothing more is recorded after STOP */
		if (V.tracks[r].rt.VOL !== 0) { recVol[r] = V.tracks[r].rt.VOL; sendParam(r, "rt", "VOL", 0); }
		if (!noTrig && S.smpOnce) cmd("clearSteps", { p: V.pat, t: r, from: 0, to: V.len }, undefined, V.tracks[r].trigs.map((on, s) => on && [["tracks", r, "trigs", s], false]).filter(Boolean));
		if (noTrig || S.smpOnce) cmd("trig", { p: V.pat, t: r, s: 0, on: true }, undefined, [[["tracks", r, "trigs", 0], true]]);
		Gesture.end();
		toast(`Sampling ready: track ${r + 1} records the main mix (RAM-R${n}, its VOL at 0 so it does not record itself), track ${p + 1} plays (RAM-P${n}). Undo takes it back.`); render(); return true;
	}
	const son = e.target.closest("[data-smponce]"); if (son) { S.smpOnce = son.dataset.smponce === "1"; render(); return true; }
	const rs = e.target.closest("[data-recsrc]"); if (rs) {
		const t = +rs.dataset.t, src = SOURCES.find(([id]) => id === rs.dataset.recsrc);
		if (src) { Gesture.begin(); Object.entries(src[2]).forEach(([n, v]) => sendParam(t, "syn", n, v)); recorderOutOfMix(t, src[2].MLEV > 0); Gesture.end(); render(); }
		return true;
	}
	const rn = e.target.closest("[data-rename]"); if (rn) {
		smpNameEdit(rn, +rn.dataset.rename); return true;
	}
	return false;
}
/* RAM to ROM: which ROM slot (the first empty one to begin with); a slot that holds a sample is replaced, and Undo sample brings it back */
function askRamToRom(ram) {
	const b = smpBank(), empty = b ? b.rom.findIndex(x => x.empty) : -1, first = (empty >= 0 ? empty : S.smpRomTarget ?? 0) + 1;
	ask(`Keep <b>RAM ${ram + 1}</b> as a ROM slot. ROM slot (1-48): <input id="ramto" type="number" min="1" max="48" value="${first}" style="font:16px var(--mono);width:5ch;margin-top:8px"><br>`
		+ `<span class="note">A slot that holds a sample is replaced. Undo sample brings it back. The other RAM slots stay.</span>`,
		[["Keep", "cream", () => { const k = Math.round(+($("#ramto")?.value || 0)); if (!(k >= 1 && k <= 48)) { toast("A ROM slot is 1 to 48."); return; }
			S.smpRomTarget = k - 1; cmd("ramToRom", { ram, slot: k - 1 }); }], ["Cancel", "", () => { }]]);
	setTimeout(() => $("#ramto")?.focus(), 0);
}
/* Erase asks first: the machine's keys are pressed for a while, and the slot is gone from it (Undo sample sends it back) */
function askErase(i) {
	const s = smpSlotOf("rom", i), name = romCode(i + 1);
	ask(`Erase <b>${name}${s && s.name ? " " + s.name.trim() : ""}</b> on the machine? The editor presses the machine's SAMPLE MGR keys for you, so leave the machine alone until it says it is done.<br>`
		+ `<span class="note">Undo sample sends the sample back.</span>`,
		[["Erase", "danger", () => cmd("sampleErase", { slot: i })], ["Cancel", "", () => { }]]);
}
function askEraseAll() {
	const b = smpBank(), n = b ? b.rom.filter(x => !x.empty).length : 0;
	ask(`Erase <b>every ROM slot</b> (${n} hold a sample) on the machine? The editor presses the machine's SAMPLE MGR keys for you.<br>`
		+ `<span class="note">This cannot be undone with Undo sample. Export what you want to keep first.</span>`,
		[["Erase every ROM slot", "danger", () => cmd("sampleEraseAll", {})], ["Cancel", "", () => { }]]);
}
function clickSlots(e) {
	const sk = e.target.closest(".slotk"); if (sk) { S.smpSlot = sk.dataset.slot; render(); return true; }
	const sm = e.target.closest("[data-slotmode]"); if (sm) { const n = +S.smpSlot.slice(3), r = recTrack(n); if (r >= 0) { userMute(r, sm.dataset.slotmode === "frozen"); delete S.capture[n]; render(); } return true; }
	const cap = e.target.closest("[data-capture]"); if (cap) { const n = +cap.dataset.capture, r = recTrack(n); if (!V.playing) { toast("Press PLAY first. The capture starts at the next loop."); return true; } if (r < 0) return true; S.capture[n] = "armed"; userMute(r, true); toast("RAM " + n + ": records the next whole loop, then freezes."); render(); return true; }
	const ct = e.target.closest("[data-choptrk]"); if (ct) { S.chopTrack = +ct.dataset.choptrk; render(); return true; }
	const sl = e.target.closest("[data-smpload]"); if (sl) { if (!sl.disabled) cmd("chooseSample", { slot: +sl.dataset.smpload - 1 }); return true; }
	if (e.target.closest("[data-smpstop]")) { cmd("sampleCancel", {}); return true; }
	const au = e.target.closest("[data-aud]"); if (au) { if (!au.disabled) toggleAud(au); return true; }
	const cp = e.target.closest("[data-smpcopy]"); if (cp) { if (!cp.disabled) { const [bank, slot] = smpAt(cp.dataset.smpcopy); cmd("sampleCopy", { bank, slot }, undefined, undefined, r => { if (r.ok) toast(`Copied ${smpName(bank, slot)}. Select a ROM slot and click Paste.`); }); } return true; }
	const ps = e.target.closest("[data-smppaste]"); if (ps) { if (!ps.disabled) cmd("samplePaste", { slot: +ps.dataset.smppaste }); return true; }
	const un = e.target.closest("[data-smpundo]"); if (un) { if (!un.disabled) cmd("sampleUndo", {}); return true; }
	const er = e.target.closest("[data-smperase]"); if (er) { if (!er.disabled) askErase(+er.dataset.smperase); return true; }
	const ea2 = e.target.closest("[data-smperaseall]"); if (ea2) { if (!ea2.disabled) askEraseAll(); return true; }
	const ex = e.target.closest("[data-smpexport]"); if (ex) { if (!ex.disabled) { const [bank, slot] = smpAt(ex.dataset.smpexport); cmd("sampleExport", { bank, slot }); } return true; }
	const xs = e.target.closest("[data-smpexportsyx]"); if (xs) { if (!xs.disabled) cmd("sampleExport", { bank: "rom", slot: +xs.dataset.smpexportsyx, format: "syx" }); return true; }
	const xa = e.target.closest("[data-smpexportallsyx]"); if (xa) { if (!xa.disabled) cmd("sampleExport", { bank: "rom", all: true, format: "syx" }); return true; }
	const ea = e.target.closest("[data-smpexportall]"); if (ea) { if (!ea.disabled) cmd("sampleExport", { bank: ea.dataset.smpexportall, all: true }); return true; }
	const rr = e.target.closest("[data-ramrom]"); if (rr) { if (!rr.disabled) askRamToRom(+rr.dataset.ramrom); return true; }
	const rt = e.target.closest("[data-romtile]"); if (rt) { S.smpSlot = "ROM" + rt.dataset.romtile; render(); return true; }
	const rp = e.target.closest("[data-romput]"); if (rp) { S.keepFx = true; setMachine(romCode(+rp.dataset.romput)); toast("Track " + (S.sel + 1) + " now plays " + romCode(+rp.dataset.romput) + "."); return true; }
	return false;
}
