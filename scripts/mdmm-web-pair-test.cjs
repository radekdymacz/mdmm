// Both desktop editors in one page (scripts/mdmm-web.mjs pair) in a real browser: the switch, the sync (one tempo, one start,
// one pattern change), what is kept, and the page's own speed. About ten minutes; exits 1 on a failure.
//   node scripts/mdmm-web-pair-test.cjs [folder with the page] [folder for the screenshots] [part]
// part 1 and 2 run alone too, side by side in two folders for the screenshots; without it both, one after the other.
// Needs Playwright with its Chromium: installed for this folder, or MDMM_PLAYWRIGHT is the package's folder.
const { chromium } = require(process.env.MDMM_PLAYWRIGHT || "playwright");
const path = require("path"), fs = require("fs"), ROOT = path.resolve(__dirname, "..");
const PAGES = path.resolve(process.argv[2] || path.join(ROOT, "temp/web-pages")), D = path.resolve(process.argv[3] || path.join(ROOT, "temp/web-shots")) + "/";
fs.mkdirSync(D, { recursive: true });
const url = "file://" + encodeURI(path.join(PAGES, "Machinedrum and Monomachine Editor.html"));
const part = process.argv[4] || "";
let bad = 0;
const ck = (n, ok, x = "") => { if (!ok) bad++; console.log((ok ? "ok   " : "FAIL ") + n, typeof x === "string" ? x : JSON.stringify(x)); };

/* in every frame: each machine's own sound can be looked at, and a MIDI keyboard that is not there */
function inPage() {
	/* Chrome's rule, also where a test's browser lets the page through: no sound before the first click or key */
	const Real = AudioContext, top = window.top; const used = () => top.__used;
	for (const t of ["pointerdown", "keydown"]) addEventListener(t, e => { if (e.isTrusted) top.__used = true; }, true);
	window.AudioContext = class extends Real {
		constructor(...a) { super(...a); if (!used()) super.suspend(); }
		resume() { return used() ? super.resume() : new Promise(() => { }); }
	};
	const k = AudioNode.prototype.connect, all = window.top.__taps = window.top.__taps || [];
	AudioNode.prototype.connect = function (d, ...a) {
		if (this instanceof AudioWorkletNode && d !== this.context.destination && !this.__tap) {	// not the limiter at the end
			this.__tap = true;
			const p = this.context.createScriptProcessor(2048, 1, 1), t = { first: 0, frames: 0, on: false };
			p.onaudioprocess = e => { const x = e.inputBuffer.getChannelData(0); t.peak = Math.max(t.peak || 0, ...x.map(Math.abs)); if (t.on && !t.first) { const i = x.findIndex(v => Math.abs(v) > 5e-3); if (i >= 0) t.first = Math.round(e.playbackTime * 44100) + i; } };
			k.call(this, p); k.call(p, this.context.destination); all.push(t); this.__p = p;
			/* what begins when, to the frame (2.5 times as loud as the 20 ms before): in the audio thread, a ScriptProcessor's own time is up to 25 ms off */
			const from = this, code = `registerProcessor("tap-hits", class extends AudioWorkletProcessor { constructor() { super(); this.last = -1e9; this.was = Array(8).fill(0); } process(i) { const x = i[0] && i[0][0]; if (x) { const quiet = Math.max(.008, ...this.was); let top = 0; for (let n = 0; n < x.length; n++) { const v = Math.abs(x[n]); if (v > 2.5 * quiet && currentFrame + n - this.last > 3000) this.port.postMessage(this.last = currentFrame + n); top = Math.max(top, v); } this.was.shift(); this.was.push(top); } return true; } })`;
			this.context.audioWorklet.addModule("data:text/javascript;charset=utf-8," + encodeURIComponent(code)).catch(() => { }).then(() => { const h = new AudioWorkletNode(this.context, "tap-hits", { numberOfInputs: 1, numberOfOutputs: 0 }); h.port.onmessage = e => { if (t.hits) t.hits.push(e.data); }; k.call(from, h); });
		}
		return k.call(this, d, ...a);
	};
	window.__in = { id: "i1", name: "Keys", state: "connected" };
	navigator.requestMIDIAccess = async () => ({ inputs: new Map([["i1", window.__in]]), outputs: new Map() });
}

