"use strict";
/* Both desktop editors in one page (doc/modern-ux/WEB.md). Each editor is the single page as it is, in a frame: the pages
   use the same names for different things. This page has what they share:
     the module and the audio context (one worklet scope, so both machines can take packets at the same instant)
     the two tabs along the top: which editor is in front
     the sync, on by default: one tempo, one start and stop, one pattern number. Its setting is in the TEMPO window and the menus.
     files with both machines: SysEx and projects
   A frame's page/mdmmWeb.js has a side of it as MDMM_WEB.pair, and gives its own commands in join(). */
window.Pair = (() => {
	const W = window.MDMM_WEB, NAMES = ["Machinedrum", "Monomachine"], TABS = ["MD Editor", "MM Editor"], KEY = "mdmm-pair", QUIET_MS = 250, OWN = 1e9;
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
	   {mdmm: "show", side: 0 or 1} changes, {mdmm: "look", dark: true or false} sets the look of both, and it hears
	   {mdmm: "tabs", front, playing: [MD, MM], dark (the one in front)} */
	const tell = () => { if (parent !== window) parent.postMessage({ mdmm: "tabs", names: TABS, front, playing: sides.map(s => !!(s && s.playing)), looks, dark: isDark() }, "*"); };
	addEventListener("message", e => {
		const m = e.data;
		if (parent === window || e.source !== parent || !m) return;
		if (m.mdmm === "bar") { document.body.classList.toggle("nobar", m.on === false); tell(); }
		else if (m.mdmm === "show" && (m.side === 0 || m.side === 1)) show(m.side);
		else if (m.mdmm === "look" && typeof m.dark === "boolean") setLook(m.dark);
	});
	/* the editors' plates (the Monomachine has a dark one too): the tab in front is one with its page */
	const looks = [null, null], lamp = document.querySelector("#look"), DARK = ["mk2", "mk2d"], light = ["mk1", "mk2"];
	const plateOf = i => frames[i]?.contentDocument?.documentElement.dataset.plate;
	const isDark = () => plateOf(front) ? plateOf(front) === DARK[front] : null;
	/* light or dark, for both; each editor keeps its own (the engine menu's PLATE changes one). A Monomachine that was an MKI is one again */
	function setLook(dark) {
		frames.forEach((f, i) => {
			const now = plateOf(i), set = f.contentWindow.setPlate; if (!now || typeof set !== "function" || dark === (now === DARK[i])) return;
			if (dark) light[i] = now;
			set(dark ? DARK[i] : light[i], true);
		});
	}
	function lookKey() {
		const dark = isDark(); lamp.hidden = dark == null; if (dark == null) return;
		lamp.classList.toggle("dark", dark); lamp.title = dark ? "Light look, both editors" : "Dark look, both editors"; lamp.setAttribute("aria-label", lamp.title);
	}
	lamp.addEventListener("click", () => { setLook(!isDark()); toFront(); });
	function plate(f, i) {
		const d = f.contentDocument, read = () => {
			const e = d.createElement("i"); e.style.cssText = "display:none;background:var(--plate)"; d.body.appendChild(e);
			const paper = getComputedStyle(e).backgroundColor; e.remove();
			const [r, g, b] = (paper.match(/[\d.]+/g) || [217, 218, 213]).map(Number), ink = r * .3 + g * .6 + b * .1 > 128 ? "#1b1b1b" : "#efefea";
			if (looks[i] && looks[i].paper === paper) return;
			looks[i] = { paper, ink };
			f.style.background = paper;	/* where a scroll bar would stand */
			keys[i].style.setProperty("--paper", paper); keys[i].style.setProperty("--ink", ink); keys[i].classList.toggle("dark", ink !== "#1b1b1b"); lookKey(); tell();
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
	const toFront = () => {
		const f = frames[front]; f.contentWindow.focus();
		/* Safari, in a site's frame: the window alone does not take it, and the element may have it without the editor in it */
		if (document.hasFocus() && !(document.activeElement === f && f.contentDocument.hasFocus())) { f.blur(); f.focus(); }
	};
	/* a site gives the keyboard to this page as a whole, not to an editor */
	const mine = () => setTimeout(() => { if (frames[front] && document.hasFocus() && (!document.activeElement || document.activeElement === document.body || document.activeElement === frames[front] && !frames[front].contentDocument.hasFocus())) toFront(); });
	addEventListener("focus", mine);
	function keyboard(f, i) {
		const back = () => { if (i !== front && document.activeElement === f) { f.contentDocument.activeElement?.blur(); toFront(); } };
		f.contentDocument.addEventListener("focusin", back); back();
		f.contentWindow.addEventListener("blur", mine);
		f.contentWindow.addEventListener("pointerdown", () => { if (i === front && document.activeElement !== f) f.contentWindow.focus(); }, true);
	}
	function show(i, focus = true) {
		const left = sides[front], to = sides[i];
		if (i !== front && left && to && (left.api.shelf.open === "mutes") !== (to.api.shelf.open === "mutes")) to.api.shelf.press("mutes");	/* the mute pads are open on both or on none */
		if (i !== front && left && to) {
			left.api.sounds.close(true);	/* a sound that is being tried stays, as after a click beside the window */
			for (const w of ["click", "count", "first"]) if (to.api.click[w] !== left.api.click[w]) to.api.click.set(w, left.api.click[w]);	/* one click, one count-in and one First hit starts */
		}
		front = i; keep(); clicks();
		keys.forEach((b, n) => { b.setAttribute("aria-selected", String(n === i)); b.tabIndex = n === i ? 0 : -1; });
		tell(); lookKey();
		frames.forEach((f, n) => { f.classList.toggle("on", n === i); f.inert = n !== i; });	/* inert: nothing in the hidden one takes the keyboard */
		document.title = TABS[i];
		if (focus) toFront();
		for (const s of sides) if (s) s.api.shown(s.i === i);
		if (to && left !== to && to.away) far(to);
	}

	/* ---------- the sound: one context for both, made with the page; the first click or key starts it ---------- */
	async function add(code) {	/* as in page/mdmmWeb.js: a page from a file takes only data:, a site's rules may take only blob: */
		try { await ctx.audioWorklet.addModule("data:text/javascript;charset=utf-8," + encodeURIComponent(code)); }
		catch (_) { await ctx.audioWorklet.addModule(URL.createObjectURL(new Blob([code], { type: "text/javascript" }))); }
	}
	function sound(rate) {
		if (!ctx) {
			ctx = new AudioContext({ sampleRate: rate, latencyHint: .02 /* as mdmmWeb.js */ });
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
	const ordered = (s, m) => { if (["chain", "chainClear", "select"].includes(m.op)) { s.ran = false; s.order = { chain: m.op === "chain" && m.patterns.length > 1 ? m.patterns : null, t: Date.now() }; } };	/* ran: it has played its chain */
	const wanted = s => s.order && Date.now() - s.order.t < 1500 && !s.song ? s.order.chain : chained(s);
	async function rechain(chains) {
		for (let i = 0; i < 12 && chains[1] && chained(sides[1]); i++) await pause(25);	/* what the stop did is told a moment later */
		const lost = sides.filter((s, i) => chains[i] && (s.ran || !chained(s))); if (!lost.length) return;	/* one that has run starts from its first pattern again, on both */
		/* the old chain goes first, and PLAY waits for the first pattern: else the Monomachine plays one pattern behind */
		const old = lost.filter(chained), there = s => chained(s) && s.pat === chains[s.i][0];
		if (old.length) { await together(() => Promise.all(old.map(s => post(s, { op: "chainClear" })))); for (let i = 0; i < 40 && old.some(chained); i++) await pause(25); }
		await together(() => Promise.all(lost.map(s => post(s, { op: "chain", patterns: chains[s.i], force: true }))));
		for (let i = 0; i < 60 && !lost.every(there); i++) await pause(25);
		for (const s of lost) s.ran = false;
	}
	const TRANSPORT = ["play", "stop", "pause", "resume", "playFrom", "record"], SHARED = [...TRANSPORT, "select", "chain", "chainClear", "tempo", "nudge"];
	/* the click (shared/deskTransport.js): one switch for both, and one machine clicks: the one in front, or the other where that
	   one is silent. The count-in waits here for its recording, then both machines count and start, and the recording one is heard */
	function clicks() {
		if (!sides[0] || !sides[1]) return;
		const at = sides[front].playing || !sides[1 - front].playing ? front : 1 - front;
		for (const s of sides) if (s.tick) { const on = s.tick.on && s.i === at, k = on + " " + s.tick.ticks; if (s.ticks !== k) { s.ticks = k; post(s, { op: "click", on, ticks: s.tick.ticks }); } }
	}
	function click(s, m) {
		say(s, m);
		if (m.on != null) {
			s.tick = { on: !!m.on, ticks: m.ticks };
			const o = sides[1 - s.i]; if (s.i === front && o.api.click.click !== s.tick.on) o.api.click.set("click", s.tick.on);
			clicks();
		} else if (m.count) s.count = m;
		else uncount();
	}
	let counts = null;	/* {until, s}: both count */
	function uncount() {
		turn++; for (const s of sides) s.count = null;
		if (counts) { counts = null; together(() => { for (const s of sides) post(s, { op: "click", count: 0 }); }); }
	}
	/* does the sync take this command? record: only the one that starts the machine; it writes on its own machine alone */
	function takes(s, m) {
		if (m.kitsOf) return true;
		if (m.op === "soloSet") { soloed(s, m); return false; }
		if (m.op === "click" && sides[1 - s.i] && (m.on != null || (sync && both()) || !m.count && counts)) return true;
		if (m.op === "noteOff" && s.hit && m.t === s.hit.t && m.pitch === s.hit.pitch) return true;
		ordered(s, m);
		if (m.op === "copyRow") s.row = rowAt(s, m.s, m.i);
		if (!sync || !both()) return false;
		if (SONG.includes(m.op)) return songTakes(s, m);
		if (!SHARED.includes(m.op)) return false;
		if (m.op === "record") return !s.playing && (!s.i || m.mode === "live");
		if (["select", "chain", "chainClear"].includes(m.op) && sides.some(x => x.song)) return false;	/* a song has its own patterns */
		if (m.op !== "chain") return true;
		const of = p => sides.map(x => x.docs.patterns[p] || {}), odd = m.patterns.find(p => { const [a, b] = of(p); return !(a.length && a.length === b.length && Math.abs(lasts(a) - lasts(b)) < .001); });
		if (odd == null) return true;
		const [a, b] = of(odd);
		if (a.length && b.length) s.alone = { id: m.id, note: `Chained on the ${NAMES[s.i]} only: ${name(odd)} has another ${a.length === b.length ? "speed" : "length"} on the ${NAMES[1 - s.i]}.` };
		return false;
	}
	/* the answer to s's page sends the change of pattern at once: it comes when every kit is saved, the own one last */
	let saved = 0;	/* a machine that saves a kit plays only after it: up to 0.7 s, and each its own time */
	async function saveKits(s, m) {
		const r = await Promise.all(sides.filter(x => x !== s && m.kitsOf.includes(x.i)).map(x => post(x, { op: "saveKit" }))), bad = r.find(x => !x.ok);
		saved = Date.now();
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
		if (m.op === "click") { click(s, m); return; }
		if (m.op === "noteOff") { letGo(s, m); return; }
		if (TRANSPORT.includes(m.op)) { transport(s, o, m); return; }
		if (m.op === "undo" || m.op === "redo") { back(s, o, m); return; }
		if (SONG.includes(m.op)) { song(s, o, m); return; }
		if (m.op === "tempo") { bpm = m.bpm; pass(s, m); post(o, { op: "tempo", bpm }); return; }
		if (m.op === "nudge") { nudged = m.pct ? { pct: m.pct, end: Infinity } : { ...nudged, end: performance.now() + 2500 }; pass(s, m); post(o, { op: "nudge", pct: m.pct }); return; }
		ordered(o, m);
		if (m.op === "select") { if (joint) meet(s, m); else pattern(s, o, m); return; }
		if (m.op === "chain") {
			const lose = m.force ? [] : sides.filter(x => x.edited && m.patterns.some(p => kitOf(x, p) !== x.kit));
			if (lose.length) { question(s, lose, { op: "chain", patterns: m.patterns }, "You changed these kits, and the chain brings other ones:", "Chain without saving", "Save them, then chain"); for (const x of sides) x.order = null; say(s, m); return; }
			m = { ...m, force: true };
		}
		drop();
		if (m.op === "chain") { meetAt(s, o, m, { op: "chain", patterns: m.patterns, force: true }, m.patterns[0]); return; }
		together(() => { pass(s, m); post(o, { op: m.op }); });
	}
	/* the same pattern, or chain, on both. While they play, a pattern changes at its end: the machine with the longer one gets the command
	   now, the other one when both ends are the same moment (as in phone/phoneUi.js) */
	const speed = p => ({ "2X": 2, "3/4X": .75, "3/2X": 1.5 }[p.tempoMultiplier || p.multiplier] || 1), lasts = p => p.length / speed(p);
	const stepMs = s => 15000 / (s.bpm || 120) / speed(s.docs.patterns[s.pat] || {});
	const len = s => (s.docs.patterns[s.pat] || {}).length || 16;
	const songOf = s => { const g = s.machine && s.machine.song, d = s.docs.songs[g && g.current != null ? g.current : 0], l = d ? d.rows : [], e = l.findIndex(r => r.kind === "end"); return (e < 0 ? l : l.slice(0, e)).filter(r => r.kind === "pattern").map(r => r.pattern); };
	/* the kit a pattern brings; in CLASSIC mode (Machinedrum) it brings none */
	const kitOf = (s, p) => !s.i && s.docs.global && s.docs.global.extendedMode === false ? s.kit : (s.docs.patterns[p] || {}).kit;
	const esc = t => String(t).replace(/[&<>"]/g, c => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" })[c]);
	/* ---------- one song for both: a row added, changed, moved or taken out goes into the same song of the other machine too, as
	   long as the two songs have the same rows (kind, pattern, target). Two songs that differ stay as they are, each edited alone.
	   What only one machine has (mutes, transposes) stays its own ---------- */
	const EDITS = ["rowInsert", "rowSet", "rowDelete", "rowMove", "pasteRow"], SONG = [...EDITS, "undo", "redo", "seqMode", "selectSong", "loadSong"], LOAD = ["selectSong", "loadSong"], SONGS = 24;
	const songNow = s => { const g = s.machine && s.machine.song; return g && g.current != null ? g.current : 0; };
	const slotOf = (s, n) => n != null ? n : songNow(s);
	const list = (s, n) => { const d = s.docs.songs[n]; if (!d) return null; const e = d.rows.findIndex(r => r.kind === "end"); return e < 0 ? d.rows : d.rows.slice(0, e); };
	const rowAt = (s, n, i) => { const l = list(s, slotOf(s, n)); return l && l[i] || null; };
	const isRow = r => r.kind === "pattern", goes = r => r.kind === "loop" || r.kind === "jump";
	const alike = n => { const [a, b] = sides.map(x => list(x, n)); return !!a && !!b && a.length === b.length && a.every((r, i) => r.kind === b[i].kind && (!isRow(r) || r.pattern === b[i].pattern) && (!goes(r) || r.target === b[i].target)); };
	/* one of them empty: that machine would fall silent */
	const songsMeet = (a, b) => { const x = list(sides[0], a), y = list(sides[1], b); return !!x && !!y && !x.length === !y.length; };
	/* the page's order counts, and a song that a machine has not read yet is read first: songs is the queue for that */
	let songs = null;
	function songTakes(s, m) {
		if (m.op === "undo" || m.op === "redo") return !!songs || !!marked(s, m.op);
		if (m.op === "seqMode") return true;
		const n = slotOf(s, m.s);
		if (n >= SONGS) {
			if (LOAD.includes(m.op)) s.tell = { id: m.id, text: `. The Monomachine has songs 1 to ${SONGS} and stays on ${String(songNow(sides[1]) + 1).padStart(2, "0")}` };	/* one line with the machine's own answer */
			else if (!apart.has(n)) { apart.add(n); s.api.beat.say(`THE MONOMACHINE HAS SONGS 1 TO ${SONGS}: THIS ONE IS THE MACHINEDRUM'S`); }
		}
		return n < SONGS && !(m.op === "rowSet" && list(s, n) && !shares(rowAt(s, n, m.i), m.row)) && !(m.op === "pasteRow" && !s.row);
	}
	const known = async (x, n) => {
		if (list(x, n)) return;
		await post(x, { op: "load", kind: "song", slot: n });
		for (let i = 0; i < 60 && !list(x, n); i++) await pause(25);
	};
	function song(s, o, m) {
		const go = async () => {
			if (m.op === "undo" || m.op === "redo") { await back(s, o, m); return; }
			if (m.op === "seqMode") {
				if (m.song) await Promise.all(sides.map(x => known(x, songNow(x))));
				if (!m.song || songsMeet(songNow(sides[0]), songNow(sides[1]))) songMode(s, o, m); else pass(s, m);
				return;
			}
			const n = slotOf(s, m.s);
			await Promise.all(sides.map(x => known(x, n)));
			if (LOAD.includes(m.op)) { together(() => { pass(s, m); if (songsMeet(n, n)) post(o, { op: LOAD[o.i], s: n }); }); return; }
			if (alike(n)) { rows(s, o, m); await marking; return; }
			pass(s, m);
			if (!apart.has(n)) { apart.add(n); s.api.beat.say(`ONLY THE ${NAMES[s.i].toUpperCase()}'S SONG ${String(n + 1).padStart(2, "0")}: THE TWO DIFFER`); }
		};
		/* nothing before it and nothing to read: at once */
		const mine = songs = songs ? songs.then(go) : go();
		mine.catch(() => { }).finally(() => { if (songs === mine) songs = null; });
	}
	const apart = new Set();	/* said once */
	/* a row's part of its pattern, in steps, and its time */
	const patAt = (s, p) => s.docs.patterns[p] || {}, unit = (s, p) => 1 / ({ "2X": 2, "3/4X": .75, "3/2X": 1.5 }[patAt(s, p).tempoMultiplier || patAt(s, p).multiplier] || 1);
	const full = (s, p) => patAt(s, p).length || 16;
	const span = (s, r) => s.i ? [r.offset || 0, r.length || full(s, r.pattern) - (r.offset || 0)] : [r.start || 0, (r.end || full(s, r.pattern)) - (r.start || 0)];
	const sixths = (s, p) => Math.round(unit(s, p) * 6), gcd = (a, b) => b ? gcd(b, a % b) : a;	/* a step of each speed is a whole number of sixths */
	const measure = (s, r) => [r.kind, r.target || 0, r.repeats, ...isRow(r) ? [r.pattern, ...span(s, r)] : []].join();
	const pace = r => isRow(r) && r.tempo != null ? r.tempo : null;
	const shares = (was, r) => !was || !r || was.kind !== r.kind || pace(was) !== pace(r) || ["pattern", "target", "repeats", "start", "end", "offset", "length"].some(k => was[k] !== r[k]);
	const EMPTY = [{ kind: "pattern", pattern: 0, repeats: 0, start: 0, end: 16, tempo: null, mutes: [] },
		{ kind: "pattern", pattern: 0, target: 0, repeats: 0, mutes: 0, midiMutes: 0, offset: 0, length: 16, transpose: 0, trackTranspose: Array(6).fill(0), midiTranspose: Array(6).fill(0), tempo: null, x3: 0, x21: 0 }];
	const piece = (s, from, n) => s.i ? { offset: from, length: n } : { start: from, end: from + n };
	/* s's row, and the same one for o on top of its own old one: both last equally long. The machine with the shorter pattern
	   repeats it, and the count goes in steps with which both end together */
	function pairOf(s, o, row, was, base) {
		const other = { ...(base || EMPTY[o.i]), kind: row.kind };
		if (!isRow(row)) { if (o.i) other.pattern = 254; other.target = row.target || 0; other.repeats = row.repeats || 0; return [row, o.i ? other : { kind: row.kind, ...(goes(row) ? { target: row.target } : {}), ...(row.kind === "loop" ? { repeats: row.repeats } : {}) }]; }
		const mine = { ...row, tempo: pace(row) == null ? null : Math.round(row.tempo) }, p = row.pattern;	/* the Monomachine's rows have whole tempos */
		other.tempo = mine.tempo;
		if (was && base && isRow(was) && measure(s, was) === measure(s, row)) return [mine, other];
		other.pattern = p;
		const [from, n] = span(s, row), whole = full(o, p), a = n * sixths(s, p), b = whole * sixths(o, p);
		if (n < full(s, p) && from + n <= whole && unit(s, p) === unit(o, p)) Object.assign(other, piece(o, from, n), { repeats: mine.repeats });	/* the same part of both */
		else if (n < full(s, p) && a <= b && a % sixths(o, p) === 0) Object.assign(other, piece(o, 0, a / sixths(o, p)), { repeats: mine.repeats });
		else {	/* step: how often each one plays until both end together. More and fewer go in those steps */
			const g = gcd(a, b), step = b / g, theirs = a / g, most = Math.floor(64 / Math.max(step, theirs)), count = row.repeats + 1;
			const less = was && isRow(was) && was.pattern === p && span(s, was).join() === span(s, row).join() && count <= was.repeats;
			const times = Math.min(most, Math.max(1, less ? Math.floor(count / step) : Math.ceil(count / step)));
			if (most) { mine.repeats = times * step - 1; Object.assign(other, piece(o, 0, whole), { repeats: times * theirs - 1 }); }
			else { Object.assign(other, piece(o, 0, whole), { repeats: mine.repeats }); s.api.beat.say(`${name(p)} HAS LENGTHS THAT DON'T MEET: SET THE ROW ON EACH`); }
		}
		return [mine, other];
	}
	function rows(s, o, m) {
		const n = slotOf(s, m.s), g = m.g ? { g: OWN + m.g } : {}, at = i => [rowAt(s, n, i), rowAt(o, n, i)];
		let mine = { ...m, s: n }, theirs = { op: m.op, s: n, ...g };
		if (m.op === "rowInsert" || m.op === "pasteRow") {
			const row = m.op === "pasteRow" ? s.row : m.row, above = m.i ? at(m.i - 1) : [], twin = above[0] && !shares(above[0], row);
			const [a, b] = twin ? [row, above[1]] : pairOf(s, o, row, null, null);	/* the row above once more: the other one's too */
			mine = { op: "rowInsert", id: m.id, s: n, i: m.i, row: a, ...(m.g ? { g: m.g } : {}) }; theirs = { ...theirs, op: "rowInsert", i: m.i, row: b };
		} else if (m.op === "rowSet") {
			const [was, base] = at(m.i), [a, b] = pairOf(s, o, m.row, was, base);
			mine.row = a; Object.assign(theirs, { i: m.i, row: b });
		} else for (const k of ["i", "from", "to"]) if (m[k] != null) theirs[k] = m[k];
		const before = sides.map(x => x.undo), both1 = together(() => Promise.all([pass(s, mine), post(o, theirs)]));
		marking = both1.then(async ([a, b]) => {
			if (a.ok && !b.ok) s.api.beat.say(`${NAMES[o.i].toUpperCase()}: ${(b.errors || [])[0] || "THE ROW DID NOT GO IN"}`);
			if (!a.ok || !b.ok) return;
			await pairSteps(before);
		});
	}
	async function pairSteps(before) {
		for (let i = 0; i < 20 && !sides.every((x, i) => x.undo > before[i]); i++) await pause(25);	/* the counts come with the machine's news */
		const l = marks[marks.length - 1] || [0, 0], was = before.map((u, i) => Math.max(u, l[i]));	/* two quick ones: each its mark */
		for (let k = 1; sides.every((x, i) => was[i] + k <= x.undo); k++) { marks.push(was.map(u => u + k)); undone.length = 0; }
	}
	/* one Undo for both: marks holds how many steps each machine had right after such an edit. Undo takes it back on both only
	   while it is the newest step on both. undone, for Redo: how many each could do again, and all (its steps then, done and undone):
	   another sum means that something new was done since */
	const marks = [], undone = []; let marking = null;
	function marked(s, op) {
		const u = op === "undo", l = u ? marks : undone, k = u ? "undo" : "redo";
		while (l.length && sides.some((x, i) => x[k] < l[l.length - 1][i] || !u && x.undo + x.redo !== l[l.length - 1].all[i])) l.pop();
		const top = l[l.length - 1];
		return top && s[k] === top[s.i] ? top : null;
	}
	async function back(s, o, m) {
		if (s.take != null) { pass(s, m); return; }
		const u = m.op === "undo", top = marked(s, m.op), l = u ? marks : undone;
		if (!top) { pass(s, m); return; }
		if (o.take != null) { say(s, m, `Stop recording, then ${u ? "Undo" : "Redo"}`); return; }	/* it can't go with it now, and one alone would part them */
		l.pop();
		if (o[u ? "undo" : "redo"] !== top[o.i]) { pass(s, m); s.api.beat.say(`THE ${NAMES[o.i].toUpperCase()} HAS NEWER CHANGES: UNDO IT THERE`); return; }
		const was = sides.map(x => x.undo);
		await together(() => Promise.all([pass(s, m), post(o, { op: m.op })])).then(async r => {
			for (let i = 0; i < 20 && !sides.every((x, i) => (u ? x.undo < was[i] : x.undo > was[i])); i++) await pause(25);
			if (r.every(x => x.ok)) (u ? undone : marks).push(Object.assign(sides.map(x => u ? x.redo : x.undo), { all: sides.map(x => x.undo + x.redo) }));
		});
	}
	/* song mode on both; while they play it brings the kits of the rows at once */
	function songMode(s, o, m) {
		const lose = m.force || !m.song || !(s.playing || o.playing) ? [] : sides.filter(x => x.edited && songOf(x).some(p => kitOf(x, p) !== x.kit));
		if (lose.length) { question(s, lose, { op: "seqMode", song: true }, "You changed these kits, and the song brings other ones:", "Play without saving", "Save them, then play"); say(s, m); return; }
		drop();
		const force = m.song && (m.force || s.playing || o.playing) ? { force: true } : {};
		/* the Machinedrum forgets its chain in a song, the Monomachine keeps it: one that the machine in front no longer has goes */
		const has = x => x.song && x.machine.desk?.chain?.active, over = !m.song && has(o) && !has(s);
		together(() => { pass(s, { ...m, ...force }); post(o, { op: "seqMode", song: m.song, ...force }); if (over) post(o, { op: "chainClear" }); });
	}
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
	let chosenAt = null;
	const partner = i => ({
		free: p => !joined() || sides[1 - i].api.beat.free(p),
		/* steps on the other machine: its beat takes this one's kit too, with the sync off as well */
		has: p => both() && !!sides[1 - i].api.beat.has(p),
		bare: () => !joined() || sides[1 - i].api.beat.bare(),
		start(copy, p, set) {
			if (!joined()) return;
			const s = sides[i], o = sides[1 - i], mine = s.api.beat;
			meeting();
			o.api.beat.start(copy, p, true, set).then(b => {
				if (!b) { leave(o); return; }
				if (b.links && b.k == null) setTimeout(() => mine.say(`${NAMES[o.i]}: NO FREE KIT, ${name(p)} SHARES K${String(b.source + 1).padStart(2, "0")}`), 3600);
			}, () => leave(o));
		},
		patternMode: () => !joinable() || sides[1 - i].api.beat.patternMode(),
		/* the same choice of sounds for the other machine's new beat; one Undo then takes both back */
		sounds(what) { if (!joined()) return null; chosenAt = sides.map(s => s.undo); return Promise.resolve(sides[1 - i].api.beat.pick(what, true)).catch(() => false); },
		/* a set's kits on both machines, the Machinedrum's first */
		sets: () => joined() ? sides.map(s => s.api.beat.sets()) : null,
		hear(late) { if (joined()) sides[1 - i].api.beat.hear(late); },
		async chosen() { if (chosenAt) { const was = chosenAt; chosenAt = null; await pairSteps(was); } },
		taking: () => joined() && sides[1 - i].take != null,	/* it records: its Undo stays inside the take */
		busy: () => !!joint || joined() && sides[1 - i].api.beat.busy,
		undone() { if (!joined()) return; meeting(); if (!sides[1 - i].api.beat.undo(true)) joint.left[1 - i] = true; },
		redone() { if (!joined()) return; meeting(); if (!sides[1 - i].api.beat.redo(true)) joint.left[1 - i] = true; }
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
		meetAt(s, o, m, cmd, m.p);
	}
	/* cmd to both, p: the pattern it brings; m: s's own command, which wants the answer */
	function meetAt(s, o, m, cmd, p) {
		const t = sides.map(x => len(x) * stepMs(x)), send = x => x === s ? pass(s, { ...cmd, id: m.id }) : post(x, cmd);
		if (!s.playing || !o.playing || Math.abs(t[0] - t[1]) < 5) { together(() => { send(s); send(o); }); return; }
		const lead = sides[t[0] > t[1] ? 0 : 1], held = sides[1 - lead.i];
		held.next = p; wait = { lead, held, cmd };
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
	/* First hit starts: record carries the hit (t, vel, pitch), and here the machines may start a moment later, or once more. Its
	   note lasts as long as the key was down, from the start that plays it, and never ends before it began */
	const HIT = 120;
	function hitOff(s, h) { h.up = setTimeout(() => post(s, { op: "noteOff", t: h.t, pitch: h.pitch }), Math.max(0, h.at + h.len - performance.now())); }
	function letGo(s, m) {
		const h = s.hit; say(s, m); if (h.len != null) return;
		h.len = Math.max(HIT, performance.now() - h.from); if (h.at) hitOff(s, h);
	}
	function hitOn(s) { const h = s.hit; if (h) { clearTimeout(h.up); h.at = performance.now(); if (h.len != null) hitOff(s, h); } }
	async function transport(s, o, m) {
		if (m.op !== "record" || m.t == null) return run(s, o, m);
		const h = s.hit = { t: m.t, pitch: m.pitch, from: performance.now(), at: 0, len: null };
		try { await run(s, o, m); } finally { if (s.hit === h) s.hit = null; }
	}
	async function run(s, o, m) {
		if (!m.id) m = { ...m, id: ++ids };
		let count = m.op === "record" && s.count; s.count = null;
		if (counts && counts.until > performance.now()) { uncount(); together(() => { pass(s, { op: "stop", id: m.id }); post(o, { op: "stop" }); }); return; }	/* any of these keys gives a count-in up, in either editor */
		counts = null;
		if (["play", "playFrom"].includes(m.op) && !m.force) {	/* a song brings the kits of its rows */
			const lose = sides.filter(x => (x.song || (x === s && m.op === "playFrom")) && x.edited && songOf(x).some(p => kitOf(x, p) !== x.kit));
			if (lose.length) { const { id, ...c } = m; question(s, lose, c, "You changed these kits, and the song brings other ones:", "Play without saving", "Save them, then play"); say(s, m); return; }
			const chain = sides.filter(x => x.ran && x.edited && chained(x) && kitOf(x, chained(x)[0]) !== x.kit);
			if (chain.length) { const { id, ...c } = m; question(s, chain, c, "You changed these kits, and the chain starts with another one:", "Play without saving", "Save them, then play"); say(s, m); return; }
		}
		const owed = wait && wait.cmd.op === "chain" ? wait : null;	/* a chain one machine still waits for */
		drop();
		const mine = ++turn, on = ["play", "playFrom", "record"].includes(m.op);
		if (!on) { together(() => { pass(s, m); post(o, { op: m.op }); if (owed) post(owed.held, owed.cmd); }); return; }
		if (owed) ordered(owed.held, owed.cmd);
		even();
		const chains = sides.map(wanted);
		if (s.playing || o.playing) { await stopBoth(); await pause(40); if (mine !== turn) return; }
		if (Date.now() - saved < 850) { await pause(850 - (Date.now() - saved)); if (mine !== turn) return; }
		await free(); if (mine !== turn) return;
		const same = m.op === "playFrom" && songNow(s) === songNow(o) && alike(songNow(s));	/* one song: from the same row on both */
		const theirs = same ? { op: "playFrom", i: m.i, ...(m.force ? { force: true } : {}) } : { op: "play", force: true };
		let late = false;	/* a machine took the command but plays only once an edit is in */
		const go = async c => {
			await rechain(chains);
			if (count && mine !== turn) return { ok: true };	/* given up meanwhile */
			const l = await together(() => {
				if (count) { counts = { until: performance.now() + count.count * 60000 / count.bpm, s }; for (const x of sides) post(x, { op: "click", count: count.count, bpm: count.bpm, heard: x === s }); }
				hitOn(s);
				return Promise.all([c(), post(o, theirs)]);
			});
			late = l.some(x => /taking an edit/.test(x.note || ""));
			return l[0];
		};
		s.asked = o.asked = 0;
		const r = await go(() => pass(s, m));
		if (s.asked || o.asked || !r.ok) { if (counts) uncount(); stopBoth(); return; }	/* it asks first (TRANSPORT is IGNORE): the answer sends the command again */
		/* in its first second a machine can miss the command: both start again, until both play or someone presses a key */
		for (let i = 0; i < 6; i++) {
			await pause(350 + (counts && !late ? Math.max(0, counts.until - performance.now()) : 0));	/* they play when the count is over */
			if (mine !== turn || (!late && s.playing && o.playing)) return;
			if (counts && late) { counts = null; together(() => { for (const x of sides) post(x, { op: "click", count: 0 }); }); }
			if (!late) count = null;	/* it was heard */
			if (late || s.playing || o.playing) { await stopBoth(); await pause(60); }
			if (late) await free();
			if (mine !== turn) return;
			const { id, ...again } = m;
			await go(() => post(s, again));
		}
	}
	/* the mute pads (shared/deskMutes.js): each editor's strip has the pads of both machines, the Machinedrum's first */
	let padded = false;
	function mutes() {
		if (padded || !both()) return;
		const [a, b] = sides.map(s => s.api.mutes); if (!a.face || !b.face) return;
		padded = true; a.join(b.face, false, on => b.follow(on)); b.join(a.face, true, on => a.follow(on));
	}
	/* one solo for both, with the sync off too: a machine without one is silent while the other has one, also in a WAV file. The engines
	   keep it beside the mutes; `elsewhere` is not in a project, so it is said again to a machine that starts over */
	const alone = s => !s.solo.length && !!sides[1 - s.i]?.solo.length;
	const away = s => { s.away = alone(s); s.api.away(s.away); if (s.away && s.i === front) far(s); };
	const far = s => s.api.beat.say(`SOLO ON THE ${NAMES[1 - s.i].toUpperCase()}`);
	function soloed(s, m) {		/* m goes on to s's desk */
		s.solo = m.tracks || []; s.solos = { tracks: s.solo, mutes: m.mutes || [] }; if (alone(s)) m.elsewhere = true;
		if (alone(s) !== s.away) away(s);
		solos();
	}
	function solos(again) { for (const s of sides) if (s && (alone(s) !== s.away || s === again && s.away)) { away(s); post(s, { op: "soloSet", ...s.solos, elsewhere: s.away });	/* the solo a file has just brought stays */ } }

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
				if (s.tell && s.tell.id === id) { if (m.ok) m.note = (m.note || "Song loaded") + s.tell.text; s.tell = null; }
				if (s.alone && s.alone.id === id) { if (m.ok && /^Chain(ed| next)/.test(m.note)) m.note = s.alone.note; if (m.type === "result") s.alone = null; }
				if (r) { s.waits.delete(id); r(m); }
				return m.type === "ask" || !(id > OWN);
			}
			case "machine": {
				const d = s.machine = m.doc;
				const was = s.up; s.up = d.lifecycle === "ready" && !!d.input; mutes(); if (s.up && !was) solos(s);
				s.pat = d.pattern && d.pattern.current != null ? d.pattern.current : 0; s.kit = d.kit && d.kit.current != null ? d.kit.current : 0;
				s.undo = d.history ? d.history.undoCount : 0; s.redo = d.history ? d.history.redoCount : 0;
				s.take = d.history?.take ?? null;	/* a take being recorded: Undo stays inside it */
				while (marks.length && s.undo < marks[marks.length - 1][s.i]) marks.pop();	/* taken back: the next step there is another one */
				s.edited = !!d.kit && d.kit.working === "edited"; s.song = !!(s.i ? d.song && d.song.songMode : d.songMode);
				if (d.tempo && s.i === 1) tempo(s, d.tempo);
				m.doc = shown(s);
				break;
			}
			case "solo": s.solo = m.tracks || []; s.solos = { tracks: s.solo, mutes: m.mutes || [] }; setTimeout(() => solos(s)); break;	/* a project's, after the page has it */
			case "reset": s.docs = blank(); s.up = false; break;
			case "doc": storeDoc(s.docs, m); if (m.kind === "global" && m.doc && m.doc.tempo && s.i === 0) tempo(s, m.doc.tempo); break;
			case "telemetry": {
				const now = performance.now(), same = s.playing === !!m.playing;
				s.playing = !!m.playing; if (s.playing && chained(s)) s.ran = true; s.step = m.playing ? m.step : -1;
				step();
				if (!same && s.playing && s.i === front && s.away && !sync && !sides[1 - s.i].playing) far(s);	/* it plays and nothing is heard */
				if (!same) { clicks(); keys[s.i].classList.toggle("plays", s.playing); tell(); }
				/* the editor behind draws its playhead a few times a second only: the one in front has the time */
				if (s.i === front || !same || now - s.shownAt > QUIET_MS) { s.shownAt = now; return true; }
				return false;
			}
			case "outputLevel": case "cpuLoad": return s.i === front;
			}
			return true;
		});
	}
	/* the Monomachine tells its nudged tempo as its own: that one is no new tempo for both */
	let nudged = null;	/* {pct, end}: held until end */
	function tempo(s, v) {
		v = Math.round(v * 10) / 10;
		if (nudged && s.bpm && performance.now() < nudged.end && Math.abs(v - Math.max(30, Math.min(300, s.bpm * (1 + nudged.pct / 100)))) < .2) return;
		 if (v !== s.bpm) { s.bpm = v; evenLater(); }
	}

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
	const doc = { name: "", handle: null, saved: "", auto: "", unkept: "", whys: {}, say: "", n: 0, tell: () => { for (const s of sides) if (s) s.api.tellFiles(); } };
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
			sides[i] = { i, api, waits: new Map(), docs: blank(), machine: null, up: false, playing: false, step: -1, pat: 0, next: null, kit: 0, edited: false, song: false, bpm: 0, asked: 0, shownAt: 0, undo: 0, redo: 0, row: null, solo: [], solos: { tracks: [], mutes: [] }, away: false };
			api.beat.partner = partner(i);
			api.synced(sync); api.shown(front === i);
		},
		countIn: true,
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
			f.title = TABS[i]; f.allow = "autoplay; midi; microphone *";
			f.id = "editor-" + i; f.dataset.zooms = "1"; f.setAttribute("role", "tabpanel"); f.setAttribute("aria-labelledby", keys[i].id);
			f.srcdoc = html;
			f.addEventListener("load", () => { if (!i) dress(f); plate(f, i); keyboard(f, i); if (i === front) toFront(); });
			frames.push(f); document.body.appendChild(f);
		});
		show(front, false);
	}
	return { side, open, get state() { return { front, sync, bpm, audio: ctx && ctx.state, sides: sides.map(s => s && { up: s.up, playing: s.playing, bpm: s.bpm, pat: s.pat, step: s.step, next: s.next, song: s.song, ticks: s.ticks }) }; }, setSync, show, rows: n => sides.map(s => list(s, n)) };
})();
Pair.open();
