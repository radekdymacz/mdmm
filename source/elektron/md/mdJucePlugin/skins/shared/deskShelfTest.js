"use strict";
/* The shelf (deskShelf.js, both editors): the 16 marks of a pattern pad, then the wiring: both pages have the strip and load
   the file before the code that connects it, both stylesheets take its look, a click on PATTERN and KIT goes to the shelf
   and Alt to the full window, and every height the pages reckon with is the one the shelf leaves (--pvh, never 100vh
   alone). What it does on the page: the journeys *-shelf-*.
     node deskShelfTest.js */
const fs = require("fs"), path = require("path");
let failures = 0;
const check = (ok, what) => { console.log((ok ? "  ok   " : "  FAIL ") + what); if (!ok) failures++; };
const HERE = __dirname, SKINS = path.join(HERE, ".."), read = f => fs.readFileSync(path.join(SKINS, f), "utf8");
const { Shelf } = require("./deskShelf.js");

const bars = d => (d.match(/M/g) || []).length;
const steps = Array.from({ length: 16 }, (_, i) => i % 4 === 0);
let m = Shelf.marks(steps);
check(bars(m.on) === 4 && bars(m.off) === 12, "marks: 4 trigs, 12 dots");
m = Shelf.marks(null);
check(bars(m.on) === 0 && bars(m.off) === 16, "a pattern still being read: 16 dots");
m = Shelf.marks(Array(16).fill(true));
const ends = [...m.on.matchAll(/M([\d.]+) /g)].map(x => +x[1] + 2.2);
check(bars(m.on) === 16 && Math.max(...ends) <= 64, "16 trigs stay inside the box");
check(Shelf.open === null && Shelf.press("pat", null) === false, "not connected: nothing opens");
Shelf.draw(); Shelf.close();
check(Shelf.open === null, "not connected: draw and close do nothing");

const pages = { md: ["mdStudio/mdStudio.html", "mdStudio/mdDesk.css", "mdStudio/mdDeskLibrary.js"], mm: ["mmStudio/mmStudio.html", "mmStudio/mmStudio.css", "mmStudio/mmMockup.js"] };
for (const [ed, [html, css, js]] of Object.entries(pages)) {
	const h = read(html), c = read(css), j = read(js);
	check(/<section class="shelf" id="shelf"[^>]*hidden/.test(h), `${ed}: the page has the strip, closed`);
	const at = h.indexOf("deskShelf.js"), own = h.indexOf(path.basename(js));
	check((at >= 0 && at < own) || j.indexOf("const Shelf =") >= 0 && j.indexOf("const Shelf =") < j.lastIndexOf("Shelf.connect("), `${ed}: deskShelf.js is loaded before the code that connects it`);
	check(/\.shelfopen\{--pvh:/.test(c) && /\.shpad/.test(c), `${ed}: the stylesheet has the shelf`);
	const bare = (c.replace(/\/\*[\s\S]*?\*\//g, "").match(/clamp\([^;}]*100vh[^;}]*/g) || []).filter(r => !/var\(--pvh,\s*100vh\)/.test(r));
	check(!bare.length, `${ed}: every clamped height reckons with the shelf${bare.length ? ": " + bare.join(" | ") : ""}`);
	check(/Shelf\.press\("kit",\s*e\)/.test(j + h) || /Shelf\.press\("kit",\s*e\)/.test(read(js)), `${ed}: a click on KIT goes to the shelf`);
	check(/all:\s*kind\s*=>\s*toggleLib\(kind\)/.test(j), `${ed}: Alt opens the full window`);
}
if (failures) { console.log(`${failures} FAILED`); process.exit(1); }
console.log("deskShelfTest: all passed");
