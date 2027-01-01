#!/usr/bin/env node
// The browser version's module without a browser: the machine and the desk as two instances of the WebAssembly module, their
// packets carried by hand as the page's script does (source/elektron/web/page/mdmmWeb.js). Exits 1 on a failure.
//   node scripts/mdmm-web-test.mjs [folder with mdmm.js, default temp/web | a page ("Machinedrum Editor.html")]
//     A page is tested as it is, with the originals' data in it (scripts/mdmm-web-original.mjs): needs only node.
import { createRequire } from "node:module";
import fs from "node:fs";
import path from "node:path";
import zlib from "node:zlib";
import { fileURLToPath } from "node:url";

const dir = path.resolve(process.argv[2] || path.join(path.dirname(fileURLToPath(import.meta.url)), "../temp/web"));
const require = createRequire(import.meta.url);
let create, original = null, both = [0, 1];
if (dir.endsWith(".html")) {
	const html = fs.readFileSync(dir, "utf8");
	const part = id => (html.match(new RegExp(`<script type="text/plain" id="${id}">([^]*?)</script>`)) || [])[1];
	const unpack = text => zlib.gunzipSync(Buffer.from(text, "base64"));
	const wasmBinary = unpack(part("mdmm-wasm")), data = part("mdmm-original"), glue = part("mdmm-worklet").split("/* The machine's half in the browser")[0];
	if (data === "") { console.log("FAIL this page waits for the original data (scripts/mdmm-web-original.mjs)"); process.exit(1); }
	original = data ? unpack(data) : null;
	if (!part("mdmm-page-mm")) both = [/mono: true/.test(html) ? 1 : 0];	// the page with both editors has both machines
	const make = new Function("require", "__filename", "__dirname", glue + "\nreturn createMdmm;")(require, dir, path.dirname(dir));
	create = () => make({ wasmBinary });
} else create = require(path.join(dir, "mdmm.js"));
const enc = new TextEncoder(), dec = new TextDecoder();
let failed = 0;
const check = (ok, what, more = "") => { if (!ok) failed++; console.log(`${ok ? "  ok  " : "  FAIL"} ${what} ${more}`); };
const put = (m, b) => { m.HEAPU8.set(b, m._mdmm_in(b.length)); return b.length; };
const take = m => { const out = []; for (let n; (n = m._mdmm_next());) { const p = m._mdmm_packet(); out.push(m.HEAPU8.slice(p, p + n)); } return out; };

async function rig(mono) {
	const machine = await create(), desk = await create();
	if (original) {
		const why = machine._mdmm_original(put(machine, original));
		check(!machine.HEAPU8[why], "takes the original data", original.length + " bytes " + Buffer.from(machine.HEAPU8.subarray(why, machine.HEAPU8.indexOf(0, why))));
	}
	if (!mono) { const n = machine._mdmm_rom(0), b = machine.HEAPU8.slice(machine._mdmm_packet(), machine._mdmm_packet() + n); check(original ? n > 1000 && /^[ -~]{1,4}/.test(dec.decode(b.subarray(4, 12))) && new DataView(b.buffer).getUint32(0, true) > 20000 : !n || n > 1000, "the machine's own samples can be read", original ? dec.decode(b.subarray(4, 8)) : n + " bytes"); check(machine._mdmm_rom(48) === 0, "  and no more than 48"); }
	machine._mdmm_machine_start(mono); desk._mdmm_desk_start(mono);
	const r = { up: [], down: [], lag: 0, page: [], state: null, frames: 0, busy: 0, peak: 0, sides: [0, 0], id: 0 };
	r.say = m => desk._mdmm_desk_page(put(desk, enc.encode(JSON.stringify([m]))));
	r.toMachine = b => machine._mdmm_machine_receive(put(machine, b));
	/* lag: how long a packet is under way, as in a page that is behind the sound */
	r.run = ms => {
		for (const end = r.frames + ms * 44.1; r.frames < end;) {
			for (let i = 0; i < 3; i++, r.frames += 128) {
				const t = performance.now(); machine._mdmm_machine_render(0, 128); r.busy += performance.now() - t;
				const at = machine._mdmm_machine_output() >> 2;
				for (let k = 0; k < 256; k++) { const v = machine.HEAPF32[at + k]; r.peak = Math.max(r.peak, Math.abs(v)); r.sides[k >> 7] += v * v; }
			}
			machine._mdmm_machine_take(1);
			const now = r.frames / 44.1;
			for (const p of take(machine)) if (p[0] === 83) r.state = p; else r.up.push([now, p]);
			while (r.up.length && now - r.up[0][0] >= r.lag) desk._mdmm_desk_machine(put(desk, r.up.shift()[1]));
			while (r.down.length && now - r.down[0][0] >= r.lag) r.toMachine(r.down.shift()[1]);
			desk._mdmm_desk_step(r.frames / 44.1);
			for (const p of take(desk)) {
				if (p[0] === 68) { if (r.lag) r.down.push([now, p.slice(1)]); else r.toMachine(p.subarray(1)); }
				else if (p[0] === 74) r.page.push(...JSON.parse(dec.decode(p.subarray(1))));
			}
		}
	};
	r.last = type => r.page.filter(m => m.type === type).pop();
	r.do = (m, ms = 300) => { const id = ++r.id; r.say({ ...m, id }); r.run(ms); return r.page.find(x => x.type === "result" && x.id === id); };
	r.pattern = () => JSON.stringify(r.page.filter(m => m.type === "doc" && m.kind === "pattern" && m.slot === 0).pop()?.doc);
	r.say({ op: "ready" }); r.run(11000);
	return r;
}

