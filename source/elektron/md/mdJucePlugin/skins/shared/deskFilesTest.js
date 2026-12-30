"use strict";
/* The project's file on the page (deskFiles.js, both editors): nothing without a host that has files (a plug-in), the entries and
   the keys with one, a sentence shown once, and the wiring: both pages load the file, hear its messages and have the entries;
   a reset forgets the open file, so Save cannot write an empty machine over it.
     node deskFilesTest.js */
const fs = require("fs"), path = require("path");
let failures = 0;
const check = (ok, what) => { console.log((ok ? "  ok   " : "  FAIL ") + what); if (!ok) failures++; };
const SKINS = path.join(__dirname, ".."), read = f => fs.readFileSync(path.join(SKINS, f), "utf8");

const options = [{ value: "import" }, { value: "export" }], sent = [], said = [], menus = [], keys = [];
const sel = { querySelector: q => options.find(o => o.value === /value="([^"]+)"/.exec(q)[1]) || null, insertBefore(o, at) { options.splice(options.indexOf(at), 0, o); } };
const row = [], undo = { parentNode: { insertBefore: b => row.push(b) } };
global.document = { getElementById: id => id === "engsel" ? sel : id === "undo" ? undo : row.find(b => b.id === id) || null,
	createElement: () => ({ setAttribute() { }, addEventListener(_, f) { this.click = f; }, getBoundingClientRect: () => ({ left: 5, bottom: 20 }) }) };
let opened = null;
global.DeskMenu = { open(items, x, y) { opened = { items, x, y }; } };
let answer = { ok: true, errors: [] };
global.Bridge = { send(m, o) { sent.push(m); o.onResult(answer); } };
global.Syx = { menu(v) { menus.push(v); return true; } };
global.Keys = { bind: k => keys.push(k), byId: id => keys.find(k => k.id === id), label: k => k.mod + " " + k.keys[0] };
const { Files } = require("./deskFiles.js");
Files.connect({ say: t => said.push(t) });

const key = id => keys.find(k => k.id === id);
check(!Files.on && keys.length === 4 && keys.every(k => k.mod.startsWith("cmd") && !k.when()), "a plug-in: no files, and Cmd S, O and N are the DAW's");
Files.run("save"); Files.forget();
check(!sent.length, "a plug-in: nothing is sent");
check(!Files.message({ type: "audio" }), "another message is not taken");

check(Files.message({ type: "files", name: "Night", saved: "15:40", auto: "15:42", say: "Saved Night", n: 1 }) && Files.on, "a host with files");
check(options.map(o => o.value).join() === "file-open,file-save,file-save-as,import,export" && options.slice(0, 3).every(o => !o.hidden), "three entries before Import SysEx");
check(options[1].title === "Night, saved at 15:40. The app kept your work at 15:42.", "Save says the name and the times: " + options[1].title);
Files.message({ type: "files", name: "Night", saved: "15:40", auto: "15:43", say: "Saved Night", n: 1 });
check(said.join() === "Saved Night" && options.length === 5, "the sentence is shown once, the entries are made once");
check(Files.about({ name: "", saved: "", auto: "" }) === "Not saved in a file yet.", "no file yet");

key("file-save").run(); key("file-save-as").run(); key("file-open").run();
check(sent.map(m => m.op + " " + m.do).join() === "file save,file saveAs,file open" && keys.every(k => k.when()), "the keys save, save as and open");
key("file-new").run(); check(sent[3].do === "new" && !menus.length, "New asks the host");
check(Files.menu("file-save") && sent.length === 5 && !Files.menu("import"), "the engine menu's entries, and only its own");
Files.message({ type: "fileMenu", do: "export" }); check(menus[0] === "export", "the app's menu opens the page's dialog");
check(row.length === 1 && row[0].id === "filekey" && /Night/.test(row[0].title), "one File key, beside Undo, with the file's name");
row[0].click();
check(opened.y === 24 && opened.items.filter(i => i.label).map(i => i.label).join() === "New…,Open…,Save,Save as…,Import SysEx…,Export SysEx…" && opened.items.find(i => i.label === "Save").key === "cmd S"
	&& opened.items[opened.items.length - 1].note === "Your work was kept by itself at 15:43", "its menu: six entries with their keys, and when the work was kept");
opened.items.find(i => i.label === "Save").run(); check(sent[5].do === "save", "its Save saves");
check(!opened.items.some(i => i.id === "file-wav"), "a host that can't has no Export as WAV");
Files.message({ type: "files", name: "Night", saved: "", auto: "", say: "", n: 1, wav: true }); row[0].click();
opened.items.find(i => i.id === "file-wav").run(); check(sent.pop().do === "wav", "one that can: the entry asks for the sheet");
answer = { ok: false, errors: ["No."] }; Files.run("save"); check(said[1] === "No.", "a refusal is said");

const pages = { md: ["mdStudio/mdStudio.html", "mdStudio/mdDeskAudio.js", "mdStudio/mdDeskTop.js"], mm: ["mmStudio/mmStudio.html", "mmStudio/mmAdapter.js", "mmStudio/mmMockup.js"] };
for (const [ed, [html, ear, menu]] of Object.entries(pages)) {
	check(/deskFiles\.js/.test(read(html)) || /const Files =/.test(read(menu)), `${ed}: the page has the file`);
	check(/Files\.message\(m\)/.test(read(ear)), `${ed}: it hears the messages`);
	check(/Files\.menu\(v\)/.test(read(menu)) && /"file-open", ?"file-save", ?"file-save-as"/.test(read(menu)), `${ed}: its engine menu runs the entries and keeps them`);
}
const syx = read("shared/deskSyx.js");
check((syx.match(/Syx\.host\.(reset|factoryMemory)\(/g) || []).length === (syx.match(/Files\.forget\(\); Syx\.host\.(reset|factoryMemory)\(/g) || []).length, "every reset forgets the open file first");
if (failures) { console.log(`${failures} FAILED`); process.exit(1); }
console.log("deskFilesTest: all passed");
