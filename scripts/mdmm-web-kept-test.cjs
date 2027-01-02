/* What the pages keep (source/elektron/web/page/mdmmKept.js) and what they do when something is wrong: a page closed right after an edit, two
   tabs, a store that refuses, a damaged project; on the phone also a held Roll, two saves at once, the microphone and large or damaged sounds.
     node scripts/mdmm-web-kept-test.cjs [folder with the pages] [pair|edges|phone|phone-edges|mixed]
   About two minutes each; edges and phone-edges one, and only when named. Needs playwright (MDMM_PLAYWRIGHT). Exits 1 on a failure. */
"use strict";
const path = require("path"), { chromium } = require(process.env.MDMM_PLAYWRIGHT || "playwright");
const dir = path.resolve(process.argv[2] || path.join(__dirname, "../temp/web-pages")), only = process.argv[3] || "", file = n => "file://" + encodeURI(path.join(dir, n + " Editor.html"));
let bad = 0; const ck = (n, ok, x = "") => { if (!ok) bad++; console.log((ok ? "ok   " : "FAIL ") + n, typeof x === "string" ? x : JSON.stringify(x)); };
const wait = ms => new Promise(r => setTimeout(r, ms)), log = [];
const until = async (what, ms = 15000) => { for (let n = 0; n < ms / 50; n++) { if (await what()) return true; await wait(50); } return false; };
/* a store that takes nothing once window.__full is set; a microphone whose first question is refused late */
const pretend = () => {
	const put = IDBObjectStore.prototype.put; IDBObjectStore.prototype.put = function (...a) { const r = put.apply(this, a); let full = false; try { full = top.__full; } catch (_) { /* */ } if (full) { const t = this.transaction; queueMicrotask(() => { try { t.abort(); } catch (_) { /* twice */ } }); } return r; };
	delete window.showSaveFilePicker;
	const d = navigator.mediaDevices; if (!d) return; const real = d.getUserMedia.bind(d); window.__tracks = []; let n = 0;
	d.getUserMedia = async o => { if (!n++) { await new Promise(r => { window.__refuse = r; }); throw new DOMException("", "NotAllowedError"); } const s = await real(o); window.__tracks.push(...s.getTracks()); return s; };
};
const flip = s => { const p = JSON.parse(s), l = p.machines || [p], a = [...l[0].state], i = Math.floor(a.length / 2); a[i] = a[i] === "A" ? "B" : "A"; l[0].state = a.join(""); return JSON.stringify(p); };
const cut = s => { const p = JSON.parse(s), l = p.machines || [p]; l[0].state = l[0].state.slice(0, 4000); return JSON.stringify(p); };

/* a button pressed the way a person does, at its middle: it has to be the thing that is there */
const real = async (p, f, name, touch) => {
	let h = null; await until(async () => (h = (await f.evaluateHandle(n => [...document.querySelectorAll("button")].find(x => x.textContent.trim().startsWith(n) && x.getBoundingClientRect().width > 0) || null, name)).asElement()), 9000); if (!h) return false;
	await wait(400); const r = await h.boundingBox(), x = r.x + r.width / 2, y = r.y + r.height / 2; if (touch) await p.touchscreen.tap(x, y); else await p.mouse.click(x, y); await wait(300);
	return !await h.evaluate(e => e.isConnected && e.getBoundingClientRect().width > 0);
};

