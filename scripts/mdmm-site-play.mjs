#!/usr/bin/env node
// The browser version's two pages for the site (doc/modern-ux/SITE-PLAY.md). They are 5 MB each and are not in git.
//   node scripts/mdmm-site-play.mjs put DIR      copy "Machinedrum Editor.html" and "Monomachine Editor.html" from DIR into
//                                                site/public/play/app/, when they are the pages site/play.json names
//   node scripts/mdmm-site-play.mjs accept DIR   write new pages into site/play.json (a new build), then put them
//   node scripts/mdmm-site-play.mjs check        exit 1 unless both are there and are the pages play.json names
// Only the pages with our own sounds may be published. A page that holds the original machines' data is refused, and
// play.json pins each page's SHA-256, so no other page gets out by mistake. site/wrangler.jsonc runs `check` before a deploy.
import crypto from "node:crypto";
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";

const SITE = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "../site");
export const PAGES = { machinedrum: "Machinedrum Editor.html", monomachine: "Monomachine Editor.html" };
export const APP = path.join(SITE, "public/play/app");
const LIST = path.join(SITE, "play.json");

const fail = why => { throw new Error(why); };
const sha = bytes => crypto.createHash("sha256").update(bytes).digest("hex");
/* the place mdmm-web-original.mjs fills: anything in it is the original machines' data */
export const hasOriginal = bytes => /id="mdmm-original">(?!<\/script>)/.test(bytes.toString("latin1"));

function look(file, id, pinned) {
	if (!fs.existsSync(file)) fail(`${file} is missing`);
	const bytes = fs.readFileSync(file);
	if (hasOriginal(bytes)) fail(`${file} holds the original machines' data: not for the site`);
	const is = { sha256: sha(bytes), bytes: bytes.length };
	if (pinned && is.sha256 !== pinned[id]?.sha256) fail(`${file} is not the page site/play.json names (a new build: "accept" it)`);
	return is;
}

function main() {
	const [what, dir] = process.argv.slice(2);
	if (!(what === "check" || (["put", "accept"].includes(what) && dir))) {
		console.error("usage: node scripts/mdmm-site-play.mjs check | put DIR | accept DIR");
		process.exit(2);
	}
	const from = id => path.join(path.resolve(dir), PAGES[id]), to = id => path.join(APP, id + ".html"), ids = Object.keys(PAGES);
	if (what === "accept") {
		const list = Object.fromEntries(ids.map(id => [id, look(from(id), id)]));
		fs.writeFileSync(LIST, JSON.stringify(list, null, 2) + "\n");
	}
	const pinned = JSON.parse(fs.readFileSync(LIST, "utf8"));
	if (what !== "check") {
		for (const id of ids) look(from(id), id, pinned);
		fs.mkdirSync(APP, { recursive: true });
		for (const id of ids) fs.copyFileSync(from(id), to(id));
	}
	for (const id of ids) look(to(id), id, pinned);
	const extra = fs.readdirSync(APP).filter(f => !ids.some(id => f === id + ".html"));
	if (extra.length) fail(`${APP} holds more than the two pages: ${extra.join(", ")}`);
	console.log("site/public/play/app/: both editors, our own sounds");
}
if (process.argv[1] && import.meta.url === pathToFileURL(fs.realpathSync(process.argv[1])).href)
	try { main(); } catch (e) { console.error("mdmm-site-play: " + e.message); process.exit(1); }
