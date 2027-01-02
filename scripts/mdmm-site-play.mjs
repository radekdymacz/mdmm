#!/usr/bin/env node
// The browser version's two pages (both editors for a computer, and both machines for a phone) for the site (doc/modern-ux/SITE-PLAY.md). They are 4 to 5 MB each and are not in git: the release holds them.
//   node scripts/mdmm-site-play.mjs put DIR      copy the pages from DIR (the names in PAGES, or those on the release) into
//                                                site/public/play/app/, when they are the pages site/play.json names
//   node scripts/mdmm-site-play.mjs accept DIR TAG   write new pages, and the guide PDFs, into site/play.json for release TAG, then put them.
//                                                TAG "none": for a preview, a deploy then stops
//   node scripts/mdmm-site-play.mjs fetch        take them from the GitHub release play.json names, unless they are there already
//   node scripts/mdmm-site-play.mjs check        exit 1 unless all are there and are the pages play.json names
//   node scripts/mdmm-site-play.mjs newer DIR ID     the site gets a newer page (editors or phone) than the release holds: written into play.json
//                                                under "newer", so what is pinned for the release stays, then put. `accept` ends it
//   accept ... --with-original                  the pages in DIR may hold the original machines' kits, patterns and sounds
// The Sampler's starter sounds (DIR/starter-sounds, when the computer page has a library) travel with the pages: play.json pins
// each file, and they are not in git either. They are not on a release yet: `fetch` takes them only from where they are.
// play.json pins each page's SHA-256, so no other page gets out by mistake. A page with the original machines' data is
// refused unless play.json marks that very file with "original": true: the owner's decision for the two web pages of 1.0. Such a page is never in git. site/wrangler.jsonc runs `fetch` before a deploy,
// which ends in the same check.
import crypto from "node:crypto";
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";
import zlib from "node:zlib";

const SITE = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "../site");
export const PAGES = { editors: "Machinedrum and Monomachine Editor.html", phone: "Phone Editor.html" };
export const APP = path.join(SITE, "public/play/app");
const LIST = path.join(SITE, "play.json");
const RELEASES = "https://github.com/radekdymacz/mdmm/releases/download/";
/* the names on the release: GitHub turns a space into a dot */
export const ASSETS = { editors: "mdmm-Both-Editors-Browser.html", phone: "mdmm-Phone-Browser.html" };

/* the page the site serves: the release's, or a newer one that no release holds */
const served = (pinned, id) => pinned.newer?.[id] || pinned[id];

const fail = why => { throw new Error(why); };
const sha = bytes => crypto.createHash("sha256").update(bytes).digest("hex");
/* the place mdmm-web-original.mjs fills: anything in it is the original machines' data. The page with both editors has each of
   them packed inside, so those are opened too */
export const hasOriginal = bytes => {
	const page = bytes.toString("latin1");
	return /id="mdmm-original">(?!<\/script>)/.test(page) || [...page.matchAll(/id="mdmm-page-\w+">([^<]+)</g)].some(m => hasOriginal(zlib.gunzipSync(Buffer.from(m[1], "base64"))));
};

/* on the site the phone page starts without a network too: this tag tells it that phone-sw.js is beside it */
const TAG = '<meta name="mdmm-offline" content="1">', HEAD = '<meta charset="utf-8">';
function forSite(id, bytes) {
	if (id !== "phone") return bytes;
	const at = bytes.indexOf(HEAD);
	if (at < 0 || bytes.includes(TAG)) fail("the phone page has no place for the offline tag, or has it already");
	return Buffer.concat([bytes.subarray(0, at + HEAD.length), Buffer.from(TAG), bytes.subarray(at + HEAD.length)]);
}
function asReleased(id, bytes) {
	const at = id === "phone" ? bytes.indexOf(TAG) : -1;
	return at < 0 ? bytes : Buffer.concat([bytes.subarray(0, at), bytes.subarray(at + TAG.length)]);
}

function look(file, id, pinned, site, allowed) {
	if (!fs.existsSync(file)) fail(`${file} is missing`);
	const there = fs.readFileSync(file), bytes = site ? asReleased(id, there) : there;
	if (site && id === "phone" && !there.includes(TAG)) fail(`${file} has no offline tag: put it there with this script`);
	const is = { sha256: sha(bytes), bytes: bytes.length };
	if (hasOriginal(bytes)) {
		if (!(pinned ? served(pinned, id)?.original : allowed)) fail(`${file} holds the original machines' data, and site/play.json does not name it as such a page`);
		is.original = true;
	}
	if (pinned && is.sha256 !== served(pinned, id)?.sha256) fail(`${file} is not the page site/play.json names (a new build: "accept" it)`);
	return is;
}

/* the guide's PDFs, made by mdmm-guide-pdf.sh, travel the same way: pinned here, taken from the release */
const GUIDES = ["machinedrum-editor-guide.pdf", "monomachine-editor-guide.pdf"], GUIDE = path.join(SITE, "public/guide");

