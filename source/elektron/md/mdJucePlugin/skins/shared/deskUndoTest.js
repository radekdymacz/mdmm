"use strict";
/* Node test of deskWords.js (what an Undo says) and deskValueNames.js (every value of every machine has a full name).
     node deskUndoTest.js */
const fs = require("fs"), path = require("path");
let failures = 0;
const check = (ok, what) => { console.log((ok ? "  ok   " : "  FAIL ") + what); if (!ok) failures++; };
global.Modifiers = { say: t => t };
let out = [], heard = [], id = 0, h = { undo: 0, redo: 0 };
global.Bridge = { onSend: f => out.push(f), onMessage: f => heard.push(f) };
const { Words, UndoWords } = require("./deskWords.js"), { ValueNames } = require("./deskValueNames.js");
const send = c => { const m = { ...c, id: ++id }; for (const f of out) f(m); return m; };
const news = (undo, redo) => { h = { undo, redo }; for (const f of heard) f({ type: "machine", doc: { history: { undoCount: undo, redoCount: redo } } }); };
let rec = false; const d = { mm: false, name: (t, i) => ["PTCH", "DEC"][i], track: t => t + 1 };
UndoWords.connect({ d, counts: () => h, recording: () => rec });
const key = () => ({ title: "", dataset: {} }), u = key(), r = key(), tips = () => { UndoWords.tips(u, r); return u.title + " / " + r.title; };
send({ op: "trig", t: 4, s: 0 }); news(1, 0); check(tips() === "Undo: trig, track 5 step 1 (Cmd+Z) / Redo (Shift+Cmd+Z)", tips());
send({ op: "param", t: 2, i: 1, v: 3 }); send({ op: "param", t: 2, i: 1, v: 4 }); news(2, 0); check(/^Undo: dec, track 3 \(/.test(tips()), tips());
let m = send({ op: "undo" }); news(1, 1); check(UndoWords.note({ id: m.id, op: "undo", ok: true, note: "Undo" }) === "Undone: dec, track 3", "undo says the step");
send({ op: "redo" }); news(2, 0); m = send({ op: "undo" }); news(1, 1); check(UndoWords.note({ id: m.id, op: "undo", ok: true, note: "Undo in F13" }) === "Undone in F13: dec, track 3", "a step of a pattern that does not play: which one");
check(tips() === "Undo: trig, track 5 step 1 (Cmd+Z) / Redo: dec, track 3 (Shift+Cmd+Z)", tips());
m = send({ op: "redo" }); news(2, 0); check(UndoWords.note({ id: m.id, op: "redo", ok: true, note: "Redo. Kit 2 plays no longer" }) === "Done again: dec, track 3. Kit 2 plays no longer", "redo says it, and what else the machine says");
check(UndoWords.label(2) === "DEC, TRACK 3", "a redo keeps the step's words");
send({ op: "undo" }); news(1, 1); news(2, 0); check(UndoWords.label(2) === "DEC, TRACK 3", "a redo the other editor made keeps them too");
UndoWords.name("NEW BEAT E04"); check(/^Undo: new beat E04/.test(tips()), tips());
const now = Date.now; Date.now = () => now() + 9000; news(3, 0); check(UndoWords.label(3) === null && /^Undo \(/.test(tips()), "a step nobody here made has no words"); rec = true; news(4, 0); check(UndoWords.label(4) === "RECORDING", "what the machine records is a recording"); Date.now = now;
check(UndoWords.note({ id: 9999, op: "trig", ok: true, note: "Undo sample" }) === "Undo sample", "other notes stay");
check(Words.of({ mm: false, name: () => "PTCH" }, { op: "lock", t: 0, s: 3, i: 0 }) === "LOCK PTCH, STEP 4" && Words.of({}, { op: "trig", t: 0 }) === "TRIG, TRACK 1", "a lock names its step; without a track name: its number");
/* a take being recorded (history.take): a step for each round, with the values turned in it; the machine's own words stay */
const take = (undo, redo, n) => { h = { undo, redo }; for (const f of heard) f({ type: "machine", doc: { history: { undoCount: undo, redoCount: redo, take: n } } }); };
Date.now = now; rec = false; const n0 = h.undo; send({ op: "param", t: 2, i: 1, v: 3 }); take(n0 + 1, 0, 1); check(UndoWords.label(n0 + 1) === "RECORDING", "a value turned while a take is recorded: " + UndoWords.label(n0 + 1));
send({ op: "clearPattern" }); take(n0 + 2, 0, 2); check(UndoWords.label(n0 + 2) === "PATTERN CLEARED" && UndoWords.label(n0 + 1) === "RECORDING", "another edit in it keeps its words");
m = send({ op: "undo" }); take(n0 + 1, 1, 1); check(UndoWords.note({ id: m.id, op: "undo", ok: true, note: "Undone: recording" }) === "Undone: recording", "a round taken back, in the machine's words");
m = send({ op: "undo" }); check(UndoWords.note({ id: m.id, op: "undo", ok: true, note: "Nothing more in this take" }) === "Nothing more in this take", "nothing left of it"); news(n0, 0);
/* every command that makes an undo step has words */
const model = f => fs.readFileSync(path.join(__dirname, "../../..", f), "utf8"), ops = new Set();
for (const f of ["mdDesk/mdDeskModel.cpp", "mmDesk/mmDeskModel.cpp"]) for (const x of model(f).matchAll(/\{"(\w+)", Owner::Core,/g)) ops.add(x[1]);
const none = [...ops].filter(o => !Words.list[o] && !/^(ready|undo|redo|trial\w+|\w*[cC]opy|copy\w+|globalMidi|globalReset|songLoad|\w*Select)$/.test(o) || o === "copyStepsTo" && !Words.list[o]);
check(ops.size > 80 && !none.length, `every command that edits has words${none.length ? ": not " + none : ""}`);
/* every value of every machine: the tables the desks use */
const code = f => fs.readFileSync(path.join(__dirname, "../../..", f), "utf8"), strings = t => [...t.matchAll(/"([^"]*)"/g)].map(x => x[1]);
const cpp = code("elektronData/mdMachines.cpp"), missing = [];
for (const x of cpp.matchAll(/\{"([A-Z0-9-]+)", \{("[^}]*)\}\}/g)) strings(x[2]).forEach((n, i) => { if (n && !ValueNames.of(false, x[1], n, i)) missing.push(`${x[1]} ${n}`); });
const table = n => strings(new RegExp(`${n}\\{([^}]*)\\}`).exec(cpp)[1]);
for (const [n, at, machine] of [["g_effects", 8, "TRX-BD"], ["g_routing", 16, "TRX-BD"], ["g_sample", 0, "ROM-01"], ["g_ramRecord", 0, "RAM-R1"], ["g_midi", 0, "MID-01"], ["g_midiEffects", 8, "MID-01"], ["g_midiRouting", 16, "MID-01"], ["g_ctr8pEffects", 8, "CTR-8P"], ["g_ctr8pRouting", 16, "CTR-8P"]])
	table(n).forEach((x, i) => { if (!ValueNames.of(false, machine, x, at + i)) missing.push(`${machine} ${x}`); });
const { MACH, FIXED } = new Function(code("mdJucePlugin/skins/mmStudio/src/40-data.js").replace('"use strict";', "") + ";return {MACH,FIXED}")();
for (const [n, x] of Object.entries(MACH)) x.p.forEach((p, i) => { if (p && !ValueNames.of(true, n, p, i)) missing.push(`${n} ${p}`); });
["AMP", "FLT", "EFX", "LF1", "LF2", "LF3", "MID"].forEach((g, k) => FIXED[g].forEach((p, i) => { if (!ValueNames.of(true, "GND-SIN", p, (k + 1) * 8 + i)) missing.push(`${g} ${p}`); }));
check(!missing.length, `every value of every machine has a full name${missing.length ? ": not " + missing.join(", ") : ""}`);
check(ValueNames.of(false, "TRX-BD", "FLTF", 12) === "Filter frequency" && ValueNames.of(true, "SID-6581", "DEC", 21) === "Filter decay" && ValueNames.of(true, "FX-DYNAMIX", "ATK", 0) === "Attack", "the page and the machine decide");
console.log(failures ? `${failures} FAILED` : "ALL OK"); process.exit(failures ? 1 : 0);
