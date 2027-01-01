"use strict";
/* The transport beyond PLAY and STOP (deskTransport.js, both editors; wave 2). Pure parts: the ▶ menu's entries for each
   state (what each runs, what is off and why), the nudge's numbers. Then the wiring: both pages load the file and its
   stylesheet, both maps have the same keys for the same things (pause, panic, nudge, play from a row), the ▶ key has its
   ▾ on both pages, and the commands they send are in both contracts.
     node deskTransportTest.js */
const fs = require("fs"), path = require("path");
let failures = 0;
const check = (ok, what) => { console.log((ok ? "  ok   " : "  FAIL ") + what); if (!ok) failures++; };
const HERE = __dirname, read = f => fs.readFileSync(path.join(HERE, f), "utf8");
const ROOT = path.join(HERE, "..", "..", "..", "..", "..", "..");
const { DeskTransport, DeskClick } = require("./deskTransport.js");

/* the menu: stopped, playing, paused; what each entry runs */
const ran = [];
const host = { play: () => ran.push("play"), stop: () => ran.push("stop"), pauseToggle: () => ran.push("pause"), record: () => ran.push("record"), panic: () => ran.push("panic") };
const entries = st => DeskTransport.menuItems(Object.assign({ can: { transport: true, record: true, panic: true }, reasons: {} }, st), host);
const byId = (list, id) => list.find(x => x && x.id === id);
let m = entries({ playing: false, paused: false });
check(byId(m, "play").label === "Play" && byId(m, "pause").enabled === false, "stopped: Play, and Pause is off");
byId(m, "play").run();
check(ran.pop() === "play", "stopped: the first entry plays");
m = entries({ playing: true, paused: false });
check(byId(m, "play").label === "Stop" && byId(m, "pause").label === "Pause" && byId(m, "pause").enabled, "playing: Stop and Pause");
byId(m, "pause").run();
check(ran.pop() === "pause", "Pause runs the pause");
m = entries({ playing: false, paused: true });
check(byId(m, "play").label === "Stop" && byId(m, "pause").label === "Continue" && byId(m, "pause").enabled, "paused: Stop ends the pause, Continue goes on");
byId(m, "play").run();
check(ran.pop() === "stop", "paused: the first entry stops");
check(byId(m, "pause").key === "⇧Space" && byId(m, "panic").key === "⌘." && byId(m, "record").key === "⌥Space", "each entry says its key");
check(!byId(entries({}), "gridrecord"), "no TRIG keys: no Grid record");
m = DeskTransport.menuItems({ playing: true, can: { transport: true, record: true, panic: false }, reasons: { panic: "Press STOP twice on the machine." } }, host);
check(byId(m, "panic").enabled === false && m.some(x => x && x.note === "Press STOP twice on the machine."), "panic off: the entry is off and the reason is a line under it");
m = DeskTransport.menuItems({ playing: true, can: { transport: false } }, host);
check(byId(m, "play").enabled === false && byId(m, "pause").enabled === false, "no transport: Play and Pause are off");

