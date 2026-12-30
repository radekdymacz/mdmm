"use strict";
/* The scale grid (deskScales.js): the same scales and places as the phone version, chords, the letter keys.
     node deskScalesTest.js */
const fs = require("fs"), path = require("path"), vm = require("vm");
let failures = 0;
const check = (ok, what) => { console.log((ok ? "  ok   " : "  FAIL ") + what); if (!ok) failures++; };
const { Scales } = require("./deskScales.js");
const web = path.join(__dirname, "../../../../web/phone"), model = fs.readFileSync(path.join(web, "phoneModel.js"), "utf8"), pages = fs.readFileSync(path.join(web, "phonePages.js"), "utf8");
const phone = vm.runInNewContext("(" + model.match(/const SCALES = (\{[\s\S]*?\});/)[1] + ")");
check(JSON.stringify(phone) === JSON.stringify(Scales.ALL), "the scales are the phone version's, in its order");
const body = n => pages.match(new RegExp("\\n\\t" + n + "\\(d\\) \\{ (.*) \\},\\n"))[1];
const s = { scale: "Minor", root: 0, oct: 3, chord: false }, ph = vm.runInNewContext("({ deg(d) { " + body("deg") + " }, notesOf(d) { " + body("notesOf") + " } })", { S: () => s, SCALES: phone, clamp: (v, a, b) => Math.min(b, Math.max(a, v)) });
let bad = 0;
for (const scale of Object.keys(Scales.ALL)) for (const root of [0, 5, 11]) for (const chord of [false, true]) { Object.assign(s, { scale, root, chord }); for (let d = 0; d < 24; d++) if (JSON.stringify(ph.notesOf(d)) !== JSON.stringify(Scales.notes(s, 48, d))) bad++; }
check(!bad, "every pad and chord plays the phone's notes" + (bad ? ": " + bad + " differ" : ""));
check(/o = L === 12 \? 5 : L >= 7 \? 3 : 2/.test(pages) && Scales.rowUp("All notes") === 5 && Scales.rowUp("Minor") === 3 && Scales.rowUp("Blues") === 2, "a row up is as far as on the phone");
const c = Scales.cells({ scale: "Minor", root: 0 }, 48, 12, 4);
check(c.length === 48 && c[36].d === 0 && c[36].n === 48 && c[36].kind === "root" && c[24].d === 3 && c[40].kind === "fifth", "the key note is at the lower left, a row up is three places on");
check(Scales.letter("Minor", "A") === 0 && Scales.letter("Minor", "K") === 7 && Scales.letter("Minor", "W") === 7 && Scales.letter("Blues", "P") === 12 && Scales.letter("Minor", "Q") === null, "the letter keys: A from the key note, W an octave higher");
check(Scales.notes({ scale: "Major", root: 0, chord: true }, 120, 3).every(n => n <= 127), "nothing over the top of MIDI");
check(JSON.stringify(Scales.valid({ on: 1, root: 99, scale: "x" })) === '{"on":true,"root":0,"scale":"Minor","chord":false}', "a kept choice that is no scale falls back");
console.log(failures ? failures + " failure(s)" : "all ok");
process.exit(failures ? 1 : 0);
