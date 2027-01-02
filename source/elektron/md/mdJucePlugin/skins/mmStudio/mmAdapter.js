"use strict";
/* Monomachine Editor: the plug-in's host for the approved mockup (P6).
   The mockup (mmMockup.js, generated as it is from skins/mmStudio/src) is the UI. It hands
   everything the machine does to its host, window.MMHost, which this file defines before the
   mockup loads: transport, patterns, the kit library, undo, tempo, mutes, the keyboard, the
   Control workspace's modulators and the AUDIO / MIDI panel. Nothing of the mockup is replaced.
   Its view is used through window.MMView only: values to read, show(view) for the documents,
   named setters for the rest, and disable(capability, reason); never its state and never its
   markup (no DOM here: sync-mmstudio-skin.py checks that).
   - The plug-in publishes the core's documents (observed, or pending while an edit is on its
     way), keyed by the contract's kinds: pattern, kit (the stored slots), workingKit (the kit
     that plays), song, global; and the machine document, which says which slots are current.
     They are kept in one store (deskDocs.js) and shown as one derived view (mmView.js, through
     MmConvert: the pure page <-> contract translation, its enumerations from the catalogue),
     DESIGN-UNIFY.md phase 1.
   - An edit is sent at its gesture as an intent the core applies to its own documents (DESIGN-UNIFY.md 4.1:
     every gesture, host.intent; the library's slot ops, host.library): {op, args, g}, one vocabulary with the
     Machinedrum Editor (mmDeskEdit.cpp), so a step the machine recorded meanwhile is never overwritten. What
     it shows at once are the view writes MmView.writes makes of it (Overlay, owned by its id until answered;
     a paste from the page's own copy of the core's clipboard); the mutes, POLY and the tempo likewise. A drag's
     sends are keyed per what it moves, so its latest value wins. The gesture id g makes a gesture one undo
     step; undo and redo are the core's (C++). The page never builds a document: a whole document ("set") is
     the intent of an import, which is the plug-in's.
   - The plug-in asks before a command would lose something (the "ask" message); the page shows
     its words and sends the command again with force. The page asks nothing itself.
   - The Control workspace's LFO and Random sources run in the plug-in ("modSet", the "mod"
     message brings their values); they are never kit edits.
   - What the engine cannot do is disabled with the reason, from machine.capabilities. */
