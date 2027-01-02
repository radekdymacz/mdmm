"use strict";
/* The phone version's host (doc/modern-ux/WEB.md, "The phone version"): both machines in one page. A Machine is one of
   them: the desk (webDesk.h, a WebAssembly instance here in the page), the machine itself (webMachine.h, another instance
   in the audio worklet, page/mdmmWorklet.js), the documents the desk publishes, and what is kept between visits, under
   the same name and in the same form as the desktop page (page/mdmmWeb.js), so both open the same work.
   Nothing here knows about screens: phoneUi.js asks for documents and sends the contract's commands. */
const Sound = (() => {
	const RATE = 44100;
	let ctx = null, added = null, main = false, out = null, clock = 0;	/* clock: the last buffer a machine on the page's thread was asked for */
	/* Chrome takes no blob: script in a page opened from a file, but a data: one; a page's rules (CSP) may allow only blob: */
	async function add(ctx, code) {
		try { await ctx.audioWorklet.addModule("data:text/javascript;charset=utf-8," + encodeURIComponent(code)); }
		catch (_) { await ctx.audioWorklet.addModule(URL.createObjectURL(new Blob([code], { type: "text/javascript" }))); }
	}
	let held = false, heard = null;
	return {
		add,
		/* inside the first touch */
		open() {
			if (ctx) return;
			try { navigator.audioSession.type = "playback"; } catch (_) { /* only iOS has it: sound with the mute switch on */ }
			ctx = new (window.AudioContext || window.webkitAudioContext)({ sampleRate: RATE, latencyHint: "interactive" });
			ctx.resume();
			/* two machines together can go over full scale: caught at the end, below that nothing changes */
			added = (ctx.audioWorklet ? add(ctx, window.MDMM_WEB.worklet()).catch(() => { main = true; }) : Promise.resolve(main = true)).then(() => {
				if (main) { out = ctx.createDynamicsCompressor(); out.threshold.value = -1; out.knee.value = 0; out.ratio.value = 20; out.attack.value = .001; out.release.value = .08; }
				else out = new AudioWorkletNode(ctx, "mdmm-limit", { numberOfInputs: 1, numberOfOutputs: 1, outputChannelCount: [2] });
				out.connect(ctx.destination);
				/* The machines are made on the sound's thread, and that takes a while. Safari adds every buffer that comes late to the delay
				   of all that follows, for as long as the page is open (WebKit, RemoteAudioDestination::render), so the clock stands still
				   until both are there (begin) */
				return main ? 0 : Promise.race([ctx.suspend().catch(() => { }), new Promise(ok => setTimeout(ok, 500))]);
			});
		},
		begin() { this.on = true; return this.wake(); },
		/* the microphone is on (phoneSampler.js): no touch starts the sound until it is off */
		async hold(on) {
			held = on; if (!ctx) return;
			if (on) await Promise.race([ctx.suspend().catch(() => { }), new Promise(ok => setTimeout(ok, 500))]);
			else { this.wake(); setTimeout(() => this.wake(), 400); }	/* an iPhone is not back at once */
		},
		/* a sound of the page itself, one at a time */
		play(x, rate) { this.hush(); if (!ctx || !x.length) return; this.wake(); const b = ctx.createBuffer(1, x.length, rate), s = heard = ctx.createBufferSource(); b.copyToChannel(x, 0); s.buffer = b; s.connect(out); s.start(); },
		hush() { if (heard) try { heard.stop(); } catch (_) { /* it is over */ } heard = null; },
		wake() { if (ctx && this.on && !held && ctx.state !== "running") ctx.resume().catch(() => { }); },
		get state() { return ctx ? ctx.state : "none"; },
		get inPage() { return main; },
		/* what the browser and the phone need after the machine made a sound, in ms; 0: the browser does not say */
		get delay() { return ctx ? Math.round(((ctx.outputLatency || 0) + (ctx.baseLatency || 0)) * 1000) : 0; },
		/* a buffer of the page's thread that no machine was asked for yet */
		get soon() { return clock + 2.5 * 1024 / RATE; },
		/* the machine's node: {post(message), on(fn)}. In the worklet; in the page itself where a browser gives no worklet */
		async node(mono, wasm, original) {
			await added;
			if (!main) {
				const n = new AudioWorkletNode(ctx, "mdmm-machine", { numberOfInputs: 1, numberOfOutputs: 1, outputChannelCount: [2], processorOptions: { wasm, original, mono, reserve: 1.2 } });
				let hear = () => { };
				n.port.onmessage = e => hear(e.data);
				n.onprocessorerror = () => hear({ error: "The sound engine stopped. Load the page again: your work up to the last save is kept." });
				const vol = ctx.createGain(); n.connect(vol); vol.connect(out);
				return { vol, post: (m, move) => n.port.postMessage(m, move || []), on(f) { hear = f; } };
			}
			return inPage(mono, wasm, original);
		}
	};
	/* the worklet's class once more, with the page's own thread as its clock: later sound, but sound */
	async function inPage(mono, wasm, original) {
		const m = await createMdmm({ instantiateWasm: (imports, done) => { WebAssembly.instantiate(wasm, imports).then(r => done(r.instance, r.module)); return {}; } });
		if (original) { const d = new Uint8Array(original); const at = m._mdmm_in(d.length); m.HEAPU8.set(d, at); m._mdmm_original(d.length); }
		m._mdmm_machine_start(mono ? 1 : 0);
		let hear = () => { };
		const N = 128, sp = ctx.createScriptProcessor(1024, 0, 2);
		let wait = null;
		const take = d => {
			if (wait) { wait.after.push(d); return; }
			if (d.together != null) { wait = { at: d.at, packets: d.packets, after: [] }; return; }
			for (const p of d) { const at = m._mdmm_in(p.length); m.HEAPU8.set(p, at);	/* in this order: the memory may grow */ m._mdmm_machine_receive(p.length); }
		};
		sp.onaudioprocess = e => {
			clock = Math.max(clock, e.playbackTime);
			if (wait && e.playbackTime >= wait.at) { const w = wait; wait = null; take(w.packets); w.after.forEach(take); }
			const L = e.outputBuffer.getChannelData(0), R = e.outputBuffer.getChannelData(1);
			for (let i = 0; i < L.length; i += N) {
				m._mdmm_machine_render(0, N);
				const at = m._mdmm_machine_output() >> 2;
				L.set(m.HEAPF32.subarray(at, at + N), i); R.set(m.HEAPF32.subarray(at + N, at + 2 * N), i);
			}
			m._mdmm_machine_take(1);
			const packets = [];
			for (let s; (s = m._mdmm_next());) { const p = m._mdmm_packet(); packets.push(m.HEAPU8.slice(p, p + s)); }
			if (packets.length) hear({ packets });
		};
		const vol = ctx.createGain(); sp.connect(vol); vol.connect(out);
		return {
			vol,
			post(d) {
				if (d.seen) return;
				if (d.gain != null) { m._mdmm_machine_gain(d.gain); return; }
				take(d);
			}, on(f) { hear = f; }, keep: sp
		};
	}
})();