async function pair(b) {
	const errors = p => p.on("pageerror", e => log.push("pair: " + e.message));
	const open = async c => {
		const p = await c.newPage(); errors(p); await p.goto(file("Machinedrum and Monomachine"));
		return up(p);
	};
	const up = async p => {
		await p.waitForFunction(() => window.Pair && Pair.state.sides.every(x => x && x.up), null, { timeout: 60000 });
		let f, mm; await until(async () => { f = mm = null; for (const x of p.frames()) if (x !== p.mainFrame()) { const m = await x.evaluate(() => MDMM_WEB.mono).catch(() => null); if (m) mm = x; else if (m === false) f = x; } return f && mm; });
		await until(() => f.evaluate(() => mdmmWeb.state.kept > 0), 20000); await wait(1200);
		const row = () => f.evaluate(() => [...document.querySelectorAll("#seq .st")].slice(32, 64).map(e => /\bon\b/.test(e.className) ? "x" : ".").join(""));
		const press = async i => { let r = null; await until(async () => { const e = (await f.$$("#seq .st"))[32 + i]; return r = e && await e.boundingBox().catch(() => null); });	/* drawn anew in between: asked again */ await p.mouse.click(r.x + r.width / 2, r.y + r.height / 2); };
		const text = () => f.evaluate(() => document.body.innerText);
		return { p, f, mm, row, press, text, about: () => f.evaluate(() => Files.state) };
	};
	const fresh = () => b.newContext({ viewport: { width: 1440, height: 900 }, acceptDownloads: true }).then(async c => { await c.addInitScript(pretend); return c; });
	if (only === "edges") return edges(b, { fresh, open, up });
	{	/* the desk reads some hundred documents at the start: the page draws itself now and then, not for each */
		const c = await fresh(); await c.addInitScript(() => addEventListener("DOMContentLoaded", () => { if (typeof renderPage !== "function") return; const r = renderPage; window.__drawn = 0; window.renderPage = renderPage = () => { window.__drawn++; r(); }; }));
		const t = await open(c); await wait(5000); const n = await t.f.evaluate(() => window.__drawn); ck("the start: drawn a few times, not for every document", n > 0 && n < 16, String(n)); ck("  and every document arrived", await t.f.evaluate(() => Object.keys(Docs.patterns).length === 128 && Object.keys(Docs.kits).length === 64)); await c.close();
	}
	for (const [how, ms] of [["stopped, closed at once", 0], ["stopped, 0.4 s", 400], ["playing, 0.4 s", 400]]) {
		const c = await fresh(); let t = await open(c); const was = await t.row();
		if (how[0] === "p") { await t.p.mouse.click(700, 5); await t.f.evaluate(() => cmd("play", {})); await wait(1500); }
		const i = was.indexOf("."); await t.press(i); await until(async () => (await t.row()) !== was, 3000); const mine = await t.row(); await wait(ms);
		await t.p.reload(); t = await up(t.p); ck(`an edit is there again (${how})`, mine !== was && await until(async () => (await t.row()) === mine, 8000), [was, mine, await t.row()]);
		if (!ms) { await wait(7000); await t.p.reload(); t = await up(t.p); ck("  and after one more reload", await until(async () => (await t.row()) === mine, 8000), await t.row()); }
		await c.close();
	}
	{	/* a second tab opened right after an edit brings that edit back: it is the first one's work still, which goes on as it was */
		const c = await fresh(), one = await open(c); await one.f.evaluate(() => cmd("play", {})); await wait(7000); const was = await one.row(), i = was.indexOf("."), k = was.indexOf(".", i + 1); await one.press(i); await wait(600);
		const two = await open(c); ck("a second tab opened right after an edit has it", await until(async () => (await two.row())[i] === "x", 6000)); await one.p.bringToFront(); await one.press(k); await wait(9000); ck("  the first one goes on and hears nothing", !/another tab/i.test(await one.text()));
		const three = await open(c); ck("  and its work is what is kept", await until(async () => { const r = await three.row(); return r[i] === "x" && r[k] === "x"; }, 6000), await three.row()); await c.close();
	}
	{
		const c = await fresh(), one = await open(c), two = await open(c); const was = await one.row(), i = was.indexOf("."), k = was.indexOf(".", i + 1);
		await one.p.bringToFront(); await wait(7000); await one.press(i); await wait(7000); ck("two tabs: the one that is worked in hears nothing", !/another tab/i.test(await one.text()));
		await two.p.bringToFront(); await two.press(k); ck("  the other one says that it does not keep its work", await until(async () => /another tab/i.test(await two.text()), 9000));
		await wait(1000); const three = await open(c); await until(async () => (await three.row())[i] === "x", 6000); const now = await three.row(); ck("  and the first one's is there", now[i] === "x" && now[k] === was[k], [was, now]); await three.p.close();
		await two.p.bringToFront(); ck("  Leave it, by a click", await real(two.p, two.f, "Leave it")); const m = (await two.row()).indexOf("."); await two.press(m); const said = []; for (let n = 0; n < 9; n++) { await wait(1000); said.push(await two.about()); }
		ck("  it goes on saying so while the other machine is kept", said.every(a => /another tab/i.test(a.unkept) && !a.auto), said.find(a => !a.unkept || a.auto) || said[0].unkept); ck("  in the other editor's File menu too", /another tab/i.test((await two.mm.evaluate(() => Files.state)).unkept));
		await two.p.reload(); Object.assign(two, await up(two.p)); await until(async () => (await two.row())[i] === "x", 6000); await one.p.bringToFront(); const o = (await one.row()).indexOf(".", k + 1); await one.press(o); await wait(7000);
		await two.p.bringToFront(); await two.press(k); ck("  asked again after a reload; Keep this tab's work, by a click", await real(two.p, two.f, "Keep this tab")); ck("  and then it says when it was kept", await until(async () => { const a = await two.about(); return !!a.auto && !a.unkept; }, 9000), await two.about());
		const four = await open(c); await until(async () => (await four.row())[k] === "x", 6000); const then = await four.row(); ck("  the store has this tab's work, not the other one's", then[k] === "x" && then[i] === "x" && then[o] === ".", [was, then]); await c.close();
	}
	{
		const c = await fresh(), t = await open(c); await wait(6000); ck("kept by itself: the File menu says when", !!(await t.about()).auto && !(await t.about()).unkept, await t.about());
		await t.p.evaluate(() => { window.__full = true; }); const was = await t.row(); await t.press(was.indexOf("."));
		ck("a store that refuses: the page says so", await until(async () => /does not keep your work/.test(await t.text()), 9000)); const a = await t.about(); ck("  and no longer that it kept it", !a.auto && !!a.unkept, a);
		await t.f.evaluate(() => [...document.querySelectorAll(".webcard button")].forEach(x => x.click())); await t.p.evaluate(() => { window.__full = false; }); await t.press(was.lastIndexOf("."));
		ck("  until it takes it again", await until(async () => { const a = await t.about(); return !!a.auto && !a.unkept; }, 9000)); await c.close();
	}
	{
		const c = await fresh(), t = await open(c), was = await t.row(); await t.press(was.indexOf(".")); await wait(500); const mine = await t.row();
		const [d] = await Promise.all([t.p.waitForEvent("download"), t.f.evaluate(() => mdmmWeb.saveProject(true))]), good = require("fs").readFileSync(await d.path(), "utf8");
		for (const [n, s] of [["one letter is another", flip(good)], ["its end is missing", cut(good)], ["no base64", good.replace(/"state":"..../, '"state":"%%%%')]]) {
			await t.f.evaluate(s => mdmmWeb.openProject(new File([s], "Song.mdmmweb"), true), s); await wait(2500);
			ck(`a damaged project (${n}) changes nothing, and the page says so`, (await t.row()) === mine && /is damaged and was not opened/.test(await t.text()), await t.row()); await t.f.evaluate(() => [...document.querySelectorAll(".webcard button")].forEach(x => x.click()));
		}
		await t.press(mine.indexOf(".")); await wait(500); await t.f.evaluate(s => mdmmWeb.openProject(new File([s], "Song.mdmmweb"), true), good); ck("the whole one opens", await until(async () => (await t.row()) === mine, 9000), await t.row());
		await t.p.reload(); const u = await up(t.p); ck("  and is there after a reload at once", await until(async () => (await u.row()) === mine, 8000), await u.row()); await c.close();
	}
}

async function phone(b) {
	const fresh = () => b.newContext({ viewport: { width: 390, height: 760 }, hasTouch: true, isMobile: true, acceptDownloads: true, permissions: ["microphone"] }).then(async c => { await c.addInitScript(pretend); return c; });
	const up = async p => {
		await wait(1200); await p.touchscreen.tap(195, 380); await p.waitForFunction(() => !document.querySelector("#boot") && machines.every(m => m.up && m.node), null, { timeout: 60000 }); await until(() => p.evaluate(() => machines.every(m => !m.back && !m.returning && m.docs.workingKit)), 20000); await wait(1500);
		return { p, val: () => p.evaluate(() => [models[0].val(0, 0), models[1].val(0, 0)]), set: v => p.evaluate(v => { models.forEach(d => d.set(0, 0, v)); machines.forEach(m => m.flush()); }, v), text: () => p.evaluate(() => document.body.innerText) };
	};
	const open = async c => { const p = await c.newPage(); p.on("pageerror", e => log.push("phone: " + e.message)); await p.goto(file("Phone")); return up(p); };
	if (only === "phone-edges") return phoneEdges(b, { fresh, open, up });
	{
		const c = await fresh(); let t = await open(c); for (const [n, ms] of [[99, 60], [33, 700]]) { await t.set(n); await wait(ms); await t.p.reload(); t = await up(t.p); ck(`a value is there again, closed ${ms} ms after it`, await until(async () => (await t.val()).every(v => v === n), 9000), await t.val()); }
		ck("  and Undo leaves it", await t.p.evaluate(async () => { Acts.undo(); await new Promise(r => setTimeout(r, 800)); return true; })); await c.close();
	}
	{	/* the second tab only brings back or chooses a pattern: nobody's work, so the first one goes on as it was */
		const c = await fresh(), one = await open(c); await one.set(44); await wait(900); const two = await open(c); ck("a second tab opened right after an edit has it", (await two.val()).every(v => v === 44), await two.val());
		await one.p.bringToFront(); await one.set(45); await wait(900); await two.p.evaluate(() => machines[0].send({ op: "select", p: 3, force: true })); await wait(900); await one.p.bringToFront(); await one.set(46); await wait(7000);
		ck("  the first one goes on and hears nothing", !/another tab/i.test(await one.text())); const three = await open(c); ck("  and its work is what is kept", (await three.val())[1] === 46 && await three.p.evaluate(() => machines[0].docs.kits[models[0].kit] !== undefined), await three.val()); await c.close();
	}
	{
		const c = await fresh(), one = await open(c), two = await open(c); await one.p.bringToFront(); await one.set(101); await wait(7000); ck("two tabs: the one that is worked in hears nothing", !/another tab/i.test(await one.text()));
		await two.p.bringToFront(); await two.set(55); ck("  the other one says that it does not keep its work", await until(async () => /another tab/i.test(await two.text()), 9000)); await wait(1000);
		const three = await open(c); ck("  and the first one's is there", (await three.val()).every(v => v === 101), await three.val()); await three.p.close(); await two.p.bringToFront();
		ck("  the Files page goes on saying so", await two.p.evaluate(async () => { const r = []; models[0].set(0, 0, 56); machines.forEach(m => m.flush()); for (let n = 0; n < 8; n++) { await new Promise(r => setTimeout(r, 1000)); r.push(Tools.sheets.files()[1]); } return r.every(t => /Another tab keeps your work/.test(t)); })); await two.set(55);
		ck("  Keep this tab's work, by a tap", await real(two.p, two.p, "Keep this tab", true)); await wait(6000); const four = await open(c); ck("  unless it is told to", (await four.val()).every(v => v === 55), await four.val()); await c.close();
	}
	{
		const c = await fresh(), t = await open(c); await t.p.evaluate(() => { window.__full = true; }); await t.set(77); ck("a store that refuses: the page says so", await until(async () => /not kept/i.test(await t.text()), 9000)); await c.close();
	}
	const c = await fresh(), t = await open(c), p = t.p; await t.set(88); await wait(1200);
	const good = await p.evaluate(async () => JSON.stringify({ format: Files.FORMAT, version: 2, machines: await Promise.all(machines.map(m => m.project())) }));
	for (const s of [flip(good), cut(good)]) { await p.evaluate(s => Acts.openFile(new File([s], "Song.mdmmweb")), s); await wait(500); ck("a damaged project is not opened, and the page says so", /is damaged and was not opened/.test(await t.text()) && (await t.val())[0] === 88, await t.val()); await p.evaluate(() => Acts.close()); }
	ck("a project saved twice at once: both answer", await p.evaluate(() => Promise.race([Promise.all([machines[0].state(), machines[0].state()]).then(l => l.every(x => x.length > 1000)), new Promise(r => setTimeout(() => r(false), 9000))])));
	{	/* Roll, with the finger down when the page goes to another one */
		const n = await p.evaluate(async () => {
			U.mach = 0; paint(); S().roll = true; let n = 0; const real = models[0].noteOn; models[0].noteOn = function (...a) { n++; return real.apply(this, a); };
			const box = document.createElement("div"); box.innerHTML = '<div data-t="0" style="position:fixed;left:0;top:0;width:50px;height:50px"></div>'; document.body.append(box); const on = G.pads.down({ clientX: 20, clientY: 10, pointerId: 77 }, box);
			await new Promise(r => setTimeout(r, 900)); const a = n; quiet(); const b = n; await new Promise(r => setTimeout(r, 1200)); const c = n; G.pads.up({ pointerId: 77 }, on); S().roll = false; box.remove(); models[0].noteOn = real; return [a, c - b];
		}); ck("a held Roll ends with its page", n[0] > 1 && n[1] === 0, n);
	}
	{	/* the two-value pad, touched for less than it takes to begin */
		const n = await p.evaluate(async () => { U.mach = 1; paint(); const q = G.xy.down({ clientX: 200, clientY: 300, pointerId: 5 }, document.body); await new Promise(r => setTimeout(r, 5)); G.xy.up({}, q); await new Promise(r => setTimeout(r, 200)); const n = q.n; U.mach = 0; paint(); return n ?? null; }); ck("a tap on Move leaves no note", n === null, String(n));
	}
	const mic = await p.evaluate(async () => { const w = t => new Promise(r => setTimeout(r, t)); Mic.to = Mic.to || { slot: 40 }; Mic.start(); await w(300); Mic.stop(); await w(200); Mic.start(); for (let i = 0; i < 100 && Mic.state !== "on"; ++i) await w(100); const on = Mic.state; __refuse(); await w(800); const still = Mic.state; Mic.stop(); await w(1500); return [on, still, __tracks.map(x => x.readyState).join(), Mic.state]; });
	ck("the microphone, asked for again before the first answer: it records on, and Stop turns it off", mic.join() === "on,on,ended,", mic);
	const big = await p.evaluate(async () => { const n = 75e6, w = new ArrayBuffer(44 + n * 2), d = new DataView(w), t = (o, s) => [...s].forEach((c, i) => d.setUint8(o + i, c.charCodeAt(0))); t(0, "RIFF"); d.setUint32(4, 36 + n * 2, true); t(8, "WAVEfmt "); [[16, 16, 4], [20, 1, 2], [22, 1, 2], [24, 44100, 4], [28, 88200, 4], [32, 2, 2], [34, 16, 2]].forEach(([o, v, z]) => z === 4 ? d.setUint32(o, v, true) : d.setUint16(o, v, true)); t(36, "data"); d.setUint32(40, n * 2, true); try { await machines[0].file("sample", 40, new File([w], "Long.wav")); return ""; } catch (e) { return String(e); } });
	ck("a sound file of 150 MB is read", big === "", big);
	const wav = await Promise.race([p.evaluate(async () => { const u = new Uint8Array(24), t = (o, s) => [...s].forEach((c, i) => { u[o + i] = c.charCodeAt(0); }); t(0, "RIFF"); t(8, "WAVE"); t(12, "LIST"); u.set([0xf8, 0xff, 0xff, 0xff], 16); await machines[0].file("sample", 40, new File([u], "x.wav")); return "answered"; }), wait(9000).then(() => "the page hangs")]); ck("a damaged WAV of 24 bytes", wav === "answered", wav);
}
/* what the review of the store found: a second tab beside work that is not in the store yet, a kit given up, the first content again */
async function edges(b, { fresh, open, up }) {
	const gone = async t => { await t.p.goto("about:blank"); await t.p.close(); };
	const all = [
		async () => {
			const c = await fresh(), t = await open(c); await until(() => t.f.evaluate(() => Object.keys(Docs.patterns).length === 128)); const k = await t.f.evaluate(() => { const a = Docs.patterns, n = a[0].kit; for (let p = 1; p < 16; p++) if (a[p] && a[p].kit !== n) return [p, a[p].kit]; return null; }); await wait(6000);
			await t.f.evaluate(() => cmd("param", { k: kitDocOf(Docs).slot, t: 0, i: 0, v: 99 })); await wait(600); await t.f.evaluate(p => cmd("select", { p, force: true }), k[0]); await until(() => t.f.evaluate(p => V.pat === p, k[0])); await wait(300); await t.p.reload(); const u = await up(t.p); await wait(6500);
			const now = await u.f.evaluate(p => [V.pat, Docs.patterns[p].kit, kitDocOf(Docs).slot], k[0]); ck("a kit given up, another pattern, closed at once: that pattern keeps its own kit", now.join() === [k[0], k[1], k[1]].join(), [now, k]); await c.close();
		}, async () => {
			const c = await fresh(), one = await open(c); await wait(6000); const two = await open(c); await one.p.bringToFront(); const i = (await one.row()).indexOf("."); await one.press(i); await until(async () => (await one.row())[i] === "x", 3000); await gone(one);
			await two.p.bringToFront(); await two.f.evaluate(() => cmd("pageZoom", { step: 1 })); await wait(1500); await gone(two); const three = await open(c); ck("closed at once beside another tab, which only changes its zoom: the edit is there", await until(async () => (await three.row())[i] === "x", 6000), await three.row()); await c.close();
		}, async () => {
			const c = await fresh(); await c.addInitScript(() => { window.__full = true; }); const t = await open(c); await wait(11000); ck("a store that refuses from the start: the File menu never says kept", !(await t.about()).auto, await t.about());
			await t.press((await t.row()).indexOf(".")); await until(async () => /does not keep your work/.test(await t.text()), 9000); await wait(5500); await t.p.evaluate(() => { window.__full = false; }); ck("  and room again, without another edit: it is kept", await until(async () => { const a = await t.about(); return !!a.auto && !a.unkept; }, 12000), await t.about()); await c.close();
		}, async () => {
			const c = await fresh(), t = await open(c), was = await t.row(); await t.press(was.indexOf(".")); await wait(7000); await t.f.evaluate(() => cmd("machineReset", { how: "factory" })); await until(async () => (await t.row()) === was, 4000); await wait(2500); await t.p.reload(); const u = await up(t.p);
			await wait(1500); ck("the first content again, closed soon after: it stays", (await u.row()) === was, [was, await u.row()]); await c.close();
		}, async () => {
			const c = await fresh(), t = await open(c), w = t.f; const r = await w.evaluate(async () => { const w = t => new Promise(r => setTimeout(r, t)), M = SampleMic; M.start(); await w(300); M.stop(); await w(200); M.start(); for (let i = 0; i < 100 && M.state.state !== "on"; ++i) await w(100); const on = M.state.state; top.__refuse ? top.__refuse() : window.__refuse(); await w(800); const still = M.state.state; M.stop(); await w(2000); return [on, still, M.state.state]; });
			ck("the Sampler's microphone, asked for again before the first answer: Stop ends it", r.join() === "on,on,", r); await c.close();
		}];
	await Promise.all(all.map(f => f().catch(e => ck("a case ran to its end", false, e.message.slice(0, 400)))));
}
async function phoneEdges(b, { fresh, open, up }) {
	const all = [
		async () => {
			const c = await fresh(), one = await open(c); await one.p.evaluate(() => transport(true)); const two = await open(c); await one.p.bringToFront(); await one.set(61); await wait(900); await two.p.bringToFront(); await wait(7000);
			await one.p.close(); await two.p.close(); const three = await open(c); ck("nothing kept yet, and a second tab idle beside the work: the work is there", (await three.val()).every(v => v === 61), await three.val()); await c.close();
		}, async () => {
			const c = await fresh(), t = await open(c); await wait(6000); await t.set(21); await wait(600); await t.p.evaluate(async () => { models.forEach(d => d.set(0, 0, 22)); machines.forEach(m => m.flush()); await Promise.all(machines.map(m => new Promise(r => { m.wanted.push(r); m.ask(); }))); }); await t.p.reload(); const u = await up(t.p);
			ck("closed in the moment the state comes: the last edit is there", await until(async () => (await u.val()).every(v => v === 22), 6000), await u.val()); await u.p.evaluate(() => machines[0].send({ op: "tempo", bpm: 133 })); await wait(700); await u.p.reload(); const x = await up(u.p), g = () => x.p.evaluate(() => machines[0].docs.global.tempo);
			ck("a tempo is there again, closed 700 ms after it", await until(async () => await g() === 133, 6000), String(await g())); await c.close();
		}, async () => {
			const c = await fresh(), t = await open(c), r = await t.p.evaluate(async () => {
				const e = document.body, at = () => { const s = S(), v = D().val(s.tr, Bend.pair()[0]); return v; }; U.mach = 0; paint(); const q = G.xy.down({ clientX: 200, clientY: 300, pointerId: 9 }, e); Touch.by.set(9, { kind: "xy", g: G.xy, p: q, el: e }); await new Promise(r => setTimeout(r, 150)); quiet();
				const a = at(), x = Touch.by.get(9); x.g.move({ clientX: 380, clientY: 10 }, x.p, e); await new Promise(r => setTimeout(r, 300)); const b = at(); Touch.by.delete(9); return [a, b];
			}); ck("a finger still on Move after the page changed turns nothing", r[0] === r[1], r); await c.close();
		}];
	await Promise.all(all.map(f => f().catch(e => ck("a case ran to its end", false, e.message.slice(0, 400)))));
}
/* a computer's page and the phone's in one browser: one store */
async function mixed(b) {
	const c = await b.newContext({ viewport: { width: 1440, height: 900 }, acceptDownloads: true }); await c.addInitScript(pretend);
	const errors = (p, n) => p.on("pageerror", e => log.push(n + ": " + e.message));
	const desk = async p => {
		if (!p) { p = await c.newPage(); errors(p, "desk"); await p.goto(file("Machinedrum and Monomachine")); } else await p.reload();
		await p.waitForFunction(() => window.Pair && Pair.state.sides.every(x => x && x.up), null, { timeout: 60000 }); let md, mm; for (const x of p.frames()) if (x !== p.mainFrame()) { if (await x.evaluate(() => MDMM_WEB.mono)) mm = x; else md = x; }
		await until(() => md.evaluate(() => mdmmWeb.state.kept > 0), 20000); await wait(2500); const f = [md, mm];
		return { p, f, val: () => Promise.all(f.map((x, i) => x.evaluate(i => i ? S.tracks[0].v.SYN[0] : kitDocOf(Docs).tracks[0].synth[0], i))), pat: () => p.evaluate(() => Pair.state.sides[0].pat),
			set: v => Promise.all(f.map((x, i) => x.evaluate(([i, v]) => { if (i) edit("param", { t: 0, page: 0, i: 0, v }); else cmd("param", { k: kitDocOf(Docs).slot, t: 0, i: 0, v }); }, [i, v]))), text: async () => (await Promise.all(f.map(x => x.evaluate(() => document.body.innerText)))).join(" ") };
	};
	const phone = async p => {
		if (!p) { p = await c.newPage(); errors(p, "phone"); await p.setViewportSize({ width: 390, height: 760 }); await p.goto(file("Phone")); } else await p.reload();
		await wait(1200); await p.mouse.click(195, 380); await p.waitForFunction(() => !document.querySelector("#boot") && machines.every(m => m.up && m.node), null, { timeout: 60000 }); await until(() => p.evaluate(() => machines.every(m => !m.back && !m.returning && m.docs.workingKit)), 20000); await wait(1500);
		return { p, val: () => p.evaluate(() => [models[0].val(0, 0), models[1].val(0, 0)]), set: v => p.evaluate(v => { models.forEach(d => d.set(0, 0, v)); machines.forEach(m => m.flush()); }, v), text: () => p.evaluate(() => document.body.innerText), pat: () => p.evaluate(() => machines[0].docs.machine.pattern.current) };
	};
	const both = (v, n) => v.every(x => x === n); let d = await desk(); await d.set(71); await wait(7000); let q = await phone(); ck("a value from the computer's page is on the phone's", both(await q.val(), 71), await q.val());
	await q.set(72); await wait(700); await q.p.close(); d = await desk(d.p); await until(async () => both(await d.val(), 72), 9000); ck("  and one from the phone's on the computer's", both(await d.val(), 72), await d.val());
	q = await phone(); await wait(7000); await d.p.bringToFront(); await d.set(73); await wait(7000); ck("the phone's page only open beside it: the computer's hears nothing", !/another tab/i.test(await d.text()));
	await q.p.bringToFront(); await q.set(74); ck("  worked in, it says that it does not keep its work", await until(async () => /another tab/i.test(await q.text()), 9000)); ck("  Keep this tab's work", await real(q.p, q.p, "Keep this tab")); await wait(6000);
	await d.p.bringToFront(); await d.set(75); ck("  then the computer's says so, for each machine", await until(async () => (await d.text()).match(/is open in another tab/gi)?.length === 2, 9000)); d = await desk(d.p); await until(async () => both(await d.val(), 74), 9000); ck("  and loads what the phone's kept", both(await d.val(), 74), await d.val());
	await q.p.evaluate(() => machines[0].send({ op: "select", p: 5, force: true })); await wait(1500); await q.p.close(); d = await desk(d.p); await wait(1500); ck("the pattern chosen on the phone is the computer's after a reload", await d.pat() === 5, String(await d.pat()));
	await d.f[0].evaluate(() => cmd("select", { p: 9, force: true })); await wait(1500); await d.p.close(); q = await phone(); ck("  and the other way round", await q.pat() === 9, String(await q.pat())); await c.close();
}
(async () => {
	for (const [n, f] of [["pair", pair], ["phone", phone], ["mixed", mixed]]) if (!only || only === n || only === "edges" && n === "pair" || only === "phone-edges" && n === "phone") {
		const b = await chromium.launch({ args: ["--mute-audio", "--use-fake-ui-for-media-stream", "--use-fake-device-for-media-stream"] }); console.log(n);
		try { await f(b); } catch (e) { ck(n + " ran to its end", false, e.message.slice(0, 600)); } await Promise.race([b.close(), wait(4000)]);
	}
	ck("no errors in the page", !log.length, log.slice(0, 6)); console.log(bad ? bad + " FAILED" : "ALL OK"); process.exit(bad ? 1 : 0);
})();
