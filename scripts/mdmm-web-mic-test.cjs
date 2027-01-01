/* RECORD on the Sampler page (source/elektron/web/page/mdmmMic.js and mdmmSampler.js), with the browser's pretended microphone (a short beep every half second).
     node scripts/mdmm-web-mic-test.cjs [folder with the pages] [folder for pictures]
   In the page with both editors, and that the Machinedrum's own page has it too. Needs playwright (MDMM_PLAYWRIGHT). Exits 1 on a failure. */
"use strict";
const path = require("path"), { chromium } = require(process.env.MDMM_PLAYWRIGHT || "playwright");
const dir = path.resolve(process.argv[2] || path.join(__dirname, "../temp/web-pages")), shots = process.argv[3], file = n => "file://" + encodeURI(path.join(dir, n + " Editor.html"));
let bad = 0; const ck = (n, ok, x = "") => { if (!ok) bad++; console.log((ok ? "ok   " : "FAIL ") + n, typeof x === "string" ? x : JSON.stringify(x)); };
const browser = more => chromium.launch({ args: ["--mute-audio", "--use-fake-device-for-media-stream", ...more] });
(async () => {
	const { SampleMic } = require("../source/elektron/web/page/mdmmMic.js"), pcm = new Float32Array(44100); for (let i = 10000; i < 20000; i++) pcm[i] = Math.sin(i / 10) * .1;
	const t = { pcm, ...SampleMic.trim(pcm, 44100) }; ck("silence is left out", t.from > 9300 && t.from <= 10000 && t.to >= 20000 && t.to < 22500, [t.from, t.to]);
	const x = SampleMic.piece(t), top = x.reduce((m, v) => Math.max(m, Math.abs(v)), 0); ck("a quiet take gets loud, its ends quiet", top > .93 && top <= .951 && x[0] === 0 && x[x.length - 1] === 0, top);
	ck("silence alone is no take", SampleMic.trim(new Float32Array(9000), 9000) === null);
	SampleMic.move(t, 1, 44100, 5000); ck("the piece stays within what fits", t.to === 44100 && t.from === 39100, [t.from, t.to]);
	const w = SampleMic.wav(new Float32Array([0, 1, -1])); ck("WAV: 16 bit, mono, 44.1 kHz", w.length === 50 && new DataView(w.buffer).getUint32(24, true) === 44100 && new DataView(w.buffer).getInt16(46, true) === 32767);

	let b = await browser(["--use-fake-ui-for-media-stream"]); const log = [];
	const pair = async (b, o = {}) => {
		const p = await b.newPage({ viewport: { width: 1440, height: 860 }, ...o }); p.on("pageerror", e => log.push(e.message)); await p.goto(file("Machinedrum and Monomachine"));
		await p.waitForFunction(() => window.Pair && Pair.state.sides.every(x => x && x.up), null, { timeout: 60000 }); await p.mouse.click(700, 5); await p.waitForTimeout(2500);
		let f, mm; for (const x of p.frames()) if (x !== p.mainFrame()) { if (await x.evaluate(() => MDMM_WEB.mono)) mm = x; else f = x; } await f.click('[data-ws="sampler"]'); await p.waitForTimeout(700); return { p, f, mm };
	};
	const { p, f, mm } = await pair(b), wait = n => p.waitForTimeout(n), mic = () => f.evaluate(() => SampleMic.state), shot = n => shots ? p.screenshot({ path: path.join(shots, n + ".png") }) : 0, takes = () => f.evaluate(() => SoundLibrary.search({ from: "rec" }).reverse().map(t => ({ name: t.name, from: t.from, to: t.to, length: t.len, slot: t.slot })));
	const rom = k => f.evaluate(k => { const x = Docs.samples.rom[k]; return { empty: !!x.empty, name: (x.name || "").trim(), length: x.length }; }, k), show = k => f.click(`[data-smxslot="ROM${k + 1}"]`);
	const until = async (what, ms = 15000) => { for (let n = 0; n < ms / 100; n++) { if (await what()) return true; await wait(100); } return false; };
	const free = await f.evaluate(() => Docs.samples.rom.map((x, i) => x.empty ? i : -1).filter(i => i >= 0)), A = free[1], B = free[2];
	const take = async (ms = 1800, go = "#smxgo") => { const n = (await takes()).length; await f.click(go); await until(async () => (await mic()).state === "on"); await wait(ms); await shot("mic-on"); await f.click("#smxgo"); await until(async () => (await takes()).length > n); return (await takes()).pop(); };
	await show(A); await f.evaluate(() => cmd("play", {})); await until(() => f.evaluate(() => V.playing)); let m = await take(1800, "#smxhow [data-smxrec]");
	ck("Record in an empty slot's display starts at once, and stops the beat", m && await f.evaluate(() => !V.playing && SamplerPage.state.tab === "rec")); ck("the take is listed, its silence left out", m.name === "Take 1" && m.to - m.from > 20000 && m.from > 0 && await f.locator("#smxtakes .lr").count() === 1, m); await shot("mic-take");
	const c = await f.locator("#smxpv").boundingBox(), x0 = c.x + m.to / m.length * c.width; await p.mouse.move(Math.min(x0, c.x + c.width - 1), c.y + 50); await p.mouse.down(); await p.mouse.move(c.x + c.width * .6, c.y + 50, { steps: 5 }); await p.mouse.up();
	let n = (await takes())[0]; ck("its end is dragged", Math.abs(n.to / n.length - .6) < .02 && n.from === m.from, n); ck("  and it is heard, and ends by itself", (await f.textContent("#smxpvplay")) === "STOP" && await until(async () => (await f.textContent("#smxpvplay")) === "PLAY", 5000));
	await f.click("#smxsoundmore"); await wait(80); await f.locator('[role="menuitem"]', { hasText: "Rename" }).click(); await wait(80); await p.keyboard.press("Control+A"); await p.keyboard.type("My snare 3"); await p.keyboard.press("Enter"); ck("a name of any length", (await takes())[0].name === "My snare 3");
	await f.click("#smxtoslot"); ck("into the chosen slot, with four letters of it", await until(async () => !(await rom(A)).empty) && await until(async () => (await rom(A)).name === "MS03"), await rom(A)); const one = await rom(A); ck("  only the chosen piece", one.length === n.to - n.from, [one, n]); await wait(600);
	ck("  the list says where it is", (await f.textContent("#smxtakes .lr em")).trim() === String(A + 1).padStart(2, "0"));
	/* a slot in use: at once, with Undo */
	await take(1200); await f.click("#smxtoslot"); ck("a slot in use is replaced at once", await until(async () => (await rom(A)).name === "TA01"), await rom(A)); await wait(600); await f.click("#smxtools [data-smpundo]:not(:disabled)"); ck("  Undo sample brings the old one back", await until(async () => { const r = await rom(A); return r.name === "MS03" && r.length === one.length; }), await rom(A)); await wait(600);
	/* onto a track: the first empty slot */
	await f.click("#smxtotrack"); ck("onto the track: into the first empty slot", await until(async () => !(await rom(free[0])).empty) && await until(() => f.evaluate(k => V.tracks[S.sel].m === romCode(k), free[0] + 1)), await f.evaluate(() => V.tracks[S.sel].m)); await wait(600);
	{ const s = await f.locator("#smxtakes .lr").first().boundingBox(), t = await f.locator(`[data-smxslot="ROM${B + 1}"]`).boundingBox(); await p.mouse.move(s.x + 60, s.y + 12); await p.mouse.down(); await p.mouse.move(s.x + 30, s.y + 30); await p.mouse.move(t.x + 20, t.y + 20, { steps: 5 }); await p.mouse.up(); ck("dragged onto a slot", await until(async () => !(await rom(B)).empty)); await wait(600); }
	ck("the library has them too", await f.click('[data-smxtab="lib"]').then(() => f.locator("#smxlist .lr .kic").count()) >= 2 && (await f.textContent("#smxlist .grp")) === "Recorded");
	await wait(6000); await p.reload(); await p.waitForFunction(() => window.Pair && Pair.state.sides.every(x => x && x.up), null, { timeout: 60000 }); await p.mouse.click(700, 5); await wait(2000);
	{ let g; for (const x of p.frames()) if (x !== p.mainFrame() && !(await x.evaluate(() => MDMM_WEB.mono))) g = x; await g.click('[data-ws="sampler"]'); await wait(500); await g.click('[data-smxtab="rec"]'); await wait(200); ck("a reload keeps the recordings, with their slots", (await g.locator("#smxtakes .lr b").allTextContents()).join() === "Take 1,My snare 3" && (await g.locator("#smxtakes .lr em").allTextContents()).every(t => t.trim()), await g.locator("#smxtakes .lr").allTextContents()); }
	ck("the Monomachine has no such page", await (await Promise.all(p.frames().map(async x => x !== p.mainFrame() && await x.evaluate(() => MDMM_WEB.mono) && x))).find(Boolean).evaluate(() => typeof SampleMic === "undefined" && typeof SamplerPage === "undefined"));
	await p.close(); const own = await b.newPage(); await own.goto(file("Machinedrum")); await own.waitForSelector("#seq .st", { timeout: 40000 }); ck("the Machinedrum's own page has it", await own.evaluate(() => typeof SamplerPage === "object" && SampleMic.state.state === "")); await b.close();
	/* not allowed: this browser can't be asked here, so its answer is pretended */
	b = await browser([]); { const { p, f } = await pair(b); await f.evaluate(() => { navigator.mediaDevices.getUserMedia = async () => { throw new DOMException("", "NotAllowedError"); }; }); await p.click("#look"); await f.click('[data-smxtab="rec"]'); await f.click("#smxgo"); await p.waitForTimeout(500);
		const s = await f.evaluate(() => SampleMic.state); ck("refused: the page says what to do, and Record stays", s.state === "" && /not allowed/.test(s.bad) && (await f.textContent(".recsay")) === s.bad && await f.locator("#smxgo:enabled").count() === 1, s); if (shots) await p.screenshot({ path: path.join(shots, "mic-dark.png") }); } await b.close();
	ck("no errors in the page", !log.length, log); console.log(bad ? bad + " FAILED" : "ALL OK"); process.exit(bad ? 1 : 0);
})().catch(e => { console.error("CRASH", e.message.slice(0, 900)); process.exit(1); });
