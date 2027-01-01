/* The Sampler page by its sound: PLAY with the track's values, values turned while it plays; and the page stays still from slot to slot.
     node scripts/mdmm-web-sampler-test.cjs [folder with the pages]
   A sample whose pitch rises from 300 Hz to 900 Hz in 2 s says which part is heard. Needs playwright (MDMM_PLAYWRIGHT). Exits 1 on a failure. */
"use strict";
const path = require("path"), { chromium } = require(process.env.MDMM_PLAYWRIGHT || "playwright"), dir = path.resolve(process.argv[2] || path.join(__dirname, "../temp/web-pages"));
const { SampleMic } = require("../source/elektron/web/page/mdmmMic.js"), sweep = new Float32Array(88200); { let ph = 0; for (let i = 0; i < sweep.length; i++) { ph += 2 * Math.PI * (300 + 300 * i / 44100) / 44100; sweep[i] = Math.sin(ph) * .8; } }
let bad = 0; const ck = (n, ok, x = "") => { if (!ok) bad++; console.log((ok ? "ok   " : "FAIL ") + n, typeof x === "string" ? x : JSON.stringify(x)); };
(async () => {
	const b = await chromium.launch({ args: ["--mute-audio"] }), p = await b.newPage({ viewport: { width: 1440, height: 860 } }), log = []; p.on("pageerror", e => log.push(e.message)); const wait = n => p.waitForTimeout(n);
	await p.addInitScript(() => { const to = AudioNode.prototype.connect; window.__r = []; AudioNode.prototype.connect = function (d, ...a) { if (d instanceof AudioDestinationNode && !this.__t) { this.__t = 1; const s = this.context.createScriptProcessor(1024, 2, 1); s.onaudioprocess = e => { window.__rate = e.inputBuffer.sampleRate; if (window.__on) window.__r.push(new Float32Array(e.inputBuffer.getChannelData(0))); }; to.call(this, s); to.call(s, d); } return to.call(this, d, ...a); }; });
	await p.goto("file://" + encodeURI(path.join(dir, "Machinedrum Editor.html"))); await p.waitForSelector("#seq .st", { timeout: 60000 }); await p.mouse.click(700, 5); await wait(2500);
	await p.click('[data-ws="sampler"]'); const k = await p.evaluate(() => { const i = Docs.samples.rom.findIndex(x => x.empty); select(2); S.smpSlot = "ROM" + (i + 1); render(); return i; }); await wait(300);
	const [fc] = await Promise.all([p.waitForEvent("filechooser"), p.click("#smxhow [data-smxload]")]); await fc.setFiles({ name: "SWP.wav", mimeType: "audio/wav", buffer: Buffer.from(SampleMic.wav(sweep)) });
	await p.waitForFunction(k => !Docs.samples.rom[k].empty && smpLoad.state === "done", k); await wait(2600);	/* it is heard once by itself */ const play = () => p.click("#smxplay .aud");
	/* what is heard after f: [Hz] every 50 ms from the first sound on (0: silence), without the crossings of a cut */
	const heard = async (f, ms = 2500) => {
		await p.evaluate(() => { __r = []; __on = true; }); await f(); await wait(ms);
		return p.evaluate(() => { __on = false; const x = new Float32Array(__r.reduce((n, y) => n + y.length, 0)); let o = 0; for (const y of __r) { x.set(y, o); o += y.length; } const W = Math.round(__rate * .05), out = [], from = x.findIndex(v => Math.abs(v) > .004); if (from < 0) return [];
			for (let i = from; i + W <= x.length; i += W) { let z = 0, e = 0; for (let j = i + 1; j < i + W; j++) { if (x[j - 1] < 0 && x[j] >= 0) z++; e += x[j] * x[j]; } out.push(Math.sqrt(e / W) < .003 ? 0 : z * 20); } while (out.length && !out[out.length - 1]) out.pop(); window.__top = x.reduce((m, v) => Math.max(m, Math.abs(v)), 0); return out; });
	};
	const near = (a, z, d = 45) => Math.abs(a - z) <= d, turn = (k, v) => p.evaluate(([k, v]) => sendParam(2, "syn", k, v), [k, v]), set = async o => { for (const k in o) await turn(k, o[k]); await wait(2600); }, last = h => h[h.length - 2];
	let h = await heard(play); ck("no track plays it: PLAY is the plain sample", near(h[1], 325) && near(last(h), 885) && h.length > 38, h.join(" "));
	/* a sample on no track has its own eight values: turned, heard, kept with the slot, taken by the track */
	const own = async o => { await p.evaluate(o => { SamplerPage.turn(o); render(); }, o); await wait(2600); }, whole = { PTCH: 64, BRR: 0, STRT: 0, END: 127, HOLD: 127, DEC: 127, RTRG: 0, RTIM: 0 };
	await own({ PTCH: 96 }); h = await heard(play); ck("on no track, PTCH 96: an octave up, half as long", near(h[1], 660, 80) && h.length >= 18 && h.length <= 23, h.join(" ")); const ownTop = await p.evaluate(() => __top);
	await own({ PTCH: 64, STRT: 64 }); h = await heard(play); ck("  STRT 64: from a quarter on", near(h[1], 480) && near(last(h), 885), h.join(" ")); await own({ STRT: 127, END: 0 }); h = await heard(play); ck("  backwards", near(h[2], 860) && near(last(h), 320), h.join(" "));
	await own({ STRT: 0, END: 127, RTRG: 47, RTIM: 53 }); await wait(3500); h = await heard(play); ck("  RTRG: starts over and over", h.slice(1, 14).filter(x => near(x, 325)).length > 10, h.join(" "));
	await own({ RTRG: 0, RTIM: 0, HOLD: 0, DEC: 30 }); h = await heard(play); ck("  HOLD and DEC: short", h.length < 12, h.length); await own({ HOLD: 127, DEC: 127 });
	h = await heard(async () => { await play(); await wait(500); await p.evaluate(() => SamplerPage.turn({ PTCH: 96 })); }); ck("  turned while it sounds: heard with it", near(h[5], 405, 60) && h.slice(14, 18).every(x => x > 620), h.join(" "));
	await own(whole); h = await heard(play); ck("  as loud as the plain sample", Math.abs(ownTop / await p.evaluate(() => __top) - 1) < .15, [ownTop, await p.evaluate(() => __top)]);
	await p.evaluate(() => { S.keepFx = true; }); await p.click("#smxonto"); await p.waitForFunction(() => document.querySelector("#smxplay .aud").dataset.audt === "2"); await wait(3000);
	h = await heard(play); ck("on a track, as it is: all of it", near(h[1], 325) && near(last(h), 885), h.join(" "));
	await set({ PTCH: 96 }); h = await heard(play); ck("PTCH 96: an octave up, half as long", near(h[1], 660, 80) && h.length >= 18 && h.length <= 23, h.join(" "));
	await set({ PTCH: 64, STRT: 64 }); h = await heard(play); ck("STRT 64: from a quarter on, as ROM-01 to 24 count it", near(h[1], 480) && near(last(h), 885) && h.length <= 32, h.join(" "));
	await set({ STRT: 0, END: 64 }); h = await heard(play); ck("END 64: to a quarter", near(h[1], 325) && near(last(h), 440) && h.length <= 12, h.join(" "));
	await set({ STRT: 127, END: 0 }); h = await heard(play); ck("END before STRT: backwards", near(h[2], 860) && near(last(h), 320), h.join(" "));
	await set({ STRT: 0, END: 127, RTRG: 47, RTIM: 53 }); h = await heard(play); ck("RTRG: starts over and over", h.slice(1, 14).filter(x => near(x, 325)).length > 10, h.join(" "));
	await set({ RTRG: 0, RTIM: 0 });
	h = await heard(async () => { await play(); await wait(700); await turn("PTCH", 32); }); ck("PTCH turned while it sounds: bends it, no new start", near(h[10], 460, 60) && h.slice(17, 26).every(x => x > 200 && x < 350) && near(last(h), 470, 40), h.join(" "));
	await set({ PTCH: 64 }); h = await heard(async () => { await play(); await wait(500); await turn("STRT", 90); }); ck("STRT turned while it sounds: heard at once", near(h[14], 660, 60) && h.length < 34, h.join(" "));
	await set({ STRT: 0, END: 50 }); await play(); await wait(900); h = await heard(() => turn("STRT", 20), 900); ck("turned just after a short one: played again", h.length > 2 && near(h[1], 360), h.join(" ")); await wait(2500); h = await heard(() => turn("STRT", 4), 900); ck("turned later: quiet", !h.length, h.join(" "));
	await set({ STRT: 64, END: 127 }); await p.evaluate(() => { for (let t = 0; t < 16; t++) if (t !== 2) setMute(t, true); cmd("play", {}); }); await p.waitForFunction(() => V.playing); await wait(1500);
	const alone = await heard(() => wait(1), 900); h = await heard(play); ck("while a pattern plays (the other tracks muted): the same values", !alone.length && near(h[1], 480) && near(last(h), 885), [alone.length, h.join(" ")]); await p.evaluate(() => { cmd("stop", {}); for (let t = 0; t < 16; t++) if (t !== 2) setMute(t, false); });
	await wait(800); await p.evaluate(() => setMute(2, true)); await wait(600); h = await heard(play); ck("a muted track: its sample with its values", near(h[1], 480) && near(last(h), 885), h.join(" ")); await p.evaluate(() => setMute(2, false));
	/* the last step's locks end with STOP: then the track's own values are heard, and a turned one too */
	await set({ STRT: 0, END: 127, PTCH: 64 }); await p.evaluate(async () => { for (let t = 0; t < 16; t++) if (t !== 2) setMute(t, true); for (const s of [0, 4, 8, 12]) { cmd("trig", { p: V.pat, t: 2, s, on: true }); setLock(2, "PTCH", s, 96); } });
	await wait(600);
	const top = () => p.evaluate(() => __top), loud = (vol, lev) => p.evaluate(([v, l]) => { sendParam(2, "rt", "VOL", v); cmd("level", { k: V.kit, t: 2, v: l }); }, [vol, lev]), [vol, lev] = await p.evaluate(() => [V.tracks[2].rt.VOL, V.tracks[2].level]);
	await p.evaluate(() => sendParam(2, "rt", "PAN", 64)); await wait(600); await heard(play); const byHand = await top(); await loud(127, 127); await wait(600); await heard(play); const full = await top(); await p.evaluate(() => setMute(2, true)); await wait(500); await heard(play); const plain = await top(); await p.evaluate(() => setMute(2, false)); await loud(vol, lev); await wait(600);
	ck("the plain sample is about as loud as a full track plays it", plain / full > .8 && plain / full < 1.3, [byHand, full, plain]);
	h = await heard(async () => { await p.evaluate(() => cmd("play", {})); }, 1500); const inPattern = await top(); ck("PLAY is as loud as the pattern's own steps", Math.abs(byHand / inPattern - 1) < .1, [byHand, inPattern]); ck("a pitch lock is heard in the pattern", h.slice(3, 20).filter(x => x > 560).length > 10, h.join(" ")); await p.evaluate(() => cmd("stop", {})); await wait(2600);
	h = await heard(play); ck("after STOP: the track's own pitch, not the last step's lock", near(h[1], 325) && near(last(h), 885) && h.length > 36, h.join(" "));
	await p.evaluate(() => cmd("play", {})); await wait(1200); await p.evaluate(() => cmd("stop", {})); await wait(2600); h = await heard(async () => { await turn("PTCH", 32); await play(); }); ck("  and a value turned after STOP", near(h[1], 165, 40), h.slice(0, 12).join(" "));
	await p.evaluate(() => { for (let t = 0; t < 16; t++) if (t !== 2) setMute(t, false); });
	/* the page stays still */
	const places = () => p.evaluate(() => [".big", "#smxplay .aud", ".vals", ".vals .pc:last-child", ".who", "#smxonto", "#smxtools button", ".tiles", ".tile:last-child", ".rams", "#smxall", ".ptabs", ".pbody"].map(q => { const r = document.querySelector(".smx " + q).getBoundingClientRect(); return [r.x, r.y, r.width, r.height].map(v => Math.round(v * 10) / 10).join(); }).join(" "));
	for (const [width, height, want] of [[1280, 640, "488,112 119,25 58,63"], [1440, 753, "594,135 146,31 71,85"], [1800, 878, "774,168 191,39 93,107"], [2560, 1264, "1224,208 303,49 150,187"]]) {
		await p.setViewportSize({ width, height }); const at = async (f, k) => { await p.evaluate(f, k); await p.evaluate(() => render()); await wait(120); return places(); };
		const own = await at(k => { S.smpSlot = "ROM" + (k + 1); smpLoad = null; }, k), rest = [await at(k => { smpLoad = { slot: k, state: "done", text: "Sent ".repeat(80), at: Date.now() }; }, k), await at(() => { S.smpSlot = "ROM40"; }), await at(() => { S.smpSlot = "RAM2"; }), await at(() => { S.smpSlot = "ROM40"; smpLoad = { slot: 39, state: "sending", sent: 1, total: 3, file: "a long name of a file.wav", name: "ABCD" }; }),
			await at(k => { smpLoad = null; smpHist.clip = { bank: "rom", slot: k, name: "SWP", length: 88200, rate: 44100 }; }, k)]; await at(() => { smpHist.clip = null; });
		ck(width + " wide: nothing moves from slot to slot, nor with a message", rest.every(x => x === own), rest.map(x => x === own));
		const size = await p.evaluate(() => [".big", ".vals .pc", ".tile"].map(q => { const r = document.querySelector(".smx " + q).getBoundingClientRect(); return Math.round(r.width) + "," + Math.round(r.height); }).join(" ")), a = size.split(/[ ,]/).map(Number), w = want.split(/[ ,]/).map(Number); ck("  the drawing's sizes, no scroll bar", a.every((v, i) => Math.abs(v - w[i]) <= 4) && await p.evaluate(() => document.documentElement.scrollHeight <= innerHeight && document.documentElement.scrollWidth <= innerWidth), size + " / " + want);
	}
	ck("no errors in the page", !log.length, log); console.log(bad ? bad + " FAILED" : "ALL OK"); await b.close(); process.exit(bad ? 1 : 0);
})().catch(e => { console.error("CRASH", e.message.slice(0, 900)); process.exit(1); });
