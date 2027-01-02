"use strict";
/* The phone version: the project as one file with both machines, and what is kept while it plays. What an Undo takes back: shared/deskWords.js. */
const Project = {
	/* the file the computer's page writes and reads too (web/page/mdmmWeb.js): version 2, each machine as in a file of one */
	async file() {
		const machines2 = []; for (const m of machines) machines2.push(await m.project());
		return [`MD + MM ${Files.stamp()}${Files.EXT}`, machines[0].text({ format: Files.FORMAT, version: 2, machines: machines2 })];
	},
	saved: 0,
	async save() { say("SAVING", true); const ok = await Files.save(...await this.file()); if (ok) this.saved = Date.now(); say(ok ? "SAVED: DRUMS AND SYNTHS IN ONE FILE" : "NOT SAVED"); return ok; },
	/* what a file or a new project replaces is not brought back by Undo: asked first */
	replace(title, message, confirm, run) {
		askFirst(mc(), { title, message, alternatives: [{ label: "Save my work first" }], confirm, run: async v => {
			if (v >= 0 && !await this.save()) { say("NOT SAVED. NOTHING IS REPLACED"); return; }
			if (models.some(d => d.playing)) { await transport(false); await new Promise(r => setTimeout(r, 100)); }
			Sync.drop(); Beats.lead(null); Mutes.forget(); Beats.steps = []; Beats.now = null; Tracks.clear();
			await run();
			models.forEach(d => { d.picked = null; });
			U.ms.forEach(s => Object.assign(s, { sel: -1, lane: -1, at: -1, bar: 0, note: null, hold: -1, bank: -1, kits: -1, chain: null, roll0: null, row: 0 }));
			Order.clear(); Tracks.settle(); Acts.close();
		} });
	},
	ago(t) { const s = Math.round((Date.now() - t) / 1000); return s < 5 ? "just now" : s < 60 ? `${s} seconds ago` : s < 3600 ? `${Math.round(s / 60)} min ago` : new Date(t).toLocaleTimeString([], { hour: "2-digit", minute: "2-digit" }); }
};
Object.assign(Acts, {
	save() { U.menu = false; U.sheet = ""; paint(); Project.save(); },
	newProject() { U.menu = false; Project.replace("Start a new project?", "Every pattern, kit and song of the drums and the synths goes back to the first content. Undo does not bring your work back.", "Start new", async () => { await Promise.all(machines.map(m => m.send({ op: "machineReset", how: "factory" }))); machines.forEach(m => { m.dropJournal(); m.loose = true; m.ask(); }); say("NEW PROJECT"); }); },
	open() { U.menu = false; U.noFile = ""; Files.pick(Files.EXT, f => Acts.openFile(f)); },
	/* each part of the file into its own machine, whichever is on the screen */
	async openFile(f) {
		const parts = await Files.project(f), list = Array.isArray(parts) && machines.map(m => [m, parts.find(x => x.machine === m.name)]).filter(x => x[1]);
		if (!list || !list.length) { U.noFile = f.name; U.broken = parts === "damaged"; U.sheet = "files"; paint(); return; }
		Project.replace("Replace your work?", `<b>${esc(f.name)}</b> replaces every pattern, kit and song on the ${list.map(([m]) => m.name).join(" and the ")}. Undo does not bring them back.`, "Replace", async () => { for (const [m, x] of list) await m.replace(x); say("PROJECT OPENED"); });
	}
});
Tools.sheets.files = () => {
	const kept = Math.min(...machines.map(m => m.keptAt || Infinity)), key = (a, ic, n, t) => btn(a, "", `${ico(ic, 22)}<span><b>${n}</b><i>${t}</i></span>`, "op fl");
	return ["Files", `${U.noFile ? `<p class="bad" role="alert">${esc(U.noFile)} ${U.broken ? "is damaged and was not opened. Your work is as it was." : "is not an mdmm project."}</p>` : ""}${key("newProject", K.empty, "New", "Drums and synths back to their first content")}${key("open", K.open, "Open", "A project from the phone or the computer")}${key("save", K.save, "Save", "Drums and synths in one file")}${btn("sheet", "wav", `${ico(K.vol, 22)}<span><b>Export as WAV</b><i>${Wav.at ? `Making it: ${Math.floor(Wav.part * 100)} %` : Wav.made && !Wav.old ? "Ready to " + (Wav.share ? "share" : "save") : "The pattern or the song as sound"}</i></span>`, "op fl")}<p>${machines.some(m => m.box && m.box.why === "other") ? "Another tab keeps your work, this one does not." : !Store.works || machines.some(m => m.box && m.box.why) ? "This page can't keep your work here. Save it to a file before you leave." : `Your work stays in this browser too${kept < Infinity ? `, kept ${Project.ago(kept)}` : ""}. A file is safer, and opens on the computer.`}</p>`];
};
/* Export as WAV: the sheet, and the work of page/mdmmRender.js under way. It goes on while the sheet is closed and the beat plays.
   An iPhone opens its share sheet only on a fresh tap, so the ready file waits for one */
