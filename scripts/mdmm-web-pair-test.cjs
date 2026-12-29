// Both desktop editors in one page (scripts/mdmm-web.mjs pair) in a real browser: the switch, the sync (one tempo, one start,
// one pattern change), what is kept, and the page's own speed. About two minutes; exits 1 on a failure.
//   node scripts/mdmm-web-pair-test.cjs [folder with the page] [folder for the screenshots]
// Needs Playwright with its Chromium: installed for this folder, or MDMM_PLAYWRIGHT is the package's folder.
const { chromium } = require(process.env.MDMM_PLAYWRIGHT || "playwright");
const path = require("path"), fs = require("fs"), ROOT = path.resolve(__dirname, "..");
const PAGES = path.resolve(process.argv[2] || path.join(ROOT, "temp/web-pages")), D = path.resolve(process.argv[3] || path.join(ROOT, "temp/web-shots")) + "/";
fs.mkdirSync(D, { recursive: true });
const url = "file://" + encodeURI(path.join(PAGES, "Machinedrum and Monomachine Editor.html"));
let bad = 0;
const ck = (n, ok, x = "") => { if (!ok) bad++; console.log((ok ? "ok   " : "FAIL ") + n, typeof x === "string" ? x : JSON.stringify(x)); };

/* in every frame: each machine's own sound can be looked at, and a MIDI keyboard that is not there */
function inPage() {
	const k = AudioNode.prototype.connect, all = window.top.__taps = window.top.__taps || [];
	AudioNode.prototype.connect = function (d, ...a) {
		if (this instanceof AudioWorkletNode && d !== this.context.destination && !this.__tap) {	// not the limiter at the end
			this.__tap = true;
			const p = this.context.createScriptProcessor(2048, 1, 1), t = { first: 0, frames: 0, on: false };
			p.onaudioprocess = e => { const x = e.inputBuffer.getChannelData(0); t.peak = Math.max(t.peak || 0, ...x.map(Math.abs)); if (t.on && !t.first) { const i = x.findIndex(v => Math.abs(v) > 5e-3); if (i >= 0) t.first = Math.round(e.playbackTime * 44100) + i; } };
			k.call(this, p); k.call(p, this.context.destination); all.push(t); this.__p = p;
		}
		return k.call(this, d, ...a);
	};
	window.__in = { id: "i1", name: "Keys", state: "connected" };
	navigator.requestMIDIAccess = async () => ({ inputs: new Map([["i1", window.__in]]), outputs: new Map() });
}

