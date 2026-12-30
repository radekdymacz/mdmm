"use strict";
/* P4: the kit library and the pattern chooser (mockup v50): one big panel over the workspace, opened
   from the LCD's KIT field or pattern name. Everything is the machine's: 64 kits and 128 patterns from
   the desk's documents (it loads them all in the background), and every action a firmware command or
   dump (mdDesk/mdDeskLibrary.h, measured in mdP4ProbeFirmwareTest library). What the firmware has no
   command for says so in its tooltip. Loaded after the app's files (mdDeskApp.js lists them); uses their state and commands.
   P6: the library asks nothing itself. A command that would lose something (a load over edits, a
   write over a slot, a clear) is sent as it is, and the plug-in asks (mdDeskApp.js, onAsk). What
   the clipboard holds is the plug-in's (machine.clipboard). */

const LIB = { open: null, sel: 0, renaming: null, drag: null, html: "" };
const nn = k => String(k + 1).padStart(2, "0");
const escH = s => String(s).replace(/[&<>"]/g, c => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c]));
/* Kit names: SysEx 0x55 takes 16 ASCII bytes (7-bit). Which of them the MD font draws is not checked, so
   the editor keeps to a safe set. */
const KBAD = /[^A-Z0-9 \-.\/+&!?'#*():]/g;

/* ----- the machine's facts, as tooltips ----- */
const KTIP = {
	load: "LOAD KIT (SysEx 0x58). Unsaved edits are lost; the machine keeps them in its UNDO KIT. EXTENDED: the current pattern is relinked to this kit (measured)",
	save: "SAVE KIT to the current slot (SysEx 0x59). The overwritten slot goes to the machine's UNDO KIT",
	saveas: "SAVE KIT n (SysEx 0x59): n becomes the current kit and, in EXTENDED, the current pattern links to it (measured). The old slot keeps what it had",
	copy: "Copies the kit the editor holds: a stored slot, or for the current kit its working copy read from the machine's memory, unsaved edits included",
	paste: "A kit dump (0x52) into the slot. Into the current kit it is also LOAD KIT, because a dump alone only writes the slot (measured): heard at once, unsaved edits lost",
	clear: "There is no CLEAR KIT over SysEx: the editor writes the kit the machine's own CLEAR KIT leaves (measured): every track GND-EMPTY at the same values, the master effects at their start, no name",
	rename: "The current kit: SysEx 0x55 renames the working kit; SAVE stores it. Other slots: their dump is written back with the new name",
	reload: "LOAD KIT on the current slot (0x58): the edits are lost. The machine keeps them in its UNDO KIT",
	undo: "The machine's UNDO KIT, the first entry of its kit list: the kit lost to the last LOAD KIT or overwrite. The editor opens KIT > LOAD KIT > UNDO KIT with the machine's keys: that kit plays again, unsaved, and the slot it came from becomes the current kit (measured). Unsaved edits of the kit that plays are lost",
	drag: "Drag onto another slot to copy it (a kit dump into the target)" };
const PTIP = {
	go: "LOAD PATTERN (SysEx 0x57). While playing the machine switches at the pattern end, or at STOP (measured). A chain ends here",
	now: "Switch now: stopped, the same as Go. Playing: STOP, LOAD PATTERN, PLAY (measured: plays the new pattern after about 370 ms)",
	copy: "Copies the pattern: notes, locks and the kit link, like the machine's COPY PATTERN",
	paste: "A pattern dump (0x67) into the slot; pattern dumps are live. Over the current pattern with another kit link the machine loads that kit (measured): the editor asks first when the kit has unsaved edits",
	clear: "There is no CLEAR PATTERN over SysEx: the editor writes the pattern without trigs or locks, keeping its length, speed, swing, accent and kit link. The machine's own CLEAR PATTERN may reset more" };

/* ----- kits and patterns from the documents ----- */
/* the kit that plays shows as it sounds (the working kit), the others as stored */
function kitDoc(k) { return k === currentKitSlot() ? kitDocOf(Docs) : Docs.kits[k]; }
function kitLoaded(k) { return !!kitDoc(k); }
/* a slot never written holds battery-RAM bytes for a name (kitNameText): no name, so it is EMPTY */
function kitEmpty(k) { const d = kitDoc(k); return !!d && !kitNameText(d.name) && d.tracks.every(t => t.machine === "GND-EMPTY"); }
function kDisp(k) { const d = kitDoc(k); return d ? kitNameText(d.name) : ""; }
function linked(k) { if (V.mode !== "EXTENDED") return []; const out = []; for (let p = 0; p < 128; p++) { const d = Docs.patterns[p]; if (d && d.kit === k && hasPat(p)) out.push(p); } return out; }
function patKitOf(p) { const d = Docs.patterns[p]; return d ? d.kit : null; }

function kitSlot(k) {
	const cur = k === V.kit, loaded = kitLoaded(k), empty = kitEmpty(k) && !cur, name = kDisp(k), lp = linked(k), ed = cur && V.kitState === "edited";
	const links = V.mode !== "EXTENDED" || !loaded ? "" : lp.length ? lp.slice(0, 3).map(patName).join(" ") + (lp.length > 3 ? " +" + (lp.length - 3) : "") : empty ? "" : "no pattern";
	const tip = `K${nn(k)} ${loaded ? name || "(no name)" : "(loading)"}${cur ? " · current kit, " + (ed ? "edited: not saved on the machine" : "saved") : ""}${V.mode === "EXTENDED" && loaded && !empty ? " · " + (lp.length ? "linked to " + lp.map(patName).join(" ") : "no pattern links to it") : ""}. ${cur ? "" : "Click loads it (" + KTIP.load + "); Alt+click only selects it. "}${KTIP.drag}`;
	const nm = LIB.renaming === k ? `<input class="lsin" id="lsin" maxlength="16" value="${escH(name)}" aria-label="Kit name, up to 16 characters" spellcheck="false" autocomplete="off">`
		: !loaded ? "…" : kitEmpty(k) ? "EMPTY" : escH(name || "(no name)") + (V.mode === "EXTENDED" && !lp.length && !empty ? "*" : "");
	return `<button class="ls ks${empty ? " empty" : ""}${cur ? " cur" : ""}${ed ? " edited" : ""}" data-ks="${k}" draggable="${LIB.renaming === k || !loaded ? "false" : "true"}" aria-selected="${k === LIB.sel}" title="${escH(tip)}"><span class="lsh"><b>K${nn(k)}</b>${cur ? `<em><i class="led${ed ? " on" : ""}"></i>${ed ? "ed" : "ok"}</em>` : ""}</span><span class="lsn">${nm}</span><span class="lsl">${links}</span></button>`;
}
function drawKitLib() {
	const k = LIB.sel, cur = V.kit, ed = V.kitState === "edited", empty = kitEmpty(k) && k !== cur, dis = c => c ? " disabled" : "", loaded = kitLoaded(k);
	const n = Object.keys(Docs.kits).length;
	return `<div class="libhead"><span class="cap">Kit library</span><span class="lcdchip">K${nn(cur)} ${escH(kDisp(cur) || "EMPTY")} · ${ed ? "edited" : "saved"}</span><span class="note">${V.mode === "EXTENDED" ? "EXTENDED: every pattern recalls its kit." : "CLASSIC: patterns do not recall kits."} 64 slots${n < 64 ? ` · reading ${n} of 64 from the machine` : ""}.</span>${helpDot("Click loads · arrows move, Enter loads · Alt+click selects · click the name of the selected kit (or F2) to rename · Delete clears · drag a slot onto another to copy · Cmd+Z undoes a paste, clear or rename · Esc closes")}<button class="libx" data-la="close" aria-label="Close" title="Close (Esc)">${rowIcon("close")}</button></div>
 <div class="libacts"><div class="grp"><span class="ilab">Current K${nn(cur)}</span><button data-la="save" title="${KTIP.save}">Save</button><button class="danger" data-la="reload"${dis(!ed)} title="${KTIP.reload}">Reload</button><button data-la="undokit"${dis(!canDo(V, "panelKeys"))} title="${escH(canDo(V, "panelKeys") ? KTIP.undo : V.caps.reasons.panelKeys || "The UNDO KIT needs the machine's keys.")}">UNDO KIT</button></div>
  <div class="grp"><span class="ilab">Slot K${nn(k)}</span><button data-la="saveas"${dis(k === cur)} title="${k === cur ? "This is the current slot: use Save. " : ""}${KTIP.saveas}">Save as K${nn(k)}</button>
  <button class="ikey" data-la="copy" aria-label="Copy"${dis(!loaded)} title="Copy: ${KTIP.copy} (Cmd+C)">${rowIcon("copy")}</button><button class="ikey" data-la="paste" aria-label="Paste"${dis(V.clipboard.kit == null || !loaded)} title="Paste: ${V.clipboard.kit != null ? "Paste K" + nn(V.clipboard.kit) + " " + escH(kDisp(V.clipboard.kit)) + ". " : "Copy a kit first. "}${KTIP.paste} (Cmd+V)">${rowIcon("paste")}</button>
  <button class="ikey danger" data-la="clear" aria-label="Clear"${dis(empty || !loaded)} title="Clear: ${KTIP.clear} (Delete)">${rowIcon("clear")}</button></div></div>
 <div class="libgrid kits" aria-label="64 kit slots">${Array.from({ length: 64 }, (_, i) => kitSlot(i)).join("")}</div>
 <div class="libfoot"><span class="fw" title="The machine keeps one UNDO KIT as the first entry of its kit list: the kit lost to the last load or overwrite. UNDO KIT loads it. The editor's own undo works on top of it for slot writes; LOAD and SAVE are the machine's.">UNDO KIT: the kit lost last</span></div>`;
}
function patSlot(p) {
	const cur = p === V.pat, q = p === V.queued && !cur, has = hasPat(p), ext = V.mode === "EXTENDED", k = patKitOf(p), loaded = !!Docs.patterns[p];
	const tip = `${patName(p)} · ${!loaded ? "loading" : has ? patLen(p) + " steps" + (ext && k != null ? " · kit K" + nn(k) : "") : "empty"}${cur ? " · current" : ""}${q ? " · queued: starts at the pattern end, or at once when you press STOP" : ""}. Click queues, Shift+click switches now. Drag onto another slot to copy.`;
	return `<button class="ls ps${has ? "" : " empty"}${cur ? " cur" : ""}${q ? " q" : ""}" data-ps="${p}" draggable="${has}" aria-selected="${p === LIB.sel}" title="${escH(tip)}"><b>${patName(p)}</b><span>${!loaded ? "…" : has ? patLen(p) + (ext && k != null ? " · K" + nn(k) : "") : "EMPTY"}</span></button>`;
}
function drawPatLib() {
	const p = LIB.sel, cur = V.pat, dis = c => c ? " disabled" : "", ext = V.mode === "EXTENDED", loaded = !!Docs.patterns[p];
	const rows = [..."ABCDEFGH"].map((b, i) => `<button class="bank lbank${i === cur >> 4 ? " on" : ""}" data-lb="${i}" title="Bank ${b} (key ${b})"><i class="led"></i>${b}</button>` + Array.from({ length: 16 }, (_, j) => patSlot(i * 16 + j)).join("")).join("");
	const ck = patKitOf(cur);
	return `<div class="libhead"><span class="cap">Patterns</span><span class="lcdchip">${patName(cur)} · ${V.len} steps${ext && ck != null ? " · K" + nn(ck) : ""}${V.queued != null && V.queued !== cur ? " → " + patName(V.queued) : ""}</span><span class="note">8 banks × 16. ${V.playing ? "Playing: a new pattern starts at the pattern end, or at STOP." : "Stopped: a click switches at once."}</span>${helpDot("Arrows move · A–H jump to a bank · Enter queues · Shift+click or Now switches now · Delete clears · drag a slot onto another to copy · Cmd+Z undoes a paste or clear · Esc closes")}<button class="libx" data-la="close" aria-label="Close" title="Close (Esc)">${rowIcon("close")}</button></div>
 <div class="libacts"><div class="grp"><span class="ilab">Slot ${patName(p)}</span><button data-la="go"${dis(p === cur && V.queued == null)} title="${PTIP.go} (Enter)">${V.playing ? "Queue" : "Go"}</button><button data-la="now"${dis(p === cur && V.queued == null)} title="${PTIP.now}">Now</button>
  <button class="ikey" data-la="copy" aria-label="Copy"${dis(!loaded)} title="Copy: ${PTIP.copy} (Cmd+C)">${rowIcon("copy")}</button><button class="ikey" data-la="paste" aria-label="Paste"${dis(V.clipboard.pattern == null || !loaded)} title="Paste: ${V.clipboard.pattern != null ? "Paste " + patName(V.clipboard.pattern) + ". " : "Copy a pattern first. "}${PTIP.paste} (Cmd+V)">${rowIcon("paste")}</button><button class="ikey danger" data-la="clear" aria-label="Clear"${dis(!hasPat(p))} title="Clear: ${PTIP.clear} (Delete)">${rowIcon("clear")}</button></div></div>
 <div class="libgrid pats" aria-label="128 patterns">${rows}</div>
 <div class="libfoot"><span class="fw" title="${PTIP.go}">Queued = blinking</span></div>`;
}
/* The library is redrawn when what it shows changed: its markup is the value compared. */
function drawLib(focus) {
	if (!LIB.open || LIB.drag) return; const html = LIB.open === "kit" ? drawKitLib() : drawPatLib(), pop = $("#libpop"), had = focus || pop.contains(document.activeElement);
	if (html === LIB.html && pop.firstChild && pop.dataset.kind === LIB.open) { if (focus && !pop.contains(document.activeElement)) libFocus(); return; }
	/* a slot that arrives while a name is typed redraws the list: the text and the caret stay */
	const was = LIB.renaming != null && LIB.renaming === LIB.typed ? $("#lsin") : null, typed = was && [was.value, was.selectionStart, was.selectionEnd];
	LIB.html = html; LIB.typed = LIB.renaming;
	pop.innerHTML = html; pop.dataset.kind = LIB.open; pop.setAttribute("aria-label", LIB.open === "kit" ? "Kit library" : "Pattern chooser");
	const inp = $("#lsin"); if (inp) { inp.focus({ preventScroll: true }); if (typed) { inp.value = typed[0]; inp.setSelectionRange(typed[1], typed[2]); } else inp.select(); return; } if (had) libFocus();
}
function libFocus() {
	const pop = $("#libpop"), el = pop.querySelector(".ls[aria-selected=true]"); if (!el) return; el.focus({ preventScroll: true });
	if (pop.scrollHeight > pop.clientHeight) { const a = el.getBoundingClientRect(), b = pop.getBoundingClientRect(); if (a.top < b.top) pop.scrollTop -= b.top - a.top + 8; else if (a.bottom > b.bottom) pop.scrollTop += a.bottom - b.bottom + 8; }
}
function placeLib() { const pop = $("#libpop"), r = $(".lcdpanel").getBoundingClientRect(), top = Math.max(16, r.bottom + 8); pop.style.top = (top + scrollY) + "px"; pop.style.maxHeight = Math.max(240, innerHeight - top - 12) + "px"; pop.style.left = Math.max(16, (document.documentElement.clientWidth - pop.offsetWidth) / 2 + scrollX) + "px"; }
function openLib(kind) { closePicker(); closeK(); if (LIB.open) closeLib(false); LIB.open = kind; LIB.sel = kind === "kit" ? V.kit : (V.queued ?? V.pat); LIB.renaming = null; $("#libpop").hidden = false; drawLib(); placeLib(); libFocus(); $(kind === "kit" ? "#kitf" : "#pat").setAttribute("aria-expanded", "true"); }
function closeLib(back) { if (!LIB.open) return; const k = LIB.open; LIB.open = null; LIB.html = ""; LIB.renaming = null; LIB.drag = null; $("#libpop").hidden = true; const t = $(k === "kit" ? "#kitf" : "#pat"); t.setAttribute("aria-expanded", "false"); Shelf.mark(); if (back) t.focus(); }
function toggleLib(kind) { LIB.open === kind ? closeLib(false) : openLib(kind); }
addEventListener("resize", () => { if (LIB.open) placeLib(); });

/* ----- kit actions: machine commands (load, save) and slot writes (the rest, undoable) ----- */
/* Enter on the current kit reloads it (the plug-in says when there is nothing to reload) */
function kitLoad(k) { if (k === V.kit) kitReload(); else cmd("kitLoad", { k }); }
function kitSaveAs(k) { if (k === V.kit) saveKit(); else cmd("kitSaveAs", { k }); }
function kitCopy(k) { cmd("kitCopy", { k }); }
function kitPut(k, from, verb) {
	if (from === k) { toast("That is the same slot."); return; }
	if (verb === "Paste") cmd("kitPaste", { k }); else cmd("kitCopyTo", { from, to: k });
}
function kitPaste(k) { if (V.clipboard.kit == null) { toast("Copy a kit first."); return; } kitPut(k, V.clipboard.kit, "Paste"); }
function kitClear(k) {
	if (kitEmpty(k) && k !== V.kit) { toast(kitName(k) + " is already empty."); return; }
	cmd("kitClear", { k });
}
function kitReload() { cmd("reloadKit"); }
function startRename(k) { if (LIB.open !== "kit" || !kitLoaded(k)) return; LIB.sel = k; LIB.renaming = k; drawLib(true); }
/* the kit that plays is renamed in the working kit (kitName); a stored slot's dump is written back (kitRename) */
function finishRename(ok) {
	const k = LIB.renaming; if (k == null) return;
	const v = ($("#lsin")?.value || "").toUpperCase().replace(KBAD, "").slice(0, 16).trimEnd(); LIB.renaming = null;
	if (ok && v !== kDisp(k)) cmd(k === V.kit ? "kitName" : "kitRename", { k, name: v });
	drawLib(true);
}
/* ----- pattern actions ----- */
function patCopy(p) { cmd("patCopy", { p }); }
function patPut(p, from, verb) {
	if (from === p) { toast("That is the same slot."); return; }
	if (verb === "Paste") cmd("patPaste", { p }); else cmd("patCopyTo", { from, to: p });
}
function patPaste(p) { if (V.clipboard.pattern == null) { toast("Copy a pattern first."); return; } patPut(p, V.clipboard.pattern, "Paste"); }
function patClear(p) {
	if (!hasPat(p)) { toast(patName(p) + " is already empty."); return; }
	cmd("patClear", { p });
}
function patGo(p, now) { LIB.sel = p; if (p === V.pat && V.queued == null) { drawLib(true); return; } if (now) cmd("select", { p, now: true }); else goPattern(p); drawLib(true); }
function libAct(a) {
	const k = LIB.sel, kit = LIB.open === "kit";
	({ close: () => closeLib(true), save: () => saveKit(), saveas: () => kitSaveAs(k), reload: kitReload, undokit: () => cmd("loadUndoKit", {}), rename: () => startRename(k),
		copy: () => kit ? kitCopy(k) : patCopy(k), paste: () => kit ? kitPaste(k) : patPaste(k), clear: () => kit ? kitClear(k) : patClear(k), go: () => patGo(k, false), now: () => patGo(k, true) })[a]?.();
}

/* what the library shows is the documents' and the machine's */
Bridge.onMessage(m => {
	if (m.type === "doc" || m.type === "machine" || m.type === "telemetry") Beat.follow();
	if ((LIB.open || Shelf.open) && (m.type === "doc" || m.type === "machine")) setTimeout(() => { drawLib(); Shelf.draw(); }, 30);
});

/* ----- New beat and Duplicate (deskBeat.js) ----- */
/* a kit that can be taken: no machine on any track, and no pattern with trigs plays it */
const kitFree = k => { const d = Docs.kits[k]; return !!d && k !== currentKitSlot() && d.tracks.every(t => t.machine === "GND-EMPTY") && !Object.keys(Docs.patterns).some(p => Docs.patterns[p].kit === k && hasPat(+p)); };
Beat.connect({ kits: 64, name: 16, loadOp: "kitLoad",
	now: () => ({ pat: playingPatternOf(Docs), queued: V.queued, playing: V.playing, kit: currentKitSlot(), edited: V.kitState === "edited", links: V.mode === "EXTENDED", undo: V.undoCount, waiting: 0 }),
	pattern: p => ({ loaded: !!Docs.patterns[p], has: hasPat(p) }), kit: k => ({ loaded: kitLoaded(k), free: kitFree(k), name: kDisp(k) }),
	settled: (kind, slot) => !["pending", "tracked"].includes(Docs.sources[kind + ":" + slot]), settle: () => 40, mark: () => JSON.stringify(workingKitOf(Docs)?.doc), say: toast, changed: () => { V = view(); redraw(); Shelf.draw(); } });
Keys.bind({ id: "new-beat", short: "New beat", scope: "any", keys: ["N"], code: "KeyN", group: "Anywhere", does: "New beat: the next free pattern, with a kit of its own", when: () => !!V.loaded, run: () => Shelf.beat(false) });
Keys.bind({ id: "duplicate-pattern", short: "Duplicate pattern", scope: "any", keys: ["N"], code: "KeyN", mod: "alt", group: "Anywhere", does: "Duplicate: the pattern and its kit into the next free pattern, which plays on from the pattern's end", when: () => !!V.loaded, run: () => Shelf.beat(true) });

/* ----- the shelf under the top bar (deskShelf.js): the same slots and the same commands, 16 patterns and 16 kits at a time ----- */
Shelf.connect({ kits: 64, ready: () => !!V.loaded,
	now: () => ({ pat: playingPatternOf(Docs), queued: V.queued, playing: V.playing, song: V.songMode === true, kit: V.kit, edited: V.kitState === "edited" }),
	pattern(p) {
		const d = Docs.patterns[p], steps = Array(16).fill(false); if (d) for (const t of d.tracks) for (const s of t.trigs) if (s < 16) steps[s] = true;
		return { name: patName(p), loaded: !!d, has: hasPat(p), len: d ? patLen(p) : 16, kit: d && V.mode === "EXTENDED" ? d.kit : null, steps };
	},
	kit: k => ({ name: kDisp(k), loaded: kitLoaded(k), empty: kitEmpty(k) }),
	goPattern: (p, now) => { if (now) cmd("select", { p, now: true }); else goPattern(p); },
	loadKit: k => kitLoad(k), saveKit: () => saveKit(), all: kind => toggleLib(kind), resized: () => { redraw(); alignLock(); },
	tips: { now: escH(PTIP.now), save: escH(KTIP.save), kit: "Over unsaved edits the editor asks first" } });

/* ----- mouse ----- */
document.addEventListener("click", e => {
	if (e.target.closest?.("#kitPrev, #kitNext")) { e.stopImmediatePropagation(); if (V.loaded) kitLoad((V.kit + (e.target.closest("#kitNext") ? 1 : -1) + 64) % 64); return; }	/* I-041: the KIT field's ‹ › load the previous / next of the 64 kits as a click in the chooser does */
	if (e.target.closest?.("#kitf")) { e.stopImmediatePropagation(); Shelf.press("kit", e); return; }
	if (e.target.closest?.("#pat")) { e.stopImmediatePropagation(); Shelf.press("pat", e); return; }
	/* review 1 (B-094): every modal locks: a click outside the library no longer closes it (Esc, its close key) */
}, true);
document.addEventListener("click", e => {
	if (!LIB.open || !$("#libpop").contains(e.target) || e.target.closest?.("#lsin")) return;
	const a = e.target.closest("[data-la]"); if (a) { if (!a.disabled) libAct(a.dataset.la); return; }
	/* a click loads the slot at once (LOAD KIT; the plug-in asks first over unsaved edits); the current
	   kit is only selected (Reload, or Enter, reloads it); Alt+click selects without loading */
	const ks = e.target.closest("[data-ks]"); if (ks) {
		const k = +ks.dataset.ks, plain = !e.altKey && !Modifiers.cmd(e) && !e.ctrlKey; if (LIB.renaming != null) finishRename(true);
		/* the name of the slot that is selected already: typed in place (EMPTY is no name: that click loads the slot) */
		if (plain && k === LIB.sel && e.target.closest(".lsn") && (k === V.kit || !ks.classList.contains("empty")) && $("#dlg").hidden) { startRename(k); return; }
		LIB.sel = k; drawLib(true);
		if (k !== V.kit && plain && e.detail < 2) kitLoad(k);
		return;
	}
	const ps = e.target.closest("[data-ps]"); if (ps) { patGo(+ps.dataset.ps, e.shiftKey); return; }
	const lb = e.target.closest("[data-lb]"); if (lb) { LIB.sel = +lb.dataset.lb * 16 + (LIB.sel & 15); drawLib(true); }
});
/* the first click has loaded the slot: double-click renames it (unless the plug-in is asking) */
document.addEventListener("dblclick", e => { const ks = e.target.closest("#libpop [data-ks]"); if (ks && !e.target.closest("#lsin") && $("#dlg").hidden) startRename(+ks.dataset.ks); });
document.addEventListener("input", e => { if (e.target.id !== "lsin") return; const i = e.target, c = i.selectionStart, v = i.value.toUpperCase().replace(KBAD, "").slice(0, 16); if (v !== i.value) { i.value = v; i.setSelectionRange(Math.min(c, v.length), Math.min(c, v.length)); } });
document.addEventListener("focusout", e => { if (e.target.id === "lsin" && LIB.renaming != null) setTimeout(() => { if (document.activeElement?.id !== "lsin") finishRename(true); }, 0); });
document.addEventListener("dragstart", e => { const s = e.target.closest?.("#libpop .ls[data-ks],#libpop .ls[data-ps]"); if (!s) return; LIB.drag = { kit: "ks" in s.dataset, v: +(s.dataset.ks ?? s.dataset.ps) }; s.classList.add("dragging"); e.dataTransfer.effectAllowed = "copy"; try { e.dataTransfer.setData("text/plain", String(LIB.drag.v)); } catch (_) { } });
const libTarget = el => el.closest?.(LIB.drag?.kit ? "#libpop [data-ks]" : "#libpop [data-ps]");
document.addEventListener("dragover", e => { if (!LIB.drag) return; const t = libTarget(e.target); $$("#libpop .ls.over").forEach(x => x !== t && x.classList.remove("over")); if (!t) return; e.preventDefault(); e.dataTransfer.dropEffect = "copy"; t.classList.add("over"); });
document.addEventListener("drop", e => {
	if (!LIB.drag) return; const t = libTarget(e.target), d = LIB.drag; LIB.drag = null; if (!t) return; e.preventDefault(); const to = +(t.dataset.ks ?? t.dataset.ps); LIB.sel = to;
	if (d.kit) kitPut(to, d.v, "Copy"); else patPut(to, d.v, "Copy"); drawLib(true);
});
document.addEventListener("dragend", () => { if (!LIB.drag && !$$("#libpop .dragging").length) return; LIB.drag = null; drawLib(true); });

/* ----- keyboard (capture, so the panel owns its keys while it is open) ----- */
[["Enter on KIT or the pattern", "", "Open the shelf: 16 patterns and 16 kits under the top bar (Alt: the kit library / pattern chooser)"], ["Arrows", "", "Move (kits: without loading)"], ["Enter", "", "Kits: load (a click loads too). Patterns: queue"],
 ["A–H", "", "Patterns: jump to a bank"], ["F2", "", "Kits: rename (or click the selected kit's name)"], ["Delete", "", "Clear the slot"],
 ["C / V", "cmd", "Copy / paste the slot"], ["Z", "cmd", "Undo a paste, clear or rename"], ["Escape", "", "Close"]]
	.forEach(([k, m, d], i) => Keys.bind({ id: ["lib-open", "lib-move", "lib-load", "lib-bank", "lib-rename", "lib-clear", "lib-copy-paste", "lib-undo", "lib-close"][i], scope: "library", keys: [k], mod: m, group: "Kit library, pattern chooser", does: d }));
document.addEventListener("keydown", e => {
	if (!LIB.open) { if (e.key === "Enter" && (e.target.id === "kitf" || e.target.id === "pat")) { e.preventDefault(); e.stopImmediatePropagation(); Shelf.press(e.target.id === "kitf" ? "kit" : "pat", e, true); } return; }
	if (!$("#dlg").hidden) return;
	if (e.target.id === "lsin") { if (e.key === "Enter" || e.key === "Escape") { e.preventDefault(); finishRename(e.key === "Enter"); } e.stopImmediatePropagation(); return; }
	if (e.key === "Enter" && e.target.closest?.("#libpop button:not(.ls)")) { e.stopImmediatePropagation(); return; }	/* a button's own: Enter presses it */
	const mod = Modifiers.cmd(e), kit = LIB.open === "kit", n = kit ? 64 : 128, cols = 16, key = e.key; let h = true;
	if (key === "Escape") closeLib(true);
	else if (!mod && !e.altKey && /^Arrow/.test(key)) { LIB.sel = (LIB.sel + { ArrowLeft: -1, ArrowRight: 1, ArrowUp: -cols, ArrowDown: cols }[key] + n) % n; drawLib(true); }
	else if (key === "Enter") { if (kit) kitLoad(LIB.sel); else patGo(LIB.sel, false); }
	else if (key === "F2" && kit) startRename(LIB.sel);
	else if (key === "Delete" || key === "Backspace") (kit ? kitClear : patClear)(LIB.sel);
	else if (mod && (key === "c" || key === "C")) (kit ? kitCopy : patCopy)(LIB.sel);
	else if (mod && (key === "v" || key === "V")) (kit ? kitPaste : patPaste)(LIB.sel);
	else if (mod && (key === "z" || key === "Z")) { if (e.shiftKey) cmd("redo"); else undoLast(); }
	else if (!kit && !mod && !e.altKey && /^[a-h]$/i.test(key)) { LIB.sel = "abcdefgh".indexOf(key.toLowerCase()) * 16 + (LIB.sel & 15); drawLib(true); }
	else h = false;
	if (h) { e.preventDefault(); e.stopImmediatePropagation(); }
}, true);