for (const mono of both) {
	console.log(mono ? "Monomachine" : "Machinedrum");
	const a = await rig(mono), doc = a.last("machine")?.doc;
	check(doc?.lifecycle === "ready" && (!doc.loading || doc.loading.done === doc.loading.total) && !!a.pattern(), "ready, its pattern read", JSON.stringify([doc?.loading, a.pattern()?.length]));
	check(!/with a ROM/i.test(doc?.capabilities.about), "no offer of a ROM", doc?.capabilities.about);
	a.peak = 0; a.run(300); check(a.peak < 0.001, "silent while stopped");
	a.busy = 0; const from = a.frames;
	check(a.do({ op: "play" }, 4000)?.ok && a.last("telemetry")?.playing, "plays");
	check(a.peak > 0.05 && a.peak < 1.5, "sounds", a.peak.toFixed(2));
	const load = a.busy / ((a.frames - from) / 44.1);
	check(load < 0.5, "faster than real time", (load * 100).toFixed(1) + " %");
	/* every track panned to one side, then to the other: the two outputs are two channels */
	const pan = v => { for (let t = 0; t < (mono ? 6 : 16); t++) a.do(mono ? { op: "param", t, page: 1, i: 6, v, k: 0 } : { op: "param", k: 0, t, i: 18, v }, 10); a.run(1500); a.sides = [0, 0]; a.run(2500); return a.sides[0] / (a.sides[1] || 1e-12); };
	const left = pan(0), right = pan(127);
	check(left > 4 && right < 0.25, "in stereo", `panned left ${left.toFixed(1)}, right ${right.toFixed(2)} (left over right)`);
	a.do({ op: "stop" });

	/* an edited value stays on screen, also when the page is seconds behind the sound */
	const shown = i => { const t = a.page.filter(m => m.type === "doc" && m.kind === "workingKit").pop().doc.tracks[1]; return mono ? t.pages[1][i] : t.effects[i]; };
	for (const lag of [0, 700, 1500, 3000]) {
		a.lag = lag;
		const was = shown(2), seen = new Set();
		let v;
		for (let n = 1; n <= 20; n++) { v = (was + n * 2) % 128; a.say(mono ? { op: "param", t: 1, page: 1, i: 2, v, k: 0, g: lag + 1, id: ++a.id } : { op: "param", k: 0, t: 1, i: 10, v, g: lag + 1, id: ++a.id }); a.run(16); }
		for (let n = 0; n < 80; n++) { a.run(100); seen.add(shown(2)); }
		check(seen.size === 1 && seen.has(v), `a turned value stays, the page ${lag} ms behind`, `${was} > ${v}: ${[...seen]}`);
	}
	a.lag = 0; a.run(500);

	check(a.do({ op: "useRom", name: "x" })?.ok === false, "a ROM command is refused");
	const state = () => { a.toMachine(Uint8Array.of(71)); a.run(50); return Buffer.from(a.state || []); };
	const before = state();
	check(before.length > 1000, "gives its state", before.length);
	a.toMachine(Uint8Array.of(77, 0xb0, mono ? 48 : 16, 5));	a.run(50);	/* a parameter of track 1 */
	check(Buffer.compare(before, state()) !== 0, "a turned parameter is in it");
	const b = await rig(mono); b.toMachine(a.state); b.run(2000); b.toMachine(Uint8Array.of(71)); b.run(50);
	check(b.state && Buffer.compare(Buffer.from(a.state), Buffer.from(b.state)) === 0, "another machine takes it and gives the same");
	check(b.last("machine")?.doc.lifecycle === "ready" && b.pattern() === a.pattern(), "its desk reads the same pattern");
}
console.log(failed ? `${failed} FAILED` : "mdmm-web-test: PASS");
process.exit(failed ? 1 : 0);