const Wav = {
	first: { times: 4, apart: false, ends: { pattern: "loop", song: "ring" } },
	what: null, at: null, part: 0, made: null, bad: "", from: null, muted: 0,
	get o() { return { ...this.first, ...U.wav }; },
	/* what a file is made of. "now" moves by itself while a song or a chain plays, so it counts only at rest */
	facts(job) {
		const q = job.machines, slots = i => job.what === "song" ? [...new Set(q[i].rows.filter(r => r.kind === "pattern").map(r => r.pattern))] : [q[i].pattern];
		return { all: JSON.stringify([this.muted, q.map(m => [m.gain, m.song, job.what === "song" && m.rows]), models.map((d, i) => { const h = d.M.history || {}, l = slots(i); return [h.undoCount, h.redoCount, l.map(p => d.d.patterns[p]), l.map(p => d.d.kits[(d.d.patterns[p] || {}).kit])]; })]),
			now: job.what === "song" ? "" : JSON.stringify(models.map((d, i) => [q[i].pattern, q[i].bpm, d.M.mutes, d.M.desk && d.M.desk.mutes, d.d.workingKit])) };
	},
	/* the beat is another one than in the ready file */
	get old() {
		if (!this.made || !this.from) return false;
		const w = this.from, now = this.facts({ ...this.job(), what: w.what, machines: this.job().machines.map((m, i) => ({ ...m, pattern: models.some(d => d.playing && (d.songMode || d.chain)) ? w.pats[i] : m.pattern })) });
		return now.all !== w.all || !models.some(d => d.playing && (d.songMode || d.chain)) && now.now !== w.now;
	},
	get share() { try { return !!navigator.canShare && navigator.canShare({ files: [new File([new Uint8Array(1)], "a.wav", { type: "audio/wav" })] }); } catch (_) { return false; } },
	get kind() { return this.what || ((D().songMode || Song.shown) && D().rows.length ? "song" : "pattern"); },
	job() {
		const o = this.o, what = this.kind;
		return { machines: models.map((d, i) => ({ name: ["MD", "MM"][i], mono: d.mm, bpm: d.bpm, gain: machines[i].quiet || machines[i].kept.gain <= -60 ? 0 : Math.pow(10, machines[i].kept.gain / 20),
			pattern: d.now, song: d.songSlot, rows: (d.d.songs[d.songSlot] || { rows: [] }).rows, patterns: p => d.d.patterns[p] })), lead: U.mach, what, times: o.times, apart: o.apart, end: o.ends[what] };
	},
	set(x) { if (this.at) return; U.wav = { ...this.o, ...x }; this.made = null; this.bad = ""; Choices.save(); paint(); },
	async make() {
		const at = this.at = new AbortController(), job = this.job(); let shown = -1;
		Object.assign(this, { part: 0, made: null, bad: "", from: { what: job.what, pats: job.machines.map(m => m.pattern), ...this.facts(job) } }); paint();
		try {
			for (const [i, m] of machines.entries()) job.machines[i].state = await m.state();
			const made = await Render.wav({ ...job, create: createMdmm, wasm: await Wasm.module(), original: machines[0].original, extras: Extras.on }, x => { const n = Math.floor(x * 100); if (this.at !== at || n === shown) return; shown = n; this.part = x; if (U.sheet === "wav" || U.sheet === "files") paint(); }, at.signal);
			if (this.at !== at) return;
			this.made = made; if (U.sheet !== "wav") say(`${Render.title(job)} IS READY. OPEN FILES`);
		} catch (e) { if (this.at === at && (!e || e.name !== "AbortError")) this.bad = "The file could not be made. " + (e && e.message || ""); }
		if (this.at === at) this.at = null;
		paint();
	},
	stop() { if (this.at) this.at.abort(); this.at = null; paint(); }
};
Object.assign(Acts, {
	wavWhat(v) { if (!Wav.at) Wav.what = v; Wav.set({}); }, wavTimes(v) { Wav.set({ times: +v }); }, wavApart(v) { Wav.set({ apart: v === "1" }); }, wavEnd(v) { Wav.set({ ends: { ...Wav.o.ends, [Wav.kind]: v } }); },
	wavMake() { Wav.make(); }, wavStop() { Wav.stop(); say("GIVEN UP"); },
	async wavShare() { if (Wav.made && await Files.saveAll(Wav.made.map(f => [f.name, f.bytes]))) say(Wav.share ? "SHARED" : "SAVED IN YOUR DOWNLOADS"); }
});
Tools.sheets.wav = () => {
	const o = Wav.o, what = Wav.kind, job = Wav.job(), len = Render.length(job), row = (n, a, l, on) => `<div class="wv"><span>${n}</span>${seg(a, l, on, "sm")}</div>`, sec = Math.round(len / 44100), old = Wav.old, each = job.machines.filter(m => m.gain).length > 1;
	return ["Export as WAV", `<div class="wvs${Wav.at ? " busy" : ""}">${row("What", "wavWhat", [["pattern", Render.title({ ...job, what: "pattern" }).split(" ")[0]], ["song", "The song"]], what)}${what === "pattern" ? row("Times", "wavTimes", [1, 2, 4, 8].map(n => [n, "× " + n]), o.times) : ""}${each ? row("Files", "wavApart", [["0", "Both in one"], ["1", "Each alone"]], o.apart ? "1" : "0") : ""}${row("End", "wavEnd", [["loop", "Loop"], ["ring", "Ring out"]], o.ends[what])}</div>`
		+ (Wav.bad ? `<p class="bad" role="alert">${esc(Wav.bad)}</p>` : `<p>${!len ? "The song has no rows yet." : Wav.made ? Wav.made.map(f => esc(f.name)).join("<br>") + (old ? "<br>Made before your last change." : "") : `${esc(Render.title(job))}, ${sec > 59 ? Math.floor(sec / 60) + " min " : ""}${sec % 60} s. What you hear now, 44.1 kHz, 24 bit.${what === "song" && Mutes.solo.size ? " A song has its rows' mutes, not the solo." : ""}`}</p>`)
		+ (Wav.at ? `<div class="keys"><span class="op wp" role="progressbar" aria-valuenow="${Math.floor(Wav.part * 100)}"><i style="width:${(Wav.part * 100).toFixed(0)}%"></i><b>${Math.floor(Wav.part * 100)} %</b></span>${btn("wavStop", "", "Cancel", "op")}</div>`
			: `<div class="keys">${Wav.made ? btn("wavShare", "", ico(K.save, 20) + (Wav.share ? "Share" : "Save") + (old ? " the old one" : ""), old ? "op" : "op on") + btn("wavMake", "", old ? "Export" : "Make again", old ? "op on" : "op") : btn("wavMake", "", "Export", "op on", "", len ? "" : "disabled")}</div>`)];
};
addEventListener("keydown", e => { if ((e.metaKey || e.ctrlKey) && e.key.toLowerCase() === "s") { e.preventDefault(); Acts.save(); } });
