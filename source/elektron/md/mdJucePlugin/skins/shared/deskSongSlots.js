"use strict";
/* The Song page's song slots (0.6 wave 1, doc/modern-ux/DESIGN-machine-menus.md §2, Song): a column of the machine's
   songs on the left of the workspace, the same concept and the same keys on both editors (MD 32 songs, MM 24), so the
   markup and the gestures are here once. The page gives the model and takes the actions (host); the document commands
   behind them are the library's (songCopy, songPaste, songCopyTo, songClear, songRename; deskCore/deskEdits.h) and the
   machine's (the load and the save).
     host.model()   {count, nameMax, cur, edited, playing, clip, note, slots: [{loaded, name, rows}]}
                    cur: the song the machine holds (and the right side edits), edited: its edits are not loaded yet,
                    playing: the machine cannot load, clip: the slot a song was copied from or null, note: markup the
                    page adds under the chip (the HW MIDI's "Reload song")
     host.load(slot)  host.save()  host.saveTo(slot, name)  host.copy(slot)  host.paste(slot)  host.clear(slot)
     host.rename(slot, name)  host.copyTo(from, to)  host.redraw()
   A click selects a slot, it loads nothing: Load does (and Enter). The page calls html() for the column, afterRender()
   once the markup is in, and busy() to hold a render while a name is typed or a slot dragged. */