/* the click and the count-in: what goes to the machine for each command */
{
	const f = { playing: false, rec: false, ready: true, mult: "1X", daw: false }, out = [];
	DeskClick.connect({ send: x => out.push(x), playing: () => f.playing, recording: () => f.rec, ready: () => f.ready, mult: () => f.mult, bpm: () => 120, hostTempo: () => f.daw, ext: () => false });
	const go = m => { const r = DeskClick.before(m); out.push(r); return out.splice(0).map(x => x.op + (x.on != null ? ":" + x.on + ":" + x.ticks : "") + (x.count != null ? ":" + x.count : "")).join(" "); };
	check(go({ op: "play" }) === "play" && go({ op: "record" }) === "record", "both off: nothing but the command");
	DeskClick.set("click", true);
	check(out.length === 1 && out[0].on === true && out.splice(0)[0].ticks === 6, "the click on: told at once");
	f.mult = "2X"; check(go({ op: "play" }) === "click:true:3 play" && go({ op: "play" }) === "play", "another speed: told before the next play, once");
	DeskClick.set("count", true); out.length = 0;
	{ const t = entries({}); check(byId(t, "countin").label === "Count-in" && byId(t, "countin").checked === true && byId(t, "click").checked === DeskClick.click, "the click and the count-in in the menu: a tick says that they are on"); }
	check(go({ op: "play" }) === "play" && go({ op: "record", mode: "grid" }) === "record", "a count-in only before a live recording");
	check(go({ op: "record", mode: "live" }) === "click:4 record" && DeskClick.counting(), "four beats, then the recording waits behind them");
	check(go({ op: "param" }) === "param" && go({ op: "record" }) === "click:0 stop" && !DeskClick.counting(), "RECORD again while it counts: given up, nothing starts");
	f.playing = true; check(go({ op: "record" }) === "record", "while it plays: at once"); f.playing = false;
	f.daw = true; check(go({ op: "record" }) === "record" && /DAW/.test(DeskClick.refused()), "in a DAW: none, and the reason"); f.daw = false;
	/* First hit starts */
	DeskClick.set("click", false); DeskClick.set("count", false); DeskClick.set("first", true); out.length = 0;
	check(byId(entries({}), "firsthit").checked === true, "First hit starts in the menu, with its tick");
	check(DeskClick.key() && DeskClick.armed && !out.length, "RECORD only waits: nothing is sent");
	check(go({ op: "noteOn", t: 2, vel: 90, pitch: 5 }) === "noteOn" && DeskClick.armed, "a note that is no hit of the hand starts nothing");
	DeskClick.hit(); { const m = DeskClick.before({ op: "noteOn", t: 2, vel: 90, pitch: 5, id: 9 });
		check(m.op === "record" && m.t === 2 && m.vel === 90 && m.pitch === 5 && m.id === 9 && !DeskClick.armed, "the first hit: the recording, with the hit in it"); }
	check(DeskClick.justRec(), "PLAY right after it leaves the recording alone");
	check(go({ op: "noteOff", t: 2, pitch: 5 }) === "click:0", "its key up at once: the note ends a little later");
	check(DeskClick.key() && DeskClick.key() && !DeskClick.armed, "RECORD twice: given up");
	DeskClick.key(); check(go({ op: "stop" }) === "stop" && !DeskClick.armed, "STOP: given up");
	DeskClick.key(); check(go({ op: "play" }) === "record", "PLAY while it waits: the recording starts without a hit");
	f.playing = true; check(!DeskClick.key(), "while it plays RECORD records at once"); f.playing = false;
	DeskClick.set("first", false);
	{ const perf = globalThis.performance; let t = 1e6; Object.defineProperty(globalThis, "performance", { value: { now: () => t }, configurable: true });
		f.rec = false; go({ op: "record" }); t += 3400; check(!DeskClick.justRec(), "3.4 s after RECORD, the machine does not run yet: PLAY plays");
		f.rec = true; DeskClick.even(); check(DeskClick.justRec(), "it runs now: PLAY right after it leaves the recording alone"); t += 1100; DeskClick.even(); check(!DeskClick.justRec(), "a second later PLAY stops it");
		f.rec = false; go({ op: "record" }); t += 3400; f.rec = true; check(DeskClick.justRec(), "the same before the page was drawn again"); t += 1100; check(!DeskClick.justRec(), "and a second later PLAY stops it");
		f.rec = f.playing = false; go({ op: "record" }); t += 2500; f.playing = true; check(DeskClick.justRec(), "it plays and REC is on its way: PLAY leaves it alone"); t += 2000; check(!DeskClick.justRec(), "not for ever: PLAY stops what plays"); f.playing = false;
		f.rec = false; DeskClick.before({ op: "stop" }); Object.defineProperty(globalThis, "performance", { value: perf, configurable: true }); }
	DeskClick.set("click", true); out.length = 0;
	f.ready = false; DeskClick.even(); f.ready = true; DeskClick.even();
	check(out.splice(0).length === 1, "a machine that starts again is told again");
	DeskClick.set("click", false); DeskClick.set("count", false);
}

/* the nudge's numbers */
check(DeskTransport.nudged(120, 10) === 132 && DeskTransport.nudged(120, -10) === 108, "nudge: 10 % of 120 BPM is 132 and 108");
check(DeskTransport.nudged(125.5, 10) === 138.1, "to a tenth of a BPM");
check(DeskTransport.nudged(290, 10) === 300 && DeskTransport.nudged(31, -10) === 30, "kept to 30-300 BPM");
check(DeskTransport.readBpm(" 120,5 ") === 120.5 && DeskTransport.readBpm("99.") === 99 && DeskTransport.readBpm("1.2.3") === null && DeskTransport.readBpm("") === null, "a typed tempo: comma or point");
check(DeskTransport.clampBpm(120.04) === 120 && DeskTransport.NUDGE === 10, "the tempo to a tenth; the nudge 10 %");

