"use strict";
/* The Machinedrum's +Drive (the engine menu's +DRIVE…): a storage drive kept in the project, as the plug-in says it is
   (plusDrive: offered, this firmware works with one; present, bytes; text: how a file went). Only OS 1.63 works with one:
   on X.14 a project's drive can be saved to a file or removed. The panel (#drivepop) creates, loads, saves and removes it,
   and works the machine's own +Drive screens: while it is open the plug-in sends the machine's LCD (panelScreen, the "lcd"
   messages) and its keys are the panel's (panelKey). What a snapshot loads changes the machine's whole memory, so the
   plug-in reads the documents again when the panel closes. */
const Drive = { offered: false, present: false, bytes: 0, bits: null };
const driveOpen = () => !$("#drivepop").hidden;
const driveSize = b => b >= 1048576 ? (b / 1048576).toFixed(1) + " MB" : Math.round(b / 1024) + " KB";
function renderDriveMenu() {
	const o = document.querySelector('#engsel option[value="plusDrive"]'); if (!o) return;
	o.hidden = !(Drive.offered || Drive.present) || V.caps.engine === "hw";
	if (o.hidden && driveOpen()) closeDrive();
}
function openDrive() {
	const pop = $("#drivepop"); if (!pop.hidden) return;
	Drive.bits = null; drawDrive(); pop.hidden = false;
	cmd("panelScreen", { on: true });
}
function closeDrive() {
	const pop = $("#drivepop"); if (pop.hidden) return;
	pop.hidden = true; cmd("panelScreen", { on: false });
}
function driveNote() {
	const used = `${driveSize(Drive.bytes)} used.`;
	if (!Drive.present) return "This project has no +Drive.";
	return Drive.offered ? `${used} The drive is saved with the project.` : `${used} It needs OS 1.63, but stays in the project.`;
}
const DRIVE_OLDER = "Earlier versions can't open a project with a +Drive. Remove it and save before you go back.";
const DRIVE_KEYS = [["left", "◀", "Left"], ["up", "▲", "Up"], ["down", "▼", "Down"], ["right", "▶", "Right"], ["enter", "ENTER/YES", ""], ["exit", "EXIT/NO", ""]];
function drawDrive() {
	const off = Drive.offered && Drive.present ? "" : " disabled";
	$("#drivepop").innerHTML = `<div class="libhead"><span class="cap">+Drive</span><span class="note">${driveNote()}</span><button class="libx" data-drive="close" aria-label="Close">✕</button></div>
<div class="bootlcd drivelcd"><canvas id="drivelcd" width="128" height="64" aria-label="The machine's own screen"></canvas></div>
<div class="btnrow drivekeys"><button data-drivekey="snapshots"${off}>Snapshots</button><button data-drivekey="sampleBanks"${off}>Sample banks</button>${DRIVE_KEYS.map(([k, t, l]) => `<button data-drivekey="${k}"${l ? ` aria-label="${l}"` : ""}${off}>${t}</button>`).join("")}</div>
<div class="btnrow">${Drive.present ? '<button data-drive="save">Save…</button>' : '<button class="cream" data-drive="create">Create +Drive</button>'}<button data-drive="load"${Drive.offered ? "" : " disabled"}>Load…</button>${Drive.present ? '<button class="danger" data-drive="remove">Remove…</button>' : ""}</div>
<p class="note">${DRIVE_OLDER}</p>`;
	drawDriveLcd();
}
function drawDriveLcd() {
	const c = $("#drivelcd"); if (!c) return;
	const g = c.getContext("2d"), css = getComputedStyle(document.documentElement);
	g.fillStyle = css.getPropertyValue("--lcd").trim(); g.fillRect(0, 0, 128, 64);
	if (!Drive.bits) return;
	g.fillStyle = css.getPropertyValue("--ink").trim();
	for (let y = 0; y < 64; y++) for (let x = 0; x < 128; x++) if (Drive.bits[y * 16 + (x >> 3)] & (0x80 >> (x & 7))) g.fillRect(x, y, 1, 1);
}
const driveAct = {
	close: closeDrive,
	save: () => cmd("plusDriveFile", { save: true }),
	create: () => cmd("plusDrive", { do: "create" }),
	load() {
		if (!Drive.present) { cmd("plusDriveFile", { save: false }); return; }
		ask("<b>Load a +Drive</b><br>The file replaces the +Drive of this project with all it holds, and the Machinedrum restarts. Save… first keeps a copy.",
			[["Load…", "danger", () => cmd("plusDriveFile", { save: false })], ["Cancel", "cream", () => { }]]);
	},
	remove() {
		ask("<b>Remove the +Drive</b><br>Its snapshots and sample banks are deleted from this project, and the Machinedrum restarts without a drive. This cannot be undone. Save… first keeps a copy.",
			[["Remove", "danger", () => cmd("plusDrive", { do: "remove" })], ["Cancel", "cream", () => { }]]);
	}
};
function clickDrive(e) {
	const k = e.target.closest("[data-drivekey]"); if (k) { cmd("panelKey", { key: k.dataset.drivekey }); return true; }
	const a = e.target.closest("[data-drive]"); if (a) { driveAct[a.dataset.drive](); return true; }
	return false;
}
Bridge.onMessage(m => {
	if (m.type === "plusDrive") {
		const had = Drive.present, worked = Drive.offered;
		Object.assign(Drive, { offered: !!m.offered, present: !!m.present, bytes: m.bytes || 0 });
		if (m.text) toast(m.text);
		renderDriveMenu();
		if (!driveOpen()) return;
		/* while the drive fills only its size changes: the keys (and the focus on one) stay */
		if (Drive.present !== had || Drive.offered !== worked) drawDrive(); else $("#drivepop .note").textContent = driveNote();
	}
	else if (m.type === "machine") renderDriveMenu();
	else if (m.type === "lcd" && m.bits && driveOpen()) { Drive.bits = Uint8Array.from(atob(m.bits), ch => ch.charCodeAt(0)); drawDriveLcd(); }
});
