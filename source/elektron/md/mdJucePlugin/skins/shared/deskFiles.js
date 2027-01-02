"use strict";
/* The project's file on the page (1.0, the journey review's proposal 4), both editors. The host keeps the file: the standalone
   apps (mdFileMenu.h, with the same entries in their File menu) and the web page (mdmmWeb.js). A plug-in offers none: there the
   DAW's project holds the machine.
     host -> page  {type: "files", name, saved, auto, unkept, say, n, look}   there are project files: the open one's name ("" for none), when it was
                     saved and when the app last kept the work by itself ("15:42") or why it does not (unkept), and a sentence to show, once for each n
                   {type: "fileMenu", do: "new" | "fresh" | "reset" | "import" | "export"}   the app's menu asks for a dialog of the page;
                     fresh: the project is saved (saveFirst), start the new one now
                   {type: "fileMenu", do: "wav", names, pattern, song, first, last}   the sheet of Export as WAV (files.wav: the host can):
                     the machines in it (["MD", "MM"], one: no choice of files), what each choice is called ("E02 125 BPM", "Song 01"),
                     "pattern" or "song", what Play would play now, and the last choice, as below
                   {type: "fileMenu", do: "wavPart", part, end, note}   how far it is, 0 to 1; end: it is over, and what to say
                     look: the host draws menus of its own and wants {op: "look", dark}
     page -> host  {op: "file", do: "wav"}   asks for the sheet; {do: "wavMake", what: "pattern" | "song", times, apart, ends:
                     {pattern, song: "loop" | "ring"}} makes the file; {do: "wavStop"} gives it up
                   {op: "file", do: "new" | "saveFirst" | "open" | "save" | "saveAs" | "forget"}   new: the app answers with the page's
                     question (deskSyx.js newProject), the web page with its own; saveFirst: save, then the app says fresh; forget: the machine starts over, so the open project's
                     file is not the one Save writes over
   Here: the File key in the top bar (#filekey) and its menu, the same entries in the engine menu, and Cmd/Ctrl S, Shift S, O and N, which do nothing where there are no files (the DAW's
   and the browser's own keys then).
     Files.connect({say})   Files.message(m): true when it was one of these   Files.menu(value)   Files.forget()   Files.on */