/* the nudge ends at the key's release, also when Shift changed the key's name meanwhile (= comes up as +) */
{
	const on = {}, nudges = [], doc = { addEventListener: (t, f) => { on[t] = f; } };
	const T = new Function("document", "addEventListener", "setTimeout", "module", read("deskTransport.js") + "\n;return DeskTransport;")(doc, () => { }, () => 0, undefined);
	const h = { nudge: p => nudges.push(p) };
	T.nudgeKey("=", h, "Equal"); on.keyup({ key: "Shift", code: "ShiftLeft" }); on.keyup({ key: "+", code: "Equal" });
	check(nudges.join() === "10,0", "= held, Shift pressed, = let go: the nudge ends: " + nudges);
	T.nudgeKey("-", h, "Minus"); on.keyup({ key: "-", code: "Minus" });
	check(nudges.join() === "10,0,-10,0", "- held and let go: " + nudges);
}

/* Ableton Link: the LCD's slot, and LINK / INT / EXT in the TEMPO pop-up (a page of a few lines: what a click sends) */
{
	const m = o => Object.assign({ type: "link", available: true, reason: "", on: true, bpm: 126, peers: 2, startStop: true, waiting: false }, o);
	DeskTransport.setLink(m({ on: false }));
	check(!DeskTransport.linkOn() && DeskTransport.linkSlot() === null, "LINK off: the LCD's slot is not its");
	DeskTransport.setLink(m());
	check(DeskTransport.linkSlot().text === "Link 2" && /2 other apps/.test(DeskTransport.linkSlot().tip), "LINK on: the slot counts the other apps");
	DeskTransport.setLink(m({ waiting: true }));
	check(DeskTransport.linkSlot().text === "Bar..", "waiting for the bar: the slot says so");
	const on = {}, row = { dataset: {} }, box = {}, count = {}, keys = {}, num = { addEventListener: (t, f) => { keys[t] = f; }, select() { } }, line = { querySelector: s => s === "input" ? box : count }, sent = [], ext = [];
	const pop = { style: { setProperty() { } }, setAttribute() { }, remove() { }, offsetWidth: 390, contains: () => false,
		querySelector: s => s === ".tsync" ? row : s === ".tlink" ? line : s === "#tpv" ? num : null, querySelectorAll: () => [], addEventListener: (t, f) => { on[t] = f; } };
	const doc = { createElement: () => pop, body: { appendChild() { } }, documentElement: { clientWidth: 1200 }, addEventListener() { } };
	const T = new Function("document", "addEventListener", "setTimeout", "rowIcon", "module", read("deskTransport.js") + "\n;return DeskTransport;")(doc, () => { }, () => 0, () => "", undefined);
	const anchor = { getBoundingClientRect: () => ({ left: 0, width: 50, bottom: 40 }), closest: () => null, setAttribute() { } };
	let external = false, stopped = 0;
	const set = [], key = (k, o = {}) => keys.keydown({ key: k, stopPropagation: () => stopped++, preventDefault() { }, ...o });
	const host = { bpm: () => 118.2, set: v => set.push(v), tap: () => set.push("tap"), nudge: v => set.push(v + "%"), sync: { text: () => "tempo in: INTERNAL", ext: () => external, setExt: v => ext.push(v) } };
	const click = tp => on.click({ target: { closest: () => ({ dataset: { tp }, disabled: false }) } });
	T.openTempo(anchor, host);
	check(row.innerHTML.includes("tempo in: INTERNAL") && !row.innerHTML.includes("LINK"), "no link message (a plug-in, the web page): the sync line as it was");
	check(num.value === "118.2", "the tempo is a field with the number");
	key("Enter"); check(!set.length, "  Enter with nothing typed sets nothing");
	num.value = "9"; keys.input(); T.refreshTempo(); check(num.value === "9", "  news from the machine leaves a number that is being typed");
	num.value = "96,5"; key("6"); key("Enter"); check(set.pop() === 96.5 && stopped === 3, "  digits stay in it, Enter sets it; no key reaches the page");
	num.value = "abc"; keys.input(); key("Enter"); check(!set.length && num.value === "118.2", "  no number: as it was");
	num.value = "77"; keys.input(); keys.blur(); check(!set.length && num.value === "118.2", "  left without Enter: as it was");
	key("ArrowUp"); key("ArrowDown", { shiftKey: true }); key(" "); key("="); check(set.splice(0).join() === "119.2,118.1,tap,10%", "  arrows, Space (tap) and the nudge keys work from it");
	T.setLink(m({ on: false }), c => sent.push(c));
	check(/data-tp="link:int" aria-pressed="true"/.test(row.innerHTML) && row.innerHTML.includes(">LINK<"), "the app: INT | EXT | LINK, INT lit");
	click("link:link");
	check(JSON.stringify(sent.pop()) === '{"op":"link","on":true,"bpm":118.2}', "LINK starts the session at the tempo shown");
	click("link:ext");
	check(ext.pop() === true && !sent.length, "EXT with LINK off: the machine's TEMPO IN");
	T.setLink(m(), c => sent.push(c));
	check(/data-tp="link:link" aria-pressed="true"/.test(row.innerHTML) && count.textContent === "2 other apps" && box.checked && !line.hidden, "on: LINK lit, the other apps, and start and stop together");
	click("link:int");
	check(JSON.stringify(sent.pop()) === '{"op":"link","on":false,"ext":false}', "INT turns LINK off");
	T.setLink(m({ on: false, available: false, reason: "a \"real\" machine" }), c => sent.push(c));
	check(/data-tp="link:link"[^>]* disabled title="a &quot;real&quot; machine"/.test(row.innerHTML), "a real machine over MIDI: LINK is off and says why");
}

