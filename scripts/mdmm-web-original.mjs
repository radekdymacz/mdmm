#!/usr/bin/env node
// Puts the originals' samples, tables and factory content into the browser version's pages, on the computer that has them:
// no compiler, only node. The pages are the ones scripts/mdmm-web.mjs --slots made, which hold none of it.
//   node scripts/mdmm-web-original.mjs [--native DIR] --pages DIR --out DIR
//   node scripts/mdmm-web-original.mjs [--native DIR] --block FILE      (the data alone: scripts/mdmm-app-original.py)
//     --native: the folder with originalSamples/, originalTables/ and originalContent/ (default: source/elektron/native here)
//     --pages:  the folder with the pages to fill
//     --out:    where the filled pages go. They hold Elektron's data: for this computer only, not to publish or send.
// Everything is read and checked before anything is written; the page checks the data again when it starts.
import fs from "node:fs";
import path from "node:path";
import zlib from "node:zlib";
import { fileURLToPath, pathToFileURL } from "node:url";

const VERSION = 1;		// nativeOriginalData.cpp's
const SLOT = '<script type="text/plain" id="mdmm-original">';
const fail = why => { throw new Error(why); };

/* The numbers of an .inc file: "1,-2,\n". */
function numbers(file) {
	const text = fs.readFileSync(file, "utf8");
	if (/[^-0-9,\s]/.test(text)) fail(`${file}: not a row of numbers`);
	const n = text.split(",").map(s => s.trim()).filter(Boolean).map(Number);
	if (!n.length || n.some(v => !Number.isInteger(v))) fail(`${file}: not a row of numbers`);
	return n;
}

