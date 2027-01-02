"use strict";
/* The Monomachine Editor's Sound page by function (MM-PORT-PLAN e) on the generated page (mmMockup.js): the
   groups table (85-sound-groups.js) puts every knob of every machine's SYNTHESIS page, and of the AMP, FILTER and
   EFFECTS pages, in exactly one group; every name in the table is a knob of its machine; every group's screen is
   an editor the page has (90-sound.js, ED.<name>) with its help; a group's knobs follow the manual's slots; and
   MUTATE's group scope (a group's title) moves those knobs and only those, by the page's rules (VOL TUNE INP stay).
   The layout (titles, screens and boxes level in a row, equal screens, no scroll at 1440 × 900 and 1280 × 760)
   needs a browser: the page measures it (MM-PORT-PLAN.md, phase 3). Then the values as the machine shows them (B-148 to
   B-151): signed BOFS and WOFS, the lists of FM frequencies, chord notes and DigiPRO waves, and the screens that draw them.
     node mmSoundTest.js */
const fs = require("fs"), path = require("path"), vm = require("vm");
let failures = 0;
const check = (ok, what) => { console.log((ok ? "  ok   " : "  FAIL ") + what); if (!ok) failures++; };

const page = fs.readFileSync(path.join(__dirname, "mmMockup.js"), "utf8");
const HEAD = /\n\/\* ---- (?:\d+-[\w-]+\.js|shared\/[\w-]+\.js) ---- \*\/\n/g;
const part = name => { const a = page.indexOf(`/* ---- ${name} ---- */\n`); if (a < 0) return ""; HEAD.lastIndex = a + 10; const m = HEAD.exec(page); return page.slice(a, m ? m.index : undefined); };
const data = part("40-data.js"), groups = part("85-sound-groups.js"), sound = part("90-sound.js"), genBlock = part("shared/deskGen.js"), mmGen = part("52-gen.js");
check(data && groups && sound && genBlock && mmGen, "the page has 40-data.js, 85-sound-groups.js, 90-sound.js and the generators");

const ctx = vm.createContext({ console });
vm.runInContext(data.replace(/^"use strict";/m, "") + "\n" + groups + "\n" + genBlock + "\n" + mmGen
	+ "\nthis.T = { MACH, FIXED, MM_SYN_TAB, MM_FIXED_TAB, mmSoundGroups, mmGroupCheck, mmMutate, synDefaults: typeof synDefaults === 'function' ? synDefaults : null };", ctx);
const T = ctx.T;
const machines = Object.keys(T.MACH);

/* ---- every knob once ---- */
const errs = machines.flatMap(m => T.mmGroupCheck(m));
check(!errs.length, `every knob of every page in exactly one group, for all ${machines.length} machines` + (errs.length ? ": " + errs.slice(0, 6).join("; ") : ""));
check(machines.every(m => m in T.MM_SYN_TAB) && Object.keys(T.MM_SYN_TAB).every(m => m in T.MACH), "the table has every machine of the page, and no other");
const noTable = machines.filter(m => T.mmSoundGroups(m).SYN.some(g => g.key === "syn"));
check(!noTable.length, "no machine's knob falls to the catch-all group" + (noTable.length ? ": " + noTable.join(" ") : ""));
/* a group is a few knobs (the boxes of one line), in the manual's slot order */
const big = [], order = [];
for (const m of machines) for (const pg of ["SYN", "AMP", "FLT", "EFX"]) for (const g of T.mmSoundGroups(m)[pg]) {
	if (g.idx.length > 4) big.push(`${m} ${pg} ${g.title}`);
	if (g.idx.some((i, k) => k && i < g.idx[k - 1])) order.push(`${m} ${g.title}`);
}
check(!big.length, "no group holds more than four knobs" + (big.length ? ": " + big.join(", ") : ""));
check(!order.length, "a group's knobs follow the page's slots" + (order.length ? ": " + order.join(", ") : ""));
/* the fixed pages: the same groups on every machine */
const fixedOf = m => ["AMP", "FLT", "EFX"].map(pg => T.mmSoundGroups(m)[pg].map(g => g.title + ":" + g.idx.join(",")).join("|")).join("/");
check(machines.every(m => fixedOf(m) === fixedOf(machines[0])), "AMP, FILTER and EFFECTS have the same groups on every machine: " + fixedOf(machines[0]).replace(/:[\d,]+/g, ""));

