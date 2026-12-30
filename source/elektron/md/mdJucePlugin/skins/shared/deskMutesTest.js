"use strict";
/* The mute pads (deskMutes.js) without a page: when waiting changes go out, and whose pattern counts.
     node deskMutesTest.js */
let failures = 0;
const check = (ok, what) => { console.log((ok ? "  ok   " : "  FAIL ") + what); if (!ok) failures++; };
const { MutePads } = require("./deskMutes.js");
const at = (since, len, ms) => MutePads.wait({ playing: true, len, ms, start: 1000 }, 1000 + since);
check(at(0, 16, 120) === 1848 && at(1800, 16, 120) === 48, "125 BPM: 72 ms before step 1");
check(at(1900, 16, 120) === 0, "a tap just before the end: at once, so it is still heard from step 1");
check(at(1920 + 100, 16, 120) === 1748 && at(-20, 16, 120) === 0, "a pass that began again before the page said so");
for (const [bpm, mult] of [[90, 1], [125, 1], [174, 1], [174, 2], [300, 2], [30, .75]]) {
	const ms = 15000 / bpm / mult, sent = 16 * ms - at(0, 16, ms);
	check(sent >= 45 - 1e-6 && sent <= 90 + 1e-6, `${bpm} BPM at ${mult}X: sent ${Math.round(sent)} ms before step 1`);
}
check(MutePads.wait({ playing: false, len: 16, ms: 120, start: 0 }, 9) === null && MutePads.wait(null, 9) === null && MutePads.wait({ playing: true, len: 16, ms: 120, start: null }, 9) === null, "nothing plays: no wait");
/* a page in the background: every third step, up to 100 ms late */
let w = null; for (const [s, late] of [[2, 90], [5, 100], [8, 10], [11, 70]]) w = MutePads.began(w, s, 120, 5000 + s * 120 + late);
check(w.start === 5010, "late reports: the earliest one tells when the pattern began");
check(MutePads.began(w, 1, 120, 7040).start === 6920 && MutePads.began(w, 12, 100, 6440).start === 5240, "a new pass and a new tempo start the count again");
check(MutePads.began(w, 12, 120, 5010 + 12 * 120 + 900).start === 5910, "stopped and started again: a new count");
const a = { playing: true, step: 3, len: 16, ms: 120 }, b = { playing: true, step: 3, len: 64, ms: 120 }, c = { playing: true, step: 0, len: 32, ms: 240 };
check(MutePads.longest([a, b]) === b && MutePads.longest([a, c]) === c && MutePads.longest([a, Object.assign({}, b, { playing: false })]) === a && MutePads.longest([]) === null, "the longer pattern that plays counts, by its time");
/* the plug-in packs its page from the files mdmmPlugins.cmake names: a script the page loads and the list forgets is missing only in the app */
const fs = require("fs"), path = require("path"), page = fs.readFileSync(path.join(__dirname, "../mdStudio/mdStudio.html"), "utf8");
const list = fs.readFileSync(path.join(__dirname, "../../mdmmPlugins.cmake"), "utf8").split("\n").filter(l => /^\s*"skins\/shared\//.test(l) && !/Test\.js"/.test(l)).join(" ");
const missing = [...page.matchAll(/<script src="(desk[^"]+)"/g)].map(m => m[1]).filter(f => !/SelfTest|Journey/.test(f) && fs.existsSync(path.join(__dirname, f)) && !list.includes(`"skins/shared/${f}"`));
check(!missing.length, "the app packs every shared script the page loads" + (missing.length ? ": not " + missing.join(", ") : ""));
console.log(failures ? failures + " failure(s)" : "all ok");
process.exit(failures ? 1 : 0);
