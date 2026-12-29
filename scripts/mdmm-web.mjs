#!/usr/bin/env node
// The editors in a browser, on our own engine (doc/modern-ux/WEB.md): builds the WebAssembly module (source/elektron/web)
// and writes each editor as ONE file that opens with a double-click: the page as it is in the skins, its stylesheets,
// scripts and fonts, the module and the audio worklet inside it.
//   node scripts/mdmm-web.mjs [--no-build] [--slots] [--out DIR] [md|mm|both]
//     --slots: pages that start only once scripts/mdmm-web-original.mjs has put the originals' data into them (that needs no
//       compiler); nothing of the data is in them before. Default folder then: temp/web-slots-pages.
// Needs Emscripten (EMSDK, or emcmake on the PATH), CMake and Ninja. Default folder: temp/web-pages.
import { execFileSync } from "node:child_process";
import fs from "node:fs";
import path from "node:path";
import zlib from "node:zlib";
import { fileURLToPath } from "node:url";

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const SKINS = path.join(ROOT, "source/elektron/md/mdJucePlugin/skins"), PAGE = path.join(ROOT, "source/elektron/web/page");
const usage = () => { console.error("usage: node scripts/mdmm-web.mjs [--no-build] [--slots] [--out DIR] [md|mm|both]"); process.exit(2); };
let out = "", build = true, slots = false, which = "both";
for (const a = process.argv.slice(2); a.length;) {
	const x = a.shift();
	if (x === "--no-build") build = false;
	else if (x === "--slots") slots = true;
	else if (x === "--out" && a.length) out = path.resolve(a.shift());
	else if (["md", "mm", "both"].includes(x)) which = x;
	else usage();
}

const BUILD = path.join(ROOT, slots ? "temp/web-slots" : "temp/web");
out = out || path.join(ROOT, slots ? "temp/web-slots-pages" : "temp/web-pages");

const run = (cmd, args) => execFileSync(cmd, args, { stdio: "inherit" });
if (build) {
	const emcmake = process.env.EMSDK ? path.join(process.env.EMSDK, "upstream/emscripten/emcmake") : "emcmake";
	/* each time: it looks whether the original data's folders are there */
	run(emcmake, ["cmake", "-S", path.join(ROOT, "source/elektron/web"), "-B", BUILD, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release", `-DMDMM_WEB_SLOTS=${slots ? "ON" : "OFF"}`]);
	run("cmake", ["--build", BUILD, "--target", "mdmm"]);
}

/* the folders with Elektron's own data (their scripts: scripts/mdmm-original-*.py), compiled in when they are there */
const ORIGINAL = ["originalSamples", "originalTables", "originalContent"].filter(d => !slots && fs.existsSync(path.join(ROOT, "source/elektron/native", d)));

const read = f => fs.readFileSync(f, "utf8");
const version = (read(path.join(SKINS, "../mdmmPlugins.cmake")).match(/set\(MDMM_EDITOR_VERSION ([\d.]+)\)/) || [])[1] || "0.0.0";
const EDITORS = {
	md: { name: "Machinedrum", dirs: ["mdStudio", "shared"], page: "mdStudio/mdStudio.html", mono: false },
	mm: { name: "Monomachine", dirs: ["mmStudio", "shared", "mdStudio"], page: "mmStudio/mmStudio.html", mono: true }
};
const TESTS = /(SelfTest|Journeys?)\.js$/;		// the editors' own tests: not for a person's page
const script = s => s.replace(/<\/(script)/gi, "<\\/$1").replace(/<!--/g, "<\\!--");
const glue = read(path.join(BUILD, "mdmm.js"));
const wasm = zlib.gzipSync(fs.readFileSync(path.join(BUILD, "mdmm.wasm")), { level: 9 }).toString("base64");

fs.mkdirSync(out, { recursive: true });
for (const [id, e] of Object.entries(EDITORS)) {
	if (which !== "both" && which !== id) continue;
	const find = name => { for (const d of e.dirs) { const f = path.join(SKINS, d, name); if (fs.existsSync(f)) return f; } throw new Error(`${e.name}: no ${name}`); };
	const css = name => read(find(name)).replace(/url\("(fonts\/[^"]+)"\)/g, (_, f) => `url("data:font/ttf;base64,${fs.readFileSync(find(f)).toString("base64")}")`);
	const head = `<style>${read(path.join(PAGE, "mdmmWeb.css"))}</style>
<script type="text/plain" id="mdmm-wasm">${wasm}</script>
<script type="text/plain" id="mdmm-worklet">${script(glue + "\n" + read(path.join(PAGE, "mdmmWorklet.js")))}</script>
${slots ? '<script type="text/plain" id="mdmm-original"></script>\n' : ""}<script>
window.MDMM_WEB = { mono: ${e.mono}, name: "${e.name}", version: "${version}",
	/* the bytes packed in this page: the module, and the originals' data in a page made for it (null: another page) */
	unpack: async id => {
		const packed = Uint8Array.from(atob(document.getElementById(id).textContent), c => c.charCodeAt(0));
		return new Response(new Blob([packed]).stream().pipeThrough(new DecompressionStream("gzip"))).arrayBuffer();
	},
	wasm: () => MDMM_WEB.unpack("mdmm-wasm"),
	original: async () => {
		const e = document.getElementById("mdmm-original");
		if (!e) return null;
		if (!e.textContent) throw new Error("This page waits for the original data: scripts/mdmm-web-original.mjs puts it in.");
		return MDMM_WEB.unpack("mdmm-original");
	},
	worklet: () => document.getElementById("mdmm-worklet").textContent };
</script>
<script>${script(glue)}</script>
<script>${script(read(path.join(PAGE, "mdmmWeb.js")))}</script>
`;
	let html = read(path.join(SKINS, e.page));
	html = html.replace(/<link rel="stylesheet" href="([^"]+)">/g, (_, n) => `<style>${css(n)}</style>`);
	html = html.replace(/<script src="([^"]+)"><\/script>\n?/g, (_, n) => TESTS.test(n) ? "" : `<script>/* ${n} */\n${script(read(find(n)))}</script>\n`);
	html = html.replace("</head>", () => head + "</head>");
	if (/<(script|link)[^>]* (src|href)=/.test(html.replace(/<script[\s\S]*?<\/script>/g, ""))) throw new Error(e.name + ": a file is still outside the page");
	const file = path.join(out, `${e.name} Editor.html`);
	fs.writeFileSync(file, html);
	console.log(`${file}  ${(html.length / 1048576).toFixed(1)} MB`);
}
console.log(ORIGINAL.length ? `With original Elektron data (${ORIGINAL.join(", ")}): for this computer only, do not publish or send these pages.` : slots ? "Without original Elektron data: scripts/mdmm-web-original.mjs puts it in." : "Without original Elektron data.");
