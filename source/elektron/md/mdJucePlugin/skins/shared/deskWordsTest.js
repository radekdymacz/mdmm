"use strict";
/* The words a user reads: no message number (SysEx 0x59), no "not verified" and no "(measured)" in a text or a tooltip of
   either page; "plug-in" only where the page knows that it runs in one. Comments are not read.
     node deskWordsTest.js */
const fs = require("fs"), path = require("path");
let failures = 0;
const check = (ok, what) => { console.log((ok ? "  ok   " : "  FAIL ") + what); if (!ok) failures++; };
const SKINS = path.join(__dirname, "..");
const list = dir => fs.readdirSync(path.join(SKINS, dir)).filter(f => /\.(js|html)$/.test(f) && !/Test\.js$|Journ|Mockup|mmStudio\.html/.test(f)).map(f => path.join(dir, f));
/* the texts of a file: its comments go, the line numbers stay */
const plain = s => s.replace(/\/\*[\s\S]*?\*\/|<!--[\s\S]*?-->/g, m => m.replace(/[^\n]/g, " ")).replace(/(^|[\s;{}])\/\/[^\n]*/gm, "$1");
/* the lines that may say plug-in: Audio in a plug-in, a host that stopped, the CPU card (it names both), a mode's name in the code */
const PLUGIN = [/!D\.standalone/, /The host is not running audio/, /the standalone app: quit/, /Mods\.runs === "plug-in"/, /bthe plug-in.b.gi/];
const words = [[/SysEx 0x[0-9A-F]{2}|\(0x[0-9A-F]{2}\)/, "a message number"], [/not verified/i, "not verified"], [/\((?:not )?measured/i, "(measured)"]];
for (const dir of ["shared", "mdStudio", "mmStudio", "mmStudio/src"]) {
	const bad = [];
	for (const f of list(dir))
		plain(fs.readFileSync(path.join(SKINS, f), "utf8")).split("\n").forEach((l, i) => {
			for (const [re, what] of words) if (re.test(l)) bad.push(`${f}:${i + 1} ${what}`);
			if (/[^"\w]plug-in|plug-in[^"\w]/i.test(l) && !PLUGIN.some(re => re.test(l))) bad.push(`${f}:${i + 1} plug-in`);
		});
	check(!bad.length, `${dir}: plain words${bad.length ? ": " + bad.slice(0, 12).join(", ") : ""}`);
}
console.log(failures ? failures + " failure(s)" : "all ok");
process.exit(failures ? 1 : 0);
