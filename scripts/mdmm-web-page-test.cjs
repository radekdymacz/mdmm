// The browser version in a real browser (scripts/mdmm-web.mjs made the pages): opens it from its file, plays, edits, saves,
// loads again, and tries MIDI (simulated ports), SysEx and a sample. About a minute an editor; exits 1 on a failure.
//   node scripts/mdmm-web-page-test.cjs md|mm [folder with the pages] [folder for the screenshots]
// Needs Playwright with its Chromium: installed for this folder, or MDMM_PLAYWRIGHT is the package's folder.
const { chromium } = require(process.env.MDMM_PLAYWRIGHT || "playwright");
const path = require("path"), fs = require("fs");
const which = process.argv[2], mm = which === "mm", name = mm ? "Monomachine" : "Machinedrum", ROOT = path.resolve(__dirname, "..");
const PAGES = path.resolve(process.argv[3] || path.join(ROOT, "temp/web-pages")), D = path.resolve(process.argv[4] || path.join(ROOT, "temp/web-shots")) + "/";
if (!["md", "mm"].includes(which)) { console.error("usage: node scripts/mdmm-web-page-test.cjs md|mm [pages] [shots]"); process.exit(2); }
fs.mkdirSync(D, { recursive: true });
const url = "file://" + encodeURI(path.join(PAGES, name + " Editor.html"));
let bad = 0;
const ck = (n, ok, x = "") => { if (!ok) bad++; console.log((ok ? "ok   " : "FAIL ") + n, x); };

function inPage() {
	/* Chrome's rule, also where a test's browser lets the page through: no sound before the first click or key */
	const Real = AudioContext; let used = false;
	for (const t of ["pointerdown", "keydown"]) addEventListener(t, e => { if (e.isTrusted) used = true; }, true);
	window.AudioContext = class extends Real {
		constructor(...a) { super(...a); if (!used) super.suspend(); }
		resume() { return used ? super.resume() : new Promise(() => { }); }
	};
	const k = AudioNode.prototype.connect;
	AudioNode.prototype.connect = function (d, ...a) {
		if (d === this.context.destination && !(this instanceof GainNode)) { const an = this.context.createAnalyser(); an.fftSize = 8192; k.call(this, an); window.__an = an; }
		return k.call(this, d, ...a);
	};
	window.__level = () => { const f = new Float32Array(8192); window.__an.getFloatTimeDomainData(f); return Math.max(...f.map(Math.abs)); };
	window.__in = { id: "i1", name: "Pads", state: "connected" };
	window.__sent = [];
	navigator.requestMIDIAccess = async () => ({ inputs: new Map([["i1", window.__in]]),
		outputs: new Map([["o1", { id: "o1", name: "Synth", state: "connected", send: b => window.__sent.push([...b]) }]]) });
}
function listen() {
	window.__docs = {}; window.__msgs = [];
	const r = window.gm.recv;
	window.gm.recv = (m, s) => {
		for (const x of m) {
			if (x.type === "machine") window.__mach = x.doc;
			else if (x.type === "doc") window.__docs[JSON.stringify([x.kind, x.slot, x.ref])] = x;
			else if (x.type === "telemetry") window.__tel = x;
			else if (x.type !== "outputLevel") window.__msgs.push(x);
		}
		return r(m, s);
	};
	window.__cmd = m => new Promise(ok => Bridge.send(m, { onResult: ok }));
	window.__drop = file => {
		const dt = new DataTransfer(); dt.items.add(file);
		for (const t of ["dragenter", "dragover", "drop"])
			document.body.dispatchEvent(new DragEvent(t, { dataTransfer: dt, bubbles: true, cancelable: true, clientX: 600, clientY: 400 }));
	};
}
function wav() {
	const n = 8000, b = new ArrayBuffer(44 + n * 2), v = new DataView(b), t = (o, s) => [...s].forEach((c, i) => v.setUint8(o + i, c.charCodeAt(0)));
	t(0, "RIFF"); v.setUint32(4, 36 + n * 2, true); t(8, "WAVEfmt "); v.setUint32(16, 16, true); v.setUint16(20, 1, true); v.setUint16(22, 1, true);
	v.setUint32(24, 44100, true); v.setUint32(28, 88200, true); v.setUint16(32, 2, true); v.setUint16(34, 16, true); t(36, "data"); v.setUint32(40, n * 2, true);
	for (let i = 0; i < n; i++) v.setInt16(44 + i * 2, Math.sin(i / 20) * 20000, true);
	window.__drop(new File([b], "beep.wav"));
}