/* the wiring: both pages */
const MD = path.join(HERE, "..", "mdStudio"), MM = path.join(HERE, "..", "mmStudio");
const mdHtml = fs.readFileSync(path.join(MD, "mdStudio.html"), "utf8"), mmJs = fs.readFileSync(path.join(MM, "mmMockup.js"), "utf8");
check(/<script src="deskTransport.js"><\/script>/.test(mdHtml) && mdHtml.indexOf("deskTransport.js") < mdHtml.indexOf("mdDeskTransport.js"), "the Machinedrum page loads deskTransport.js before its own transport file");
check(mmJs.includes("const DeskTransport") && mmJs.includes("function pauseToggle"), "the Monomachine page holds deskTransport.js and its own transport file (mmMockup.js)");
const mdCss = fs.readFileSync(path.join(MD, "mdDesk.css"), "utf8"), mmCss = fs.readFileSync(path.join(MM, "mmStudio.css"), "utf8");
check(mdCss.includes(".tempopop{") && mmCss.includes(".tempopop{") && mdCss.includes(".lcdt .lt.paused") && mmCss.includes(".lcdt .lt.paused"), "both stylesheets have the TEMPO pop-up and the paused key");
check(!/playmore/.test(mdHtml) && !fs.readFileSync(path.join(MM, "mmStudio.html"), "utf8").includes("playmore"), "neither page has a ▾ key beside ▶: the transport menu opens by right-click on ▶ (Shift+F10 on the focused key)");
check(/id="play"[^>]*right-click: Pause, Record, Panic/.test(mdHtml) && fs.readFileSync(path.join(MM, "mmStudio.html"), "utf8").includes("right-click: Pause, Record, Panic"), "▶'s tooltip tells where the transport menu is");
/* reduced motion: one rule for the whole page, so no blinking key can be forgotten */
for (const [n, css] of [["Machinedrum", mdCss], ["Monomachine", mmCss]])
	check(css.includes("@media (prefers-reduced-motion:reduce){*,*::before,*::after{transition:none!important;animation:none!important}}"), n + ": with reduced motion nothing moves or blinks");
/* the keys: the same ids, keys and modifiers on both editors */
const keymap = JSON.parse(fs.readFileSync(path.join(ROOT, "doc", "modern-ux", "keymap.json"), "utf8"));
for (const id of ["pause", "panic", "tempo-nudge", "song-play-from", "transport-menu", "tempo-click", "tempo-delayed", "pause-click"]) {
	const a = keymap.md.find(e => e.id === id), b = keymap.mm.find(e => e.id === id);
	check(a && b && JSON.stringify(a.keys) === JSON.stringify(b.keys) && a.mod === b.mod, `key ${id}: on both editors, the same (${a ? a.keys.join(" ") + " " + a.mod : "none"})`);
}
/* the commands both pages send are in both contracts */
for (const m of ["md", "mm"]) {
	const schema = fs.readFileSync(path.join(ROOT, "doc", "modern-ux", m + "-data-contract.schema.json"), "utf8");
	check(["pause", "resume", "playFrom", "panic", "nudge"].every(op => schema.includes(`"const": "${op}"`)), m + ": pause, resume, playFrom, panic and nudge are commands of the contract");
	check(schema.includes('"panic": {') && schema.includes('"playFrom": {'), m + ": panic and playFrom are capabilities of the contract");
}

console.log(failures ? `deskTransportTest: ${failures} FAILED` : "deskTransportTest: all passed");
process.exit(failures ? 1 : 0);
