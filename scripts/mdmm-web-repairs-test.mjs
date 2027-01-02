#!/usr/bin/env node
// Faults that were repaired once, tried again in the browser version's own module, the engine and the desk together as a page has them
// (scripts/mdmm-web-rig.mjs). Exits 1 on a failure.
//   node scripts/mdmm-web-repairs-test.mjs [folder with mdmm.js, default temp/web | the page with both editors, also with the originals' data]
import { rig, check, count, both } from "./mdmm-web-rig.mjs";

const doc = (r, kind, slot) => r.page.filter(m => m.type === "doc" && m.kind === kind && (slot == null || m.doc.slot === slot)).pop()?.doc;
const rows = (r, s) => doc(r, "song", s).rows.map(x => x.kind[0].toUpperCase() + (x.kind === "loop" ? x.target : "")).join(" ");
const said = x => x ? x.ok ? "" : JSON.stringify(x.errors) : "no answer";

for (const mono of both) {
	console.log(mono ? "Monomachine" : "Machinedrum");
	const r = await rig(mono), S = 5, playing = () => r.last("telemetry")?.playing, none = Array(6).fill(0);
	const row = pattern => mono ? { kind: "pattern", pattern, target: 0, repeats: 0, mutes: 0, midiMutes: 0, offset: 0, length: 16, transpose: 0, trackTranspose: none, midiTranspose: none, tempo: null, x3: 0, x21: 0 }
		: { kind: "pattern", pattern, repeats: 0, start: 0, end: 16, tempo: null, mutes: [] };

	let x = r.do(mono ? { op: "loadSong", s: S } : { op: "selectSong", s: S }, 800); r.do({ op: "play" }, 1500); r.do({ op: "pause" }, 500); let y = r.do({ op: "seqMode", song: true }, 800);
	check(!playing(), "a pause, then SONG with an empty song", said(x) + said(y));
	r.do({ op: "play" }, 1500); check(!playing() && doc(r, "song", S).rows.length === 1, "  PLAY plays nothing and the page goes on");
	r.do({ op: "seqMode", song: false }, 800); r.do({ op: "play" }, 1500); check(playing(), "  and the pattern plays again"); r.do({ op: "stop" }, 800);

	const build = target => { r.do({ op: "songClear", s: S, force: true }, 500); for (let i = 0; i < 3; i++) x = r.do({ op: "rowInsert", s: S, i, row: row(i) }); x = r.do({ op: "rowInsert", s: S, i: 3, row: { ...row(0), kind: "loop", target, repeats: 2, ...(mono ? {} : { pattern: undefined, start: undefined, end: undefined, tempo: undefined, mutes: undefined }) } }); return rows(r, S); };
	const start = build(1); check(start === "P P P L1 E", "a song with a loop", start + said(x));
	x = r.do({ op: "rowDelete", s: S, i: 2 }); check(rows(r, S) === "P P L1 E", "  the row before the loop goes, the loop stays", rows(r, S) + said(x));
	build(1); x = r.do({ op: "rowMove", s: S, from: 3, to: 2 }); check(rows(r, S) === "P P L1 P E", "  the loop moves up and stays one", rows(r, S) + said(x));
	build(2); x = r.do({ op: "rowDelete", s: S, i: 2 }); check(rows(r, S) === "P P E", "  its only row goes, and the loop with it", rows(r, S) + said(x));

	if (mono) {
		const seconds = () => JSON.stringify(doc(r, "workingKit").more.flatMap(m => m.tracks).slice(10).map(t => t.multiEnv));
		const k = doc(r, "workingKit").slot; r.do({ op: "machine", k, t: 22, model: 4 }, 500); const before = seconds();
		for (let i = 0; i < 6; i++) r.do({ op: "multiEnv", k, i, v: 33 + i }, 100);
		r.run(300); const all = doc(r, "workingKit"); check([all, ...all.more].flatMap(m => m.tracks).slice(0, 16).every(t => t.multiEnv.join() === "33,34,35,36,37,38"), "ALL TRACKS: the envelope is on all 16"); check(seconds() === before, "  and the second sounds keep their texture", before === "[]" ? "none there" : "");

		/* a MIDI track's arpeggio */
		const p = structuredClone(doc(r, "pattern", 0)), m = p.midiTracks[1]; Object.assign(m.arp, { play: 2, mode: 1, speed: 5, length: 16, steps: Array(16).fill(64) });
		m.trig = [0]; m.note = [0]; p.midiNotes = [[1, 0, 60], ...p.midiNotes];
		x = r.do({ op: "set", kind: "pattern", doc: p, force: true }, 800); r.do({ op: "param", k, t: 7, page: 7, i: 0, v: 127 }, 300);	/* LEN: T2 of the MIDI tracks */
		const ons = () => r.midi.filter(b => (b[0] & 0xf0) === 0x90 && b[2]).length;
		for (const how of ["pause", "stop"]) {
			r.midi.length = 0; r.do({ op: "play" }, 2500); const n = ons(); r.do({ op: how }, 300); r.midi.length = 0; r.run(2000);
			check(n > 2 && ons() === 0, `a MIDI track's arpeggio ends with ${how.toUpperCase()}`, `${n} notes, ${ons()} after it ${said(x)}`); r.do({ op: "stop" }, 500);
		}
	} else {
		const k = doc(r, "workingKit").slot, least = () => { let b = 1e9; for (let n = 0; n < 8; n++) { r.busy = 0; r.run(200); b = Math.min(b, r.busy / 200); } return b * 100; };
		r.do({ op: "machine", k, t: 0, model: 160 }, 1000); const was = least();
		x = r.do({ op: "trig", p: 0, t: 0, s: 0, on: true }, 300); r.do({ op: "play" }, 6000); r.do({ op: "stop" }, 1000); r.run(4000); const now = least();
		const full = (r.last("samples")?.doc.ram || []).filter(z => !z.empty).length; check(full > 0 && now < was * 2.5, "a recorder costs nothing after its recording", `${was.toFixed(1)} %, then ${now.toFixed(1)} %; recordings: ${full} ${said(x)}`);
	}
}
console.log(count.failed ? `${count.failed} FAILED` : "mdmm-web-repairs-test: PASS");
process.exit(count.failed ? 1 : 0);
