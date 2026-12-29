"use strict";
/* The native engine's start-up picture (BootArt, deskBoot.js): 128 x 64 pixels as the firmware's screen comes, the words
   stand still from END on, the line at the bottom is there only when asked for, and the same moment gives the same picture.
     node deskBootTest.js */
const fs = require("fs"), path = require("path"), vm = require("vm");
let failures = 0;
const check = (ok, what) => { console.log((ok ? "  ok   " : "  FAIL ") + what); if (!ok) failures++; };
const src = fs.readFileSync(path.join(__dirname, "deskBoot.js"), "utf8"), art = src.slice(src.indexOf("const BootArt ="), src.indexOf("const Boot ="));
const BootArt = vm.runInNewContext(art + "BootArt");
const LINE = "CLICK OR PRESS ANY KEY", rows = (b, from, to) => Buffer.from(b.slice(from * 16, to * 16)).toString("hex");
const lit = h => /[1-9a-f]/.test(h);

const end = BootArt.frame(BootArt.END);
check(end.length === 1024, "1024 bytes, as Boot.lcd takes them");
check(BootArt.END <= 2000, "it is over within two seconds");
check(lit(rows(end, 28, 51)) && rows(end, 27, 53) === rows(BootArt.frame(BootArt.END + 5000), 27, 53), "the words stand still from END on");
check(rows(end, 0, 26) !== rows(BootArt.frame(BootArt.END + 400), 0, 26), "the wave moves on");
check(!lit(rows(end, 53, 64)) && lit(rows(BootArt.frame(BootArt.END, LINE), 57, 62)), "the bottom line only when there is one");
check(rows(BootArt.frame(BootArt.END, LINE), 0, 53) === rows(end, 0, 53), "the line changes nothing above it");
check(rows(BootArt.frame(700), 0, 64) === rows(BootArt.frame(700), 0, 64), "one moment, one picture");
let ok = true;
for (let t = 0; t <= 4000; t += 20) for (const l of ["", LINE, "STARTING"]) { const b = BootArt.frame(t, l); ok = ok && b.length === 1024; for (let y = 0; y < 64; y++) if (b[y * 16] & 0x80 || b[y * 16 + 15] & 1) ok = false; }
check(ok, "nothing touches the left or right edge, at any moment");
console.log(failures ? `${failures} failure(s)` : "deskBootTest: all passed");
process.exit(failures ? 1 : 0);
