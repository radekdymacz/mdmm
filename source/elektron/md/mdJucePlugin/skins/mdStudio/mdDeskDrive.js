"use strict";
/* The Machinedrum's +Drive (the engine menu's +DRIVE…): a storage drive kept in the project, as the plug-in says it is
   (plusDrive: offered, this firmware works with one; present, bytes; text: how a change went; busy: one is being made,
   stopFirst: it waits for STOP; snapshots, banks: the used slots; snapshot, bank: what the machine works on). Only OS 1.63
   works with one: on X.14 a project's drive can be saved to a file or removed.
   The panel (#drivepop) shows both lists: a click selects a slot, a click on the name of the selected one edits it in
   place (Enter or a click elsewhere keeps it, Escape does not), the keys above the list work on the selected slot
   (plusDriveSlot). "Machine's screen" shows the machine's own +Drive screens instead of the lists: the plug-in sends its LCD then
   (panelScreen, the "lcd" messages) and its keys are the panel's (panelKey). */
const DRIVE_SLOTS = 128, DRIVE_COLS = 4, DRIVE_NAME = 8;
const Drive = { offered: false, present: false, bytes: 0, busy: false, stopFirst: false, snapshots: null, banks: null, snapshot: -1, bank: -1,
	list: "snapshots", sel: { snapshots: 0, banks: 0 }, clip: null, naming: null, fresh: -1, screen: false, bits: null, seen: "" };
