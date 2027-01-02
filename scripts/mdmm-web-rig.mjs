// The browser version's module without a browser, for its tests: the machine and the desk as two instances of the WebAssembly module, their
// packets carried by hand as the page's script does (source/elektron/web/page/mdmmWeb.js). The module: the script's first argument.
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
export const count = { failed: 0 };
export const check = (ok, what, more = "") => { if (!ok) count.failed++; console.log(`${ok ? "  ok  " : "  FAIL"} ${what} ${more}`); };
const put = (m, b) => { m.HEAPU8.set(b, m._mdmm_in(b.length)); return b.length; };
const take = m => { const out = []; for (let n; (n = m._mdmm_next());) { const p = m._mdmm_packet(); out.push(m.HEAPU8.slice(p, p + n)); } return out; };

export async function rig(mono) {
	const machine = await create(), desk = await create();
	if (original) {
		const why = machine._mdmm_original(put(machine, original));
		check(!machine.HEAPU8[why], "takes the original data", original.length + " bytes " + Buffer.from(machine.HEAPU8.subarray(why, machine.HEAPU8.indexOf(0, why))));
	}
	if (!mono) { const n = machine._mdmm_rom(0), b = machine.HEAPU8.slice(machine._mdmm_packet(), machine._mdmm_packet() + n); check(original ? n > 1000 && /^[ -~]{1,4}/.test(dec.decode(b.subarray(4, 12))) && new DataView(b.buffer).getUint32(0, true) > 20000 : !n || n > 1000, "the machine's own samples can be read", original ? dec.decode(b.subarray(4, 8)) : n + " bytes"); check(machine._mdmm_rom(48) === 0, "  and no more than 48"); }
	machine._mdmm_machine_start(mono); desk._mdmm_desk_start(mono);
	const r = { up: [], down: [], lag: 0, page: [], midi: [], state: null, frames: 0, busy: 0, peak: 0, sides: [0, 0], id: 0 };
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
			for (const p of take(machine)) if (p[0] === 83) r.state = p; else { if (p[0] === 77 && p[1] !== 0xf0) r.midi.push([...p.slice(1)]); r.up.push([now, p]); }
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
export { both };