(() => {
	const V = () => window.MMView;			// the mockup's view: after it ran
	const C = () => MmConvert;
	const send = (msg, opt) => Bridge.send(msg, opt);
	/* I-018: the CPU meter's details ask for the editor menu too (its speed-up entries) */
	if (typeof CpuMeter !== "undefined") CpuMeter.connect(c => send(c));
	/* I-021: the LCD's volume sends outputGain */
	if (typeof DeskVolume !== "undefined") DeskVolume.connect((c, o) => send(c, o));
	const log = t => Bridge.log(t);
	/* documents are JSON values: equal when their members are */
	function sameValue(a, b) {
		if (a === b) return true;
		if (!a || !b || typeof a !== "object" || typeof b !== "object" || Array.isArray(a) !== Array.isArray(b)) return false;
		const ka = Object.keys(a), kb = Object.keys(b);
		return ka.length === kb.length && ka.every(k => sameValue(a[k], b[k]));
	}
	const copy = o => o == null ? o : structuredClone(o);
	// The Monomachine's synth tracks (the mute command's t) and its pattern and kit slots: the
	// catalogue's counts once it has come (the defaults only until then).
	let SYNTH_TRACKS = 6;
	/* the synth tracks' numbers: 0-5, and 12-21 (T7-T16) where the engine plays sixteen, our own */
	const isSynth = t => t < SYNTH_TRACKS || t >= 12;
	const synthTracks = () => [...Array(SYNTH_TRACKS).keys(), ...(MmView.sixteen(machine) ? [12, 13, 14, 15, 16, 17, 18, 19, 20, 21] : [])];
	let SLOTS = 128;
	let readAt = 0;	// since when the background read runs (renderPst)

	/* ---------------- what the core shows (DESIGN-UNIFY.md 4.3, 4.4) ---------------- */
	/* The documents as the plug-in published them: one store (deskDocs.js), never written by a gesture, with
	   the machine document. Over the view derived from them (mmView.js), until their commands are answered: the
	   page's optimistic values (Overlay: each intent's writes, the mutes, POLY, the tempo). MMView.show is the
	   one writer of the mockup's document members:  V = Overlay.over(MmView.derive(DOCS, ui)).
	   An answer comes after the documents its command changed, so when it comes the entries go and the
	   documents carry the edit, or, refused, show what the machine has. No clock, no gating. */
	const KINDS = [{ kind: "pattern", at: "patterns" }, { kind: "kit", at: "kits" }, { kind: "song", at: "songs" },
		{ kind: "global", at: "globals" }, { kind: "workingKit", working: "workingKit" }];
	const STORE = docStore(KINDS);
	const AT = { pattern: "patterns", kit: "kits", song: "songs", global: "globals" };
	const noDocs = () => ({ patterns: {}, kits: {}, songs: {}, globals: {}, workingKit: null, sources: {}, machine: null });
	let DOCS = noDocs();
	let machine = null, catalogue = null, learn = null;	// machine: DOCS.machine, the machine document
	const docs = () => DOCS;
	/* the current slot of a kind (mmView.js's rule; here too: the mockup's first render asks before mmView.js is there) */
	function slotIn(d, kind) {
		const c = d && d[kind] ? d[kind].current : null;
		return c != null ? c : kind === "song" || kind === "global" ? (d ? 0 : null) : null;
	}
	/* the pattern shown and edited: the one that plays, or its Duplicate that waits for the pattern's end (deskBeat.js) */
	const cur = kind => { const s = slotIn(machine, kind); return kind === "pattern" && s != null && typeof Beat !== "undefined" ? Beat.at(s) : s; };
	const kitNow = () => { const d = docs(), k = cur("kit"); return k == null ? null : d.workingKit && d.workingKit.slot === k ? d.workingKit.doc : d.kits[k] || null; };
	const globalNow = () => docs().globals[cur("global")];
	/* the song the Song workspace edits (MM-P4): any of the 24; null = the machine's current one */
	let songEdit = null;
	/* B-210: a LOAD SONG the machine has not shown yet {slot, until}: its toast waits for the machine document */
	let songLoad = null;
	const SONG_LOAD_MS = 3000;
	function songLoaded() {
		if (!songLoad) return;
		const name = n => `S${String(n + 1).padStart(2, "0")}`;
		if (cur("song") === songLoad.slot) V().toast(`${name(songLoad.slot)} is the machine's song now.`);
		else if (Date.now() >= songLoad.until)
			V().toast(`The machine kept ${cur("song") == null ? "its song" : name(cur("song"))}: it did not load ${name(songLoad.slot)}. `
				+ "It loads a song only while stopped (paused is not stopped): press STOP, then load it again.");
		else return;
		songLoad = null;
	}
	const songSlot = () => songEdit ?? cur("song");
	/* B-030: the plug-in's "host" message (a DAW's tempo); the plug-in's, so it stays when the engine changes */
	let hostTempo = null, link = null;	/* link: Ableton Link's message (the standalone app) */
	let autoReceive = true;	/* I-070 (on by default, deskSetup.h g_autoReceiveDefault; the plug-in says the project's value): a dump from the DAW's MIDI goes through SYSEX RECV by itself (the plug-in keeps it with the project) */
	let follow = false;	/* I-003: the selected track follows the last track a MIDI controller played (the plug-in keeps it with the project) */
	let memory = { keep: true, available: false, saved: false, note: "" };	/* I-024: the plug-in's machineMemory */
	const view = () => { const v = MmView.derive(docs(), { pat: cur("pattern"), songEdit, host: hostTempo, link }); return Overlay.over(Overlay.size() ? MmView.own(v) : v); };
	/* the view shows the machine: the catalogue (MmConvert's enumerations), the current pattern and the kit that plays */
	const ready = () => !!catalogue && !!(docs().patterns[cur("pattern")] && kitNow());
	const last = { record: null, stepAt: -1, ready: false, readyLabel: "", caps: null, modSent: null, note: { g: 0, text: "" }, songRow: -1, songSteps: -1, hostRefused: "" };
	let gesture = Bridge.gesture();
	let modInFlight = 0;	// the id of a modSet command not answered yet
	let clip = null;	// the page's copy of what the core's clipboard holds (MmView.copied): a paste shows at once
	let audioDocument = null, audioError = "";
	let menuAt = { x: 24, y: 24 };	/* I-008: where the editor's menu was asked for (its editorMenu answer opens there) */
	let lcdBits = null, lcdShown = null;	// the firmware's last LCD picture, and the one the view shows
	let noRomShown = false;
	let libDirty = false;	// a library slot changed: drawn when no gesture holds the page
	let unsent = false;	// a gesture's edit could not go out (the view did not show the machine yet)
	const readyHooks = [];

	/* the view, shown; all: every member written again (a reset, an edit the machine did not take) */
	let shownPat = null;
	function refresh(all) {
		if (!window.MMView || !catalogue) return;
		V().show(view(), all);
		const p = cur("pattern");	/* the pattern just left is a stored slot again: the library and the shelf get it as it is now */
		if (p !== shownPat) { const left = shownPat; shownPat = p; if (left != null) setSlotPattern(left); }
		if (typeof Beat !== "undefined") Beat.follow();
		if (libDirty && !V().busy()) { libDirty = false; V().drawLib(); }
		showEngine();
	}
	/* a command's answer: its entries leave; a refused one shows the documents again */
	const early = new Set();	/* a host may answer at once, inside send: then there is nothing left to expect */
	function answered(r) {
		early.add(r.id); if (early.size > 200) early.delete(early.values().next().value);
		const had = Overlay.answered(r.id);
		refresh(!r.ok && had);
	}

	/* ---------------- the machine's documents -> the library's other slots ---------------- */
	/* a kit as the page shows it, for a stored pattern's locks (the kit that plays: its working kit) */
	const kitPageOf = k => { const d = MmView.kitDocOf(docs(), k); return d ? C().kitToPage(d, globalNow(), MmView.sixteen(machine)) : null; };

	/* a stored slot the library shows (the current pattern is the view's: MMView.show) */
	function setSlotPattern(p, kitPage) {	// kitPage: the pattern's kit as the page shows it, when the caller has it
		const d = docs().patterns[p];
		if (!d || p === cur("pattern") || !catalogue) return;
		V().setPatternSlot(p, { data: C().patternToPage(d, kitPage || kitPageOf(d.kit), MmView.sixteen(machine)), kit: d.kit, has: C().hasTrigs(d), len: d.length });
		libDirty = true;
	}
	function setSlotKit(k) {
		const d = docs().kits[k];
		if (!d || !catalogue) return;
		V().setKitSlot(k, { name: C().kitName(d), empty: C().kitEmpty(d), data: C().kitToPage(d, globalNow(), MmView.sixteen(machine)) });
		libDirty = true;
	}

	/* the library slots not read yet */
	function markReading() {
		for (const kind of ["pattern", "kit"]) V().setReading(kind, [...Array(SLOTS).keys()].filter(s => !DOCS[AT[kind]][s]));
	}
	/* the stored slots the view shows once the catalogue is there */
	function showSlots() {
		Object.keys(DOCS.kits).forEach(k => setSlotKit(+k));
		Object.keys(DOCS.patterns).forEach(p => setSlotPattern(+p));
	}
	function onDoc(m) {
		const { kind } = m;
		const first = AT[kind] && !DOCS[AT[kind]][m.slot];
		const slot = storeDoc(DOCS, m, STORE);
		if (slot == null) return;
		if (kind === "pattern") setSlotPattern(slot);
		else if (kind === "kit") setSlotKit(slot);
		/* the patterns that play this kit read their locks' machines from it */
		if (kind === "kit" || kind === "workingKit") {
			const kitPage = catalogue ? kitPageOf(slot) : null;	// once for all of them
			Object.entries(DOCS.patterns).forEach(([p, d]) => { if (d.kit === slot) setSlotPattern(+p, kitPage); });
		}
		if (first && (kind === "pattern" || kind === "kit")) markReading();
		refresh();
	}

	function onMachine(d) {
		const prev = machine;
		DOCS.machine = machine = d;
		const old = slotIn(prev, "pattern");
		if (old != null && old !== cur("pattern")) setSlotPattern(old);	// the pattern that played goes back to the library
		if (MmView.sixteen(prev) !== MmView.sixteen(d)) showSlots();	// six tracks or sixteen: the stored slots again
		if (slotIn(prev, "song") !== cur("song") && songEdit === cur("song")) songEdit = null;
		songLoaded();
		if ((d.pattern?.queued ?? null) !== (prev?.pattern?.queued ?? null)) libDirty = true;
		/* whether the machine takes input (as the MD page gates: machine.input, not a lifecycle
		   guess) -- playing is telemetry's only, never the machine document's (P6) */
		V().setInput(!!d.input);
		/* not ready -> ready: a fresh mod message follows, an earlier modSet's id is moot (as the MD page) */
		if (d.input && !prev?.input) modInFlight = 0;
		host.renderPst();
		V().setEngines(d.engines || [], d.capabilities?.engine);
		markCapabilities(d.capabilities);
		refresh();
		V().setExtras(d.capabilities || null);
		/* live recording: the step the value sent locks (desk.recLock {track, param = page x 8 + value, step}) */
		const rl = d.desk?.recLock, rk = rl ? rl.track + ":" + rl.param + ":" + rl.step : "";
		if (rk !== last.recLock) { last.recLock = rk; V().setRecLock(rl ? { t: rl.track, pid: PAGES[rl.param >> 3] + "." + (rl.param & 7), s: rl.step } : null); }
		showEngine();
		V().renderTop();
	}
	/* what the engine cannot do: every capability the view has controls for is disabled, with the
	   reason, unless machine.capabilities.can says it can (a name it does not publish: not allowed) */
	function markCapabilities(caps) {
		if (!caps || sameValue(caps, last.caps)) return;
		last.caps = caps;
		const can = caps.can || {}, why = caps.reasons || {};
		for (const cap of V().gated()) V().disable(cap, can[cap] === true ? "" : why[cap] || "Not available with this engine.");
	}

	/* the plug-in's engine changed (HW MIDI or the emulator): its documents start over */
	function onReset() {
		V().mixMetersAgain();
		DOCS = noDocs();
		machine = null;
		songEdit = null;
		songLoad = null;
		clip = null;
		Overlay.clear();
		last.record = null;
		last.ready = false;
		lcdBits = null;
		/* a modSet on its way to the old engine is never answered (as the MD page) */
		modInFlight = 0;
		/* the old engine's pattern, kit and song leave the screen: the new engine's come as documents. The Control
		   workspace stays (no mod message follows a machine restart): only the machine's state goes */
		if (window.MMView) { V().setInput(false); V().startEmpty(true); V().show(null, true); if (!V().busy()) V().render(); }
		markReading();
		showEngine();
	}

	/* ---------------- the view -> the core: at the gesture ---------------- */
	/* the view shows the machine and the machine takes input: an edit can go out */
	const canSend = () => ready() && V().engReady();
	/* a result's note, once a gesture */
	function note(t, g) {
		if (!t || (last.note.g === g && last.note.text === t)) return;
		last.note = { g, text: t };
		V().toast(t);
	}
	/* a command whose value the view shows at once (the mutes, POLY, the tempo): [path, value] writes owned by its id */
	function expect(id, writes, doc) { if (!early.has(id)) Overlay.add(id, writes, doc); }

	/* ---------------- edit intents (DESIGN-UNIFY.md 4.1) ---------------- */
	/* a drag's latest value replaces its waiting one (per what it moves); a click is its own command */
	const fields = c => Object.keys(c).filter(k => !["op", "p", "k", "s", "g", "id"].includes(k)).sort();
	const KEYED = { level: c => c.t, param: c => [c.t, c.page, c.i], lock: c => [c.t, c.page, c.i, c.s], step: c => [c.t, c.s],
		arp: c => [c.t, c.field, c.i], transpose: c => [c.t, c.v != null, c.scale != null, c.key != null], length: () => 0, swing: () => 0,
		speed: () => 0, routing: () => 0, midiTrack: c => [c.t, c.ch != null], steps: c => [c.from, c.to, c.rows.map(r => r.t)],
		params: () => 0, assign: c => [c.t, c.src, c.row, fields(c)], multiEnv: c => c.i, multiTrig: fields, kitName: () => 0,
		multiMap: c => [c.i, fields(c)], rowSet: c => c.i };
	/* the documents an intent's values come from (MmView.toFw): the pattern and the kit that play, the song edited */
	const fwDocs = () => ({ pattern: docs().patterns[cur("pattern")], kit: kitNow(), song: docs().songs[songSlot()] });
	/* an edit intent of a gesture: sent with the gesture's id, shown at once (MmView.writes, Overlay) until its
	   answer, which comes after the documents it changed; refused: the view shows the documents again. The op
	   names its document (MmView.kindOf): the kit that plays gets k, a song row op s (the song the Song workspace
	   edits), a pattern op p, a track's parts (COPY / PASTE / CLEAR what) both; the global's and the library's ops name their own. */
	function intent(op, args, done) {
		if (!canSend()) { unsent = true; if (done) done(false); return; }
		const g = gesture, v = view(), kind = MmView.kindOf(op), c = MmView.toFw(Object.assign({ op }, structuredClone(args)), v, fwDocs());
		if (kind === "kit") c.k = cur("kit");
		else if (kind === "song") c.s = songSlot();
		else if (kind === "pattern") c.p = cur("pattern");
		else if (kind === "track") { c.p = cur("pattern"); c.k = cur("kit"); }
		c.g = g;
		const key = KEYED[op] ? op + ":" + JSON.stringify(KEYED[op](c)) : null;
		const id = send(c, { key, onResult: r => {
			answered(r);
			if (!r.ok) { V().toast(r.errors[0] || "The machine did not take it."); log(op + ": " + r.errors.join("; ")); }
			else note(r.note, g);
			if (done) done(!!r.ok);
		} });
		clip = MmView.copied(v, c) || clip;
		expect(id, MmView.writes(v, c, clip), docOf(op, c));
		refresh();
	}

	/* ---------------- the Control workspace's modulators: run by the plug-in ---------------- */
	/* the page's setup as the plug-in has it: a MIDI track target is not modulated there */
	function sendMods(setup) {
		const doc = C().modToFw(setup);
		if (setup.links.some(l => !isSynth(l.t)) && !sameValue(doc, last.modSent)) V().toast("Targets on MIDI tracks cannot be moved by the modulators.");
		last.modSent = doc;
		modInFlight = send({ op: "modSet", doc }, { key: "modSet", onResult: r => {
			if (r.id === modInFlight) modInFlight = 0;
			if (!r.ok) V().toast(r.errors[0] || "The modulators were not accepted.");
		} });
	}
	/* B-123: the solo and, while one holds, the mutes the person set are kept with the project by the plug-in ("soloSet");
	   it says them again ({type: "solo"}) when a project is opened, after a reset and when the window is made */
	function sendSolo(state) {
		const doc = JSON.stringify({ tracks: state.solo, mutes: state.mutes });
		if (doc === last.solo) return;
		last.solo = doc;
		send({ op: "soloSet", tracks: state.solo, mutes: state.mutes });
	}
	let soloWaits = null;
	function onSolo(m) {
		last.solo = JSON.stringify({ tracks: m.tracks || [], mutes: m.mutes || [] });
		/* our engine's T7-T16 have no rows yet when the window has just opened: the solo waits for them */
		soloWaits = MmView.sixteen(machine) && !V().more() ? m : null;
		if (soloWaits) { setTimeout(() => { if (soloWaits === m) onSolo(m); }, 100); return; }
		V().setSolo(m.tracks || [], m.mutes || [], m.byEngine === true);
		if (V().engReady()) window.MMHost.mutes();
	}
	/* {type:"mod", doc, values, ccPerSecond, ccLimit, runs}: the setup as taken and its sources' values */
	function onMod(m) {
		const setup = V().ctlSetup();
		/* the plug-in's setup is the one that runs (a project it restored, say); the page's MIDI track
		   targets, which it does not take, stay on the page */
		if (!modInFlight && m.doc && !sameValue(C().modToFw(setup), m.doc)) {
			const page = C().modToPage(m.doc), ids = new Set(page.sources.map(x => x.id));
			if (page.links.length < m.doc.links.length) log(`modulators: ${m.doc.links.length - page.links.length} link(s) from no source left out`);
			page.links.push(...setup.links.filter(l => !isSynth(l.t) && ids.has(l.src)));
			V().setCtlSetup(page);
		}
		const values = {};
		(m.doc?.sources || []).forEach((x, i) => { if (m.values?.[i] != null) values[x.id] = m.values[i]; });
		V().setModulation({ values, ccPerSecond: m.ccPerSecond || 0 });
	}

	/* ---------------- the engine, its capabilities and the firmware's LCD ---------------- */
	/* the firmware's LCD (128 x 64, one bit a pixel, rows of 16 bytes, base64: one encoding for both
	   editors) shows while the machine takes no input yet or the view is still reading it */
	function showLcd() {
		if (!window.MMView) return;
		const want = lcdBits && (!machine || !machine.input || !ready()) ? lcdBits : null;
		if (want === lcdShown) return;
		lcdShown = want;
		V().setLcd(want);
	}
	/* machine.lifecycle -> the mockup's engine states */
	const LIFE = { missing: "norom", unsupported: "unsupported", loading: "loading", booting: "boot", animating: "boot", ready: "ready",
		hwConnecting: "hwwait", hwLost: "hwnone" };
	function showEngine() {
		if (!window.MMView) return;
		/* the label follows the one lifecycle value; when ready it is the engine's own (capabilities),
		   and while the library fills in the background it says how far; what a state means is the
		   plug-in's words (machine.lifecycleText) */
		const caps = machine?.capabilities, life = LIFE[machine?.lifecycle || "loading"] || "boot";
		const st = life === "ready" && !ready() ? "sync" : life;
		if (caps) {
			/* the engine's own label only: the background read is in the sync slot (renderPst) */
			const text = caps.label;
			if (text + caps.about !== last.readyLabel) { last.readyLabel = text + caps.about; V().setEngineLabel("ready", [text, "on", caps.about || ""]); }
		}
		if (machine && life !== "ready") V().setEngineTip(st, machine.lifecycleText || "");
		if (V().engineState() !== st) V().setEng(st);
		/* NO ROM and ROM ERROR are the start-up card's first-run states (the view's setEng shows them, P7);
		   a firmware dialog the LOAD ROM menu opened closes as soon as the engine is anything else */
		if (st !== "norom" && noRomShown) { noRomShown = false; V().closeFirmwareDialog(); }
		if (st === "ready" && !last.ready) {
			last.ready = true;
			log("ready: pattern " + cur("pattern") + " kit " + cur("kit"));
			for (const f of readyHooks.splice(0)) try { f(); } catch (e) { log("ready hook: " + e.message); }
		}
		showLcd();
	}

	/* ---------------- the keyboard and the joystick play the machine (MIDI into the plug-in) ---------------- */
	const chan = () => globalNow()?.channels;
	function keyChannel() {
		const c = chan();
		if (!c) return null;
		const ch = V().mode() === "multi" ? c.multiTrig : V().mode() === "map" ? c.multiMap : trackChannel(V().asgT());
		return ch != null && ch >= 0 && ch < 16 ? ch : null;
	}
	/* B-051: a track's own channel by the machine's rule (base + t inside CHANNEL SPAN, up to channel 15), else null */
	const trackChannel = t => { const c = chan(); return c ? MmView.trackChannel({ base: c.base <= 15 ? c.base : null, span: c.span }, t) : null; };
	/* I-002: the channels the machine plays notes on, by the active global: AUTO, each synth track's (base + t inside
	   CHANNEL SPAN), MULTI TRIG, MULTI MAP (a value past 15 is OFF) */
	function playedChannels() {
		const c = chan(), out = new Set(); if (!c) return out;
		for (const ch of [c.auto, c.multiTrig, c.multiMap, ...[0, 1, 2, 3, 4, 5].map(trackChannel)]) if (ch != null && ch >= 0 && ch < 16) out.add(ch);
		return out;
	}
	/* I-003: with FOLLOW PLAYED TRACK on, a note from a MIDI controller (the plug-in's midiIn, never the editor's own
	   keyboard) on a synth track's channel (base + t inside CHANNEL SPAN) selects that track */
	function followPlayed(m) {
		if (!follow || audioDocument?.midiPlays === "track" || machine?.capabilities?.engine === "hw") return;	/* HW MIDI: the port carries the real machine's own MIDI out */
		for (let t = 0; t < 6; t++) if (trackChannel(t) === m.ch) { V().selectTrack(t); return; }
	}
	/* t: one of T7-T16, which have no channel (`ch` null): the message is for that track */
	const midi = (b, key, t) => send(Object.assign({ op: "midi", b }, t != null ? { t } : {}), key ? { key } : {});
	const more = t => t >= 12 ? t : null;
	let selectedTold = null;	/* the track a MIDI keyboard plays, as the plug-in knows it */
	let first = null;	/* the on-screen key that started a recording (First hit starts) */
	let held = null;
	function noteOff() { if (held) { midi([0x80 | held.ch, held.n, 0], undefined, held.t); held = null; } }
	function joySend(x, y, t) {
		const at = t == null ? V().asgT() : t, own = more(at);	/* t: the track a held or random stick leaves (I-061) */
		const ch = own != null ? 0 : trackChannel(at);
		if (ch == null) return;
		const pb = Math.max(0, Math.min(16383, Math.round(8192 + x * 8191)));
		midi([0xe0 | ch, pb & 0x7f, pb >> 7], "joyx", own);
		midi([0xb0 | ch, 1, Math.round(Math.max(0, y) * 127)], "joyu", own);
		midi([0xb0 | ch, 2, Math.round(Math.max(0, -y) * 127)], "joyd", own);
	}

	/* ---------------- LEARN: the plug-in's MIDI learn (persistent, per plug-in) ---------------- */
	/* a value the plug-in's learn takes: one of the learn document's limits */
	function learnable(lt) {
		if (lt.g != null) { const G = learn && learn.limits && learn.limits.globals; return !!G && G.some(q => q.g === lt.g); }	/* B-169: a value that belongs to no track */
		const L = learn && learn.limits, [pg, i] = lt.pid.split("."), p = PAGES.indexOf(pg);
		return !!L && lt.t < L.tracks && L.params.some(q => q.pg === p && q.i === +i);
	}
	/* a key of the page (play, a mute): the plug-in says which globals are pressed */
	const isKey = lt => lt.g != null && !!learn?.limits?.globals?.find(q => q.g === lt.g)?.action;
	const learnRef = lt => { if (lt.g != null) return { g: lt.g }; const [pg, i] = lt.pid.split("."); return { t: lt.t, pg: PAGES.indexOf(pg), i: +i }; };
	const notLearnable = "MIDI learn cannot map this value (MIDI page values are NRPN on the machine).";
	let leftLogged = "";
	function onLearn(doc) {
		learn = doc;
		V().setMapping(!!doc.enabled);	/* MIDI mapping is off unless the plug-in says so (deskHost.h) */
		/* the page shows the rows, the progress, what a mapping hides and the learned toast; what a project load left out is logged once */
		V().setLearn(doc);
		const left = (doc.left || []).join("\n");
		if (left && left !== leftLogged) (doc.left || []).forEach(l => log("learn: left out when the project loaded: " + l));
		leftLogged = left;
	}

	/* ---------------- what the plug-in asks, and what it refused ---------------- */
	/* B-051: the core's refusal of a mute or note on a track the active global gives no channel (mmDeskDelivery.cpp
	   noChannelReason). One notice, with one key that gives every track its own channel: CHANNEL SPAN 6, and base
	   channel 1 when the base is OFF or leaves fewer than six channels (channel 16 reaches no track) */
	const NO_CHANNEL = /no MIDI channel of its own|MIDI base channel is (OFF|16)/;
	const ownChannels = g => { const c = g?.channels || {}; return Object.assign({ span: 6 }, c.base == null || c.base > 9 ? { base: 0 } : {}); };
	function noChannel(text) {
		const esc = t => String(t).replace(/[&<>"]/g, c => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" })[c]);
		V().ask(`<p>${esc(text)}</p>`, [["Give each track its own channel", "cream", () => {
			send(Object.assign({ op: "globalMidi" }, ownChannels(globalNow())), { onResult: r => V().toast(r.ok
				? "Each track has its own MIDI channel now (GLOBAL › MIDI). Mutes and notes reach it in a few seconds." : r.errors[0]) });
			host.commit();
		}], ["Close", "", () => {}]], "", { key: "noChannel" });
	}
	/* {type:"ask", ask, message, confirm, command, alternatives}: its words and its keys; confirm sends the
	   command again with force; an alternative ("Save and load") sends its first commands, each when the one before
	   was taken, then the same; one refused stops there (its error is said), or the forced command would lose what the first was to keep
	   (as the Machinedrum Editor's onAsk) */
	function onAsk(m) {
		const strip = c => { const o = Object.assign({}, c); delete o.id; delete o.force; return o; };
		const again = () => send(Object.assign(strip(m.command), { force: true }), { onResult: noteOf });
		const through = list => list.length ? send(strip(list[0]), { onResult: r => { if (r.ok) through(list.slice(1)); } }) : again();
		const alts = m.command ? (m.alternatives || []).map(a => [a.label, "cream", () => through(a.first || [])]) : [];
		V().ask(m.message || "The machine asks before it goes on.", m.command ? [...alts, [m.confirm || "Go on", "danger", again], ["Cancel", "", () => {}]] : [["OK", "", () => {}]]);
	}
	/* LOAD ROM with a firmware installed: the start-up card in its installed form (Boot.showInstalled); the ROM
	   folder is the editor's, nothing outside it is touched */
	function onRomInfo(m) {
		if (!m.installed) { host.firstRun(); return; }
		V().bootInstalled({ machine: "Monomachine", os: m.os, name: m.name, size: m.size, inFolder: m.inFolder, folder: m.folder, roms: m.roms, running: m.running });
	}
	function askRemoveRom(m) {
		if (!m.inFolder) { V().toast("This image is outside the editor's ROM folder (" + m.folder + "); remove it there yourself."); return; }
		const esc = t => String(t).replace(/[&<>"]/g, c => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" })[c]);
		const more = (m.roms || []).length > 1, stays = m.running === false;
		V().ask(`Move <b>${esc(m.name)}</b> out of the ROM folder, into its <span class="mono">removed</span> folder? Nothing is deleted. ${stays ? "The native engine plays on." : more ? "The machine restarts on another image in the folder." : "The machine stops and the native engine plays."} Your project stays.`,
			[["Remove", "danger", () => send({ op: "removeRom", name: m.name }, { onResult: r => { if (!r.ok) V().toast(r.errors[0]); } })], ["Cancel", "", () => {}]]);
	}
	/* what the plug-in has to say to the user (a question, a warning): its modal, never a native alert. The plug-in
	   waits for the answer, so a notice goes before the page's own questions, is never replaced by one, and is
	   always answered: closed any other way, by its last key (Dlg, skins/shared/deskModal.js; as the MD page) */
	function onNotice(m) {
		/* the answer: noticeAnswer (skins/shared/deskModal.js, in mmMockup.js); a refusal is only logged */
		const sendAnswer = i => send(noticeAnswer(m, i), { onResult: noticeRefused });
		/* "modal": false (the update banner, DESIGN-updates.md): a strip, not the dialog; the page plays on under it */
		if (m.modal === false) { Banner.show(m, sendAnswer); return; }
		const names = m.buttons && m.buttons.length ? m.buttons : ["OK"], item = { notice: true };
		const answer = i => { if (item.done) return; item.done = true; sendAnswer(i); };
		item.cancel = () => answer(names.length - 1);
		const esc = t => String(t).replace(/[&<>"]/g, c => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" })[c]);
		V().ask(`<b>${esc(m.title)}</b><br>${esc(m.text).replace(/\n/g, "<br>")}`,
			names.map((t, i) => [esc(t), i === 0 && names.length > 1 ? "cream" : "", () => answer(i)]), "", item);
	}
	function onError(m) { log("error: " + m.message); V().toast(m.message); }
	const noteOf = r => { if (r.ok && r.note) V().toast(r.note); };

	/* ================= the host: what the mockup hands to the machine ================= */
	const host = window.MMHost = {
		ownsClock: true,	// the firmware is the sequencer: no local clock
		engineLabels: { sync: ["READING MACHINE", "blink"], unsupported: ["NOT OS 1.32B", "off"] },
		notes: {
			ccSource: "On-screen knob: it drives its targets through the editor. Your controller's knobs reach the machine through LEARN (MIDI learn).",
			appSource: "Runs on the machine's own steps and sends CCs, at most 300 a second, also with the editor closed. A lock wins on its step. Targets on MIDI tracks are not moved."
		},
		/* the mockup calls it at the end of its script: its markup and view are there, MmConvert not
		   yet (mmConvert.js loads after the mockup: it reads the mockup's tables). init() says ready,
		   and the plug-in answers with the catalogue at once: a catalogue that came before MmConvert
		   was lost (useCatalogue threw), so every document showed the enumerations as raw firmware
		   values (LFO PAGE 15 for SYN) and Kit threw on such a track. The page speaks only once
		   MmConvert is there. */
		start() { const go = () => typeof MmConvert === "undefined" || typeof MmView === "undefined" ? setTimeout(go, 0) : init(); go(); },
		/* the gesture ended: the next edit is a new undo step; the drawing it held comes now, and an edit that
		   could not go out is undone on the screen (the view shows the documents again) */
		commit() {
			gesture = Bridge.gesture();
			refresh(unsent);
			unsent = false;
		},
		/* a gesture's edit intent (op and arguments in the contract's vocabulary; knob and lock values and song rows
		   in the page's units), DESIGN-UNIFY.md 4.1 */
		intent(op, args) { intent(op, args); },
		/* the library's slot ops (kitCopy ... patClear, kitRename): intents too; what they would lose the machine
		   asks first (the "ask" message), and the result brings the slots */
		library(op, args, done) { intent(op, args, done); },
		undo() { send({ op: "undo" }, { onResult: r => r.ok ? V().toast(UndoWords.note(r) || "Undo") : V().toast(r.errors[0]) }); },
		redo() { send({ op: "redo" }, { onResult: r => r.ok ? V().toast(UndoWords.note(r) || "Redo") : V().toast(r.errors[0]) }); },
		/* New beat and Duplicate (deskBeat.js): the pattern that plays, whether a slot's documents are on their way, and the view again */
		playing() { return slotIn(machine, "pattern"); },
		settled(kind, slot) { return docs().sources[kind + ":" + slot] !== "pending"; },
		hear(pitch, on) { send(on ? { op: "noteOn", t: 0, vel: 102, pitch } : { op: "noteOff", t: 0, pitch }); },
		starters() { return catalogue?.starters || []; },
		sounds() { return catalogue?.sounds || []; },
		waves() { return catalogue?.waves || null; },
		/* the plug-in's file of the person's sounds; the browser version has none (localStorage keeps them there) */
		keepSounds(all) {
			if (window.MDMM_WEB) return false;
			send(Object.assign({ op: "sounds" }, all || {}), { onResult: r => { if (!r.ok && all) V().toast(r.errors[0]); } });
			return true;
		},
		selected(t) {
			if (window.MDMM_WEB || t === selectedTold || audioDocument?.midiPlays == null) return;
			selectedTold = t;
			send({ op: "keysTrack", t }, { key: "keysTrack" });
		},
		soundValues(t) { return MmConvert.partOf(kitNow() || {}, t)?.tracks?.[MmConvert.placeIn(t)]?.pages.slice(0, 7).flat(); },
		working() { return docs().workingKit?.doc; },
		kitMark() { return JSON.stringify(docs().workingKit?.doc); },
		redraw() { refresh(); },
		history() { const h = machine?.history; return { undo: h?.undoCount || 0, redo: h?.redoCount || 0, take: h?.take ?? null }; },
		togglePlay() { if (V().engReady()) send({ op: V().playing() ? "stop" : "play" }); },
		/* wave 2: pause, resume, stop, panic, playFrom {i}, nudge {pct}; what the machine says comes as a toast (a question,
		   TRANSPORT ACCEPT, is the "ask" message) */
		transport(op, args, done) {
			if (!V().engReady()) { if (done) done(false); return; }
			send(Object.assign({ op }, args || {}), { onResult: r => { if (!r.ok) V().toast(r.errors[0]); else if (r.note && op !== "nudge") V().toast(r.note); if (done) done(!!r.ok); } });
		},
		selectPattern(p, nowFlag) { send({ op: "select", p, now: !!nowFlag }, { onResult: noteOf }); },
		/* the kit keys: plain commands; the plug-in asks when something would be lost */
		kit(op, k) {
			if (op === "save") send({ op: "saveKit" }, { onResult: noteOf });
			else if (op === "reload") send({ op: "loadKit" }, { onResult: noteOf });
			else if (op === "load") send({ op: "loadKit", k }, { onResult: noteOf });
			else if (op === "saveAs") send({ op: "saveKit", k }, { onResult: noteOf });
			else if (op === "undo") send({ op: "loadUndoKit" }, { onResult: noteOf });
		},
		/* the machine's tempo: shown at once (Overlay); the machine document says it from when the core took it
		   until its memory does (deskCore::FieldExpectation) */
		tempo(bpm) {
			expect(send({ op: "tempo", bpm }, { key: "tempo", onResult: answered }), [[["bpm"], bpm]]);
		},
		mutes(state) {
			if (state) sendSolo(state);
			/* mutes and solos: the synth tracks' mute parameters (CC 3); the MIDI tracks' MUTE window (MM-P4),
			   where the engine can reach it (machine.capabilities). A track is sent when the page's differs from the
			   machine's (the view's: memory, or what the core expects; not known: sent) */
			const machineMutes = view().mutes || [];
			for (const i of synthTracks()) {
				const off = V().mutedFor(i);
				if (off !== machineMutes[i]) expect(send({ op: "mute", t: i, on: off }, { onResult: answered }), [[["mutes", i], off]]);
			}
			if (machine?.capabilities?.can?.midiMutes === true)
				for (let i = 0; i < 6; i++) {
					const t = SYNTH_TRACKS + i, off = V().mutedFor(t);
					if (off !== machineMutes[t]) expect(send({ op: "muteMidi", t: i, on: off }, { onResult: r => { answered(r); if (!r.ok) V().toast(r.errors[0]); } }), [[["mutes", t], off]]);
				}
			refresh();
		},
		/* POLY is the machine's audio mode (SET STATUS 0x20): entering or leaving it; on track t (0.6 wave 9: POLY plays
		   the machine's track in focus, so the core presses TRACK t first; a new t while in POLY moves it there). The
		   view shows POLY and the focus at once; a refused command (the panel busy) shows the machine's again, which the
		   page then follows, and says why */
		keyMode(mode, t) {
			const poly = mode === "poly", on = poly && t != null && t >= 0 && isSynth(t) ? t : null;
			if (poly === view().poly && (!poly || on == null || on === view().focus)) return;
			const writes = [[["poly"], poly]];
			if (on != null) writes.push([["focus"], on]);
			expect(send(Object.assign({ op: "poly", on: poly }, on != null ? { t: on } : {}), { onResult: r => { answered(r); if (r.ok) noteOf(r); else V().toast(r.errors[0] || "POLY did not change."); } }), writes);
			refresh();
		},
		/* the RECORD key and Alt+Space: LIVE RECORDING, also when stopped (the machine starts playing), as on the
		   Machinedrum; "grid" (the ▶ menu): GRID RECORDING; while one runs: off */
		record(live) {
			if (!V().engReady()) return;
			const mode = last.record && last.record !== "off" ? "off" : live === "grid" ? "grid" : "live";
			send({ op: "record", mode }, { onResult: r => V().toast(!r.ok ? r.errors[0] : mode === "off" ? "Recording off."
				: mode === "live" ? "LIVE RECORDING"
				: "GRID RECORDING on the machine: its TRIG keys write steps; the editor reads them back.") });
		},
		/* MM-P8: the machine's pattern chain (the Song palette's CHAIN), and its end */
		chain(patterns) {
			send({ op: "chain", patterns }, { onResult: r => { if (!r.ok) V().toast(r.errors[0] || "The machine did not take the chain."); else noteOf(r); } });
		},
		/* 0.3.5: the Song page's PATTERN | SONG switch; the view shows the status the machine reports (song.songMode) */
		seqMode(song) {
			send({ op: "seqMode", song }, { onResult: r => { if (!r.ok) V().toast(r.errors[0] || "The machine did not change its mode."); } });
		},
		chainClear() {
			send({ op: "chainClear" }, { onResult: r => { if (!r.ok) V().toast(r.errors[0] || "The chain did not end."); else noteOf(r); } });
		},
		loadSong(slot) {
			songEdit = null;
			/* B-210: the toast says the song is loaded only once the machine's status shows it (the core asks for it
			   with LOAD SONG); a machine that kept its song (paused: MIDI Stop is a pause on the Monomachine) is said so */
			send({ op: "loadSong", s: slot }, { onResult: r => {
				if (!r.ok) { V().toast(r.errors[0]); return; }
				songLoad = { slot, until: Date.now() + SONG_LOAD_MS };
				setTimeout(songLoaded, SONG_LOAD_MS + 50);
				songLoaded();
			} });
		},
		/* 0.6: SAVE SONG, the song the machine holds into its slot (the core asks first when the desk's edits are not
		   loaded yet, and offers to load them) */
		saveSong() {
			send({ op: "saveSong" }, { onResult: r => V().toast(r.ok ? r.note || "Saved." : r.errors[0]) });
		},
		/* HW MIDI: what waits for the machine's SYSEX RECV, and the person says it is there */
		waiting() { return machine?.recv?.waiting || 0; },
		sendNow() { send({ op: "hwSend" }, { onResult: r => V().toast(r.ok ? r.note : r.errors[0]) }); },
		playKey(n) {
			const own = ["multi", "map"].includes(V().mode()) ? null : more(V().asgT()), ch = own != null ? 0 : keyChannel();
			if (ch == null) { V().setKeyDown(n, "No MIDI channel for this in the active global: GLOBAL › MIDI (the GLOBAL key)."); return; }
			if (held && held.n === n && held.ch === ch && held.t === own) return;
			noteOff();
			if (DeskClick.armed) { first = { t: V().asgT(), p: n - 48 }; DeskClick.hit(); send({ op: "noteOn", t: first.t, vel: 100, pitch: first.p }); V().setKeyDown(n, `${V().tLabel(first.t)} · ${V().noteName(n)}`); return; }
			midi([0x90 | ch, n, 100], undefined, own);
			held = { ch, n, t: own };
			const what = V().mode() === "multi" ? "MULTI TRIG" : V().mode() === "map" ? "MULTI MAP" : V().tLabel(V().asgT());
			V().setKeyDown(n, `${what} · ${V().noteName(n)}${own != null ? "" : ` · MIDI channel ${ch + 1}`}`);
		},
		keyUp() { noteOff(); if (first) { send({ op: "noteOff", t: first.t, pitch: first.p }); first = null; } },
		/* the home row, the piano roll's and the transpose keyboard's keys: the note intent, as on the MD
		   (noteOn / noteOff, mm-data-contract.md). The core plays synth track t's note on its own MIDI channel
		   (GLOBAL › MIDI › CHANNELS: base + t, while t < span) and says why not when it cannot */
		/* B-051, F3: GLOBAL's slot keys (SET ACTIVE GLOBAL); the machine document says which is active */
		globalSlot(n) { send({ op: "globalSlot", slot: n }, { onResult: r => V().toast(r.ok ? r.note : r.errors[0]) }); },
		noteOn(t, pitch, vel) { send({ op: "noteOn", t, vel, pitch }, { onResult: r => { if (!r.ok) V().toast(r.errors[0]); } }); },
		noteOff(t, pitch) { send({ op: "noteOff", t, pitch }); },
		joy(xy, t) { joySend(xy.x, xy.y, t); },
		learning(on) { if (!on) send({ op: "learnCancel" }); },
		learnTarget(lt) {
			if (!learnable(lt)) { V().toast(notLearnable); V().clearLearnTarget(); return; }
			send(Object.assign({ op: "learnStart" }, learnRef(lt)), { onResult: r => r.ok ? V().toast(isKey(lt) ? "Press a button or a pad on your controller, or 1-8 for a knob row." : "Turn a knob on your controller both ways, or press 1-8 for a knob row.") : (V().clearLearnTarget(), V().toast(r.errors[0])) });
		},
		/* the knob row pressed (1-8) for the value clicked: the row's CC, on any channel; the mapping comes back in the learn document */
		learnBind(lt, cc) {
			if (!learnable(lt)) { V().toast(notLearnable); return; }
			send({ op: "learnCancel" });
			send(Object.assign({ op: "learnAdd", cc }, learnRef(lt)), { onResult: r => { if (!r.ok) V().toast(r.errors[0]); } });
		},
		/* the CC rows' Add target (a: cc, ch (255: any), t, pg, i), Inv and x: the plug-in's mappings */
		learnAdd(a) { send(Object.assign({ op: "learnAdd", cc: a.cc }, a.note ? { note: true } : {}, a.g != null ? { g: a.g } : { t: a.t, pg: a.pg, i: a.i }, a.ch === 255 ? {} : { ch: a.ch }), { onResult: r => { if (!r.ok) V().toast(r.errors[0]); } }); },
		learnInvert(index) { send({ op: "learnInvert", index }, { onResult: r => { if (!r.ok) V().toast(r.errors[0]); } }); },
		learnRemove(index) { send({ op: "learnRemove", index }, { onResult: r => { if (!r.ok) V().toast(r.errors[0]); } }); },
		/* B-205: a knob row dragged on the page: the plug-in's host parameter Knob k+1 follows */
		knobTurn(k, v) { send({ op: "knobTurn", k, v }); },
		/* the Control workspace's LFO and Random sources and their links: the plug-in runs them */
		modulators(setup) { sendMods(setup); },
		engine(kind) {
			/* refused (no ROM, the machine still starts): the menu shows the engine that plays again */
			send({ op: "engine", kind }, { onResult: r => { V().toast(r.ok ? r.note : r.errors[0]); if (!r.ok) V().setEngines(machine?.engines || [], machine?.capabilities?.engine); } });
		},
		/* the start-up card's keys (P7): the window's native file chooser for the firmware (the page never reads
		   it), the ROM folder, and a new look */
		chooseRom() { send({ op: "chooseRom" }); },
		removeRom(info) { askRemoveRom(info); },
		useRom(name) { send({ op: "useRom", name }, { onResult: r => V().toast(r.ok ? r.note : r.errors[0]) }); },
		/* I-024 (doc/modern-ux/DESIGN-machine-memory.md): KEEP MEMORY on or off; "factory": RESET MACHINE…'s Start from
		   factory memory (the question was the panel's, shared/deskSyx.js) */
		/* I-070: AUTO RECEIVE on or off (kept with the project; the plug-in says it with the solo) */
		autoReceive() { send({ op: "autoReceiveSet", on: !autoReceive }, { onResult: r => { if (r.ok) { autoReceive = !autoReceive; V().setAutoReceive(autoReceive, machine?.capabilities?.engine === "hw"); } else V().toast(r.errors[0]); } }); },
		follow() { send({ op: "followSet", on: !follow }, { onResult: r => { if (r.ok) { follow = !follow; V().setFollow(follow); } else V().toast(r.errors[0]); } }); },
		extras(on) { send({ op: "extras", on }, { onResult: r => V().toast(r.ok ? ExtraFx.said(on) : r.errors[0]) }); },
		memory(what) {
			if (what === "keep") send({ op: "memoryKeep", on: !memory.keep }, { onResult: r => { if (!r.ok) V().toast(r.errors[0]); } });
			else send({ op: "memoryFactory" }, { onResult: r => V().toast(r.ok ? r.note : r.errors[0]) });
		},
		/* LOAD ROM in the engine menu: which firmware runs, ADD another, USE one of several or REMOVE it (the reply is the romInfo message) */
		romManage() { if (machine?.lifecycle === "missing") host.firstRun(); else send({ op: "romInfo" }); },
		/* SysEx import and export (P7): the window's file dialogs; the plug-in parses and writes */
		syxChoose() { send({ op: "chooseSyx" }); },
		syxExport(request) { send(Object.assign({ op: "syxExport" }, request || {})); },
		syxStart(kinds, skip, o = {}) {
			send(Object.assign({ op: "syxImport", kinds, skip: skip || [] }, o.placeAt ? { placeAt: o.placeAt } : {}, o.checkOnly ? { checkOnly: true } : {}, o.readBack === false ? { readBack: false } : {}),
				{ onResult: r => { if (!r.ok) V().toast(r.errors[0]); } });
		},
		syxStop() { send({ op: "syxCancel" }); },
		/* 0.6 (wave 6): the open file's preview placed elsewhere, the export panel's facts, Reset machine… (empty) */
		syxPlace(placeAt) { send({ op: "syxPlace", placeAt }, { onResult: r => { if (!r.ok) V().toast(r.errors[0]); } }); },
		syxExportInfo() { send({ op: "syxExportInfo" }); },
		/* 0.9 wave 2: the GLOBAL page's DigiPRO card (mdSyxWaves.h): the list, a Load's file (the window's chooser, its
		   preview is the waveFile message), the changes (asked by the page first), the card's undo, HW MIDI's Send. A
		   refusal comes back as a result and is said. */
		waveList(again) { send(again ? { op: "waveList", again: true } : { op: "waveList" }); },
		waveChoose(w) { send({ op: "chooseWave", wave: w }); },
		waveLoad() { send({ op: "waveLoad" }); },
		waveRename(w, name) { send({ op: "waveRename", wave: w, name }); },
		waveCopy(from, to) { send({ op: "waveCopy", from, to }); },
		waveErase(w) { send(w < 0 ? { op: "waveErase", all: true } : { op: "waveErase", wave: w }); },
		waveUndo() { send({ op: "waveUndo" }); },
		waveSendNow() { send({ op: "waveSendNow" }); },
		machineReset(how) { send({ op: "machineReset", how }, { onResult: r => V().toast(r.ok ? r.note : r.errors[0]) }); },
		revealRom() { send({ op: "revealRomFolder" }); },
		recheck() { send({ op: "recheckFirmware" }, { onResult: r => V().toast(r.ok ? r.note : r.errors[0]) }); },
		firstRun() {
			/* our own engine plays without a ROM: LOAD ROM offers the real machine, and the dialog stays while it plays */
			const own = machine?.lifecycle === "ready" && machine.capabilities?.engine === "own";
			noRomShown = !own;
			log("NO ROM dialog shown (lifecycle " + machine?.lifecycle + ")");
			V().ask(`<div class="lcdbig">${own ? "RUN THE REAL MONOMACHINE" : "MONOMACHINE FIRMWARE NEEDED"}</div>
 <p>${own ? "The native engine is playing. With the firmware from your own machine the editor runs the real Monomachine operating system instead; what you made on the native engine is kept with the project." : "Monomachine Editor runs the real Monomachine operating system. Elektron's firmware cannot come with mdmm, so you add the one from your own machine."}</p>
 <ol class="recvsteps"><li>Dump the <b>OS 1.32B</b> flash image from your Monomachine (<span class="mono">.bin</span>).</li><li>Choose it here: the editor checks it and copies it into its ROM folder.</li><li>The machine starts with it at once. It stays on this computer only.</li></ol>`,
				[["Choose ROM file…", "cream", () => send({ op: "chooseRom" })], ["Show ROM folder", "", () => send({ op: "revealRomFolder" })],
					["Check again", "", () => send({ op: "recheckFirmware" }, { onResult: r => { V().toast(r.ok ? r.note : r.errors[0]); if (!r.ok) { noRomShown = false; showEngine(); } } })], ["Close", "", () => {}]], "first", { key: "firstRun" });
		},
		/* while the firmware starts, the LCD shows the machine's own screen (the lcd messages), not
		   the mockup's example boot screen */
		bootScreen() { showLcd(); },
		/* SYSEX RECV state in the pattern field */
		renderPst() {
			if (!window.MMView) return;	// the mockup's first render, before its view is there
			const r = machine?.recv, caps = machine?.capabilities, manual = caps?.values?.dumps === "manual";
			const on = r && (r.sending > 0 || r.state === "entering" || r.state === "parked");
			const l = machine?.loading, reads = machine?.input && l && l.done < l.total;
			readAt = reads ? readAt || Date.now() : 0;	/* a read of a few seconds is over before anyone needs its count: shown from the fifth second on */
			if (manual && r?.waiting) V().setPst("SEND " + r.waiting, "Edits wait for the Monomachine's SYSEX RECV screen: click for how to send them. " + (caps.reasons?.recvSession || ""), true);
			else if (reads && Date.now() - readAt > 5000) V().setPst(`${l.done}/${l.total}`, "Reading the machine's patterns, kits and songs in the background: edit away, the library fills in.", false, l.done / l.total);
			else if (on) V().setPst(r.sending > 0 ? "RECV " + r.sending : "RECV", "The machine is on GLOBAL › SYSEX RECV and takes the edits (" + r.state + ", " + r.received + " received).", false);
			else if (link?.on) { const s = DeskTransport.linkSlot(); V().setPst(s.text, s.tip, false); }
			/* P7: the machine follows an external clock (in a DAW: the host's, set by the plug-in): CONTROL IN
			   TEMPO SYNC EXT MIDI CLK and TRANSPORT ACCEPT, the global's controlIn */
			else if (globalNow()?.controlIn?.tempoSync === 1 && globalNow()?.controlIn?.transport === 1) V().setPst("Host", "Follows the host's tempo and transport (GLOBAL › CONTROL IN: EXT MIDI CLK, TRANSPORT ACCEPT).", false);
			else V().setPst("", "", false);
		},
		/* the editor's menu (zoom, updates, the log folder, Developer) at the point x, y: the plug-in sends its entries
		   (editorMenu), the page draws them (I-008, DeskMenu.showEditor in shared/deskMenu.js) */
		menu(x, y) { if (x != null) menuAt = { x, y }; send({ op: "openMenu" }); },
		/* the AUDIO / MIDI panel: the plug-in's devices (mdAudioMidiLink.cpp); in a plug-in the
		   document says standalone false, and the engine menu has no entry for it. A change's error is
		   only in its result: the panel shows the last one until the next change. */
		audioDoc() { return audioDocument && Object.assign({}, audioDocument, { error: audioError }); },
		audioSend(c) { send(Object.assign({ op: "audioSet" }, c), { onResult: r => { audioError = r.ok ? "" : r.errors[0] || ""; V().redrawAudio(); } }); },
		audioMeter(on) { send({ op: "audioMeter", on: !!on }); },
		/* I-032: the Mix page's output meters: the page says when it shows Mix; mixLevels messages follow while it does */
		mixMeters(on) { send({ op: "mixMeters", on: !!on }); }
	};

	/* files dropped on the window (shared/deskDrop.js): the page's question and toast, the start-up card asking for a
	   firmware; the Monomachine has no samples */
	Drop.host = { send: c => send(c), ask: (html, btns) => V().ask(html, btns), toast: t => V().toast(t),
		romWanted: () => machine?.lifecycle === "missing" || machine?.lifecycle === "unsupported",
		samples: () => "The Monomachine has no samples.", hint: "Drop a ROM (.bin, .zip) or a SysEx file (.syx)" };

	/* What the page holds, read-only, for whoever looks (a diagnostics build's self-tests register
	   here; the page does not know them): copies of the documents, and a call once the machine is
	   ready. */
	window.MMPage = {
		inspect() {
			return { machine: copy(machine), workingKit: copy(DOCS.workingKit), learn: copy(learn), catalogue: copy(catalogue),
				doc: (kind, slot) => copy(DOCS[AT[kind]]?.[slot]), slots: kind => DOCS[AT[kind]] ? Object.keys(DOCS[AT[kind]]).map(Number).sort((a, b) => a - b) : [] };
		},
		whenReady(f) { if (last.ready) f(); else readyHooks.push(f); }
	};

	/* ---------------- start: after the mockup and MmConvert are there ---------------- */
	function init() {
		const v = V();
		/* start empty, not with the mockup's example */
		v.startEmpty();
		markReading();
		Bridge.onMessage(m => {
			try { onMessage(m); } catch (e) { log("page error in " + m.type + ": " + e.message + " " + (e.stack || "").split("\n")[0]); }
		});
		v.setAudioEntry(false);
		v.setEng("loading");
		send({ op: "audio" });
		window.MMHost.keepSounds();
		Bridge.ready();
	}

	function onCatalogue(doc) {
		catalogue = doc;
		if (doc.tracks) SYNTH_TRACKS = doc.tracks;
		if (doc.slots && doc.slots.pattern) SLOTS = doc.slots.pattern;
		const off = C().useCatalogue(doc);
		if (off.length) log("catalogue: the page's tables differ: " + off.join("; "));
		showSlots();
		refresh(true);
	}
	function onMessage(m) {
		if (m.type === "doc") onDoc(m);
		else if (m.type === "machine") onMachine(m.doc);
		else if (m.type === "telemetry") {
			if (m.playing !== V().playing()) V().setPlaying(m.playing);
			if (V().playing()) V().setStep(m.step);
			else V().setPausedStep(m.step);
			/* MM-P4: the machine's recording mode */
			/* wave 7: STEP RECORDING's cursor (stepAt, the step the next note writes) comes with it */
			const at = m.stepAt ?? -1;
			if ((m.record !== undefined && m.record !== last.record) || at !== last.stepAt) {
				if (m.record !== undefined) last.record = m.record;
				last.stepAt = at; V().setRecord(last.record || "off", at);
			}
			/* 0.3.5: the song row that plays (RAM): the Song page's playhead, without a render */
			const row = m.songRow ?? -1;
			if (row !== last.songRow) { last.songRow = row; V().setSongRow(row); }
			/* MM-271: the song's played steps, the arrangement header's bars and beats */
			const steps = m.songSteps ?? -1;
			if (steps !== last.songSteps) { last.songSteps = steps; V().setSongSteps(steps); }
		}
		else if (m.type === "host") { hostTempo = m; refresh(); }
		else if (m.type === "link") { link = m; DeskTransport.setLink(m, c => send(c, { onResult: r => { if (!r.ok) V().toast(r.errors[0]); } })); refresh(); V().renderTop(); }
		else if (m.type === "audioRun") Boot.audio(m);
		else if (m.type === "cpuLoad") CpuMeter.update(m);
		else if (m.type === "outputLevel") DeskVolume.update(m);
		else if (m.type === "mixLevels") V().mixLevels(m);
		/* I-024: the machine memory for new sessions (the engine menu's KEEP MEMORY, RESET MACHINE…'s Start from factory memory) */
		else if (m.type === "machineMemory") { memory = m; V().setMemory(m); }
		/* 0.6: a note from a MIDI keyboard (the plug-in's midiIn): the Machinedrum's LEARN reads it; the Monomachine's
		   page shows the notes held instead (midiHeld: a state, so a lost note off cannot leave a key lit) */
		else if (m.type === "midiIn") followPlayed(m);
		/* a pad mapped to a track's SELECT (MIDI Learn) */
		else if (m.type === "selectTrack") V().selectTrack(m.t);
		else if (m.type === "follow") { follow = !!m.on; V().setFollow(follow); }
		/* I-070: AUTO RECEIVE as the plug-in keeps it, and a dump from the DAW's MIDI that went to the machine (or did not) */
		else if (m.type === "autoReceive") { autoReceive = !!m.on; V().setAutoReceive(autoReceive, machine?.capabilities?.engine === "hw"); }
		else if (m.type === "hostDump") { log("hostDump: " + m.text); V().toast(m.text); }
		/* I-002, B-062: the notes a MIDI keyboard holds light the Perform keyboard's keys, those on a channel the machine
		   plays (playedChannels) or played on a track itself (t: the browser version) */
		else if (m.type === "midiHeld") { const chs = playedChannels(); V().setMidiHeld((m.notes || []).filter(n => n.t != null || audioDocument?.midiPlays === "track" || chs.has(n.ch)).map(n => n.note)); }
		/* 0.8: the MIDI monitor's counts (midiStats): the AUDIO / MIDI panel's Monitor row (WP4) */
		else if (m.type === "midiStats") V().audioStats(m);
		else if (m.type === "lcd") { lcdBits = Uint8Array.from(atob(m.bits || ""), c => c.charCodeAt(0)); showLcd(); }
		else if (m.type === "mod") onMod(m);
		else if (m.type === "solo") onSolo(m);
		else if (m.type === "catalogue") onCatalogue(m.doc);
		else if (m.type === "reset") onReset();
		else if (m.type === "sounds") V().setSounds(m);
		else if (m.type === "audio") { audioDocument = m.doc; window.MMHost.selected(V().asgT()); V().setAudioEntry(!!(audioDocument && audioDocument.standalone)); V().redrawAudio(); }
		else if (m.type === "audioLevel") V().audioLevel(m.in);
		else if (m.type === "openAudio") V().openAudio();
		else if (m.type === "files" || m.type === "fileMenu") Files.message(m);
		else if (m.type === "learn") onLearn(m.doc);
		else if (m.type === "ask") onAsk(m);
			else if (m.type === "romInstall") { V().bootRom(m); V().toast(m.text); }
			else if (m.type === "romInfo") onRomInfo(m);
			else if (m.type === "notice") onNotice(m);
			else if (m.type === "editorMenu") { if (!CpuMeter.takeMenu(m)) DeskMenu.showEditor(m, menuAt.x, menuAt.y, c => send(c)); }
			else if (m.type === "syxPreview") V().syxPreview(m);
			else if (m.type === "syxProgress") V().syxProgress(m);
			else if (m.type === "syxExport") V().syxExported(m);
			else if (m.type === "syxExportInfo") V().syxExportInfo(m);
			else if (m.type === "waveList") V().setWaves(m);
			else if (m.type === "waveFile") V().setWaveFile(m);
			else if (m.type === "syxReset") V().toast(m.text);
		else if (m.type === "error") onError(m);
		else if (m.type === "result" && m.op === "followHost" && !m.ok) {
			/* a refused followHost (B-030): logged, and said once per reason */
			const t = (m.errors || []).join(" · ") || "refused";
			log("followHost refused: " + t);
			if (t !== last.hostRefused) { last.hostRefused = t; V().toast("The machine could not be set to follow the DAW's tempo: " + t); }
		}
		/* B-051: a mute or note refused because the track has no MIDI channel of its own: the notice offers the fix */
		else if (m.type === "result" && !m.ok && m.errors?.length && NO_CHANNEL.test(m.errors[0])) noChannel(m.errors[0]);
		/* a refused noticeAnswer is the log's only (noticeRefused): nothing for the user to do */
		else if (m.type === "result" && !m.ok && m.errors?.length && m.op !== "set" && m.op !== "modSet"
			&& m.op !== "noticeAnswer") V().toast(m.errors[0]);
	}
})();