const SongSlots = (() => {
	let host = null, sel = null, lastCur = null, naming = null, drag = null, refocus = false;
	const nn = i => String(i + 1).padStart(2, "0");
	const esc = s => String(s).replace(/[&<>"]/g, c => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c]));
	/* names: the machines take 7-bit characters, the editor keeps to the safe set the kit names use */
	const BAD = /[^A-Z0-9 \-.\/+&!?'#*():]/g;
	const clean = (v, max) => String(v).toUpperCase().replace(BAD, "").slice(0, max);
	const COLS = 2;
	const doc = () => typeof document !== "undefined" ? document : null;
	const column = () => doc()?.querySelector(".songlib");

	const empty = (s, i, m) => !!s && s.loaded && !s.name && !s.rows && i !== m.cur;
	const label = (s, i, m) => !s || !s.loaded ? "…" : s.name || (s.rows ? "(no name)" : i === m.cur ? "(no name)" : "");

	function slotHtml(s, i, m) {
		const cur = i === m.cur, ed = cur && m.edited, emp = empty(s, i, m), loaded = !!s && s.loaded;
		const tip = `Song ${nn(i)} ${loaded ? (s.name || (s.rows ? "(no name)" : "(empty)")) : "(loading)"}${loaded && s.rows ? " · " + s.rows + " rows" : ""}`
			+ `${cur ? " · the machine's song, " + (ed ? "edited here: the machine loads the edits when it is stopped" : "loaded") : ""}. `
			+ "Click selects it (Load or Enter loads it); click the name of the selected song (or F2) to rename it; drag onto another slot to copy.";
		const nm = naming && naming.slot === i
			? `<input class="lsin" id="slin" maxlength="${m.nameMax}" value="${esc(naming.text)}" aria-label="${naming.mode === "saveas" ? "Name of the song saved to slot " + nn(i) : "Song name"}, up to ${m.nameMax} characters" spellcheck="false" autocomplete="off">`
			: esc(label(s, i, m));
		const draggable = loaded && !(naming && naming.slot === i) && !(emp);
		return `<button class="ls ss${emp ? " empty" : ""}${cur ? " cur" : ""}${ed ? " edited" : ""}" data-ss="${i}" draggable="${draggable}" aria-selected="${i === sel}" title="${esc(tip)}">`
			+ `<span class="lsh"><b>${nn(i)}</b>${cur ? `<em><i class="led${ed ? " on" : ""}"></i>${ed ? "ed" : "ok"}</em>` : ""}</span><span class="lsn">${nm}</span>`
			+ `<span class="lsl">${loaded && s.rows ? s.rows + " rows" : ""}</span></button>`;
	}

	/* the column; called right before the page puts it in (it notes whether the focus is in it now) */
	/* what the page's columns were scrolled to: a render makes them anew, and a second click must find the same key there */
	const SCROLLS = [".songleft", ".songlib .libgrid", "#tl", ".arrcard"];
	let scrolled = [];
	function html() {
		scrolled = doc()?.querySelectorAll ? SCROLLS.map(q => [q, doc().querySelector(q)?.scrollTop || 0]) : [];
		const m = host.model(), a = doc()?.activeElement;
		if (a && a.closest && a.closest(".songlib")) refocus = true;
		if (sel == null || m.cur !== lastCur) { sel = m.cur; lastCur = m.cur; }
		sel = Math.max(0, Math.min(m.count - 1, sel));
		const s = m.slots[sel], cur = m.slots[m.cur], loaded = !!s && s.loaded, same = sel === m.cur;
		const dis = c => c ? " disabled" : "";
		const chip = `${nn(m.cur)} ${esc(cur && cur.loaded ? cur.name || "(no name)" : "…")} · ${m.edited ? "EDITED" : "LOADED"}`;
		const warn = /songwarn/.test(m.note || "");	/* a warning with a key has its own row; the song's length stands beside its name */
		const clipTip = m.clip != null ? `Paste song ${nn(m.clip)} into ${nn(sel)}. ` : "Copy a song first. ";
		return `<aside class="songlib card" aria-label="Songs"><header><h3>Songs</h3>${helpDot("Click selects a slot, Enter loads it. Click the name of the selected song to rename it. Drag a slot onto another to copy it. The song being edited is always the one on the right.")}<span>${m.count} slots</span></header>
 <div class="sltop"><span class="lcdchip" title="The machine's song: the one the arrangement edits. ${m.edited ? "Edited here: the machine loads the edits when it is stopped." : "The machine has loaded what is shown."}">${chip}</span>${warn ? "" : m.note || ""}</div>${warn ? m.note : ""}
 <div class="slacts"><span class="sgrp"><button data-sa="load"${dis(same || !loaded || m.playing)} title="${same ? "That is the machine's song. " : m.playing ? "The machine loads another song only when it is stopped. " : ""}LOAD SONG: the machine plays this song in SONG mode (Enter)">Load</button>`
			+ `<button class="cream" data-sa="save" title="SAVE SONG: the machine's song into its slot, with its name">Save</button>`
			+ `<button data-sa="saveas"${dis(same || !loaded)} title="${same ? "The selected slot is the machine's song: Save stores it. " : ""}The machine's song, with a name, into slot ${nn(sel)}">Save to…</button></span>`
			+ `<span class="sgrp">${iconKey("copy", "Copy", "the song (Cmd+C)", `data-sa="copy"${dis(!loaded)}`)}${iconKey("paste", "Paste", clipTip + "(Cmd+V)", `data-sa="paste"${dis(m.clip == null || !loaded)}`)}`
			+ `${iconKey("clear", "Clear", "the song's rows and its name are removed (Delete)", `data-sa="clear"${dis(!loaded || empty(s, sel, m))}`, "danger")}</span></div>
 <div class="libgrid songs" role="listbox" aria-label="${m.count} song slots">${m.slots.map((x, i) => slotHtml(x, i, m)).join("")}</div></aside>`;
	}
	function afterRender() {
		for (const [q, y] of scrolled) { const e = y && doc().querySelector(q); if (e) e.scrollTop = y; }
		const c = column(); if (!c) return;
		const inp = c.querySelector("#slin");
		/* a page that renders while a name is typed (the MM's does not hold) keeps what was typed: naming.text */
		if (inp && naming) { inp.focus({ preventScroll: true }); if (naming.fresh) inp.select(); else inp.setSelectionRange(inp.value.length, inp.value.length); return; }
		if (!refocus) return;
		refocus = false;
		const el = c.querySelector(".ls[aria-selected=true]"); if (!el) return;
		el.focus({ preventScroll: true });
		const g = c.querySelector(".libgrid");
		if (g && g.scrollHeight > g.clientHeight) { const a = el.getBoundingClientRect(), b = g.getBoundingClientRect(); if (a.top < b.top) g.scrollTop -= b.top - a.top + 6; else if (a.bottom > b.bottom) g.scrollTop += a.bottom - b.bottom + 6; }
	}
	/* a render is held while a name is typed or a slot is dragged */
	const busy = () => !!naming || !!drag;

	const select = (i, focus = true) => { sel = i; refocus = refocus || focus; host.redraw(); };
	function startNaming(slot, mode) {
		const m = host.model(), s = m.slots[slot], cur = m.slots[m.cur];
		if (!s || !s.loaded) return;
		sel = slot; refocus = true;
		naming = { slot, mode, fresh: true, text: mode === "saveas" ? (cur && cur.name) || "" : s.name || "" };
		host.redraw();
	}
	function finishNaming(ok) {
		if (!naming) return;
		const n = naming, m = host.model(), v = clean(doc()?.querySelector("#slin")?.value ?? n.text, m.nameMax).trimEnd();
		naming = null; refocus = true;
		if (ok) {
			if (n.mode === "saveas") host.saveTo(n.slot, v);
			else if (v !== (m.slots[n.slot]?.name || "")) host.rename(n.slot, v);
		}
		host.redraw();
	}
	function act(a) {
		const m = host.model(), s = m.slots[sel], loaded = !!s && s.loaded;
		refocus = true;
		if (a === "load") { if (sel !== m.cur && loaded && !m.playing) host.load(sel); }
		else if (a === "save") host.save();
		else if (a === "saveas") { if (sel !== m.cur) startNaming(sel, "saveas"); }
		else if (a === "copy") { if (loaded) host.copy(sel); }
		else if (a === "paste") { if (m.clip != null && loaded) host.paste(sel); }
		else if (a === "clear") { if (loaded && !empty(s, sel, m)) host.clear(sel); }
		else if (a === "rename") startNaming(sel, "rename");
	}
	/* a right-click on a song: the keys over the list, as a menu */
	function songMenu(i) {
		const m = host.model(), s = m.slots[i], loaded = !!s && s.loaded, cur = i === m.cur, emp = empty(s, i, m);
		const it = (a, label, enabled, key) => ({ id: "song-" + a, label, key, enabled, run: () => act(a) });
		return [it("load", "Load", !cur && loaded && !m.playing, "Enter"), cur ? it("save", "Save", true) : it("saveas", "Save the current song here", loaded), "-",
			it("rename", "Rename", loaded, "F2"), it("copy", "Copy", loaded && !emp, "⌘C"), it("paste", m.clip == null ? "Paste" : "Paste song " + nn(m.clip), m.clip != null && m.clip !== i && loaded, "⌘V"), "-",
			it("clear", "Clear", loaded && !emp, "Delete")];
	}
	const inColumn = () => { const a = doc()?.activeElement; return !naming && !!a && !!a.closest && !!a.closest(".songlib") && !a.closest("input"); };
	function move(key) {
		const m = host.model(), d = { ArrowLeft: -1, ArrowRight: 1, ArrowUp: -COLS, ArrowDown: COLS }[key] || 0;
		select((sel + d + m.count) % m.count);
	}

	/* ----- mouse ----- */
	const dc = doc();
	if (dc) {
		dc.addEventListener("click", e => {
			if (!host || e.target.closest?.("#slin")) return;
			const c = e.target.closest?.(".songlib"); if (!c) return;
			const a = e.target.closest("[data-sa]"); if (a) { if (!a.disabled) act(a.dataset.sa); return; }
			const s = e.target.closest("[data-ss]"); if (!s) return;
			const i = +s.dataset.ss, was = !naming && i === sel && !e.altKey && !e.metaKey && !e.ctrlKey && e.target.closest(".lsn");
			if (naming) finishNaming(true);
			/* the name of the song that is selected already: typed in place */
			if (was) startNaming(i, "rename"); else select(i);
		});
		dc.addEventListener("contextmenu", e => {
			const s = host && e.target.closest?.(".songlib [data-ss]"); if (!s || e.target.closest("#slin")) return;
			e.preventDefault(); const i = +s.dataset.ss, r = s.getBoundingClientRect(); if (naming) finishNaming(true); select(i, false);
			DeskMenu.open(songMenu(i), e.clientX || r.left + 8, e.clientY || r.bottom - 4, { title: `Song ${nn(i)} ${label(host.model().slots[i], i, host.model())}`.trim() });
		});
		dc.addEventListener("dblclick", e => {
			const s = host && e.target.closest?.(".songlib [data-ss]");
			if (s && !e.target.closest("#slin")) startNaming(+s.dataset.ss, "rename");
		});
		dc.addEventListener("keydown", e => {
			if (e.target.id !== "slin") return;
			if (e.key === "Enter" || e.key === "Escape") { e.preventDefault(); finishNaming(e.key === "Enter"); }
			e.stopImmediatePropagation();
		}, true);
		dc.addEventListener("input", e => {
			if (e.target.id !== "slin") return;
			const i = e.target, at = i.selectionStart, v = clean(i.value, host.model().nameMax);
			if (v !== i.value) { i.value = v; i.setSelectionRange(Math.min(at, v.length), Math.min(at, v.length)); }
			if (naming) { naming.text = v; naming.fresh = false; }
		});
		dc.addEventListener("focusout", e => {
			if (e.target.id === "slin" && naming) setTimeout(() => { if (naming && doc().activeElement?.id !== "slin") finishNaming(true); }, 0);
		});
		/* a slot dragged onto another is a copy (the library's songCopyTo) */
		dc.addEventListener("dragstart", e => {
			const s = host && e.target.closest?.(".songlib .ls[data-ss]"); if (!s) return;
			drag = { from: +s.dataset.ss }; s.classList.add("dragging"); e.dataTransfer.effectAllowed = "copy";
			try { e.dataTransfer.setData("text/plain", String(drag.from)); } catch (_) { }
		});
		const target = el => drag && el.closest?.(".songlib .ls[data-ss]");
		dc.addEventListener("dragover", e => {
			if (!drag) return; const t = target(e.target);
			dc.querySelectorAll(".songlib .ls.over").forEach(x => x !== t && x.classList.remove("over"));
			if (!t) return; e.preventDefault(); e.dataTransfer.dropEffect = "copy"; t.classList.add("over");
		});
		dc.addEventListener("drop", e => {
			if (!drag) return; const t = target(e.target), d = drag; drag = null; if (!t) return;
			e.preventDefault(); const to = +t.dataset.ss; sel = to; refocus = true;
			if (to !== d.from) host.copyTo(d.from, to);
			host.redraw();
		});
		dc.addEventListener("dragend", () => { if (!drag && !dc.querySelector(".songlib .dragging")) return; drag = null; host.redraw(); });
	}

	/* ----- keys: the column's own while a slot has the focus (the library's way: a capture handler, so they come before
	   the page's row keys; the entries below only say what they do). ⌘C and ⌘V may come as the copy and paste events
	   instead of keys (deskKeys.js, B-015). ----- */
	const dialogOpen = () => (typeof Modal !== "undefined" && Modal.top && !!Modal.top()) || doc()?.getElementById("dlg")?.hidden === false;
	if (dc) {
		dc.addEventListener("keydown", e => {
			if (!host || e.altKey || !inColumn() || dialogOpen()) return;
			const mod = Modifiers.cmd(e), k = e.key; let h = true;
			/* Enter (and Delete) on a focused action button is that button's own, not the slot's Load/Clear */
			if ((k === "Enter" || k === "Delete" || k === "Backspace") && doc().activeElement.closest("[data-sa]")) return;
			if (!mod && !e.shiftKey && /^Arrow/.test(k)) move(k);
			else if (!mod && k === "Enter") act("load");
			else if (!mod && k === "F2") act("rename");
			else if (!mod && (k === "Delete" || k === "Backspace")) act("clear");
			else if (mod && !e.shiftKey && (k === "c" || k === "C")) act("copy");
			else if (mod && !e.shiftKey && (k === "v" || k === "V")) act("paste");
			else h = false;
			if (h) { e.preventDefault(); e.stopImmediatePropagation(); }
		}, true);
		for (const [type, a] of [["copy", "copy"], ["paste", "paste"]]) dc.addEventListener(type, e => {
			if (!host || !inColumn() || dialogOpen()) return;
			e.preventDefault(); e.stopImmediatePropagation(); act(a);
		}, true);
	}
	if (typeof Keys !== "undefined") {
		const doc1 = (id, keys, mod, does) => Keys.bind({ id, scope: "song", keys, mod, group: "Song", does });
		doc1("song-slot-move", ["ArrowLeft", "ArrowRight", "ArrowUp", "ArrowDown"], "", "Song slots (a slot has the focus): move the selection");
		doc1("song-slot-load", ["Enter"], "", "Song slots: load the selected song (LOAD SONG, only while stopped)");
		doc1("song-slot-rename", ["F2"], "", "Song slots: rename the selected song");
		doc1("song-slot-copy", ["C"], "cmd", "Song slots: copy the selected song");
		doc1("song-slot-paste", ["V"], "cmd", "Song slots: paste the song into the selected slot");
		doc1("song-slot-clear", ["Delete", "Backspace"], "", "Song slots: clear the selected song");
		Keys.bind({ id: "song-slot-drag", scope: "song", area: "Song", keys: ["drag a song slot onto another"], mod: "", group: "Song", does: "Copies the song into that slot" });
	}

	return { init(h) { host = h; }, scrollOf: q => (scrolled.find(x => x[0] === q) || [0, 0])[1], html, afterRender, busy, select, get sel() { return sel; }, get naming() { return naming; } };
})();

/* I-039: the marks on an arrangement cell. A row that holds a tempo, mutes or a transpose says so in its cell, as
   short as it can be: the tempo as a number, mutes as "M" and their count, the row's transpose as +2 / -3, per-track
   transpose (MM) as "T±". A row with none gets nothing, so a plain song looks as it did. The full detail is for the
   cell's tooltip. A cell can be as narrow as 22 px (it is not wider than its pattern name), so the words cannot
   always fit: the same marks are also short letter codes in the same small line (B tempo, M mutes, ± the row's
   transpose, T single tracks, in that order, e.g. "BM±"), and fit() shows a cell's words where it has room for them
   (a little narrower, if that is enough) and its codes where it has not: nothing is ever cut and no cell changes its height. Pure apart from fit(): a row in (MD: bpm, mutes; MM: also trn, ttr,
   64 = no transpose), text out. Tested in node by deskSongMarksTest.js. */
const SongMarks = (() => {
	const sgn = n => (n > 0 ? "+" : "") + n;
	/* kind "md": mute k is "Track k+1"; "mm": 0-5 are T1-T6, 6-11 are M1-M6 (the machine's MIDI tracks) */
	const muteName = (kind, k) => kind === "mm" ? (k < 6 ? "T" + (k + 1) : "M" + (k - 5)) : "Track " + (k + 1);
	function marks(r, kind) {
		if (!r || r.type) return { text: "", title: "", any: false, codes: "" };
		const text = [], tip = []; let codes = "";
		if (r.bpm) { text.push(String(r.bpm)); tip.push("Tempo " + r.bpm + " BPM"); codes += "B"; }
		const mutes = (r.mutes || []).slice().sort((a, b) => a - b);
		if (mutes.length) { text.push("M" + mutes.length); tip.push("Muted: " + mutes.map(k => muteName(kind, k)).join(", ")); codes += "M"; }
		const trn = (r.trn ?? 64) - 64;
		if (trn) { text.push(sgn(trn)); tip.push("Transpose " + sgn(trn)); codes += "±"; }
		const ttr = (r.ttr || []).map((v, k) => [k, v - 64]).filter(([, d]) => d);
		if (ttr.length) { text.push("T±"); tip.push("Per track: " + ttr.map(([k, d]) => muteName(kind, k) + " " + sgn(d)).join(", ")); codes += "T"; }
		return { text: text.join(" "), title: tip.join(" · "), any: text.length > 0, codes };
	}
	/* the cell's markup: the words and the codes in one element (a click on it opens Row > More); "" for a plain row */
	function html(r, kind) {
		const m = marks(r, kind);
		return m.any ? `<i class="rmk" data-rowmarks="1"><span class="rt">${m.text}</span><span class="rg">${m.codes}</span></i>` : "";
	}
	/* the words where the cell's small line holds them (pressed to NARROW at most), else its codes: each cell for itself, so one
	   full cell takes nobody's tempo away (re-run after a render and when the page resizes) */
	const NARROW = 0.78;
	function fit(grid) {
		if (!grid) return;
		const labels = [...grid.querySelectorAll(".scell>b,.scell>small")];
		for (const el of labels) el.style.transform = "";
		const marked = [...grid.querySelectorAll(".scell small")].filter(s => s.querySelector(".rmk"));
		for (const s of marked) s.classList.add("wide");
		const tight = marked.filter(s => { const c = s.parentNode, cs = getComputedStyle(c), room = c.clientWidth - parseFloat(cs.paddingLeft) - parseFloat(cs.paddingRight); return s.getBoundingClientRect().width * NARROW > room + 0.5; });
		for (const s of tight) s.classList.remove("wide");
		/* WebKit's font floor can make even the short codes and pattern names wider than a cell at reduced zoom.
		   Keep all sixteen steps and the text's height; compress only a line that still overflows after using codes. */
		const sizes = labels.map(el => {
			const c = el.parentNode, cs = getComputedStyle(c);
			const room = c.clientWidth - parseFloat(cs.paddingLeft) - parseFloat(cs.paddingRight);
			return [el, room, el.getBoundingClientRect().width];
		});
		for (const [el, room, width] of sizes)
			if (room > 0 && width > room) el.style.transform = `scaleX(${Math.max(0, room - 0.5) / width})`;
	}
	function watch(gridOf) {
		if (typeof window !== "undefined" && window.addEventListener) window.addEventListener("resize", () => fit(gridOf()));
	}
	return { marks, html, fit, watch };
})();

/* The song that goes round (both editors): its last row before END is a loop to row 1, for ever. One key puts it there and
   takes it away. A row added at the end goes before it, since what stands after an endless loop is never played. */
/* how long a song is: its rows as the page has them, in the order they play. Each row's own tempo counts from it on; a loop or
   jump back for ever ends it. steps(r): a row's steps once, long(r): how long one of them is (1: a 16th), again: how often a
   loop of count n goes back -> {steps, seconds} */
function songLength(rows, bpm, steps, long, again) {
	const left = new Map(), sum = { steps: 0, seconds: 0 };
	for (let i = 0, guard = 0; guard < 20000; guard++) {
		const r = rows[i]; if (!r) break;
		if (!r.type) { if (r.bpm) bpm = r.bpm; const n = steps(r) * r.rep; sum.steps += n; sum.seconds += n * long(r) * 15 / bpm; i++; }
		else if (r.type === "jump" || r.type === "loop" && r.count === Infinity) { if (r.to <= i) break; i = r.to; }
		else if (r.type === "loop") { const n = left.get(i) ?? again(r.count); if (n > 0) { left.set(i, n - 1); i = r.to; } else { left.delete(i); i++; } }
		else break;
	}
	return sum;
}
/* a row gets a tempo of its own (or keeps again: now null): the song's first row gets the one that plays now (bpm), or from the second
   round on it would start in the last row's tempo; and loses it again with that row. Rows that keep the tempo keep theirs, as before.
   edit(rows, slot, k, now, bpm) -> [row, its tempo or undefined], what the first row gets in the same step, or null. Both editors */
const FirstTempo = (() => {
	let gave = null;
	return { edit(rows, slot, k, now, bpm) {
		const n = rows.findIndex(r => !r.type), own = rows[k]?.bpm; bpm = Math.round(bpm);
		if (now && !own) {
			if (n < 0 || n === k || rows[n].bpm) return null;
			gave = { slot, n, k, bpm }; return [n, bpm];
		}
		if (now || !own || !gave) return null;
		const w = gave; gave = null;
		return w.slot === slot && w.k === k && w.n === n && rows[n].bpm === w.bpm && !rows.some((r, i) => i !== n && i !== k && r.bpm) ? [n, undefined] : null;
	} };
})();
const stepLong = mult => ({ "2X": .5, "3/4X": 4 / 3, "3/2X": 2 / 3 })[mult] || 1, minutes = sec => `${Math.floor(Math.round(sec) / 60)}:${String(Math.round(sec) % 60).padStart(2, "0")}`;
const SongLoop = (() => {
	const row = rows => { const i = rows.length - 2, r = rows[i]; return r && r.type === "loop" && r.to === 0 && r.count === Infinity ? i : -1; };
	const on = rows => row(rows) >= 0, end = rows => on(rows) ? row(rows) : rows.length - 1;
	/* where a pattern goes that is added after row `sel` */
	const next = (rows, sel) => Math.min(sel + 1, end(rows));
	const key = rows => `<button class="ptog songloop${on(rows) ? " on" : ""}" data-songloop="1" aria-pressed="${on(rows)}"${rows.some(r => !r.type) ? "" : " disabled"} title="${on(rows) ? "The song starts over at its end. Click: it stops there." : "The song stops at its end. Click: it starts over, until you stop it."}"><i class="led"></i>Loop song</button>`;
	return { row, on, end, next, key };
})();