/* what stays between visits: the store of the browser version (page/mdmmKept.js) */
const Store = { get: KeptStore.get, put: KeptStore.set, get works() { return KeptStore.works; } };

const Wasm = (() => {
	let bytes = null, module = null;
	return {
		bytes: () => bytes = bytes || window.MDMM_WEB.wasm(),
		async module() { return module = module || await WebAssembly.compile(await this.bytes()); }
	};
})();

class Machine {
	static meetings = 0;
	static KIND = { midi: 77, state: 83, setState: 83, getState: 71 };	/* webWire.h */
	static OUT = { page: 74, script: 72, machine: 68, file: 70 };		/* webDesk.h */
	static STEP_MS = 16;
	static IDLE_MS = 5000; static PLAYING_MS = 60000; static JOURNAL_MS = 300;	/* the machine writes its state in up to 3 ms of the sound's time: seldom while it plays */
	/* on: {change(machine, kinds), tick(machine, telemetry), say(text), fail(text)} */
	constructor(mm, name, on) {
		this.mm = mm; this.name = name; this.on = on;
		this.docs = { patterns: {}, kits: {}, songs: {}, global: null, workingKit: null, sources: {}, machine: null, catalogue: null, telemetry: null, samples: null };
		this.desk = null; this.node = null; this.waiting = []; this.results = new Map(); this.id = 0; this.gestures = 0;
		this.merged = new Map(); this.timer = 0;
		this.journal = new Map(); this.journalTimer = 0; this.back = null;	/* the documents changed since the last kept state */
		this.labels = []; this.places = []; this.word = this.place = null;	/* what each undo step was, by its number, and in which pattern */
		this.kept = { on: true, setup: null, state: null, gain: 0 };
		this.unsent = new Set();	/* documents with an edit still on its way into the machine, "kit:4" */
		this.askedAt = 0; this.wanted = []; this.box = null; this.loose = false; this.asked1 = false; this.up = false;
		this.globals = {};
		this.rowTempo = 0;	/* the Machinedrum: the tempo a song's row set. It plays on with it, and its global, the document, keeps the old one */
		this.enc = new TextEncoder(); this.dec = new TextDecoder();
	}
	/* ---- the start: load() makes the desk, sound() the machine that plays (after the first touch) ---- */
	load() { return this.loading = this.loading || this.loadNow(); }
	async loadNow() {
		this.original = await window.MDMM_WEB.original();
		this.key = this.name + (this.original ? " original" : "");
		this.box = KeptStore.of(this.key, why => this.on.unkept(this, why));
		const { kept: k, journal } = await this.box.open();
		if (k) Object.assign(this.kept, k);
		if (!this.kept.on) this.kept.setup = this.kept.state = null;
		else { this.back = journal; const p = KeptStore.patternSince(this.key, Math.max(this.kept.at || 0, this.back && this.back.at || 0)) ?? (this.back ? null : this.kept.pat); if (p != null) this.back = { docs: [], ...this.back, pat: p }; }	/* another page (the computer's) may have kept its own work since */
		const module = await Wasm.module();
		const m = await createMdmm({ instantiateWasm: (imports, done) => { WebAssembly.instantiate(module, imports).then(i => done(i, module)); return {}; } });
		if (this.original) { const d = new Uint8Array(this.original); const at = m._mdmm_in(d.length); m.HEAPU8.set(d, at); m._mdmm_original(d.length); }	/* the sound sets of a new beat */
		m._mdmm_desk_start(this.mm ? 1 : 0);
		this.desk = m;
		if (this.kept.setup) m._mdmm_desk_setup(this.put(this.text(this.kept.setup)));
		if (!Extras.on) this.toDesk([{ op: "extras", on: false }]);
		this.toDesk([{ op: "ready", id: ++this.id }]);
		setInterval(() => this.step(), Machine.STEP_MS);
		setInterval(() => this.keepTick(), 1000);
	}
	sound() { return this.sounding = this.sounding || this.soundNow(); }
	async soundNow() {
		await this.load();
		const n = await Sound.node(this.mm, await Wasm.bytes(), this.original), made = Sound.inPage ? 0 : new Promise(ok => { this.made = ok; setTimeout(ok, 6000); });
		n.on(d => this.fromMachine(d));
		this.node = n; this.hush(this.quiet);
		if (this.kept.state) n.post([this.packet(Machine.KIND.setState, this.kept.state)]);
		this.gain(this.kept.gain);
		for (const p of this.waiting.splice(0)) n.post([p]);
		if (this.back) this.bringBack();
		await made;
	}
	made() { }
	/* ---- packets ---- */
	text(o) { return this.enc.encode(JSON.stringify(o)); }
	put(bytes) { const at = this.desk._mdmm_in(bytes.length); this.desk.HEAPU8.set(bytes, at); return bytes.length; }	/* first the room: when the memory grows, HEAPU8 is another one */
	packet(kind, bytes) { const p = new Uint8Array(bytes.length + 1); p[0] = kind; p.set(bytes, 1); return p; }
	toMachine(packets) { if (this.held) { this.held.push(...packets); return; } if (this.node) this.node.post(packets, packets.map(p => p.buffer)); else this.waiting.push(...packets); }
	toDesk(batch) { this.desk._mdmm_desk_page(this.put(this.text(batch))); this.step(); }
	step() { if (!this.desk) return; this.desk._mdmm_desk_step(performance.now()); this.drain(); }
	drain() {
		const out = [], said = [], O = Machine.OUT, d = this.desk;
		for (let n; (n = d._mdmm_next());) {
			const at = d._mdmm_packet(), p = d.HEAPU8.slice(at, at + n);
			if (p[0] === O.machine) out.push(p.slice(1)); else said.push(p);
		}
		if (out.length) this.toMachine(out);	/* before the page hears anything: an answer can bring the next command from inside this loop */
		for (const p of said) {
			if (p[0] === O.page) this.hear(JSON.parse(this.dec.decode(p.subarray(1))));
			else if (p[0] === O.script) this.asked(JSON.parse(this.dec.decode(p.subarray(1))));
			else if (p[0] === O.file) { const z = new DataView(p.buffer).getUint32(1, true); Files.save(this.dec.decode(p.subarray(5, 5 + z)), p.slice(5 + z)); }
		}
	}
	fromMachine(d) {
		if (d.error) { this.on.fail(d.error); return; }
		if (d.up) { this.made(); return; }
		if (d.load != null) { this.load1 = d.load; this.desk._mdmm_desk_load(d.load, d.worst); return; }
		const K = Machine.KIND;
		for (const p of d.packets) {
			if (p[0] === K.state) { this.keepState(p.slice(1)); continue; }
			if (p[0] === K.midi && p[1] !== 0xf0) continue;	/* a phone has no MIDI output */
			this.desk._mdmm_desk_machine(this.put(p));
		}
		this.step();
		if (d.facts) this.node.post({ seen: true });
	}
	asked(m) {
		if (m.do === "choose") Files.pick(m.accept, f => this.file(m.use, m.slot, f));
		else if (m.do === "setup") { this.kept.setup = m.setup; this.write(); }
		else if (m.do === "keep") { this.kept.on = m.on; this.write(); }
		else if (m.do === "extras") Extras.set(m.on);
		else if (m.do === "gain") this.gain(m.db);
	}
	gain(db) { this.kept.gain = db; if (this.node) this.node.post({ gain: db <= -60 ? 0 : Math.pow(10, db / 20) }); this.write(); }
	async file(use, slot, f) {
		const u = this.enc.encode(use), n = this.enc.encode(f.name), b = new Uint8Array(await f.arrayBuffer()), all = new Uint8Array(u.length + n.length + b.length);
		all.set(u); all.set(n, u.length); all.set(b, u.length + n.length);
		this.put(all);
		this.desk._mdmm_desk_file(u.length, n.length, b.length, slot || 0);
		this.step();
	}
	/* ---- the documents ---- */
	hear(messages) {
		const D = this.docs, kinds = new Set();
		for (const m of messages) {
			kinds.add(m.type);
			switch (m.type) {
			case "doc":
				this.noteChange(m);
				if (storeDoc(D, m) == null) break;
				this.unsent[m.pending ? "add" : "delete"](m.kind + ":" + (m.slot ?? m.doc.slot));
				/* the global may bring its own tempo back into a machine that has a song's: the song's again */
				if (m.kind === "global" && this.rowTempo) this.post({ op: "tempo", bpm: this.rowTempo });
				kinds.add(m.kind); break;
			case "machine": {
				const was = D.machine && D.machine.history ? D.machine.history.undoCount : 0, is = m.doc.history ? m.doc.history.undoCount : 0;
				const key = this.word ? this.wordG : 0, more = is > was || is === 200 && !(m.doc.history.redoCount > 0);	/* 200: the machine holds no more, a new step pushes out the oldest */
				if (more && this.word) { this.labels[is] = this.word; this.places[is] = this.place; this.word = null; }	/* a step more: that command's */
				if (is !== was || more && key) { this.on.count(this, was, is, key); Past.count(this.mm ? 1 : 0, was, is, key); }
			}
				if (D.machine && m.doc.pattern && D.machine.pattern && m.doc.pattern.current !== D.machine.pattern.current && this.kept.on) { this.keepPattern(m.doc.pattern.current); this.journal.set("pat", { kind: "pat", asked: false }); this.journalSoon(); }	/* the chosen pattern is kept too, on its own */
				const six = d => String(((d && d.capabilities || {}).values || {}).tracks) === "6", turned = this.mm && D.machine && six(D.machine) !== six(m.doc);
				D.machine = m.doc; if (turned) Tracks.turned(); this.up = m.doc.lifecycle === "ready" && !!m.doc.input; break;
			case "catalogue": D.catalogue = m.doc; break;
			case "samples": { const s = JSON.stringify([m.doc.rom, m.doc.ram]); if (this.slots && s !== this.slots && this.node && !this.back && !this.returning) this.loose = true; this.slots = s; D.samples = m.doc; break; }
			case "reset": this.globals = {}; if (this.up && !this.back && !this.returning) { this.journal.clear(); this.loose = true; this.ask(); }	/* other content: work too, and no document says it */
				Object.assign(D, { patterns: {}, kits: {}, songs: {}, global: null, workingKit: null, sources: {} }); break;
			case "telemetry": { D.telemetry = m; this.on.tick(this, m); break; }
			case "solo": this.on.solo(this, m); break;
			case "mixLevels": this.on.levels(this, m.tracks); break;
			case "result": {
				const r = this.results.get(m.id);
				this.results.delete(m.id); this.said = m.note || "";
				if (r) r(m);
				if (!m.ok) this.on.say((m.errors && m.errors[0]) || m.note || "NOT DONE", this);
				break;
			}
			case "ask": this.on.ask(this, m); break;	/* the machine asks before a command loses something */
			case "sampleLoad": {
				const going = m.state === "sending", now = going ? Math.floor(m.sent / Math.max(1, m.total) * 20) : -1;
				if (m.error) this.on.say(m.error, this); else if (m.state === "done") this.on.say(`${m.name} is in slot ${m.slot + 1}`, this); else if (going && now !== this.shown1) this.on.say(`Loading ${now * 5} %`, this); else if (m.text && !going) this.on.say(m.text, this);
				if (now !== this.shown1) kinds.add("samples");
				if (!going && Mic.sent) Mic.sent(m.state === "done");
				this.shown1 = now; this.loading1 = going ? m : null; break;
			}
			}
		}
		kinds.delete("telemetry"); kinds.delete("outputLevel"); kinds.delete("mixLevels"); kinds.delete("cpuLoad"); kinds.delete("result");
		if (kinds.size) this.on.change(this, kinds);
	}
	/* a command of the contract now; answers with its result */
	/* the desk's number of a Monomachine track: 6-11 are its MIDI tracks, 7-16 come after them */
	static wire(m) {
		const n = t => typeof t === "number" && t > 5 ? t > 15 ? t + 8 : t + 6 : t, o = { ...m };
		if ("t" in o) o.t = n(o.t);
		if (Array.isArray(o.to)) o.to = o.to.map(n);
		if (o.op === "soloSet") { o.tracks = o.tracks.map(n); o.mutes = o.mutes.map(n); }
		if (o.op === "params") o.values = o.values.map(([t, ...r]) => [n(t), ...r]);
		if (o.op === "trigPos") o.v = n(o.v);
		return o;
	}
	send(m) {
		if (!this.desk) return Promise.resolve({ ok: false });
		this.flush();
		return this.post(m);
	}
	post(c) {
		if (c.op === "tempo" && this.rowTempo) {	/* the desk sends nothing when the global has this tempo already: straight to the machine as well */
			const v = Math.round(c.bpm * 24); this.rowTempo = 0;
			this.midi(0xf0, 0x00, 0x20, 0x3c, 0x02, 0x00, 0x61, v >> 7 & 127, v & 127, 0xf7);
		}
		if (this.follow && "k" in c && !/^kit(CopyTo|Load|Clear|Paste|Starter)$|^loadKit$/.test(c.op)) { if (!c.g) c = { ...c, g: this.gesture() }; this.follow.change(c.g); }	/* Beats.lead */
		const w = Words.of(models[this.mm ? 1 : 0], c); if (w) { this.word = w; this.wordG = c.g || 0; this.place = Number.isInteger(c.p) && !("k" in c) ? c.p : null; }
		if (/^(saveKit|kitSaveAs)$/.test(c.op)) this.savedAt = performance.now();	/* Sync.free */
		const id = ++this.id, m = this.mm ? Machine.wire(c) : c;
		return new Promise(ok => { this.results.set(id, ok); this.toDesk([{ ...m, id }]); });
	}
	/* commands for two machines that both take at the same instant: [[machine, command], ...]. What the desks make of them
	   at once goes together; what a desk makes later (it asks, or loads first) goes when it is there */
	static isPlay(p) { return p[0] === 75 && p.length === 5 && String.fromCharCode(...p.slice(1)) === "play" || p[0] === 67 && p.length === 2 && p[1] === 0; }	/* webWire.h: Key, MonoKeys */
	static together(list, count) {	/* count: a bar of clicks at that tempo first */
		const all = [...new Set(list.map(x => x[0]))], id = ++Machine.meetings;
		for (const m of all) { m.flush(); m.held = []; }
		for (const m of all) m.said = "";
		const done = list.map(([m, c]) => m.post(c));
		/* a start that one desk holds back (it takes an edit) is none for the other one either: it would play alone until both are called back */
		Machine.late = list.every(([, c]) => /^play/.test(c.op)) && all.some(m => /taking an edit/.test(m.said));
		if (Machine.late) { count = 0; for (const m of all) m.held = m.held.filter(p => !Machine.isPlay(p)); }
		const parts = all.map(m => { const p = m.held; m.held = null; return p; }).map((p, i) => count && p.length ? Time.hold(p, machines.indexOf(all[i]), count) : p), of = parts.filter(p => p.length).length, at = Sound.soon;
		all.forEach((m, i) => { if (parts[i].length) m.node.post(of > 1 ? { together: id, of, at, packets: parts[i] } : parts[i]); });
		return Promise.all(done);
	}
	/* a value under a finger: only the newest one of a key goes, once a frame */
	turn(key, m) {
		this.merged.set(key, m);
		if (!this.timer) this.timer = setTimeout(() => this.flush(), Machine.STEP_MS);
	}
	flush() {
		clearTimeout(this.timer); this.timer = 0;
		const all = [...this.merged.values()];
		this.merged.clear();
		for (const m of all) this.post(m);
	}
	/* one number for one gesture: everything sent with it (g) is one undo step */
	/* the whole machine silent, on the phone only: it plays on, and nothing in it changes */
	hush(on) { this.quiet = !!on; if (this.node) this.node.vol.gain.setTargetAtTime(on ? 0 : 1, 0, .01); }
	gesture() { return Date.now() * 100 + (this.gestures = (this.gestures + 1) % 100); }
	/* a channel message straight to the machine: no undo step, no document */
	midi(...bytes) { this.toMachine([this.packet(Machine.KIND.midi, Uint8Array.from(bytes))]); }
	/* ---- what is kept, and the project as a file ---- */
	/* work: somebody's work is in the new state, not only what is chosen or how loud it is */
	write(work) { this.work = this.work || work; clearTimeout(this.writer); this.writer = setTimeout(() => this.writeNow(), 400); }
	async writeNow() {
		clearTimeout(this.writer); this.writer = 0; if (!this.box || this.back || this.returning) return;	/* the last visit's journal goes on from the state that is there */
		clearTimeout(this.journalTimer); this.journalTimer = 0;
		const work = this.work, on = this.kept.on, l = this.lines(), done = [...this.journal].filter(([, e]) => e.done); this.work = false; this.unsaved = true; const { at, ...all } = this.kept, pat = this.docs.machine && this.docs.machine.pattern ? this.docs.machine.pattern.current : null;
		if (await this.box.put({ all: { ...all, pat: pat !== this.patAsked ? pat : null /* chosen while the state was on its way */, setup: on ? all.setup : null, state: on ? all.state : null }, settings: { gain: all.gain }, journal: on ? l.journal : null, work: !!work || l.work })) {
			this.unsaved = false; for (const [k, e] of done) if (this.journal.get(k) === e) this.journal.delete(k);
			if (on) this.keptAt = Date.now();
		} else { this.work ||= work; for (const [, e] of done) e.done = false; }	/* not there: they stay in the journal, and the next state tries again */
	}
	ask() { if (!this.node) return; if (this.flying && performance.now() - this.askedAt < 20000) { this.again = true; return; } this.flying = true;	/* one at a time: an answer tells of which question it is only then */ this.askedAt = performance.now(); this.patAsked = this.docs.machine && this.docs.machine.pattern ? this.docs.machine.pattern.current : null; for (const e of this.journal.values()) e.asked = !e.pend; this.asked1 = this.asked1 || this.loose; this.loose = false; if (this.node) this.toMachine([Uint8Array.of(Machine.KIND.getState)]); }
	/* the machine's whole state costs sound time, so it is asked for seldom while it plays. What changes in between is kept by
	   itself, a document each: the desk shows it to the page anyway. After a forced end it goes back in (bringBack) */
	noteChange(m) {
		let global = null; if (m.kind === "global") { const n = m.slot ?? m.doc.slot ?? 0; global = this.globals[n]; this.globals[n] = m.doc; }	/* the Monomachine has eight, all read at the start */
		if (!["global", "pattern", "kit", "song", "workingKit"].includes(m.kind) || !this.kept.on) return;
		const slot = m.slot ?? m.doc.slot, D = this.docs, w = D.workingKit, old = m.kind === "workingKit" ? w && w.slot === slot ? w.doc : null : m.kind === "global" ? global : D[m.kind + "s"][slot];
		if (m.kind === "workingKit" && w && w.slot !== slot && !this.returning && this.journal.delete("workingKit:")) this.journalSoon();	/* another kit plays: the one before is saved (its own document) or given up */
		const key = m.kind + ":" + (m.kind === "workingKit" ? "" : slot ?? ""), e = this.journal.get(key); if (e && !m.pending) e.pend = false;	/* the machine has it: the next state does too */
		if (!old || !m.pending && JSON.stringify(old) === JSON.stringify(m.doc)) return;	/* read for the first time, or once more */
		if (m.kind !== "global") Past.note(this.mm ? 1 : 0, m.kind, slot, old, m.doc, !!m.pending);
		this.journal.set(key, { kind: m.kind, slot, doc: m.doc, pend: !!m.pending, asked: false, old: this.theirs(key, m.doc) });
		this.journalSoon();
	}
	/* while the last visit's documents go back in, a change is theirs until the document is what it was; what differs after that is the person's */
	theirs(key, doc) { if (!this.returning) return false; const t = this.returning.get(key), is = JSON.stringify(doc) === t; if (is) this.returning.delete(key + " "); return is || t === undefined || this.returning.has(key + " "); }
	static coming(docs) { return new Map(docs.flatMap(({ kind, slot, doc }) => { const k = kind + ":" + (kind === "workingKit" ? "" : slot ?? ""); return [[k, JSON.stringify(doc)], [k + " ", 1]]; })); }
	journalSoon() { if (!this.journalTimer && !this.returning && this.key && this.kept.on) this.journalTimer = setTimeout(() => this.writeJournal(), Machine.JOURNAL_MS); }
	async writeJournal(now) {
		clearTimeout(this.journalTimer); this.journalTimer = 0;
		if (!this.box || this.back || this.returning) return;
		if (await this.box.put({ ...this.lines(now), now }) && this.journal.size) this.keptAt = Date.now();
	}
	/* the journal as it is kept, and whether some of it is this visit's work */
	lines(now) {
		const p = this.docs.machine && this.docs.machine.pattern, all = [...this.journal.values()].filter(e => now || !e.done), l = all.filter(e => e.kind !== "pat");	/* done: in a state that is on its way into the store */
		return { journal: all.length ? { docs: l.map(({ kind, slot, doc, done }) => ({ kind, slot, doc, done })), pat: p ? p.current : null } : null, work: l.some(e => !e.old) };
	}
	/* the page goes: the journal at once, for the store has no time for the whole state */
	leave() { if (this.kept.on && this.journal.size) this.writeJournal(true); if (this.writer) this.writeNow(); }
	/* the chosen pattern by itself, at once; not from a page that doesn't keep its work */
	keepPattern(p) { if (!this.box || this.box.why !== "other") KeptStore.pattern(this.key, p); }
	dropJournal() { Past.clear(); this.journal.clear(); this.back = null; this.returning = false; if (this.key) this.keepPattern(null); }
	async bringBack() {
		const { docs, pat } = this.back, D = this.docs, wait = async (ok, n = 400) => { for (let i = 0; i < n && !ok(); i++) await new Promise(r => setTimeout(r, 100)); return ok(); };
		if (!await wait(() => this.up && D.machine) || !this.back) return;	/* until then it stays in the store as it is (writeNow) */
		this.back = null;
		Machine.opening = (Machine.opening || 0) + 1; say("OPENING YOUR LAST WORK", true);
		const g = this.gesture(), order = ["kit", "pattern", "song"], had = this.docs.machine.history ? this.docs.machine.history.undoCount : 0; let n = 0;
		this.returning = Machine.coming(docs);	/* what comes back is no step of anybody: Undo leaves it, and Past doesn't count it */
		for (const all of docs.filter(e => e.kind === "global")) if (await wait(() => D.global, 50)) await this.send({ op: "set", kind: "global", doc: all.doc, g, force: true });
		for (const e of docs.filter(e => order.includes(e.kind)).sort((a, b) => order.indexOf(a.kind) - order.indexOf(b.kind)))
			if (await wait(() => D[e.kind + "s"][e.slot]) && (await this.send({ op: "set", kind: e.kind, doc: e.doc, g, force: true })).ok) n++;
		if (pat != null && D.machine.pattern && D.machine.pattern.current !== pat) await this.send({ op: "select", p: pat, force: true });
		const w = docs.find(e => e.kind === "workingKit");
		if (w) {	/* only the kit of the pattern that plays: loading another one would give the pattern that kit */
			await wait(() => D.machine.pattern.current === (pat ?? D.machine.pattern.current) && D.workingKit && D.patterns[D.machine.pattern.current]);	/* a slow phone reads them for a while */
			const here = () => D.workingKit && D.workingKit.slot === w.slot, p = D.patterns[D.machine.pattern.current];
			if (!await wait(here, 30) && p && p.kit === w.slot) { await this.send({ op: this.mm ? "loadKit" : "kitLoad", k: w.slot, force: true }); await wait(here, 30); }
		}
		if (w && D.workingKit && D.workingKit.slot === w.slot && (await this.send({ op: "set", kind: "workingKit", doc: w.doc, g, force: true })).ok) n++;
		if (n) { await wait(() => this.docs.machine.history.undoCount > had, 10);	/* none comes when the state had it all */ await new Promise(r => setTimeout(r, 200)); this.floor = this.docs.machine.history.undoCount; }
		this.returning = false; this.ask();
		if (!--Machine.opening && Lcd.text === "OPENING YOUR LAST WORK") Lcd.clear();
	}
	get playing() { return !!(this.docs.telemetry && this.docs.telemetry.playing); }
	keepTick() { if (this.node && this.up && this.kept.on && !this.back && !this.returning && performance.now() - this.askedAt >= (this.playing ? Machine.PLAYING_MS : Machine.IDLE_MS)) this.ask(); }
	keepState(bytes) {
		const o = this.kept.state, same = o && o.length === bytes.length && o.every((b, i) => b === bytes[i]);
		this.kept.state = bytes; this.flying = false;
		let gone = false, work = this.asked1; this.asked1 = false; for (const e of this.journal.values()) if (e.asked) { e.done = gone = true; work ||= !e.old && e.kind !== "pat"; }	/* this state has them */
		if (!same || gone || this.unsaved) { this.work ||= work; this.writeNow(); } else if (this.box && !this.box.why) this.keptAt = Date.now();
		if (this.again) { this.again = false; this.ask(); } else for (const w of this.wanted.splice(0)) w();
	}
	/* what the machine holds now, unsaved work too */
	async state() { await this.sound(); return new Promise(ok => { this.wanted.push(() => ok(this.kept.state)); this.ask(); }); }
	/* this page's work, whatever another tab kept (KeptStore) */
	async takeOver() { const over = this.box.mine(); this.loose = true; await this.state(); this.work = true; await this.writeNow(); over(); }
	/* whether a project's state for this machine came through whole (webApi.cpp) */
	async whole(state) { await this.load(); return !!this.desk._mdmm_state_whole(this.mm ? 1 : 0, this.put(state)); }
	/* the machine's part of a project file */
	async project() {
		const b = await this.state();
		let s = "";
		for (let i = 0; i < b.length; i += 0x8000) s += String.fromCharCode(...b.subarray(i, i + 0x8000));
		return { machine: this.name, setup: this.kept.setup, state: btoa(s) };
	}
	/* one machine's part of a project (Files.project): replaces everything on it */
	async replace({ setup, state }) {
		await this.sound();
		if (setup) { this.desk._mdmm_desk_setup(this.put(this.text(setup))); this.kept.setup = setup; }
		this.rowTempo = 0; this.dropJournal(); this.labels = []; this.places = [];
		this.toMachine([this.packet(Machine.KIND.setState, state)]);
		this.kept.state = state; this.slots = ""; this.work = true; this.writeNow();	/* kept at once: the state of it comes from the machine only later */
		this.step();
		this.askedAt = performance.now();
	}
}

