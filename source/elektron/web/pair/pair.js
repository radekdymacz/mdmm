"use strict";
/* Both desktop editors in one page (doc/modern-ux/WEB.md). Each editor is the single page as it is, in a frame: the pages
   use the same names for different things. This page has what they share:
     the module and the audio context (one worklet scope, so both machines can take packets at the same instant)
     the two tabs along the top: which editor is in front
     the sync, on by default: one tempo, one start and stop, one pattern number. Its setting is in the TEMPO window and the menus.
     files with both machines: SysEx and projects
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

	/* ---------- the tabs ---------- */
	const bar = document.querySelector("#tabs"), keys = [...bar.querySelectorAll("button")], waking = { until: 0 };
	keys.forEach((b, i) => {
		b.addEventListener("click", () => show(i));
		b.addEventListener("keydown", e => { if (["ArrowLeft", "ArrowRight", "`"].includes(e.key)) { e.preventDefault(); show(1 - front, false); keys[front].focus(); } });
	});
	/* the first click may be on a tab; no ticks for a moment then, as in page/mdmmWeb.js */
	for (const type of ["pointerdown", "mousedown", "keydown", "pointerup", "touchend", "click"]) addEventListener(type, () => { if (ctx && ctx.state !== "running") { waking.until = Date.now() + 500; ctx.resume().catch(() => { }); } }, true);
	/* A site that has this page in a frame can draw the tabs itself, in a bar of its own: {mdmm: "bar", on: false} takes these away,
	   {mdmm: "show", side: 0 or 1} changes, and it hears {mdmm: "tabs", front, playing: [MD, MM]} */
	const tell = () => { if (parent !== window) parent.postMessage({ mdmm: "tabs", names: NAMES, front, playing: sides.map(s => !!(s && s.playing)), looks }, "*"); };
	addEventListener("message", e => {
		const m = e.data;
		if (parent === window || e.source !== parent || !m) return;
		if (m.mdmm === "bar") { document.body.classList.toggle("nobar", m.on === false); tell(); }
		else if (m.mdmm === "show" && (m.side === 0 || m.side === 1)) show(m.side);
	});
	/* the editors' plates (the Monomachine has a dark one too): the tab in front is one with its page */
	const looks = [null, null];
	function plate(f, i) {
		const d = f.contentDocument, read = () => {
			const e = d.createElement("i"); e.style.cssText = "display:none;background:var(--plate)"; d.body.appendChild(e);
			const paper = getComputedStyle(e).backgroundColor; e.remove();
			const [r, g, b] = (paper.match(/[\d.]+/g) || [217, 218, 213]).map(Number), ink = r * .3 + g * .6 + b * .1 > 128 ? "#1b1b1b" : "#efefea";
			if (looks[i] && looks[i].paper === paper) return;
			looks[i] = { paper, ink };
			f.style.background = paper;	/* where a scroll bar would stand */
			keys[i].style.setProperty("--paper", paper); keys[i].style.setProperty("--ink", ink); keys[i].classList.toggle("dark", ink !== "#1b1b1b"); tell();
		};
		read(); new MutationObserver(read).observe(d.documentElement, { attributes: true });
	}
	/* the editors' letters, from their own page */
	function dress(f) {
		const d = f.contentDocument, look = document.createElement("style");
		look.textContent = [...d.styleSheets].flatMap(s => [...s.cssRules]).filter(x => x.type === CSSRule.FONT_FACE_RULE && /Barlow/.test(x.style.fontFamily)).slice(0, 2).map(x => x.cssText).join("\n");
		document.head.appendChild(look);
	}
	/* the keyboard is always the front editor's. Both have start-up pictures and questions that take it for their page: the hidden one
	   is inert, and where a browser lets it through all the same, it goes back. A press in the editor brings it from the tabs: the
	   editor's own controls hold the browser's way of doing that */
	const toFront = () => frames[front].contentWindow.focus();
	/* a site gives the keyboard to this page as a whole, not to an editor */
	const mine = () => setTimeout(() => { if (frames[front] && document.hasFocus() && (!document.activeElement || document.activeElement === document.body)) toFront(); });
	addEventListener("focus", mine);
	function keyboard(f, i) {
		const back = () => { if (i !== front && document.activeElement === f) { f.contentDocument.activeElement?.blur(); toFront(); } };
		f.contentDocument.addEventListener("focusin", back); back();
		f.contentWindow.addEventListener("blur", mine);
		f.contentWindow.addEventListener("pointerdown", () => { if (i === front && document.activeElement !== f) f.contentWindow.focus(); }, true);
	}
	function show(i, focus = true) {
		front = i; keep();
		keys.forEach((b, n) => { b.setAttribute("aria-selected", String(n === i)); b.tabIndex = n === i ? 0 : -1; });
		tell();
		frames.forEach((f, n) => { f.classList.toggle("on", n === i); f.inert = n !== i; });	/* inert: nothing in the hidden one takes the keyboard */
		document.title = NAMES[i] + " Editor";
		if (focus) toFront();
		for (const s of sides) if (s) s.api.shown(s.i === i);
	}

	/* ---------- the sound: one context for both, made with the page; the first click or key starts it ---------- */
	async function add(code) {	/* as in page/mdmmWeb.js: a page from a file takes only data:, a site's rules may take only blob: */
		try { await ctx.audioWorklet.addModule("data:text/javascript;charset=utf-8," + encodeURIComponent(code)); }
		catch (_) { await ctx.audioWorklet.addModule(URL.createObjectURL(new Blob([code], { type: "text/javascript" }))); }
	}
	function sound(rate) {
		if (!ctx) {
			ctx = new AudioContext({ sampleRate: rate, latencyHint: "interactive" });
			/* two machines together can go over full scale: caught at the end by mdmm-limit (mdmmWorklet.js), below that nothing changes */
			out = ctx.createGain();
			const end = node => { out.connect(node); node.connect(ctx.destination); }, press = () => {
				const c = ctx.createDynamicsCompressor();
				c.threshold.value = -1; c.knee.value = 0; c.ratio.value = 20; c.attack.value = .001; c.release.value = .08; end(c);
			};
			added = ctx.audioWorklet ? add(W.worklet()).then(() => { end(new AudioWorkletNode(ctx, "mdmm-limit", { numberOfInputs: 1, numberOfOutputs: 1, outputChannelCount: [2] })); }) : Promise.resolve(press());
		}
		return { ctx, out, ready: added };
	}

	/* ---------- commands of this page's own: their answers come back here, not to the editor's page ---------- */
	const post = (s, m) => new Promise(ok => { const id = ++ids; s.waits.set(id, ok); s.api.post({ ...m, id }); });
	/* the editor page's own command: its answer goes to the page, and here */
	const pass = (s, m) => new Promise(ok => { s.waits.set(m.id, ok); s.api.post(m); });
	/* packets of two machines at the same instant: make() lets the desks work, what they send meanwhile leaves together */
	let gathering = false;
	function together(make) {
		if (gathering) return make();	/* an answer inside brought the next command: its packets leave with these, after them */
		gathering = true;
		for (const s of sides) s.api.hold();
		const done = make(); gathering = false; const parts = sides.map(s => s.api.held()), of = parts.filter(p => p.length).length, id = ++meetings;
		sides.forEach((s, i) => { if (parts[i].length) s.api.packets(of > 1 ? { together: id, of, packets: parts[i] } : parts[i]); });
		return done;
	}

	/* ---------- the sync ---------- */
	const stopBoth = () => together(() => Promise.all(sides.map(s => post(s, { op: "stop" }))));
	/* the Monomachine takes an edit for up to a second and plays only after it: both wait for that, or the Machinedrum starts alone */
	async function free() {
		for (let i = 0; i < 60; i++) { const r = await post(sides[1], { op: "stop" }); if (!r.ok || !/taking an edit/.test(r.note || "")) return; await pause(25); }
	}
	/* STOP twice ends the Monomachine's chain: one that was there goes out again before the start, and is there before PLAY */
	const chained = s => { const c = !s.song && s.machine && s.machine.desk && s.machine.desk.chain; return c && c.active && c.patterns.length > 1 ? c.patterns : null; };
	/* a chain just made or ended is not in the machine's news yet: for a moment the order counts */
	const ordered = (s, m) => { if (["chain", "chainClear", "select"].includes(m.op)) s.order = { chain: m.op === "chain" && m.patterns.length > 1 ? m.patterns : null, t: Date.now() }; };
	const wanted = s => s.order && Date.now() - s.order.t < 1500 && !s.song ? s.order.chain : chained(s);
	async function rechain(chains) {
		for (let i = 0; i < 12 && chains[1] && chained(sides[1]); i++) await pause(25);	/* what the stop did is told a moment later */
		const lost = sides.filter((s, i) => chains[i] && !chained(s)); if (!lost.length) return;
		together(() => { for (const s of lost) post(s, { op: "chain", patterns: chains[s.i], force: true }); });
		for (let i = 0; i < 60 && !lost.every(chained); i++) await pause(25);
	}
	const TRANSPORT = ["play", "stop", "pause", "resume", "playFrom", "record"], SHARED = [...TRANSPORT, "select", "chain", "chainClear", "tempo", "nudge"];
	/* does the sync take this command? record: only the one that starts the machine; it writes on its own machine alone */
	function takes(s, m) {
		if (m.kitsOf) return true;
		ordered(s, m);
		if (!sync || !both() || !SHARED.includes(m.op)) return false;
		if (m.op === "record") return !s.playing && (!s.i || m.mode === "live");
		if (["select", "chain", "chainClear"].includes(m.op) && sides.some(x => x.song)) return false;	/* a song has its own patterns */
		return m.op !== "chain" || m.patterns.every(p => { const l = sides.map(x => (x.docs.patterns[p] || {})); return l[0].length && l[0].length === l[1].length; });
	}
	/* the answer to s's page sends the change of pattern at once: it comes when every kit is saved, the own one last */
	async function saveKits(s, m) {
		const r = await Promise.all(sides.filter(x => x !== s && m.kitsOf.includes(x.i)).map(x => post(x, { op: "saveKit" }))), bad = r.find(x => !x.ok);
		if (bad) s.api.page([{ ...bad, op: m.op, id: m.id }]);
		else if (m.kitsOf.includes(s.i)) pass(s, { op: "saveKit", id: m.id });
		else say(s, m);
	}
	/* one question for both, before anything is sent; its answers come back as commands (kitsOf: the sync's own word) */
	function question(s, lose, command, message, confirm, label) {
		s.api.page([{ type: "ask", ask: "discardKit", command, confirm,
			message: `${message}<br><b>${lose.map(x => `${NAMES[x.i]}: ${esc((((x.docs.workingKit || {}).doc || {}).name || "").trim() || "kit " + (x.kit + 1))}`).join("<br>")}</b>`,
			alternatives: [{ label, first: [{ op: "saveKit", kitsOf: lose.map(x => x.i) }] }] }]);
	}
	function take(s, m) {
		const o = sides[1 - s.i];
		if (m.kitsOf) { saveKits(s, m); return; }
		if (TRANSPORT.includes(m.op)) { transport(s, o, m); return; }
		if (m.op === "tempo") { bpm = m.bpm; pass(s, m); post(o, { op: "tempo", bpm }); return; }
		if (m.op === "nudge") { pass(s, m); post(o, { op: "nudge", pct: m.pct }); return; }
		ordered(o, m);
		if (m.op === "select") { if (joint) meet(s, m); else pattern(s, o, m); return; }
		if (m.op === "chain") {
			const lose = m.force ? [] : sides.filter(x => x.edited && m.patterns.some(p => kitOf(x, p) !== x.kit));
			if (lose.length) { question(s, lose, { op: "chain", patterns: m.patterns }, "You changed these kits, and the chain brings other ones:", "Chain without saving", "Save them, then chain"); for (const x of sides) x.order = null; say(s, m); return; }
			m = { ...m, force: true };
		}
		drop();
		together(() => { pass(s, m); post(o, m.op === "chain" ? { op: m.op, patterns: m.patterns, force: true } : { op: m.op }); });
	}
	/* the same pattern on both. While they play, a pattern changes at its end: the machine with the longer one gets the command
	   now, the other one when both ends are the same moment (as in phone/phoneUi.js) */
	const stepMs = s => { const p = s.docs.patterns[s.pat] || {}; return 15000 / (s.bpm || 120) / ({ "2X": 2, "3/4X": .75, "3/2X": 1.5 }[p.tempoMultiplier || p.multiplier] || 1); };
	const len = s => (s.docs.patterns[s.pat] || {}).length || 16;
	const songOf = s => { const g = s.machine && s.machine.song, d = s.docs.songs[g && g.current != null ? g.current : 0], l = d ? d.rows : [], e = l.findIndex(r => r.kind === "end"); return (e < 0 ? l : l.slice(0, e)).filter(r => r.kind === "pattern").map(r => r.pattern); };
	/* the kit a pattern brings; in CLASSIC mode (Machinedrum) it brings none */
	const kitOf = (s, p) => !s.i && s.docs.global && s.docs.global.extendedMode === false ? s.kit : (s.docs.patterns[p] || {}).kit;
	const esc = t => String(t).replace(/[&<>"]/g, c => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" })[c]);
	/* ---------- New beat and Duplicate (shared/deskBeat.js) on both: each editor makes its own copy, and the switch to it, or back
	   by Undo, waits here until both have asked for it. Their kits are saved by then ---------- */
	let joint = null;
	const joinable = () => sync && both() && sides.every(s => s.api.beat.on);
	const joined = () => sync && both() && !sides.some(s => s.song) && sides.every(s => s.api.beat.on);
	function meeting() { if (joint) clearTimeout(joint.timer); joint = { got: [null, null], left: [false, false], timer: setTimeout(switchBoth, 8000) }; }
	function meet(s, m) { if (joint.got[s.i]) say(s, joint.got[s.i]); joint.got[s.i] = m; if (joint.got.every((g, i) => g || joint.left[i])) switchBoth(); }
	/* its editor asks for no switch: it could not make its copy, or is back already */
	function leave(s) { if (!joint || joint.got[s.i]) return; joint.left[s.i] = true; if (joint.got.some(Boolean)) switchBoth(); }
	function switchBoth() {
		const { got, timer } = joint; clearTimeout(timer); joint = null;
		const [a, b] = got, one = a || b; if (!one) return;
		if (a && b && a.p !== b.p) { drop(); together(() => sides.forEach((x, i) => pass(x, { ...got[i], force: true }))); return; }	/* back, each to where it was */
		const s = a && b ? sides[front] : sides[a ? 0 : 1], o = sides[1 - s.i];
		if (a && b) say(o, got[o.i]);
		pattern(s, o, a && b ? { ...got[s.i], force: true } : one);
	}
	const partner = i => ({
		free: p => !joined() || sides[1 - i].api.beat.free(p),
		start(copy, p) {
			if (!joined()) return;
			const s = sides[i], o = sides[1 - i], mine = s.api.beat;
			meeting();
			o.api.beat.start(copy, p, true).then(b => {
				if (!b) { leave(o); return; }
				if (b.links && b.k == null) setTimeout(() => mine.say(`${NAMES[o.i]}: NO FREE KIT, ${name(p)} SHARES K${String(b.source + 1).padStart(2, "0")}`), 3600);
			}, () => leave(o));
		},
		patternMode: () => !joinable() || sides[1 - i].api.beat.patternMode(),
		busy: () => !!joint || joined() && sides[1 - i].api.beat.busy,
		undone() { if (!joined()) return; meeting(); if (!sides[1 - i].api.beat.undo(true)) joint.left[1 - i] = true; }
	});
	const name = p => "ABCDEFGH"[p >> 4] + String((p & 15) + 1).padStart(2, "0");
	const say = (s, m, note = "") => s.api.page([{ type: "result", op: m.op, id: m.id, ok: true, errors: [], note }]);
	let wait = null;
	function drop() { wait = null; for (const s of sides) if (s && s.next != null) { s.next = null; s.api.page([{ type: "machine", doc: s.machine }]); } }
	async function pattern(s, o, m) {
		const cmd = { op: "select", p: m.p, force: true }, lose = m.force ? [] : sides.filter(x => x.edited && kitOf(x, m.p) !== x.kit);
		if (lose.length) {
			question(s, lose, { op: "select", p: m.p, ...(m.now ? { now: true } : {}) }, `You changed these kits, and ${name(m.p)} brings its own:`, "Change without saving", "Save them, then change");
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
		if (["play", "playFrom"].includes(m.op) && !m.force) {	/* a song brings the kits of its rows */
			const lose = sides.filter(x => (x.song || (x === s && m.op === "playFrom")) && x.edited && songOf(x).some(p => kitOf(x, p) !== x.kit));
			if (lose.length) { const { id, ...c } = m; question(s, lose, c, "You changed these kits, and the song brings other ones:", "Play without saving", "Save them, then play"); say(s, m); return; }
		}
		drop();
		const mine = ++turn, on = ["play", "playFrom", "record"].includes(m.op);
		if (!on) { together(() => { pass(s, m); post(o, { op: m.op }); }); return; }
		even();
		const chains = sides.map(wanted);
		if (s.playing || o.playing) { await stopBoth(); await pause(40); if (mine !== turn) return; }
		await free(); if (mine !== turn) return;
		let late = false;	/* a machine took the command but plays only once an edit is in */
		const go = async c => {
			await rechain(chains);
			const l = await together(() => Promise.all([c(), post(o, { op: "play", force: true })]));
			late = l.some(x => /taking an edit/.test(x.note || ""));
			return l[0];
		};
		s.asked = 0;
		const r = await go(() => pass(s, m));
		if (s.asked || !r.ok) { stopBoth(); return; }	/* it asks first (TRANSPORT is IGNORE): the answer sends the command again */
		/* in its first second a machine can miss the command: both start again, until both play or someone presses a key */
		for (let i = 0; i < 6; i++) {
			await pause(350);
			if (mine !== turn || (!late && s.playing && o.playing)) return;
			if (late || s.playing || o.playing) { await stopBoth(); await pause(60); }
			if (late) await free();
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
		if (sides.some(s => s.playing)) { const s = sides[front], o = sides[1 - front]; (async () => { await stopBoth(); await pause(40); await free(); together(() => { post(s, { op: "play" }); post(o, { op: "play" }); }); })(); }
	}

	/* ---------- what an editor's desk says, on its way to the page: gives back what the page gets ---------- */
	function hear(s, messages) {
		return messages.filter(m => {
			switch (m.type) {
			case "syxPreview": case "syxProgress": part(s, m); break;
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
				if (!same) { keys[s.i].classList.toggle("plays", s.playing); tell(); }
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

	/* ---------- files with both machines ---------- */
	/* A .syx holds messages one after another, each with its machine in its head: F0 00 20 3C 02 the Machinedrum's, 03 the
	   Monomachine's. A machine passes over the other's, so one file can have both */
	const SLOTS = [{ kit: 64, pattern: 128, song: 32, global: 8 }, { kit: 128, pattern: 128, song: 24, global: 8, wave: 64 }];
	const stamp = () => { const d = new Date(), two = n => String(n).padStart(2, "0"); return `${d.getFullYear()}-${two(d.getMonth() + 1)}-${two(d.getDate())} ${two(d.getHours())}${two(d.getMinutes())}`; };
	/* the same choice for a machine: only its own kinds, the ranges within its slots; null: nothing of it is there */
	function askFor(i, req) {
		if (!req.kinds) return req;
		const kinds = req.kinds.filter(k => SLOTS[i][k] && (!req.ranges[k] || req.ranges[k][0] < SLOTS[i][k]));
		return kinds.length ? { kinds, ranges: Object.fromEntries(kinds.filter(k => req.ranges[k]).map(k => [k, [req.ranges[k][0], Math.min(req.ranges[k][1], SLOTS[i][k] - 1)]])) } : null;
	}
	async function exportBoth(s, req) {
		const got = [];
		for (const x of sides) { const r = askFor(x.i, req); got.push(r && await x.api.exportSyx(r)); }
		const have = got.filter(Boolean);
		if (!have.length) return "There was nothing to export.";
		const what = req.playing ? sides.every(x => x.pat === s.pat) && req.playing.includes("pattern") ? name(s.pat) : "playing " + stamp() : stamp();
		const all = new Uint8Array(have.reduce((n, g) => n + g.bytes.length, 0)); let at = 0;
		for (const g of have) { all.set(g.bytes, at); at += g.bytes.length; }
		const file = `${have.length > 1 ? "MD + MM" : NAMES[got.findIndex(Boolean)]} ${what}.syx`;
		s.api.saveAs(file, all);
		const left = have.map(g => g.leftOut).filter(Boolean).map(x => " " + x).join("");
		return (have.length > 1 ? `${file}: both machines in one file.` : `${file}: the ${NAMES[got.findIndex(g => !g)]} had nothing to export.`) + left;
	}
	/* the messages of each machine; those of neither (a sample dump) are the Machinedrum's */
	function split(b) {
		const parts = [[], []], seen = [false, false];
		for (let at = 0; at < b.length;) {
			const from = b.indexOf(0xf0, at); if (from < 0) break;
			let to = b.indexOf(0xf7, from); to = to < 0 ? b.length : to + 1;
			const own = b[from + 1] === 0 && b[from + 2] === 0x20 && b[from + 3] === 0x3c && (b[from + 4] === 2 || b[from + 4] === 3), i = own ? b[from + 4] - 2 : 0;
			if (own) seen[i] = true;
			parts[i].push(b.subarray(from, to)); at = to;
		}
		return parts.map((p, i) => { if (!seen[i]) return null; const all = new Uint8Array(p.reduce((n, x) => n + x.length, 0)); let at = 0; for (const x of p) { all.set(x, at); at += x.length; } return all; });
	}
	/* a file that is being imported on both: each editor has its part in its own window */
	let files = null;
	function openSyx(s, file, bytes) {
		files = null;
		const [md, mm] = split(bytes);
		if (md && mm) {
			files = { both: true, going: false, parts: [null, null], text: i => files.parts[i] };
			sides[0].api.openSyx(file, md); sides[1].api.openSyx(file, mm);
			return;
		}
		const to = md ? sides[0] : mm ? sides[1] : s;
		if (to !== s) show(to.i);	/* the other machine's file */
		to.api.openSyx(file, bytes);
	}
	/* what an editor says about its part, for the line in the other's window */
	function part(s, m) {
		if (!files) return;
		if (m.type === "syxPreview") files.parts[s.i] = m.ok ? ["kit", "pattern", "song", "global"].filter(k => (m.items[k] || []).length).map(k => `${m.items[k].length} ${k}${m.items[k].length > 1 ? "s" : ""}`).join(", ") || "settings" : m.text;
		else files.parts[s.i] = m.text || files.parts[s.i];
		for (const x of sides) setTimeout(() => x.api.filesChanged(), 0);
	}
	function importBoth(s, check) {
		if (!files || files.going || !files.both) return;
		files.going = true;
		sides[1 - s.i].api.startImport(check);
	}
	function dropFiles(s) { if (!files || files.going) return; files = null; sides[1 - s.i].api.closeImport(); }
	/* a project of both, or of one machine */
	function load(s, all) {
		const mine = all.filter(p => NAMES.includes(p.machine));
		if (!mine.length) { s.api.alert("This project is for another machine."); return; }
		for (const p of mine) sides[NAMES.indexOf(p.machine)].api.load(p);
		if (mine.length === 1) show(NAMES.indexOf(mine[0].machine));
	}

	/* the project file that is open, one for both editors (page/mdmmWeb.js) */
	const doc = { name: "", handle: null, saved: "", auto: "", say: "", n: 0, tell: () => { for (const s of sides) if (s) s.api.tellFiles(); } };
	/* its keys while the tabs have the keyboard; in an editor they are the editor's */
	addEventListener("keydown", e => {
		const what = (e.metaKey || e.ctrlKey) && !e.altKey && { s: e.shiftKey ? "saveAs" : "save", o: "open" }[e.key.toLowerCase()];
		if (!what || !sides[front]) return;
		e.preventDefault(); sides[front].api.files(what).catch(x => sides[front].api.alert(`Not done: ${x && x.message || x}`));
	});

	const side = i => ({
		doc,
		i, names: NAMES, waking,
		module: () => compiled = compiled || W.wasm().then(b => WebAssembly.compile(b)),
		sound, node: o => new AudioWorkletNode(ctx, "mdmm-machine", o),
		join(api) {
			sides[i] = { i, api, waits: new Map(), docs: blank(), machine: null, up: false, playing: false, step: -1, pat: 0, next: null, kit: 0, edited: false, song: false, bpm: 0, asked: 0, shownAt: 0 };
			api.beat.partner = partner(i);
			api.synced(sync); api.shown(front === i);
		},
		takes: m => takes(sides[i], m), take: m => take(sides[i], m), hear: m => hear(sides[i], m),
		apis: () => sides.map(s => s.api), load: all => load(sides[i], all),
		exportBoth: req => exportBoth(sides[i], req), openSyx: (file, bytes) => openSyx(sides[i], file, bytes), get files() { return files; },
		importBoth: check => importBoth(sides[i], check), dropFiles: () => dropFiles(sides[i]),
		back: () => { if (document.activeElement === frames[i]) toFront(); },	/* from the hidden editor to the front one */
		show, other: () => show(1 - i), setSync, get inFront() { return front === i; },
		midi() { for (const s of sides) if (s && s.i !== i) s.api.midi(); }
	});
	async function open() {
		const pages = await Promise.all(["md", "mm"].map(id => W.unpack("mdmm-page-" + id).then(b => new TextDecoder().decode(b))));
		pages.forEach((html, i) => {
			const f = document.createElement("iframe");
			f.title = NAMES[i] + " Editor"; f.allow = "autoplay; midi; microphone";
			f.id = "editor-" + i; f.dataset.zooms = "1"; f.setAttribute("role", "tabpanel"); f.setAttribute("aria-labelledby", keys[i].id);
			f.srcdoc = html;
			f.addEventListener("load", () => { if (!i) dress(f); plate(f, i); keyboard(f, i); if (i === front) toFront(); });
			frames.push(f); document.body.appendChild(f);
		});
		show(front, false);
	}
	return { side, open, get state() { return { front, sync, bpm, audio: ctx && ctx.state, sides: sides.map(s => s && { up: s.up, playing: s.playing, bpm: s.bpm, pat: s.pat, step: s.step, next: s.next, song: s.song }) }; }, setSync, show };
})();
Pair.open();