const Files = (() => {
	const ENTRIES = { "file-open": ["open", "OPEN PROJECT…"], "file-save": ["save", "SAVE PROJECT"], "file-save-as": ["saveAs", "SAVE PROJECT AS…"] };
	let state = null, host = { say() { } }, said = 0;
	function run(what, more) {
		if (!state) return false;
		Bridge.send({ op: "file", do: what, ...more }, { onResult: r => { if (!r.ok) host.say((r.errors || [])[0] || "The project's file could not be used."); } });
		return true;
	}
	/* the times and the name, as Save's tooltip */
	function about(s) {
		return [s.name ? `${s.name}${s.saved ? `, saved at ${s.saved}` : ""}` : "Not saved in a file yet", s.unkept || s.auto && `The app kept your work at ${s.auto}`].filter(Boolean).join(". ") + ".";
	}
	function entries() {
		const sel = document.getElementById("engsel"); if (!sel) return;
		const first = sel.querySelector('option[value="import"]');
		for (const [value, [, label]] of Object.entries(ENTRIES)) {
			let o = sel.querySelector(`option[value="${value}"]`);
			if (!o) { o = document.createElement("option"); o.value = value; sel.insertBefore(o, first); }
			o.hidden = !state; o.textContent = label; o.title = state ? about(state) : "";
		}
	}
	/* the File key: at the left of Undo, only where there are files */
	function fileKey() {
		let b = document.getElementById("filekey");
		if (!b) {
			const undo = document.getElementById("undo"); if (!undo) return;
			b = document.createElement("button");
			b.type = "button"; b.className = "skey"; b.id = "filekey"; b.setAttribute("aria-haspopup", "menu");
			b.innerHTML = `<i class="led" style="visibility:hidden"></i><span>File</span>`;	/* no light of its own: the word stands where GLOBAL does */
			b.addEventListener("click", () => { const r = b.getBoundingClientRect(); DeskMenu.open(items(), r.left, r.bottom + 4, { title: "File" }); });
			undo.parentNode.insertBefore(b, undo);
		}
		b.title = "File: " + about(state);
	}
	function items() {
		const it = (label, key, what) => ({ id: "file-" + what, label, key: Keys.label(Keys.byId(key)), run: () => run(what) });
		return [{ note: state.name || "Not saved in a file yet" }, "-", it("New…", "file-new", "new"), it("Open…", "file-open", "open"), "-",
			it("Save", "file-save", "save"), it("Save as…", "file-save-as", "saveAs"),
			...(state.wav ? [{ id: "file-wav", label: "Export as WAV…", run: () => run("wav") }] : []), "-",
			{ id: "file-import", label: "Import SysEx…", run: () => Syx.menu("import") }, { id: "file-export", label: "Export SysEx…", run: () => Syx.menu("export") }, "-",
			{ note: state.unkept || (state.auto ? `Your work was kept by itself at ${state.auto}` : "Your work is kept by itself") }];
	}
	/* ---- Export as WAV: one small sheet (#wavpop) ---- */
	let pop = null, wav = null;	/* wav: {names, pattern, song, what, times, apart, ends, part: null or 0 to 1} */
	const sheet = () => {
		if (pop || typeof document === "undefined" || !document.body) return pop;
		pop = document.createElement("div"); pop.id = "wavpop"; pop.className = "libpop wavpop"; pop.hidden = true;
		pop.setAttribute("role", "dialog"); pop.setAttribute("aria-label", "Export as WAV"); document.body.appendChild(pop);
		pop.addEventListener("click", e => {
			const b = e.target.closest("button"), d = b && b.dataset; if (!d) return;
			if (d.wavgo === "close") closeWav();
			else if (d.wavgo === "make") { wav.part = 0; draw(); run("wavMake", { what: wav.what, times: wav.times, apart: wav.apart, ends: wav.ends }); }
			else if (d.wavset) {
				const [k, v] = d.wavset.split(":");
				if (k === "end") wav.ends[wav.what] = v; else wav[k] = k === "times" ? +v : k === "apart" ? v === "1" : v;
				draw(d.wavset);
			}
		});
		return pop;
	};
	const wavKeys = (label, key, now, list) => `<div class="wavrow"><b>${label}</b><span class="seg" role="group" aria-label="${label}">${list.map(([v, t]) => `<button type="button" data-wavset="${key}:${v}" aria-pressed="${String(now) === String(v)}">${t}</button>`).join("")}</span></div>`;
	function draw(focus) {
		const w = wav, end = w.ends[w.what], busy = w.part != null, pct = Math.round((w.part || 0) * 100);
		const about = end === "loop" ? "The end runs into the start: it can go round without a gap." : "The last sounds end by themselves.";
		pop.innerHTML = `<div class="libhead"><span class="cap">Export as WAV</span><button type="button" class="libx" data-wavgo="close" aria-label="${busy ? "Cancel" : "Close"}" title="${busy ? "Cancel" : "Close"} (Esc)">${typeof rowIcon === "function" ? rowIcon("close") : "Close"}</button></div>
			${busy ? `<div class="wavbar" role="progressbar" aria-label="Export as WAV" aria-valuemin="0" aria-valuemax="100" aria-valuenow="${pct}"><i style="width:${pct}%"></i><span>${pct} %</span></div>` : `
			${wavKeys("What", "what", w.what, [["pattern", "This pattern"], ["song", "The song"]])}
			${w.what === "pattern" ? wavKeys("Times", "times", w.times, [1, 2, 4, 8].map(n => [n, n])) : ""}
			${w.names.length > 1 ? wavKeys("Files", "apart", w.apart ? 1 : 0, [[0, "Both in one"], [1, "Each machine alone"]]) : ""}
			${wavKeys("End", "end", end, [["loop", "Loop"], ["ring", "Ring out"]])}
			<p class="wavnote">${about} Stereo, 44.1 kHz, 24 bit, as it sounds now.</p>`}
			<div class="wavfoot"><span></span><span class="btnrow">${busy ? "" : `<button type="button" class="go" data-wavgo="make">Export</button>`}<button type="button" data-wavgo="close">${busy ? "Cancel" : "Close"}</button></span></div>`;
		const name = String(w[w.what] || "") + (w.apart && w.names.length > 1 ? " " + w.names.join(" / ") : "") + ".wav"; pop.querySelector(".wavfoot>span").textContent = name;
		const f = pop.querySelector(focus ? `[data-wavset="${focus}"]` : busy ? ".wavfoot button" : ".go"); if (f && !pop.hidden) f.focus();
	}
	function closeWav() { if (!pop) return; if (wav && wav.part != null) run("wavStop"); pop.hidden = true; wav = null; }
	function wavMessage(m) {
		if (!sheet()) return;
		if (m.do === "wav") {
			const l = m.last || {};
			wav = { names: m.names, pattern: m.pattern, song: m.song, what: m.first, times: l.times || 4, apart: !!l.apart, ends: { pattern: "loop", song: "ring", ...l.ends }, part: null };
			draw(); pop.hidden = false;
		} else if (m.end) { if (wav) { pop.hidden = true; wav = null; } if (m.note) host.say(m.note); }
		else if (wav && wav.part != null) {
			wav.part = m.part; const pct = Math.round(m.part * 100), bar = pop.querySelector(".wavbar"); if (!bar) return;
			bar.setAttribute("aria-valuenow", pct); bar.querySelector("i").style.width = pct + "%"; bar.querySelector("span").textContent = pct + " %";
		}
	}
	if (typeof window !== "undefined") { window.closeWav = closeWav; sheet(); }
	/* an app draws menus of its own (files.look): it hears whether the page's plate is a dark one, now and when it changes */
	function look() {
		if (!state.look || typeof MutationObserver === "undefined") return;
		let told = null;
		const tell = () => {
			const c = document.createElement("i"); c.style.color = "var(--plate)"; document.body.appendChild(c);
			const [r, g, b] = (getComputedStyle(c).color.match(/[\d.]+/g) || [255, 255, 255]).map(Number); c.remove();
			const dark = r * .3 + g * .59 + b * .11 < 110;
			if (dark !== told) Bridge.send({ op: "look", dark: told = dark });
		};
		tell(); new MutationObserver(tell).observe(document.documentElement, { attributes: true, attributeFilter: ["data-plate"] });
	}
	function message(m) {
		if (m.type === "fileMenu" && (m.do === "wav" || m.do === "wavPart")) { wavMessage(m); return true; }
		if (m.type === "fileMenu") { Syx.menu(m.do); return true; }
		if (m.type !== "files") return false;
		const first = !state;
		state = m; entries(); fileKey(); if (first) look();
		if (m.say && m.n !== said) host.say(m.say);
		said = m.n;
		return true;
	}
	function menu(value) { if (!ENTRIES[value]) return false; run(ENTRIES[value][0]); return true; }
	return { connect(h) { host = h; }, message, menu, items, run, about, forget() { run("forget"); }, get on() { return !!state; }, get state() { return state; } };
})();
if (typeof Keys !== "undefined") {
	const bind = (id, short, key, mod, what, does) => Keys.bind({ id, short, scope: "any", keys: [key], code: "Key" + key, mod, group: "Anywhere", does, field: true, when: () => Files.on, run: () => Files.run(what) });
	bind("file-save", "Save", "S", "cmd", "save", "Save the project (the apps and the web page)");
	bind("file-save-as", "Save as", "S", "cmd+shift", "saveAs", "Save the project under another name (the apps and the web page)");
	bind("file-open", "Open", "O", "cmd", "open", "Open a project (the apps and the web page)");
	bind("file-new", "New", "N", "cmd", "new", "New: start over, it asks first (the apps)");
}
if (typeof module !== "undefined") module.exports = { Files };
