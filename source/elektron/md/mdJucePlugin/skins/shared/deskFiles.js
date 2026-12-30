"use strict";
/* The project's file on the page (1.0, the journey review's proposal 4), both editors. The host keeps the file: the standalone
   apps (mdFileMenu.h, with the same entries in their File menu) and the web page (mdmmWeb.js). A plug-in offers none: there the
   DAW's project holds the machine.
     host -> page  {type: "files", name, saved, auto, say, n}   there are project files: the open one's name ("" for none), when it was
                     saved and when the app last kept the work by itself ("15:42"), and a sentence to show, once for each n
                   {type: "fileMenu", do: "reset" | "import" | "export"}   the app's menu asks for a dialog of the page
     page -> host  {op: "file", do: "new" | "open" | "save" | "saveAs" | "forget"}   new: the app answers with the reset's
                     question (deskSyx.js), the web page with its own; forget: the machine starts over, so the open project's
                     file is not the one Save writes over
   Here: the File key in the top bar (#filekey) and its menu, the same entries in the engine menu, and Cmd/Ctrl S, Shift S, O and N, which do nothing where there are no files (the DAW's
   and the browser's own keys then).
     Files.connect({say})   Files.message(m): true when it was one of these   Files.menu(value)   Files.forget()   Files.on */
const Files = (() => {
	const ENTRIES = { "file-open": ["open", "OPEN PROJECT…"], "file-save": ["save", "SAVE PROJECT"], "file-save-as": ["saveAs", "SAVE PROJECT AS…"] };
	let state = null, host = { say() { } }, said = 0;
	function run(what) {
		if (!state) return false;
		Bridge.send({ op: "file", do: what }, { onResult: r => { if (!r.ok) host.say((r.errors || [])[0] || "The project's file could not be used."); } });
		return true;
	}
	/* the times and the name, as Save's tooltip */
	function about(s) {
		return [s.name ? `${s.name}${s.saved ? `, saved at ${s.saved}` : ""}` : "Not saved in a file yet", s.auto ? `The app kept your work at ${s.auto}` : ""].filter(Boolean).join(". ") + ".";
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
			it("Save", "file-save", "save"), it("Save as…", "file-save-as", "saveAs"), "-",
			{ id: "file-import", label: "Import SysEx…", run: () => Syx.menu("import") }, { id: "file-export", label: "Export SysEx…", run: () => Syx.menu("export") }, "-",
			{ note: state.auto ? `Your work was kept by itself at ${state.auto}` : "Your work is kept by itself" }];
	}
	function message(m) {
		if (m.type === "fileMenu") { Syx.menu(m.do); return true; }
		if (m.type !== "files") return false;
		state = m; entries(); fileKey();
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