(async () => {
	const b = await chromium.launch({ args: ["--mute-audio"] });
	const log = []; let c;
	const store = async () => {	/* a browser that has kept nothing yet */
		c = await b.newContext({ viewport: { width: 1440, height: 860 }, acceptDownloads: true });
		await c.addInitScript(inPage);
		await c.addInitScript(() => { delete window.showSaveFilePicker; delete window.showOpenFilePicker; });	/* as in Safari and Firefox: every Save is a download */
	};
	await store();
	let p, F;
	const open = async (hash = "") => {
		p = await c.newPage();
		p.on("console", m => { if ((m.type() !== "log" || /page error/.test(m.text())) && !/ScriptProcessorNode|AudioContext was not allowed/.test(m.text())) log.push(m.type() + ": " + m.text().slice(0, 400)); });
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
	const still = async () => { for (let n = 0; n < 60 && await F[0].evaluate(() => Beat.busy || Beat.partner.busy()); n++) await wait(100); };
	const pat = (v, ms) => until(v => Pair.state.sides.every(s => s.pat === v), ms, v);
	const front = i => p.evaluate(i => Pair.show(i), i);
	const keyboard = () => p.evaluate(() => document.activeElement === document.querySelector("#editor-" + Pair.state.front));
	const steal = () => F[1 - F.front].evaluate(() => { const b = document.createElement("button"); document.body.appendChild(b); b.focus(); window.focus(); b.focus(); b.remove(); });

	/* the keyboard is the front editor's: after loading, whichever is in front, with the start-up pictures of both */
	/* which editors a pressed key arrives in: the browser's own focus can be elsewhere than document.activeElement says */
	const reaches = async q => {
		const l = []; for (const f of q.frames()) { const i = await f.evaluate(() => { if (!window.MDMM_WEB || !MDMM_WEB.pair) return -1; window.__got = 0; addEventListener("keydown", () => { __got++; }, true); return MDMM_WEB.mono ? 1 : 0; }).catch(() => -1); if (i >= 0) l[i] = f; }
		await q.keyboard.press("F8"); await q.waitForTimeout(100);
		const g = []; for (const i of [0, 1]) if (await l[i].evaluate(() => window.__got)) g.push(i); return g.join();
	};
	for (const hash of ["", "#mm"]) for (let n = 0; n < 2; n++) {
		const c2 = await b.newContext({ viewport: { width: 1440, height: 860 } }), q = await c2.newPage(); await q.goto(url + hash);
		await q.waitForFunction(() => window.Pair && Pair.state.sides.length === 2 && Pair.state.sides.every(s => s && s.up), null, { timeout: 60000 }); await q.waitForTimeout(3000);
		const at = () => q.evaluate(() => [Pair.state.front, document.activeElement.id]), one = await at(), want = hash ? 1 : 0;
		const got = await reaches(q); ck("  a real key reaches that one alone", got === String(want), got);
		await q.keyboard.press("Backquote"); await q.waitForTimeout(200); const two = await at();
		ck(`opened on the ${want ? "MM" : "MD"}: it has the keyboard, and the first \` switches`, one.join() === `${want},editor-${want}` && two.join() === `${1 - want},editor-${1 - want}`, [one, two]); await c2.close();
	}

	{	/* in a site's frame: the site gives the keyboard to the page as a whole, and changes the editor from its own bar */
		const site = D + "pair-site.html"; fs.writeFileSync(site, `<iframe id="f" src="${url}" style="width:1400px;height:800px" allow="autoplay"></iframe>`);
		const c2 = await b.newContext({ viewport: { width: 1440, height: 860 } }), q = await c2.newPage(); await q.goto("file://" + encodeURI(site));
		const f = q.frames().find(x => x.parentFrame() === q.mainFrame()), at = () => f.evaluate(() => Pair.state.front + document.activeElement.id);
		await f.waitForFunction(() => window.Pair && Pair.state.sides.length === 2 && Pair.state.sides.every(s => s && s.up), null, { timeout: 60000 }); await q.waitForTimeout(3000);
		await q.evaluate(() => document.querySelector("#f").focus()); await q.waitForTimeout(200); const got = [await at()];
		for (const side of [1, 0]) { await q.evaluate(side => { const f = document.querySelector("#f"); f.contentWindow.postMessage({ mdmm: "show", side }, "*"); f.focus(); }, side); await q.waitForTimeout(200); got.push(await at()); }
		await q.keyboard.press("Backquote"); await q.waitForTimeout(200); got.push(await at());
		ck("in a site's frame: the front editor has the keyboard, also changed by the site", got.join() === "0editor-0,1editor-1,0editor-0,1editor-1", got); await c2.close();
	}

	/* the start and the switch */
	await open(); ck("both open without a click, no sound yet", await up() && (await st()).audio === "suspended" && !(await st()).sides.some(s => s.playing)); await wait(3000);
	ck("  nothing asks for one", !await F[0].evaluate(() => mdmmWeb.state.waiting) && !await F[1].evaluate(() => mdmmWeb.state.waiting)); await p.screenshot({ path: D + "pair-waits.png" });
	await p.mouse.click(1250, 170); ck("the first click starts the sound", await until(() => Pair.state.audio === "running", 3000)); await wait(500);
	ck("one sound for both, and it runs", (await st()).audio === "running");
	ck("one tempo from the start", (await st()).sides[0].bpm === (await st()).sides[1].bpm, (await st()).bpm);
	await p.screenshot({ path: D + "pair-md.png" });
	await p.keyboard.press("Backquote"); ck("the key ` switches", (await st()).front === 1); await wait(400);
	await p.screenshot({ path: D + "pair-mm.png" });
	await p.keyboard.press("2"); await wait(500);
	ck("keys go to the editor in front only", await F[1].evaluate(() => S.ws) !== await F[0].evaluate(() => S.ws));
	await p.keyboard.press("1"); await wait(300);
	await p.click("#tab-0"); ck("a click on its tab brings the Machinedrum", (await st()).front === 0 && await p.getAttribute("#tab-0", "aria-selected") === "true");
	ck("  the keys are the editor's again", await p.evaluate(() => document.activeElement.id) === "editor-0");
	await p.focus("#tab-0"); await p.keyboard.press("ArrowRight"); ck("the arrow keys change tabs", (await st()).front === 1); await p.keyboard.press("ArrowLeft"); await front(0);
	for (const how of ["key", "tab"]) for (let n = 0; n < 2; n++) {
		const to = 1 - (await st()).front;
		if (how === "key") await p.keyboard.press("Backquote"); else await p.click("#tab-" + to);
		await wait(150); const has = (await st()).front === to && await keyboard(); F.front = to; await steal(); await wait(50);
		ck(`switched by ${how} to the ${to ? "MM" : "MD"}: it has the keyboard, the hidden one can't take it`, has && await keyboard());
	}
	await front(0); await p.focus("#tab-0"); await p.mouse.click(300, 700); await wait(100); ck("a press in the editor brings the keyboard from the tabs", await keyboard()); await p.keyboard.press("Escape");
	ck("the tabs have the editor's letters", await p.evaluate(() => document.fonts.check('600 14px "Barlow Condensed"')));

	/* the dark Monomachine: its tab is dark too */
	const paper = i => p.evaluate(i => getComputedStyle(document.querySelector("#tab-" + i)).backgroundColor, i);
	await p.mouse.move(700, 20); await front(1); await F[1].evaluate(() => { setPlate("mk2d"); }); await wait(300); await p.screenshot({ path: D + "pair-dark.png" });
	const dark = await paper(1); await F[1].evaluate(() => { setPlate("mk2"); }); await wait(300); ck("the tab has its editor's plate, dark or light", dark !== await paper(1) && +dark.match(/\d+/)[0] < 80, [dark, await paper(1)]); await front(0);

	if (part !== "2") {
	/* one start, one stop */
	const start = async (i, how) => {
		await front(i); await p.evaluate(() => __taps.forEach(t => { t.first = 0; t.on = true; }));
		await how(); const on = await both(true); await wait(1200);
		return { on, first: await p.evaluate(() => __taps.map(t => t.first)), s: (await st()).sides };
	};
	for (const i of [0, 1]) {
		const r = await start(i, () => p.keyboard.press("Space"));
		ck(`play on the ${i ? "MM" : "MD"} plays both`, r.on, r.s.map(x => x.step)); ck("  both tabs show it", await p.evaluate(() => document.querySelectorAll("#tabs .plays").length) === 2);
		console.log("     first sound, ms apart", ((r.first[1] - r.first[0]) / 44.1).toFixed(1));
		await wait(5000); const s = (await st()).sides; ck("in step after a while", Math.abs((s[1].step & 15) - s[0].step) <= 1 || Math.abs((s[1].step & 15) - s[0].step) === 15, s.map(x => x.step));
		await p.keyboard.press("Space"); ck("and stops both", await both(false));
	}
	await p.keyboard.press("Space"); await both(true); await wait(700); await p.keyboard.press("Shift+Space"); ck("pause holds both", await both(false));
	await wait(300); await p.keyboard.press("Shift+Space"); ck("and both go on", await both(true)); await p.keyboard.press("Space"); await both(false);

	/* play right after a Monomachine edit, which the machine takes first: both wait for it and start once */
	for (const i of [0, 1]) for (const gap of [0, 200]) {
		await front(i); const e = await send(1, { op: "step", p: (await st()).sides[1].pat, t: 0, s: 2, v: { n: [60 + i * 2 + gap / 200], a: true, f: true, l: true } }); await wait(gap);
		await p.evaluate(() => { window.__runs = []; window.__watch = setInterval(() => { const v = Pair.state.sides.map(s => s.playing ? 1 : 0).join(""); if (v !== __runs[__runs.length - 1]) __runs.push(v); }, 4); });
		await send(i, { op: "play" }); const on = await both(true); await wait(1200);
		const runs = await p.evaluate(() => { clearInterval(__watch); return __runs; });
		ck(`play on the ${i ? "MM" : "MD"} ${gap} ms after a Monomachine edit: one start`, e.ok && on && runs.filter(v => v === "00").length <= 1 && runs.filter(v => /1/.test(v) && v !== "11").length <= 1 && runs[runs.length - 1] === "11", runs);
		await send(i, { op: "stop" }); await both(false); await wait(600);
	}
	await front(0);

	/* a first visit that opens on the Monomachine: the tempo is the Machinedrum's content's there too */
	{
		const c2 = await b.newContext({ viewport: { width: 1440, height: 860 } }), q = await c2.newPage(), want = (await st()).bpm;
		await q.goto(url + "#mm"); await q.waitForTimeout(11000);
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
		const ok = await pat(to, 25000); await until(() => __c.length === 2, 1500);	/* a machine can name it a moment before its first step */
		const at = await p.evaluate(() => { clearInterval(__t); return __c; });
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
	F[0].evaluate(() => goPattern(1)); let q = ""; for (let i = 0; i < 40 && !(q = await dialog(0)); i++) await wait(100);
	ck("a kit changed on the machine behind is asked about in front", /Monomachine/.test(q) && (await st()).sides.every(s => s.pat === 0), q.replace(/\s+/g, " ")); await p.screenshot({ path: D + "pair-ask.png" });
	await F[0].click('#dlg button:has-text("Save them")'); ck("save, then change: both change", await pat(1, 5000));
	await send(0, { op: "select", p: 0 }); await pat(0); await wait(800);
	const level = i => F[i].evaluate(i => i ? trk(0).level ?? trk(0).lev : V.tracks[0].level, i);
	ck("  the changed kit is the saved one", (await level(1)) === 33, await level(1));
	/* the machine in front has the changed kit: its answer brings the change of pattern at once */
	for (const i of [0, 1]) { await front(i); await send(i, { op: "level", k: 0, t: 0, v: 41 + i }); await wait(1000); F[i].evaluate(() => goPattern(1)); await F[i].click('#dlg button:has-text("Save them")'); await pat(1, 5000); await wait(500); await send(0, { op: "select", p: 0 }); await pat(0); await wait(1200); ck(`  and the ${i ? "MM" : "MD"}'s, while it is in front`, (await level(i)) === 41 + i, await level(i)); }
	/* both changed, the answer in front: neither may be written over */
	for (const i of [0, 1]) {
		await front(i); for (const x of [0, 1]) await send(x, { op: "level", k: 0, t: 0, v: 51 + 2 * i + x }); await wait(1000);
		F[i].evaluate(() => goPattern(1)); await F[i].click('#dlg button:has-text("Save them")'); await pat(1, 5000); await wait(500); await send(0, { op: "select", p: 0 }); await pat(0); await wait(1200);
		const got = [await level(0), await level(1)]; ck(`  both changed, the ${i ? "MM" : "MD"} in front: both are saved`, got.join() === [51 + 2 * i, 52 + 2 * i].join(), got);
	}
	await front(0);
	ck("no question once it is saved", !(await dialog(0)) && (await st()).sides[1].pat === 0);

	/* New beat and Duplicate: the same free pattern on both, each with a kit of its own, one Undo for both */
	const made = i => F[i].evaluate(i => i ? { kit: S.kit, name: kDisp(S.kit), undo: HOST.history().undo } : { kit: currentKitSlot(), name: kDisp(currentKitSlot()), undo: V.undoCount }, i);
	await still();
	for (const [i, copy] of [[0, false], [1, true]]) {
		await front(i); const from = (await st()).sides.map(s => s.pat), before = [await made(0), await made(1)];
		if (copy) { await p.keyboard.press("Space"); await both(true); }
		await F[i].evaluate(copy => { copy ? Beat.duplicate() : Beat.newBeat(); }, copy);
		const there = await until(from => { const s = Pair.state.sides; return s[0].pat !== from && s[0].pat === s[1].pat; }, 20000, from[0]); await still(); await wait(600);
		const now = [await made(0), await made(1)], pat5 = (await st()).sides[0].pat, tag = "ABCDEFGH"[pat5 >> 4] + String((pat5 & 15) + 1).padStart(2, "0");
		ck(`${copy ? "Duplicate, playing, from the MM" : "New beat from the MD"}: both take ${tag}, with own kits`, there && now.every((x, n) => x.kit !== before[n].kit && x.name.startsWith(tag)), [from, now]);
		await F[i].evaluate(i => { i ? undo() : undoLast(); }, i);
		const back = await until(from => Pair.state.sides.every((s, n) => s.pat === from[n]), 8000, from); await still(); await wait(600);
		const then = [await made(0), await made(1)]; ck("  one Undo: both are back, and the copies are gone", back && then.every((x, n) => x.kit === before[n].kit && x.undo === before[n].undo), [before, then]);
		if (copy) { await both(true); await wait(400); await p.keyboard.press("Space"); ck("  it plays on after the Undo, and stops", await both(false)); }
	}
	/* a sound set for the new beat: the same one on both, taken back on both */
	await front(0); const plain = [await made(0), await made(1)], names = async () => { const l = [await made(0), await made(1)].map(x => x.name); return l.join("|"); };
	await F[0].evaluate(() => { Shelf.beat(false); }); await until(() => Pair.state.sides.every(s => s.pat === 4), 15000); await still(); await wait(600);
	const tips = await Promise.all(F.map(f => f.evaluate(() => { const b = document.querySelector('[data-shset][data-shsound="1"]'); return b ? b.title || b.getAttribute("data-tip") || "" : ""; })));
	ck("a set names the kits of both", / \+ /.test(tips[0]), tips);
	for (const f of F) await f.evaluate(() => { window.tried = []; const send = Bridge.send; Bridge.send = function (m, ...a) { if (/^note/.test(m.op)) tried.push([m.op, Date.now()]); return send.call(this, m, ...a); }; });
	const copies = await names(); await F[0].click('[data-shset][data-shsound="1"]'); await still(); await wait(600);
	const fm = await names(); await wait(2400);
	const tried = await Promise.all(F.map(f => f.evaluate(() => tried.splice(0)))), ons = tried.map(l => l.filter(x => x[0] === "noteOn"));
	ck("  it is heard at once, on both together", ons[0].length === 9 && ons[1].length === 5 && tried.every(l => l.length === 2 * l.filter(x => x[0] === "noteOn").length) && Math.abs(ons[0][0][1] - ons[1][0][1]) < 40, [ons.map(l => l.length), ons[0][0]?.[1] - ons[1][0]?.[1]]);
	await F[0].click('[data-shsound="empty"]'); await still(); await wait(600); const none = await names();
	ck("a sound set for a new beat: the same one on both", fm === "A05 FM|A05 FM" && none === "A05|A05", [copies, fm, none]);
	const undid = []; for (let i = 0; i < 3; i++) { await F[0].evaluate(() => { undoLast(); }); await wait(300); await still(); await wait(1200); undid.push(await names()); }
	const were = [await made(0), await made(1)]; ck("  three Undos: the set, the copies, no beat", undid[0] === fm && undid[1] === copies && were.every((x, n) => x.kit === plain[n].kit && x.name === plain[n].name && x.undo === plain[n].undo), [undid, were]);
	await F[0].evaluate(() => Shelf.close()); await wait(300);
	/* other sounds chosen: the first Undo takes them back, the next one the beat, on both */
	await front(0); const first = [await made(0), await made(1)];
	await F[0].evaluate(() => { Beat.newBeat(); }); await until(() => Pair.state.sides.every(s => s.pat === 4), 15000); await still(); await F[0].evaluate(() => Beat.sounds(null)); await still(); await wait(600);
	let undos = 0; while (undos < 5 && (await made(0)).undo > first[0].undo) { undos++; await F[0].evaluate(() => { undoLast(); }); await wait(300); await still(); await wait(1200); }
	const again = [await made(0), await made(1)]; ck("sounds chosen, then Undo: the sounds first, then the beat on both", undos === 2 && again.every((x, n) => x.kit === first[n].kit && x.undo === first[n].undo) && (await st()).sides.every(s => s.pat === 0), [undos, first, again]);
	/* two beats, two Undos: each takes its own beat back on both */
	{
		await front(0); const zero = [await made(0), await made(1)], pats = () => p.evaluate(() => Pair.state.sides.map(s => s.pat).join()), seen = [await pats()];
		for (const n of [0, 1]) { await F[0].evaluate(() => { Beat.newBeat(); }); await until(x => { const l = Pair.state.sides; return l[0].pat !== x && l[0].pat === l[1].pat; }, 15000, (await st()).sides[0].pat); await still(); await wait(700); seen.push(await pats()); }
		for (const n of [0, 1]) { await F[0].evaluate(() => { undoLast(); }); await wait(300); await still(); await wait(1200); seen.push(await pats()); }
		const l = [await made(0), await made(1)]; ck("New beat twice, Undo twice: back step by step on both", seen[0] === seen[4] && seen[1] === seen[3] && seen[1] !== seen[2] && l.every((x, n) => x.kit === zero[n].kit && x.name === zero[n].name && x.undo === zero[n].undo), [seen, zero, l]);
	}
	/* the rest of the journey review: what Undo says, a beat silent on one machine keeps its kit there, a kit saved into a free place, an empty place's menu */
	{
		await front(0); const said = i => F[i].evaluate(() => (document.querySelector("#toast") || {}).textContent || ""), tip = (i, id) => F[i].evaluate(id => { const e = document.querySelector(id); return e.title || e.getAttribute("data-tip") || ""; }, id);
		const zero = [await made(0), await made(1)];
		const beat = async () => { const was = (await st()).sides[0].pat; await F[0].evaluate(() => { Shelf.beat(false); }); await until(x => { const l = Pair.state.sides; return l[0].pat !== x && l[0].pat === l[1].pat; }, 15000, was); await still(); await wait(900); return (await st()).sides[0].pat; };
		const kitOf = (i, q) => F[i].evaluate(([i, q]) => i ? S.patKit[q] : Docs.patterns[q].kit, [i, q]);
		const p1 = await beat(); ck("the Undo key names the new beat", /^Undo: new beat A05/.test(await tip(0, "#undo")) && /^Undo: new beat A05/.test(await tip(1, "#undo")), await tip(0, "#undo"));
		await F[0].click('[data-shsound="empty"]'); await still(); await wait(700);
		await send(0, { op: "machine", k: await kitOf(0, p1), t: 0, machine: 16 }); await send(0, { op: "trig", p: p1, t: 4, s: 0, on: true }); await wait(500);
		const t1 = await tip(0, "#undo"); await F[0].evaluate(() => { undoLast(); }); await wait(500); const t2 = await said(0), t3 = await tip(0, "#redo");
		await F[0].evaluate(() => { cmd("redo"); }); await wait(500);
		ck("Undo and Redo say the step, before and after", /^Undo: trig, track 5 step 1 /.test(t1) && t2 === "Undone: trig, track 5 step 1" && /^Redo: trig, track 5 step 1 /.test(t3) && await said(0) === "Done again: trig, track 5 step 1", [t1, t2, t3, await said(0)]);
		const kits = [await kitOf(0, p1), await kitOf(1, p1)], p2 = await beat(), next = [await kitOf(0, p2), await kitOf(1, p2)], asks = await Promise.all(F.map(f => f.evaluate(() => !!document.querySelector("#dlg:not([hidden])"))));
		ck("a beat with drums only keeps its Monomachine kit, and New beat asks nothing", !asks.some(Boolean) && kits[1] !== next[1] && kits[0] !== next[0], [p1, kits, p2, next, asks]);
		await F[0].evaluate(() => { undoLast(); }); await wait(300); await still(); await wait(1200);
		/* back to the first pattern with everything as it was */
		for (let n = 0; n < 12 && (await made(0)).undo > zero[0].undo; n++) { await F[0].evaluate(() => { undoLast(); }); await wait(300); await still(); await wait(900); }
		const l = [await made(0), await made(1)]; ck("  all of it goes back, step by step", l.every((x, n) => x.kit === zero[n].kit && x.undo === zero[n].undo), [zero, l]);
		/* Save the current kit here */
		for (const i of [0, 1]) {
			await front(i); const k0 = (await made(i)).kit, level = () => F[i].evaluate(i => i ? mmAdapterLevel() : V.tracks[2].level, i).catch(() => null);
			await F[i].evaluate(i => { window.mmAdapterLevel = () => S.tracks[2].level ?? S.tracks[2].lev; i || 0; }, i);
			await send(i, { op: "level", k: k0, t: 2, v: 31 }); await wait(700); const u0 = (await made(i)).undo, mark = () => F[i].evaluate(i => i ? JSON.stringify(HOST.working().levels) : JSON.stringify(workingKitOf(Docs).doc.tracks.map(t => t.level)), i), was = await mark();
			const free = await F[i].evaluate(i => { for (let k = 0; k < 64; k++) if (i ? S.kits[k].empty : kitEmpty(k)) return k; }, i);
			await F[i].evaluate(k => kitSaveAs(k), free); await still(); await wait(1500);
			const a = await made(i), b1 = await mark(), link = await F[i].evaluate(i => i ? S.patKit[S.pat] : Docs.patterns[V.pat].kit, i);
			ck(`${i ? "MM" : "MD"}: Save the current kit here: one step, and it plays on`, a.kit === free && a.undo === u0 + 1 && b1 === was && link === free, [k0, free, a, u0, b1 === was]);
			await F[i].evaluate(i => { i ? undo() : undoLast(); }, i); await wait(600); await still(); await wait(1500);
			const c1 = await made(i), empty = await F[i].evaluate(([i, k]) => i ? S.kits[k].empty : kitEmpty(k), [i, free]), b2 = await mark(), red = await said(i);
			ck("  Undo: the place is empty again, the pattern has its old kit with its change", c1.kit === k0 && empty && b2 === was, [c1, empty, b2 === was, red]);
			await F[i].evaluate(i => { i ? undo() : undoLast(); }, i); await wait(1200); const d1 = await made(i), b3 = await mark();
			ck("  and then the change before", d1.undo === u0 - 1 && b3 !== was && await said(i) === "Undone: level, track 3", [d1, u0, b3, await said(i)]);
			/* an empty place's click */
			await F[i].evaluate(() => { if (Shelf.open !== "kit") Shelf.press("kit"); }); await wait(300); const bank = Math.floor(free / 16);
			await F[i].click(`[data-shbank="kit:${bank}"]`); await F[i].click(`[data-shpad="kit:${free % 16}"]`); await wait(400);
			const menu = await F[i].evaluate(() => [...document.querySelectorAll('[role="menuitem"]')].filter(x => x.offsetParent).map(x => x.textContent.trim())), e1 = await made(i);
			ck("  a click on an empty kit place asks what to do", e1.kit === k0 && menu.some(x => /Save the current kit here/.test(x)) && menu.some(x => /^Load/.test(x)), menu);
			if (!i) await p.screenshot({ path: D + "pair-empty-place.png" });
			await F[i].press("body", "Escape"); await F[i].evaluate(() => { DeskMenu.close?.(); Shelf.close(); }); await wait(200);
		}
		/* full names */
		await front(0); await F[0].evaluate(() => document.querySelector('#tabs [data-ws="sound"]').click()); await front(1); await F[1].evaluate(() => document.querySelector('#tabs [data-ws="sound"]').click()); await wait(500);
		const n0 = await F[0].evaluate(() => (e => e.title || e.getAttribute("data-tip"))(document.querySelector('.pc[data-g="fx"][data-n="FLTF"]'))), n1 = await F[1].evaluate(() => (e => e.title || e.getAttribute("data-tip"))(document.querySelector('.pc[data-g="FLT"][data-n="0"]')));
		ck("a value's tooltip begins with its full name", /^Filter frequency/.test(n0) && /^Filter base/.test(n1), [n0, n1]);
		for (const i of [1, 0]) { await front(i); await F[i].evaluate(() => document.querySelector('#tabs [data-ws="seq"]').click()); }
		/* CLASSIC: why there are no sounds to choose, and the way out */
		await send(0, { op: "extended", on: false }); await wait(800); const p3 = await beat();
		const why = await F[0].evaluate(() => { const e = document.querySelector("#shclassic"); return !e.hidden && !!e.offsetParent && document.querySelector("#shsounds .shpads").offsetParent === null && e.textContent; }); await p.screenshot({ path: D + "pair-classic.png" });
		await F[0].click("[data-shextend]"); await wait(2500); await still(); await wait(2500);
		const ext = await F[0].evaluate(() => [V.mode, !!Beat.fresh(), V.pat, document.querySelector("#shclassic").hidden]); ck("CLASSIC: New beat says why it has no sounds; Extended gives the beat its kit", /^Classic mode/.test(why) && ext.join() === `EXTENDED,true,${p3},true`, [p3, why, ext, await st()]);
		for (let n = 0; n < 6 && (await st()).sides[0].pat; n++) { await F[0].evaluate(() => { undoLast(); }); await wait(300); await still(); await wait(1200); }
		await F[0].evaluate(() => Shelf.close());
	}
	/* Export as WAV: from the File menu, while the beat plays; one file, one for each machine, given up, the song */
	{
		await front(0); await still(); const zero = [await made(0), await made(1)].map(x => x.undo);
		const sheet = async (i, ...sets) => { await front(i); await F[i].click("#filekey"); await F[i].click('#deskmenu button:has-text("Export as WAV")'); await F[i].waitForSelector("#wavpop:not([hidden])", { timeout: 3000 }); for (const s of sets) await F[i].click(`#wavpop [data-wavset="${s}"]`); return F[i].evaluate(() => ({ on: [...document.querySelectorAll("#wavpop [aria-pressed=true]")].map(b => b.dataset.wavset).join(), name: document.querySelector("#wavpop .wavfoot>span").textContent })); };
		const heard = d => d.createReadStream().then(async s => { const c = []; for await (const x of s) c.push(x); const b = Buffer.concat(c); return { name: d.suggestedFilename(), size: (b.length - 44) / 6, ...await p.evaluate(async t => { const a = await new OfflineAudioContext(2, 1, 44100).decodeAudioData(Uint8Array.from(atob(t), c => c.charCodeAt(0)).buffer), l = a.getChannelData(0); let peak = 0; for (const v of l) peak = Math.max(peak, Math.abs(v)); return { n: a.length, ch: a.numberOfChannels, rate: a.sampleRate, peak }; }, b.toString("base64")) }; });
		const go = async (i, count) => { const l = [], take = d => l.push(d); p.on("download", take); await F[i].click('#wavpop [data-wavgo="make"]'); for (let n = 0; n < 1200 && l.length < count; n++) await wait(50); p.off("download", take); await F[i].waitForSelector("#wavpop", { state: "hidden", timeout: 5000 }); return Promise.all(l.map(heard)); };
		await F[0].evaluate(() => { cmd("play"); }); await until(() => Pair.state.sides.every(s => s.playing), 8000);
		const first = await sheet(0);
		ck("the sheet: this pattern, 4 times, both in one, a loop", first.on === "what:pattern,times:4,apart:0,end:loop" && /^A\d\d \d+ BPM\.wav$/.test(first.name), first);
		const t = Date.now(), [one] = await go(0, 1), took = Date.now() - t, bpm = +one.name.split(" ")[1], step = 44100 * 15 / bpm;
		ck("one file that a player reads, whole steps long, with sound, none over the top", one.name === first.name && one.n === one.size && one.ch === 2 && one.rate === 44100 && Math.abs(one.n / step / 64 - Math.round(one.n / step / 64)) < 1e-3 && one.peak > .02 && one.peak < 1, { ...one, took });
		ck("the beat plays on, nothing to undo is new", (await st()).sides.every(s => s.playing) && [await made(0), await made(1)].every((x, i) => x.undo === zero[i]), [zero, (await st()).sides.map(s => s.playing)]);
		const last = await sheet(1, "times:1", "apart:1", "end:ring");
		const two = await go(1, 2); ck("each machine alone, with the last sounds", two.map(f => f.name.slice(-7)).sort().join() === " MD.wav, MM.wav" && two.every(f => f.n >= one.n / 4), two);
		ck("the last choice is there again, on the other tab too", (await sheet(0)).on === "what:pattern,times:1,apart:1,end:ring", last);
		await F[0].click('#wavpop [data-wavset="times:8"]'); let files = 0; const more = () => files++; p.on("download", more);
		await F[0].click('#wavpop [data-wavgo="make"]'); await F[0].waitForSelector("#wavpop .wavbar", { timeout: 3000 }); await F[0].click('#wavpop .wavfoot [data-wavgo="close"]'); await wait(2500); p.off("download", more);
		ck("Cancel: closed, no file", !files && await F[0].evaluate(() => document.querySelector("#wavpop").hidden), files);
		await F[0].evaluate(() => { cmd("stop"); }); await still();
		const empty = await sheet(0, "what:song"); ck("the song's own end", /what:song,apart:1,end:ring/.test(empty.on) && /^Song \d\d MD \/ MM\.wav$/.test(empty.name), empty); await p.keyboard.press("Escape"); await wait(200);
		ck("Esc closes it", await F[0].evaluate(() => document.querySelector("#wavpop").hidden));
	}
	/* the review's walk: Redo of a saved kit links it again, the shelf marks what sounds after Undo, names under LOCK PARAMETER, a note's Undo */
	{
		await still(); const said = i => F[i].evaluate(() => (document.querySelector("#toast") || {}).textContent || "");
		const link = i => F[i].evaluate(i => i ? [S.patKit[S.pat], S.kit].join() : [Docs.patterns[machineState().pattern.current].kit, machineState().kit.current].join(), i);
		for (const i of [0, 1]) {
			await front(i); const was = await link(i), l = []; await F[i].evaluate(() => Beat.saveAs(16)); await wait(2000); l.push(await link(i));
			for (let n = 0; n < 2; n++) { await F[i].click("#undo"); await wait(2000); l.push(await link(i)); await F[i].click("#redo"); await wait(2000); l.push(await link(i)); }
			const t = await said(i); await F[i].click("#undo"); await wait(2000);
			ck("Save here, Undo, Redo, twice: the pattern plays the saved kit again", l.join(" ") === `16,16 ${was} 16,16 ${was} 16,16` && t === "Done again: kit saved as K17" && await link(i) === was, [was, l, t]);
		}
		await front(0); const marks = () => Promise.all(F.map(f => f.evaluate(() => { Shelf.draw?.(); return [...document.querySelectorAll('.shsound[aria-pressed=true]')].map(b => b.dataset.shsound).join(); })));
		const p0 = (await st()).sides[0].pat; await F[0].evaluate(() => { Shelf.beat(false); }); await until(x => { const l = Pair.state.sides; return l[0].pat !== x && l[0].pat === l[1].pat; }, 15000, p0); await still(); await wait(900);
		const m = [await marks()]; for (const s of ["1", "empty"]) { await F[0].click(`[data-shsound="${s}"]`); await wait(300); await still(); await wait(1300); m.push(await marks()); }
		for (let n = 0; n < 2; n++) { await F[0].click("#undo"); await wait(1300); m.push(await marks()); }
		await F[0].click("#redo"); await wait(1300); m.push(await marks());
		ck("the shelf marks the sounds that Undo and Redo bring back", m.map(x => x[0]).join() === "same,1,empty,1,same,1", m);
		await F[0].click("#undo"); await wait(1000); await F[0].click("#undo"); await wait(2500); await still(); ck("  and the beat goes with the next Undo", (await st()).sides.every(s => s.pat === p0), (await st()).sides.map(s => s.pat));
		const names = await Promise.all(F.map(f => f.evaluate(() => [...document.querySelectorAll("button.pk[data-lane]")].slice(0, 3).map(b => b.title))));
		ck("full names under LOCK PARAMETER", names.flat().length === 6 && names.flat().every(t => /^[A-Z][a-z][^:]*: (no locks yet|\d+ locked)/.test(t)), names);
		await front(1); const c = await F[1].locator("#seq canvas.roll").boundingBox(); await p.mouse.click(c.x + c.width * .3, c.y + c.height * .45); await wait(900);
		const u = await F[1].evaluate(() => document.querySelector("#undo").title); await F[1].click("#undo"); await wait(900); ck("a note in the roll by its own word", /^Undo: note, track 1 step \d+ /.test(u) && /^Undone: note, track 1 step \d+$/.test(await said(1)), [u, await said(1)]);
	}
	/* in SONG mode: PATTERN mode first, on both */
	await front(0); for (const i of [0, 1]) await send(i, { op: "seqMode", song: true }); await until(() => Pair.state.sides.every(s => s.song), 4000);
	await F[0].evaluate(() => { document.querySelector('#tabs [data-ws="song"]').click(); Shelf.beat(false); }); const fromSong = await until(() => Pair.state.sides.every(s => !s.song && s.pat === 4), 15000); await still(); await wait(600);
	ck("New beat in SONG mode: PATTERN mode and the new beat, on both", fromSong && (await made(1)).name.startsWith("A05"), await st());
	ck("  from the Song page to its steps", await F[0].evaluate(() => document.querySelector('#tabs [data-ws="seq"]').getAttribute("aria-selected") === "true")); await F[0].evaluate(() => Shelf.close());
	await F[0].evaluate(() => { undoLast(); }); await until(() => Pair.state.sides.every(s => s.pat === 0), 8000); await still(); await wait(600);
	/* CLASSIC: a pattern brings no kit, so nothing is asked */
	const extended = on => send(0, { op: "extended", on });
	const set = await extended(false); await until(() => Pair.state.sides[0].up, 4000); await wait(800);
	await send(0, { op: "level", k: 0, t: 0, v: 47 }); await wait(1000); await F[0].evaluate(() => { goPattern(1); });
	ck("CLASSIC: a pattern brings no kit, nothing is asked", set.ok && await pat(1, 5000) && !(await dialog(0)) && (await level(0)) === 47, [set.errors, await level(0)]);
	await send(0, { op: "select", p: 0 }); await pat(0); await extended(true); await wait(600); await send(0, { op: "saveKit" }); await wait(600);
	ck("the File key is there on both", (await Promise.all(F.map(f => f.evaluate(() => Files.on && !!document.getElementById("filekey"))))).every(Boolean));
	/* song mode and sync off: each on its own */
	const sync = on => p.evaluate(on => Pair.setSync(on), on);
	await sync(false); await send(1, { op: "seqMode", song: true }); await until(() => Pair.state.sides[1].song, 4000); await sync(true);
	await send(0, { op: "select", p: 2 }); await wait(700); ck("one in song mode: a pattern changes on its own", (await st()).sides[0].pat === 2 && (await st()).sides[1].pat !== 2);
	await send(1, { op: "seqMode", song: false }); await until(() => !Pair.state.sides[1].song, 4000);
	/* the mute pads hold both machines, in both editors */
	const muted = () => Promise.all(F.map(f => f.evaluate(() => MutePads.face.tracks().flatMap((t, i) => t.muted ? [i + 1] : []).join())));
	const lit = i => F[i].evaluate(() => [...document.querySelectorAll("[data-mtpad].mt")].map(x => x.dataset.mtpad).join());
	await front(0); await F[0].click("#mutekey"); await F[0].click('[data-mtpad="0:1"]'); await F[0].click('[data-mtpad="1:0"]'); await wait(400);
	ck("mute pads: the MD's page mutes tracks of both", (await muted()).join("|") === "2|1", await muted());
	await front(1); await F[1].evaluate(() => { if (document.querySelector("#shmutes").hidden) document.querySelector("#mutekey").click(); }); await wait(400);
	ck("  the MM's page shows the same pads", await lit(1) === "0:1,1:0", await lit(1));
	const hold = await (await F[1].$('[data-mtpad="1:2"]')).boundingBox(); await p.mouse.move(hold.x + 8, hold.y + 8); await p.mouse.down(); await wait(800);
	const heard = await Promise.all(F.map(f => f.evaluate(() => { const l = MutePads.face.tracks(), any = l.some(t => t.solo); return MutePads.face.quiet() ? "" : l.flatMap((t, i) => (any ? t.solo : !t.muted) ? [i + 1] : []).join(); }))); const kept = (await muted()).join("|"); await p.mouse.up(); await wait(500);
	ck("  a held pad plays its track alone, over both", heard.join("|") === "|3" && kept === "2|1" && !(await Promise.all(F.map(f => f.evaluate(() => MutePads.face.quiet() || MutePads.face.tracks().some(t => t.solo))))).some(Boolean) && (await muted()).join("|") === "2|1", [heard, await muted()]);
	await F[1].click("[data-mton]"); await wait(400); ck("  All on: both", (await muted()).join("|") === "|", await muted());
	await F[1].click('[data-mtwhen="bar"]'); await wait(100); const when = () => F[0].evaluate(() => document.querySelector('[data-mtwhen="bar"]').getAttribute("aria-pressed")); ck("  On the bar: one choice for both", await when() === "true", await when());
	await p.keyboard.press("Space"); await both(true); await wait(900); await F[1].click('[data-mtpad="0:0"]'); await F[1].click('[data-mtpad="1:1"]');
	const held0 = await muted(), at = [0, 0]; for (let i = 0; i < 600 && !at.every(Boolean); i++) { (await muted()).forEach((x, k) => { if (x && !at[k]) at[k] = Date.now(); }); await wait(20); }
	ck("  On the bar: they wait, then both at once", held0.join("") === "" && at.every(Boolean) && Math.abs(at[0] - at[1]) < 100, [held0, at[0] - at[1]]);
	await F[1].click("[data-mton]"); await wait(100); await F[1].click('[data-mtpad="0:0"]'); await F[1].click('[data-mtwhen="once"]'); await wait(700);
	ck("  At once while one waits: it goes, and the choice stays", (await muted())[0] === "1" && (await Promise.all(F.map(f => f.evaluate(() => document.querySelector('[data-mtwhen="once"]').getAttribute("aria-pressed"))))).join() === "true,true", await muted());
	await p.keyboard.press("Space"); await both(false); await F[1].click("[data-mton]"); await F[1].click("#mutekey"); await front(0); await wait(300);
	ck("  closed on one, closed on both", !(await F[0].evaluate(() => Shelf.open === "mutes"))); await F[0].click("#mutekey"); await front(1); await wait(200); ck("  open on one, open on both", await F[1].evaluate(() => Shelf.open === "mutes")); await F[1].click("#mutekey"); await front(0); await wait(300);
	/* one song for both: song 6, empty on both, gets the same rows; the Monomachine's A02 is four times as long */
	const S = 5, mdRow = (pattern, more) => ({ kind: "pattern", pattern, repeats: 0, start: 0, end: 16, tempo: null, mutes: [], ...more });
	const mmRow = (pattern, more) => ({ kind: "pattern", pattern, target: 0, repeats: 0, mutes: 0, midiMutes: 0, offset: 0, length: 16, transpose: 0, trackTranspose: Array(6).fill(0), midiTranspose: Array(6).fill(0), tempo: null, x3: 0, x21: 0, ...more });
	const rows = n => p.evaluate(n => Pair.rows(n).map(l => l && l.map(r => r.kind === "pattern" ? [r.pattern, r.repeats, r.length || r.end, r.tempo, Array.isArray(r.mutes) ? r.mutes.length : r.mutes].join(" ") : r.kind + " " + r.target).join(", ")), n);
	const has = async (n, md, mm = md) => { let l; for (let i = 0; i < 30; i++) { l = await rows(n); if (l[0] === md && l[1] === mm) return [true, l]; await wait(100); } return [false, l]; };
	const row = async (n, i, m, md, mm) => { const r = await send(i, m), [ok, l] = await has(m.s ?? S, md, mm); ck("one song: " + n, r.ok && ok, [r.errors, l]); };
	for (const q of [0, 1]) { await send(0, { op: "length", p: q, v: 16 }); await send(1, { op: "length", p: q, v: q ? 64 : 16 }); } await wait(1200);
	await row("a row added on the MD goes into both", 0, { op: "rowInsert", s: S, i: 0, row: mdRow(0) }, "0 0 16  0");
	await row("a longer pattern on the MM: the MD's plays four times", 1, { op: "rowInsert", s: S, i: 1, row: mmRow(1, { length: 64 }) }, "0 0 16  0, 1 3 16  0", "0 0 16  0, 1 0 64  0");
	await row("repeats and tempo in both", 0, { op: "rowSet", s: S, i: 0, row: mdRow(0, { repeats: 1, tempo: 100 }) }, "0 1 16 100 0, 1 3 16  0", "0 1 16 100 0, 1 0 64  0");
	await row("mutes stay the machine's own", 0, { op: "rowSet", s: S, i: 0, row: mdRow(0, { repeats: 1, tempo: 100, mutes: [2] }) }, "0 1 16 100 1, 1 3 16  0", "0 1 16 100 0, 1 0 64  0");
	await row("  one Undo for them", 0, { op: "undo" }, "0 1 16 100 0, 1 3 16  0", "0 1 16 100 0, 1 0 64  0");
	await row("moved in both", 1, { op: "rowMove", s: S, from: 0, to: 1 }, "1 3 16  0, 0 1 16 100 0", "1 0 64  0, 0 1 16 100 0");
	await row("  Undo on the other one takes both back", 0, { op: "undo" }, "0 1 16 100 0, 1 3 16  0", "0 1 16 100 0, 1 0 64  0");
	await row("  and Redo", 1, { op: "redo" }, "1 3 16  0, 0 1 16 100 0", "1 0 64  0, 0 1 16 100 0");
	await row("  Undo once more", 1, { op: "undo" }, "0 1 16 100 0, 1 3 16  0", "0 1 16 100 0, 1 0 64  0");
	/* lengths that don't meet: 32 against 48 steps end together after three and two */
	const T = 6; await send(0, { op: "totalLength", p: 2, v: 32 }); await wait(400); await send(0, { op: "length", p: 2, v: 32 }); await send(1, { op: "length", p: 2, v: 48 }); await wait(1200);
	const odd = more => ({ s: T, i: 0, row: mdRow(2, { end: 32, ...more }) });
	await row("32 and 48 steps end together", 0, { op: "rowInsert", ...odd() }, "2 2 32  0", "2 1 48  0");
	await row("  once more", 0, { op: "rowSet", ...odd({ repeats: 3 }) }, "2 5 32  0", "2 3 48  0");
	await row("  once less", 0, { op: "rowSet", ...odd({ repeats: 4 }) }, "2 2 32  0", "2 1 48  0");
	await row("  a part: the same one of both", 0, { op: "rowSet", ...odd({ repeats: 2, end: 16 }) }, "2 2 16  0", "2 2 16  0");
	for (const i of [0, 1]) await send(i, { op: "songClear", s: T, force: true });
	/* played: loaded, song mode and rows on both */
	await send(0, { op: "selectSong", s: S }); await wait(1500); await send(1, { op: "seqMode", song: true });
	ck("one song: song mode on both", await until(() => Pair.state.sides.every(s => s.song), 5000)); await wait(2500);
	const listen = async (i, m) => { await send(i, m); await both(true); const seen = []; for (let n = 0; n < 320; n++) { const x = (await st()).sides; if (!x.some(y => y.playing)) break; const k = x.map(y => y.pat).join(); if (seen[seen.length - 1] !== k) seen.push(k); await wait(60); } return seen; };
	const played1 = await listen(0, { op: "play" }); ck("  its rows play on both, and both end", played1.filter(x => x === "0,0" || x === "1,1").join(" ").endsWith("0,0 1,1") && (await st()).sides.every(x => !x.playing), played1);
	await send(0, { op: "stop" }); await both(false); await wait(500);
	await send(0, { op: "playFrom", i: 1 }); await wait(700); await both(true);
	ck("  from row 2 on both", (await st()).sides.every(x => x.pat === 1), (await st()).sides); await send(0, { op: "stop" }); await both(false);
	await send(1, { op: "seqMode", song: false }); ck("  pattern mode on both", await until(() => Pair.state.sides.every(s => !s.song), 5000));
	const far = await send(0, { op: "selectSong", s: 26 }); await wait(700);
	ck("song 27 is the MD's: its answer says so, and the MM stays", far.ok && /^Song 27.*Monomachine has songs 1 to 24 and stays on 06$/.test(far.note), [far.errors, far.note]);
	await send(0, { op: "selectSong", s: S }); await wait(900);
	/* songs that differ are edited alone */
	await sync(false); await send(1, { op: "rowDelete", s: S, i: 1 }); await sync(true); await wait(300);
	await row("two that differ stay as they are", 0, { op: "rowInsert", s: S, i: 2, row: mdRow(4) }, "0 1 16 100 0, 1 3 16  0, 4 0 16  0", "0 1 16 100 0");
	await sync(false); for (const i of [0, 1]) await send(i, { op: "songClear", s: S, force: true }); await send(0, { op: "selectSong", s: 0 }); await send(1, { op: "loadSong", s: 0 }); await wait(1500); for (const i of [0, 1]) await send(i, { op: "tempo", bpm: 160 }); await wait(500); await sync(true); await send(0, { op: "select", p: 0, force: true }); await pat(0); await wait(600);
	const alone = await send(0, { op: "chain", patterns: [0, 1] }); await wait(500);
	await p.keyboard.press("Space"); await both(true); await wait(400); let own = false; for (let i = 0; i < 40 && !own; i++) { await wait(100); const x = (await st()).sides; own = x[0].pat === 1 && x[1].pat !== 1; } ck("a chain of unequal lengths stays on its machine", own, [(await st()).sides.map(s => s.pat), alone]); await p.keyboard.press("Space"); await both(false); await send(0, { op: "chainClear" }); await wait(300);
	/* of equal lengths, from stop, and played again while it plays: both follow it (a stop before the start would end the Monomachine's) */
	for (const i of [0, 1]) for (const p of [0, 1, 4, 5]) await send(i, { op: "length", p, v: 16 });
	await wait(1500);
	await send(0, { op: "select", p: 0 }); await pat(0); await wait(1200);
	/* a chain brings the kits of its patterns: the same question */
	await front(0); for (const x of [0, 1]) await send(x, { op: "level", k: 0, t: 0, v: 61 + x }); await wait(1000);
	F[0].evaluate(() => cmd("chain", { patterns: [1, 0] })); await F[0].waitForSelector("#dlg .dlgbox"); const asks = await F[0].innerText("#dlg"); ck("a chain asks about changed kits", /chain brings other ones[^]*Machinedrum[^]*Monomachine/.test(asks), asks.replace(/\s+/g, " "));
	await F[0].click('#dlg button:has-text("Save them, then chain")'); await wait(1500); await p.keyboard.press("Space"); await both(true); const chained = await pat(1, 9000); await p.keyboard.press("Space"); await both(false); await send(0, { op: "chainClear" }); await wait(500); await send(0, { op: "select", p: 0 }); await pat(0); await wait(1200);
	let kitsNow = []; for (let i = 0; i < 25 && kitsNow.join() !== "61,62"; i++) { await wait(200); kitsNow = [await level(0), await level(1)]; }	/* the kit's document comes a moment after the pattern */
	ck("  both are saved, and the chain plays", chained && kitsNow.join() === "61,62", [chained, kitsNow]);
	/* and a song that starts brings the kits of its rows */
	for (const i of [0, 1]) {
		await send(i, { op: "rowInsert", s: 0, i: 0, row: i ? { kind: "pattern", pattern: 1, target: 0, repeats: 0, mutes: 0, midiMutes: 0, offset: 0, length: 16, transpose: 0, trackTranspose: Array(6).fill(0), midiTranspose: Array(6).fill(0), tempo: null, x3: 0, x21: 0 }
			: { kind: "pattern", pattern: 1, repeats: 0, start: 0, end: 16, tempo: null, mutes: [] } });
		await send(i, { op: "seqMode", song: true }); await send(i, { op: "level", k: 0, t: 0, v: 71 + i });
	}
	await until(() => Pair.state.sides.every(s => s.song), 4000); await wait(1200);
	await p.keyboard.press("Space"); await F[0].waitForSelector("#dlg .dlgbox"); const songAsks = await F[0].innerText("#dlg"); ck("PLAY in song mode asks about changed kits", /song brings other ones[^]*Machinedrum[^]*Monomachine/.test(songAsks), songAsks.replace(/\s+/g, " "));
	await F[0].click('#dlg button:has-text("Save them, then play")'); const starts = [0, 0]; { let was = [false, false]; for (let n = 0; n < 130; n++) { (await st()).sides.forEach((x, k) => { if (x.playing && !was[k]) starts[k]++; was[k] = x.playing; }); await wait(20); } }
	ck("  saved, then one start on both", starts.join() === "1,1", starts);
	const songOn = await both(true) && await until(() => Pair.state.sides.every(s => s.pat === 1), 5000); await send(0, { op: "stop" }); await both(false);
	for (const i of [0, 1]) { await send(i, { op: "seqMode", song: false }); await send(i, { op: "rowDelete", s: 0, i: 0 }); }
	await until(() => Pair.state.sides.every(s => !s.song), 4000); await send(0, { op: "select", p: 0, force: true }); await pat(0);
	kitsNow = []; for (let i = 0; i < 25 && kitsNow.join() !== "71,72"; i++) { await wait(200); kitsNow = [await level(0), await level(1)]; }
	ck("  both are saved, and the song plays", songOn && kitsNow.join() === "71,72", [songOn, kitsNow]);
	for (const i of [0, 1]) {
		await front(i); const r = await send(i, { op: "chain", patterns: [4, 5] }); await wait(i ? 0 : 900);
		const follows = async () => { const seen = new Set(); for (let n = 0; n < 90 && !(seen.has("4,4") && seen.has("5,5")); n++) { const x = (await st()).sides; if (x.every(y => y.playing)) seen.add(x.map(y => y.pat).join()); await wait(100); } return [...seen]; };
		await send(i, { op: "play" }); await both(true); const one = await follows(); await send(i, { op: "play" }); await wait(300); await both(true); await wait(1500); const two = await follows();
		ck(`a chain from stop, on the ${i ? "MM" : "MD"}: both play it, also started again`, r.ok && [one, two].every(l => l.includes("4,4") && l.includes("5,5")), [r.note, r.errors, one, two]);
		await send(i, { op: "stop" }); await both(false); await send(i, { op: "chainClear" }); await wait(500);
	}
	await front(0);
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
	/* the TEMPO window's line */
	await F[0].evaluate(() => openTempo()); await F[0].waitForSelector(".pairsync"); await p.screenshot({ path: D + "pair-tempo.png" });
	await F[0].click('.pairsync [data-sync="0"]'); ck("the TEMPO window switches the sync off", !(await st()).sync && await F[0].getAttribute('.pairsync [data-sync="0"]', "aria-pressed") === "true");
	await F[0].click('.pairsync [data-sync="1"]'); ck("  and on", (await st()).sync); await p.keyboard.press("Escape"); await wait(500);

	/* files with both machines: SysEx */
	const bytes = async d => new Uint8Array(fs.readFileSync(await d.path())), count = b => { const n = [0, 0]; for (let i = 0; i < b.length; i++) if (b[i] === 0xf0 && b[i + 1] === 0 && b[i + 2] === 0x20 && b[i + 3] === 0x3c) n[b[i + 4] - 2]++; return n; };
	await wait(12000);	/* the desks have read every slot */
	const exported = async (i, press) => { await front(i); await F[i].evaluate(() => Syx.openExport()); await wait(500); const got = p.waitForEvent("download", { timeout: 20000 }); await press(F[i]); const d = await got; return { name: d.suggestedFilename(), b: await bytes(d) }; };
	const save = f => f.click('#syxpop [data-syxgo="save"]');
	await F[0].evaluate(() => Syx.openExport()); await wait(500); await p.screenshot({ path: D + "pair-export.png" });
	ck("the export offers both, and has chosen it in sync", await F[0].getAttribute('#syxpop [data-both="1"]', "aria-pressed") === "true"); await F[0].click('#syxpop [data-syxgo="close"]');
	await send(1, { op: "level", k: 0, t: 21, v: 77 }); await wait(400); await send(1, { op: "saveKit" }); await wait(1200);	/* T16: our own engine's */
	const full = await exported(0, save), n = count(full.b); ck("one file with both machines", /^MD \+ MM .*\.syx$/.test(full.name) && n[0] > 100 && n[1] > 100, [full.name, n]);
	const said = await F[0].evaluate(() => MDMM_WEB.pair.apis()[1].exportSyx({ kinds: ["kit"] }).then(g => g.leftOut)); ck("  it says that T7-T16 are left out", /Tracks 7-16 and sounds B are left out \(1 kit\)/.test(said), said);
	const one = await exported(1, async f => { await f.click('#syxpop [data-both="0"]'); await save(f); }), n1 = count(one.b); ck("or this machine alone", n1[0] === 0 && n1[1] === n[1], [one.name, n1]);
	const now = await exported(1, async f => { await f.click('#syxpop [data-both="1"]'); await f.click('#syxpop [data-sxnow="both"]'); }), n2 = count(now.b); ck("what plays now, of both", n2[0] === 2 && n2[1] === 2, [now.name, n2]);
	const few = await exported(0, async f => { await f.click('#syxpop [data-sxk="all"]'); await save(f); }), n3 = count(few.b); ck("kinds and ranges, of both", n3[0] > 0 && n3[1] > 0 && n3[0] < n[0], [few.name, n3]);

	/* and in again: each part to its own editor */
	const load = (i, name, b) => F[i].evaluate(([name, list]) => { const d = new DataTransfer(); d.items.add(new File([Uint8Array.from(atob(list), c => c.charCodeAt(0))], name)); dispatchEvent(new DragEvent("dragenter", { dataTransfer: d })); dispatchEvent(new DragEvent("drop", { dataTransfer: d, bubbles: true, cancelable: true })); }, [name, Buffer.from(b).toString("base64")]);
	const shows = (i, c) => F[i].waitForFunction(c => { const e = document.querySelector("#syxpop"); return !e.hidden && e.classList.contains("syx-" + c); }, c, { timeout: 60000 }).then(() => true, () => false);
	/* the first kit as its desk writes it */
	const kits = i => F[i].evaluate(async i => (await MDMM_WEB.pair.apis()[i].exportSyx({ kinds: ["kit"], ranges: { kit: [0, 0] } })).bytes.join(), i);
	const was = [await kits(0), await kits(1)];
	for (const i of [0, 1]) { await send(i, { op: "level", k: 0, t: 0, v: 11 + i }); await wait(400); await send(i, { op: "saveKit" }); await wait(1200); }
	ck("  (both kits changed first)", (await kits(0)) !== was[0] && (await kits(1)) !== was[1]);
	await front(0); await load(0, full.name, full.b); ck("a file with both: each editor has its part", await shows(0, "preview") && await shows(1, "preview")); await wait(300); await p.screenshot({ path: D + "pair-import.png" });
	ck("  the window says so", /Also in this file.*Monomachine\s*:\s*\d+ kits/is.test(await F[0].innerText("#syxpop .webboth")), (await F[0].innerText("#syxpop .webboth")).replace(/\s+/g, " "));
	await F[0].click('#syxpop [data-syxgo="close"]'); await wait(200); ck("  Cancel closes both", await F[1].evaluate(() => document.querySelector("#syxpop").hidden));
	await load(0, full.name, full.b); await shows(0, "preview"); await shows(1, "preview"); await F[0].click('#syxpop [data-syxgo="start"]');
	ck("  Import: both machines take theirs", await shows(0, "report") && await shows(1, "report")); await wait(500); await p.screenshot({ path: D + "pair-imported.png" });
	ck("  the report of the other one too", /taken|sent|imported/i.test(await F[0].innerText("#syxpop .webboth")), (await F[0].innerText("#syxpop .webboth")).replace(/\s+/g, " "));
	ck("  the kits are the file's again", (await kits(0)) === was[0] && (await kits(1)) === was[1]);
	for (const i of [0, 1]) if (await F[i].evaluate(() => !document.querySelector("#syxpop").hidden)) { await front(i); await F[i].click('#syxpop .btnrow [data-syxgo="close"]'); }
	await front(0); await load(0, one.name, one.b); ck("a file of the other machine opens in its tab", await shows(1, "preview") && (await st()).front === 1 && await F[0].evaluate(() => document.querySelector("#syxpop").hidden)); await F[1].click('#syxpop [data-syxgo="close"]');

	/* a project of both */
	await front(0); for (const i of [0, 1]) await send(i, { op: "tempo", bpm: 133 }); await wait(800);
	const saved = async () => { const [d] = await Promise.all([p.waitForEvent("download", { timeout: 8000 }), F[0].evaluate(() => mdmmWeb.saveProject())]); return { name: d.suggestedFilename(), b: await bytes(d) }; };
	const proj = await saved(), pj = JSON.parse(Buffer.from(proj.b).toString()); ck("a project has both machines", /^MD \+ MM .*mdmmweb$/.test(proj.name) && pj.machines.length === 2, [proj.name, pj.machines.map(x => x.machine)]);
	for (const i of [0, 1]) { await send(i, { op: "level", k: 0, t: 0, v: 21 + i }); await send(i, { op: "saveKit" }); } await send(0, { op: "tempo", bpm: 99 }); await wait(1500);
	const changed = [await kits(0), await kits(1)]; await load(0, proj.name, proj.b); await F[0].waitForSelector("#dlg .dlgbox"); ck("  opening it asks, for both", /Machinedrum and the Monomachine/.test(await F[0].innerText("#dlg"))); await F[0].click('#dlg button:has-text("Replace")'); await wait(9000);
	ck("  opened: both are as saved", changed.every((k, i) => k !== was[i]) && (await kits(0)) === was[0] && (await kits(1)) === was[1] && (await st()).sides.every(s => s.bpm === 133), (await st()).sides.map(s => s.bpm));
	const old = Buffer.from(JSON.stringify({ format: pj.format, version: 1, ...pj.machines[1] })); await load(0, "old.mdmmweb", old); await F[0].waitForSelector("#dlg .dlgbox"); const only = await F[0].innerText("#dlg"); await F[0].click('#dlg button:has-text("Replace")'); await wait(1500); ck("  one of a single machine names that one", /of the Monomachine\./.test(only), only.slice(0, 90)); ck("  one of a single machine goes to that one", (await st()).front === 1); await front(0); await wait(5000);
	for (const i of [0, 1]) { await send(i, { op: "tempo", bpm: 90 }); await send(i, { op: "level", k: 0, t: 0, v: 110 }); } await wait(500);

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

	/* the click: one switch for both, one machine clicks. The count-in: four beats of the recording machine, then both start together */
	const ticks = () => p.evaluate(() => Pair.state.sides.map(s => /^true/.test(s.ticks || "")).join()), switches = () => Promise.all(F.map(f => f.evaluate(() => [DeskClick.click, DeskClick.count].join())));
	const hits = on => p.evaluate(on => __taps.map(t => { const h = t.hits; t.hits = on ? [] : null; return h; }), on);
	await front(0); await F[0].evaluate(() => { DeskClick.set("click", true); }); await wait(300); const c0 = [await ticks(), ...await switches()];
	await front(1); await wait(300); const c1 = await ticks(); await F[1].evaluate(() => { DeskClick.set("click", false); }); await wait(300);
	ck("one click for both, from the machine in front", c0[0] === "true,false" && c0[1] === c0[2] && c1 === "false,true" && (await ticks()) === "false,false" && !(await switches()).join().includes("true"), [c0, c1, await ticks()]);
	for (const i of [1, 0]) {
		await front(i); await F[i].evaluate(() => { DeskClick.set("count", true); }); await wait(1500); await hits(true);
		const beat = await p.evaluate(i => 60000 / Pair.state.sides[i].bpm, i), at = Date.now(); await send(i, { op: "record", ...(i ? { mode: "live" } : {}) });
		await wait(3 * beat - 200); const early = (await st()).sides.some(s => s.playing), on = await both(true), took = Date.now() - at; await wait(1000);
		const h = (await hits(false)).sort((a, b) => a[0] - b[0]), rec = await F[i].evaluate(i => !!(i ? S.rec : V.rec), i), other = await F[1 - i].evaluate(i => !!(i ? S.rec : V.rec), 1 - i);
		/* the other machine: what still echoes from the take before is no start; that none plays early is `early` above */
		const counted = h[0].slice(0, 4), gaps = counted.slice(1).map((f, n) => Math.round((f - counted[n]) / 44.1)), echo = counted[0] + 3.5 * 44.1 * beat, firsts = [h[0][4], h[1].find(f => f > echo)].map(f => (f - counted[0]) / 44.1 - 4 * beat);
		ck(`count-in on the ${i ? "MM" : "MD"}: four beats, then both play`, !early && on && took < 4 * beat + 900 && gaps.every(g => Math.abs(g - beat) < 1.1) && rec && !other, [took, beat, gaps, rec, other]);
		ck("  heard on one machine, and both meet the count (ms)", firsts.every(f => Math.abs(f) < 5), firsts);
		await wait(400); const still2 = (await st()).sides.every(s => s.playing); await send(i, { op: "stop" }); ck("  one start, and both stop", still2 && await both(false)); await wait(300);
	}
	for (const [how, i] of [["the same key", 0], ["PLAY in the other tab", 1]]) {
		await front(0); await send(0, { op: "record" }); await wait(700); if (i) await front(1); await send(i, { op: i ? "play" : "record", });
		let ran = false; for (let n = 0; n < 60; n++) { ran = ran || (await st()).sides.some(s => s.playing); await wait(50); }
		ck(`  given up by ${how}: nothing starts`, !ran); await send(0, { op: "stop" }); await wait(200);
	}
	await F[1].evaluate(() => { DeskClick.set("count", false); }); await front(0); ck("  the count-in is one switch too", (await switches()).join() === "false,false,false,false", await switches());
	await p.keyboard.press("Space"); ck("  PLAY after a count-in given up", await both(true)); await p.keyboard.press("Space"); await both(false);

	/* a sound tried by ear, then the other tab: it stays, and the window is closed */
	for (const i of [0, 1]) {
		await front(i); const before = await made(i); await F[i].evaluate(() => { document.querySelector('#tabs [data-ws="sound"]').click(); }); await wait(500);
		const there = await F[i].evaluate(i => { const w = i ? Presets : SoundPick; w.open(); return w.shown; }, i); await wait(300); const row = await F[i].$('.sndpop .mk:nth-child(2)');
		if (row) await row.click(); await wait(900); await front(1 - i); await wait(900); const after = await made(i);
		ck(`a sound tried on the ${i ? "MM" : "MD"}, then the other tab: kept as one step`, there && !!row && !(await F[i].evaluate(i => (i ? Presets : SoundPick).shown, i)) && after.undo === before.undo + 1, [there, !!row, before, after]);
		await front(i); await F[i].evaluate(i => { i ? undo() : undoLast(); document.querySelector('#tabs [data-ws="seq"]').click(); }, i); await wait(600);
	}
	await front(0);

	/* how busy the page is: how late a 16 ms clock comes while both play */
	const late = () => p.evaluate(() => new Promise(ok => { const d = []; let t = performance.now(); const i = setInterval(() => { const n = performance.now(); d.push(n - t); t = n; if (d.length === 250) { clearInterval(i); d.sort((a, b) => a - b); ok([d[125], d[237], d[249]].map(x => Math.round(x))); } }, 16); }));
	await p.keyboard.press("Space"); await both(true); await wait(1000); const busy = await late(); ck("the page keeps up while both play (ms: middle, 95 %, worst)", busy[1] < 60, busy); await p.keyboard.press("Space"); await both(false);

	/* what is kept, and a start at #mm */
	await front(1); await send(1, { op: "select", p: 0 }); await wait(300); await send(1, { op: "tempo", bpm: 111 }); await wait(7000); await p.close();
	await open(); ck("the editor in front is kept", (await st()).front === 1); ck("both are up again", await up()); await p.keyboard.press("Shift"); ck("a key starts the sound", await until(() => Pair.state.audio === "running", 3000)); await wait(2500); ck("the tempo is kept on both", (await st()).sides.every(x => x.bpm === 111), (await st()).sides.map(x => x.bpm));
	const [dl] = await Promise.all([p.waitForEvent("download", { timeout: 8000 }), F[1].evaluate(() => window.mdmmWeb.saveProject())]); ck("a project file from the other tab", /^MD \+ MM .*mdmmweb$/.test(dl.suggestedFilename()), dl.suggestedFilename());
	/* First hit starts: the record key waits, the first key played starts both machines, and is step 1 of its own machine's recording */
	{
		await still(); const p0 = (await st()).sides[0].pat; await F[0].evaluate(() => { Shelf.beat(false); }); await until(x => { const l = Pair.state.sides; return l[0].pat !== x && l[0].pat === l[1].pat; }, 15000, p0); await still(); await wait(900);
		await front(0); await F[0].evaluate(() => { DeskClick.set("first", true); }); await front(1); ck("First hit is one switch for both", await F[1].evaluate(() => DeskClick.first));
		const first = i => F[i].evaluate(i => i ? S.tracks.map(t => (t.steps || [])[0]?.n?.join(".") || "").join() : Docs.patterns[machineState().pattern.current].tracks.map(t => +t.trigs.includes(0)).join(""), i);
		for (const [i, key, held] of [[0, "d", 60], [1, "a", 60], [1, "g", 600]]) {
			await front(i); await F[i].evaluate(() => { document.activeElement?.blur?.(); }); const was = [await first(0), await first(1)];
			await F[i].click("#rec"); await wait(500); const armed = await F[i].evaluate(() => DeskClick.armed), quiet = !(await st()).sides.some(s => s.playing);
			await p.keyboard.down(key); await wait(held); await p.keyboard.up(key); const on = await both(true), rec = await Promise.all(F.map((f, i) => f.evaluate(i => !!(i ? S.rec : V.rec), i)));
			await wait(2400);	/* within two seconds PLAY goes on recording */
			await p.keyboard.press("Space"); const off = await both(false); await wait(700);
			const now = [await first(0), await first(1)], end = i ? await F[1].evaluate(() => trk(S.sel).steps.findLastIndex(s => s && s.off)) : 1;
			ck(`First hit starts both, from the ${i ? "MM" : "MD"}; it is step 1 there`, armed && quiet && on && off && rec[i] && !rec[1 - i] && now[i] !== was[i] && now[1 - i] === was[1 - i] && (held > 99 ? end > 2 : end < 3), [armed, quiet, on, off, rec, was, now, end]);
		}
		await F[1].click("#rec"); await wait(300); await F[1].click("#rec"); await wait(300); ck("  the record key again lets go", !await F[1].evaluate(() => DeskClick.armed) && !(await st()).sides.some(s => s.playing));
		await F[1].evaluate(() => { DeskClick.set("first", false); }); await front(0); ck("  off on both", !await F[0].evaluate(() => DeskClick.first));
	}
	/* the review's third walk: Redo of a new beat goes there again, the Undo key's tooltip after it, a song's first row and its tempo */
	{
		await still(); const at = async () => { const l = (await st()).sides; return [...l.map(s => s.pat), ...l.map(s => s.kit)].join(); }, said = i => F[i].evaluate(() => (document.querySelector("#toast") || {}).textContent || "");
		await front(0); const was = await at();
		for (const copy of [false, true]) {
			await F[0].evaluate(c => { Shelf.beat(c); }, copy); await until(x => { const l = Pair.state.sides; return l[0].pat !== x && l[0].pat === l[1].pat; }, 15000, +was.split(",")[0]); await still(); await wait(1200);
			const there = await at(), l = [];
			for (let n = 0; n < 2; n++) { await F[n].evaluate(() => 0); await front(n); await F[n].click("#undo"); await wait(1800); l.push(await at()); await F[n].click("#redo"); await wait(2200); l.push(await at()); }
			ck(`Redo of ${copy ? "Duplicate" : "New beat"} goes there again, on both, from either editor`, l.join(" ") === [was, there, was, there].join(" ") && /^Done again: (new beat|duplicate) [A-H]\d\d$/.test(await said(1)), [was, there, l, await said(1)]);
			await F[1].click("#undo"); await wait(1800); ck("  and Undo takes it back once more", await at() === was, await at());
		}
		await front(1); await F[1].evaluate(() => { edit("param", { t: 0, page: 1, i: 0, v: 33 }); }); await wait(900); const held = await F[1].evaluate(() => S.kitState); await F[1].evaluate(() => { Beat.saveAs(17); }); await wait(2500); await F[1].click("#undo"); await wait(2500);
		const tip = await F[1].evaluate(() => document.querySelector("#undo").title); ck("after Undo of a kit saved with changes the key names the step before", held === "edited" && /^Undo: [^(]+/.test(tip) && !/saved as/.test(tip), [held, tip]);
		await F[1].click("#undo"); await wait(700);
		for (const i of [0, 1]) {
			await front(i); const tempi = async () => JSON.stringify(await Promise.all(F.map((f, i) => f.evaluate(i => (i ? S.song : V.song).filter(r => !r.type).slice(0, 3).map(r => r.bpm || 0), i))));
			await F[i].click('[data-ws="song"]'); await wait(700); for (let n = await F[i].evaluate(i => (i ? S.song : V.song).filter(r => !r.type).length, i); n < 2; n++) { await F[i].evaluate(([i, n]) => { if (i) { S.song.splice(n, 0, { pat: n, rep: 1 }); edit("rowInsert", { i: n, row: S.song[n] }); } else songCmd("rowInsert", { i: n, row: rowToContract({ pat: n, rep: 1 }, patLen) }); }, [i, n]); await wait(900); } const k = await F[i].evaluate(i => (i ? S.song : V.song).findIndex((r, n) => n && !r.type), i), bpm = Math.round((await st()).sides[i].bpm), l = [];
			await F[i].evaluate(k => { S.songSel = k; render(); }, k); await wait(300);
			const t0 = await tempi(), keep = async () => { await F[i].click("[data-bpmkeep]"); await wait(900); l.push(await tempi()); };
			await keep(); await F[i].click("#undo"); await wait(900); l.push(await tempi()); await keep(); await keep();
			for (let n = 0; n < 2; n++) { await F[i].click("#undo"); await wait(700); }
			ck(`a row's own tempo on the ${i ? "MM" : "MD"}: the first row keeps the one that plays, in one step, and loses it with that row`, l.join() === [2, 0, 2, 0].map(x => `[[${x && bpm},${x && bpm}],[${x && bpm},${x && bpm}]]`).join() && await tempi() === t0, [k, bpm, t0, l, await tempi()]); await F[i].click('[data-ws="seq"]');
		}
	}
	/* a solo holds through the rows of a song, whose mutes become the user's; a file without a setup opens without the solo before it */
	{
		await still(); await front(0); const rows = i => F[i].evaluate(i => (i ? S.song : V.song).filter(r => !r.type).length, i);
		for (let n = await rows(0); n < 2; n++) { await F[0].evaluate(n => { songCmd("rowInsert", { i: n, row: rowToContract({ pat: n, rep: 1 }, patLen) }); }, n); await wait(900); }
		await F[0].evaluate(() => { rowSet(1, { ...V.song[1], mutes: [2, 4] }); }); await F[1].evaluate(() => { S.song[1].mutes = [3]; editRow(1); }); await wait(900);
		for (const i of [0, 1]) { await front(i); await F[i].evaluate(i => { Bridge.onMessage(m => { if (m.type === "machine") window.__mut = JSON.stringify(m.doc.mutes ?? m.doc.desk?.mutes ?? Object.keys(m.doc)); }); document.querySelector(`#rail [data-solo="${1 - i}"]`).click(); }, i); } await wait(700); await F[0].evaluate(() => cmd("seqMode", { song: true, force: true })); await wait(1500);
		await front(0); await F[0].evaluate(() => { cmd("tempo", { bpm: 200 }); }); await wait(300); await send(0, { op: "play", force: true }); await both(true);
		const wrong = [0, 0], seen = [new Set(), new Set()], since = [["", 0], ["", 0]], end = Date.now() + 7000;
		while (Date.now() < end) {
			const l = await Promise.all(F.map((f, i) => f.evaluate(i => i ? [songRowNow(), __mut, S.tracks.flatMap((t, n) => t.mute ? [n] : []).join(), S.tracks.flatMap((t, n) => t.solo ? [n] : []).join()] : [songRowNow(), V.mutes.map(Number).join(""), [...S.userMutes].join(), [...S.soloSet].join()], i)));
			l.forEach((x, i) => { const k = x.join("|"); if (k !== since[i][0]) since[i] = [k, Date.now()]; else if (Date.now() - since[i][1] > 250) seen[i].add(k); }); await wait(50);
		}
		for (const l of seen) for (const k of l) if (k.startsWith("-1")) l.delete(k);	/* the song is over */
		/* our own engine keeps the solo beside the mutes (the solo message's byEngine): the machine's mutes are the row's own */
		const md = ["0000000000000000", "0010100000000000"], mm = [0, 8].map(n => `{"synth":${n},"midi":0,"more":0}`);
		ck("a solo holds through a song's rows, whose mutes are the machine's, on both", [...seen[0]].sort().join() === `0|${md[0]}||1,1|${md[1]}||1` && [...seen[1]].sort().join() === `0|${mm[0]}||0,1|${mm[1]}|3|0`, seen.map(s => [...s]));
		await send(0, { op: "stop" }); await both(false); await wait(500);
		for (const i of [0, 1]) await F[i].evaluate(async i => { const a = MDMM_WEB.pair.apis()[i], p = await a.project(); a.load({ state: p.state, setup: null }); }, i);
		await wait(3000); await up(); await still(); const left = await Promise.all(F.map((f, i) => f.evaluate(i => i ? S.tracks.filter(t => t.solo).length : S.soloSet.size, i)));
		ck("a file without a setup opens without the solo before it", left.join() === "0,0", left);
	}
	await p.close(); await open("#md"); ck("#md opens with the Machinedrum", (await st()).front === 0);
	await p.setViewportSize({ width: 1000, height: 700 }); await p.mouse.click(300, 600); await up(); await wait(2500); await p.screenshot({ path: D + "pair-small.png" });
	}
	if (part !== "1") {	/* what the walks of the journey review found; on a page of its own */
	if (part !== "2") { await c.close(); await store(); await open(""); }
	await p.mouse.click(300, 600);
	/* the tempo typed, a chain while they play, and the chosen pattern after a quick close */
	await front(0); await send(0, { op: "stop" }); await both(false); await up();
	for (const i of [0, 1]) {
		await front(i); const said = () => F[i].evaluate(() => window.sentOps.filter(o => o !== "tempo").join());
		await F[i].evaluate(() => { window.sentOps = []; const send = Bridge.send; Bridge.send = function (m, ...a) { sentOps.push(m.op); return send.call(this, m, ...a); }; openTempo(); }); await wait(200);
		const picked = await F[i].evaluate(() => { const v = document.activeElement; return v.id === "tpv" && v.selectionStart === 0 && v.selectionEnd === v.value.length; });
		await p.keyboard.type("1x33.5"); const before = (await st()).sides[i].bpm; await wait(300); const kept = await F[i].inputValue("#tpv"); await p.keyboard.press("Enter");
		ck(`the tempo is typed, on the ${i ? "MM" : "MD"}: selected on opening, Enter sets it on both`, picked && kept === "133.5" && before !== 133.5 && await until(() => Pair.state.sides.every(s => Math.abs(s.bpm - 133.5) < .06), 3000), [picked, kept, before, (await st()).sides.map(x => x.bpm)]);
		await p.keyboard.type("999"); await p.keyboard.press("Enter"); await wait(300); const top = await F[i].inputValue("#tpv"); await p.keyboard.type("88"); await p.keyboard.press("Escape"); await wait(300);
		ck("  300 at most; Escape closes and sets nothing; no key reaches the page behind", top === "300.0" && !await F[i].$("#tempopop") && Math.abs((await st()).sides[i].bpm - 300) < .1 && !await said(), [top, (await st()).sides[i].bpm, await said()]);
	}
	await front(0); await send(0, { op: "tempo", bpm: 120 }); await until(() => Pair.state.sides.every(s => s.bpm === 120), 3000);
	{	const long = (i, q, v) => send(i, { op: "length", p: q, v });
		for (const i of [0, 1]) for (const q of [90, 91]) await long(i, q, 16);
		await long(0, 89, 16); await long(1, 89, 64); /* the shorter one is held back until both ends meet */ await send(0, { op: "select", p: 89, force: true }); await until(() => Pair.state.sides.every(s => s.pat === 89), 4000); await wait(800);
		for (const i of [0, 1]) {
			await front(i); await send(0, { op: "chainClear" }); await wait(400); if (i) { await send(0, { op: "totalLength", p: 89, v: 64 }); await wait(400); await long(0, 89, 64); await long(1, 89, 16); } await send(0, { op: "select", p: 89, force: true }); await until(() => Pair.state.sides.every(s => s.pat === 89), 4000); await wait(600);
			await send(0, { op: "play" }); await both(true); await wait(600); await send(i, { op: "chain", patterns: [90, 91], force: true });
			const seen = await p.evaluate(() => new Promise(ok => { const l = [], t0 = performance.now(), iv = setInterval(() => { const k = Pair.state.sides.map(s => s.pat).join(); if (!l.length || l[l.length - 1][0] !== k) l.push([k, Math.round(performance.now() - t0)]); if (performance.now() - t0 > 14000) { clearInterval(iv); ok(l); } }, 5); }));
			const apart = seen.map((x, n) => { const [a, b] = x[0].split(","); return a === b ? 0 : (seen[n + 1] || [0, 14000])[1] - x[1]; });
			ck(`a chain chosen on the ${i ? "MM" : "MD"} while patterns of different length play: both enter it together`, Math.max(...apart) < 1700 && /* a pattern lasts 2000; the Monomachine's name of it comes up to a second late */ seen.some(x => x[0] === "90,90") && seen.some(x => x[0] === "91,91") && seen[1] && seen[1][1] > 3000, seen);
			await send(0, { op: "stop" }); await both(false);
		}
		/* stopped before the chain came: both have it at the next start */
		await send(0, { op: "chainClear" }); await wait(400); await send(0, { op: "select", p: 89, force: true }); await until(() => Pair.state.sides.every(s => s.pat === 89), 4000); await wait(600);
		await send(0, { op: "play" }); await both(true); await wait(500); await send(0, { op: "chain", patterns: [90, 91], force: true }); await wait(200); await send(0, { op: "stop" }); await both(false); await wait(2500);
		await send(0, { op: "play" }); await both(true); ck("  stopped before it came: both play it at the next start", await until(() => Pair.state.sides.every(s => s.pat === 91), 9000), (await st()).sides.map(x => x.pat));
		await send(0, { op: "stop" }); await both(false); await send(0, { op: "chainClear" }); await wait(600);
	}
	await send(0, { op: "select", p: 5, force: true }); await until(() => Pair.state.sides.every(s => s.pat === 5), 4000); await wait(8000);
	await send(1, { op: "select", p: 2, force: true }); await until(() => Pair.state.sides.every(s => s.pat === 2), 4000); await wait(300);
	await p.close(); await open(""); await up(); ck("a pattern chosen just before the page closes is there again, on both", await until(() => Pair.state.sides.every(s => s.pat === 2), 6000), (await st()).sides.map(x => x.pat));
	await wait(1500); ck("  and stays", (await st()).sides.every(x => x.pat === 2), (await st()).sides.map(x => x.pat));
	/* Undo in a new project does not go to the old one's beat */
	await front(0); await send(0, { op: "stop" }); await both(false);
	{	for (const f of F) await f.evaluate(() => { window.__h = { undoCount: -1, redoCount: 0 }; Bridge.onMessage(m => { if (m.type === "machine" && m.doc.history) window.__h = m.doc.history; }); });
		const undos = i => F[i].evaluate(() => __h.undoCount), forget = async () => (await Promise.all(F.map(f => f.evaluate(() => __h.undoCount + (__h.redoCount || 0))))).join(), fresh = async () => { await F[0].evaluate(() => { for (const a of MDMM_WEB.pair.apis()) a.load({ state: "", setup: {} }); });	/* New project */ await wait(1000); await until(() => Pair.state.sides.every(s => s.up && s.pat === 0), 8000); await wait(1500); };
		await fresh(); await F[0].evaluate(() => Beat.newBeat()); await still(); await wait(1200); const at = (await st()).sides.map(s => s.pat), was = await forget(); await p.keyboard.press("Escape"); await wait(300);
		await fresh(); const none = await forget(); await send(0, { op: "select", p: at[0], force: true }); await until(v => Pair.state.sides.every(s => s.pat === v), 4000, at[0]); await wait(900);
		const got = []; for (const i of [0, 1]) { await front(i); const u = await undos(i); await send(i, i ? { op: "length", p: at[1], v: 24 } : { op: "trig", p: at[0], t: 5, s: 3, on: true }); await wait(1500); const n = await undos(i); await p.keyboard.press("Control+z"); await wait(1200); got.push([n - u, await undos(i) - u]); }
		const end = (await st()).sides.map(s => s.pat); ck("Undo in a new project stays in its pattern", none === "0,0" && at[0] > 0 && end.join() === at.join() && got.every(g => g.join() === "1,0"), { at, was, none, got, end }); await front(0); }
	/* the third walk of the review: a chain after Stop, the Monomachine's name of it, Undo beside a free LFO, MAIN */
	await front(0); await send(0, { op: "stop" }); await both(false); await up();
	for (const i of [0, 1]) for (const q of [84, 85, 86]) await send(i, { op: "length", p: q, v: 16 });
	await send(0, { op: "tempo", bpm: 120 }); await send(0, { op: "chain", patterns: [84, 85, 86], force: true }); await wait(1200);
	const passes = ms => p.evaluate(ms => new Promise(ok => { const l = [[], []], t0 = performance.now(), iv = setInterval(() => { Pair.state.sides.forEach((s, i) => { if (s.playing && l[i].at(-1)?.[0] !== s.pat) l[i].push([s.pat, Math.round(performance.now() - t0)]); }); if (performance.now() - t0 > ms) { clearInterval(iv); ok(l); } }, 5); }), ms);
	await send(0, { op: "play" }); await both(true); await wait(800); await send(0, { op: "stop" }); await both(false); await wait(700);
	const again = passes(8500); await send(0, { op: "play" }); const heard = await again, names = heard.map(l => l.map(x => x[0]).join()), late = heard[0].map((x, n) => Math.abs(x[1] - (heard[1][n] || [0, 1e6])[1]));
	ck("a chain, Stop, Play: from its first pattern again, on both", names.every(n => /^84,85,86/.test(n)), heard);
	ck("  and the Monomachine names each pattern as it comes", Math.max(...late.slice(1, 3)) < 350, late);
	await send(0, { op: "stop" }); await both(false); await send(0, { op: "chainClear" }); await wait(500); await send(0, { op: "select", p: 0, force: true }); await wait(1500);
	for (const i of [0, 1]) {
		await front(i); await F[i].evaluate(i => { const S0 = typeof S !== "undefined" ? S : null; if (S0) S0.ws = "sound"; document.querySelector('[data-ws="sound"]')?.click(); }, i); await wait(700);
		/* its LFOs free, and none of them on the value yet */
		if (i) for (const g of [4, 5, 6]) { await send(1, { op: "param", t: 0, page: g, i: 7, v: 0 }); await send(1, { op: "param", t: 0, page: g, i: 1, v: 5 }); } else { const k = await F[0].evaluate(() => V.kit); await send(0, { op: "param", k, t: 0, i: 22, v: 0 }); await send(0, { op: "lfo", k, t: 0, field: "param", v: 9 }); }
		await F[i].evaluate(() => { window.moved = []; Bridge.onSend(m => moved.push(m)); }); await wait(900);
		/* a value of the track's own pages: not the bar's BLEND, nor what stands under the tracks */
		const box = await F[i].evaluateHandle(() => document.querySelector('.pc:not(.railfx *, .sdblend *)')); const r = await box.asElement().boundingBox(), name = await box.evaluate(e => e.dataset.n || e.getAttribute("aria-label") || e.textContent);
		await p.mouse.move(r.x + r.width / 2, r.y + r.height / 2); await p.mouse.down(); for (let n = 1; n < 8; n++) { await p.mouse.move(r.x + r.width / 2, r.y + r.height / 2 - 4 * n); await wait(40); } await p.mouse.up(); await wait(900);
		const tip = await F[i].evaluate(() => { const u = document.querySelector("#undo"); return u.dataset.undoTip || u.title; }), took = await F[i].evaluate(() => moved.some(m => m.op === "lfo" || m.op === "param" && m.page >= 4 && m.i < 2));
		ck(`Undo names the value, not the free LFO that took it as its target, on the ${i ? "MM" : "MD"}`, took && !/lfo|target|page/i.test(tip) && /track 1/i.test(tip), [name, tip, took]);
		await send(i, { op: "undo" }); await wait(500);
	}
	await front(0); await F[0].evaluate(() => Bridge.send({ op: "outputGain", db: -9 })); await wait(1500);
	const inFile = JSON.parse(await F[0].evaluate(() => MDMM_WEB.pair.apis()[0].project().then(a => JSON.stringify({ machines: [a] })))).machines.map(m => m.gain);
	await p.close(); await open(""); await up(); await wait(1200);
	const g = await F[0].evaluate(() => new Promise(ok => { Bridge.onMessage(m => { if (m.type === "outputLevel") ok(m.gainDb); }); setTimeout(() => ok(null), 4000); }));
	ck("MAIN is where it was, after opening again, and in the project file", g === -9 && inFile[0] === -9, [g, inFile]);
	await F[0].evaluate(() => Bridge.send({ op: "outputGain", db: 0 }));
	/* the Sampler goes to the selected track's sample each time it is opened; Escape gives "First hit starts" up */
	await front(0); const slots = [], shown = []; { const models = await F[0].evaluate(() => ["ROM-03", "ROM-07"].map(n => Cat.byName[n]?.model)); for (const t of [2, 3]) await send(0, { op: "machine", k: await F[0].evaluate(() => V.kit), t, model: models[t - 2] }); await wait(900);
		for (const t of [2, 3, 2]) { await F[0].evaluate(t => { select(t); S.ws = "seq"; render(); S.ws = "sampler"; render(); }, t); await wait(200); slots.push(await F[0].evaluate(() => S.smpSlot)); shown.push(await F[0].evaluate(() => [document.querySelector("#lcd2").innerText.replace(/\s+/g, " ").match(/SLOT ?R[OA]M ?0*(\d+)/)?.[1], document.querySelector("#smxtiles .tile.on")?.dataset.smxslot].join())); }
		await F[0].evaluate(() => { S.ws = "seq"; render(); }); ck("the Sampler opens on the selected track's sample every time", slots.join() === "ROM3,ROM7,ROM3" && shown.join(" ") === "3,ROM3 7,ROM7 3,ROM3", [slots, shown, models]); }
	/* a held nudge is no new tempo for both, a chain only one machine can play says so, and the Sampler's list follows too */
	await front(0); await send(0, { op: "tempo", bpm: 125 }); await until(() => Pair.state.sides.every(s => s.bpm === 125), 3000); await wait(1500);
	{	const lcd = () => Promise.all(F.map(f => f.evaluate(() => parseFloat(document.querySelector("#bpm").textContent)))), got = [];
		for (const i of [0, 1]) { await front(i); await p.keyboard.down("="); await wait(1800); got.push((await lcd()).join()); await p.keyboard.up("="); await wait(3200); got.push((await lcd()).join()); }
		ck("+10 % held, on either editor: shown once, and back after it", got[0].startsWith("137.5") && got[1] === "125,125" && got[2].endsWith("137.5") && got[3] === "125,125", got); }
	for (const i of [0, 1]) for (const q of [94, 95]) await send(i, { op: "length", p: q, v: 16 });
	await send(1, { op: "length", p: 95, v: 12 }); await wait(700);
	{	const l = await F[0].evaluate(() => V.tracks[5].level ?? 100); await send(0, { op: "level", k: await F[0].evaluate(() => V.kit), t: 5, v: l > 60 ? 50 : 70 }); await wait(700); const r = await send(0, { op: "chain", patterns: [94, 95] }); await wait(400);
		ck("  one that asks about a changed kit first doesn't say that it is chained", !/^Chained/.test(r.note) && await F[0].$("#dlg .dlgbox") !== null, r.note); await p.keyboard.press("Escape"); await wait(300); }
	for (const i of [0, 1]) { await front(i); const r = await send(i, { op: "chain", patterns: [94, 95], force: true }), w = new RegExp(`^Chained on the ${i ? "Monomachine" : "Machinedrum"} only: F16 has another length on the ${i ? "Machinedrum" : "Monomachine"}`); await wait(300);
		ck(`a chain of different lengths says where it plays, on the ${i ? "MM" : "MD"}`, w.test(r.note), r.note); await send(i, { op: "chainClear" }); await wait(500); }
	await send(1, { op: "length", p: 95, v: 16 }); await send(1, { op: "speed", p: 95, v: "2X" }); await wait(700); await front(0); { const r = await send(0, { op: "chain", patterns: [94, 95], force: true }); ck("  and of different speed", /another speed/.test(r.note), r.note); await send(0, { op: "chainClear" }); await wait(500); }
	/* the same line in the page itself, also after the question about a changed kit; and PATTERN, or a pick of the pattern that plays, ends a chain on both */
	{	const line = i => F[i].evaluate(() => document.querySelector("#toast").textContent), chains = () => Promise.all([F[0].evaluate(() => !!chainDoc()?.active), F[1].evaluate(() => !!S.plays.chain?.active)]).then(a => a.join()), is = async (v, ms = 5000) => { for (const t = Date.now(); Date.now() - t < ms;) { if (await chains() === v) return true; await wait(50); } return false; };
		const chain = (i, l) => F[i].evaluate(([i, l]) => { document.querySelector("#toast").textContent = ""; i ? HOST.chain(l) : cmd("chain", { patterns: l }); }, [i, l]), key = (i, v) => F[i].evaluate(v => document.querySelector(`[data-set="songpick"] [data-v="${v}"]`).click(), v);
		const kit = i => F[i].evaluate(i => i ? S.kit : V.kit, i);
		await send(0, { op: "select", p: 0, force: true }); await until(() => Pair.state.sides.every(s => s.pat === 0), 4000); await wait(900);
		const own = [await kit(0), await kit(1)]; for (const i of [0, 1]) { const other = (own[i] + 1) % 64; for (const q of [40, 41]) { await send(i, { op: "length", p: q, v: i && q === 41 ? 12 : 16 }); await send(i, { op: "patternKit", p: q, v: other }); } } await wait(900);
		for (const i of [0, 1]) {
			await front(i); const only = new RegExp(`^Chained on the ${i ? "Monomachine" : "Machinedrum"} only`), here = i ? "false,true" : "true,false";
			await send(i, { op: "saveKit" }); await wait(900); await chain(i, [40, 41]); await is(here); await wait(300); const plain = await line(i); await send(i, { op: "chainClear" }); await is("false,false"); await wait(500); await send(i, { op: "select", p: 0, force: true }); await until(() => Pair.state.sides.every(s => s.pat === 0), 4000); await wait(900);
			for (let n = 0; n < 60 && await kit(i) !== own[i]; n++) await wait(50);
			const k = await kit(i), edit = await send(i, i ? { op: "param", k, t: 0, page: 1, i: 6, v: 33 + Date.now() % 60 } : { op: "level", k, t: 5, v: 20 + Date.now() % 60 }); await wait(800);
			await chain(i, [40, 41]); await F[i].waitForSelector("#dlg .dlgbox button.cream", { timeout: 3000 }).catch(() => { }); const asked = await F[i].evaluate(() => { const b = document.querySelector("#dlg .dlgbox button.cream"); b?.click(); return b?.textContent; });
			const on = await is(here, 8000); await wait(500); const saved = await line(i);
			ck(`the ${i ? "MM" : "MD"}'s page says that only it is chained, also after "${asked}"`, only.test(plain) && /save/i.test(asked) && on && only.test(saved), { plain, asked, on, saved, k, edit: edit.ok || edit.errors }); await send(i, { op: "chainClear" }); await is("false,false"); await wait(500);
		}
		const got = [];
		for (const i of [0, 1]) for (const how of ["PATTERN", "the pattern that plays", "the shelf", "playing", "a song"]) {
			await front(i); await F[i].evaluate(() => document.querySelector('[data-ws="song"]').click()); await wait(200);
			await send(i, { op: "chain", patterns: [84, 85], force: true }); const on = await is("true,true"); await wait(900);
			if (how === "playing") { await send(i, { op: "play" }); await both(true); await wait(500); }
			if (how === "a song") { await key(i, "song"); await until(() => Pair.state.sides.every(s => s.song), 5000); await wait(600); }
			if (how === "the pattern that plays") await F[i].evaluate(i => goPattern(i ? S.pat : V.pat), i); else if (how === "the shelf") await F[i].evaluate(i => { const n = i ? S.pat : V.pat; if (!Shelf.open) Shelf.press("pat"); document.querySelector(`[data-shbank="pat:${n >> 4}"]`).click(); document.querySelector(`[data-shpad="pat:${n & 15}"]`).click(); }, i); else await key(i, "pattern");
			const off = await is("false,false"); await wait(700); const lit = await F[i].evaluate(() => S.songPick), song = (await st()).sides.some(s => s.song);
			got.push([i ? "MM" : "MD", how, on, off, lit, song]); if (how === "playing") { await send(i, { op: "stop" }); await both(false); } await wait(500);
		}
		ck("PATTERN, or a pick of the pattern that plays, ends the chain on both, also playing and after a song", got.every(g => g[2] && g[3] && g[4] === "pattern" && !g[5]), got.filter(g => !(g[2] && g[3] && g[4] === "pattern" && !g[5])));
		/* CHAIN keeps it */
		await front(0); await send(0, { op: "chain", patterns: [84, 85], force: true }); await is("true,true"); await wait(900); await key(0, "chain"); await wait(1200); const both1 = await Promise.all(F.map(f => f.evaluate(() => S.songPick))); ck("  CHAIN keeps it, and is lit on both", await chains() === "true,true" && both1.join() === "chain,chain", both1); await key(0, "pattern"); await is("false,false"); await F[0].evaluate(() => document.querySelector('[data-ws="seq"]').click()); await wait(300); }
	/* one solo for both: a machine without one is silent while the other has one */
	{	for (const i of [0, 1]) await F[i].evaluate(() => { window.__solo = null; Bridge.onSend(m => { if (m.op === "soloSet") __solo = m; }); });
		const s = () => Promise.all(F.map((f, i) => f.evaluate(i => { const l = MutePads.face.tracks(); return [l.flatMap((t, n) => t.solo ? [n + 1] : []).join(), !!S.soloAway, l.filter((_, n) => audible(n)).length, document.querySelectorAll("#rail .th.off").length > 0, MDMM_WEB.pair.apis()[i].wavFacts().gain > 0].join(" "); }, i)));
		const peak = async i => { await p.evaluate(() => __taps.forEach(t => t.peak = 0)); await wait(1200); return p.evaluate(() => __taps.map(t => t.peak || 0)); };
		const key = (i, t) => F[i].evaluate(t => document.querySelector(`#rail [data-solo="${t}"]`).click(), t), line = i => F[i].evaluate(() => document.querySelector("#toast").textContent);
		for (const i of [0, 1]) await F[i].evaluate(() => document.querySelector('[data-ws="seq"]').click()); await front(0); await send(0, { op: "select", p: 0, force: true }); await until(() => Pair.state.sides.every(x => x.pat === 0), 4000); await wait(800);
		const all = await s(); await send(0, { op: "play" }); await both(true); await wait(600); const loud = await peak();
		await key(0, 0); await wait(500); const one = await s(), p1 = await peak(); await front(1); await wait(300); const said = await line(1);
		await key(1, 2); await wait(500); const two = await s(); await key(1, 2); await wait(500); const back = await s();
		await F[1].evaluate(() => document.querySelector("#allon").click()); await wait(500); const none = await s(), p2 = await peak();
		ck("S on the MD silences the MM, S there adds a track, M/S off there ends it", all.every(x => /^ false 1[06] false true$/.test(x) || /^ false 6 false true$/.test(x)) && one[0] === "1 false 1 true true" && one[1] === " true 0 true false" && two.join("|") === "1 false 1 true true|3 false 1 true true" && back.join() === one.join() && none.join() === all.join() && said === "SOLO ON THE MACHINEDRUM", { all, one, two, back, none, said });
		await key(1, 0); await wait(500); const three = await s(), p3 = await peak(); ck("  and the other way round, in the sound too", three[0].startsWith(" true 0") && three[1].startsWith("1 false 1") && loud.every(x => x > .01) && p1.filter(x => x > .003).length === 1 && p3.filter(x => x > .003).length === 1 && p2.every(x => x > .01) && p1.findIndex(x => x > .003) !== p3.findIndex(x => x > .003), { three, loud, p1, p2, p3 });
		/* kept in the project of both, and New has none */
		const file = await F[0].evaluate(async () => { const l = await Promise.all(MDMM_WEB.pair.apis().map(a => a.project())); window.__file = l; return l.length; });
		await F[0].evaluate(() => { for (const a of MDMM_WEB.pair.apis()) a.load({ state: "", setup: {} }); }); await wait(1500); await until(() => Pair.state.sides.every(x => x.up), 8000); await wait(1200); const fresh = await s();
		await F[0].evaluate(() => { MDMM_WEB.pair.apis().forEach((a, i) => a.load(__file[i])); }); await wait(1500); await until(() => Pair.state.sides.every(x => x.up), 8000); await wait(1200); const again = await s();
		await send(0, { op: "play" }); await both(true); await wait(600); const p4 = await peak(); await send(0, { op: "stop" }); await both(false);
		ck("  a project opens with it, New without", file === 2 && fresh.join() === all.join() && again.join() === three.join() && p4.filter(x => x > .003).length === 1, { fresh, again, p4 });
		/* M/S off ends the solo of both at once; the other machine's own mutes stay */
		{ await key(1, 0); await wait(400); const l = []; for (const i of [0, 1]) { await front(i); await send(1 - i, { op: "mute", t: 4, on: true }); await key(0, 0); await key(1, 0); await wait(500); const had = await s(); await F[i].evaluate(i => { document.querySelector("#toast").textContent = ""; if (i) document.querySelector("#allon").click(); else unmuteAll(); }, i); await wait(500); l.push([had, await s(), await line(i), await F[1 - i].evaluate(() => MutePads.face.tracks().flatMap((t, n) => t.muted ? [n + 1] : []).join())]); await send(1 - i, { op: "mute", t: 4, on: false }); await wait(400); }
			ck("  M/S off ends the solo of both in one press, the other's mutes stay", l.every(([had, now, said, m]) => had.every(x => x.startsWith("1 false 1")) && now.every(x => x.startsWith(" false 1")) && said === "Every track unmuted and unsoloed" && m === "5"), l); await key(1, 0); await wait(400); }
		/* a file with a solo on one machine, opened while the other has one */
		const load = async () => { await F[0].evaluate(() => { MDMM_WEB.pair.apis().forEach((a, i) => a.load(__file[i])); }); await wait(1500); await until(() => Pair.state.sides.every(x => x.up), 8000); await wait(1200); };
		await key(0, 0); await wait(300); await key(1, 0); await wait(500); const other = await s(); await load(); const over1 = await s(); await send(0, { op: "play" }); await both(true); await wait(600); const p5 = await peak(); await send(0, { op: "stop" }); await both(false);
		await key(0, 0); await wait(300); await key(1, 0); await wait(500); await F[0].evaluate(async () => { window.__file = await Promise.all(MDMM_WEB.pair.apis().map(a => a.project())); }); await key(1, 0); await wait(300); await key(0, 0); await wait(500); await load(); const over2 = await s();
		await send(0, { op: "play" }); await both(true); await wait(600); const p6 = await peak(); await send(0, { op: "stop" }); await both(false);
		ck("  a file's solo stays when the other machine had one, both ways", other[0].startsWith("1 false 1") && other[1].startsWith(" true 0") && over1.join() === three.join() && over2.join() === other.join() && [p5, p6].every(l => l.filter(x => x > .003).length === 1), { other, over1, over2, p5, p6 });
		await F[1].evaluate(() => { document.querySelector("#toast").textContent = ""; }); await front(1); await p.evaluate(() => Pair.setSync(false)); await F[1].evaluate(() => { document.querySelector("#toast").textContent = ""; }); await send(1, { op: "play" }); await wait(500); const why = await line(1); await send(1, { op: "stop" }); await wait(400); await p.evaluate(() => Pair.setSync(true)); await wait(500);
		ck("  with the sync off, Play on the silent one says why", why === "SOLO ON THE MACHINEDRUM", why); await key(0, 0); await wait(300); await key(1, 0); await wait(500);
		await front(0); await F[0].evaluate(() => document.querySelector("#allon").click()); await wait(500); ck("  M/S off on the silent machine takes it off", (await s()).join() === all.join(), await s()); }
	/* Undo while a live recording runs: one round of the pattern, on the machine in front only, and never past the start of the take */
	{
		await send(0, { op: "tempo", bpm: 120 }); await wait(300);
		await still(); const p0 = (await st()).sides[0].pat; await front(0); await F[0].evaluate(() => { Shelf.beat(false); }); await until(x => { const l = Pair.state.sides; return l[0].pat !== x && l[0].pat === l[1].pat; }, 15000, p0); await still(); await wait(900);
		const hits = i => F[i].evaluate(i => i ? S.tracks.reduce((n, t) => n + (t.steps || []).filter(s => s && s.n?.length).length, 0) : Docs.patterns[machineState().pattern.current].tracks.reduce((n, t) => n + t.trigs.length, 0), i);
		const take = i => F[i].evaluate(i => { const h = i ? HOST.history() : { take: V.take, undo: V.undoCount }; return [h.take, h.undo].join(); }, i);
		const hit = i => F[i].evaluate(async i => { const m = { t: i ? 0 : 2, pitch: 0 }; Bridge.send({ op: "noteOn", vel: 100, ...m }); await new Promise(r => setTimeout(r, 60)); Bridge.send({ op: "noteOff", ...m }); }, i);
		const press = async (i, redo) => { await front(i); await F[i].evaluate(redo => { document.querySelector("#toast").textContent = ""; document.querySelector(redo ? "#redo" : "#undo").click(); }, redo); await wait(450); return F[i].evaluate(() => document.querySelector("#toast").textContent); };
		const state = async () => [await hits(0), await hits(1), await take(0), await take(1)].join(" "), same = (a, b) => a.toUpperCase() === b;
		await F[0].evaluate(() => { document.activeElement?.blur?.(); });
		/* in the count-in: the beat just made stays */
		await F[0].evaluate(() => { DeskClick.set("count", true); }); await send(0, { op: "record" }); await wait(500); const pat0 = (await st()).sides[0].pat, early = await press(0);
		ck("Undo in the count-in: nothing in the take yet, the new beat stays", same(early, "NOTHING MORE IN THIS TAKE") && (await st()).sides[0].pat === pat0, early);
		await both(true); await F[0].evaluate(() => { DeskClick.set("count", false); }); await send(1, { op: "record", mode: "live" }); await wait(400);
		const start = await state(), none = await press(0), start2 = await state(); ck("  and right after it", same(none, "NOTHING MORE IN THIS TAKE") && start === start2 && /^0 0 0,\d+ 0,\d+$/.test(start), [none, start, start2]);
		/* a hit on both, in two rounds */
		const middle = () => until(() => { const s = Pair.state.sides[0].step; return s >= 3 && s <= 5; }, 5000);
		await middle(); await hit(0); await hit(1); await wait(1000); await middle(); await wait(250); await hit(0); await hit(1); await wait(700);
		const full = await state(), one = await press(0), a = await state(), back = await press(1), b2 = await state(), again = await press(0, true), c2 = await state();
		ck("both record: Undo takes back a round of the machine in front only", /^2 2 2,\d+ 2,/.test(full) && /^1 2 1,\d+ 2,/.test(a) && same(one, "UNDONE: RECORDING"), [full, one, a]);
		ck("  and on the other one", /^1 1 1,\d+ 1,/.test(b2) && same(back, "UNDONE: RECORDING"), [back, b2]);
		ck("  Redo brings it back, the recording goes on", /^2 1 2,\d+ 1,/.test(c2) && same(again, "DONE AGAIN: RECORDING") && (await st()).sides.every(s => s.playing), [again, c2]);
		await press(0); await press(0); const past = await press(0), d2 = await state(); ck("  never past the start of the take", same(past, "NOTHING MORE IN THIS TAKE") && /^0 1 0,/.test(d2) && (await st()).sides[0].pat === pat0, [past, d2]);
		/* only the other one records: the beat made on both stays on both */
		await send(0, { op: "play" }); await wait(600); if (!(await st()).sides[0].playing) { await send(0, { op: "play" }); await both(true); } if (!await F[1].evaluate(() => S.rec)) await send(1, { op: "record", mode: "live" }); await wait(500);
		const tk = [await take(0), await take(1)], stop = await press(0); ck("  the other one records still: the new beat can't go yet", tk[0].startsWith(",") && !tk[1].startsWith(",") && same(stop, "STOP RECORDING, THEN UNDO") && (await st()).sides.every(s => s.pat === pat0), [tk, stop]);
		await send(1, { op: "stop" }); await both(false); await wait(900);
		const left = await take(1); await press(1); const e2 = await state(); ck("after Stop the rounds are steps still", left.startsWith(",") && /^0 0 /.test(e2), [left, e2]);
		/* the page goes right after an Undo: what was taken back stays away */
		await front(0); await send(0, { op: "record" }); await both(true); await middle(); await hit(0); await wait(900); const kept = await hits(0); await F[0].evaluate(() => { document.querySelector("#undo").click(); }); await wait(1200);	/* a beat that plays writes its state a little at a time */
		await p.close(); await open(""); await up(); await wait(1500); ck("the page closed a second after an Undo: it stays taken back", kept === 1 && await hits(0) === 0 && (await st()).sides.every(s => s.pat === pat0), [kept, await hits(0), (await st()).sides.map(s => s.pat)]);
	}
	/* the tabs' names; a value moved by quick drags stays (no double-click), a run of the wheel or the arrow keys is one Undo step */
	{
		ck("the tabs: MD Editor and MM Editor", (await p.evaluate(() => [...document.querySelectorAll("[role=tab]")].map(b => b.textContent.trim()).join())) === "MD Editor,MM Editor", await p.title());
		for (const i of [0, 1]) {
			await front(i); await F[i].evaluate(() => document.querySelector('[data-ws="sound"]').click()); await wait(500);
			const who = i ? "Monomachine" : "Machinedrum", q = i ? '#main .pc[data-g="FLT"][data-n="0"][data-t="0"]' : '#main .pc[data-g="fx"][data-n="SRR"]', q2 = i ? '#main .pc[data-g="EFX"][data-n="6"][data-t="0"]' : '#main .pc[data-g="syn"][data-n="DEC"]';
			const off = await p.evaluate(i => { const r = document.querySelectorAll("iframe")[i].getBoundingClientRect(); return [r.x, r.y]; }, i);
			const at = async q => { const r = await F[i].evaluate(q => { const r = document.querySelector(q).getBoundingClientRect(); return [r.x + r.width / 2, r.y + r.height / 2]; }, q); return [r[0] + off[0], r[1] + off[1]]; };
			const v = q => F[i].evaluate(q => getV(document.querySelector(q)), q), undos = () => F[i].evaluate(i => i ? HOST.history().undo : V.undoCount, i);
			const drag = async (x, y, d, n) => { await p.mouse.move(x, y); await p.mouse.down({ clickCount: n }); for (let k = 1; k < 5; k++) await p.mouse.move(x, y - d * k / 4); await p.mouse.up({ clickCount: n }); await wait(60); };
			await F[i].evaluate(q => setV(document.querySelector(q), 20), q); await F[i].evaluate(i => i && commit(), i); await wait(300);
			let [x, y] = await at(q); await drag(x, y, 12, 1); const a = await v(q); await drag(x, y, 12, 2); await wait(400); const b = await v(q); await drag(x, y, 4, 1); await drag(x, y, 4, 2); await wait(400); const c = await v(q);
			ck(who + ": quick drags on one value add up, none is a double-click", a > 20 && b - a === a - 20 && c > b && c < 64 + 20 && c !== 64, [a, b, c]);
			await p.mouse.dblclick(x, y); await wait(400); ck("  a double-click still brings the default", await v(q) === 64, await v(q));
			[x, y] = await at(q2); await p.mouse.move(x, y); await wait(800);
			const n0 = await undos(), v0 = await v(q2), up1 = v0 > 100 ? 40 : -40; for (let k = 0; k < 8; k++) { await p.mouse.wheel(0, up1); await wait(k === 4 ? 450 : 40); } await wait(1000);
			const n1 = await undos(), v1 = await v(q2); for (let k = 0; k < 3; k++) { await p.mouse.wheel(0, up1); await wait(40); } await wait(1000); const n2 = await undos(), v2 = await v(q2);
			ck(who + ": a run of the wheel is one Undo step, the next run another", n1 === n0 + 1 && n2 === n0 + 2 && Math.abs(v1 - v0) === 8 && Math.abs(v2 - v1) === 3, [n0, n1, n2, v0, v1, v2]);
			await F[i].evaluate(q => document.querySelector(q).focus(), q2); for (let k = 0; k < 5; k++) { await p.keyboard.press(up1 < 0 ? "ArrowUp" : "ArrowDown"); await wait(60); } await wait(1000); const n3 = await undos(), v3 = await v(q2);
			ck("  the arrow keys too", n3 === n2 + 1 && Math.abs(v3 - v2) === 5, [n3, v3]);
			await F[i].click("#undo"); await wait(400); const u1 = await v(q2); await F[i].click("#undo"); await wait(400); const u2 = await v(q2); await F[i].click("#undo"); await wait(400); ck("  Undo takes back run after run", u1 === v2 && u2 === v1 && await v(q2) === v0, [u1, u2, await v(q2)]);
		}
	}
	/* light and dark: one small switch for both, kept for the next visit; a site sets it from its own bar */
	{
		const plates = () => Promise.all(F.map(f => f.evaluate(() => document.documentElement.dataset.plate + S.plate))), dark = () => p.evaluate(() => document.querySelector("#look").classList.contains("dark"));
		await front(0); const l0 = [await plates(), await dark()]; await p.click("#look"); await wait(300); const l1 = [await plates(), await dark(), await p.evaluate(() => document.querySelector("#look").title)];
		await p.screenshot({ path: D + "pair-look-1.png" }); await p.click("#look"); await wait(300); const l2 = [await plates(), await dark()]; await p.screenshot({ path: D + "pair-look-2.png" });
		const DK = "mk2mk2,mk2dmk2d", LT = "mk1mk1,mk2mk2"; ck("one switch for the look of both editors", l0[1] === (l0[0].join() === DK) && [l0, l1, l2].map(x => x[0].join() === (x[1] ? DK : LT)).every(Boolean) && l1[1] !== l0[1] && l2[1] === l0[1], [l0, l1, l2]);
		/* one changed alone, in its own menu: the switch follows the editor in front */
		await F[1].evaluate(() => setPlate("mk1")); await F[0].evaluate(() => setPlate("mk2")); await wait(300); const a = await dark(); await front(1); await wait(200); const c1 = await dark(); await p.click("#look"); await wait(200); const l3 = await plates(); await p.click("#look"); await wait(200); const l4 = await plates();
		ck("  it shows the editor in front; an MKI comes back as one", a && !c1 && l3.join() === DK && l4.join() === "mk1mk1,mk1mk1", [a, c1, l3, l4]);
		await F[1].evaluate(() => setPlate("mk2")); await p.click("#look"); await wait(200); await p.close(); await open(""); await up(); await wait(500); ck("  kept for the next visit", (await plates()).join() === DK && await dark(), await plates());
	}
	for (const i of [0, 1]) { await front(i); await F[i].evaluate(() => { DeskClick.set("first", true); document.activeElement?.blur?.(); document.querySelector("#rec").click(); }); await wait(200); const on = await F[i].evaluate(() => DeskClick.armed); await p.keyboard.press("Escape"); await wait(200);
		ck(`Escape gives First hit starts up, on the ${i ? "MM" : "MD"}`, on && !await F[i].evaluate(() => { const a = DeskClick.armed; DeskClick.set("first", false); return a; })); }
	await front(0);
	}
	console.log("console:", log.join("\n") || "clean"); if (log.length) bad++;
	console.log(bad ? bad + " FAILED" : "ALL OK");
	await b.close(); process.exit(bad ? 1 : 0);
})().catch(e => { console.error("CRASH", e.message.slice(0, 900)); process.exit(1); });
