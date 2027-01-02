#!/usr/bin/env node
// The editors in a browser, on our own engine (doc/modern-ux/WEB.md): builds the WebAssembly module (source/elektron/web)
// and writes each editor as ONE file that opens with a double-click: the page as it is in the skins, its stylesheets,
// scripts and fonts, the module and the audio worklet inside it.
//   node scripts/mdmm-web.mjs [--no-build] [--slots] [--out DIR] [md|mm|both|pair|phone|all]
//     both: the two pages, an editor each; pair: both editors in one page for a computer (source/elektron/web/pair)
//     phone: both machines in one page for a phone (source/elektron/web/phone); all, the default: the four pages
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
const usage = () => { console.error("usage: node scripts/mdmm-web.mjs [--no-build] [--slots] [--out DIR] [md|mm|both|pair|phone|all]"); process.exit(2); };
let out = "", build = true, slots = false, which = "all";
for (const a = process.argv.slice(2); a.length;) {
	const x = a.shift();
	if (x === "--no-build") build = false;
	else if (x === "--slots") slots = true;
	else if (x === "--out" && a.length) out = path.resolve(a.shift());
	else if (["md", "mm", "both", "pair", "phone", "all"].includes(x)) which = x;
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
const edition = (read(path.join(SKINS, "../mdmmPlugins.cmake")).match(/set\(MDMM_EDITOR_EDITION "([^"]+)"\)/) || [])[1] || version;	/* the name a person sees: "1.0 RC5" */
const EDITORS = {
	md: { name: "Machinedrum", dirs: ["mdStudio", "shared"], page: "mdStudio/mdStudio.html", mono: false },
	mm: { name: "Monomachine", dirs: ["mmStudio", "shared", "mdStudio"], page: "mmStudio/mmStudio.html", mono: true }
};
const TESTS = /(SelfTest|Journeys?)\.js$/;		// the editors' own tests: not for a person's page
const script = s => s.replace(/<\/(script)/gi, "<\\/$1").replace(/<!--/g, "<\\!--");
const glue = read(path.join(BUILD, "mdmm.js"));
const wasm = zlib.gzipSync(fs.readFileSync(path.join(BUILD, "mdmm.wasm")), { level: 9 }).toString("base64");

/* what every page carries: the module, the audio worklet, and how a page gets at them */
const packed = facts => `<script type="text/plain" id="mdmm-wasm">${wasm}</script>
<script type="text/plain" id="mdmm-worklet">${script(glue + "\n" + read(path.join(PAGE, "mdmmWorklet.js")))}</script>
${slots ? '<script type="text/plain" id="mdmm-original"></script>\n' : ""}<script>
window.MDMM_WEB = { ${facts}, version: "${version}", edition: "${edition}",
	/* the bytes packed in this page: the module, and the originals' data in a page made for it (null: another page) */
	unpack: async id => {
		const text = document.getElementById(id).textContent, packed = Uint8Array.fromBase64 ? Uint8Array.fromBase64(text) : ((s, b = new Uint8Array(s.length)) => { for (let i = 0; i < b.length; i++) b[i] = s.charCodeAt(i); return b; })(atob(text));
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
`;
const write = (name, html) => {
	if (/<(script|link)[^>]* (src|href)=(?!"data:)/.test(html.replace(/<script[\s\S]*?<\/script>/g, ""))) throw new Error(name + ": a file is still outside the page");
	const file = path.join(out, name + " Editor.html");
	fs.writeFileSync(file, html);
	console.log(`${file}  ${(html.length / 1048576).toFixed(1)} MB`);
};

fs.mkdirSync(out, { recursive: true });
/* an editor's page; packed: the module and the rest are in it, else it stands in a frame of the page that has them */
const editor = (e, own) => {
	const find = name => { for (const d of e.dirs) { const f = path.join(SKINS, d, name); if (fs.existsSync(f)) return f; } throw new Error(`${e.name}: no ${name}`); };
	const css = name => read(find(name)).replace(/url\("(fonts\/[^"]+)"\)/g, (_, f) => `url("data:font/ttf;base64,${fs.readFileSync(find(f)).toString("base64")}")`);
	const head = `<style>${read(path.join(PAGE, "mdmmWeb.css"))}${e.mono ? "" : read(path.join(PAGE, "mdmmSampler.css"))}</style>
${own ? packed(`mono: ${e.mono}, name: "${e.name}"`) : `<script>window.MDMM_WEB = { ...parent.MDMM_WEB, mono: ${e.mono}, name: "${e.name}", create: o => parent.createMdmm(o), pair: parent.Pair.side(${e.mono ? 1 : 0}) };</script>\n`}<script>${script('"use strict";\n' + read(path.join(PAGE, "mdmmRender.js")) + read(path.join(PAGE, "mdmmKept.js")).replace('"use strict";\n', "") + read(path.join(PAGE, "mdmmMidiIn.js")).replace('"use strict";\n', "") + (e.mono ? "" : ["mdmmMic.js", "mdmmLibrary.js", "mdmmSteps.js", "mdmmSampler.js"].map(f => read(path.join(PAGE, f)).replace('"use strict";\n', "")).join("")) + read(path.join(PAGE, "mdmmWeb.js")).replace('"use strict";\n', ""))}</script>
`;
	let html = read(path.join(SKINS, e.page));
	html = html.replace(/<link rel="stylesheet" href="([^"]+)">/g, (_, n) => `<style>${css(n)}</style>`);
	html = html.replace(/<script src="([^"]+)"><\/script>\n?/g, (_, n) => TESTS.test(n) ? "" : `<script>/* ${n} */\n${script(read(find(n)))}</script>\n`);
	return html.replace("</head>", () => head + "</head>");
};
for (const [id, e] of Object.entries(EDITORS)) if (["all", "both", id].includes(which)) write(e.name, editor(e, true));
if (["all", "pair"].includes(which)) {
	const P = path.join(ROOT, "source/elektron/web/pair");
	write("Machinedrum and Monomachine", read(path.join(P, "pair.html")).replace("</body>", () => Object.entries(EDITORS).map(([id, e]) =>
		`<script type="text/plain" id="mdmm-page-${id}">${zlib.gzipSync(editor(e, false), { level: 9 }).toString("base64")}</script>\n`).join("")
		+ packed(`name: "mdmm"`) + `<script>${script(read(path.join(SKINS, "shared/deskDocs.js")) + read(path.join(P, "pair.js")).replace('"use strict";\n', ""))}</script>\n</body>`));
}
if (["all", "phone"].includes(which)) {
	/* the phone page: its own files, and the desktop editors' tables (the same names stand in both, so each set in a function) */
	const P = path.join(ROOT, "source/elektron/web/phone"), skin = f => read(path.join(SKINS, f)), font = (family, weight, f) => `@font-face{font-family:"${family}";font-weight:${weight};src:url("data:font/ttf;base64,${fs.readFileSync(path.join(SKINS, "mdStudio/fonts", f)).toString("base64")}") format("truetype")}\n`;
	const tables = `const MDX = (() => {\n${skin("shared/deskDocs.js")}\n${skin("mdStudio/mdDeskModel.js")}\n${skin("mdStudio/mdDeskSoundGroups.js")}\nreturn { storeDoc, slots, catalogueIndex, synTable, nameOf, fxrtKey, machineFacts };\n})();
const MMX = (() => {\n${skin("mmStudio/src/40-data.js")}\n${skin("mmStudio/src/85-sound-groups.js")}\nreturn { MACH, FIXED, EN, TAB, tabAt, tabStep, SIGNED, BBOX, CCBASE, mmSoundGroups, PAGES, machName };\n})();
const storeDoc = MDX.storeDoc;\n${skin("shared/deskValueNames.js").replace('"use strict";\n', "")}\n${skin("shared/deskWords.js").replace('"use strict";\n', "")}\n`;
	const boot = skin("shared/deskBoot.js"), art = boot.slice(boot.indexOf("const BootArt ="), boot.indexOf("const Boot ="));
	const css = font("Barlow Condensed", 500, "BarlowCondensed-Medium.ttf") + font("Barlow Condensed", 600, "BarlowCondensed-SemiBold.ttf") + font("IBM Plex Mono", "400 600", "IBMPlexMono-Medium.ttf") + font("Silkscreen", 400, "Silkscreen-Regular.ttf") + read(path.join(P, "phone.css"));
	write("Phone", read(path.join(P, "phone.html")).replace("</head>", () => `<link rel="apple-touch-icon" href="data:image/png;base64,${fs.readFileSync(path.join(P, "icon.png")).toString("base64")}">\n<style>${css}</style>\n</head>`)
		.replace("</body>", () => packed(`name: "mdmm", edition: "${edition}"`) + [tables, art, `/* mdmmRender.js */\n` + read(path.join(PAGE, "mdmmRender.js")), `/* mdmmKept.js */\n` + read(path.join(PAGE, "mdmmKept.js")), ...["phoneHost.js", "phoneGraphs.js", "phoneModel.js", "phoneUi.js", "phoneTime.js", "phoneMutes.js", "phonePages.js", "phoneTracks.js", "phonePast.js", "phoneTools.js", "phoneSounds.js", "phoneLayers.js", "phoneBeats.js", "phoneSong.js", "phoneFiles.js", "phoneSampler.js", "phoneStart.js"].map(f => `/* ${f} */\n` + read(path.join(P, f)))].map(s => `<script>${script(s)}</script>\n`).join("") + "</body>"));
}
console.log(ORIGINAL.length ? `With original Elektron data (${ORIGINAL.join(", ")}): for this computer only, do not publish or send these pages.` : slots ? "Without original Elektron data: scripts/mdmm-web-original.mjs puts it in." : "Without original Elektron data.");
