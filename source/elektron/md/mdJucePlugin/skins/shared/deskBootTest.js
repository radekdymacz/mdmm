"use strict";
/* The native engine's start-up picture (BootArt, deskBoot.js): 160 x 48 characters, the words
   stand still from END on, the line at the bottom is there only when asked for, and the same moment gives the same picture.
     node deskBootTest.js */
const fs = require("fs"), path = require("path"), vm = require("vm");
let failures = 0;
const check = (ok, what) => { console.log((ok ? "  ok   " : "  FAIL ") + what); if (!ok) failures++; };
const src = fs.readFileSync(path.join(__dirname, "deskBoot.js"), "utf8"), art = src.slice(src.indexOf("const BootArt ="), src.indexOf("const Boot ="));
const BootArt = vm.runInNewContext(art + "BootArt");
const rows = (f, from, to) => f.slice(from, to).join("\n"), lit = s => /[^ \n]/.test(s);

const end = BootArt.frame(BootArt.END), WORDS = [20, 42];
check(end.length === 48 && end.every(r => r.length === 160), "48 rows of 160 characters");
check(BootArt.END <= 2000, "it is over within two seconds");
check(lit(rows(end, ...WORDS)) && rows(end, ...WORDS) === rows(BootArt.frame(BootArt.END + 5000), ...WORDS), "the words stand still from END on");
check(rows(end, 0, 20) !== rows(BootArt.frame(BootArt.END + 400), 0, 20), "the wave moves on");
check(!lit(rows(end, 42, 48)), "the bottom rows are free for the line");
check(rows(BootArt.frame(700), 0, 48) === rows(BootArt.frame(700), 0, 48), "one moment, one picture");
let ok = true;
for (let t = 0; t <= 4000; t += 20) ok = ok && BootArt.frame(t).every(r => r.length === 160 && /^[\x20-\x7e]*$/.test(r));
check(ok, "plain ASCII and the same size at any moment");
console.log(failures ? `${failures} failure(s)` : "deskBootTest: all passed");
process.exit(failures ? 1 : 0);
