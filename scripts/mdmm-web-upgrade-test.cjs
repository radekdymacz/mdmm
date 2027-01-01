/* Work saved with the pages that are live now opens in the new pages: the same address, the same browser store.
   node scripts/mdmm-web-upgrade-test.cjs <folder with old pair.html, phone.html> <folder with new ones> <shots>;  MDMM_PLAYWRIGHT, MDMM_CHROME (optional) */
const { chromium } = require(process.env.MDMM_PLAYWRIGHT || "playwright"), http = require("http"), fs = require("fs"), path = require("path");
const [OLD, NEW, D] = process.argv.slice(2).map(x => path.resolve(x)); fs.mkdirSync(D, { recursive: true });
let dir = OLD, bad = 0; const log = [], ck = (n, ok, x = "") => { if (!ok) bad++; console.log((ok ? "ok   " : "FAIL ") + n, typeof x === "string" ? x : JSON.stringify(x)); };
const srv = http.createServer((q, r) => { const f = path.join(dir, path.basename(q.url.split(/[?#]/)[0])); if (!fs.existsSync(f)) { r.writeHead(404); return r.end(); } r.writeHead(200, { "content-type": "text/html", "cache-control": "no-store" }); fs.createReadStream(f).pipe(r); });
/* every value of the old is in the new; the new may have more */
const diff = (a, b, at = "", out = []) => { if (a && typeof a === "object") { if (!b || typeof b !== "object") out.push(at + ": gone"); else for (const k in a) diff(a[k], b[k], at + "." + k, out); } else if (a !== b && !(a == null && b == null)) out.push(`${at}: ${a} -> ${b}`); return out; };
/* what is heard, in any frame */
const tap = () => { const k = AudioNode.prototype.connect; AudioNode.prototype.connect = function (d, ...a) { if (d === this.context.destination) { const an = this.context.createAnalyser(); an.fftSize = 16384; k.call(this, an); (window.top.__ans = window.top.__ans || []).push(an); } return k.call(this, d, ...a); };
	window.__level = () => Math.max(0, ...(window.top.__ans || []).map(a => { const f = new Float32Array(16384); a.getFloatTimeDomainData(f); return Math.max(...f.map(Math.abs)); })); };
const watch = (p, w) => { p.on("console", m => { if ((m.type() === "error" || /page error/.test(m.text())) && !/ScriptProcessor|AudioContext|favicon|404/.test(m.text())) log.push(w + ": " + m.text().slice(0, 300)); }); p.on("pageerror", e => log.push(w + " PAGEERROR " + String(e.stack || e).slice(0, 400))); };
(async () => {
	await new Promise(ok => srv.listen(0, "127.0.0.1", ok)); const base = `http://127.0.0.1:${srv.address().port}/`;
	const b = await chromium.launch({ args: ["--mute-audio", "--autoplay-policy=no-user-gesture-required"], ...(process.env.MDMM_CHROME ? { executablePath: process.env.MDMM_CHROME } : {}) });
	try {
		{	/* both editors */
			const c = await b.newContext({ viewport: { width: 1440, height: 860 } }); await c.addInitScript(tap); let p, F;
			const open = async w => {
				p = await c.newPage(); watch(p, w); await p.goto(base + "pair.html"); await p.waitForFunction(() => window.Pair && Pair.state.sides.length === 2 && Pair.state.sides.every(Boolean), null, { timeout: 60000 }); await p.waitForTimeout(1500);
				F = []; for (const x of p.frames().filter(x => x !== p.mainFrame())) F[await x.evaluate(() => MDMM_WEB.mono ? 1 : 0)] = x;
				await p.waitForFunction(() => Pair.state.sides.every(s => s.up), null, { timeout: 60000 }); await p.waitForTimeout(5000);
			};
			const send = (i, m) => F[i].evaluate(m => new Promise(ok => Bridge.send(m, { onResult: ok })), m);
			const read = async () => [await F[0].evaluate(() => { const g = machineState().pattern.current, k = machineState().kit.current; return JSON.parse(JSON.stringify({ g, k, pat: Docs.patterns[g], work: Docs.workingKit, names: Docs.kits, tempo: Pairless() })); function Pairless() { return parent.Pair.state.sides[0].bpm; } }),
				await F[1].evaluate(() => JSON.parse(JSON.stringify({ pat: S.pat, kit: S.kit, tracks: S.tracks.map(t => ({ ...t, solo: 0 })), multi: S.multi, menv: S.menv, kits: S.kits, tempo: S.bpm, patKit: S.patKit })))];
			await open("old pair");
			const one = await read(), t = one[1].pat, k = one[1].kit, dk = one[0].k, dp = one[0].g;
			const r = [await send(1, { op: "param", k, t: 0, page: 1, i: 6, v: 47 }), await send(1, { op: "param", k, t: 2, page: 2, i: 0, v: 21 }), await send(1, { op: "step", p: t, t: 1, s: 2, v: { n: [63], a: true, f: true, l: true } }),
				await send(0, { op: "param", k: dk, t: 0, i: 3, v: 58 }), await send(0, { op: "level", k: dk, t: 5, v: 77 }), await send(0, { op: "tempo", bpm: 117 })];
			await p.waitForTimeout(9000); const was = await read();
			ck("old page: the changes are on it", diff(one[0].work, was[0].work).length > 0 && diff(one[1].tracks, was[1].tracks).length >= 3 && was[1].tempo === 117, { md: diff(one[0], was[0]).slice(0, 5), mm: diff(one[1], was[1]).slice(0, 5), r: JSON.stringify(r).slice(0, 200) });
			await p.close(); dir = NEW; await open("new pair"); await p.screenshot({ path: D + "/pair-md.png" });
			const now = await read(), d0 = diff(was[0], now[0]), d1 = diff(was[1], now[1]);
			ck("new page: Machinedrum work as it was", !d0.length, d0.slice(0, 12)); ck("new page: Monomachine work as it was", !d1.length, d1.slice(0, 12));
			ck("  names of kits", JSON.stringify(now[1].kits).length > 50, JSON.stringify(now[1].kits).slice(0, 160));
			await p.mouse.click(700, 5); await p.evaluate(() => Pair.show(1)); await p.waitForTimeout(500); await F[1].evaluate(() => Bridge.send({ op: "play" })); await p.waitForTimeout(3000);
			ck("new page: both play", await p.evaluate(() => Pair.state.sides.every(s => s.playing)), await p.evaluate(() => Pair.state.sides.map(s => [s.playing, s.bpm]))); ck("  and are heard", await p.evaluate(() => __level()) > 0.02, String(await p.evaluate(() => __level()))); await p.screenshot({ path: D + "/pair-mm.png" });
			await F[1].evaluate(() => Bridge.send({ op: "stop" })); await p.waitForTimeout(7000);
			/* back to the old page, should the site have to go back */
			await p.close(); dir = OLD; await open("old pair again"); const back = await read(), core = x => [{ ...x[0], names: 0 }, { ...x[1], kits: 0, patKit: 0 }], e0 = diff(core(was)[0], core(back)[0]), e1 = diff(core(was)[1], core(back)[1]);	/* names arrive late */
			ck("old page again: the work is still there", !e0.length && !e1.length, [e0.slice(0, 4), e1.slice(0, 4)]);
			await p.close(); dir = NEW; await open("new pair, sounds"); await p.mouse.click(700, 5); await p.evaluate(() => Pair.show(1)); await p.waitForTimeout(400);
			const kk = (await read())[1].kit, made = []; for (const group of ["pads", "brass", "plucks", "keys", "organs", "leads", "bass"]) {
				const a = await send(1, { op: "soundMake", k: kk, t: 0, group, seed: 11 }); await p.waitForTimeout(500); await F[1].evaluate(() => Bridge.send({ op: "noteOn", vel: 100, t: 0, pitch: 60 })); let top = 0;	/* plucks are over soon, others come slowly */
				for (let n = 0; n < 5; n++) { await p.waitForTimeout(280); top = Math.max(top, await p.evaluate(() => __level())); }
				made.push([group, a.ok, +top.toFixed(3)]); await F[1].evaluate(() => Bridge.send({ op: "noteOff", t: 0, pitch: 60 })); await p.waitForTimeout(300); }
			ck("a new sound of each group is taken and heard", made.every(x => x[1] && x[2] > 0.01 && x[2] <= 1), made); await p.waitForTimeout(1500); await p.screenshot({ path: D + "/pair-sounds.png" }); await c.close();
		}
		{	/* phone */
			dir = OLD; const c = await b.newContext({ viewport: { width: 390, height: 844 }, hasTouch: true, isMobile: true }); await c.addInitScript(tap); let p;
			const open = async w => { p = await c.newPage(); watch(p, w); await p.goto(base + "phone.html"); await p.waitForTimeout(700); await p.touchscreen.tap(195, 380); await p.waitForFunction(() => !document.querySelector("#boot"), null, { timeout: 30000 }); await p.waitForTimeout(4000); };
			const read = () => p.evaluate(() => models.map(m => JSON.parse(JSON.stringify({ kit: m.kit, pat: m.pat, tempo: m.tempo, sound: [0, 1, 2].map(t => [0, 1, 2, 8, 9, 16, 17].map(i => { try { return m.val(t, i); } catch (e) { return null; } })) }))));
			await open("old phone"); const one = await read();
			await p.evaluate(() => models.forEach((m, i) => { m.set(0, i ? 9 : 1, 45, 1); m.set(1, i ? 16 : 2, 33, 1); })); await p.waitForTimeout(8000); const was = await read();
			ck("old phone page: the changes are on it", was.every((w, i) => diff(one[i], w).length > 0), was.map((w, i) => diff(one[i], w).slice(0, 3)));
			await p.close(); dir = NEW; await open("new phone"); const now = await read(), d = diff(was, now); ck("new phone page: the work as it was", !d.length, d.slice(0, 10)); await p.evaluate(() => { for (const m of models) m.m.send({ op: "play" }); }); await p.waitForTimeout(2500); ck("new phone page: plays and is heard", await p.evaluate(() => __level()) > 0.02, String(await p.evaluate(() => __level()))); await p.screenshot({ path: D + "/phone.png" }); await c.close();
		}
	} finally { await b.close(); srv.close(); }
	ck("no page errors", !log.length, log.slice(0, 8)); console.log(bad ? `${bad} FAILED` : "all right"); process.exit(bad ? 1 : 0);
})().catch(e => { console.error("STOPPED", e); process.exit(1); });
