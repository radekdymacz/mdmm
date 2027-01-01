/* Record on the Sampler page (source/elektron/web/page/mdmmMic.js), with the browser's pretended microphone (a short beep every half second).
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
	const { p, f, mm } = await pair(b), wait = n => p.waitForTimeout(n), mic = () => f.evaluate(() => SampleMic.state), press = n => f.click(`[data-mic="${n}"]`), shot = n => shots ? p.screenshot({ path: path.join(shots, n + ".png") }) : 0;
	const rom = k => f.evaluate(k => { const x = Docs.samples.rom[k]; return { empty: !!x.empty, name: (x.name || "").trim(), length: x.length }; }, k), shown = () => f.evaluate(() => !document.querySelector("#micpop").hidden);
	const until = async (what, ms = 15000) => { for (let n = 0; n < ms / 100; n++) { if (await what()) return true; await wait(100); } return false; };
	const free = await f.evaluate(() => Docs.samples.rom.map((x, i) => x.empty ? i : -1).filter(i => i >= 0)), A = free[0], B = free[1]; await f.evaluate(k => { S.smpSlot = "ROM" + (k + 1); render(); }, A); await wait(300);
	const take = async (ms = 1800) => { await press("start"); await until(async () => (await mic()).state === "on"); await wait(ms); await press("stop"); await until(async () => (await mic()).state === ""); return mic(); };
	ck("empty slots have a Record key each, the chosen slot one in its bar", await f.locator(".twrec").count() === free.length && await f.locator(".smprec").count() === 1, free.length);
	await shot("mic-page");
	await f.evaluate(() => cmd("play", {})); await until(() => f.evaluate(() => V.playing)); await f.locator(`.twrec[data-smprec="${A + 1}"]`).click(); ck("a tile's key opens it for that slot", await shown() && (await mic()).slot === A);
	let m = await take(); ck("recording stops the beat", await f.evaluate(() => !V.playing)); ck("a take with its silence left out, and a name", m.take && m.take.name === "REC1" && m.take.to - m.take.from > 20000, m);
	await shot("mic-take");
	const box = await f.locator(".miclcd.wave").boundingBox(), end = await f.locator('.mich[data-end="1"]').boundingBox(), px = end.x + end.width / 2;
	await p.mouse.move(px, end.y + 80); await p.mouse.down(); await p.mouse.move(box.x + box.width * .6, end.y + 80, { steps: 5 }); await p.mouse.up();
	let n = await mic(); ck("its end is dragged", Math.abs(n.take.to / n.take.length - .6) < .02 && n.take.from === m.take.from, n.take); await p.keyboard.press("ArrowLeft"); ck("  and moved with the arrow keys", (await mic()).take.to < n.take.to); n = await mic();
	await press("listen"); ck("Listen plays, and ends by itself", (await f.textContent('[data-mic="listen"]')) === "Stop" && await until(async () => (await f.textContent('[data-mic="listen"]')) === "Listen", 5000));
	await f.fill("#micname", "my snare"); ck("the name takes four letters", (await mic()).take.name === "MYSN", (await mic()).take.name);
	await p.keyboard.press("Escape"); ck("Esc closes, the take stays", !(await shown()) && (await mic()).take !== null);
	await f.locator(`.twrec[data-smprec="${A + 1}"]`).click(); await press("save"); ck("saved in the empty slot", await until(async () => !(await rom(A)).empty), await rom(A));
	const one = await rom(A); ck("  with its name and length", one.name === "MYSN" && one.length === n.take.to - n.take.from && !(await shown()), [one, n.take]);
	/* a slot in use */
	await f.click(".romsel [data-smprec]"); m = await take(1200); await press("save"); await wait(300); ck("a slot in use asks first", await f.locator("#dlg:visible").count() === 1 && (await f.textContent("#dlg")).includes("Replace ROM-"), await f.textContent("#dlg")); await shot("mic-replace");
	await f.click('#dlg button:has-text("Cancel")'); await wait(500); ck("  Cancel keeps the old sample and the take", (await rom(A)).name === "MYSN" && (await mic()).take !== null && await shown());
	await press("save"); await f.click('#dlg button:has-text("Replace")'); ck("  Replace puts the new one in", await until(async () => (await rom(A)).name === "REC1"), await rom(A)); await wait(500);
	await f.click("[data-smpundo]:not(:disabled)"); ck("  Undo sample brings the old one back", await until(async () => (await rom(A)).name === "MYSN" && (await rom(A)).length === one.length), await rom(A));
	/* onto a track */
	await wait(500); await f.locator(`.twrec[data-smprec="${B + 1}"]`).click(); await take(1200); await press("track"); await until(async () => !(await rom(B)).empty);
	ck("saved and put on the chosen track", await until(() => f.evaluate(k => V.tracks[S.sel].m === romCode(k), B + 1)), await f.evaluate(() => V.tracks[S.sel].m));
	ck("the Monomachine has no such key", await mm.evaluate(() => typeof SampleMic === "undefined" && !document.querySelector("#micpop")));
	await p.close(); const own = await b.newPage(); await own.goto(file("Machinedrum")); await own.waitForSelector("#seq .st", { timeout: 40000 }); ck("the Machinedrum's own page has it", await own.evaluate(() => !!document.querySelector("#micpop") && SampleMic.state.state === "")); await b.close();
	/* not allowed: this browser can't be asked here, so its answer is pretended */
	b = await browser([]); { const { p, f } = await pair(b); await f.evaluate(k => { navigator.mediaDevices.getUserMedia = async () => { throw new DOMException("", "NotAllowedError"); }; S.smpSlot = "ROM" + (k + 1); render(); }, A); await p.click("#look"); await f.locator(".twrec").first().click(); await f.click('[data-mic="start"]'); await p.waitForTimeout(500);
		const s = await f.evaluate(() => SampleMic.state); ck("refused: the page says what to do, and Record stays", s.state === "" && /not allowed/.test(s.bad) && await f.locator('[data-mic="start"]:enabled').count() === 1, s); if (shots) await p.screenshot({ path: path.join(shots, "mic-dark.png") }); } await b.close();
	ck("no errors in the page", !log.length, log); console.log(bad ? bad + " FAILED" : "ALL OK"); process.exit(bad ? 1 : 0);
})().catch(e => { console.error("CRASH", e.message.slice(0, 900)); process.exit(1); });