/* ---- every screen is an editor of the page, with its help ---- */
const eds = new Set([...sound.matchAll(/^ED\.(\w+)=/gm)].map(m => m[1]));
const tips = new Set([...(sound.match(/const SND_TIP=\{[\s\S]*?\};/) || [""])[0].matchAll(/(?:^|[{,\s])(\w+):"/g)].map(m => m[1]));
const used = new Set();
for (const m of machines) for (const pg of ["SYN", "AMP", "FLT", "EFX"]) for (const g of T.mmSoundGroups(m)[pg]) if (g.ed) used.add(g.ed);
const missing = [...used].filter(e => !eds.has(e)), untipped = [...used, "lfo"].filter(e => !tips.has(e));
check(!missing.length, `every group's screen is an editor of the page (${used.size} kinds)` + (missing.length ? ": missing " + missing.join(" ") : ""));
check(!untipped.length, "every screen has its help (SND_TIP)" + (untipped.length ? ": " + untipped.join(" ") : ""));
const plotted = machines.filter(m => T.mmSoundGroups(m).SYN.some(g => g.ed));
check(plotted.length >= machines.length - 2, `the synthesis page draws a picture on ${plotted.length} of ${machines.length} machines (GND-GND and GND-SIN have nothing to draw)`);

/* ---- MUTATE by group: the group's knobs, only those, by the page's rules ---- */
{
	const m = "SWAVE-SAW", g = T.mmSoundGroups(m), uni = g.SYN.find(x => x.key === "unison"), env = g.AMP.find(x => x.key === "envelope");
	const v = { SYN: [10, 20, 30, 0, 40, 50, 60, 64], AMP: [10, 20, 30, 40, 64, 100, 64, 0], FLT: Array(8).fill(30), EFX: Array(8).fill(30), LF1: Array(8).fill(1), LF2: Array(8).fill(1), LF3: Array(8).fill(1) };
	const base = [{ m, v }];
	const info = (t, pg, i) => { const n = pg === "SYN" ? T.MACH[m].p[i] : T.FIXED[pg][i]; return n ? { name: n, max: 127 } : null; };
	const spec = { tracks: [0], pages: [], extra: { 0: [...uni.idx.map(i => ["SYN", i]), ...env.idx.map(i => ["AMP", i]), ["SYN", 7], ["AMP", 5]] }, amount: 80, seed: 99, protect: ["VOL", "TUNE"] };
	const out = T.mmMutate(spec, base, info), keys = out.map(([, pg, i]) => pg + "." + i).sort();
	const want = [...uni.idx.map(i => "SYN." + i), ...env.idx.map(i => "AMP." + i)].sort();
	check(JSON.stringify(keys) === JSON.stringify(want), "a group scope moves its knobs only: " + keys.join(" ") + " (TUNE and VOL stay)");
	const both = T.mmMutate({ ...spec, pages: ["SYN"] }, base, info);
	check(both.length === new Set(both.map(([, pg, i]) => pg + i)).size, "a page and one of its groups in scope: each knob once");
	check(JSON.stringify(T.mmMutate(spec, base, info)) === JSON.stringify(out), "the same seed, the same values");
}

/* ---- the values as the machine shows them (B-148 to B-151): the page's state (50-state.js: meta, fmt) and a screen of
   90-sound.js on its own, with a drawing that only records its lines ---- */
const stateCtx = vm.createContext({ console });
vm.runInContext([data, genBlock, mmGen, part("50-state.js")].join("\n").replace(/^"use strict";/m, "")
	+ "\nthis.P = { S, meta, fmt, maxOf, tabStep, synDefaults };", stateCtx);
const P = stateCtx.P, stepTab = P.tabStep;
/* one screen editor (ED.<name>=... up to the next comment line) with the canvas helpers stubbed: line() records the y furthest from the middle line (mid) of its x */
const screen = (name, mid) => {
	const a = sound.indexOf(`ED.${name}=`), b = sound.indexOf("\n/*", a);
	stateCtx.mid = mid;
	vm.runInContext(`var ED=ED||{},drawn=[],labelled="";var grid=()=>{},railDraw=()=>{},cssv=()=>"#000",inkA=()=>"#000",label=(g,t)=>{labelled=t},
		line=(g,W,f)=>{let far=f(0);for(let x=0;x<W;x++){const y=f(x);if(Math.abs(y-mid)>Math.abs(far-mid))far=y}drawn.push(far);curve=f};var curve=null,HOST=HOST||{},dgWave=()=>null;`
		+ (stateCtx.V ? "" : sound.slice(sound.indexOf("const V=(pg)"), sound.indexOf("function railDraw")).replace(/^const /gm, "var ")
			+ "\n" + sound.split("\n").filter(l => /^(const dpWave=|const sidDuty=|const SFONT=|function wfDP\(|function hashN\()/.test(l)).join("\n").replace(/^const /gm, "var ")
				+ "\n" + sound.slice(sound.indexOf("function engWaves("), sound.indexOf("ED.enswave=")).replace(/^const /gm, "var ") + "\n") + sound.slice(a, b) + `;this.E={ED,get drawn(){return drawn},get labelled(){return labelled},get curve(){return curve},reset(){drawn=[];labelled=""}};`, stateCtx);
	return stateCtx.E;
};
/* a canvas context that draws nothing */
const G2D = new Proxy({}, { get: (_, k) => k === "measureText" ? () => ({ width: 20 }) : () => {}, set: () => true });
const MACH_P = m => T.MACH[m].p;
const box = (m, pg, name, v) => { P.S.sel = 0; P.S.tracks[0].m = m; const i = pg === "SYN" ? T.MACH[m].p.indexOf(name) : T.FIXED[pg].indexOf(name); const mt = P.meta(0, pg, i); return { mt, text: P.fmt(mt, v) }; };
{
	/* B-148: BOFS and WOFS are -64 to +63 (64 no sweep), the envelope drawn up for +, down for - */
	const ends = ["BOFS", "WOFS"].map(n => [0, 64, 127].map(v => box("SWAVE-SAW", "FLT", n, v).text).join(" "));
	check(ends.every(e => e === "-64 0 +63"), "BOFS and WOFS show -64 0 +63 at 0 64 127: " + ends.join(" | "));
	const H = 100, W = 200, mid = (22 + H - 10) / 2, E = screen("fenv", mid), f = P.S.tracks[0].v.FLT;
	const draw = (bofs, wofs) => { f[4] = 20; f[5] = 60; f[6] = bofs; f[7] = wofs; E.reset(); E.ED.fenv.draw(G2D, W, H); return E.drawn; };
	draw(64, 64); check(/depth 0/.test(E.labelled), "both at 0 (64): the envelope moves nothing, and the screen says so");
	draw(127, 0); check(/attack/.test(E.labelled) && E.drawn.length === 1, "an offset: the screen names its handles and draws the one envelope curve");
	/* the envelope is the screen (ATK, DEC); BOFS and WOFS are sliders beside it, a drag up or down covers -64 to +63 (I-043) */
	const G = E.ED.fenv.geo(W, H), hs = () => E.ED.fenv.handles(W, H), at = k => hs().find(h => h.k === k);
	check(G.sx > G.rw && G.sx + G.rw === W, `the envelope (${G.sx} px) is larger than its depth sliders (${G.rw} px)`);
	check(hs().map(h => h.k).join(" ") === "BOFS WOFS ATK DEC", "the handles: BOFS WOFS ATK DEC: " + hs().map(h => h.k).join(" "));
	f[6] = 64; f[7] = 64; at("BOFS").drag(0, 5000); at("WOFS").drag(0, -50);
	check(f[6] === 0 && f[7] === 127 && box("SWAVE-SAW", "FLT", "BOFS", f[6]).text === "-64" && box("SWAVE-SAW", "FLT", "WOFS", f[7]).text === "+63", `dragging BOFS to the foot gives -64 and WOFS to the top +63 (${f[6]}, ${f[7]})`);
	at("BOFS").drag(0, E.ED.fenv.Y(G, 64)); check(f[6] === 64 && box("SWAVE-SAW", "FLT", "BOFS", f[6]).text === "0", "BOFS dragged onto the zero line is 0 (64)");
	const ys = [0, 32, 64, 96, 127].map(v => E.ED.fenv.Y(G, v)); at("WOFS").drag(0, ys[1]);
	check(ys.every((y, k) => !k || y < ys[k - 1]) && f[7] === 32 && at("WOFS").y === ys[1], "the sliders are linear: a value's dot sits where it was dragged");
	f[6] = 90; f[7] = 40; f[4] = 40; const a0 = at("ATK").x; f[4] = 80; f[5] = 30;
	check(at("ATK").x > a0 && hs().filter(h => h.x < G.sx).map(h => h.k).join() === "ATK,DEC", "ATK and DEC sit on the envelope, BOFS and WOFS beside it");
	f[4] = 0; f[5] = 60; at("ATK").drag(5000, 0); check(f[4] === 127 && f[6] === 90 && f[7] === 40, "ATK to the right edge is 127 and leaves BOFS and WOFS alone");
	at("DEC").drag(0, 0); check(f[5] === 0, "DEC dragged left is 0");
	const F = screen("flt", 0), fl = n => { E.reset(); F.ED.flt.draw(G2D, 200, H); return F.drawn.length; };
	f[6] = 64; f[7] = 64; const none = fl(); f[6] = 30; const some = fl();
	check(none === 1 && some === 2, `the filter curve's dashed envelope peak only with an offset (BOFS 0: ${none} line, BOFS -34: ${some})`);
	const neutral = vm.runInContext("DEFV.FLT", stateCtx);
	check(neutral[6] === 64 && neutral[7] === 64, "a cleared track's FILTER page holds BOFS and WOFS 64, no sweep (the firmware's machine change writes 64): " + neutral.join(" "));
}
{
	/* B-149: the FM+ frequencies as the machine's LCD writes them (mmEditorProbeFirmwareTest enums, OS 1.32B) */
	const at = (m, n, vs) => vs.map(v => box(m, "SYN", n, v).text).join(" ");
	const stat = at("FM+STAT", "1FRQ", [0, 5, 6, 43, 48, 59, 80, 86, 102, 127]);
	check(stat === "1/64 1/64 1/32 3/8 5/32 1/2 1 1.25 2 4", "FM+STAT 1FRQ: " + stat);
	check(["FM+STAT.2FRQ", "FM+PAR.1FRQ", "FM+PAR.2FRQ", "FM+PAR.3FRQ"].every(k => at(...k.split("."), [0, 5, 6, 48, 127]) === "1/64 1/64 1/32 5/32 4"), "FM+STAT 2FRQ and FM+PAR 1FRQ 2FRQ 3FRQ: the same 24 entries");
	const d1 = at("FM+DYN", "1FRQ", [0, 1, 10, 11, 21, 40, 41, 92, 127]), d2 = at("FM+DYN", "2FRQ", [0, 8, 11, 40, 44, 102, 127]);
	check(d1 === "0.0 1/64 5/32 1.56 .171 2.0 .203 1.0 1.54", "FM+DYN 1FRQ: " + d1);
	check(d2 === "0.0 1/64 2.44 4.0 1/16 1.33 2.39", "FM+DYN 2FRQ: " + d2);
	const { mt } = box("FM+STAT", "SYN", "1FRQ", 0), tab = mt.tab;
	check(mt.max === 127 && tab.length === 24 && tab[0].lo === 0 && tab.every((e, k) => !k || e.lo > tab[k - 1].lo), "FM+STAT 1FRQ: 24 entries over 0-127, the full value to the machine");
	const steps = []; for (let v = 0, k = 0; k < 30; k++) { steps.push(v); v = stepTab(tab, v, 1); }
	check(new Set(steps).size === 24 && steps[1] === 6 && steps.at(-1) === 123 && stepTab(tab, 6, -1) === 0 && stepTab(tab, 0, -1) === 0, "a step moves one entry (0 6 11 ... 123, and stays at the ends)");
	check(stepTab(tab, 127, 1) === 127 && stepTab(tab, 125, 1) === 125 && stepTab(tab, 3, -1) === 3 && stepTab(tab, 0, -1) === 0, "a step past the first or last entry leaves the value as it is (127 up stays 127, 3 down stays 3)");
	const r1 = box("FM+DYN", "SYN", "1FRQ", 0).mt.tab.map(e => e.r), r2 = box("FM+DYN", "SYN", "2FRQ", 0).mt.tab.map(e => e.r);
	check(r1.length === 128 && r2.length === 128 && [r1, r2].every(r => r.every((x, k) => !k || x >= r[k - 1] - .0021)), "FM+DYN 1FRQ and 2FRQ: 128 texts, the ratios the drawing takes in line (the decimal point the LCD moves on 11-40 put back)");
	check(Math.abs(r1[11] - .156) < 1e-9 && Math.abs(r2[11] - .0244) < 1e-9 && r1[40] === .2 && r2[40] === .04, "the LCD's 1.56 (1FRQ 11) is 0.156, its 4.0 (2FRQ 40) is 0.04");
	const E = screen("fm", 0), c = { dataset: { k: "1FRQ 1FIN 1ENV 1FB" } };
	box("FM+STAT", "SYN", "1FRQ", 0); P.S.tracks[0].v.SYN[0] = 64; E.reset(); E.ED.fm.draw(G2D, 200, 100, c);
	check(E.labelled === "1FRQ 5/8" && E.ED.fm.frq("1FRQ").r === 5 / 8, "the FM screen's label and ratio are the machine's: " + E.labelled);
}
{
	/* B-150: the DigiPRO waves as the machine names them (OS 1.32B: 71 = D36, 127 = D64; 10 = S03, 34 = S09, 102 = S26, 126 = S32) */
	const at = (m, n, vs) => vs.map(v => box(m, "SYN", n, v).text).join(" ");
	const dd = ["DPRO-DDRW.WAV1", "DPRO-DDRW.WAV2", "DPRO-DENS.WAVE"].map(k => at(...k.split("."), [0, 1, 2, 71, 111, 127]));
	check(dd.every(x => x === "D01 SINE D01 SINE D02 HSIN D36 STR4 D56 MALÖ D64 FEMÖ"), "DPRO-DDRW WAV1 WAV2 and DPRO-DENS WAVE: D01-D64 with the LCD's names, two values a wave: " + dd[0]);
		const { mt } = box("DPRO-DDRW", "SYN", "WAV1", 0), names = mt.tab.map(e => e.n);
	check(names.length === 64 && new Set(names).size === 64 && names[0] === "SINE" && names[8] === "SYN1" && names[16] === "ORG1" && names[29] === "ELP1" && names[32] === "STR1" && names[40] === "WND1" && names[48] === "MALA" && names[56] === "FEMA", "the 64 D waves carry the LCD's names, none twice");
	check(mt.max === 127 && mt.tab.length === 64 && stepTab(mt.tab, 70, 1) === 72 && stepTab(mt.tab, 71, -1) === 68, "a step is one wave (two values), the full value to the machine");
	/* DPRO-WAVE WAVE: an enumeration of the catalogue (32 waves); the host turns the machine's value into its index */
	const cat = JSON.parse(fs.readFileSync(path.join(__dirname, "../../../../../../doc/modern-ux/mm-catalogue.json"), "utf8"));
	const wv = box("DPRO-WAVE", "SYN", "WAVE", 0).mt, catWaves = cat.machines.find(m => m.name === "DPRO-WAVE").enums["0"];
	check(wv.en && wv.en.length === 32 && P.maxOf(wv) === 31 && wv.en[0] === "S01" && wv.en[31] === "S32", "DPRO-WAVE WAVE: S01-S32, every one reachable");
	check(JSON.stringify(catWaves) === JSON.stringify(wv.en), "the catalogue names the same 32 waves (mmSynthEnum)");
	const idx = v => Math.min(31, Math.floor(v * 32 / 128)); /* mmConvert.js valueToPage */
	check([10, 34, 102, 126].map(v => P.fmt(wv, idx(v))).join(" ") === "S03 S09 S26 S32", "the machine's 10 34 102 126 are S03 S09 S26 S32 on the page");
	const E = screen("morph", 0), lab = (m, vals) => { box(m, "SYN", MACH_P(m)[0], 0); Object.entries(vals).forEach(([n, v]) => P.S.tracks[0].v.SYN[MACH_P(m).indexOf(n)] = v); E.reset(); E.ED.morph.draw(G2D, 200, 100); return E.labelled; };
	check(lab("DPRO-DDRW", { WAV1: 71, WAV2: 127, MIX: 30 }) === "D36 STR4 ↔ D64 FEMÖ · mix 30", "the DDRW screen names its waves as the machine: " + E.labelled);
	check(lab("DPRO-WAVE", { WAVE: 31, WPM: 0 }) === "S32 → a 33rd", "the DPRO-WAVE screen slides S32 into the wave behind it, not into S01: " + E.labelled);
	const W = screen("enswave", 0); box("DPRO-DENS", "SYN", "WAVE", 0); P.S.tracks[0].v.SYN[3] = 71; W.reset(); W.ED.enswave.draw(G2D, 200, 100);
	check(W.labelled === "wave D36 STR4", "the DENS wave screen: " + W.labelled);
	/* the waves as they are, when the host knows them: S01 a square, S02 a flat line; D01 up, D02 down */
	const flat = v => Array(128).fill(v), sq = flat(0).map((_, i) => i < 64 ? 1000 : -1000);
	const known = { original: true, single: [sq, flat(0)], digipro: [flat(1000), flat(-1000)] }, H = 100, Y = v => H / 2 + 6 - v * (H / 2 - 22), near = (a, b) => Math.abs(a - b) < .01;
	const E2 = screen("morph", 0), curve = (m, vals) => { box(m, "SYN", MACH_P(m)[0], 0); MACH_P(m).forEach((n, i) => P.S.tracks[0].v.SYN[i] = vals[n] || 0); E2.reset(); E2.ED.morph.draw(G2D, 200, H); return E2.curve; };
	stateCtx.HOST.waves = () => known;
	vm.runInContext("var RND=[0,0,0,0,0,0,0,0];", stateCtx);
	let y = curve("DPRO-WAVE", { WP: 32 });
	check(near(y(10), Y(0)) && near(y(30), Y(1)) && near(y(75), Y(-1)) && near(y(110), Y(0)), "DPRO-WAVE: up to WP the next wave, then the wave itself, in both cycles");
	y = curve("DPRO-DDRW", { WAV2: 2, MIX: 127 }); const all2 = y(20); y = curve("DPRO-DDRW", { WAV2: 2 });
	check(near(y(20), Y(1)) && near(all2, Y(-1)), "DPRO-DDRW: MIX 0 is WAV1, 127 is WAV2");
	/* the SID's mixed wave is the engine's, its pulse a square at either end of PW and closed in the middle */
	Object.assign(known, { sid: [flat(0).map((_, i) => i < 64 ? 500 : -1000)], drums: [] });
	const E3 = screen("sidwave", 0); box("SID-6581", "SYN", "WAVE", 0); P.S.tracks[0].v.SYN[MACH_P("SID-6581").indexOf("WAVE")] = 3; E3.reset(); E3.ED.sidwave.draw(G2D, 300, H);
	check(E3.labelled === "MIX" && Math.abs(E3.curve(30) - E3.curve(70)) > 40 && near(E3.curve(20), E3.curve(40)), "SID MIX: the wave the engine plays");
	const E4 = screen("pulse", 0), duty = v => { P.S.tracks[0].v.SYN[MACH_P("SID-6581").indexOf("PW")] = v; return E4.ED.pulse.duty(); };
	check([0, 32, 64, 96].map(duty).join(" ") === "0.5 0.75 0.985 0.75", "SID PW: 0 a square, 64 closed");
	/* SWAVE-ENS: one step a cycle is a saw, two opposite ones a pulse */
	const E5 = screen("enswave", 0), ens = (w, pw) => { box("SWAVE-ENS", "SYN", "WAVE", 0); ["WAVE", "PW"].forEach((n, i) => P.S.tracks[0].v.SYN[MACH_P("SWAVE-ENS").indexOf(n)] = [w, pw][i]); E5.reset(); E5.ED.enswave.draw(G2D, 200, H); return E5.labelled; };
	check(ens(0, 32) === "saw" && ens(127, 32) === "pulse 50%" && ens(127, 96) === "pulse 48%", "SWAVE-ENS: WAVE from a saw to a pulse, PW its width");
	/* DPRO-BBOX: the drum that Drums (94-drums.js) says */
	stateCtx.Drums = { at: 68, note() { return this.at; }, pick(n) { this.at = n; } };
	const E6 = screen("drum", 0); box("DPRO-BBOX", "SYN", "STRT", 0); E6.ED.drum.draw(G2D, 200, H);
	check(E6.labelled === "SHKR · G#4", "DPRO-BBOX: the drum that plays and its key: " + E6.labelled);
	const ar = E6.ED.drum.area(200); ar.y.drag(-21); const dn = stateCtx.Drums.at; ar.y.drag(700);
	check(dn === 65 && stateCtx.Drums.at === 71, "a drag down goes three drums back, up to the last one");
	/* a drag on the DigiPRO pictures: up and down the wave, of the half it starts in; sideways MIX */
	const E8 = screen("morph", 0), syn = n => P.S.tracks[0].v.SYN[MACH_P("DPRO-DDRW").indexOf(n)]; box("DPRO-DDRW", "SYN", "MIX", 0);
	MACH_P("DPRO-DDRW").forEach((n, i) => P.S.tracks[0].v.SYN[i] = { WAV1: 17, WAV2: 14, MIX: 73 }[n] || 0);
	E8.ED.morph.area(200, H, 20).y.drag(14); E8.ED.morph.area(200, H, 150).y.drag(-7);
	check([syn("WAV1"), syn("WAV2"), syn("MIX")].join(" ") === "20 12 73", "DPRO-DDRW: the left half steps WAV1, the right half WAV2, MIX stays: " + [syn("WAV1"), syn("WAV2"), syn("MIX")]);
	E8.ED.morph.area(200, H, 150).x.drag(50); check([syn("WAV1"), syn("WAV2"), syn("MIX")].join(" ") === "20 12 105", "sideways: MIX alone");
	/* AMP DIST: below 64 quieter, at 64 as it is, above it a clip that flattens the top */
	const E7 = screen("dist", 0), d40 = E7.ED.dist.curve(40), d64 = E7.ED.dist.curve(64), d100 = E7.ED.dist.curve(100);
	check(d40(1) < .1 && near(d40(.5) * 2, d40(1)) && near(d64(1), 1) && d100(.1) > .5 && d100(1) === d100(.5), "AMP DIST: a level below 64, a hard clip above");
	delete stateCtx.HOST.waves;
}
{
	/* B-151: PCH2-4 of SWAVE-ENS and DPRO-DENS as the machine lists them (OS 1.32B, 33 entries, OFF at 63-65) */
	const at = (m, n, vs) => vs.map(v => box(m, "SYN", n, v).text).join(" ");
	const all = ["SWAVE-ENS", "DPRO-DENS"].flatMap(m => ["PCH2", "PCH3", "PCH4"].map(n => at(m, n, [0, 3, 4, 20, 63, 64, 65, 66, 78, 105, 125, 127])));
	check(all.every(x => x === "-12 -12 -11 2/3 OFF OFF OFF +01 6/5 3/2 +12 +12"), "PCH2-4 on both machines: " + all[0]);
	const { mt } = box("SWAVE-ENS", "SYN", "PCH2", 0), up = [];
	for (let v = 63, k = 0; k < 16; k++) { v = stepTab(mt.tab, v, 1); up.push(P.fmt(mt, v)); }
	check(up.join(" ") === "+01 +02 +03 6/5 5/4 +04 4/3 +05 +06 +07 3/2 +08 +09 +10 +11 +12" && !mt.signed && mt.tab.length === 33, "a step up from OFF: " + up.join(" "));
	const down = []; for (let v = 63, k = 0; k < 16; k++) { v = stepTab(mt.tab, v, -1); down.push(P.fmt(mt, v)); }
	check(down.join(" ") === "-01 -02 -03 5/6 4/5 -04 3/4 -05 -06 -07 2/3 -08 -09 -10 -11 -12", "a step down from OFF: " + down.join(" "));
	const syn = P.synDefaults("SWAVE-ENS");
	check(syn && syn.slice(0, 3).every(v => box("SWAVE-ENS", "SYN", "PCH2", v).text === "OFF"), "a new SWAVE-ENS starts with PCH2-4 OFF, as the machine's own machine change (63)");
	const E = screen("chord", 0); box("SWAVE-ENS", "SYN", "PCH2", 0); Object.assign(P.S.tracks[0].v.SYN, { 0: 63, 1: 101, 2: 82 });
	E.reset(); E.ED.chord.draw(G2D, 200, 100); const n = E.ED.chord.notes();
	check(E.labelled === "C + +07 5/4" && JSON.stringify(n.map(o => [o.k, o.ratio])) === "[[19,false],[16,true]]", "the chord screen: OFF no note, +07 a fifth up, 5/4 on its nearest key (E) marked: " + E.labelled + " " + JSON.stringify(n));
	Object.assign(P.S.tracks[0].v.SYN, { 0: 0, 1: 63, 2: 63 }); check(JSON.stringify(E.ED.chord.notes().map(o => o.k)) === "[0]", "-12 is the octave below, the first key");
}

{
	/* I-042: the LFO preview as the track's locks change it: lfoTrace (90-sound.js) on its own */
	const lctx = vm.createContext({ console }), fn = n => sound.slice(sound.indexOf("function " + n), sound.indexOf("\n", sound.indexOf("function " + n)));
	const trace = sound.slice(sound.indexOf("function lfoTrace"), sound.indexOf("/* the locks of this track on LFO l"));
	vm.runInContext("const RND=[.35,-.7,.9,-.25,.55,-.9,.1,.7];" + part("60-ui.js").split("\n").filter(l => /^function lshape/.test(l)).join("\n") + "\n" + trace + "\nthis.lfoTrace = lfoTrace;", lctx);
	const N = 32, M = 320, len = 16, play = new Set([0, 4, 8, 12]), step = s => play.has(s), none = () => undefined;
	const v = (o = {}) => Object.assign([0, 0, 0, 8, 0, 16, 0, 127], o);	/* a rising ramp (WAVE 8), cycle 128 steps, full depth */
	const ramp = (ph, d = 1) => (2 * ph - 1) * d;
	const free = lctx.lfoTrace(v(), N, M, len, step, () => false, none);
	check(free.every((o, k) => Math.abs(o - ramp(k / M * N / 128)) < 1e-9), "no locks, FREE: the ramp across the pattern as the closed form says");
	const spd = lctx.lfoTrace(v(), N, M, len, step, () => false, (i, s) => i === 5 && s === 4 ? 127 : undefined);
	check(Math.abs(spd[80] - ramp(239 / 2048)) < 1e-9 && Math.abs(spd[40] - free[40]) < 1e-12, "an SPD lock on step 4 runs the phase faster through that step only: the ramp at step 8 is 239/2048, before it unchanged");
	const stop = lctx.lfoTrace(v(), N, M, len, step, () => false, (i, s) => i === 5 && s === 4 ? 0 : undefined);
	check(stop[41] === stop[49] && stop[80] < free[80], "SPD 0 locked: the LFO stands still during that step (the same value across it)");
	const dep = lctx.lfoTrace(v({ 7: 127 }), N, M, len, step, () => false, (i, s) => i === 7 && s === 8 ? 0 : undefined);
	check(Math.abs(dep[85] - ramp(85 / M * N / 128, .15)) < 1e-9 && Math.abs(dep[70] - free[70]) < 1e-12 && Math.abs(dep[170] - free[170]) < 1e-12, "a DPTH lock changes the amplitude on its step only");
	const ghost = lctx.lfoTrace(v(), N, M, len, step, () => false, (i, s) => i === 5 && s === 5 ? 127 : undefined);
	check(ghost.every((o, k) => o === free[k]), "a lock on a step that does not play changes nothing (it has no trig)");
	const wave = lctx.lfoTrace(v(), N, M, len, step, () => false, (i, s) => i === 3 && s === 4 ? 0 : undefined);
	check(wave[45] !== free[45] && wave[10] === free[10] && wave[85] === free[85], "a WAVE lock changes the shape on its step only");
	const tr = lctx.lfoTrace(v({ 2: 1, 5: 64 }), N, M, len, step, s => s === 0 || s === 8, none);
	check(Math.abs(tr[0] - ramp(0)) < 1e-9 && Math.abs(tr[80] - ramp(0)) < 1e-9 && tr[79] > tr[0], "TRIG mode: the trig on step 8 restarts the ramp");
	const mult = lctx.lfoTrace(v({ 2: 1, 5: 64 }), N, M, len, step, s => s === 0 || s === 8, (i, s) => i === 4 && s === 8 ? 1 : undefined);
	check(Math.abs(mult[90] - ramp(10 / M * N * 2 / 32)) < 1e-9 && tr[90] !== mult[90], "a MULT lock doubles the speed from the trig on (MULT 1 on step 8)");
	check(JSON.stringify(lctx.lfoTrace(v({ 2: 1, 5: 0 }), N, M, len, step, s => s === 0, none).slice(0, 3)) === JSON.stringify([ramp(0), ramp(0), ramp(0)]), "SPD 0 stands still");
	check(/lfoLocks/.test(sound) && /locks "\+LK\.idx/.test(sound), "the screen's label names the locked parameters");
}

console.log(failures ? `FAIL (${failures})` : "PASS");
process.exit(failures ? 1 : 0);