const Files = {
	EXT: ".mdmmweb", FORMAT: "mdmm-browser-project",
	pick(accept, run) {
		const i = document.createElement("input");
		i.type = "file"; i.style.display = "none";
		if (!/iP(hone|ad|od)/.test(navigator.userAgent)) i.accept = accept;	/* iOS greys out a kind it does not know */
		i.onchange = () => { if (i.files[0]) run(i.files[0]); i.remove(); };
		document.body.appendChild(i); i.click();
	},
	stamp() { const d = new Date(), two = n => String(n).padStart(2, "0"); return `${d.getFullYear()}-${two(d.getMonth() + 1)}-${two(d.getDate())} ${two(d.getHours())}${two(d.getMinutes())}`; },
	/* the phone's share sheet where there is one ("Save to Files"), else a download; false: the person closed the sheet */
	save(name, bytes) { return this.saveAll([[name, bytes]]); },
	async saveAll(list) {
		const files = list.map(([name, bytes]) => new File([bytes], name, { type: /\.wav$/.test(name) ? "audio/wav" : "application/octet-stream" }));
		try { if (navigator.canShare && navigator.canShare({ files })) { await navigator.share({ files }); return true; } } catch (e) { if (e && e.name === "AbortError") return false; }
		for (const f of files) {
			const a = document.createElement("a");
			a.href = URL.createObjectURL(f); a.download = f.name;
			document.body.appendChild(a); a.click(); a.remove();
			setTimeout(() => URL.revokeObjectURL(a.href), 60000);
		}
		return true;
	},
	/* a project file's parts, one for each machine in it: the phone and a page of one machine write one, the computer's page with
	   both editors two ({machines: [...]}). Null: not a project; "damaged": it was one */
	async project(f) {
		try {
			const p = JSON.parse(await f.text());
			if (p.format !== this.FORMAT) return null;
			const l = [];
			for (const x of p.machines || [p]) {
				const m = machines.find(m => m.name === x.machine); if (!m) continue;
				try { x.state = Uint8Array.from(atob(x.state), c => c.charCodeAt(0)); } catch (_) { return "damaged"; }
				if (!await m.whole(x.state)) return "damaged";
				l.push({ machine: x.machine, setup: x.setup, state: x.state });
			}
			return l.length ? l : null;
		} catch (_) { return null; }
	}
};