/* the starter sounds beside the computer page: {file: sha256}, or null when there are none */
const SOUNDS = "starter-sounds";
function sounds(dir) {
	const at = path.join(dir, SOUNDS);
	if (!fs.existsSync(at)) return null;
	const files = fs.readdirSync(at).sort(), odd = files.filter(f => f !== "sounds.json" && !/^[a-z]+\.flac$/.test(f));
	if (odd.length || !files.includes("sounds.json")) fail(`${at} is not a folder of starter sounds${odd.length ? ": " + odd.join(", ") : ""}`);
	return Object.fromEntries(files.map(f => [f, sha(fs.readFileSync(path.join(at, f)))]));
}
function sameSounds(dir, pinned) {
	if (JSON.stringify(sounds(dir)) !== JSON.stringify(pinned.sounds || null)) fail(`${path.join(dir, SOUNDS)} does not hold the starter sounds site/play.json names`);
}

async function main() {
	const args = process.argv.slice(2), allowed = args.includes("--with-original"), [what, dir, tag] = args.filter(a => a !== "--with-original"), ids = Object.keys(PAGES);
	if (!(["check", "fetch"].includes(what) || (what === "put" && dir) || (what === "newer" && dir && ids.includes(tag)) || (what === "accept" && dir && /^(none|mdmm-v[\w.-]+)$/.test(tag || "")))) {
		console.error("usage: node scripts/mdmm-site-play.mjs check | fetch | put DIR | newer DIR editors|phone [--with-original] | accept DIR TAG [--with-original]");
		process.exit(2);
	}
	const from = id => [PAGES[id], ASSETS[id]].map(f => path.join(path.resolve(dir), f)).find((f, i) => i || fs.existsSync(f)), to = id => path.join(APP, id + ".html");
	if (what === "accept") {
		const list = { release: tag === "none" ? "" : tag };
		for (const id of ids) list[id] = look(from(id), id, null, false, allowed);
		for (const g of GUIDES) list[g] = look(path.join(GUIDE, g), g);
		const s = sounds(path.resolve(dir)); if (s) list.sounds = s;
		fs.writeFileSync(LIST, JSON.stringify(list, null, 2) + "\n");
	}
	if (what === "newer") {
		const list = JSON.parse(fs.readFileSync(LIST, "utf8"));
		list.newer = { ...list.newer, [tag]: look(from(tag), tag, null, false, allowed) };
		fs.writeFileSync(LIST, JSON.stringify(list, null, 2) + "\n");
	}
	const pinned = JSON.parse(fs.readFileSync(LIST, "utf8"));
	const all = [...ids.map(id => ({ key: id, file: to(id), asset: ASSETS[id] })), ...GUIDES.map(g => ({ key: g, file: path.join(GUIDE, g), asset: g }))];
	fs.mkdirSync(APP, { recursive: true });
	if (["put", "accept", "newer"].includes(what)) {
		for (const id of ids) look(from(id), id, pinned);
		sameSounds(path.resolve(dir), pinned);
		fs.rmSync(path.join(APP, SOUNDS), { recursive: true, force: true });
		if (pinned.sounds) fs.cpSync(path.join(path.resolve(dir), SOUNDS), path.join(APP, SOUNDS), { recursive: true });
		for (const id of ids) fs.writeFileSync(to(id), forSite(id, fs.readFileSync(from(id))));
	}
	if (what === "fetch") {
		if (!pinned.release) fail("site/play.json names no release: its pages are for a preview only. \"accept\" the final ones with the release's tag");
		for (const { key, file, asset } of all) {
			if (fs.existsSync(file) && sha(asReleased(key, fs.readFileSync(file))) === served(pinned, key).sha256) { if (key !== "phone" || fs.readFileSync(file).includes(TAG)) continue; }
			if (pinned.newer?.[key]) fail(`${file} is a newer page than the release holds: put it from where it was built ("put DIR")`);
			const url = `${RELEASES}${pinned.release}/${asset}`, r = await fetch(url);
			if (!r.ok) fail(`${url}: ${r.status}`);
			const bytes = Buffer.from(await r.arrayBuffer());
			if (sha(bytes) !== pinned[key].sha256) fail(`${url} is not the file site/play.json names`);
			fs.writeFileSync(file, forSite(key, bytes));
		}
	}
	for (const { key, file } of what === "put" ? all.slice(0, ids.length) : all) look(file, key, pinned, true);
	sameSounds(APP, pinned);
	const extra = fs.readdirSync(APP).filter(f => f !== "phone-sw.js" && f !== SOUNDS && !ids.some(id => f === id + ".html"));
	if (extra.length) fail(`${APP} holds more than the two pages: ${extra.join(", ")}`);
	const original = ids.filter(id => served(pinned, id).original);
	console.log(`site: both editors, the phone page and both guides${original.length ? ", with the original kits and sounds in: " + original.join(", ") : ", our own sounds"}${pinned.release ? ", for " + pinned.release + Object.keys(pinned.newer || {}).map(id => ", with a newer " + id + " page").join("") : " (preview only)"}`);
}
if (process.argv[1] && import.meta.url === pathToFileURL(fs.realpathSync(process.argv[1])).href)
	try { await main(); } catch (e) { console.error("mdmm-site-play: " + e.message); process.exit(1); }