/* The three folders as the page's block (nativeOriginalData.h), and what is in it. */
export function block(native) {
	const dir = name => { const d = path.join(native, name); if (!fs.existsSync(d)) fail(`${d} is missing`); return d; };
	const entries = [], TYPE = { 1: Uint8Array, 2: Uint16Array, 4: Int32Array };
	const add = (name, width, values, rate = 0, label = "") => {
		const [lo, hi] = { 1: [0, 255], 2: [-32768, 65535], 4: [-2147483648, 2147483647] }[width];
		if (values.some(v => v < lo || v > hi)) fail(`${name}: a value does not fit`);
		entries.push({ name, width, rate, label, count: values.length, bytes: Buffer.from(TYPE[width].from(values).buffer) });
	};

	const tables = dir("originalTables"), readme = fs.readFileSync(path.join(tables, "README.md"), "utf8");
	for (const [, name, count] of readme.matchAll(/^\| `(\w+)\.inc` \| (\d+) \|$/gm)) {
		const v = numbers(path.join(tables, name + ".inc"));
		if (v.length !== +count) fail(`originalTables/${name}.inc: ${v.length} words, its README says ${count}`);
		add("t/" + name, WORDS16.has(name) ? 2 : 4, v);
	}
	const tableCount = entries.length;
	if (!tableCount) fail("originalTables/ has no tables");

	const samples = dir("originalSamples"), code = fs.readFileSync(path.join(samples, "originalSamples.cpp"), "utf8");
	const slots = new Map([...code.matchAll(/s\.romSlots\[\d+\] = \{(romSlot_\d\d), (\d+), (\d+), "([^"]*)"\};/g)].map(m => [m[1], { count: +m[2], rate: +m[3], label: m[4] }]));
	const loops = [...code.matchAll(/^\s*s\.romSlots\[(\d+)\]\.loop = (\d+), s\.romSlots\[\1\]\.loopEnd = (\d+);$/gm)].map(m => [+m[1], +m[2], +m[3]]);
	const wanted = [...code.matchAll(/^#include "(\w+)\.inc"$/gm)].map(m => m[1]);
	if (!wanted.length) fail("originalSamples/originalSamples.cpp names no samples");
	for (const name of wanted) {
		const v = numbers(path.join(samples, name + ".inc")), slot = slots.get(name);
		if (/^romSlot_/.test(name) && !(slot && slot.count === v.length)) fail(`originalSamples/${name}.inc: not the length its .cpp says`);
		slot ? add("s/" + name, 2, v, slot.rate, slot.label) : add("s/" + name, 4, v);
	}

	const loopAt = new Array(96).fill(-1);		// from where to where a sample goes on sounding
	for (const [slot, from, to] of loops) {
		const s = slots.get("romSlot_" + String(slot + 1).padStart(2, "0"));
		if (!s || from >= to || to > s.count) fail(`originalSamples.cpp: the loop of ROM slot ${slot + 1} is outside its sample`);
		loopAt.splice(slot * 2, 2, from, to);
	}
	if (loops.length) add("s/romLoops", 4, loopAt);

	const content = dir("originalContent");
	for (const name of ["machinedrum", "monomachine"]) {
		const v = numbers(path.join(content, name + ".inc"));
		if (v[0] !== 0xf0 || v[v.length - 1] !== 0xf7) fail(`originalContent/${name}.inc: not a row of SysEx dumps`);
		add("c/" + name, 1, v);
	}

	const u32 = n => { const b = Buffer.alloc(4); b.writeUInt32LE(n); return b; }, text = s => { const b = Buffer.from(s, "utf8"); return Buffer.concat([u32(b.length), b]); };
	const body = Buffer.concat([u32(entries.length), ...entries.flatMap(e => [text(e.name), u32(e.width), u32(e.count), u32(e.rate), text(e.label), e.bytes])]);
	let h = 2166136261;
	for (const b of body) h = Math.imul(h ^ b, 16777619) >>> 0;
	return { data: Buffer.concat([Buffer.from("MDMMORIG"), u32(VERSION), u32(20 + body.length), u32(h), body]),
		says: `${tableCount} tables, ${wanted.length - slots.size} recordings, ${slots.size} ROM slots (${loops.length} loop), factory content of both machines` };
}
const WORDS16 = new Set(["mdSampleLaw"]);

function main() {
	const usage = () => { console.error("usage: node scripts/mdmm-web-original.mjs [--native DIR] (--pages DIR --out DIR | --block FILE)"); process.exit(2); };
	const opt = { native: path.resolve(path.dirname(fileURLToPath(import.meta.url)), "../source/elektron/native"), pages: "", out: "", block: "" };
	for (const a = process.argv.slice(2); a.length;) {
		const x = a.shift().replace(/^--/, "");
		if (!(x in opt) || !a.length) usage();
		opt[x] = path.resolve(a.shift());
	}
	if (opt.block && !opt.pages && !opt.out) {
		const { data, says } = block(opt.native);
		fs.writeFileSync(opt.block, data);
		return console.log(`${opt.block}: ${says}; ${data.length} bytes, format ${VERSION}.`);
	}
	if (!opt.pages || !opt.out || opt.block) usage();
	if (opt.pages === opt.out) fail("--out must be another folder than --pages");
	const { data, says } = block(opt.native), packed = zlib.gzipSync(data, { level: 9 }).toString("base64");
	const pages = fs.readdirSync(opt.pages).filter(f => f.endsWith(".html")).map(f => {
		const html = fs.readFileSync(path.join(opt.pages, f), "utf8");
		if (html.split(SLOT + "</script>").length !== 2) fail(`${f}: no place for the data (made by mdmm-web.mjs --slots, and not filled yet?)`);
		return [f, html.replace(SLOT + "</script>", () => SLOT + packed + "</script>")];
	});
	if (!pages.length) fail(`${opt.pages}: no pages`);
	fs.mkdirSync(opt.out, { recursive: true });
	for (const [f, html] of pages) {
		fs.writeFileSync(path.join(opt.out, f), html);
		console.log(`${path.join(opt.out, f)}  ${(html.length / 1048576).toFixed(1)} MB`);
	}
	console.log("These pages hold Elektron's data: for this computer only, do not publish or send them.");
	console.log(`Put in: ${says}; ${data.length} bytes, format ${VERSION}.`);
}
if (process.argv[1] && import.meta.url === pathToFileURL(fs.realpathSync(process.argv[1])).href)
	try { main(); } catch (e) { console.error("mdmm-web-original: " + e.message); process.exit(1); }
