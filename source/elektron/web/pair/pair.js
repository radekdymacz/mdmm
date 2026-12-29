"use strict";
/* Both desktop editors in one page (doc/modern-ux/WEB.md). Each editor is the single page as it is, in a frame: the pages
   use the same names for different things. This page has what they share:
     the module and the audio context (one worklet scope, so both machines can take packets at the same instant)
     the switch: which editor is in front. It stands where the page's name is (page/mdmmWeb.js draws it)
     the sync, on by default: one tempo, one start and stop, one pattern number. A setting in each editor's menus.
   A frame's page/mdmmWeb.js has a side of it as MDMM_WEB.pair, and gives its own commands in join(). */
window.Pair = (() => {
	const W = window.MDMM_WEB, NAMES = ["Machinedrum", "Monomachine"], KEY = "mdmm-pair", QUIET_MS = 250, OWN = 1e9;
	const frames = [], sides = [];		/* sides[i]: what the frame gave in join(), and what is known of its machine */
	let front = 0, sync = true, ctx = null, out = null, added = null, compiled = null, meetings = 0, turn = 0, ids = OWN, bpm = 0, evenT = 0;
	try { const k = JSON.parse(localStorage.getItem(KEY) || "{}"); front = k.front === 1 ? 1 : 0; sync = k.sync !== false; } catch (_) { /* a page without storage */ }
	if (location.hash === "#mm") front = 1; else if (location.hash === "#md") front = 0;
	const keep = () => { try { localStorage.setItem(KEY, JSON.stringify({ front, sync })); } catch (_) { /* as above */ } };
	const pause = ms => new Promise(ok => setTimeout(ok, ms));
	const blank = () => ({ patterns: {}, kits: {}, songs: {}, global: null, workingKit: null, sources: {} });
	const both = () => sides[0] && sides[1] && sides[0].up && sides[1].up;

	/* ---------- the switch ---------- */
	function show(i, focus = true) {
		front = i; keep();
		frames.forEach((f, n) => f.classList.toggle("on", n === i));
		document.title = NAMES[i] + " Editor";
		if (focus) frames[i].contentWindow.focus();
		for (const s of sides) if (s) s.api.shown(s.i === i);
	}

	/* ---------- the sound: one context, opened inside the first click ---------- */
	async function add(code) {	/* as in page/mdmmWeb.js: a page from a file takes only data:, a site's rules may take only blob: */
		try { await ctx.audioWorklet.addModule("data:text/javascript;charset=utf-8," + encodeURIComponent(code)); }
		catch (_) { await ctx.audioWorklet.addModule(URL.createObjectURL(new Blob([code], { type: "text/javascript" }))); }
	}
	function sound(rate) {
		if (!ctx) {
			ctx = new AudioContext({ sampleRate: rate, latencyHint: "interactive" });
			const resumed = ctx.resume();
			/* two machines together can go over full scale: caught at the end by mdmm-limit (mdmmWorklet.js), below that nothing changes */
			out = ctx.createGain();
			const end = node => { out.connect(node); node.connect(ctx.destination); }, press = () => {
				const c = ctx.createDynamicsCompressor();
				c.threshold.value = -1; c.knee.value = 0; c.ratio.value = 20; c.attack.value = .001; c.release.value = .08; end(c);
			};
			added = ctx.audioWorklet ? add(W.worklet()).then(() => { end(new AudioWorkletNode(ctx, "mdmm-limit", { numberOfInputs: 1, numberOfOutputs: 1, outputChannelCount: [2] })); return resumed; }) : Promise.resolve(press());
			for (const s of sides) if (s) s.api.begin();	/* the other editor starts with the same click */
		}
		return { ctx, out, ready: added };
	}

	/* ---------- commands of this page's own: their answers come back here, not to the editor's page ---------- */
	const post = (s, m) => new Promise(ok => { const id = ++ids; s.waits.set(id, ok); s.api.post({ ...m, id }); });
	/* the editor page's own command: its answer goes to the page, and here */
	const pass = (s, m) => new Promise(ok => { s.waits.set(m.id, ok); s.api.post(m); });
	/* packets of two machines at the same instant: make() lets the desks work, what they send meanwhile leaves together */
	function together(make) {
		for (const s of sides) s.api.hold();
		const done = make(), parts = sides.map(s => s.api.held()), of = parts.filter(p => p.length).length, id = ++meetings;
		sides.forEach((s, i) => { if (parts[i].length) s.api.packets(of > 1 ? { together: id, of, packets: parts[i] } : parts[i]); });
		return done;
	}

	/* ---------- the sync ---------- */
	const stopBoth = () => together(() => Promise.all(sides.map(s => post(s, { op: "stop" }))));
	const TRANSPORT = ["play", "stop", "pause", "resume", "playFrom", "record"], SHARED = [...TRANSPORT, "select", "chain", "chainClear", "tempo", "nudge"];
	/* does the sync take this command? record: only the one that starts the machine; it writes on its own machine alone */
	function takes(s, m) {
		if (m.kitsOf) return true;
		if (!sync || !both() || !SHARED.includes(m.op)) return false;
		if (m.op === "record") return !s.playing && (!s.i || m.mode === "live");
		if (["select", "chain", "chainClear"].includes(m.op) && sides.some(x => x.song)) return false;	/* a song has its own patterns */
		return m.op !== "chain" || m.patterns.every(p => { const l = sides.map(x => (x.docs.patterns[p] || {})); return l[0].length && l[0].length === l[1].length; });
	}
	function take(s, m) {
		const o = sides[1 - s.i];
		if (m.kitsOf) { for (const x of sides) if (m.kitsOf.includes(x.i)) x === s ? pass(s, { op: "saveKit", id: m.id }) : post(x, { op: "saveKit" }); if (!m.kitsOf.includes(s.i)) say(s, m); return; }
		if (TRANSPORT.includes(m.op)) { transport(s, o, m); return; }
		if (m.op === "tempo") { bpm = m.bpm; pass(s, m); post(o, { op: "tempo", bpm }); return; }
		if (m.op === "nudge") { pass(s, m); post(o, { op: "nudge", pct: m.pct }); return; }
		if (m.op === "select") { pattern(s, o, m); return; }
		drop();
		together(() => { pass(s, m); post(o, m.op === "chain" ? { op: m.op, patterns: m.patterns } : { op: m.op }); });
	}
	/* the same pattern on both. While they play, a pattern changes at its end: the machine with the longer one gets the command
	   now, the other one when both ends are the same moment (as in phone/phoneUi.js) */
	const stepMs = s => { const p = s.docs.patterns[s.pat] || {}; return 15000 / (s.bpm || 120) / ({ "2X": 2, "3/4X": .75, "3/2X": 1.5 }[p.tempoMultiplier || p.multiplier] || 1); };
	const len = s => (s.docs.patterns[s.pat] || {}).length || 16;
	const kitOf = (s, p) => (s.docs.patterns[p] || {}).kit;
	const esc = t => String(t).replace(/[&<>"]/g, c => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" })[c]);
	const name = p => "ABCDEFGH"[p >> 4] + String((p & 15) + 1).padStart(2, "0");
	const say = (s, m, note = "") => s.api.page([{ type: "result", op: m.op, id: m.id, ok: true, errors: [], note }]);
	let wait = null;
	function drop() { wait = null; for (const s of sides) if (s && s.next != null) { s.next = null; s.api.page([{ type: "machine", doc: s.machine }]); } }
	async function pattern(s, o, m) {
		const cmd = { op: "select", p: m.p, force: true }, lose = m.force ? [] : sides.filter(x => x.edited && kitOf(x, m.p) !== x.kit);
		/* one question for both, before anything is sent; its answers come back as commands (kitsOf: the sync's own word) */
		if (lose.length) {
			s.api.page([{ type: "ask", ask: "discardKit", command: { op: "select", p: m.p, ...(m.now ? { now: true } : {}) }, confirm: "Change without saving",
				message: `You changed these kits, and ${name(m.p)} brings its own:<br><b>${lose.map(x => `${NAMES[x.i]}: ${esc((((x.docs.workingKit || {}).doc || {}).name || "").trim() || "kit " + (x.kit + 1))}`).join("<br>")}</b>`,
				alternatives: [{ label: "Save them, then change", first: [{ op: "saveKit", kitsOf: lose.map(x => x.i) }] }] }]);
			say(s, m);
			return;
		}
		drop();
		if (m.now && (s.playing || o.playing)) {	/* change now: both stop, change and start again */
			const mine = ++turn;
			say(s, m, "Switched now, on both machines");
			await stopBoth(); await pause(40);
			together(() => { post(s, cmd); post(o, cmd); });
			for (let i = 0; i < 30 && !(s.pat === m.p && o.pat === m.p); i++) await pause(50);
			if (mine === turn) transport(s, o, { op: "play" });
			return;
		}
		const t = sides.map(x => len(x) * stepMs(x)), send = x => x === s ? pass(s, { ...cmd, id: m.id }) : post(x, cmd);
		if (!s.playing || !o.playing || Math.abs(t[0] - t[1]) < 5) { together(() => { send(s); send(o); }); return; }
		const lead = sides[t[0] > t[1] ? 0 : 1], held = sides[1 - lead.i];
		held.next = m.p; wait = { lead, held, cmd };
		held.api.page([{ type: "machine", doc: shown(held) }]);
		if (held === s) say(s, m);
		send(lead);
		step();
	}
	function step() {
		if (!wait) return;
		const { lead, held, cmd } = wait, rest = x => (len(x) - Math.max(0, x.step)) * stepMs(x);
		if (lead.playing && held.playing && rest(held) < rest(lead) - 1.01 * stepMs(lead)) return;
		wait = null;
		post(held, cmd).then(() => setTimeout(() => { if (!wait) held.next = null; }, 300));
	}
	/* what the page gets as its machine document: the pattern the sync holds back is its next one already */
	const shown = s => s.next == null || s.next === s.pat ? s.machine : { ...s.machine, pattern: { ...s.machine.pattern, queued: s.next }, desk: { ...s.machine.desk, queued: s.next } };
	async function transport(s, o, m) {
		if (!m.id) m = { ...m, id: ++ids };
		drop();
		const mine = ++turn, on = ["play", "playFrom", "record"].includes(m.op);
		if (!on) { together(() => { pass(s, m); post(o, { op: m.op }); }); return; }
		even();
		if (s.playing || o.playing) { await stopBoth(); await pause(40); if (mine !== turn) return; }
		const go = c => together(() => { const r = c(); post(o, { op: "play" }); return r; });
		s.asked = 0;
		const r = await go(() => pass(s, m));
		if (s.asked || !r.ok) { stopBoth(); return; }	/* it asks first (TRANSPORT is IGNORE): the answer sends the command again */
		/* in its first second a machine can miss the command: both start again, until both play or someone presses a key */
		for (let i = 0; i < 6; i++) {
			await pause(350);
			if (mine !== turn || (s.playing && o.playing)) return;
			if (s.playing || o.playing) { await stopBoth(); await pause(60); }
			if (mine !== turn) return;
			const { id, ...again } = m;
			await go(() => post(s, again));
		}
	}
	/* one tempo: the one that changed goes to the other (a song row, undo, a project). New is a tempo only when that machine's own
	   number moved, not while it is on its way to the shared one. The first shared one is the Machinedrum's: the Monomachine
	   says 120 at the start whatever its content */
	let seen = [0, 0], lead = 0;
	function even() {
		clearTimeout(evenT); evenT = 0;
		if (!sync) return;
		if (!both() || !sides.every(s => s.bpm)) { evenLater(500); return; }
		const b = sides.map(s => s.bpm);
		if (!bpm) bpm = b[lead]; else for (const i of [1 - front, front]) if (seen[i] && b[i] !== seen[i] && b[i] !== bpm) bpm = b[i];
		seen = b;
		const late = sides.filter(s => s.bpm !== bpm);
		for (const s of late) post(s, { op: "tempo", bpm });
		if (late.length) evenLater(800);
	}
	function evenLater(ms = 250) { if (!evenT) evenT = setTimeout(even, ms); }	/* not put off by the next change: at the start they come for ten seconds */
	function setSync(on) {
		drop(); sync = on; keep(); bpm = 0; lead = front;
		for (const s of sides) if (s) s.api.synced(on);
		if (!on || !both()) return;
		even();
		if (sides.some(s => s.playing)) { const s = sides[front], o = sides[1 - front]; (async () => { await stopBoth(); await pause(40); together(() => { post(s, { op: "play" }); post(o, { op: "play" }); }); })(); }
	}

	/* ---------- what an editor's desk says, on its way to the page: gives back what the page gets ---------- */
	function hear(s, messages) {
		return messages.filter(m => {
			switch (m.type) {
			case "result": case "ask": {
				const id = m.id, r = m.type === "result" && s.waits.get(id);
				if (m.type === "ask") { s.asked = 1; if (s.i !== front) show(s.i); }	/* a question of the machine behind has to be seen */
				if (r) { s.waits.delete(id); r(m); }
				return m.type === "ask" || !(id > OWN);
			}
			case "machine": {
				const d = s.machine = m.doc;
				s.up = d.lifecycle === "ready" && !!d.input;
				s.pat = d.pattern && d.pattern.current != null ? d.pattern.current : 0; s.kit = d.kit && d.kit.current != null ? d.kit.current : 0;
				s.edited = !!d.kit && d.kit.working === "edited"; s.song = !!(s.i ? d.song && d.song.songMode : d.songMode);
				if (d.tempo && s.i === 1) tempo(s, d.tempo);
				m.doc = shown(s);
				break;
			}
			case "reset": s.docs = blank(); s.up = false; break;
			case "doc": storeDoc(s.docs, m); if (m.kind === "global" && m.doc && m.doc.tempo && s.i === 0) tempo(s, m.doc.tempo); break;
			case "telemetry": {
				const now = performance.now(), same = s.playing === !!m.playing;
				s.playing = !!m.playing; s.step = m.playing ? m.step : -1;
				step();
				if (!same) for (const x of sides) if (x) x.api.lights(sides.map(y => !!(y && y.playing)));
				/* the editor behind draws its playhead a few times a second only: the one in front has the time */
				if (s.i === front || !same || now - s.shownAt > QUIET_MS) { s.shownAt = now; return true; }
				return false;
			}
			case "outputLevel": case "cpuLoad": return s.i === front;
			}
			return true;
		});
	}
	function tempo(s, v) { v = Math.round(v * 10) / 10; if (v !== s.bpm) { s.bpm = v; evenLater(); } }

	const side = i => ({
		i, names: ["MD", "MM"],
		module: () => compiled = compiled || W.wasm().then(b => WebAssembly.compile(b)),
		sound, node: o => new AudioWorkletNode(ctx, "mdmm-machine", o),
		join(api) {
			sides[i] = { i, api, waits: new Map(), docs: blank(), machine: null, up: false, playing: false, step: -1, pat: 0, next: null, kit: 0, edited: false, song: false, bpm: 0, asked: 0, shownAt: 0 };
			api.synced(sync); api.shown(front === i);
			if (ctx) api.begin();
		},
		takes: m => takes(sides[i], m), take: m => take(sides[i], m), hear: m => hear(sides[i], m),
		show, other: () => show(1 - i), setSync, get inFront() { return front === i; },
		midi() { for (const s of sides) if (s && s.i !== i) s.api.midi(); }
	});
	async function open() {
		const pages = await Promise.all(["md", "mm"].map(id => W.unpack("mdmm-page-" + id).then(b => new TextDecoder().decode(b))));
		pages.forEach((html, i) => {
			const f = document.createElement("iframe");
			f.title = NAMES[i] + " Editor"; f.allow = "autoplay; midi; microphone";
			f.srcdoc = html;
			frames.push(f); document.body.appendChild(f);
		});
		show(front, false);
		frames[front].addEventListener("load", () => frames[front].contentWindow.focus());
	}
	return { side, open, get state() { return { front, sync, bpm, audio: ctx && ctx.state, sides: sides.map(s => s && { up: s.up, playing: s.playing, bpm: s.bpm, pat: s.pat, step: s.step, next: s.next, song: s.song }) }; }, setSync, show };
})();
Pair.open();
