"use strict";
/* The Sampler page of the browser version (the drawing and its sizes: doc/modern-ux/WEB.md). Three parts that never move:
     left    the track list of PATTERN and KIT (mdDeskTop.js); a track with a sample says its slot and name
     middle  the chosen sample: its name and keys, its display with four handles, its eight values; under it the 48 slots and RAM 1 to 4
     right   LIBRARY (mdmmLibrary.js keeps it), RECORD (mdmmMic.js), RAM (set-up, state, source, steps)
   The machine, the audition, the loading, the clipboard and the steps are mdDeskSampler.js's, which hands the page over to this one when it
   is there. The page is built once; after that only what changed is written again, so nothing loses its place, its focus or its scroll. */
const SamplerPage = (() => {
	const TABS = [["lib", "Library"], ["rec", "Record"], ["ram", "RAM"]], Lib = SoundLibrary,
		FROM = [["all", "All", "Every sound"], ["rec", "Recorded", "What you recorded"], ["file", "My files", "Your own files and folders"], ["built", "Built in", "The machine's own samples and the sounds that come with the library"], ["fav", "", "Favourites"]], PAIRS = ["PTCH", "BRR", "STRT", "END", "HOLD", "DEC", "RTRG", "RTIM"];
	const WORD = {
		PTCH: ["Pitch", "PTCH: 64 plays the sample as it is, 32 steps are an octave"], BRR: ["Bits", "BRR: takes bits away, the sound gets rough"],
		STRT: ["Start", "STRT: where in the sample it starts"], END: ["End", "END: where it stops. Before the start, the sample plays backwards"],
		HOLD: ["Hold", "HOLD: how long it stays at full level"], DEC: ["Decay", "DEC: how fast it fades after the hold. 127: it does not"],
		RTRG: ["Retrig", "RTRG: how many times it starts again"], RTIM: ["Time", "RTIM: the time between the retrigs"],
		MLEV: ["Mix", "MLEV: level of the machine's own mix"], MBAL: ["Mix L/R", "MBAL: its balance"], ILEV: ["Input", "ILEV: level of the inputs"], IBAL: ["In A/B", "IBAL: balance of inputs A and B"],
		CUE1: ["Cue 1", "CUE1: level of cue bus 1"], CUE2: ["Cue 2", "CUE2: level of cue bus 2"], LEN: ["Length", "LEN", "Len"], RATE: ["Quality", "RATE", "Rate"]
	};
	const START = { PTCH: 64, BRR: 0, STRT: 0, END: 127, HOLD: 127, DEC: 127, RTRG: 0, RTIM: 0 };
	const ROW = 26, KEPT = 4 * 44100;	/* a line of the lists; the samples the desk keeps for the recorders (mdDesk.cpp, sampleRoom) */
	const ICON = {
		down: '<path d="m4 6.200 4 4 4-4"/>', find: '<circle cx="7" cy="7" r="4.300"/><path d="m10.300 10.300 3.400 3.400"/>', to: '<path d="M9.500 8H2.500M5.200 5.200 2.400 8l2.800 2.800M8 2.500h5.500v11H8"/>',
		back: '<path d="M3 8a5 5 0 1 0 1.800-3.800M4.500 1.800v2.700h2.700"/>', ok: '<path d="m3 8.500 3.300 3.300L13 5"/>', mic: '<rect x="6" y="1.800" width="4" height="7.400" rx="2"/><path d="M3.800 7.500a4.200 4.200 0 0 0 8.400 0M8 11.700v2.500"/>',
		arrow: '<path d="M1 8h13M10 4l4 4-4 4"/>', rec: '<circle cx="8" cy="8" r="3.500"/>', plus: '<path d="M8 3v10M3 8h10"/>', star: '<path d="M8 2.300l1.750 3.600 3.950.55-2.850 2.750.7 3.900L8 11.250 4.450 13.100l.7-3.900L2.300 6.450l3.950-.55z"/>'
	};
	/* from the sounds window (24 x 24) */
	const KI = {
		all: "M4 6h16M4 12h16M4 18h16", kick: "M12 4a8 8 0 1 0 0 16 8 8 0 0 0 0-16zM12 9.5a2.5 2.5 0 1 0 0 5 2.5 2.5 0 0 0 0-5zM6 18l-2 3M18 18l2 3",
		snare: "M4 9c0-2 3.6-3.5 8-3.5S20 7 20 9s-3.6 3.5-8 3.5S4 11 4 9zM4 9v6c0 2 3.6 3.5 8 3.5s8-1.5 8-3.5V9M8 12.2v5.8M12 12.5v6M16 12.2v5.8",
		clap: "M7 21c-3-2-3.5-5-2-8l3-6 1.5.8L8 12l5-7 1.5 1.2L11 12l5-5 1.3 1.3-6 8.7M17 3v2.5M21 5l-2 1.8M21.5 9.5H19", hat: "M3 9.5c3-1.5 15-1.5 18 0M3 12.5c3 1.5 15 1.5 18 0M12 3v5.5M12 13.5V21M8 21h8",
		cymbal: "M3 11 20 5.5M3 11c3 1 14-2.5 17-5.5M12 8.5V21M8 21h8", tom: "M4 7c0-2 3.6-3 8-3s8 1 8 3-3.6 3-8 3-8-1-8-3zM4 7v10c0 2 3.6 3 8 3s8-1 8-3V7",
		perc: "M12 3a5 5 0 1 0 0 10 5 5 0 0 0 0-10zM12 13v8M10.5 7h.01M13.5 9h.01", bass: "M2 12c3-9 7-9 10 0s7 9 10 0", synth: "M2 17 9 7v10l7-10v10l6-9", voice: "M4 12c3-5 13-5 16 0-3 5-13 5-16 0zM4 12h16",
		fx: "M12 3v5M12 16v5M3 12h5M16 12h5M6 6l2.5 2.5M15.5 15.5 18 18M18 6l-2.500 2.500M8.500 15.500 6 18", loop: "M5 12a7 7 0 0 1 12-5l2 2M19 4v5h-5M19 12a7 7 0 0 1-12 5l-2-2M5 20v-5h5" };
	const kindIcon = k => `<svg class="ki" viewBox="0 0 24 24" aria-hidden="true"><path d="${KI[k]}"/></svg>`;
	const icon = k => `<svg class="rowicon" viewBox="0 0 16 16" aria-hidden="true">${ICON[k]}</svg>`;
	const two = n => String(n).padStart(2, "0"), esc = s => attr(String(s)).replace(/>/g, "&gt;"), secs = n => (n / 44100).toFixed(2) + " s", cap = s => s[0].toUpperCase() + s.slice(1);
	let beat = false, trial = null, trying = false, nextTry = "";	/* In the beat */
	let tab = "lib", lastRom = "", lastRam = "RAM1", seen = -1, words = "", from = "all", kind = "", cur = "", waiting = "", going = null, hot = "", ear = null, earRaf = 0, shownSlot = "";

	/* ===== what there is ===== */
	/* the eight values of a sample that no track plays: kept with its slot in this browser, until a track takes them. Another sample in
	   the slot (another length) starts afresh */
	const OWN = "mdmm-slot-values", owns = (() => { try { return JSON.parse(localStorage.getItem(OWN)) || {}; } catch (_) { return {}; } })();
	const ownOf = a => { const o = owns[a.join(":")], s = held(a); return o && s && o.length === s.length ? o.v : null; }, own = (a = at()) => ownOf(a) || START;
	function keepOwn(a, v) {
		const s = held(a), k = a.join(":"), was = owns[k] || null; if (!s) return; putOwn(k, PAIRS.every(n => v[n] === START[n]) ? null : { length: s.length, v }); if (String(was && PAIRS.map(n => was.v[n])) !== String(owns[k] && PAIRS.map(n => owns[k].v[n]))) StepList.own(k, was, owns[k] || null);
	}
	function putOwn(k, o) { if (o) owns[k] = o; else delete owns[k]; try { localStorage.setItem(OWN, JSON.stringify(owns)); } catch (_) { } }
	function turn(vals) { const a = at(); keepOwn(a, { ...own(a), ...vals }); display(); if (!Aud && late && late.key === a.join(":") && performance.now() - late.at < AUD_MORE) audPlain(late.key, a[0], a[1]); }
	/* the values PLAY uses when it is not a track's own note (SMPL's order), null: the plain sample */
	function played(a) { const p = player(a), y = p == null ? own(a) : V.tracks[p].syn; return y.STRT == null || PAIRS.every(n => y[n] === START[n]) ? null : SMPL.map(n => y[n]); }
	/* a value turned while it sounds: played again with it. true: it was */
	let late = null;
	function follow(aud, now) {
		late = { key: aud.key, at: now }; const [bank, slot] = aud.key.split(":"), v = played([bank, +slot]); if (String(v) === String(aud.own)) { aud.change = 0; return false; }
		aud.change = aud.change || now; if (now - (aud.last || 0) < 120) return false; audPlain(aud.key, bank, +slot); return true;
	}
	/* where it is after ms, 0..1 of the sample; -1: not known (retrigs) */
	function playhead(aud, ms) {
		const [bank, slot] = aud.key.split(":"), a = [bank, +slot], s = held(a), y = Object.fromEntries(SMPL.map((n, i) => [n, aud.own[i]])); if (!s || y.RTRG) return -1;
		const A = au(y.STRT, a), B = au(y.END, a), d = ms / 1000 * s.rate * 2 ** ((y.PTCH - 64) / 32) / s.length; return d >= Math.abs(B - A) ? 1 : A + Math.sign(B - A) * d;
	}
	const rom = i => smpSlotOf("rom", i), at = () => S.smpSlot.startsWith("RAM") ? ["ram", +S.smpSlot.slice(3) - 1] : ["rom", +S.smpSlot.slice(3) - 1];
	const isRam = () => S.smpSlot.startsWith("RAM"), full = s => !!(s && !s.empty), held = a => { const s = smpSlotOf(a[0], a[1]); return full(s) ? s : null; };
	const plays = a => a[0] === "rom" ? romCode(a[1] + 1) : "RAM-P" + (a[1] + 1), name = a => a[0] === "rom" ? romCode(a[1] + 1) : "RAM " + (a[1] + 1);
	const tracksOf = a => { const m = plays(a); return V.tracks.map((t, i) => t.m === m ? i : -1).filter(i => i >= 0); };
	/* the track whose values are shown: the selected one when it plays this slot, else the first that does */
	const player = a => { const p = tracksOf(a); return p.includes(S.sel) ? S.sel : p[0] ?? null; };
	const slotOfTrack = t => { const s = machineFacts(V.tracks[t].m, Cat).slot; return s ? (s[0] === "rom" ? "ROM" : "RAM") + (s[1] + 1) : ""; };
	const sending = () => !!smpLoad && smpLoad.state === "sending" || StepList.busy, firstEmpty = () => { const b = smpBank(); return b ? b.rom.findIndex(x => x.empty) : -1; };
	/* the other kits that play ROM slot i: what is put there is heard in them too */
	const kitsOf = i => { const m = romCode(i + 1); return Object.keys(Docs.kits).map(Number).filter(k => k !== V.kit && (Docs.kits[k]?.tracks || []).some(t => t.machine === m)).sort((a, b) => a - b); };
	const kitsSay = l => `kit${l.length > 1 ? "s" : ""} ${l.slice(0, 6).map(k => two(k + 1)).join(", ")}${l.length > 6 ? ` and ${l.length - 6} more` : ""}`;
	/* samples that fit into slot i */
	const room = i => { const b = smpBank(); return b ? b.capacity - b.rom.reduce((n, x) => n + (x.slot === i ? 0 : x.length), 0) - KEPT : 0; };
	const law = a => a[0] === "rom" && a[1] < 24 ? 2 : 1;	/* ROM-01 to 24 count STRT and END squared, as the machine does: finer at the front */
	/* HOLD and DEC as the engine counts them (fnaMdSamplePlayer.h setControls, fnaTrxArith.h decayCoefficient): samples at 44.1 kHz */
	const holdFor = (v, a) => v * 1322 / law(a), decayFor = v => v >= 127 ? Infinity : 1 / (.29643787191667104 * Math.exp(-12 * (Math.floor(v * 8 / 3) + 100) / 511));
	const decayValue = n => clamp(Math.round((-511 / 12 * Math.log(1 / (Math.max(n, 1) * .29643787191667104)) - 100) * 3 / 8), 0, 126);

	/* ===== the page ===== */
	const key = (id, label, cls = "", more = "") => `<button type="button" class="k ${cls}" id="${id}" ${more}>${label}</button>`;
	const SHELL = `<div class="smx">
<div class="mid">
 <div class="head col12"><div class="who"><span class="code" id="smxcode"></span><span class="namebox" id="smxname"></span><span class="grow"></span><span class="fact" id="smxfact"></span></div>${key("smxonto", "", "onto")}<span class="tools" id="smxtools"></span></div>
 <div class="panel col12"><div class="big wavebox" id="smxbig"><canvas class="ed smxwave" data-ed="smx" aria-label="The chosen sample. Start, end, hold and decay can be dragged, a click plays it"></canvas><i class="audph" aria-hidden="true" hidden></i><span class="saying" id="smxsay" role="status"></span><span id="smxplay"></span><span class="how" id="smxhow"></span></div><div class="vals" id="smxvals"></div></div>
 <div class="shead"><h3>Slots</h3><span class="dim" id="smxcount"></span><span class="grow"></span><span class="mem" id="smxmem"><span class="dim" id="smxfree"></span><span class="mbar"><i class="use"></i><i class="ramroom"></i><i class="want"></i></span></span>${key("smxall", icon("down"), "ic", `aria-haspopup="menu" aria-label="All slots" title="All slots: export, erase"`)}</div>
 <div class="tiles col12" id="smxtiles" data-tips="over"></div>
 <div class="rams col12" id="smxrams"></div>
</div>
<section class="brw" id="smxside" aria-label="Library, recording and RAM">
 <div class="ptabs" role="tablist">${TABS.map(([k, n]) => `<button type="button" class="k" role="tab" data-smxtab="${k}"><i class="lp"></i>${n}</button>`).join("")}</div>
 <div class="pbody">
  <div class="part" id="p-lib"><div class="find"><label class="findbox">${icon("find")}<input id="smxfind" type="search" placeholder="Find a sound" aria-label="Find a sound by its name, kind or folder" title="Find a sound by its name, kind or folder (/)" autocomplete="off" spellcheck="false"><small id="smxfound"></small></label>${key("smxadd", icon("plus"), "ic", `aria-haspopup="menu" aria-label="Add sounds" title="Add sounds: files or a whole folder. They stay in the library of this browser"`)}</div>
   <div class="from" role="group" data-tips="over" aria-label="Where the sounds come from">${FROM.map(([k, n, tip]) => `<button type="button" class="k" data-smxfrom="${k}" title="${tip}" ${n ? "" : `aria-label="${tip}"`}>${n || icon("star")}</button>`).join("")}</div>
   <div class="cols"><div class="kinds" role="group" aria-label="Kinds">${[["", "All kinds"], ...Lib.KINDS].map(([k, n]) => `<button type="button" class="kd" data-smxkind="${k}">${kindIcon(k || "all")}<span>${n}</span></button>`).join("")}</div><div class="list" id="smxlist" role="listbox" aria-label="Sounds" tabindex="0"><div class="pad"></div></div></div></div>
  <div class="part" id="p-rec"><div class="recbox" id="smxrec"></div><div class="list" id="smxtakes" role="listbox" aria-label="Your recordings" tabindex="0"><div class="pad"></div></div></div>
  <div class="part" id="p-ram"></div>
  <div class="pfoot" id="smxfoot"><div class="pv"><canvas id="smxpv" aria-label="The sound you hear: drag its start and end"></canvas><span class="pvsay" id="smxpvsay"></span><span id="smxpvplay"></span></div><div class="goes" id="smxgoes"></div></div>
 </div>
</section></div>`;
	/* written only when it is something else; a key that had the focus keeps it */
	const last = new WeakMap();
	function put(el, html) {
		if (last.get(el) === html) return false; last.set(el, html);
		const f = document.activeElement, had = f && f !== el && el.contains(f) ? f : null, q = had && (had.id ? "#" + had.id : Object.entries(had.dataset).filter(([k]) => k !== "moved").slice(0, 3).map(([k, v]) => `[data-${k.replace(/[A-Z]/g, c => "-" + c.toLowerCase())}="${CSS.escape(v)}"]`).join(""));
		el.innerHTML = html; if (q) el.querySelector(q)?.focus({ preventScroll: true }); return true;
	}
	const say = (el, words) => { if (el.textContent !== words) el.textContent = words; }, off = (b, why, tip) => { b.disabled = !!why; b.title = why || tip; };

	function render() {
		const main = $("#main"); start(); document.documentElement.classList.remove("viewall");
		if (!V.tracks.length) { main.innerHTML = ""; return; }
		if (!main.querySelector(".smx")) { main.innerHTML = SHELL; $("#smxfind").value = words; for (const l of ["#smxlist", "#smxtakes"]) $(l).addEventListener("scroll", () => lists(), { passive: true }); main.querySelector(".smx").classList.toggle("tight", main.querySelector(".mid").clientWidth < 1000); watch.observe(main.querySelector(".smx")); }
		/* the slot follows the selected track, whoever selects it */
		if (seen < 0 && isRam() && !tracksOf(at()).length && recTrack(at()[1] + 1) < 0) S.smpSlot = "ROM" + (1 + Math.max(0, smpBank() ? smpBank().rom.findIndex(full) : 0));
		if (S.sel !== seen) { seen = S.sel; const own = slotOfTrack(S.sel); if (own && own !== S.smpSlot) choose(own, false, true); }
		if (isRam()) { lastRam = S.smpSlot; tab = "ram"; } else { lastRom = S.smpSlot; if (tab === "ram") tab = "lib"; }
		S.chopTrack = isRam() ? player(at()) : null;
		update(); syncControls(); redraw(); if (shownSlot !== S.smpSlot) { shownSlot = S.smpSlot; renderSub(); }	/* the top display names the slot */
	}
	function update() {
		if (!$(".smx") || !S.smpSlot) return;
		/* whatever else is done keeps the sound that is being tried */
		if (trial && !trying && (!trial.step || StepList.top() !== trial.step || S.sel !== trial.t || V.kit !== trial.kit || S.smpSlot !== "ROM" + (trial.i + 1))) trial = null;
		rail(); head(); display(); values(); tiles(); memory(); side();
	}
	const watch = new ResizeObserver(l => { for (const e of l) { e.target.classList.toggle("tight", e.target.querySelector(".mid").clientWidth < 1000); if (e.target.isConnected) { lists(); preview(); ramPanel(); syncControls(); } } });

	/* ---- left ---- */
	function rail() {
		const a = at(), mine = tracksOf(a);
		for (const e of $$("#rail .th[data-sel]")) {
			const i = +e.dataset.sel, t = V.tracks[i], f = machineFacts(t.m, Cat), s = f.slot, b = e.querySelector(".nm b"); e.classList.toggle("plays", mine.includes(i)); e.classList.toggle("syn", !s);
			if (s && s[0] === "rom") { const n = romName(s[1] + 1).trim(); b.textContent = `${two(s[1] + 1)} ${n || (full(rom(s[1])) ? "" : "empty")}`; }
			b.title = ""; e.querySelector(".nm").title = !s ? `${t.m}: plays no sample. Drop one on it` : s[0] === "rom" ? `Plays slot ${two(s[1] + 1)}${full(rom(s[1])) ? " " + romName(s[1] + 1) : smpBank() ? ", which is empty" : ""}` : f.player ? `Plays RAM ${s[1] + 1}` : `Records into RAM ${s[1] + 1}`;
		}
	}

	/* ---- the chosen slot: its name and keys ---- */
	function head() {
		const a = at(), ram = a[0] === "ram", s = held(a), p = tracksOf(a), i = a[1], code = name(a), why = smpWhy(a), nm = ram ? "" : romName(i + 1).trim();
		say($("#smxcode"), code);
		if (!smpNaming) {
			const r = ram ? recTrack(i + 1) : -1;
			put($("#smxname"), ram ? `<span class="nam">${r < 0 ? "Not in this kit" : `Track ${r + 1} records${p.length ? `, track ${p.map(t => t + 1).join(" and ")} play${p.length > 1 ? "" : "s"}` : ""}`}</span>`
				: s || nm ? `<button type="button" class="nam" data-rename="${i + 1}" title="Click to rename: 4 letters, as the machine keeps them">${esc(nm || "no name")}</button>` : `<span class="nam none">${smpBank() ? "Empty" : ""}</span>`);
		}
		const fact = $("#smxfact"), kits = ram || !s ? [] : kitsOf(i); say(fact, s ? `${smpTime(s)}${ram ? "" : ` · ${smpKb(s)} KB · ${(s.rate / 1000).toFixed(1)} kHz`}` : "");
		fact.title = s ? `${s.length.toLocaleString("en-GB")} samples at ${s.rate.toLocaleString("en-GB")} Hz, 16-bit mono.${s.loop ? " It loops." : ""}${ram ? "" : kits.length ? ` Also played in ${kitsSay(kits)}.` : " No other kit plays it."}` : "";
		const on = p.includes(S.sel), o = $("#smxonto"), rec = ram && recTrack(i + 1) < 0; o.className = "k onto " + (on ? "lit" : "cream"); put(o, on ? `<i class="lp"></i>On track ${S.sel + 1}` : `Put on track ${S.sel + 1}`);
		o.disabled = on || (ram ? rec : !s && !!smpBank()); o.title = on ? `Track ${S.sel + 1} plays this ${ram ? "recorder" : "sample"}` : rec ? `Set up ${code} first, at the right` : o.disabled ? `${code} is empty` : `Track ${S.sel + 1} plays ${code}. It keeps its effects and its level, and ${ownOf(a) ? "takes the values you set here" : "its values; start and end go back to the whole sample"}`;
		const c = smpHist.clip, busy = sending() ? "A sample is on its way" : "", none = s ? "" : why || `${code} is empty`, tools = $("#smxtools");
		if (!tools.children.length) tools.innerHTML = [["smpcopy", "", "copy", "Copy"], ["smxerase", "", "clear", "Erase"], ["smxpaste", "", "paste", "Paste"], ["smxmore", "", "down", "This sample"]].map(([d, v, ic, l]) => `<button type="button" class="k ic" data-${d}="${v}" aria-label="${l}"${d === "smxmore" ? ' aria-haspopup="menu"' : ""}>${ICON[ic] ? icon(ic) : rowIcon(ic)}</button>`).join("");
		const [bc, be, bp, bm] = tools.children, can = cap => canDo(V, cap) ? "" : V.caps.reasons[cap] || "Not available with this engine.";
		bc.dataset.smpcopy = a.join(":");
		off(bc, can("sampleAudio") || none, `Copy ${code}${nm ? " " + nm : ""} (${Modifiers.say("⌘C")})`);
		off(be, can("sampleAudio") || (ram ? "A RAM recorder is not erased: it records over its take" : none || (smpErasing() ? "An erase is on its way" : busy)), `Erase ${code}${nm ? " " + nm : ""}. Undo brings it back`);
		off(bp, can("sampleLoad") || (ram ? "Paste goes into a slot: a RAM recorder holds only what it records" : busy || (c ? "" : "Nothing is copied")), c ? `Paste ${smpName(c.bank, c.slot)}${c.name ? " " + c.name.trim() : ""}, ${(c.length / (c.rate || 1)).toFixed(2)} s, into ${code} (${Modifiers.say("⌘V")})` : "");
		off(bm, "", ram ? "Export RAM" : "Load a file, export this sample");
	}

	/* ---- its display ---- */
	/* why there is no wave, in two lines: [what, what to do], or null */
	function blank(a) {
		if (!V.midi) return V.lifecycle === "unsupported" ? ["No sampler", "This firmware is not OS 1.63 UW"] : ["One moment", "The machine is not running yet"];
		if (a[0] === "ram" && recTrack(a[1] + 1) < 0) return ["Not in this kit", "Set it up at the right: one track records, one plays"];
		if (smpWhy(a)) return a[0] === "ram" && smpBank() ? [cap(STATE_TXT[slotState(a[1] + 1)]), "It records and plays"] : ["No picture", smpWhy(a)];
		return held(a) ? null : a[0] === "ram" ? ["Nothing recorded yet", "Press play: it records the next loop"] : ["Empty", "Choose a sound at the right, or drop a file here"];
	}
	const msgFor = a => { const m = smpLoad; return m && a[0] === "rom" && m.slot === a[1] && (m.state === "sending" || Date.now() - (m.at || 0) < 12000) ? m : null; };
	function display() {
		const a = at(), s = held(a), b = blank(a), p = player(a), m = msgFor(a), box = $("#smxbig"), into = m && m.state === "sending", y = p != null ? V.tracks[p].syn : null;
		box.classList.toggle("off", !s && !into); box.classList.toggle("going", !!into);
		const pct = into && m.total ? Math.round(m.sent / m.total * 100) : 0, e = $("#smxsay");
		const on = trial && s && a[0] === "rom" && a[1] === trial.i && trial.name && (!m || m.state === "done");
		say(e, into ? `Going in ${pct} %` : on ? `Trying on track ${trial.t + 1}: ${trial.name}` : m ? (m.state === "done" ? [`In slot ${two(a[1] + 1)}${s ? ": " + romName(a[1] + 1).trim() : ""}.`] : [m.state === "cancelled" ? "Stopped:" : "Not loaded:", m.text]).concat(m.notes || []).join(" ") : s ? (p != null ? `As track ${p + 1} plays it${y.END < y.STRT ? ", backwards" : ""}` : ownOf(a) ? "Not in the kit yet: put it on a track" : "On no track yet") : ""); e.title = m && !into ? e.textContent : "";
		put($("#smxplay"), into ? `<button type="button" class="aud" data-smpstop="1" aria-pressed="true" title="Stop: what was in the slot stays">${audFace(true)}</button>` : a[0] === "ram" && !s && p != null ? `<button type="button" class="aud" data-smxram="${p}" title="Play what RAM ${a[1] + 1} holds, as track ${p + 1} plays it">${audFace(false)}</button>` : audBtn(a, p));
		put($("#smxhow"), !into && b && a[0] === "rom" && smpBank() ? `<button type="button" class="aud" data-smxload="1">Load a file</button><button type="button" class="aud" data-smxrec="1">Record</button>` : "");
	}
	const ta = (u, a) => clamp(Math.round((law(a) === 2 ? Math.sqrt(u) : u) * 127)), au = (v, a) => (v / 127) ** law(a);
	/* the sample as its track plays it: where it starts and ends, for how long it holds and how it fades (u: 0..1 of the sample) */
	function shape(a) {
		const s = held(a), p = player(a); if (!s) return null;
		const y = p == null ? own(a) : V.tracks[p].syn; if (y.STRT == null) return null;
		const A = au(y.STRT, a), B = au(y.END, a), R = B < A ? -1 : 1, step = 2 ** ((y.PTCH - 64) / 32) * s.rate / 44100, hold = holdFor(y.HOLD, a), dec = decayFor(y.DEC), end = Math.abs(B - A) * s.length / step;	/* in samples of 44.1 kHz */
		const time = u => (u - A) * R * s.length / step, put = t => A + R * t * step / s.length, level = t => t <= hold ? 1 : Math.exp(-(t - hold) / dec);
		return { s, p, y, A, B, R, step, hold, dec, end, time, put, level };
	}
	const TOP = () => 36, FOOT = 16;
	const ed = {
		to: () => { const p = player(at()); return p == null ? { g: "own" } : { t: p, g: "syn" }; },
		draw(g, W, H, c) {
			const a = at(), s = held(a), m = msgFor(a), into = m && m.state === "sending", b = blank(a), dark = !s && !into, ink = dark ? cssv("--keytext") : cssv("--ink"), top = TOP(H), mid = (top + H - FOOT) / 2, half = (H - FOOT - top) / 2;
			g.save(); g.globalAlpha = dark ? .07 : .13; g.strokeStyle = ink; g.lineWidth = .7; g.beginPath(); for (let i = 1; i < 16; i++) { const x = Math.round(i * W / 16) + .5; g.moveTo(x, 0); g.lineTo(x, H); } for (let i = 1; i < 4; i++) { const y = Math.round(i * H / 4) + .5; g.moveTo(0, y); g.lineTo(W, y); } g.stroke(); g.restore();
			g.fillStyle = ink; g.textBaseline = "alphabetic";
			if (into) { const u = m.total ? m.sent / m.total : 0, w = going && going.slot === a[1] ? going.peaks : null; if (w) bars(g, W, mid, half, w, 1, x => x <= u ? 1 : .2, ink); else { g.globalAlpha = .2; g.fillRect(12, mid - 5, W - 24, 10); g.globalAlpha = 1; g.fillRect(12, mid - 5, (W - 24) * u, 10); } return; }
			if (!s) { if (!b) return; g.textAlign = "center"; const how = a[0] === "rom" && smpBank(); g.font = "16px Silkscreen, monospace"; g.fillText(b[0].toUpperCase(), W / 2, H / 2 + (how ? -18 : -2)); g.font = "10px Silkscreen, monospace"; g.globalAlpha = .85; g.fillText(fit(g, b[1].toUpperCase(), W - 24), W / 2, H / 2 + (how ? 1 : 17)); g.globalAlpha = 1; g.textAlign = "left"; return; }
			const k = shape(a), d = waveOf(a, s, Math.round(W / WAVE_CSS_PX)), n = Math.max(8, Math.round(W / WAVE_CSS_PX)), col = d ? waveColumns(d.peaks, d.scale, n) : waveColumns(s.peaks, 127, n);
			if (!k) { bars(g, W, mid, half, col, 1, () => 1, ink); return; }
			const lo = Math.min(k.A, k.B), hi = Math.max(k.A, k.B); bars(g, W, mid, half, col, 1, () => .2, ink); bars(g, W, mid, half, col, u => u < lo || u > hi ? 0 : k.level(k.time(u)), () => 1, ink);
			/* a RAM take: where each chop starts, with its step */
			const ch = a[0] === "ram" && V.locks.get(lk(k.p, "STRT")); if (ch) { const on = new Map(); [...ch.entries()].sort((x, y) => x[0] - y[0]).forEach(([st, v]) => { if (V.tracks[k.p].trigs[st]) on.set(v, [...(on.get(v) || []), st + 1]); }); g.font = "10px Silkscreen, monospace"; g.strokeStyle = ink; g.lineWidth = 1; on.forEach((st, v) => { const x = Math.round(v / 127 * W) + .5; g.beginPath(); g.moveTo(x, top); g.lineTo(x, H - FOOT); g.stroke(); g.fillText(st.join(" "), x + 4, H - 4); }); }
			/* full until the hold ends, then the decay */
			const Y = l => mid - half * l; g.strokeStyle = ink; g.lineWidth = 1.5; g.beginPath(); for (let q = 0; q <= 240; q++) { const u = k.A + (k.B - k.A) * q / 240, y = Y(k.level(k.time(u))); q ? g.lineTo(u * W, y) : g.moveTo(u * W, y); } g.stroke();
			for (const u of [k.A, k.B]) { g.beginPath(); g.moveTo(u * W, top); g.lineTo(u * W, H - 9); g.stroke(); }
		},
		handles(W, H) {
			const a = at(), k = shape(a); if (!k || (msgFor(a) || {}).state === "sending") return [];
			const top = TOP(H), mid = (top + H - FOOT) / 2, half = (H - FOOT - top) / 2, X = u => clamp(u * W, 8, W - 8), th = Math.min(k.hold, k.end), td = Math.min(th + k.dec, k.end);
			const t = x => Math.max(0, k.time(clamp(x / W, 0, 1))), near = x => t(x) >= k.end * .995;
			const l = [{ k: "STRT", x: X(k.A), y: H - 9, drag: x => ({ STRT: ta(clamp(x / W, 0, 1), a) }) }, { k: "END", x: X(k.B), y: H - 9, drag: x => ({ END: ta(clamp(x / W, 0, 1), a) }) },
				{ k: "HOLD", x: X(k.put(th)), y: mid - half, drag: x => ({ HOLD: near(x) ? 127 : clamp(Math.round(t(x) * law(a) / 1322), 0, 126) }) }];
			if (k.hold < k.end) l.push({ k: "DEC", x: X(k.put(td)), y: mid - half * k.level(td), drag: x => ({ DEC: near(x) ? 127 : decayValue(t(x) - k.hold) }) });
			return l;
		},
		/* as on the KIT page; the one in hand, or whose box the mouse is on, is solid and says its name and value */
		dots(g, W, H, c) {
			const held = Held.as("editor"), act = held && held.c === c ? held.k : hot;
			for (const q of ed.handles(W, H).reverse()) {
				const on = q.k === act; g.beginPath(); g.arc(q.x, q.y, 5.5, 0, 7); g.fillStyle = cssv(on ? "--ink" : "--lcd"); g.fill(); g.lineWidth = 2.5; g.strokeStyle = cssv("--ink"); g.stroke(); if (!on) continue;
				const t = `${WORD[q.k][0].toUpperCase()} ${shape(at()).y[q.k]}`; g.font = "10px Silkscreen, monospace"; const w = g.measureText(t).width + 8, x = q.x + 10 + w > W ? q.x - 10 - w : q.x + 10, y = Math.min(H - 15, Math.max(1, q.y - 7)); g.fillStyle = cssv("--ink"); g.fillRect(x, y, w, 14); g.fillStyle = cssv("--lcd"); g.fillText(t, x + 4, y + 10);
			}
		}
	};
	function fit(g, t, w) { if (g.measureText(t).width <= w) return t; while (t.length > 4 && g.measureText(t + "…").width > w) t = t.slice(0, -1); return t + "…"; }
	/* a wave as solid blocks: col holds n pairs of low and high, -1..1 */
	function bars(g, W, mid, half, col, gain, alpha, ink) {
		const dpr = devicePixelRatio || 1, n = col.length / 2, snap = v => Math.round(v * dpr) / dpr; g.fillStyle = ink;
		for (let i = 0; i < n; i++) { const u = (i + .5) / n, k = typeof gain === "function" ? gain(u) : gain; if (k <= 0) continue; const x0 = snap(i * W / n), y0 = snap(mid - col[2 * i + 1] * half * k), y1 = snap(mid - col[2 * i] * half * k); g.globalAlpha = alpha(u); g.fillRect(x0, y0, snap((i + 1) * W / n) - x0, Math.max(1 / dpr, y1 - y0)); }
		g.globalAlpha = 1;
	}
	function setHot(k) { if (k === hot || Held.as("editor")) return; hot = k; for (const e of $$("#smxvals .pc")) e.classList.toggle("hot", e.dataset.n === k); redraw(); }

	/* ---- its eight values ---- */
	const box = (n, t, unit, dim) => `<div class="pc${dim ? " idle" : ""}" ${dim ? `aria-disabled="true"` : `role="slider" tabindex="0" aria-valuemin="0" aria-valuemax="127" ${t == null ? `data-g="own"` : `data-g="syn" data-t="${t}"`}`} data-n="${n}" aria-label="${WORD[n][0]}" title="${esc(dim || WORD[n][0] + ": " + WORD[n][1])}"><span>${WORD[n][2] && $(".smx").classList.contains("tight") ? WORD[n][2] : WORD[n][0]}</span>${unit && !dim ? `<i class="pu" data-unit="${unit}"></i>` : ""}<b>${dim ? START[n] ?? "—" : ""}</b></div>`;
	function values() {
		const a = at(), p = player(a); put($("#smxvals"), PAIRS.map(n => box(n, p, "", p == null && !held(a) ? (a[0] === "ram" ? "Nothing is recorded" : "The slot is empty") : "")).join(""));
		if (p != null || held(a)) for (const e of $$("#smxvals .pc")) { e.title = `${WORD[e.dataset.n][0]}: ${WORD[e.dataset.n][1]}. ${p == null ? "It stays with the slot; a track takes it when you put the sample on one" : "Track " + (p + 1)}`; e.classList.toggle("hot", e.dataset.n === hot); }
	}

	/* ---- the 48 slots and the four recorders ---- */
	function tiles() {
		const t = $("#smxtiles"), r = $("#smxrams");
		if (!t.children.length) { t.innerHTML = Array.from({ length: 48 }, (_, i) => `<button type="button" class="tile" data-smxslot="ROM${i + 1}"><span class="no"><span>${two(i + 1)}</span><i></i></span><canvas class="tw" data-bank="rom" data-k="${i + 1}" aria-hidden="true"></canvas><b></b></button>`).join(""); r.innerHTML = [1, 2, 3, 4].map(n => `<button type="button" class="tile ram" data-smxslot="RAM${n}"><i class="lp"></i><b>RAM ${n}</b><canvas class="tw" data-bank="ram" data-k="${n}" aria-hidden="true"></canvas><small></small></button>`).join(""); }
		const b = smpBank();
		[...t.children].forEach((e, i) => {
			const a = ["rom", i], s = rom(i), p = tracksOf(a), on = S.smpSlot === "ROM" + (i + 1), none = !!b && !full(s), m = msgFor(a), into = m && m.state === "sending", n = romName(i + 1).trim(); mark(e, on, none && !into, p.length > 0); say(e.querySelector("b"), n);
			let l = e.querySelector(".ld"); if (into) { if (!l) { l = document.createElement("i"); l.className = "ld"; e.appendChild(l); } l.style.width = (m.total ? m.sent / m.total * 100 : 0) + "%"; } else if (l) l.remove();
			const kits = none ? [] : kitsOf(i); e.title = none ? `${two(i + 1)}: empty` : `${two(i + 1)}${n ? " " + n : ""}: ${[full(s) && smpTime(s), p.length && `on track ${p.map(x => x + 1).join(", ")}`, kits.length && `also in ${kitsSay(kits)}`].filter(Boolean).join(", ") || "a sample"}`;
		});
		[...r.children].forEach((e, i) => { const st = slotState(i + 1), q = recTrack(i + 1), p = tracksOf(["ram", i]); mark(e, S.smpSlot === "RAM" + (i + 1), q < 0, p.length > 0); e.classList.toggle("live", st === "live" || st === "cap"); say(e.querySelector("small"), { none: "not in kit", live: "live", frozen: "kept", cap: S.capture[i + 1] === "armed" ? "next loop" : "records" }[st]); e.title = q < 0 ? `RAM ${i + 1}: records the machine itself. Not in this kit yet` : `RAM ${i + 1}: track ${q + 1} records${p.length ? `, track ${p.map(x => x + 1).join(", ")} plays` : ""}`; });
	}
	function mark(e, on, empty, kit) { e.classList.toggle("on", on); e.setAttribute("aria-pressed", on); e.classList.toggle("empty", empty); e.classList.toggle("kit", kit); }
	/* a tile's wave, drawn again only when it is another one (mdDeskEditors.js redraw) */
	function tile(c) {
		const s = smpSlotOf(c.dataset.bank, +c.dataset.k - 1), e = c.closest(".tile"); if (!e) return; const on = e.classList.contains("on"), kit = e.classList.contains("kit"), ok = full(s), ink = cssv(on ? "--ink" : "--lcd"), half = on || kit ? 1 : .5;
		sketch(c, ok ? s.peaks : null, 127, [ink, half, ok ? s.length : 0, ok ? s.peaks[s.peaks.length >> 1] + ":" + s.peaks[3] : ""].join(), ink, half, 2);
	}
	function sketch(c, peaks, scale, sig, ink, alpha, px) {
		const dpr = devicePixelRatio || 1, W = c.clientWidth, H = c.clientHeight; if (!W || !H) return; sig = [W, H, dpr, sig].join(); if (c._sig === sig) return; c._sig = sig;
		c.width = Math.round(W * dpr); c.height = Math.round(H * dpr); if (!peaks) return;
		const g = c.getContext("2d"), n = Math.max(8, Math.round(W / px)), col = waveColumns(peaks, scale, n); g.fillStyle = ink; g.globalAlpha = alpha;
		for (let i = 0; i < n; i++) { const y = Math.max(.5 * dpr, Math.max(Math.abs(col[2 * i]), Math.abs(col[2 * i + 1])) * (c.height / 2 - dpr)), x = Math.round(i * c.width / n); g.fillRect(x, Math.round(c.height / 2 - y), Math.round((i + 1) * c.width / n) - x, Math.max(1, Math.round(2 * y))); }
	}
	function memory() {
		const b = smpBank(), bar = $("#smxmem .mbar"); say($("#smxcount"), b ? `${b.rom.filter(x => !x.empty).length} of 48` : ""); say($("#smxfree"), b ? `${(Math.max(0, b.capacity - b.used - KEPT) / 44100).toFixed(1)} of ${(b.capacity / 44100).toFixed(1)} s free` : smpWhy());
		if (!b) { bar.hidden = true; return; } bar.hidden = false;
		const t = tab !== "ram" && sound(cur), i = isRam() ? firstEmpty() : at()[1], want = t && slotOf(t) < 0 ? t.to - t.from : 0, over = want > 0 && i >= 0 && room(i) < want, pc = n => Math.max(0, Math.min(100, n / b.capacity * 100)) + "%";
		bar.querySelector(".use").style.width = pc(b.used); bar.querySelector(".ramroom").style.width = pc(KEPT); const w = bar.querySelector(".want"); w.style.left = pc(b.used); w.style.width = want ? pc(Math.min(want, b.capacity - b.used)) : "0"; bar.classList.toggle("over", over);
		$("#smxmem").title = `Sample memory: the slots hold ${(b.used / 44100).toFixed(1)} s, 4 s are kept for the RAM recorders.${want ? ` The striped part is what ${t.name} would take.` : ""}`;
	}

	/* ===== the right side ===== */
	function side() {
		for (const b of $$("#smxside [data-smxtab]")) { const on = b.dataset.smxtab === tab; b.setAttribute("aria-selected", on); b.setAttribute("aria-pressed", on); }
		$("#p-lib").hidden = tab !== "lib"; $("#p-rec").hidden = tab !== "rec"; $("#p-ram").hidden = tab !== "ram"; $("#smxfoot").hidden = tab === "ram";
		recorder(); ramPanel(); lists(); foot();
	}
	/* ---- the sounds ---- */
	const sound = id => id ? Lib.get(id) : null, shown = () => tab === "rec" ? Lib.search({ from: "rec" }) : Lib.search({ from, kind, words });
	/* the slot that holds a sound: known by its four letters and its length, so that it is found again after a visit too */
	const slotOf = s => { const b = smpBank(), n = s.to - s.from, c = Lib.code(s); return b ? b.rom.findIndex((r, i) => full(r) && Math.abs(r.length - n) <= 1 && (i === s.slot || romName(i + 1).trim() === c)) : -1; };
	const line = w => Lib.heights(w).map((v, i) => { const h = Math.max(.4, v * 8.4); return `M${(i * 46 / 32).toFixed(1)} ${(9 - h).toFixed(1)}h1v${(2 * h).toFixed(1)}h-1z`; }).join("");
	/* only the lines in sight are drawn */
	function lists() {
		const rec = tab === "rec", el = $(rec ? "#smxtakes" : "#smxlist"); if (tab === "ram" || !el || !el.clientHeight) return;
		const l = shown(), rows = []; let g = ""; for (const s of l) { if (s.folder !== g) rows.push({ h: g = s.folder }); rows.push({ s }); }
		const pad = el.querySelector(".pad"); pad.style.height = rows.length * ROW + "px";
		if (!rec) { say($("#smxfound"), String(l.length)); for (const b of $$("#p-lib [data-smxfrom]")) b.setAttribute("aria-pressed", b.dataset.smxfrom === from); for (const b of $$("#p-lib [data-smxkind]")) b.setAttribute("aria-pressed", b.dataset.smxkind === kind); }
		const a = Math.max(0, Math.floor(el.scrollTop / ROW) - 3), z = Math.min(rows.length, a + Math.ceil(el.clientHeight / ROW) + 7); let h = "";
		for (let i = a; i < z; i++) {
			const r = rows[i], y = `top:${i * ROW}px`; if (r.h != null) { h += `<div class="grp" style="${y}"><span>${esc(r.h)}</span></div>`; continue; } const s = r.s, sl = slotOf(s);
			h += `<div class="lr" role="option" data-smxsound="${esc(s.id)}" aria-selected="${s.id === cur}" style="${y}"><span class="kic">${kindIcon(s.kind)}</span><b>${esc(s.name)}</b><em${sl >= 0 ? ` title="In slot ${two(sl + 1)}">${two(sl + 1)}` : ">"}</em><svg class="wv" viewBox="0 0 46 18" preserveAspectRatio="none" aria-hidden="true"><path d="${line(s.wave)}"/></svg><small>${((s.to - s.from) / s.rate).toFixed(2)}</small><button type="button" class="star" data-smxstar="${esc(s.id)}" aria-pressed="${s.fav}" aria-label="Favourite" title="Favourite" tabindex="-1">${icon("star")}</button></div>`;
		}
		put(pad, h);
		let n = el.querySelector(".nolist"); const what = kind && !rec && Lib.search({ from, words }).length ? Lib.KINDS.find(k => k[0] === kind)[1].toLowerCase() : "", none = l.length ? "" : rec ? "Your recordings are kept here." : what ? `No ${what} in here.` : words ? "No sound has this name." : from === "file" ? "Drop sounds or a folder here." : from === "fav" ? "A star in the list makes a favourite." : from === "rec" ? "Your recordings are kept here." : "Nothing here yet.";
		if (none) { if (!n) { n = document.createElement("div"); n.className = "nolist"; el.appendChild(n); } put(n, esc(none) + (what ? `<button type="button" class="k" data-smxkind="">Show all kinds</button>` : "")); } else if (n) n.remove();
	}
	/* a sound is chosen and heard. Its samples may be on their way first: the next click tries again when they don't come */
	/* may: with In the beat on it goes onto the track */
	async function pick(id, hear = true, may) { cur = id; quiet(); lists(); const s = sound(id); foot(); memory(); if (s && may && beat && tab !== "ram") { tryIt(s); return; } if (!s || !await ready(s) || cur !== id || tab === "ram") return; if (hear) playSound(); else foot(); }
	async function ready(s, slot) {
		if (Lib.here(s)) return true; const e = slot != null && $(`#smxtiles [data-smxslot="ROM${slot + 1}"]`); waiting = s.id; if (e) e.classList.add("coming"); foot();
		try { await Lib.pcm(s); return true; } catch (_) { toast(s.pack ? "This sound can't be loaded. Check the connection." : "This sound is gone from the browser's store."); return false; } finally { if (waiting === s.id) waiting = ""; if (e) e.classList.remove("coming"); foot(); }
	}
	function walk(d) {
		const l = shown(), i = l.findIndex(s => s.id === cur), s = l[i < 0 ? 0 : clamp(i + d, 0, l.length - 1)]; if (!s) return;
		const el = $(tab === "rec" ? "#smxtakes" : "#smxlist"); let n = 0, g = ""; for (const x of l) { if (x.folder !== g) { g = x.folder; n++; } if (x === s) break; n++; } const y = n * ROW;
		if (y < el.scrollTop + ROW) el.scrollTop = Math.max(0, y - ROW); else if (y + ROW > el.scrollTop + el.clientHeight) el.scrollTop = y + ROW - el.clientHeight; if (s.id !== cur) pick(s.id, true, true);
	}
	/* what SampleMic plays and sends: a recording as loud as it can be, any other sound as it is */
	const take = s => ({ pcm: Lib.here(s), from: s.from, to: s.to, rate: s.rate, plain: s.src !== "rec" });
	function playSound() {
		const s = sound(cur); if (!s) return; if (!Lib.here(s)) { pick(cur); return; } quiet();
		if (Aud) { if (Aud.t == null) cmd("auditionStop", {}); Aud = null; syncAud(); }
		const len = SampleMic.hear(take(s), () => { ear = null; foot(); }); ear = { id: s.id, t0: performance.now(), len }; foot(); if (!earRaf) earRaf = requestAnimationFrame(earTick);
	}
	function quiet() { if (ear) { SampleMic.hush(); ear = null; } }
	function earTick() { earRaf = 0; if (!ear) { preview(); return; } preview(); earRaf = requestAnimationFrame(earTick); }

	/* ---- their foot: the sound you hear, and where it goes ---- */
	function foot() {
		if (tab === "ram" || !$("#smxfoot")) return; const s = sound(cur), rec = SampleMic.state.state === "on", busy = SampleMic.state.state !== "" || sending() || (s && waiting === s.id), i = isRam() ? firstEmpty() : at()[1], t = S.sel, sl = s ? slotOf(s) : -1, same = sl >= 0 && sl === i;
		put($("#smxpvplay"), !s || rec ? "" : `<button type="button" class="aud" data-smxhear="1" aria-pressed="${!!ear}" title="${ear ? "Stop" : "Play the sound"}">${audFace(!!ear)}</button>`);
		const inBeat = `<button type="button" class="k" id="smxbeat" aria-pressed="${beat}" title="In the beat: each sound you click goes on track ${t + 1} at once, as a trial, and the beat plays it"><i class="lp"></i>In the beat</button>`;
		put($("#smxgoes"), inBeat + (trial ? key("smxback", `${icon("back")}Put back`, "", `${trying ? "disabled" : ""} title="Put back: ${esc(trial.was)} (Esc)"`) + key("smxkeepit", `${icon("ok")}Keep`, "cream", `${trying ? "disabled" : ""} title="Keep it on track ${trial.t + 1} (Enter)"`) : key("smxtoslot", `${icon("to")}Slot ${two(i + 1)}`, "", `${!s || busy || i < 0 || same ? "disabled" : ""} title="${!s ? "Choose a sound first" : same ? `It is in slot ${two(i + 1)}` : `Into slot ${two(i + 1)}${i >= 0 && full(rom(i)) ? `: replaces ${esc(romName(i + 1).trim() || "its sample")}` : ""} (Shift+Enter)`}"`)
			+ key("smxtotrack", `${icon("to")}Track ${t + 1}`, "cream", `${!s || busy ? "disabled" : ""} title="${sl >= 0 ? `Track ${t + 1} plays it` : `Into the first empty slot, and track ${t + 1} plays it`} (Enter)"`))
			+ key("smxsoundmore", icon("down"), "ic", `aria-haspopup="menu" aria-label="This sound" title="This sound: name, kind, favourite, export, remove" ${s && !rec ? "" : "disabled"}`));
		preview(); syncAud();
	}
	let wide = { id: "", col: null };
	function preview() {
		const c = $("#smxpv"); if (!c || !c.clientWidth || tab === "ram") return; const m = SampleMic.state, rec = m.state === "on", s = rec ? null : sound(cur), dpr = devicePixelRatio || 1, W = c.clientWidth, H = c.clientHeight, g = c.getContext("2d");
		c.width = Math.round(W * dpr); c.height = Math.round(H * dpr); g.setTransform(dpr, 0, 0, dpr, 0, 0); c.parentElement.classList.toggle("lit", rec); const mid = (20 + H) / 2, half = (H - 20) / 2 - 3, lcd = cssv("--lcd");
		if (rec) { say($("#smxpvsay"), "Recording"); bars(g, W, mid, half, soFar(m, Math.round(W / 3)), 1, () => 1, cssv("--ink")); return; }
		if (!s) { say($("#smxpvsay"), ""); g.fillStyle = cssv("--keydim"); g.font = "10px Silkscreen, monospace"; g.textAlign = "center"; g.fillText(tab === "rec" ? "PRESS RECORD" : "CLICK A SOUND TO HEAR IT", W / 2, H / 2 + 4); return; }
		const x = Lib.here(s), u0 = s.from / s.len, u1 = s.to / s.len; say($("#smxpvsay"), `${s.name}  ${x ? ((s.to - s.from) / s.rate).toFixed(2) + " s" : waiting === s.id ? "loading" : "not loaded"}`);
		if (!x) { bars(g, W, mid, half, Lib.heights(s.wave).flatMap(v => [-v, v]), 1, () => .5, lcd); return; }
		if (wide.id !== s.id) wide = { id: s.id, col: columns(x, 512) };
		bars(g, W, mid, half, waveColumns(wide.col, 1, Math.round(W / 2)), 1, u => u >= u0 && u <= u1 ? 1 : .3, lcd);
		g.fillStyle = cssv("--keytext"); for (const [u, l] of [[u0, 1], [u1, 0]]) { const q = Math.max(1, Math.min(W - 1, u * W)); g.fillRect(q - .75, 20, 1.5, H - 20); g.fillRect(l ? q : q - 6, H - 10, 6, 10); }
		if (ear) { const q = (u0 + (u1 - u0) * Math.min(1, (performance.now() - ear.t0) / 1000 / ear.len)) * W; g.fillRect(q - .5, 20, 1.5, H - 20); }
	}
	/* what has been recorded so far, n columns */
	let heardN = 0, heardPart = 0, heardLow = [], heardTop = .02;
	function soFar(m, n) {
		const W = 441 * 2; if (heardPart > m.parts.length) { heardPart = 0; heardLow = []; heardTop = .02; heardN = 0; }
		for (; heardPart < m.parts.length; heardPart++) for (const v of m.parts[heardPart]) { const i = Math.floor(heardN++ / W), c = heardLow[i] || (heardLow[i] = [0, 0]); if (v < c[0]) c[0] = v; if (v > c[1]) c[1] = v; heardTop = Math.max(heardTop, Math.abs(v)); }
		const out = new Float32Array(n * 2), k = heardLow.length; if (k) for (let i = 0; i < n; i++) { let lo = 0, hi = 0; for (let j = Math.floor(i * k / n), e = Math.max(j + 1, Math.floor((i + 1) * k / n)); j < e; j++) { lo = Math.min(lo, heardLow[j][0]); hi = Math.max(hi, heardLow[j][1]); } out[2 * i] = lo / heardTop; out[2 * i + 1] = hi / heardTop; }
		return out;
	}

	/* ---- RECORD ---- */
	function recorder() {
		if (tab !== "rec") return; const m = SampleMic.state, on = m.state === "on", el = $("#smxrec");
		if (!el.children.length) el.innerHTML = `<button type="button" class="k recin" id="smxin" aria-haspopup="menu" title="Where it listens: the microphone or a sound input">${icon("mic")}<span></span>${icon("down")}</button><div class="lev" aria-hidden="true"><i></i></div><div class="recgo"><button type="button" class="k" id="smxgo"><i class="dot"></i><span></span></button><div class="tim"><span></span><small>of ${SampleMic.MOST} s</small></div></div><p class="recsay" role="status"></p>`;
		say(el.querySelector(".recin span"), (m.inputs.find(d => d.deviceId === m.input) || {}).label || "The browser's sound input"); $("#smxin").disabled = m.state !== "";
		el.querySelector(".lev i").style.width = on ? clamp(1 + 20 * Math.log10(Math.max(m.level, 1e-3)) / 60, 0, 1) * 100 + "%" : "0";
		const go = $("#smxgo"); go.classList.toggle("going", on); say(go.querySelector("span"), on ? "Stop" : m.state === "ask" ? "Waiting" : "Record"); go.disabled = m.state === "busy"; go.title = on ? "Stop: the take is listed below" : "Record from the microphone or a sound input";
		say(el.querySelector(".tim span"), (on ? m.time : 0).toFixed(1)); const p = el.querySelector(".recsay"); p.classList.toggle("bad", !!m.bad); say(p, m.bad || (m.state === "ask" ? "Allow the microphone in the browser." : on ? "Recording. The beat is stopped." : "Silence before and after is left out. A beat that plays is stopped."));
	}
	const columns = (x, n) => { const o = new Float32Array(n * 2); let top = .01; for (let i = 0; i < n; i++) { let lo = 0, hi = 0; for (let j = Math.floor(i * x.length / n), e = Math.max(j + 1, Math.floor((i + 1) * x.length / n)); j < e; j++) { const v = x[j] || 0; if (v < lo) lo = v; if (v > hi) hi = v; } o[2 * i] = lo; o[2 * i + 1] = hi; top = Math.max(top, -lo, hi); } for (let i = 0; i < o.length; i++) o[i] /= top; return o; };
	/* a recording is kept as loud as it can be, so that a quiet one loses nothing in 16 bits */
	async function took(t) {
		let top = 1e-5; for (const v of t.pcm) top = Math.max(top, Math.abs(v)); const g = Math.min(.95 / top, 50), n = Lib.all().reduce((m, s) => Math.max(m, s.src === "rec" && +(/^Take (\d+)$/.exec(s.name) || [])[1] || 0), 0);
		const { s } = await Lib.add({ src: "rec", name: "Take " + (n + 1), folder: "Recorded", from: t.from, to: t.to }, t.pcm.map(v => v * g)); if (s.loose) toast("This browser keeps no sounds: the recording is gone when the page is closed.");
		if (S.ws === "sampler" && tab !== "ram") pick(s.id, !V.playing); else cur = s.id;
	}

	/* ---- RAM: the machine records itself ---- */
	function ramPanel() {
		if (tab !== "ram" || !$("#p-ram")) return; const n = +(isRam() ? S.smpSlot : lastRam).slice(3), r = recTrack(n), a = ["ram", n - 1], p = player(a), set = r < 0, st = slotState(n), [T1, T2] = set ? setupTracks() : [r, p], nm = t => { const s = machineFacts(V.tracks[t].m, Cat).slot; return s && s[0] === "rom" ? `${two(s[1] + 1)} ${romName(s[1] + 1).trim()}` : V.tracks[t].m; };
		const trk = (w, t, what) => set ? `<div class="strk"><button type="button" data-setupt="${w}" data-d="-1" aria-label="Previous track">‹</button><span>Track ${t + 1}<small>${esc(nm(t))} → ${what}</small></span><button type="button" data-setupt="${w}" data-d="1" aria-label="Next track">›</button></div>` : `<div class="strk still"><span>${t == null ? "No track" : "Track " + (t + 1)}<small>${what}</small></span></div>`;
		const k = (label, attrs, on, tip, dis) => `<button type="button" class="k" ${attrs} aria-pressed="${!!on}" ${dis ? "disabled" : ""} title="${esc(tip)}"><i class="lp"></i>${label}</button>`;
		const pg = Math.min(S.page, pages16() - 1), pages = `<span class="pgs" role="group" aria-label="Steps shown">${[0, 1, 2, 3].map(q => `<button type="button" class="pl" data-plp="${q}" aria-pressed="${q === pg}" ${q < pages16() ? "" : "disabled"} title="${q < pages16() ? `Steps ${q * 16 + 1} to ${q * 16 + 16} ([ and ])` : `Steps ${q * 16 + 1} to ${q * 16 + 16}: the pattern has ${V.len}`}">${q + 1}</button>`).join("")}</span>`;
		const steps = (id, d, t, what) => `<div class="steps" id="${id}" ${t != null && !set ? `data-${id === "recon" ? "r" : "p"}="${t}"` : ""}>${[0, 1, 2, 3].map(g => `<div>${[0, 1, 2, 3].map(c => { const s = pg * 16 + g * 4 + c, on = t != null && !set && V.tracks[t].trigs[s]; return `<button type="button" class="st2${on ? " on" : ""}${s >= V.length ? " past" : ""}" data-${d}="${s}" aria-pressed="${!!on}" aria-label="${what} step ${s + 1}" ${set || t == null ? "disabled" : ""}>${d === "cp" && on ? chopInner(t, s) : ""}</button>`; }).join("")}</div>`).join("")}</div>`;
		const src = set ? "main" : sourceOf(r), mix = !set && samplesMix(r) && V.tracks[r].rt.VOL !== 0, rtr = V.tracks[T1].trigs.slice(0, V.len).filter(Boolean).length, choice = rtr > 1 || (rtr === 1 && !V.tracks[T1].trigs[0]), take = held(a), none = take ? "" : smpWhy(a) || `RAM ${n} holds no recording.`;
		const html = `<div class="sec"><h3>RAM ${n} records the machine itself</h3><div class="sflow">${trk("r", T1, "records")}${icon("arrow")}${trk("p", T2, "plays")}</div>${set
			? `<div class="srow">${k("Keep its trigs", 'data-smponce="0"', choice && !S.smpOnce, choice ? "The recorder's track keeps its trigs and records on each" : "The track has no trigs to keep: one goes on step 1", !choice)}${k("Once a loop", 'data-smponce="1"', !!S.smpOnce || !choice, "One trig on step 1: it records once a loop", !choice)}</div><div class="srow"><button type="button" class="k cream" data-setupgo="${n}" title="Both tracks change their machine and keep their effects. One Undo takes it back">Set up RAM ${n}</button></div>`
			: `<div class="srow w3">${k("Live", 'data-slotmode="live"', st === "live", "Live: records again on every loop")}${k("Freeze", 'data-slotmode="frozen"', st === "frozen", "Freeze: keeps this recording")}${k("Next loop", `data-capture="${n}"`, st === "cap", "Records one whole loop, then keeps it")}</div><div class="srow"><button type="button" class="k" data-smxkeep="${n - 1}" ${none || sending() ? "disabled" : ""} title="${esc(none || "Into the library and the first empty slot. For another slot, drag the RAM key onto it")}">${icon("ok")}Keep as a sample</button></div>`}</div>
<div class="sec"><h3>Source</h3><div class="srow">${SOURCES.map(([id, l]) => `<button type="button" class="k${id === "main" && mix ? " recmix" : ""}" data-recsrc="${id}" data-t="${T1}" aria-pressed="${!set && src === id}" ${set ? "disabled" : ""} title="${esc(set ? "Set up first" : id === "main" ? mixHint(r) : "Records " + l)}">${l}</button>`).join("")}</div><div class="vals8">${RAMR.map(q => box(q, T1, q === "LEN" ? "len" : q === "RATE" ? "rateq" : "", set ? "Set up first" : "")).join("")}</div></div>
<div class="sec grow"><header><h3>Record on</h3><span class="dim">track ${T1 + 1}</span>${pages}</header>${steps("recon", "rc", T1, "Record on")}</div>
<div class="sec grow"><header><h3>Chops</h3><span class="dim" title="Drag a chop up or down: where it starts. Alt-click: backwards. Shift-click: a retrig">${T2 == null ? "no track plays it" : "track " + (T2 + 1)}</span>${pages}</header>${steps("chop", "cp", T2, "Chop")}</div>`;
		put($("#p-ram"), html); step();
	}
	/* the step that plays */
	function step() {
		const s = V.playing ? S.step : -1; for (const e of $$("#p-ram .st2.now")) if (+(e.dataset.rc ?? e.dataset.cp) !== s) e.classList.remove("now");
		if (s >= 0) for (const e of $$(`#p-ram [data-rc="${s}"],#p-ram [data-cp="${s}"]`)) e.classList.add("now");
	}

	/* ===== what is done ===== */
	function choose(id, hear, quietly) {
		S.smpSlot = id; if (id.startsWith("RAM")) { lastRam = id; tab = "ram"; } else { lastRom = id; if (tab === "ram") tab = "lib"; } if (quietly) return;
		quiet(); window.render(); if (hear) hearSlot();
	}
	function hearSlot() { const b = $("#smxplay .aud:not([data-smpstop])"); if (!b || b.disabled) return; if (b.dataset.smxram != null) ramPlay(+b.dataset.smxram); else toggleAud(b); }
	function ramPlay(t) { Bridge.send({ op: "noteOn", t, vel: 127, pitch: 0 }, { onResult: () => { } }); setTimeout(() => Bridge.send({ op: "noteOff", t, pitch: 0 }), 400); }
	function showTab(k) { if (k === "ram") { if (!isRam()) choose(lastRam); } else { tab = k; if (isRam()) { S.smpSlot = slotOfTrack(S.sel).startsWith("ROM") ? slotOfTrack(S.sel) : lastRom || "ROM1"; } if (k === "rec") SampleMic.look().then(() => recorder()); window.render(); } }
	/* go at once, or ask when another kit plays what slot i holds */
	function sure(i, what, label, go) {
		const l = full(rom(i)) ? kitsOf(i) : []; if (!l.length) { go(); return; }
		ask(`<b>${romCode(i + 1)} ${esc(romName(i + 1).trim())}</b> is also played in ${kitsSay(l)}. ${what}`, [[label, "danger", go], ["Cancel", "", () => { }]]);
	}
	const NEW = "They get the new sound too.";
	/* machine m on track t: a track that played a sample keeps its values, start and end go back to the whole one */
	function putOn(m, t) {
		const tr = V.tracks[t], f = machineFacts(tr.m, Cat), was = f.sampler ? Object.fromEntries(SMPL.map(k => [k, tr.syn[k]])) : null, to = machineFacts(m, Cat).slot, mine = to && ownOf(to); if (tr.m === m) return;
		if (was && f.slot && was.STRT != null && tracksOf(f.slot).length === 1) keepOwn(f.slot, Object.fromEntries(PAIRS.map(n => [n, was[n]])));	/* the slot it leaves keeps them */
		S.keepFx = true; Gesture.begin(); sendMachine(m, t);
		if (mine) for (const k of SMPL) sendParam(t, "syn", k, mine[k]);
		else if (was) for (const k of SMPL) { const v = k === "STRT" ? 0 : k === "END" ? 127 : was[k]; if (v != null) sendParam(t, "syn", k, v); } Gesture.end();
		toast(tr.trigs.slice(0, V.len).some(Boolean) ? `Track ${t + 1} now plays ${m}.` : `Track ${t + 1} plays ${m}. It has no steps yet: set them under Pattern.`);
	}
	function onTrack(a, t) {
		if (a[0] === "ram" && recTrack(a[1] + 1) < 0) { toast(`Set up RAM ${a[1] + 1} first, at the right.`); return; }
		StepList.together(`${name(a)} on track ${t + 1}`, () => StepList.edit(() => putOn(plays(a), t))); S.sel = seen = t; S.smpSlot = (a[0] === "rom" ? "ROM" : "RAM") + (a[1] + 1); window.render(); if (!V.playing) setTimeout(hearSlot, 60);
	}
	/* a sound of the library into slot i; then(): when it is in */
	async function soundIn(s, i, then, t) {
		if (sending()) { toast("A sample is on its way. Wait a moment."); return; } if (!await ready(s, i)) return; const n = s.to - s.from;
		if (n > room(i)) { toast(`${secs(n - room(i))} too long for the memory: make it shorter, or erase a slot.`); return; }
		sure(i, NEW, "Replace it", () => StepList.together(`${s.name} ${then ? `on track ${(t ?? S.sel) + 1}` : `into slot ${two(i + 1)}`}`, async () => { S.smpSlot = "ROM" + (i + 1); if (await send(s, i)) { if (then) await StepList.edit(then); window.render(); if (!V.playing) hearSlot(); } }));
	}
	async function send(s, i) {
		const t = take(s); quiet(); going = { slot: i, peaks: columns(t.pcm.subarray(t.from, t.to), 256) }; window.render();
		const r = await SampleMic.load(i, Lib.code(s), t); going = null; if (r.state !== "done") { toast(r.text || "The sample did not go in. Try again."); window.render(); return false; }
		s.slot = i; await until(() => full(rom(i)) && Math.abs(rom(i).length - t.to + t.from) <= 1, 3000); return true;
	}
	/* ---- In the beat: a click puts the sound on the selected track at once, as a trial. Put back (Esc), Keep (Enter), or click the next one.
	   It takes the track's own slot when no other track and no other kit plays that one, else an empty slot. All of it is one step ---- */
	async function tryIt(s) {
		if (trying || sending()) { nextTry = s.id; return; } nextTry = "";
		const t = S.sel, m = V.tracks[t].m, its = machineFacts(m, Cat).slot, mine = its && its[0] === "rom" && !kitsOf(its[1]).length && tracksOf(its).length === 1, i = trial ? trial.i : mine ? its[1] : firstEmpty();
		if (i < 0) { toast("All 48 slots are full: erase one first."); return; } trying = true; const w = trial || (trial = { t, i, kit: V.kit, was: its && its[0] === "rom" && romName(its[1] + 1).trim() || m, step: null, name: "" });
		try {
			if (!await ready(s, i)) return; const n = s.to - s.from; if (n > room(i)) { toast(`${secs(n - room(i))} too long for the memory: make it shorter, or erase a slot.`); return; }
			w.step = await StepList.together(`${s.name} on track ${t + 1}`, async () => { S.smpSlot = "ROM" + (i + 1); if (!await send(s, i)) return; w.name = s.name; if (V.tracks[t].m !== romCode(i + 1)) await StepList.edit(() => putOn(romCode(i + 1), t)); }, w.step);
		} finally { trying = false; if (!w.step) trial = null; if (S.ws === "sampler") window.render(); }
		if (nextTry && beat && trial && nextTry !== s.id) { tryIt(sound(nextTry)); return; } if (!V.playing && trial) hearSlot();
	}
	async function putBack() {
		const w = trial; if (!w || trying) return; trial = null; quiet(); if (!await StepList.drop(w.step)) return;
		S.smpSlot = slotOfTrack(w.t) || S.smpSlot; window.render(); toast(`${w.was} is back on track ${w.t + 1}.`);
	}
	async function keep() {
		const w = trial; if (!w || trying) return; trial = null; const x = SampleMic.slot(false, w.i), j = !x ? -1 : smpBank().rom.findIndex((r, i) => { if (i === w.i || !full(r) || r.length !== rom(w.i).length || r.name !== rom(w.i).name) return false; const y = SampleMic.slot(false, i); return !!y && y.pcm.every((v, n) => v === x.pcm[n]); });
		/* another slot holds it already: the track plays that one, and no second copy stays */
		if (j >= 0 && StepList.top() === w.step) { quiet(); if (await StepList.drop(w.step)) { await StepList.together(`${w.name} on track ${w.t + 1}`, () => StepList.edit(() => putOn(romCode(j + 1), w.t))); S.smpSlot = "ROM" + (j + 1); window.render(); } } else update();
		toast(`${w.name} stays on track ${w.t + 1}.`);
	}
	const until = async (f, ms) => { for (const e = Date.now() + ms; !f() && Date.now() < e;) await new Promise(ok => setTimeout(ok, 30)); return !!f(); };	/* false: it did not come */
	function toSlot(s, i) {
		if (i < 0) { toast("All 48 slots are full: choose the slot it may replace."); return; } if (slotOf(s) === i) { choose("ROM" + (i + 1), true); return; } soundIn(s, i);
	}
	function toTrack(s, t) {
		const has = slotOf(s); if (has >= 0) { onTrack(["rom", has], t); return; }
		const i = firstEmpty(); if (i < 0) { toast("All 48 slots are full: choose the slot it may replace, then press Slot."); return; }
		soundIn(s, i, () => { putOn(romCode(i + 1), t); S.sel = seen = t; }, t);
	}
	/* a slot or a RAM take onto another slot */
	function slotCopy(a, i) {
		const s = held(a); if (!s) { toast(smpWhy(a) || `${name(a)} is empty.`); return; } if (sending()) { toast("A sample is on its way. Wait a moment."); return; } if (s.length > room(i)) { toast(`${secs(s.length - room(i))} too long for the memory: erase a slot first.`); return; }
		sure(i, NEW, "Replace it", () => { if (a[0] === "ram") cmd("ramToRom", { ram: a[1], slot: i }); else cmd("sampleCopy", { bank: a[0], slot: a[1] }, undefined, undefined, r => { if (r.ok) cmd("samplePaste", { slot: i }); }); if (a[0] === "rom") { S.smpSlot = "ROM" + (i + 1); window.render(); } });
	}
	const load = i => sure(i, NEW, "Choose a file", () => chooseFiles(false, l => addFiles(l, { slot: i })));
	/* what a slot or a RAM take holds, as a sound of the library */
	async function toLibrary(a, name) {
		const x = SampleMic.slot(a[0] === "ram", a[1]); if (!x) { toast("There is nothing to keep."); return null; }
		const pcm = await SampleMic.even(Float32Array.from(x.pcm, v => v / 32768), x.rate), { s, old } = await Lib.add({ src: "rec", name, folder: "Recorded" }, pcm);
		toast(old ? `${s.name} is in the library already.` : `${s.name} is in the library${s.loose ? ", until the page is closed" : ""}.`); return s;
	}
	const takeName = n => { const k = Lib.all().reduce((m, s) => Math.max(m, +((new RegExp(`^RAM ${n} take (\\d+)$`)).exec(s.name) || [])[1] || 0), 0); return `RAM ${n} take ${k + 1}`; };
	function out1(i) { if (Aud && Aud.t == null) cmd("auditionStop", {}); cmd("sampleErase", { slot: i }); }
	function erase(i) { const n = romName(i + 1).trim(); sure(i, "Erase it there too?", "Erase", async () => { out1(i); if (await until(() => !full(rom(i)), 4000)) toast(`${n || "Slot " + two(i + 1)} is erased. Undo brings it back.`); }); }
	/* the slots that no kit plays, this one as it is now and all 64 as they are saved */
	const spare = () => smpBank() && Object.keys(Docs.kits).length >= 64 ? smpBank().rom.map((x, i) => full(x) && !tracksOf(["rom", i]).length && !kitsOf(i).length && !(Docs.kits[V.kit].tracks || []).some(t => t.machine === romCode(i + 1)) ? i : -1).filter(i => i >= 0) : [];
	function eraseSpare() {
		const l = spare(), n = l.length, s = l.reduce((k, i) => k + rom(i).length / rom(i).rate, 0);
		ask(`Erase ${n === 1 ? "the sample" : `the ${n} samples`} that no kit plays? That frees ${s.toFixed(1)} s. ${l.slice(0, 8).map(i => `<b>${two(i + 1)}</b> ${esc(romName(i + 1).trim())}`).join(", ")}${n > 8 ? ` and ${n - 8} more` : ""}.`, [["Erase", "danger", () => StepList.together(`${n} sample${n === 1 ? "" : "s"} erased`, async () => { for (const [k, i] of l.entries()) { out1(i); if (await until(() => !full(rom(i)) && !smpErasing(), 4000)) continue; StepList.name(`${k} sample${k === 1 ? "" : "s"} erased`); toast(`Only ${k} of ${n} could be erased. Try again.`); return; } toast(`${n} erased. Undo brings ${n === 1 ? "it" : "them"} back.`); })], ["Cancel", "", () => { }]]);
	}
	function eraseAll() { const n = smpBank().rom.filter(full).length; ask(`Erase all ${n} samples? Every kit that plays one goes quiet there. Undo brings them back.`, [["Erase all", "danger", () => StepList.together("all samples erased", async () => { cmd("sampleEraseAll", {}); await until(() => !smpBank().rom.some(full), 6000); })], ["Cancel", "", () => { }]]); }
	function clip(kind) { const b = $(`#smxtools [data-${kind === "copy" ? "smpcopy" : kind === "paste" ? "smxpaste" : "smxerase"}]`); if (!b) return; if (b.disabled) toast(b.title); else b.click(); }
	/* ---- the person's own files: into the library, and into slots when they were meant for one ---- */
	function chooseFiles(folder, then, one) {
		const i = document.createElement("input"); i.type = "file"; i.multiple = !one; if (folder) i.webkitdirectory = true; else i.accept = one ? ".zip" : "audio/*,.wav,.aif,.aiff,.mp3,.m4a,.flac,.ogg"; i.style.display = "none";
		i.onchange = () => { if (i.files.length) then(Lib.listed(i.files)); i.remove(); }; i.oncancel = () => i.remove(); document.body.appendChild(i); i.click();
	}
	/* to: {slot} or {track}, or nothing: only into the library */
	async function addFiles(l, to = {}) {
		if (!l.length) { toast("No sound files in there."); return; } let told = performance.now(); if (l.length > 3) toast(`Reading ${l.length} files.`);
		const r = await Lib.read(l, (n, all) => { if (performance.now() - told > 2500 && n < all) { told = performance.now(); toast(`${n} of ${all} files are in.`); if ($(".smx")) lists(); } }), n = r.sounds.length; if (!n) { toast(r.bad.length === 1 ? `${r.bad[0]} can't be read as a sound.` : "No sound could be read."); return; }
		const first = r.sounds[0], words1 = [r.added === 1 && n === 1 ? `${first.name} is in the library.` : r.added ? `${r.added} sounds are in the library.` : n === 1 ? `${first.name} was in the library already.` : "They were all in the library already.", r.bad.length && `${r.bad.length} can't be read: ${r.bad.slice(0, 3).join(", ")}${r.bad.length > 3 ? " and others" : ""}.`, r.sounds.some(s => s.cut) && "Of a long one only the first two minutes.", r.sounds.some(s => s.loose) && "This browser does not keep them: they are gone when the page is closed."].filter(Boolean).join(" ");
		if (S.ws !== "sampler") { toast(words1); return; }
		if (to.track != null) { cur = first.id; toTrack(first, to.track); return; }
		if (to.slot != null) { if (n === 1) { cur = first.id; toSlot(first, to.slot); return; } const fit = r.sounds.slice(0, 48 - to.slot), go = () => StepList.together(`${Math.min(r.sounds.length, 48 - to.slot)} sounds into the slots`, async () => { for (let i = 0; i < fit.length; i++) { const q = to.slot + i, len = fit[i].to - fit[i].from; if (len > room(q)) { toast(`The memory is full: ${i} of ${fit.length} are in.`); break; } S.smpSlot = "ROM" + (q + 1); if (!await ready(fit[i]) || !await send(fit[i], q)) break; } window.render(); }); toast(words1); ask(`Load ${fit.length} samples into ${romCode(to.slot + 1)} to ${romCode(to.slot + fit.length)}? Each replaces what its slot holds.`, [["Load", "danger", go], ["Only in the library", "", () => { }]]); return; }
		if (tab === "ram") showTab("lib"); tab = "lib"; from = first.src; kind = words = ""; $("#smxfind").value = ""; window.render(); toast(words1); pick(first.id, n === 1 && !V.playing); scrollTo(first);
	}
	function scrollTo(s) { const el = $("#smxlist"); let n = 0, g = ""; for (const x of shown()) { if (x.folder !== g) { g = x.folder; n++; } if (x === s) break; n++; } el.scrollTop = Math.max(0, (n - 2) * ROW); lists(); }
	/* something is dropped on the page (mdmmWeb.js asks first): on a track into the first empty slot, and the track plays it; on a slot or the
	   display there; on the right side, or a whole folder anywhere, only into the library. false: no sound is in it */
	function files(e) {
		if (S.ws !== "sampler" || !$(".smx")) return false; const c = Lib.collect(e.dataTransfer); if (!c) return false;
		const q = s => e.target.closest && e.target.closest(s), th = q("#rail .th[data-sel]"), tl = q("#smxtiles .tile"), to = c.many || q("#smxside") ? {} : th ? { track: +th.dataset.sel } : { slot: tl ? +tl.dataset.smxslot.slice(3) - 1 : isRam() ? firstEmpty() : at()[1] };
		if (to.slot < 0) { toast("All 48 slots are full: drop it on the slot it may replace."); return true; } c.files.then(l => addFiles(l, to), () => toast("That could not be read.")); return true;
	}
	async function saveLibrary() {
		if (!Lib.all().some(s => s.src !== "built")) { toast("Nothing to save yet: the library has no sounds of yours."); return; } toast("Writing the library.");
		try { download(await Lib.save(), `mdmm sounds ${new Date().toISOString().slice(0, 10)}.zip`); } catch (e) { toast(e && e.message || "The library could not be saved."); }
	}
	function loaded(m) {
		SampleMic.loaded(m); m.at = Date.now(); if (m.state === "sending") return;
		setTimeout(() => { if (smpLoad === m && S.ws === "sampler" && !interacting()) update(); }, 12100);
	}

	/* ---- the menus ---- */
	const menuAt = (b, l) => { const r = b.getBoundingClientRect(); DeskMenu.open(l, r.left, r.bottom + 4); };
	const out = (args) => () => cmd("sampleExport", args);
	function menus(b) {
		const a = at(), s = held(a), busy = sending(), bank = smpBank();
		if (b.dataset.smxmore != null) return menuAt(b, a[0] === "rom" ? [{ label: `Load a file into ${romCode(a[1] + 1)}…`, enabled: !busy && canDo(V, "sampleLoad"), run: () => load(a[1]) }, "-", { label: "Add to the library", enabled: !!s, run: () => toLibrary(a, romName(a[1] + 1).trim() || romCode(a[1] + 1)) }, { label: "Export WAV", enabled: !!s, run: out({ bank: "rom", slot: a[1] }) }, { label: "Export SysEx", enabled: !!s, run: out({ bank: "rom", slot: a[1], format: "syx" }) }]
			: [...(smpWhy(a) ? [{ note: smpWhy(a) }] : []), { label: "Add to the library", enabled: !!s, run: () => toLibrary(a, takeName(a[1] + 1)) }, { label: "Export WAV", enabled: !!s, run: out({ bank: "ram", slot: a[1] }) }, { label: "Export all RAM…", enabled: !smpWhy(a), run: out({ bank: "ram", all: true }) }]);
		if (b.id === "smxall") { const any = !!bank && bank.rom.some(x => !x.empty); return menuAt(b, [{ label: "Export all as WAV…", enabled: any, run: out({ bank: "rom", all: true }) }, { label: "Export all as SysEx…", enabled: any, run: out({ bank: "rom", all: true, format: "syx" }) }, "-", { label: "Erase what no kit plays…", enabled: !!spare().length && !busy && !smpErasing(), run: eraseSpare }, { label: "Erase all…", enabled: any && !busy && !smpErasing(), run: eraseAll }]); }
		if (b.id === "smxin") { const m = SampleMic.state; return menuAt(b, [["", "The browser's sound input"], ...m.inputs.map(d => [d.deviceId, d.label])].map(([v, t]) => ({ label: t, checked: v === m.input, run: () => { SampleMic.input = v; recorder(); } }))); }
		if (b.id === "smxadd") return menuAt(b, [{ label: "Add files…", run: () => chooseFiles(false, addFiles) }, { label: "Add a folder…", run: () => chooseFiles(true, addFiles) }, "-", { label: "Save a copy of the library…", run: saveLibrary }, { label: "Open a saved library…", run: () => chooseFiles(false, addFiles, true) }, "-", { note: Lib.kept ? "Your sounds stay in this browser, on this computer. They are not in the project file." : "This browser keeps nothing: your sounds are gone when the page is closed." }]);
		const s1 = sound(cur); if (!s1) return; const mine = s1.src !== "built";
		menuAt(b, [{ label: "Rename…", enabled: mine, run: () => rename(s1) }, { label: `Kind: ${Lib.KINDS.find(k => k[0] === s1.kind)[1]}…`, run: () => setTimeout(() => menuAt(b, Lib.KINDS.map(([k, n]) => ({ label: n, checked: k === s1.kind, run: () => { s1.kind = k; Lib.set(s1); update(); } }))), 0) }, { label: "Favourite", checked: s1.fav, run: () => star(s1) },
			{ label: "Whole sound", enabled: s1.from > 0 || s1.to < s1.len, run: () => { s1.from = 0; s1.to = s1.len; Lib.set(s1); foot(); memory(); } }, { label: "Export WAV", run: async () => { if (await ready(s1)) download(new Blob([SampleMic.wav(SampleMic.piece(take(s1)), s1.rate)], { type: "audio/wav" }), (s1.name.replace(/[\\/:*?"<>|]+/g, "-") || "Sound") + ".wav"); } }, "-",
			{ label: "Remove from the library…", enabled: mine, run: () => ask(`Remove <b>${esc(s1.name)}</b> from the library? A slot that holds it keeps it.`, [["Remove", "danger", () => { quiet(); Lib.remove(s1); cur = ""; update(); }], ["Cancel", "", () => { }]]) }]);
	}
	function star(s) { s.fav = !s.fav; Lib.set(s); lists(); }
	function download(blob, file) { const a = document.createElement("a"); a.href = URL.createObjectURL(blob); a.download = file; document.body.appendChild(a); a.click(); a.remove(); setTimeout(() => URL.revokeObjectURL(a.href), 60000); }
	function rename(s) {
		const f = document.createElement("input"); f.className = "pvname"; f.value = s.name; f.maxLength = 40; f.spellcheck = false; f.setAttribute("aria-label", "Name of the sound"); $("#smxfoot .pv").appendChild(f); setTimeout(() => { f.focus(); f.select(); }, 0); let over = false;
		const end = ok => { if (over) return; over = true; const v = f.value.trim(); f.remove(); if (ok && v && v !== s.name) { s.slot = slotOf(s); s.name = v; Lib.set(s); } update(); }; f.addEventListener("keydown", e => { e.stopPropagation(); if (e.key === "Enter" || e.key === "Escape") { e.preventDefault(); end(e.key === "Enter"); } }); f.addEventListener("blur", () => end(true));
	}

	/* ===== clicks, keys, drags ===== */
	let dragged = false;	/* a sound or a slot was dragged: the click that follows is not one */
	function click(e) {
		if (S.ws !== "sampler") return false; const q = s => e.target.closest(s); let b;
		if (dragged) { dragged = false; return true; }
		if ((b = q("#rail .th[data-sel]")) && !q("button")) { S.sel = +b.dataset.sel; seen = -1; window.render(); return true; }
		if (!q(".smx")) return false;
		if (q("[data-setupt],[data-setupgo],[data-smponce],[data-recsrc],[data-rc],[data-cp]")) { clickSamplerSteps(e); update(); syncControls(); return true; }
		if ((b = q("[data-smxslot]"))) { choose(b.dataset.smxslot, true); return true; }
		if (q("canvas.smxwave")) { const c = e.target; if (!nearest(c, e) && !Held.now) { if (held(at())) hearSlot(); } return true; }
		if ((b = q("[data-smxtab]"))) { showTab(b.dataset.smxtab); return true; }
		if ((b = q("[data-smxstar]"))) { star(sound(b.dataset.smxstar)); return true; }
		if ((b = q("[data-smxfrom]"))) { from = b.dataset.smxfrom; $("#smxlist").scrollTop = 0; lists(); return true; }
		if ((b = q("[data-smxkind]"))) { kind = kind === b.dataset.smxkind ? "" : b.dataset.smxkind; if (kind && Lib.all().some(s => s.pack === kind)) Lib.pack(kind).catch(() => { }); $("#smxlist").scrollTop = 0; lists(); return true; }
		if ((b = q("[data-smxsound]"))) { const s = b.dataset.smxsound; if (e.detail === 2) { const x = sound(s); if (x && !beat) toTrack(x, S.sel); return true; } if (s === cur && ear) { quiet(); foot(); } else pick(s, true, true); b.closest(".list")?.focus({ preventScroll: true }); return true; }
		if (q("[data-smxload]")) { load(at()[1]); return true; } if (q("[data-smxrec]")) { showTab("rec"); SampleMic.start(); return true; }
		if (q("#smxonto")) { onTrack(at(), S.sel); return true; } if (q("[data-smxerase]")) { erase(at()[1]); return true; } if (q("[data-smxpaste]")) { const i = at()[1]; sure(i, NEW, "Replace it", () => cmd("samplePaste", { slot: i })); return true; }
		if ((b = q("[data-smxmore],#smxall,#smxin,#smxadd,#smxsoundmore"))) { menus(b); return true; }
		if (q("#smxbeat")) { beat = !beat; if (!beat && trial) keep(); foot(); if (beat) toast(`A click on a sound now tries it on track ${S.sel + 1}.`); return true; } if (q("#smxback")) { putBack(); return true; } if (q("#smxkeepit")) { keep(); return true; }
		if (q("[data-smxhear]")) { if (ear) { quiet(); foot(); } else playSound(); return true; } if ((b = q("[data-smxram]"))) { ramPlay(+b.dataset.smxram); return true; }
		if (q("#smxtoslot")) { const s = sound(cur); if (s) toSlot(s, isRam() ? firstEmpty() : at()[1]); return true; } if (q("#smxtotrack")) { const s = sound(cur); if (s) toTrack(s, S.sel); return true; }
		if (q("#smxgo")) { if (SampleMic.state.state === "on" || SampleMic.state.state === "ask") SampleMic.stop(); else { quiet(); SampleMic.start(); } return true; }
		if ((b = q("[data-smxkeep]"))) { const i = firstEmpty(); const a = ["ram", +b.dataset.smxkeep]; toLibrary(a, takeName(a[1] + 1)).then(() => { if (i < 0) toast("It is in the library. All 48 slots are full: drag the RAM key onto the slot it may replace."); else slotCopy(a, i); }); return true; }
		return false;
	}
	let begun = false;
	function start() {
		if (begun) return; begun = true; ED.smx = ed; UNITS.rateq = v => [v >= 127 ? "full" : String(v), UNITS.rate(v)[1].split(" The manual gives")[0]]; CLICKS.unshift(click); SampleMic.took = took; SampleMic.on = () => { if (S.ws !== "sampler" || !$(".smx")) return; recorder(); if (SampleMic.state.state === "on") preview(); else { foot(); memory(); } };
		Lib.on = () => { if (S.ws !== "sampler" || !$(".smx")) return; lists(); foot(); memory(); }; Lib.open({ rom: SampleMic.rom, starter: /^https?:/.test(parent.location.protocol) ? "starter-sounds/" : "" });
		const main = $("#main");
		main.addEventListener("input", e => { if (e.target.id === "smxfind") { words = e.target.value; $("#smxlist").scrollTop = 0; lists(); } });
		main.addEventListener("keydown", e => {
			const inList = e.target.closest(".list"), find = e.target.id === "smxfind"; if (!inList && !find) return;
			if (e.key === "ArrowDown" || e.key === "ArrowUp") walk(e.key === "ArrowDown" ? 1 : -1); else if (trial && e.key === "Enter") keep(); else if (trial && e.key === "Escape") putBack(); else if (e.key === "Enter") { const b = $(e.shiftKey ? "#smxtoslot" : "#smxtotrack"); if (!b.disabled) b.click(); }
			else if (e.key === "Escape" && find) { if (words) { words = e.target.value = ""; lists(); } else e.target.blur(); } else return; e.preventDefault(); e.stopPropagation();
		});
		/* a value and its dot light up together */
		main.addEventListener("pointermove", e => { if (S.ws !== "sampler" || e.buttons) return; const c = e.target.closest("canvas.smxwave"), p = e.target.closest("#smxvals .pc[data-g]"); setHot(c ? (nearest(c, e) || {}).k || "" : p ? p.dataset.n : ""); if (c) c.style.cursor = hot ? "ew-resize" : held(at()) ? "pointer" : "default"; });
		main.addEventListener("pointerleave", () => setHot(""));
		/* the ends of a take */
		main.addEventListener("pointermove", e => { if (e.target.id !== "smxpv" || e.buttons) return; const s = sound(cur), r = e.target.getBoundingClientRect(), x = e.clientX - r.left; e.target.style.cursor = s && Lib.here(s) && [s.from, s.to].some(v => Math.abs(v / s.len * r.width - x) < 9) ? "ew-resize" : "pointer"; });
		main.addEventListener("pointerdown", e => {
			if (e.target.id !== "smxpv" || e.button || SampleMic.state.state) return; const s = sound(cur); if (!s) return; const c = e.target, r = c.getBoundingClientRect(), to = m => Math.max(0, Math.min(1, (m.clientX - r.left) / r.width)) * s.len, a = Math.abs(to(e) - s.from), z = Math.abs(to(e) - s.to);
			if (!Lib.here(s) || Math.min(a, z) / s.len * r.width > 9) { if (ear) { quiet(); foot(); } else playSound(); return; }
			const end = z <= a ? 1 : 0, t = take(s); quiet(); c.setPointerCapture(e.pointerId); const mv = m => { SampleMic.move(t, end, to(m), s.len); s.from = Math.round(t.from); s.to = Math.round(t.to); preview(); memory(); }, up = () => { c.removeEventListener("pointermove", mv); c.removeEventListener("pointerup", up); c.removeEventListener("pointercancel", up); Lib.set(s); lists(); playSound(); };
			c.addEventListener("pointermove", mv); c.addEventListener("pointerup", up); c.addEventListener("pointercancel", up); e.preventDefault();
		});
		document.addEventListener("pointerdown", carry);
		/* while sounds are tried, a click on these leaves the focus in the list: the arrow keys go on there */
		document.addEventListener("mousedown", e => { if (beat && S.ws === "sampler" && e.target.closest("#play,#rec,#smxbeat,#smxback,#smxkeepit")) e.preventDefault(); }, true);
		document.addEventListener("keydown", e => { if (!trial || S.ws !== "sampler" || e.defaultPrevented || e.target.closest("input,textarea,select,dialog,[role=dialog],[role=menu]") || (e.key === "Enter" && e.target.closest("button,[role=slider]"))) return; if (e.key === "Escape") putBack(); else if (e.key === "Enter") keep(); else return; e.preventDefault(); e.stopPropagation(); });
		Keys.bind({ id: "sampler-find", short: "Find a sound", scope: "sampler", keys: ["/"], group: "Sampler", does: "Find a sound in the library", when: () => S.ws === "sampler", run: () => { if (tab !== "lib") showTab("lib"); $("#smxfind").focus(); $("#smxfind").select(); } });
	}
	/* a sound or a slot dragged onto a slot, the display or a track */
	function carry(e) {
		dragged = false; if (S.ws !== "sampler" || e.button || e.pointerType === "touch") return; const row = e.target.closest?.("[data-smxsound]"), tl = e.target.closest?.("[data-smxslot]"); if ((!row && !tl) || e.target.closest("[data-smxstar]")) return;
		const s = row ? sound(row.dataset.smxsound) : null, a = tl ? [tl.dataset.smxslot.slice(0, 3).toLowerCase(), +tl.dataset.smxslot.slice(3) - 1] : null; if (tl && !held(a) && !(a[0] === "ram" && recTrack(a[1] + 1) >= 0)) return; if (row && !s) return;
		const x0 = e.clientX, y0 = e.clientY; let g = null, over = null; const hit = m => { const n = document.elementFromPoint(m.clientX, m.clientY), t = n && (n.closest("#rail .th[data-sel]") || n.closest(row ? "#smxtiles .tile,#smxbig" : "#smxtiles .tile")); return t && t !== tl ? t : null; };
		const mv = m => { if (!m.buttons) { up(m); return; } if (!g) { if (Math.hypot(m.clientX - x0, m.clientY - y0) < 6) return; g = document.createElement("div"); g.className = "ghost"; g.textContent = s ? s.name : a[0] === "ram" ? name(a) : `${two(a[1] + 1)} ${romName(a[1] + 1).trim()}`; document.body.appendChild(g); } g.style.left = m.clientX + "px"; g.style.top = m.clientY + "px"; const o = hit(m); if (o !== over) { over && over.classList.remove("over"); over = o; over && over.classList.add("over"); } };
		const up = m => {
			removeEventListener("pointermove", mv); removeEventListener("pointerup", up); removeEventListener("pointercancel", up); if (!g) return; g.remove(); over && over.classList.remove("over"); dragged = true; setTimeout(() => { dragged = false; }, 50); const o = m.type === "pointerup" ? hit(m) : null; if (!o) return;
			if (o.dataset.sel != null) { const t = +o.dataset.sel; if (s) { cur = s.id; toTrack(s, t); } else onTrack(a, t); return; } const i = o.dataset.smxslot ? +o.dataset.smxslot.slice(3) - 1 : isRam() ? firstEmpty() : at()[1]; if (s) { cur = s.id; toSlot(s, i); } else slotCopy(a, i);
		};
		addEventListener("pointermove", mv); addEventListener("pointerup", up); addEventListener("pointercancel", up);
	}
	const filed = v => { const a = Math.abs(v), w = Math.round(a * 32768 / 32767); for (const q of [w, w - 1, w + 1]) if (Math.round(Math.fround(Math.fround(q / 32768) * 32767)) === a) return Math.sign(v) * q / 32768; return v / 32768; };
	/* from the start: what the slots hold is known before the first change of them, and Undo works on every page */
	addEventListener("DOMContentLoaded", () => StepList.connect({
		slot: i => SampleMic.slot(false, i), erase: i => out1(i), own: putOwn, ownWords: k => { const [b, i] = k.split(":"); return `values of ${b === "ram" ? "RAM " + (+i + 1) : "slot " + two(+i + 1)}`; }, say: toast, sending: () => !!smpLoad && smpLoad.state === "sending",
		/* the number in a file that the desk reads as v (mdSamples.cpp: v / 32768 * 32767 in floats), so a sample comes back bit for bit */
		load: async (i, x) => { const r = await SampleMic.load(i, x.name || "SMPL", { pcm: Float32Array.from(x.pcm, filed), from: 0, to: x.pcm.length, rate: x.rate, plain: true }); return r.state === "done" ? "" : r.text || "The sample did not go in."; },
		changed: () => { syncUndoCounts(); if (S.ws === "sampler") scheduleRender(); }
	}));
	return { START, own, turn, played, follow, playhead, render, rail, step, tile, clip, files, loaded, get state() { return { tab, cur, from, kind, hot, going, waiting, trial, beat }; } };
})();
if (typeof module !== "undefined") module.exports = { SamplerPage };