const driveOpen = () => !$("#drivepop").hidden;
const driveSize = b => b >= 1048576 ? (b / 1048576).toFixed(1) + " MB" : Math.round(b / 1024) + " KB";
const driveNo = i => String(i + 1).padStart(3, "0");
const driveEsc = s => String(s).replace(/[&<>"]/g, c => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c]));
const driveClean = v => String(v).toUpperCase().replace(/[^A-Z0-9 \-.\/+&!?'#*():]/g, "").slice(0, DRIVE_NAME);
const driveSnaps = () => Drive.list === "snapshots";
const driveSlot = i => (Drive[Drive.list] || []).find(s => s.slot === i);
const driveCur = () => driveSnaps() ? Drive.snapshot : Drive.bank;
const driveSel = () => Drive.sel[Drive.list];
const driveWorks = () => Drive.offered && Drive.present && !Drive.busy;
const driveCmd = (what, more = {}) => cmd("plusDriveSlot", { do: what, list: Drive.list, slot: driveSel(), ...more });

function renderDriveMenu() {
	const o = document.querySelector('#engsel option[value="plusDrive"]'); if (!o) return;
	o.hidden = !(Drive.offered || Drive.present) || V.caps.engine === "hw";
	if (o.hidden && driveOpen()) closeDrive();
}
function openDrive() {
	const pop = $("#drivepop"); if (!pop.hidden) return;
	for (const [list, cur] of [["snapshots", Drive.snapshot], ["banks", Drive.bank]]) if (cur >= 0) Drive.sel[list] = cur;
	drawDrive(); pop.hidden = false; focusDrive();
}
function closeDrive() {
	const pop = $("#drivepop"); if (pop.hidden) return;
	finishDriveName(true);
	pop.hidden = true; showDriveScreen(false);
}
function showDriveScreen(on) {
	if (Drive.screen === on) return;
	Drive.screen = on; Drive.bits = null; cmd("panelScreen", { on });
}

function driveNote() {
	const used = `${driveSize(Drive.bytes)} used.`;
	if (!Drive.present) return "This project has no +Drive.";
	return Drive.offered ? `${used} The drive is saved with the project.` : `${used} It needs OS 1.63, but stays in the project.`;
}
const driveBusy = () => Drive.stopFirst ? "Ready. It takes over when you press STOP." : Drive.busy ? "Getting it ready. The machine plays on." : "";
const DRIVE_OLDER = "Earlier versions can't open a project with a +Drive. Remove it and save before you go back.";
const DRIVE_KEYS = [["snapshots", "Snapshots", ""], ["sampleBanks", "Sample banks", ""], ["left", "◀", "Left"], ["up", "▲", "Up"], ["down", "▼", "Down"], ["right", "▶", "Right"], ["enter", "ENTER/YES", ""], ["exit", "EXIT/NO", ""]];
const driveDis = c => c ? " disabled" : "";

function driveSlotHtml(i) {
	const s = driveSlot(i), cur = i === driveCur() && !!s, sel = i === driveSel(), n = Drive.naming;
	const what = driveSnaps() ? "Snapshot" : "Sample bank";
	const tip = !s ? `${what} ${driveNo(i)}: empty` : `${what} ${driveNo(i)} ${driveEsc(s.name)}${cur ? ", the one the machine works on" : ""}${s.locked ? ", locked" : ""}. Click selects it; `
		+ `${s.locked ? "unlock it to rename it" : "click the name again to change it"}.`;
	const name = n && n.slot === i && n.list === Drive.list
		? `<input class="lsin" id="drivein" data-esc="own" maxlength="${DRIVE_NAME}" value="${driveEsc(n.text)}" aria-label="Name, up to ${DRIVE_NAME} characters" spellcheck="false" autocomplete="off">`
		: `<span${s && !s.locked ? ' data-drivename="1"' : ""}>${s ? driveEsc(s.name) || "(no name)" : "EMPTY"}</span>`;
	return `<button class="ls${s ? "" : " empty"}${cur ? " cur" : ""}" role="option" data-driveslot="${i}" aria-selected="${sel}" tabindex="${sel ? 0 : -1}" title="${tip}">`
		+ `<span class="lsh"><b>${driveNo(i)}</b></span><span class="lsn">${name}</span>${s && (s.locked || cur) ? `<em class="drivemark">${[cur ? "IN USE" : "", s.locked ? "LOCKED" : ""].filter(Boolean).join(" · ")}</em>` : ""}</button>`;
}
function driveActs() {
	const s = driveSlot(driveSel()), snaps = driveSnaps(), off = !driveWorks(), c = Drive.clip && Drive.clip.list === Drive.list ? Drive.clip : null;
	const b = (a, t, dis, tip, cls = "") => `<button${cls ? ` class="${cls}"` : ""} data-driveact="${a}"${driveDis(off || dis)} title="${tip}">${t}</button>`;
	return `<span class="sgrp">${b("load", "Load", !s, snaps ? "The machine takes the snapshot: its kits, patterns, songs and settings (Enter)" : "The machine plays the samples of this bank (Enter)")}`
		+ (snaps ? b("save", "Save here", s && s.locked, "Everything in the machine now goes into this snapshot", "cream") : "") + "</span>"
		+ `<span class="sgrp">${b("copy", "Copy", !s, "Copy the slot")}${b("paste", "Paste", !c || c.slot === driveSel() || (s && s.locked), c ? `Paste ${driveNo(c.slot)} here` : "Copy a slot first")}`
		+ b("lock", s && s.locked ? "Unlock" : "Lock", !s, "A locked slot cannot be saved to, renamed or cleared")
		+ b("clear", "Clear", !s || s.locked, "Empty the slot (Delete)", "danger") + "</span>";
}
function driveLists() {
	if (!Drive.present || !Drive.offered) return "";
	if (!Drive.snapshots) return Drive.busy ? "" : '<p class="note">The lists appear when the drive is ready.</p>';
	const n = driveSnaps() ? "snapshots" : "sample banks";
	return `<div class="drivebar"><span class="seg" role="group" aria-label="List">${[["snapshots", "Snapshots"], ["banks", "Sample banks"]].map(([l, t]) => `<button data-drivelist="${l}" aria-pressed="${l === Drive.list}">${t}</button>`).join("")}</span><span class="driveacts">${driveActs()}</span></div>
<div class="libgrid drivegrid" role="listbox" aria-label="${DRIVE_SLOTS} ${n}">${Array.from({ length: DRIVE_SLOTS }, (_, i) => driveSlotHtml(i)).join("")}</div>`;
}
const driveScreen = () => `<div class="bootlcd drivelcd"><canvas id="drivelcd" width="128" height="64" aria-label="The machine's own screen"></canvas></div>
<div class="btnrow drivekeys">${DRIVE_KEYS.map(([k, t, l]) => `<button data-drivekey="${k}"${l ? ` aria-label="${l}"` : ""}>${t}</button>`).join("")}</div>`;
function drawDrive() {
	const pop = $("#drivepop"), top = pop.querySelector?.(".drivegrid")?.scrollTop, busy = driveBusy();
	pop.innerHTML = `<div class="libhead"><span class="cap">+Drive</span><span class="note">${driveNote()}</span><button class="libx" data-drive="close" aria-label="Close">✕</button></div>
<div class="btnrow">${Drive.present ? `<button data-drive="save">Save to file…</button>` : `<button class="cream" data-drive="create"${driveDis(!Drive.offered || Drive.busy)}>Create +Drive</button>`}<button data-drive="load"${driveDis(!Drive.offered || Drive.busy)}>Load from file…</button>${Drive.present ? `<button class="danger" data-drive="remove"${driveDis(Drive.busy)}>Remove…</button>` : ""}${Drive.present && Drive.offered ? `<button data-drive="screen" aria-pressed="${Drive.screen}">${Drive.screen ? "Back to the lists" : "Machine's screen"}</button>` : ""}<span class="lcdchip drivebusy" role="status"${busy ? "" : " hidden"}>${busy}</span></div>
${Drive.screen ? driveScreen() : driveLists()}
<p class="note">${DRIVE_OLDER}</p>`;
	if (top) pop.querySelector(".drivegrid")?.scrollTo?.(0, top);
	drawDriveLcd();
	const inp = $("#drivein");
	if (inp && Drive.naming) { inp.focus({ preventScroll: true }); if (Drive.naming.fresh) inp.select(); else inp.setSelectionRange(inp.value.length, inp.value.length); }
}
/* the selected slot has the focus, and is in view */
function focusDrive() {
	const el = document.querySelector("#drivepop [data-driveslot][aria-selected=true]"), g = el?.closest(".drivegrid"); if (!el) return;
	el.focus({ preventScroll: true });
	const a = el.getBoundingClientRect(), b = g.getBoundingClientRect();
	if (a.top < b.top) g.scrollTop -= b.top - a.top + 4; else if (a.bottom > b.bottom) g.scrollTop += a.bottom - b.bottom + 4;
}
function drawDriveLcd() {
	const c = $("#drivelcd"); if (!c) return;
	const g = c.getContext("2d"), css = getComputedStyle(document.documentElement);
	g.fillStyle = css.getPropertyValue("--lcd").trim(); g.fillRect(0, 0, 128, 64);
	if (!Drive.bits) return;
	g.fillStyle = css.getPropertyValue("--ink").trim();
	for (let y = 0; y < 64; y++) for (let x = 0; x < 128; x++) if (Drive.bits[y * 16 + (x >> 3)] & (0x80 >> (x & 7))) g.fillRect(x, y, 1, 1);
}

/* ----- a name, edited in its slot ----- */
function startDriveName(i) {
	const s = driveSlot(i); if (!s || s.locked || !driveWorks()) return;
	Drive.sel[Drive.list] = i; Drive.naming = { list: Drive.list, slot: i, text: s.name, fresh: true };
	drawDrive();
}
function finishDriveName(keep) {
	const n = Drive.naming; if (!n) return;
	const v = driveClean($("#drivein")?.value ?? n.text).trim(), s = (Drive[n.list] || []).find(x => x.slot === n.slot);
	Drive.naming = null;
	if (keep && v && s && v !== s.name) { s.name = v; cmd("plusDriveSlot", { do: "rename", list: n.list, slot: n.slot, name: v }); }
	if (driveOpen()) { drawDrive(); focusDrive(); }
}

/* ----- the keys above the list ----- */
const driveDo = {
	load() {
		const s = driveSlot(driveSel()); if (!s) return;
		if (!driveSnaps()) { driveCmd("load"); return; }
		const cur = driveSlot(Drive.snapshot), save = cur && !cur.locked && cur.slot !== s.slot;
		ask(`<b>Load ${driveNo(s.slot)} ${driveEsc(s.name)}</b><br>The snapshot replaces every kit, pattern, song and setting in the machine${save ? `. Save and load first keeps them in ${driveNo(cur.slot)} ${driveEsc(cur.name)}.` : ", and playback stops."}`,
			[...(save ? [["Save and load", "cream", () => { cmd("plusDriveSlot", { do: "save", list: "snapshots", slot: cur.slot }); driveCmd("load"); }]] : []),
				["Load", "danger", () => driveCmd("load")], ["Cancel", save ? "" : "cream", () => { }]]);
	},
	save() {
		const i = driveSel(), s = driveSlot(i), go = () => { Drive.fresh = s ? -1 : i; driveCmd("save", s ? {} : { name: "SNAP" + driveNo(i) }); };
		if (s && s.locked) return;
		if (!s || i === Drive.snapshot) { go(); return; }
		ask(`<b>Save in ${driveNo(i)} ${driveEsc(s.name)}</b><br>What the machine holds now replaces this snapshot.`, [["Replace", "danger", go], ["Cancel", "cream", () => { }]]);
	},
	copy() { if (driveSlot(driveSel())) { Drive.clip = { list: Drive.list, slot: driveSel() }; drawDrive(); focusDrive(); } },
	paste() {
		const c = Drive.clip, to = driveSel(), s = driveSlot(to); if (!c || c.list !== Drive.list || c.slot === to || !driveSlot(c.slot) || (s && s.locked)) return;
		const go = () => cmd("plusDriveSlot", { do: "copy", list: c.list, slot: c.slot, to });
		if (!s) { go(); return; }
		ask(`<b>Paste into ${driveNo(to)} ${driveEsc(s.name)}</b><br>The copy of ${driveNo(c.slot)} ${driveEsc(driveSlot(c.slot).name)} replaces it.`, [["Replace", "danger", go], ["Cancel", "cream", () => { }]]);
	},
	lock() { const s = driveSlot(driveSel()); if (s) driveCmd(s.locked ? "unlock" : "lock"); },
	clear() {
		const s = driveSlot(driveSel()); if (!s || s.locked) return;
		ask(`<b>Clear ${driveNo(s.slot)} ${driveEsc(s.name)}</b><br>${driveSnaps() ? "The snapshot" : "The sample bank"} is deleted from the drive. This cannot be undone.`, [["Clear", "danger", () => driveCmd("clear")], ["Cancel", "cream", () => { }]]);
	}
};
const driveAct = {
	close: closeDrive,
	save: () => cmd("plusDriveFile", { save: true }),
	create: () => cmd("plusDrive", { do: "create" }),
	screen() { showDriveScreen(!Drive.screen); drawDrive(); },
	load() {
		if (!Drive.present) { cmd("plusDriveFile", { save: false }); return; }
		ask("<b>Load a +Drive</b><br>The file replaces the +Drive of this project with all it holds. Save to file… first keeps a copy.",
			[["Load…", "danger", () => cmd("plusDriveFile", { save: false })], ["Cancel", "cream", () => { }]]);
	},
	remove() {
		ask("<b>Remove the +Drive</b><br>Its snapshots and sample banks are deleted from this project. This cannot be undone. Save to file… first keeps a copy.",
			[["Remove", "danger", () => cmd("plusDrive", { do: "remove" })], ["Cancel", "cream", () => { }]]);
	}
};
function clickDrive(e) {
	if (e.target.closest("#drivein")) return true;
	const at = k => e.target.closest(`[data-${k}]`);
	const slot = at("driveslot"); if (slot) {
		const i = +slot.dataset.driveslot, again = i === driveSel() && !Drive.naming && !!at("drivename");
		if (Drive.naming) finishDriveName(true);
		if (again) { startDriveName(i); return true; }
		Drive.sel[Drive.list] = i; drawDrive(); focusDrive(); return true;
	}
	const l = at("drivelist"); if (l) { finishDriveName(true); Drive.list = l.dataset.drivelist; drawDrive(); return true; }
	const o = at("driveact"); if (o) { finishDriveName(true); if (!o.disabled) driveDo[o.dataset.driveact](); return true; }
	const k = at("drivekey"); if (k) { cmd("panelKey", { key: k.dataset.drivekey }); return true; }
	const a = at("drive"); if (a) { driveAct[a.dataset.drive](); return true; }
	return false;
}
if (typeof document !== "undefined" && document.addEventListener) {
	document.addEventListener("keydown", e => {
		if (e.target.id === "drivein") {
			if (e.key === "Enter" || e.key === "Escape") { e.preventDefault(); finishDriveName(e.key === "Enter"); }
			e.stopImmediatePropagation(); return;
		}
		if (!e.target.closest?.("#drivepop [data-driveslot]") || e.metaKey || e.ctrlKey || e.altKey) return;
		const d = { ArrowLeft: -1, ArrowRight: 1, ArrowUp: -DRIVE_COLS, ArrowDown: DRIVE_COLS }[e.key];
		if (d) { Drive.sel[Drive.list] = (driveSel() + d + DRIVE_SLOTS) % DRIVE_SLOTS; drawDrive(); focusDrive(); }
		else if (e.key === "Enter") { if (driveWorks()) driveDo.load(); }
		else if (e.key === "F2") startDriveName(driveSel());
		else if (e.key === "Delete" || e.key === "Backspace") { if (driveWorks()) driveDo.clear(); }
		else return;
		e.preventDefault(); e.stopImmediatePropagation();
	}, true);
	document.addEventListener("input", e => {
		if (e.target.id !== "drivein" || !Drive.naming) return;
		const i = e.target, at = i.selectionStart, v = driveClean(i.value);
		if (v !== i.value) { i.value = v; i.setSelectionRange(Math.min(at, v.length), Math.min(at, v.length)); }
		Drive.naming.text = v; Drive.naming.fresh = false;
	});
	document.addEventListener("focusout", e => {
		if (e.target.id === "drivein" && Drive.naming) setTimeout(() => { if (Drive.naming && document.activeElement?.id !== "drivein") finishDriveName(true); }, 0);
	});
}
Bridge.onMessage(m => {
	if (m.type === "plusDrive") {
		Object.assign(Drive, { offered: !!m.offered, present: !!m.present, bytes: m.bytes || 0, busy: !!m.busy, stopFirst: !!m.stopFirst,
			snapshots: m.snapshots || null, banks: m.banks || null, snapshot: m.snapshot ?? -1, bank: m.bank ?? -1 });
		if (m.text) toast(m.text);
		renderDriveMenu();
		if (!driveOpen()) return;
		/* while the drive fills only its size changes: the slots (and the focus on one) stay */
		const { offered, present, busy, stopFirst, snapshots, banks, snapshot, bank } = Drive, seen = JSON.stringify([offered, present, busy, stopFirst, snapshots, banks, snapshot, bank]);
		if (seen === Drive.seen) { $("#drivepop .note").textContent = driveNote(); return; }
		Drive.seen = seen;
		const focused = !!document.activeElement?.closest?.("#drivepop [data-driveslot]") && !Drive.naming;
		if (!present) showDriveScreen(false);
		/* a new snapshot has a name of the editor's: it can be typed over at once */
		const fresh = Drive.fresh; if (fresh >= 0 && driveSnaps() && driveSlot(fresh)) { Drive.fresh = -1; if (fresh === driveSel()) { startDriveName(fresh); return; } }
		drawDrive(); if (focused) focusDrive();
	}
	else if (m.type === "machine") renderDriveMenu();
	else if (m.type === "lcd" && m.bits && driveOpen()) { Drive.bits = Uint8Array.from(atob(m.bits), ch => ch.charCodeAt(0)); drawDriveLcd(); }
});
