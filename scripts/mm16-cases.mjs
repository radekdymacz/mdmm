#!/usr/bin/env node
// The edit intents on T7-T12 of our own engine (doc/modern-ux/intent-cases.json, "mm16"), made from the machine's own cases
// ("mm"): each case that only edits synth tracks T1-T6, moved twelve track numbers on. What it changes is the same, in the
// first layer ("more", elektronData/mmLayers.h), and T1-T6 stay as they are. Run by mmDeskTest and mmViewTest.js.
//   node scripts/mm16-cases.mjs [--check]
import fs from "node:fs";
const FILE = new URL("../doc/modern-ux/intent-cases.json", import.meta.url);
const text = fs.readFileSync(FILE, "utf8"), file = JSON.parse(text), mm = file.mm, copy = x => structuredClone(x);
const setIn = (o, at, v) => { let x = o; at.slice(0, -1).forEach(k => { x = x[k]; }); x[at[at.length - 1]] = v; };
const docs = copy(mm.docs);
for (const [name, at, v] of mm.given) setIn(docs[name], at, copy(v));
const synth = l => l.filter(x => x.page !== 7);	/* a MIDI page's lock is a MIDI track's: none in a layer */
/* the layers: the first as the document's own six tracks, the second as the document before the given values */
const layer = (name, full) => { const d = copy(full ? docs[name] : mm.docs[name]); if (d.locks) { d.locks = full ? synth(d.locks) : []; d.midiNotes = []; d.midiTracks = copy(mm.docs[name].midiTracks); } return d; };
const NAMES = Object.keys(docs).filter(n => /pattern|kit/i.test(n)), given = NAMES.map(n => [n, ["more"], [layer(n, true), layer(n, false)]]);

const TRACK = new Set("level route input param trigPos legato portamento step slide swingStep lock clearLane clearLocks steps rotate transpose arp clearSteps copySteps pasteSteps copyStepsTo clearStepLocks machine clearSound copySound pasteSound params assign".split(" "));
const six = t => Number.isInteger(t) && t >= 0 && t < 6;
/* the command on the track twelve on; null: not a command on T1-T6 alone */
function moved(c) {
	if (!TRACK.has(c.op)) return null;
	const o = copy(c);
	if (o.t !== undefined) { if (!six(o.t) || o.t + (o.n || 1) > 6) return null; o.t += 12; }
	else if (!o.rows && !o.values && !Array.isArray(o.v)) return null;
	for (const k of ["rows", "values", "v"]) if (Array.isArray(o[k]) && o[k].some(x => x && x.t !== undefined)) { if (!o[k].every(x => six(x.t))) return null; o[k].forEach(x => { x.t += 12; }); }
	if (o.dt !== undefined) o.dt += 12;	/* the track it lands on */
	if (o.op === "params") { o.values = o.values.filter(x => x[0] < 6); o.values.forEach(x => { x[0] += 12; }); }	/* without its MIDI tracks */
	if (o.op === "trigPos" && o.v !== null) o.v += 12;
	return o;
}
const LAYERED = new Set(["tracks", "levels", "trackMasks", "locks", "chordNotes"]);
function movedAfter([name, at, v]) {
	if (!LAYERED.has(at[0])) return null;
	v = copy(v);
	if (at[0] === "locks" && at.length === 1) v = synth(v);
	if (at[2] === "trigPos" && v !== null) v += 6;	/* a layer's document keeps the place, 6-15 */
	return [name, ["more", 0, ...at], v];
}
const cases = [];
for (const c of mm.cases) {
	if (c.refused || /INP A\+B|kind only/.test(c.name)) continue;	/* T7 has a neighbour, T1 has none; T13 is below T12, M1 below T6 */
	const cmds = (c.commands || [c.command]).map(moved), after = c.after.filter(a => !(cmds[0]?.op === "params" && a[1][3] === 7)).map(movedAfter);
	if (cmds.includes(null) || after.includes(null)) continue;
	const { kitSlot, ...rest } = c;
	if (rest.note) rest.note = rest.note.replace(/T([1-6])\b/g, (_, n) => "T" + (+n + 6));
	cases.push({ ...rest, name: "T7-T12: " + c.name, ...(c.commands ? { commands: cmds } : { command: cmds[0] }), after });
}
const line = x => JSON.stringify(x);
const section = ` "mm16": {\n  "given": [\n${given.map(g => "   " + line(g)).join(",\n")}\n  ],\n  "cases": [\n${cases.map(c => "   " + line(c)).join(",\n")}\n  ]\n }\n}\n`;
const base = text.replace(/,\n "mm16": \{[\s\S]*$/, "\n}\n"), out = base.replace(/\n\}\s*$/, ",\n" + section);
if (process.argv.includes("--check")) { if (out !== text) { console.error("intent-cases.json: mm16 is not what scripts/mm16-cases.mjs makes"); process.exit(1); } }
else fs.writeFileSync(FILE, out);
console.log(`mm16: ${cases.length} cases`);
