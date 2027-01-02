// The setting "Extra effects" in the built pages (scripts/mdmm-web.mjs all) in a real browser: off takes what the
// originals do not have from the page and the sound, and nothing from a kit. About two minutes; exits 1 on a failure.
//   node scripts/mdmm-web-extras-test.cjs [folder with the pages] [folder for the screenshots]
// Needs Playwright with its Chromium: installed for this folder, or MDMM_PLAYWRIGHT is the package's folder.
const { chromium } = require(process.env.MDMM_PLAYWRIGHT || "playwright");
const path = require("path"), fs = require("fs"), ROOT = path.resolve(__dirname, "..");
const PAGES = path.resolve(process.argv[2] || path.join(ROOT, "temp/web-pages")), D = path.resolve(process.argv[3] || path.join(ROOT, "temp/web-shots")) + "/";
fs.mkdirSync(D, { recursive: true });
const url = name => "file://" + encodeURI(path.join(PAGES, name + ".html"));
let bad = 0;
const ck = (n, ok, x = "") => { if (!ok) bad++; console.log((ok ? "ok   " : "FAIL ") + n, typeof x === "string" ? x : JSON.stringify(x)); };

(async () => {
	const b = await chromium.launch({ args: ["--mute-audio", "--autoplay-policy=no-user-gesture-required"] });
	const log = [];
	const page = async (c, name, ready) => {
		const p = await c.newPage();
		p.on("pageerror", e => log.push(String(e.stack || e).slice(0, 400)));
		await p.goto(url(name)); await p.waitForFunction(ready, null, { timeout: 30000 }); await p.waitForTimeout(2500);
		return p;
	};
	const caps = f => f.evaluate(() => S.caps && S.caps.values);
	const until = (f, fn, a) => f.waitForFunction(fn, a, { timeout: 8000, polling: 50 }).then(() => true, () => false);
	const flip = async (p, f = p) => { await f.click('.kselbtn[data-for="engsel"]'); await f.click('#kpop .kopt[data-v="extras"]'); await p.waitForTimeout(300); };
	const drawn = f => f.evaluate(() => ({ tracks: document.querySelectorAll("#rail [data-t], .trow").length, more: !!document.querySelector("#abrail, .abk, [data-more]"), b: /\bA \+ B\b/.test(document.body.innerText), note: (document.querySelector(".railoff") || {}).innerText || "" }));
	const size = { viewport: { width: 1440, height: 860 } };

	/* the Monomachine's page */
	let c = await b.newContext(size), p = await page(c, "Monomachine Editor", () => window.S !== undefined || typeof S !== "undefined" && S.caps && S.caps.values && S.kit != null);
	await p.click('#tabs button[data-ws="sound"]');
	let put = await p.evaluate(() => new Promise(r => { const n = HOST.sounds().findIndex(x => x.kind === "pads"); Bridge.send({ op: "soundPut", n, k: S.kit, t: 0 }, { onResult: r }); }));
	await p.waitForTimeout(1200);
	const before = await drawn(p);
	ck("on by itself: sixteen tracks and sound B", put.ok !== false && before.b && (await caps(p)).tracks === "16" && !before.note, before);
	await p.click('.kselbtn[data-for="engsel"]');
	const entry = await p.evaluate(() => ({ key: document.querySelector('#kpop .kopt[data-v="extras"]').innerText, line: document.querySelector("#kpop .knote").innerText }));
	ck("the menu: a key with ON and a line that says what it covers", /EXTRA EFFECTS\s+ON/i.test(entry.key) && /second sound.*chords and tracks 7 to 16/i.test(entry.line), entry);
	await p.screenshot({ path: D + "extras-menu.png" }); await p.keyboard.press("Escape");
	/* a track that goes away is not the chosen one any more */
	await p.evaluate(() => select(6)).catch(() => 0);
	await flip(p); await until(p, () => S.caps.values.extras === "off");
	const off = await drawn(p), sel = await p.evaluate(() => S.sel);
	ck("off: six tracks, no sound B, and the page says what the kit has", !off.b && (await caps(p)).tracks === "6" && sel < 6 && /T1/.test(off.note) && /kept/.test(off.note), { off, sel });
	const recs = () => p.evaluate(() => Object.keys(MACH).filter(m => MACH[m].own).every(m => machList(famKey(m)).includes(m)) ? "all" : Object.keys(MACH).some(m => MACH[m].own && machList(famKey(m)).includes(m)) ? "some" : "none");
	ck("off: no recordings in the machine list", await recs() === "none");
	await p.mouse.move(5, 5); await p.waitForTimeout(500); await p.screenshot({ path: D + "extras-off.png" });
	await p.waitForTimeout(700); await p.reload(); await p.waitForTimeout(6000);
	ck("off after a reload", (await caps(p)).extras === "off");
	await p.click('#tabs button[data-ws="sound"]'); await p.click(".railoff [data-extras]"); await until(p, () => S.caps.values.extras === "on");
	const again = await drawn(p);
	ck("on again from the note: sound B is back as it was", again.b && !again.note && await recs() === "all" && await p.evaluate(() => Presets.there()), again);
	/* CONTROL, where the computer page shows it */
	await p.evaluate(() => { setMapping(true); goWs("control"); }); const keys = () => p.evaluate(() => document.body.innerText.includes("+ App LFO") || document.body.innerText.includes("+ APP LFO"));
	const had = await keys(); await flip(p); await p.waitForTimeout(500);
	ck("CONTROL: App LFO and Random go with it", had && !await keys(), { had }); await p.screenshot({ path: D + "extras-control.png" });
	await c.close();

	/* both editors in one page: one switch for both, and it comes to rest */
	c = await b.newContext(size); p = await page(c, "Machinedrum and Monomachine Editor", () => window.Pair && Pair.state.sides.length === 2 && Pair.state.sides.every(Boolean));
	const F = []; for (const f of p.frames().filter(x => x !== p.mainFrame())) F[await f.evaluate(() => MDMM_WEB.mono ? 1 : 0)] = f;
	const md = f => f.evaluate(() => JSON.stringify((MDMM_WEB.mono ? S : V).caps.values));
	const shown = await p.evaluate(() => [...document.querySelectorAll("iframe")].findIndex(x => x.offsetParent && getComputedStyle(x).visibility !== "hidden"));
	const front = F[shown < 0 ? 0 : await p.frames().filter(x => x !== p.mainFrame())[shown].evaluate(() => MDMM_WEB.mono ? 1 : 0)];
	await flip(p, front); await p.waitForTimeout(1500);
	const both = [await md(F[0]), await md(F[1])];
	ck("both editors: one switch turns both off", both.every(x => /"extras":"off"/.test(x)), both);
	await p.waitForTimeout(1500); ck("and it stays so", [await md(F[0]), await md(F[1])].every(x => /"extras":"off"/.test(x)));
	await p.screenshot({ path: D + "extras-both.png" });
	/* each time the other editor may be the first that is ready */
	const starts = [];
	for (let i = 0; i < 4; i++) {
		await p.reload(); await until(p, () => window.Pair && Pair.state.sides.length === 2 && Pair.state.sides.every(Boolean)); await p.waitForTimeout(2500);
		const said = []; for (const f of p.frames().filter(x => x !== p.mainFrame())) said.push(await f.evaluate(() => { const c = (MDMM_WEB.mono ? S : V).caps; return (c && c.values && c.values.extras || "not started") + (/LOAD AGAIN/i.test(document.body.innerText) ? " LOAD AGAIN" : ""); }).catch(e => String(e.message).slice(0, 80)));
		starts.push(said.join());
	}
	ck("both editors start with it off, four times", starts.every(x => x === "off,off"), starts);
	await c.close();

	/* the phone page */
	c = await b.newContext({ viewport: { width: 390, height: 844 }, hasTouch: true, isMobile: true, deviceScaleFactor: 2 });
	p = await page(c, "Phone Editor", () => typeof models !== "undefined" && models[1]);
	await p.mouse.click(195, 650); await until(p, () => models[1].d.machine && models[1].d.catalogue); await p.waitForTimeout(800);
	const ph = () => p.evaluate(() => ({ on: Extras.on, values: models[1].d.machine.capabilities.values, sw: document.querySelector('[data-a="extras"][aria-pressed]')?.getAttribute("aria-pressed"), note: document.querySelector(".exoff")?.innerText || "", whole: [...document.querySelectorAll(".exoff span")].every(e => e.scrollWidth <= e.clientWidth && e.scrollHeight <= e.clientHeight + 1) }));
	const settings = async () => { await p.click('[data-a="menu"]'); await p.click('[data-a="sheet"][data-v="global"]'); await p.waitForTimeout(600); };
	let phPut; for (let i = 0; i < 20 && !(phPut && phPut.ok); i++) { await p.waitForTimeout(300); phPut = await p.evaluate(() => machines[1].send({ op: "soundPut", n: models[1].d.catalogue.sounds.findIndex(x => x.kind === "pads"), k: models[1].kit, t: 0 })); }	// refused while the machine is being prepared
	await p.evaluate(() => models[1].setStep(6, 0, { n: [48], a: true, f: true, l: true })); await p.waitForTimeout(600);	// a note on track 7
	await settings();
	const s0 = await ph(); ck("phone: the switch is in Settings, on", s0.sw === "true" && s0.values.tracks === "16" && phPut.ok, { s0, phPut });
	await p.click('[data-a="extras"][aria-pressed]'); await p.waitForTimeout(800);
	const s1 = await ph(); await p.screenshot({ path: D + "phone-extras.png" });
	ck("phone: off", s1.sw === "false" && s1.values.extras === "off" && s1.values.tracks === "6", s1);
	await p.reload(); await p.waitForTimeout(4000); await p.mouse.click(195, 650); await until(p, () => models[1].d.machine); await p.waitForTimeout(800); const s2 = await ph(); ck("phone: off after a reload", !s2.on && s2.values.extras === "off", s2);
	await p.click('[data-a="track"][data-v="1.0"]'); await p.click('[data-a="top"][data-v="sound"]'); await p.waitForTimeout(800); await p.screenshot({ path: D + "phone-sound.png" });
	const s3 = await ph();
	ck("phone: the Sound page says what the kit has, and turns it on", /on SAW 1; notes on track 7\n/i.test(s3.note) && s3.whole && await p.click(".exoff").then(() => until(p, () => Extras.on && models[1].d.machine.capabilities.values.extras === "on")), s3.note);
	await b.close();
	ck("no errors in the pages", !log.length, log.slice(0, 5));
	console.log(bad ? bad + " failed" : "all passed"); process.exit(bad ? 1 : 0);
})().catch(e => { console.error(e); process.exit(1); });