(async () => {
	const b = await chromium.launch({ args: ["--mute-audio"] });
	const c = await b.newContext({ viewport: { width: 1440, height: 900 }, acceptDownloads: true });
	const log = [];
	await c.addInitScript(inPage);
	await c.addInitScript(() => { delete window.showSaveFilePicker; delete window.showOpenFilePicker; });	/* as in Safari and Firefox: every Save is a download */
	let visits = 0;
	const open = async () => {
		const p = await c.newPage();
		p.on("console", m => { if ((m.type() !== "log" || /page error/.test(m.text())) && !/AudioContext was not allowed/.test(m.text())) log.push(m.type() + ": " + m.text().slice(0, 400)); });
		p.on("pageerror", e => log.push("PAGEERROR " + String(e.stack || e).slice(0, 500)));
		await p.goto(url); await p.waitForFunction(() => window.mdmmWeb && window.gm);
		await p.evaluate(listen);
		/* it opens by itself; the first click or key starts the sound */
		await p.waitForFunction(() => window.__mach && window.__mach.lifecycle === "ready", null, { timeout: 15000 });
		ck("opens without a click, no sound yet", await p.evaluate(() => mdmmWeb.state.audio === "suspended" && !mdmmWeb.state.waiting));
		await p.screenshot({ path: D + which + "-opens.png" });
		if (visits++) await p.keyboard.press("Shift"); else await p.mouse.click(1230, 170);
		await p.waitForFunction(() => mdmmWeb.state.audio === "running", null, { timeout: 5000 });
		await p.waitForTimeout(5000);
		return p;
	};
	let p = await open();
	const key = () => p.evaluate(() => JSON.stringify(Object.values(window.__docs).filter(x => x.kind === "pattern" && JSON.stringify(x).includes('"slot":0,')).map(x => x.doc)));
	const before = await key();
	console.log("     docs", await p.evaluate(() => Object.keys(window.__docs).slice(0, 3).join(" ")), before.length);
	if (mm) await p.mouse.dblclick(620, 300); else await p.mouse.click(395, 212);
	await p.waitForTimeout(700); let after = await key(); ck("a click edits the pattern", before !== after, after.length);
	if (mm) {	/* our own engine's T7-T16 (desk tracks 12-21): shown, edited, muted, kept in the project */
		ck("sixteen synth tracks", (await p.locator("#rail .th").count()) === 16);
		await p.click('#rail .th[data-sel="21"] .nm'); await p.waitForTimeout(300); await p.mouse.click(620, 300); await p.waitForTimeout(700);
		const t16 = () => p.evaluate(() => Object.values(window.__docs).find(x => x.kind === "pattern" && x.doc.slot === 0).doc.more?.[1].tracks[3].trig.length);
		ck("a note on T16", (await t16()) === 1, await t16());
		ck("T16 mutes", (await p.evaluate(() => window.__cmd({ op: "mute", t: 21, on: true }))).ok); await p.waitForTimeout(500);
		ck("  and the page shows it", await p.evaluate(() => S.tracks[21].mute && window.__mach.mutes.more === 512));
		/* at the start the machine comes before the kit, with its mutes and POLY's track: T7-T16 are not there yet */
		ck("mutes and POLY's track that come before T7-T16 are kept", await p.evaluate(() => {
			const v = SHOWN, early = { mutes: Array.from({ length: 22 }, (_, i) => i === 21), poly: true, focus: 13 };
			setSynthTracks(6); SHOWN = {}; S.mode = "normal"; show(early); show({ ...v, ...early });
			const ok = S.tracks[21].mute && !S.tracks[20].mute && S.polyT === 13 && S.sel === 13; show(v, true); return ok;
		}));
		await p.evaluate(() => window.__cmd({ op: "mute", t: 21, on: false })); await p.screenshot({ path: D + "mm-sixteen.png" });
		await p.click('#rail .th[data-sel="0"] .nm'); await p.waitForTimeout(300); after = await key();
	}
	else {	/* a pattern keeps its own kit: loaded, then saved into another slot, with an edit right after each */
		const cmd = x => p.evaluate(x => window.__cmd({ ...x, force: true }), x), at = () => p.evaluate(() => window.__mach.pattern.current + " " + window.__mach.kit.current), seen = [];
		const links = () => p.evaluate(() => Object.values(window.__docs).find(x => x.kind === "pattern" && x.doc.slot === 68)?.doc.kit);
		await cmd({ op: "select", p: 68 }); await p.waitForTimeout(800);
		for (const [op, k] of [["kitLoad", 9], ["kitSaveAs", 20]]) {
			const took = await cmd({ op, k }); if (!took.ok) seen.push(JSON.stringify(took)); await p.mouse.click(op === "kitLoad" ? 395 : 495, 212); await p.waitForTimeout(1500); const edited = await links();
			await cmd({ op: "select", p: 0 }); await p.waitForTimeout(800); const away = await at();
			await cmd({ op: "select", p: 68 }); await p.waitForTimeout(800); seen.push([edited, away !== "68 " + k, await at()].join());
		}
		ck("a pattern keeps the kit loaded and saved in it", seen.join(" | ") === "9,true,68 9 | 20,true,68 20", seen.join(" | "));
		await cmd({ op: "select", p: 0 }); await p.waitForTimeout(800); after = await key();
	}
	/* a value box dragged on the KIT page: what it shows, some seconds long */
	await p.keyboard.press("2"); await p.waitForTimeout(800);
	const box = await p.evaluate(() => { for (const e of document.querySelectorAll("button,div")) if (/^EQF [+-]?\d+$/.test((e.innerText || "").trim().replace(/\s+/g, " "))) { const r = e.getBoundingClientRect(); return [r.x + r.width / 2, r.y + r.height / 2]; } });
	const value = () => p.evaluate(([x, y]) => { let e = document.elementFromPoint(x, y); while (!/\d/.test(e.innerText || "")) e = e.parentElement; return e.innerText.trim().split(/\s+/).pop(); }, box);
	const first = await value(); await p.mouse.move(...box); await p.mouse.down(); for (let i = 1; i < 16; i++) await p.mouse.move(box[0], box[1] - i * 2);
	const turned = await value(), later = []; await p.mouse.up(); for (let i = 0; i < 8; i++) { await p.waitForTimeout(500); later.push(await value()); }
	ck("a dragged value stays", first !== turned && later.every(v => v === turned), `${first} > ${turned}: ${later}`);
	await p.keyboard.press("1"); await p.waitForTimeout(500);
	await p.waitForTimeout(6500); const st = await p.evaluate(() => window.mdmmWeb.state); ck("state kept while stopped", st.kept > 1000, JSON.stringify(st));

	await p.mouse.click(400, 140, { button: "right" });	/* beside the keys: a track has a menu of its own */ await p.waitForTimeout(200); await p.screenshot({ path: D + which + "-menu.png" });
	ck("menu", await p.evaluate(() => document.querySelectorAll("#deskmenu [data-mid]").length) >= 6);
	const [dl] = await Promise.all([p.waitForEvent("download", { timeout: 5000 }), p.click('#deskmenu [data-mid="project-save"]')]);
	const project = D + which + ".mdmmweb"; await dl.saveAs(project); ck("project file", fs.statSync(project).size > 1000, dl.suggestedFilename() + " " + fs.statSync(project).size);

	await p.keyboard.press("Comma"); await p.waitForTimeout(400); await p.screenshot({ path: D + which + "-audio.png" });
	ck("panel shows the MIDI input", (await p.innerText("#audiopop")).includes("Pads"));
	await p.evaluate(() => window.__cmd({ op: "audioSet", set: "midiOutput", device: "o1" }));
	await p.keyboard.press("Escape");
	const seen = await p.evaluate(async n => {
		for (let i = 0; i < 8; i++) { for (let ch = 0; ch < (n === 60 ? 6 : 16); ch++) window.__in.onmidimessage({ data: Uint8Array.of(0x90 | ch, n, 110) }); await new Promise(r => setTimeout(r, 60)); }
		const l = window.__level(); for (let ch = 0; ch < (n === 60 ? 6 : 16); ch++) window.__in.onmidimessage({ data: Uint8Array.of(0x80 | ch, n, 0) });
		return [l, window.__msgs.filter(m => m.type === "midiIn").length];
	}, mm ? 60 : 36);
	ck("MIDI in sounds", seen[0] > 0.01, JSON.stringify(seen));
	await p.keyboard.press("Space"); await p.waitForTimeout(1500); ck("plays", await p.evaluate(() => window.__tel.playing));
	console.log("     MIDI out", await p.evaluate(() => window.__sent.length + " " + JSON.stringify(window.__sent.filter(x => x[0] !== 248)))); await p.keyboard.press("Space");

	const waiting = p.waitForEvent("download", { timeout: 6000 }).catch(() => null);
	const answer = await p.evaluate(() => window.__cmd({ op: "syxExport", kinds: ["kit"], ranges: { kit: [0, 0] } }));
	const sx = await waiting; console.log("     export answer", JSON.stringify(answer));
	ck("SysEx out", !!sx);
	if (sx) {
		await sx.saveAs(D + which + ".syx"); const buf = [...fs.readFileSync(D + which + ".syx")]; ck("SysEx bytes", buf[0] === 0xf0, buf.length);
		await p.evaluate(d => window.__drop(new File([Uint8Array.from(d)], "kit.syx")), buf);
		await p.waitForTimeout(700); await p.screenshot({ path: D + which + "-syx.png" });
		ck("dropped SysEx opens the import", await p.evaluate(() => window.__msgs.some(m => m.type === "syxPreview"))); await p.keyboard.press("Escape");
	}
	let slot = null, sample = null;
	if (!mm) {
		await p.click('#tabs [data-ws="sampler"]'); await p.evaluate(() => { S.smpSlot = "ROM1"; }); await p.evaluate(wav); await p.waitForTimeout(5000);
		slot = () => p.evaluate(() => { const r = Docs.samples.rom[0]; return [r.empty, r.name, r.length, r.rate, r.peaks.length]; });
		const w = await slot(); await p.screenshot({ path: D + which + "-smp.png" });
		ck("a dropped sample is in its slot", w[0] === false && /^BEEP/i.test(w[1]) && w[2] === 8000, JSON.stringify(w) + " " + await p.evaluate(() => document.querySelector("#toast").innerText));
		sample = w;
	}
	/* Space plays, whatever has the keyboard: also after the shelf was closed with Esc, or its field was used */
	const running = () => p.evaluate(() => !!(window.__tel && window.__tel.playing)), shelf = () => p.evaluate(() => !!Shelf.open);
	const plays = async () => { await p.keyboard.press("Space"); const on = await p.waitForFunction(() => window.__tel && window.__tel.playing, null, { timeout: 4000 }).then(() => true, () => false), open = await shelf(); if (on) { await p.keyboard.press("Space"); await p.waitForTimeout(400); } return on && !open; };
	if (await running()) { await p.keyboard.press("Space"); await p.waitForTimeout(400); }
	for (const id of ["#pat", "#kitf"]) {
		await p.click(id, { position: { x: 6, y: 6 } }); await p.waitForTimeout(200); const up = await shelf(); await p.click(id, { position: { x: 6, y: 6 } }); await p.waitForTimeout(200);
		ck(`${id}: opened and closed with a click, then Space plays`, up && await plays());
		await p.focus(id); await p.keyboard.press("Enter"); await p.waitForTimeout(200); const again = await shelf(); await p.keyboard.press("Escape"); await p.waitForTimeout(200);
		ck(`${id}: opened with Enter, closed with Esc, then Space plays`, again && await plays());
	}
	/* a live recording: an undo step for each round of the pattern, and undo leaves the edit before it alone */
	{
		const steps = () => p.evaluate(() => window.__mach.history.undoCount), base = await key(), n0 = await steps();
		ck("  (an edit before the take)", (await p.evaluate(which => window.__cmd(which === "md" ? { op: "param", k: window.__mach.kit.current, t: 0, i: 3, v: 33 } : { op: "level", k: window.__mach.kit.current, t: 0, v: 33 }), which)).ok);
		await p.waitForTimeout(500); const n1 = await steps();
		await p.evaluate(which => window.__cmd(which === "md" ? { op: "record" } : { op: "record", mode: "live" }), which); await p.waitForFunction(() => window.__tel && window.__tel.playing, null, { timeout: 5000 });
		for (let i = 0; i < 5; i++) { await p.waitForTimeout(430); await p.evaluate(which => window.__cmd(which === "md" ? { op: "recTrig", t: 6 } : { op: "noteOn", t: 2, vel: 100, pitch: 7 }), which); await p.waitForTimeout(90); if (which === "mm") await p.evaluate(() => window.__cmd({ op: "noteOff", t: 2, pitch: 7 })); }
		await p.waitForTimeout(300); await p.evaluate(() => window.__cmd({ op: "stop" })); await p.waitForTimeout(2500);
		const took = await key(), n2 = await steps(); ck("live recording: an undo step for each round", took !== base && n1 === n0 + 1 && n2 > n1 && n2 <= n1 + 3, [n0, n1, n2]);
		const go = async op => { for (let i = n1; i < n2; i++) { await p.evaluate(op => window.__cmd({ op }), op); await p.waitForTimeout(700); } await p.waitForTimeout(1800); };
		await go("undo"); ck("  so many undos take the take back, and only that", (await key()) === base && (await steps()) === n1, await steps());
		await go("redo"); ck("  redo brings it back", (await key()) === took);
		for (let i = n0; i < n2; i++) { await p.evaluate(() => window.__cmd({ op: "undo" })); await p.waitForTimeout(1500); }
	}
	await p.waitForTimeout(6000); const kept = await key(); await p.close(); p = await open();
	ck("the pattern is there after a new visit", (await key()) === kept);
	if (sample) ck("so is the sample", JSON.stringify(await slot()) === JSON.stringify(sample));
	ck("factory reset", (await p.evaluate(() => window.__cmd({ op: "memoryFactory" }))).ok); await p.waitForTimeout(3000); ck("factory pattern is back", (await key()) === before);
	const openIt = () => p.evaluate(async t => { await window.mdmmWeb.openProject(new File([t], "x <b>.mdmmweb")); }, fs.readFileSync(project, "utf8")), press = t => p.click(`#dlg button:has-text("${t}")`);
	await openIt(); ck("a project asks before it replaces the work", /x <b>\.mdmmweb replaces all patterns/.test(await p.innerText("#dlg"))); await p.screenshot({ path: D + which + "-replace.png" });
	await press("Cancel"); await p.waitForTimeout(1500); ck("  Cancel keeps it", (await key()) === before);
	await openIt(); const [keep] = await Promise.all([p.waitForEvent("download", { timeout: 8000 }), press("Save them first")]); ck("  Save them first writes a project", /\.mdmmweb$/.test(keep.suggestedFilename())); await p.waitForTimeout(3000); ck("  and opens the new one", (await key()) === after);
	await p.evaluate(() => window.__cmd({ op: "memoryFactory" })); await p.waitForTimeout(3000);
	/* a changed kit is saved before the pattern changes, not the next pattern's kit over it */
	const level = () => p.evaluate(mm => mm ? trk(0).level ?? trk(0).lev : V.tracks[0].level, mm);
	await p.evaluate(() => window.__cmd({ op: "level", k: 0, t: 0, v: 33 })); await p.waitForTimeout(1000); for (let i = 0; i < 20 && await p.evaluate(() => document.querySelector("#dlg").hidden); i++) { await p.evaluate(() => { goPattern(1); }); await p.waitForTimeout(500); }	/* right after the reset it is still being read */
	await press("Save it, then change"); await p.waitForTimeout(2000); const there = await level();
	await p.evaluate(() => window.__cmd({ op: "select", p: 0 })); await p.waitForTimeout(2000); ck("save it, then change: the changed kit is saved", there !== 33 && (await level()) === 33, [there, await level()]);
	await openIt(); await press("Replace");
	await p.waitForTimeout(3000); ck("the project opens", (await key()) === after);
	/* three rows, then play from one: right after the edit, and while it plays */
	await p.keyboard.press("5"); await p.waitForTimeout(600); await p.click('[data-set="songpick"] button[data-v="song"]'); await p.waitForTimeout(1000);
	for (const i of [0, 1, 2]) { await p.click(`[data-addpat="${i}"]`); await p.waitForTimeout(250); }
	const heard = [];
	const asked = [];
	for (const row of [1, 2, 0]) {
		await p.evaluate(i => playFromRow(i), row); await p.waitForTimeout(400);
		const save = await p.$('#dlg button:has-text("Save it, then play")'); if (save && await save.isVisible()) { asked.push(await p.evaluate(() => V.kitState ?? S.kitState).catch(() => p.evaluate(() => S.kitState))); await save.click(); await p.waitForTimeout(300); }	/* the project's kit is changed, and the rows bring others */
		const accept = await p.$('#dlg button:has-text("ACCEPT")'); if (accept && await accept.isVisible()) await accept.click();	/* TRANSPORT is IGNORE at first, as on the machine */
		await p.waitForFunction(i => window.__tel.playing && window.__tel.songRow === i, row, { timeout: 8000 }).then(() => heard.push(row), () => heard.push("not " + row));
	}
	ck("plays from a song row", heard.join() === "1,2,0", heard.join()); ck("  a changed kit is asked about, once", asked.join() === "edited", asked.join()); await p.keyboard.press("Space");
	await p.setViewportSize({ width: 1000, height: 700 }); await p.waitForTimeout(400); await p.screenshot({ path: D + which + "-small.png" });
	/* a tablet: a finger's drag paints steps, a tap sets one, holding one opens its menu and keeps it */
	{
		const tc = await b.newContext({ viewport: { width: 1180, height: 820 }, hasTouch: true, isMobile: true }), t = await tc.newPage(); t.on("pageerror", e => log.push("tablet: " + e.message));
		await t.goto(url); await t.waitForSelector(mm ? "#seq canvas.roll" : "#seq .st", { timeout: 40000 }); await t.waitForTimeout(4000);
		const cdp = await tc.newCDPSession(t), finger = (type, x, y) => cdp.send("Input.dispatchTouchEvent", { type, touchPoints: type === "touchEnd" ? [] : [{ x, y }] });
		const on = () => t.evaluate(mm => mm ? trk(0).steps.map(s => s && s.n ? 1 : 0).join("") : V.tracks[3].trigs.slice(0, 16).map(Number).join(""), mm);
		const at = i => t.evaluate(([mm, i]) => {	/* a step's place; the Monomachine's: on its note */
			if (!mm) { const r = document.querySelector(`#seq .st[data-t="3"][data-s="${i}"]`).getBoundingClientRect(); return [r.x + r.width / 2, r.y + r.height / 2]; }
			const c = document.querySelector("#seq canvas.roll[data-big]"), r = c.getBoundingClientRect(), G = laneGeom(c), n = trk(0).steps[i]?.n?.[0];
			for (let x = r.x + 2; x < r.right; x += 3) for (let y = r.y + 2; y < r.bottom; y += 4) { const e = { clientX: x, clientY: y }; if (onKeys(c, G, e)) continue; const h = laneHit(c, e); if (h && h.cell === i && (n == null || h.n === n)) return [x + 3, y + 2]; }
			return null;
		}, [mm, i]);
		const was = await on();
		if (!mm) {
			await finger("touchStart", ...await at(2)); for (let i = 2; i <= 9; i++) { const [x, y] = await at(i); for (const d of [-9, 0, 9]) { await finger("touchMove", x + d, y); await t.waitForTimeout(12); } }
			await finger("touchEnd"); await t.waitForTimeout(500); ck("tablet: a finger's drag paints every step it crosses", (await on()) === "0011111111000000", await on());
		}
		const free = mm ? was.indexOf("0") : 13, b0 = await on(); await finger("touchStart", ...await at(free)); await t.waitForTimeout(60); await finger("touchEnd"); await t.waitForTimeout(500);
		const b1 = await on(); ck("tablet: a tap sets a step", b1 !== b0 && b1[free] === "1", b1.slice(0, 16));
		await finger("touchStart", ...await at(mm ? was.indexOf("1") : 5)); await t.waitForTimeout(900); await finger("touchEnd"); await t.waitForTimeout(400);
		const menu = await t.evaluate(() => [...document.querySelectorAll("[role=menu]")].filter(e => e.getClientRects().length).map(e => e.innerText).join()); ck("tablet: a step held opens its menu and stays", /step \d+/i.test(menu) && (await on()) === b1, menu.slice(0, 40).replace(/\n/g, " "));
		await t.screenshot({ path: D + which + "-tablet.png" }); await tc.close();
	}
	/* our own engine keeps a solo beside its mutes: the page mutes no other track for it, on the desk and in a song's rows */
	{
		const sc = await b.newContext({ viewport: { width: 1440, height: 900 } }), t = await sc.newPage(); t.on("pageerror", e => log.push("solo: " + e.message));
		await t.goto(url); await t.waitForSelector(mm ? "#seq canvas.roll" : "#seq .st", { timeout: 40000 }); await t.waitForTimeout(4000); await t.evaluate(listen);
		const key = async (n, k) => { const r = await t.locator(`#rail .th[data-sel="${n}"] .ms.${k}`).boundingBox(); await t.mouse.click(r.x + r.width / 2, r.y + r.height / 2); }, at = () => t.evaluate(mm => { const m = __mach?.mutes ?? __mach?.desk?.mutes, lit = k => [...document.querySelectorAll("#rail .th .ms." + k)].flatMap((e, i) => e.getAttribute("aria-pressed") === "true" ? [i] : []).join();
			return { own: S.soloByEngine, mutes: JSON.stringify(m), m: lit("m"), s: lit("s") }; }, mm);
		await key(1, "m"); await t.waitForTimeout(1200); const a = await at(); await key(2, "s"); await t.waitForTimeout(1200); const c = await at(); await key(0, "m"); await t.waitForTimeout(1200); const d = await at();
		ck("solo: the engine keeps it, the machine's mutes stay the person's", a.own === true && a.m === "1" && c.s === "2" && c.m === "1" && c.mutes === a.mutes && d.m === "0,1" && d.mutes !== c.mutes, JSON.stringify([a, c, d]));
		await t.click("#allon"); await t.waitForTimeout(1200); const e = await at(); ck("  all on ends the solo and the mutes", e.m === "" && e.s === "", JSON.stringify(e)); await sc.close();
	}
	/* one project file: Save writes into it again, New starts over, and the work is kept while a beat plays */
	{
		const fc = await b.newContext({ viewport: { width: 1440, height: 900 } }), t = await fc.newPage(); t.on("pageerror", e => log.push("files: " + e.message));
		await t.addInitScript(() => {
			window.__disk = {}; window.__asked = 0;
			const file = n => ({ name: n, requestPermission: async () => "granted", getFile: async () => new File([__disk[n]], n), createWritable: async () => { let d; return { write: async x => { d = x; }, close: async () => { __disk[n] = d; } }; } });
			window.showSaveFilePicker = async () => { __asked++; if (window.__closed) throw Object.assign(new Error(""), { name: "AbortError" }); return file("song.mdmmweb"); };
			window.showOpenFilePicker = async () => [file("song.mdmmweb")];
		});
		await t.goto(url); await t.waitForSelector(mm ? "#seq canvas.roll" : "#seq .st", { timeout: 40000 }); await t.waitForTimeout(4000);
		await t.evaluate(() => { const r = window.gm.recv.bind(window.gm); window.gm.recv = (ms, q) => { for (const m of ms) if (m.type === "files") window.__files = m; r(ms, q); }; });
		const send = m => t.evaluate(m => new Promise(ok => Bridge.send(m, { onResult: ok })), m), level = () => t.evaluate(mm => mm ? trk(0).level ?? trk(0).lev : V.tracks[0].level, mm), said = () => t.evaluate(() => window.__files);
		const set = async v => { await send({ op: "level", k: 0, t: 0, v }); await send({ op: "saveKit" }); }, first = await level(), press = n => t.click(`#dlg button:has-text("${n}")`);
		await set(55); await send({ op: "file", do: "save" }); await set(66); await send({ op: "file", do: "save" }); const one = await said();
		ck("Save asks for a place once, then writes into the same file", await t.evaluate(() => __asked) === 1 && one.name === "song.mdmmweb" && /^\d\d:\d\d$/.test(one.saved), JSON.stringify(one));
		await t.evaluate(() => { window.__closed = true; }); await send({ op: "file", do: "saveAs" }); ck("  the window closed: nothing is saved, the file stays", (await said()).n === one.n && (await said()).name === one.name);
		await send({ op: "file", do: "new" }); await press("Start new"); await t.waitForTimeout(3500); ck("New starts over, and forgets the file", (await level()) === first && !(await said()).name, [await level(), first]);
		await send({ op: "file", do: "open" }); await press("Replace"); await t.waitForTimeout(3500); ck("Open brings back what was saved last", (await level()) === 66 && (await said()).name === "song.mdmmweb", await level());
		await t.mouse.click(1250, 170); await send({ op: "play" }); await t.waitForTimeout(1500); await set(77); await t.waitForTimeout(7000); const on = await t.evaluate(() => mdmmWeb.state.playing);
		await t.reload(); await t.waitForSelector(mm ? "#seq canvas.roll" : "#seq .st", { timeout: 40000 }); await t.waitForTimeout(4000); ck("closed while a beat plays: what was changed 7 s before is kept", on && (await level()) === 77, [on, await level()]);
		await t.click("#filekey"); await t.click('#deskmenu button:has-text("Export as WAV")'); await t.waitForSelector("#wavpop:not([hidden])");
		const rows = await t.$$eval("#wavpop .wavrow b", l => l.map(b => b.textContent).join()); await t.click('#wavpop [data-wavset="times:1"]');
		const [w] = await Promise.all([t.waitForEvent("download", { timeout: 60000 }), t.click('#wavpop [data-wavgo="make"]')]);
		ck("Export as WAV: one machine has no choice of files", rows === "What,Times,End" && /^A01 \d+ BPM\.wav$/.test(w.suggestedFilename()), [rows, w.suggestedFilename()]);
		await fc.close();
	}
	console.log("console:", log.join("\n") || "clean"); if (log.length) bad++; console.log(bad ? bad + " FAILED" : "ALL OK");
	await b.close(); process.exit(bad ? 1 : 0);
})().catch(e => { console.error("CRASH", e.message.slice(0, 600)); process.exit(1); });
