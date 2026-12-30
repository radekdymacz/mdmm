"use strict";
/* The phone version: the project as one file with both machines, what is kept while it plays, and what an Undo takes back. */
const Project = {
	/* the file the computer's page writes and reads too (web/page/mdmmWeb.js): version 2, each machine as in a file of one */
	async file() {
		const machines2 = []; for (const m of machines) machines2.push(await m.project());
		return [`MD + MM ${Files.stamp()}${Files.EXT}`, machines[0].text({ format: Files.FORMAT, version: 2, machines: machines2 })];
	},
	saved: 0,
	async save() { say("SAVING", true); const ok = await Files.save(...await this.file()); if (ok) this.saved = Date.now(); say(ok ? "SAVED: BOTH MACHINES IN ONE FILE" : "NOT SAVED"); return ok; },
	/* what a file or a new project replaces is not brought back by Undo: asked first */
	replace(title, message, confirm, run) {
		askFirst(mc(), { title, message, alternatives: [{ label: "Save my work first" }], confirm, run: async v => {
			if (v >= 0 && !await this.save()) { say("NOT SAVED. NOTHING IS REPLACED"); return; }
			if (models.some(d => d.playing)) { await transport(false); await new Promise(r => setTimeout(r, 100)); }
			Sync.drop(); Beats.lead(null); Beats.steps = []; Beats.now = null;
			await run();
			models.forEach(d => { d.picked = null; });
			U.ms.forEach(s => Object.assign(s, { sel: -1, lane: -1, at: -1, bar: 0, note: null, bank: -1, kits: -1, chain: null, roll0: null, row: 0 }));
			Acts.close();
		} });
	},
	ago(t) { const s = Math.round((Date.now() - t) / 1000); return s < 5 ? "just now" : s < 60 ? `${s} seconds ago` : s < 3600 ? `${Math.round(s / 60)} min ago` : new Date(t).toLocaleTimeString([], { hour: "2-digit", minute: "2-digit" }); }
};
/* the words for a change: the display says them when Undo takes it back */
const Words = {
	/* what a desk says, for a display of two short lines: its first sentence, without the computer's words */
	short(t) { t = t.replace(/<[^>]+>/g, "").replace(/\s*\([^)]*\)/g, "").replace(/\bthe plug-in\b/gi, "mdmm").replace(/\bSysEx 0x[0-9A-F]+\s*/gi, ""); const s = t.split(/[.:;] |\.$/)[0].trim(); return s.length <= 46 ? s : s.slice(0, 45).replace(/\s+\S*$/, "") + "…"; },
	list: {
		trig: "TRIG", accent: "ACCENT", slide: "SLIDE", swingStep: "SWING", step: "NOTE", steps: "STEPS", lock: "LOCK", clearLane: "LOCKS CLEARED", clearLocks: "LOCKS CLEARED", clearSteps: "STEPS CLEARED", clearPattern: "PATTERN CLEARED", patClear: "PATTERN CLEARED",
		pasteSteps: "STEPS PASTED", copyStepsTo: "STEPS COPIED", rotate: "STEPS MOVED", doublePattern: "DOUBLE LENGTH", length: "LENGTH", totalLength: "LENGTH", speed: "SPEED", swing: "SWING", accentAmount: "ACCENT AMOUNT", transpose: "TRANSPOSE", arp: "ARP",
		param: "VALUE", params: "VALUES", level: "LEVEL", tweak: "ALL TRACKS", machine: "MACHINE", soundPut: "SOUND", clearSound: "SOUND CLEARED", lfo: "LFO", route: "OUTPUT", masterFx: "MASTER", kitName: "KIT NAME", trackPaste: "TRACK PASTED", trackClear: "TRACK CLEARED", revertTrack: "SOUND BACK",
		patPaste: "PATTERN PASTED", patCopyTo: "PATTERN COPIED", patternKit: "KIT OF THE PATTERN", kitPaste: "KIT PASTED", kitClear: "KIT CLEARED", kitCopyTo: "KIT COPIED", kitStarter: "SOUNDS", kitRename: "KIT NAME", saveKit: "KIT SAVED", kitSaveAs: "KIT SAVED",
		rowSet: "SONG ROW", rowInsert: "SONG ROW ADDED", rowDelete: "SONG ROW DELETED", rowMove: "SONG ROW MOVED", pasteRow: "SONG ROW PASTED", songPaste: "SONG PASTED", songClear: "SONG CLEARED", songRename: "SONG NAME", songCopyTo: "SONG COPIED", tempo: "TEMPO", set: "WORK FROM BEFORE THE RESTART"
	},
	of(d, c) {
		const w = this.list[c.op]; if (!w) return null;
		if (c.g && c.g === Take.g) return "RECORDING";	/* a take is one step */
		const t = typeof c.t === "number" ? ` TRACK ${c.t + 1}` : "", s = typeof c.s === "number" && t ? ` STEP ${c.s + 1}` : "";
		if ((c.op === "param" || c.op === "lock") && t) { const n = d.name(c.t, d.mm ? (c.page || 0) * 8 + c.i : c.i); return `${c.op === "lock" ? "LOCK " : ""}${n || "VALUE"},${s || t}`; }
		return w + (t ? "," + t : "") + s;
	}
};
Object.assign(Acts, {
	save() { U.menu = false; U.sheet = ""; paint(); Project.save(); },
	newProject() { U.menu = false; Project.replace("Start a new project?", "Every pattern, kit and song on <b>both machines</b> goes back to the first content. Undo does not bring your work back.", "Start new", async () => { await Promise.all(machines.map(m => m.send({ op: "machineReset", how: "factory" }))); say("NEW PROJECT"); }); },
	open() { U.menu = false; U.noFile = ""; Files.pick(Files.EXT, f => Acts.openFile(f)); },
	/* each part of the file into its own machine, whichever is on the screen */
	async openFile(f) {
		const parts = await Files.project(f), list = parts && machines.map(m => [m, parts.find(x => x.machine === m.name)]).filter(x => x[1]);
		if (!list || !list.length) { U.noFile = f.name; U.sheet = "files"; paint(); return; }
		Project.replace("Replace your work?", `<b>${esc(f.name)}</b> replaces every pattern, kit and song on the ${list.map(([m]) => m.name).join(" and the ")}. Undo does not bring them back.`, "Replace", async () => { for (const [m, x] of list) await m.replace(x); say("PROJECT OPENED"); });
	}
});
Tools.sheets.files = () => {
	const kept = Math.min(...machines.map(m => m.keptAt || Infinity)), key = (a, ic, n, t) => btn(a, "", `${ico(ic, 22)}<span><b>${n}</b><i>${t}</i></span>`, "op fl");
	return ["Files", `${U.noFile ? `<p class="bad" role="alert">${esc(U.noFile)} is not an mdmm project.</p>` : ""}${key("newProject", K.empty, "New", "Both machines back to their first content")}${key("open", K.open, "Open", "A project from the phone or the computer")}${key("save", K.save, "Save", "Both machines in one file")}<p>${!Store.works ? "This page can't keep your work here. Save it to a file before you leave." : `Your work stays in this browser too${kept < Infinity ? `, kept ${Project.ago(kept)}` : ""}. A file is safer, and opens on the computer.`}</p>`];
};
addEventListener("keydown", e => { if ((e.metaKey || e.ctrlKey) && e.key.toLowerCase() === "s") { e.preventDefault(); Acts.save(); } });