(async () => {
	const b = await chromium.launch({ args: ["--mute-audio"] });
	const c = await b.newContext({ viewport: { width: 1440, height: 860 }, acceptDownloads: true }), log = [];
	await c.addInitScript(inPage);
	let p, F;
	const open = async (hash = "") => {
		p = await c.newPage();
		p.on("console", m => { if (m.type() !== "log" && !/ScriptProcessorNode/.test(m.text())) log.push(m.type() + ": " + m.text().slice(0, 400)); });
		p.on("pageerror", e => log.push("PAGEERROR " + String(e.stack || e).slice(0, 500)));
		await p.goto(url + hash); await p.waitForFunction(() => window.Pair && Pair.state.sides.length === 2 && Pair.state.sides.every(Boolean)); await wait(2500);
		const f = p.frames().filter(x => x !== p.mainFrame()); F = [];
		for (const x of f) F[await x.evaluate(() => MDMM_WEB.mono ? 1 : 0)] = x;
	};
	const wait = ms => p.waitForTimeout(ms), st = () => p.evaluate(() => Pair.state);
	const until = async (f, ms = 6000, a) => p.waitForFunction(f, a, { timeout: ms, polling: 20 }).then(() => true, () => false);
	const up = () => until(() => Pair.state.sides.every(s => s.up), 15000);
	const send = (i, m) => F[i].evaluate(m => new Promise(ok => Bridge.send(m, { onResult: ok })), m);
	const both = on => until(on => Pair.state.sides.every(s => s.playing === on), 5000, on);
	const pat = (v, ms) => until(v => Pair.state.sides.every(s => s.pat === v), ms, v);
	const front = i => p.evaluate(i => Pair.show(i), i);

	/* the start and the switch */
	await open(); await p.screenshot({ path: D + "pair-waits.png" });
	await p.mouse.click(300, 700); ck("one click starts both", await up()); await wait(3000);
	ck("one sound for both, and it runs", (await st()).audio === "running");
	ck("one tempo from the start", (await st()).sides[0].bpm === (await st()).sides[1].bpm, (await st()).bpm);
	await p.screenshot({ path: D + "pair-md.png" });
	await p.keyboard.press("Backquote"); ck("the key ` switches", (await st()).front === 1); await wait(400);
	await p.screenshot({ path: D + "pair-mm.png" });
	await p.keyboard.press("2"); await wait(500);
	ck("keys go to the editor in front only", await F[1].evaluate(() => S.ws) !== await F[0].evaluate(() => S.ws));
	await p.keyboard.press("1"); await wait(300);
	await F[1].click('.brand [data-side="0"]'); ck("a click on MD switches back", (await st()).front === 0);
	ck("both names on the switch", (await F[0].innerText(".brand")).replace(/\s+/g, " ") === "MD MM");

	/* one start, one stop */
	const start = async (i, how) => {
		await front(i); await p.evaluate(() => __taps.forEach(t => { t.first = 0; t.on = true; }));
		await how(); const on = await both(true); await wait(1200);
		return { on, first: await p.evaluate(() => __taps.map(t => t.first)), s: (await st()).sides };
	};
	for (const i of [0, 1]) {
		const r = await start(i, () => p.keyboard.press("Space"));
		ck(`play on the ${i ? "MM" : "MD"} plays both`, r.on, r.s.map(x => x.step));
		console.log("     first sound, ms apart", ((r.first[1] - r.first[0]) / 44.1).toFixed(1));
		await wait(5000); const s = (await st()).sides; ck("in step after a while", Math.abs((s[1].step & 15) - s[0].step) <= 1 || Math.abs((s[1].step & 15) - s[0].step) === 15, s.map(x => x.step));
		await p.keyboard.press("Space"); ck("and stops both", await both(false));
	}
	await p.keyboard.press("Space"); await both(true); await wait(700); await p.keyboard.press("Shift+Space"); ck("pause holds both", await both(false));
	await wait(300); await p.keyboard.press("Shift+Space"); ck("and both go on", await both(true)); await p.keyboard.press("Space"); await both(false);

	/* a first visit that opens on the Monomachine: the tempo is the Machinedrum's content's there too */
	{
		const c2 = await b.newContext({ viewport: { width: 1440, height: 860 } }), q = await c2.newPage(), want = (await st()).bpm;
		await q.goto(url + "#mm"); await q.waitForTimeout(2500); await q.mouse.click(700, 400); await q.waitForTimeout(9000);
		const t = await q.evaluate(() => [Pair.state.front, ...Pair.state.sides.map(s => s.bpm)]); ck("opened on the Monomachine: the content's tempo on both", t[0] === 1 && t[1] === want && t[2] === want && want !== 120, t); await c2.close();
	}
	/* one tempo */
	for (const [i, v] of [[0, 98], [1, 141.5]]) { await front(i); await send(i, { op: "tempo", bpm: v }); ck(`${i ? "MM" : "MD"} tempo ${v} is on both`, await until(v => Pair.state.sides.every(s => s.bpm === v), 3000, v), (await st()).sides.map(s => s.bpm)); }
	await wait(1200); ck("and it stays", (await st()).sides.every(s => s.bpm === 141.5));
	await send(1, { op: "tempo", bpm: 160 }); await wait(400);

	/* one pattern */
	await front(0); await send(0, { op: "select", p: 1 }); ck("stopped: a pattern on both", await pat(1, 3000));
	await front(1); await send(1, { op: "select", p: 0 }); ck("from the MM too", await pat(0, 3000));
	const change = async (i, to, m = {}) => {
		await p.evaluate(() => { /* when each began the new pattern: its first step 1 at the end of the round in which it had the command. The one held back has it once "next" is gone */
			window.__c = []; clearInterval(window.__t); let was = Pair.state.sides; window.__t = setInterval(() => { const now = Pair.state.sides; now.forEach((s, n) => { if (s.playing && s.step < was[n].step && s.next == null && was[n].next == null && !__c.some(x => x[0] === n)) __c.push([n, performance.now()]); }); was = now; }, 4); });
		const r = await send(i, { op: "select", p: to, ...m }); await wait(150); const mid = await st();
		const shows = await Promise.all(F.map(f => f.evaluate(() => (document.querySelector("#pat") || {}).innerText)));
		const ok = await pat(to, 25000), at = await p.evaluate(() => { clearInterval(__t); return __c; });
		return { ok, r, mid, shows, apart: at.length === 2 ? Math.round(Math.abs(at[0][1] - at[1][1])) : -1 };
	};
	await p.keyboard.press("Space"); await both(true); await wait(400);
	for (const [i, to] of [[0, 1], [1, 2], [0, 0]]) { await front(i); const r = await change(i, to); ck(`playing: pattern ${to + 1} from the ${i ? "MM" : "MD"}, both at one moment`, r.ok && r.apart >= 0 && r.apart < 130, { apart: r.apart, next: r.shows }); ck("  the display shows the next one at once", r.shows[i] === "A0" + (to + 1), r.shows); await wait(300); }
	{ const r = await change(0, 1, { now: true }); ck("change now: both, and they play on", r.ok && await both(true), r.apart); }
	ck("still in step", await (async () => { await wait(1500); const s = (await st()).sides; const d = Math.abs((s[1].step & 15) - (s[0].step & 15)); return d <= 1 || d === 15; })());
	await p.keyboard.press("Space"); await both(false); await send(0, { op: "select", p: 0 }); await pat(0);

	/* the key ` in a text field is a letter */
	await front(0); await F[0].evaluate(() => { const i = document.createElement("input"); i.id = "probe"; document.body.appendChild(i); i.focus(); }); await p.keyboard.type("a`b"); ck("the key ` types in a text field", (await st()).front === 0 && await F[0].evaluate(() => document.querySelector("#probe").value) === "a`b"); await F[0].evaluate(() => document.querySelector("#probe").remove());

	/* kits with unsaved edits: one question for both */
	const edit = i => send(i, i ? { op: "level", k: 0, t: 0, v: 33 } : { op: "level", k: 0, t: 0, v: 33 });
	const dialog = i => F[i].evaluate(() => { const d = document.querySelector("#dlg"); return d && !d.hidden && d.getBoundingClientRect().width ? d.innerText : ""; });
	await front(0); await edit(1); await wait(1500);
	F[0].evaluate(() => goPattern(1)); await wait(700); let q = await dialog(0);
	ck("a kit changed on the machine behind is asked about in front", /Monomachine/.test(q) && (await st()).sides.every(s => s.pat === 0), q.replace(/\s+/g, " ")); await p.screenshot({ path: D + "pair-ask.png" });
	await F[0].click('#dlg button:has-text("Save them")'); ck("save, then change: both change", await pat(1, 5000));
	await send(0, { op: "select", p: 0 }); await pat(0); await wait(800);
	ck("no question once it is saved", !(await dialog(0)) && (await st()).sides[1].pat === 0);

	/* song mode and sync off: each on its own */
	await send(1, { op: "seqMode", song: true }); await until(() => Pair.state.sides[1].song, 4000);
	await send(0, { op: "select", p: 2 }); await wait(700); ck("one in song mode: a pattern changes on its own", (await st()).sides[0].pat === 2 && (await st()).sides[1].pat !== 2);
	await send(1, { op: "seqMode", song: false }); await until(() => !Pair.state.sides[1].song, 4000);
	await send(0, { op: "chain", patterns: [0, 1] }); await wait(500);
	await p.keyboard.press("Space"); await both(true); await wait(400); let own = false; for (let i = 0; i < 40 && !own; i++) { await wait(100); const x = (await st()).sides; own = x[0].pat === 1 && x[1].pat !== 1; } ck("a chain of unequal lengths stays on its machine", own, (await st()).sides.map(s => s.pat)); await p.keyboard.press("Space"); await both(false); await send(0, { op: "chainClear" }); await wait(300);
	await send(0, { op: "select", p: 0 }); await pat(0);
	await F[0].evaluate(() => { const s = document.querySelector("#engsel"); s.value = "pairSync"; s.dispatchEvent(new Event("change", { bubbles: true })); });
	ck("the engine menu switches the sync off", !(await st()).sync && await F[1].evaluate(() => document.querySelector('#engsel option[value="pairSync"]').textContent) === "MD + MM SYNC: OFF");
	ck("  and shows its engine as before", /NATIVE/i.test(await F[0].innerText(".lcdeng")));
	await p.keyboard.press("Space"); await wait(1000); let s = await st(); ck("sync off: one plays alone", s.sides[0].playing && !s.sides[1].playing);
	await send(0, { op: "tempo", bpm: 90 }); await wait(700); ck("  with its own tempo", (await st()).sides[1].bpm === 160, (await st()).sides.map(x => x.bpm)); 
	await F[0].click(".brand", { button: "right", position: { x: 40, y: 60 }, force: true }).catch(() => { }); await wait(200);
	if (!await F[0].$('#deskmenu [data-mid="pair-sync"]')) { await F[0].evaluate(() => Bridge.send({ op: "openMenu" })); await wait(200); }
	await p.screenshot({ path: D + "pair-menu.png" });
	await F[0].click('#deskmenu [data-mid="pair-sync"]'); ck("the menu switches it on: both play, one tempo", await both(true) && await until(() => Pair.state.sides.every(s => s.bpm === 90), 3000));
	await p.keyboard.press("Space"); await both(false);

	/* a keyboard plays the machine in front */
	for (const f of F) await f.evaluate(() => Bridge.send({ op: "audioMeter", on: true }));
	await wait(300);
	/* louder than what still rings from the last one */
	const peaks = () => p.evaluate(() => new Promise(ok => { __taps.forEach(t => { t.peak = 0; }); setTimeout(() => ok(__taps.map(t => t.peak)), 500); }));
	const played = async i => { const say = (st, v) => Promise.all(F.map(f => f.evaluate(([st, n, v]) => { for (let ch = 0; ch < 6; ch++) __in.onmidimessage({ data: Uint8Array.of(st | ch, n, v) }); }, [st, i ? 60 : 36, v])));
		await front(i); await wait(3000); const before = await peaks(); await say(0x90, 110); const now = await peaks(); await say(0x80, 0); return now.map((v, n) => v > 0.05 + 2 * before[n]); };
	const k0 = await played(0), k1 = await played(1); ck("a MIDI keyboard plays the one in front", k0.filter(Boolean).length === 1 && k1.filter(Boolean).length === 1 && k0[0] !== k1[0], [k0, k1]);

	/* recording on one, both play */
	await front(1); await send(1, { op: "record", mode: "live" }); ck("live recording on the MM starts both", await both(true)); await wait(500); await send(1, { op: "stop" }); await both(false);

	/* how busy the page is: how late a 16 ms clock comes while both play */
	const late = () => p.evaluate(() => new Promise(ok => { const d = []; let t = performance.now(); const i = setInterval(() => { const n = performance.now(); d.push(n - t); t = n; if (d.length === 250) { clearInterval(i); d.sort((a, b) => a - b); ok([d[125], d[237], d[249]].map(x => Math.round(x))); } }, 16); }));
	await p.keyboard.press("Space"); await both(true); await wait(1000); const busy = await late(); ck("the page keeps up while both play (ms: middle, 95 %, worst)", busy[1] < 60, busy); await p.keyboard.press("Space"); await both(false);

	/* what is kept, and a start at #mm */
	await front(1); await send(1, { op: "select", p: 0 }); await wait(300); await send(1, { op: "tempo", bpm: 111 }); await wait(7000); await p.close();
	await open(); ck("the editor in front is kept", (await st()).front === 1); await p.keyboard.press("a"); ck("a key starts both", await up()); await wait(2500); ck("the tempo is kept on both", (await st()).sides.every(x => x.bpm === 111), (await st()).sides.map(x => x.bpm));
	const [dl] = await Promise.all([p.waitForEvent("download", { timeout: 8000 }), F[1].evaluate(() => window.mdmmWeb.saveProject())]); ck("a project file from the editor in front", /^Monomachine .*mdmmweb$/.test(dl.suggestedFilename()), dl.suggestedFilename());
	await p.close(); await open("#md"); ck("#md opens with the Machinedrum", (await st()).front === 0);
	await p.setViewportSize({ width: 1000, height: 700 }); await p.mouse.click(300, 600); await up(); await wait(2500); await p.screenshot({ path: D + "pair-small.png" });
	console.log("console:", log.join("\n") || "clean"); if (log.length) bad++;
	console.log(bad ? bad + " FAILED" : "ALL OK");
	await b.close(); process.exit(bad ? 1 : 0);
})().catch(e => { console.error("CRASH", e.message.slice(0, 900)); process.exit(1); });
