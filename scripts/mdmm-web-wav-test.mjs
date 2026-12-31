#!/usr/bin/env node
// Export as WAV (source/elektron/web/page/mdmmRender.js) without a browser: length to the sample, the join of a loop, hits on
// their steps, mutes and unsaved sounds, songs, the ring-out, no sample over the top. Exits 1 on a failure.
//   node scripts/mdmm-web-wav-test.mjs [folder with mdmm.js and mdmm.wasm, default temp/web]
import { createRequire } from "node:module";
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

const here = path.dirname(fileURLToPath(import.meta.url)), dir = path.resolve(process.argv[2] || path.join(here, "../temp/web"));
const require = createRequire(import.meta.url), create = require(path.join(dir, "mdmm.js"));
const { Render } = require(path.join(here, "../source/elektron/web/page/mdmmRender.js"));
const wasm = await WebAssembly.compile(fs.readFileSync(path.join(dir, "mdmm.wasm")));
const enc = new TextEncoder(), dec = new TextDecoder();
let failed = 0;
const check = (ok, what, more = "") => { if (!ok) failed++; console.log(`${ok ? "  ok  " : "  FAIL"} ${what} ${more}`); };
const put = (m, b) => { m.HEAPU8.set(b, m._mdmm_in(b.length)); return b.length; };
const take = m => { const out = []; for (let n; (n = m._mdmm_next());) { const p = m._mdmm_packet(); out.push(m.HEAPU8.slice(p, p + n)); } return out; };

/* a machine with its desk, to make the content */
async function rig(mono) {
	const machine = await create(), desk = await create(), docs = { pattern: {}, song: {} };
	machine._mdmm_machine_start(mono); desk._mdmm_desk_start(mono);
	const r = { docs, state: null, frames: 0, id: 0, results: new Map(), mono: !!mono };
	r.say = m => desk._mdmm_desk_page(put(desk, enc.encode(JSON.stringify([m]))));
	r.toMachine = b => machine._mdmm_machine_receive(put(machine, b));
	r.run = ms => {
		for (const end = r.frames + ms * 44.1; r.frames < end; r.frames += 384) {
			for (let i = 0; i < 3; i++) machine._mdmm_machine_render(0, 128);
			machine._mdmm_machine_take(1);
			for (const p of take(machine)) if (p[0] === 83) r.state = p; else desk._mdmm_desk_machine(put(desk, p));
			desk._mdmm_desk_step(r.frames / 44.1);
			for (const p of take(desk)) if (p[0] === 68) r.toMachine(p.subarray(1)); else if (p[0] === 74) for (const m of JSON.parse(dec.decode(p.subarray(1)))) {
				if (m.type === "doc" && docs[m.kind]) docs[m.kind][m.slot ?? m.doc.slot] = m.doc;
				if (m.type === "doc" && m.kind === "workingKit") r.kit = m.doc;
				if (m.type === "result") r.results.set(m.id, m);
			}
		}
	};
	r.do = (m, ms = 60) => { const id = ++r.id; r.say({ ...m, id }); r.run(ms); const x = r.results.get(id); if (!x || !x.ok) console.log("   ?", JSON.stringify(m).slice(0, 160), JSON.stringify(x)); return x; };
	r.part = more => { r.toMachine(Uint8Array.of(71)); r.run(80); return { name: mono ? "MM" : "MD", mono: !!mono, state: r.state.slice(1), bpm: 125, pattern: 0, song: 0, rows: (docs.song[0] || { rows: [] }).rows, patterns: p => docs.pattern[p], ...more }; };
	r.say({ op: "ready" }); r.run(11000);
	return r;
}
/* the file as a player reads it */
function open(b) {
	const v = new DataView(b.buffer), n = v.getUint32(40, true) / 6, s = i => { const a = 44 + i * 3; return ((b[a] | b[a + 1] << 8 | b[a + 2] << 16) << 8 >> 8) / 8388607; };
	const f = { n, rate: v.getUint32(24, true), bits: v.getUint16(34, true), channels: v.getUint16(22, true), l: new Float32Array(n), r: new Float32Array(n), peak: 0 };
	for (let i = 0; i < n; i++) { f.l[i] = s(2 * i); f.r[i] = s(2 * i + 1); f.peak = Math.max(f.peak, Math.abs(f.l[i]), Math.abs(f.r[i])); }
	return f;
}
/* the jump over the join against the largest jump near it */
const join = f => { const j = Math.max(Math.abs(f.l[0] - f.l[f.n - 1]), Math.abs(f.r[0] - f.r[f.n - 1])); let most = 0; for (let k = 1; k < 1500; k++) most = Math.max(most, Math.abs(f.l[k] - f.l[k - 1]), Math.abs(f.l[f.n - k] - f.l[f.n - k - 1])); return [j, most]; };
const make = async (o, ...machines) => (await Render.wav({ create, wasm, original: null, machines, what: "pattern", times: 4, apart: false, end: "loop", ...o })).map(x => ({ name: x.name, bytes: x.bytes, ...open(x.bytes) }));
const same = (a, b) => Buffer.compare(Buffer.from(a), Buffer.from(b)) === 0;
const difference = (a, b, from = 0, to = Math.min(a.n, b.n)) => { let d = 0; for (let i = from; i < to; i++) d = Math.max(d, Math.abs(a.l[i] - b.l[i])); return d; };

const rigs = [];
for (const mono of [0, 1]) {
	console.log(mono ? "Monomachine" : "Machinedrum");
	const a = await rig(mono), T = a.docs.pattern[0].length, step = 5292;
	rigs.push(a);
	const p = a.part();
	const [f] = await make({}, p);
	check(f.name === "A01 125 BPM.wav" && f.rate === 44100 && f.bits === 24 && f.channels === 2, "name and format", f.name);
	check(f.n === T * 4 * step, `${T} steps, 4 times`, f.n);
	check(f.peak > .05 && f.peak < 1, "sounds, nothing over the top", f.peak.toFixed(3));
	const [j, most] = join(f); check(j <= most * 1.05 + 1e-4, "no click where it joins itself", `${j.toFixed(5)}, near it up to ${most.toFixed(5)}`);
	check(same(f.bytes, (await make({}, p))[0].bytes), "the same once more: the same file");
	const [ring] = await make({ end: "ring", times: 1 }, p);
	check(ring.n >= T * step && Math.abs(ring.l[ring.n - 1]) < .001, "ring out ends in silence", `${((ring.n - T * step) / 44100).toFixed(2)} s more`);
	/* muted, and an unsaved sound */
	a.do({ op: mono ? "param" : "param", ...(mono ? { t: 0, page: 1, i: 7, v: 20 } : { t: 0, i: 17, v: 20 }), k: 0 });
	check(difference((await make({}, a.part()))[0], f) > .001, "an unsaved sound is in it");
	const all = mono ? [...Array(6).keys(), ...Array.from({ length: 10 }, (_, i) => 12 + i)] : [...Array(16).keys()];
	for (const t of all) a.do({ op: "mute", t, on: true }, 30);
	const [mute] = await make({}, a.part()); check(mute.peak < .001, "muted tracks stay silent", mute.peak.toFixed(5));
	for (const t of all) a.do({ op: "mute", t, on: false }, 30);
	/* a song: two tempos and a loop */
	const row = (pattern, more) => mono ? { kind: "pattern", pattern, target: 0, repeats: 0, mutes: 0, midiMutes: 0, offset: 0, length: a.docs.pattern[pattern].length, transpose: 0, trackTranspose: Array(6).fill(0), midiTranspose: Array(6).fill(0), tempo: null, x3: 0, x21: 0, ...more } : { kind: "pattern", pattern, repeats: 0, start: 0, end: a.docs.pattern[pattern].length, tempo: null, mutes: [], ...more };
	a.do({ op: "songClear", s: 0, force: true }, 300);
	a.do({ op: "rowInsert", s: 0, i: 0, row: row(0, { tempo: 100 }) }, 300);
	a.do({ op: "rowInsert", s: 0, i: 1, row: row(1, { tempo: 150, repeats: 1 }) }, 300);
	a.do({ op: "rowInsert", s: 0, i: 2, row: mono ? { ...row(0), kind: "loop", pattern: 254, target: 1, repeats: 1, length: 0 } : { kind: "loop", target: 1, repeats: 1 } }, 300);
	const s = a.part(), L = a.docs.pattern[1].length, want = Math.round(T * 6615 + L * 4 * 4410);
	check(s.rows.filter(r => r.kind !== "end").length === 3, "the song's rows", JSON.stringify(s.rows.map(r => r.kind)));
	const [song] = await make({ what: "song" }, s), [out] = await make({ what: "song", end: "ring" }, s);
	check(song.name === "Song 01.wav" && song.n === want, "a song with two tempos and a loop", `${song.n}, want ${want}`);
	const [sj, near] = join(song); check(sj <= near * 1.05 + 1e-4, "  joins itself without a click", `${sj.toFixed(5)}, near it up to ${near.toFixed(5)}`);
	/* where the machine ends it by itself: its last steps are there, and nothing after them */
	let last = 0; for (let i = 0; i < want; i++) if (Math.abs(out.l[i]) > .02) last = i;
	check(last > want - 4 * 4410 * 4, "  plays to its end", `${(want - last) / 44100} s before it`);
	a.do({ op: "songClear", s: 0, force: true }, 300);
	const empty = await make({ what: "song" }, a.part()).catch(e => e.message); check(/empty/.test(empty), "an empty song says so", empty);
}
/* both */
{
	console.log("Both");
	const [a, b] = rigs.map(r => r.part()), longer = Math.max(...rigs.map(r => r.docs.pattern[0].length));
	const [one] = await make({ times: 2 }, a, b), two = await make({ times: 2, apart: true }, a, b);
	check(one.n === longer * 2 * 5292 && two.every(f => f.n === one.n) && two.map(f => f.name).join() === "A01 125 BPM MD.wav,A01 125 BPM MM.wav", "in one, and each alone", two.map(f => f.name).join());
	check(one.peak < 1, "both together stay below the top", one.peak.toFixed(3));
	/* lengths that don't meet: the ring-out goes over the start */
	const short = { ...b, patterns: p => ({ ...b.patterns(p), length: b.patterns(p).length - 4 }) }; const [odd] = await make({ times: 1 }, a, short), [j, most] = join(odd);
	check(odd.n === (longer - 4) * 5292 && j <= most * 1.05 + 1e-4, "lengths that don't meet join as well", `${j.toFixed(5)}, near it up to ${most.toFixed(5)}`);
	const stop = new AbortController(); let seen = 0;
	const r = await Render.wav({ create, wasm, original: null, machines: [a, b], what: "pattern", times: 8, apart: false, end: "loop" }, d => { seen = d; if (d > .2) stop.abort(); }, stop.signal).catch(e => e.name);
	check(r === "AbortError" && seen < .6, "Cancel ends it", seen.toFixed(2));
}
/* hits on their steps: one track alone, steps 1, 4 and 15 */
for (const a of rigs) {
	console.log("Hits, " + (a.mono ? "Monomachine" : "Machinedrum"));
	const len = a.docs.pattern[0].length, on = (t, s, v) => a.do(a.mono ? { op: "step", p: 0, t, s, v: v ? { n: [60], a: true, f: true, l: true } : null } : { op: "trig", p: 0, t, s, on: v }, 8);
	for (let t = 0; t < (a.mono ? 6 : 16); t++) for (let s = 0; s < len; s++) on(t, s, false);
	const T = a.mono ? 0 : 8;	/* a short sound with a hard start */
	for (const s of [0, 3, 14]) { on(T, s, true); if (a.mono) a.do({ op: "step", p: 0, t: 0, s: s + 1, v: { off: true } }, 8); }
	a.run(500);
	const [f] = await make({ times: 1, end: "ring" }, a.part()), at = [];
	for (const s of [0, 3, 14]) { const from = s * 5292; let i = Math.max(0, from - 80); while (i < from + 600 && Math.abs(f.l[i]) < .0005) i++; at.push(i - from); }
	check(at.every(x => Math.abs(x) <= 44), "within 1 ms of their steps", at.join(", ") + " samples");
}
console.log(failed ? `${failed} FAILED` : "mdmm-web-wav-test: PASS");
process.exit(failed ? 1 : 0);
