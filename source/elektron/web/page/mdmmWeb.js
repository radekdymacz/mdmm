"use strict";
/* The editors in a browser, on our own engine (doc/modern-ux/WEB.md). In the plug-in's place under the page's bridge
   (skins/shared/deskBridge.js, a dev host: window.gmDev takes the page's commands, gm.recv brings the messages):
     the desk      the plug-in's own C++ core in WebAssembly, here in the page (webDesk.h)
     the machine   our own virtual Machinedrum or Monomachine, the same module again, in the audio worklet (mdmmWorklet.js)
   This script carries the packets between them (webWire.h) and does what only a browser can: sound, MIDI ports, files,
   zoom, the right-click menu, and what is kept between visits. Loaded before the page's own scripts.
   window.MDMM_WEB = {mono, name, version, wasm(), original(): Promise<ArrayBuffer>, worklet(): the script's text} comes from the build.
   In the page with both editors (pair/pair.js) this page stands in a frame and MDMM_WEB has pair, its side of it: the sound,
   the switch and the sync are there then. */
(() => {
	/* a window that changes size while the page loads: the editor's scripts are not all there yet, so they hear it once they are */
	let resized = false;
	addEventListener("resize", e => { if (document.readyState === "loading") { resized = true; e.stopImmediatePropagation(); } }, true);
	document.addEventListener("DOMContentLoaded", () => { if (resized) dispatchEvent(new Event("resize")); });

	const W = window.MDMM_WEB, RATE = 44100, STEP_MS = 16;
	const LATENCY = .02;	/* seconds of sound in hand: "interactive" is a few ms on a Mac, and one block that takes longer (six keys at once) is a crackle */
	const enc = new TextEncoder(), dec = new TextDecoder();
	const KIND = { midi: 77, state: 83, setState: 83, getState: 71, started: 82, extras: 88 };	/* webWire.h */
	const OUT = { page: 74, script: 72, machine: 68, file: 70 };					/* webDesk.h */
	const $ = s => document.querySelector(s), P = W.pair || null;
	let desk = null, node = null, ctx = null, started = false;
	const toDesk = [];	/* the page's batches from before the desk was there */
	const page = m => { if (window.gm) window.gm.recv([m]); };
	const result = (m, ok, note) => page({ type: "result", op: m.op, id: m.id, ok, errors: ok ? [] : [note || "Not done."], note: note || "" });

	/* ---------- the desk ---------- */
	const into = (m, bytes) => { const at = m._mdmm_in(bytes.length); m.HEAPU8.set(bytes, at); return bytes.length; };	/* first the room: when the memory grows, HEAPU8 is another one */
	const put = bytes => into(desk, bytes);
	/* the machine's packets leave before the page hears anything: an answer ("saved") can bring the next command ("change the
	   pattern") at once, from inside this loop, and that one may not overtake what it waited for */
	const words = [];
	/* At the start, and after a project was opened, the desk reads every pattern, kit and song, some hundred a second, and says each time
	   how far it is. The page would draw itself again for each (a slow computer stood still for it): those go to it a few times a second,
	   seldom to an editor behind the other tab. Anything else goes at once, after what came before it */
	const gathered = [], ALONE = new Set(["telemetry", "outputLevel", "cpuLoad", "mixLevels", "midiIn"]);
	let gatherTimer = 0, docs = 0, docsFrom = 0, reading = false;
	const recv = m => window.gm.recv(P ? P.hear(m) : m);
	function tellGathered() {
		clearTimeout(gatherTimer); gatherTimer = 0; if (!gathered.length) return;
		const all = gathered.splice(0), last = all.map(x => x.type).lastIndexOf("machine"); recv(all.filter((x, i) => x.type !== "machine" || i === last));
	}
	function tellPage(m) {
		const now = performance.now(), read = x => x.type === "doc" && !x.pending;
		if (now - docsFrom > 300) { reading = docs > 4 && now - docsFrom < 600; docs = 0; docsFrom = now; }
		docs += m.filter(read).length;
		if ((reading || docs > 4) && m.every(x => x.type === "machine" || read(x))) { gathered.push(...m); gatherTimer = gatherTimer || setTimeout(tellGathered, P && !P.inFront ? 1000 : 250); return; }
		if (!m.every(x => ALONE.has(x.type))) tellGathered();
		recv(m);
	}
	function drain() {
		const packets = [];
		for (let n; (n = desk._mdmm_next());) {
			const at = desk._mdmm_packet(), p = desk.HEAPU8.slice(at, at + n);
			if (p[0] === OUT.machine) packets.push(p.slice(1)); else words.push(p);
		}
		if (packets.length) toMachine(packets);
		while (words.length) {
			const p = words.shift();
			if (p[0] === OUT.page) { const m = JSON.parse(dec.decode(p.subarray(1))); tellPage(m); if (written) for (const x of m) if (x.type === "syxExport" && !x.running && written) written(null, null, x); }
			else if (p[0] === OUT.script) fromDesk(JSON.parse(dec.decode(p.subarray(1))));
			else if (p[0] === OUT.file) {
				const size = new DataView(p.buffer).getUint32(1, true);
				(written || saveAs)(dec.decode(p.subarray(5, 5 + size)), p.slice(5 + size));
			}
		}
	}
	function step() {
		if (!desk || !window.gm) return;
		tick();
		desk._mdmm_desk_step(performance.now());
		drain();
	}
	let held = null;	/* the sync collects what the desk sends: both machines get theirs at one instant */
	const toMachine = packets => { if (held) held.push(...packets); else if (node) node.port.postMessage(packets, packets.map(p => p.buffer)); };
	function fromDesk(m) {
		if (m.do === "choose") choose(m);
		else if (m.do === "setup") { Keep.setup = m.setup; Keep.later(); }
		else if (m.do === "keep") { Keep.on = m.on; Keep.later(); }
		else if (m.do === "extras") { Extras.set(extrasOn = m.on); if (P) for (const a of P.apis()) a.extras(m.on); }
		else if (m.do === "gain") { Keep.gain = m.db; setGain(); Keep.later(); }
	}
	let extrasOn = true;	/* as this page's desk has it */
	/* the other editor of a pair may switch it while this desk starts: the desk takes Extras.on when it is ready */
	const extras = on => { if (!desk) { toMachine([withKind(KIND.extras, [on ? 1 : 0])]); return; } if (on === extrasOn) return; extrasOn = on; toTheDesk([{ op: "extras", on }]); };
	const volume = db => toTheDesk([{ op: "outputGain", db }]);	/* MAIN: the desk shows it and says it back (fromDesk) */
	const setGain = () => { if (node) node.port.postMessage({ gain: Keep.gain <= -60 ? 0 : Math.pow(10, Keep.gain / 20) }); };

	window.gmDev = batch => {
		if (!desk) { toDesk.push(batch); return; }
		let rest = [];
		const go = () => { if (rest.length) toTheDesk(rest); rest = []; };
		for (const m of batch) {
			if (own(m)) continue;
			/* what was taken back or done again is kept now, not with the next round: it stays so when the page is closed soon after */
			if ((m.op === "undo" || m.op === "redo") && started && Keep.on) setTimeout(() => Keep.ask(), 30);
			if (P && P.takes(m)) { go(); P.take(m); } else rest.push(m);
		}
		go();
	};
	const toTheDesk = batch => { desk._mdmm_desk_page(put(enc.encode(JSON.stringify(batch)))); step(); };	/* at once: a file chooser opens only inside the click */
	/* what the window does in the desktop editor, and this script here */
	function own(m) {
		switch (m.op) {
		case "audio": page({ type: "audio", doc: audioDoc() }); return true;
		case "audioSet": audioSet(m); return true;
		case "audioMeter": meter = m.on; if (m.on && midi.state === "new") askMidi(); result(m, true); return true;
		case "pageZoom": zoomBy(m.step); result(m, true); return true;
		case "file": files(m.do, m).then(() => result(m, true), e => result(m, false, e && e.message || String(e))); return true;
		case "openMenu": openMenu(); result(m, true); return true;
		case "menuPick": { const run = picks[m.n]; result(m, true); if (run) run(); return true; }
		case "dropSyx": case "dropSample": {
			const f = dropped.id === m.drop && dropped.files[m.n];
			result(m, !!f, f ? "" : "That file is gone: drop it again.");
			if (f) openFile(m.op === "dropSyx" ? "syx" : "sample", m.slot || 0, f);
			return true;
		}
		}
		return false;
	}

	/* ---------- the machine and the sound ---------- */
	function onMachine(e) {
		const d = e.data;
		if (d.error) { fail(d.error); return; }
		if (d.up) return;
		told = true;
		if (d.load != null) { desk._mdmm_desk_load(d.load, d.worst); return; }
		for (const p of d.packets) {
			if (p[0] === KIND.state) { Keep.machine(p.slice(1)); continue; }
			if (p[0] === KIND.midi && p[1] !== 0xf0) { sendOut(p.subarray(1)); continue; }
			desk._mdmm_desk_machine(put(p));
		}
		step();
		if (d.facts) node.port.postMessage({ seen: true });
	}
	/* The machine starts with the page. A browser gives no sound before the first click or key: until then the context stands
	   still and the machine goes by the page's clock (ticks), unheard; the editor is there and works */
	async function start() {
		const shared = P && P.sound(RATE);
		ctx = shared ? shared.ctx : new AudioContext({ sampleRate: RATE, latencyHint: LATENCY });
		if (!ctx.audioWorklet && shared) throw new Error("This browser gives a page no audio worklet here. Chrome, Edge, Firefox or Safari 14.1 and later have it, on a page opened from a file or over https.");
		ctx.addEventListener("statechange", () => {
			if (ctx.state === "running") { heard = true; if (waiting) begin(); } else if (heard) ctx.resume().catch(() => { });
			audioChanged();
		});
		heard = ctx.state === "running";
		let here = null;
		if (shared) await shared.ready;
		else try { await addWorklet(W.worklet()); } catch (e) { console.warn("[desk] no audio worklet, the machine runs in the page: " + e.message); here = inPage(W.worklet()); }
		const wasm = await wasmBytes, original = await originalBytes;
		const options = { numberOfInputs: 1, numberOfOutputs: 1, outputChannelCount: [2], processorOptions: { wasm, original, mono: W.mono } };
		node = P ? P.node(options) : here ? here("mdmm-machine", options) : new AudioWorkletNode(ctx, "mdmm-machine", options);
		node.port.onmessage = onMachine;
		node.onprocessorerror = () => fail("The sound engine stopped. Load the page again: your work up to the last save is kept.");
		if (Keep.state) toMachine([withKind(KIND.setState, Keep.state)]);
		if (!Extras.on) toMachine([withKind(KIND.extras, [0])]);
		setGain();
		let out = shared ? shared.out : ctx.destination;
		if (!shared && !here) { out = new AudioWorkletNode(ctx, "mdmm-limit", { numberOfInputs: 1, numberOfOutputs: 1, outputChannelCount: [2] }); out.connect(ctx.destination); }	/* many chords at once can go over full scale */
		node.connect(out);
		started = true; tickAt = performance.now();
		tellFiles();
		page({ type: "audio", doc: audioDoc() });
	}
	let heard = false, waking = { until: 0 }, tickAt = 0, told = false;	/* told: the machine has said something */
	if (P) waking = P.waking;
	function tick() {
		if (!node || ctx.state === "running") return;
		const now = Date.now(), frames = Math.min(4096, Math.round((performance.now() - tickAt) * RATE / 1000));
		tickAt = performance.now();
		if (frames > 0 && now > waking.until) node.port.postMessage({ tick: frames });
	}
	/* any click or key starts the sound; for a moment no ticks then, or what it plays would begin unheard */
	function wake() {
		if (!ctx || ctx.state === "running") return;
		waking.until = Date.now() + 500;
		ctx.resume().catch(() => { });
	}
	for (const type of ["pointerdown", "mousedown", "keydown", "pointerup", "touchend", "click"]) addEventListener(type, wake, true);
	const begin = () => dispatchEvent(new MouseEvent("click", { bubbles: true, cancelable: true }));	/* closes the start-up screen that waits (gate) */
	/* Chrome takes no blob: script in a page opened from a file, but a data: one; a page's rules (CSP) may allow only blob: */
	const addWorklet = code => addTo(ctx, code);
	async function addTo(to, code) {
		try { await to.audioWorklet.addModule("data:text/javascript;charset=utf-8," + encodeURIComponent(code)); }
		catch (_) { await to.audioWorklet.addModule(URL.createObjectURL(new Blob([code], { type: "text/javascript" }))); }
	}
	/* A viewer that refuses every worklet script (the file previews of some apps): the same machine on the page's own thread, with more
	   latency, and a busy page can be heard. The script goes in as one of the page's own, which such a viewer does run. */
	function inPage(code) {
		const kinds = {}, el = document.createElement("script");
		class Processor { constructor() { const c = new MessageChannel(); this.port = c.port1; this.far = c.port2; } }
		window.__mdmmInPage = [Processor, (name, type) => { kinds[name] = type; }, ctx.sampleRate];
		el.textContent = `(function (AudioWorkletProcessor, registerProcessor, sampleRate) {${code}\n})(...window.__mdmmInPage);`;
		document.head.append(el); el.remove(); delete window.__mdmmInPage;
		if (!kinds["mdmm-machine"]) throw new Error("This viewer runs no sound engine. Open the page in Chrome.");
		return (name, options) => {
			const SIZE = 1024, QUANTUM = 128, p = new kinds[name](options), n = ctx.createScriptProcessor(SIZE, 2, 2);
			const inputs = [[new Float32Array(QUANTUM), new Float32Array(QUANTUM)]], outputs = [[new Float32Array(QUANTUM), new Float32Array(QUANTUM)]];
			n.onaudioprocess = e => {
				for (let at = 0; at < SIZE; at += QUANTUM) {
					for (let c = 0; c < 2; c++) inputs[0][c].set(e.inputBuffer.getChannelData(c).subarray(at, at + QUANTUM));
					p.process(inputs, outputs);
					for (let c = 0; c < 2; c++) e.outputBuffer.getChannelData(c).set(outputs[0][c], at);
				}
			};
			n.port = p.far;
			return n;
		};
	}
	const withKind = (kind, bytes) => { const p = new Uint8Array(bytes.length + 1); p[0] = kind; p.set(bytes, 1); return p; };

	/* ---------- the AUDIO / MIDI panel's document (skins/shared/deskAudio.js) ---------- */
	const input = { stream: null, source: null, muted: true, id: "", note: "", analyser: null };
	let meter = false;
	function audioDoc() {
		const latency = ctx ? Math.round(((ctx.baseLatency || 0) + (ctx.outputLatency || 0)) * 10000) / 10 : 0;
		return { schema: "gm-audio/devices", version: 1, standalone: true, driver: { id: "Browser", list: ["Browser"] },
			output: { id: "System output", list: ["System output"] }, input: { id: input.id, list: ["Computer input"], muted: input.muted }, inputNote: input.note,
			outputChannels: [{ name: "Main left (A)", on: true }, { name: "Main right (B)", on: true }],
			sampleRate: { value: RATE, list: [RATE] }, bufferSize: { value: 128, list: [128] }, latencyMs: latency, running: started && ctx.state === "running",
			midiInputs: [...midi.ins.values()].map(p => ({ id: p.id, name: p.name || "MIDI input", on: !midi.off.has(p.name) })),
			midiOutput: { id: midi.out ? midi.out.id : "", list: [...midi.outs.values()].map(p => ({ id: p.id, name: p.name || "MIDI output" })) },
			midiPlays: W.mono ? midi.plays : undefined, bluetooth: false, setupError: midi.note };
	}
	const audioChanged = () => page({ type: "audio", doc: audioDoc() });
	async function audioSet(m) {
		let ok = true, note = "";
		if (m.do === "test") testTone();
		else if (m.set === "midiInput") { const p = midi.ins.get(m.device); if (p) { m.on ? midi.off.delete(p.name) : midi.off.add(p.name); Keep.later(); if (!m.on) letGo(p.id); } listen(); }
		else if (m.set === "midiPlays") { letGo(); midi.plays = m.plays === "channel" ? "channel" : "track"; Keep.later(); }
		else if (m.set === "midiOutput") { midi.out = midi.outs.get(m.device) || null; out.to(midi.out); Keep.midiOut = midi.out ? midi.out.name : ""; Keep.later(); }
		else if (m.set === "input") { note = await setInput(m.device); ok = !note; }
		else if (m.set === "mute") { input.muted = m.on; wire(); }
		else if (m.set !== "sampleRate" && m.set !== "bufferSize") { ok = false; note = "The browser chooses this one."; }
		audioChanged();
		result(m, ok, note);
	}
	function testTone() {
		if (!ctx) return;
		const o = ctx.createOscillator(), g = ctx.createGain(), t = ctx.currentTime;
		o.frequency.value = 440; g.gain.setValueAtTime(0.0001, t); g.gain.exponentialRampToValueAtTime(0.2, t + 0.02); g.gain.exponentialRampToValueAtTime(0.0001, t + 0.7);
		o.connect(g).connect(ctx.destination); o.start(); o.stop(t + 0.75);
	}
	async function setInput(id) {
		if (input.stream) for (const t of input.stream.getTracks()) t.stop();
		if (input.source) input.source.disconnect();
		input.stream = input.source = input.analyser = null; input.id = ""; input.muted = true;
		if (!id) return "";
		try {
			input.stream = await navigator.mediaDevices.getUserMedia({ audio: { echoCancellation: false, noiseSuppression: false, autoGainControl: false } });
			input.source = ctx.createMediaStreamSource(input.stream);
			input.analyser = ctx.createAnalyser(); input.analyser.fftSize = 1024;
			input.source.connect(input.analyser);
			input.id = id;
			return "";
		} catch (e) { return "The browser gave no input: " + (e && e.message || e); }
	}
	function wire() {
		if (!input.source) return;
		try { input.source.disconnect(node); } catch (_) { /* it was not connected */ }
		if (!input.muted) input.source.connect(node);
	}
	setInterval(() => {
		if (!meter || !input.analyser) return;
		const a = new Float32Array(1024); input.analyser.getFloatTimeDomainData(a);
		page({ type: "audioLevel", in: a.reduce((p, v) => Math.max(p, Math.abs(v)), 0) });
	}, 60);

	/* ---------- MIDI ports ---------- */
	const midi = { state: "new", access: null, ins: new Map(), outs: new Map(), off: new Set(), out: null, note: "", plays: "track" };
	async function askMidi() {
		midi.state = "asked";
		if (!navigator.requestMIDIAccess) { midi.state = "none"; midi.note = "This browser has no MIDI. Chrome, Edge and Firefox have it."; audioChanged(); return; }
		try {
			midi.access = await navigator.requestMIDIAccess({ sysex: false });
			midi.state = "on"; midi.note = "";
			midi.access.onstatechange = ports;
			Keep.midi = true; Keep.later();
			ports();
			if (P) P.midi();
		} catch (e) { midi.state = "new"; midi.note = "The browser gave no MIDI: " + (e && e.message || e); audioChanged(); }
	}
	function ports() {
		const was = [...midi.ins.keys()];
		midi.ins = new Map([...midi.access.inputs.values()].filter(p => p.state !== "disconnected").map(p => [p.id, p]));
		midi.outs = new Map([...midi.access.outputs.values()].filter(p => p.state !== "disconnected").map(p => [p.id, p]));
		midi.out = [...midi.outs.values()].find(p => p.name === Keep.midiOut) || null;
		out.to(midi.out);
		listen(); audioChanged();
		for (const id of was) if (!midi.ins.has(id)) letGo(id);	/* unplugged with a key down */
	}
	function listen() { for (const p of midi.ins.values()) p.onmidimessage = midi.off.has(p.name) ? null : e => onMidi(e.data, p); }
	/* the ways in: by default a keyboard plays the track the page has selected (the Monomachine); or each channel its own track, as on the machine */
	const keys = new MdmmMidiIn({
		machine: d => toMachine([withKind(KIND.midi, d)]),
		track: (status, a, b, t) => toTheDesk([{ op: "midi", b: [status, a, b], t }]),
		selected: () => W.mono && midi.plays === "track" && window.MMView ? window.MMView.asgT() : null,
		now: () => performance.now(),
	});
	function onMidi(d, port) {
		if (!d || !node) return;
		/* two editors in one page: a keyboard plays the one in front (a key held over the switch still ends); a clock is for both */
		const off = (d[0] & 0xf0) === 0x80 || ((d[0] & 0xf0) === 0x90 && !d[2]) || ((d[0] & 0xf0) === 0xb0 && d[1] === 64 && d[2] < 64);
		if (P && !P.inFront && d[0] < 0xf0 && !off) return;
		const { on, changed } = keys.take(d, port.id);
		if (on) { keys.last = { note: on.note, vel: on.vel, port: port.name || "" }; if (!W.mono || midi.plays !== "track") page({ type: "midiIn", ...on }); }
		if (changed) page({ type: "midiHeld", notes: keys.held });
	}
	function letGo(port) { if (keys.release(port)) page({ type: "midiHeld", notes: keys.held }); }
	setInterval(() => { if (meter) page({ type: "midiStats", directions: keys.counts, last: keys.last || null }); }, 500);
	const out = new MdmmMidiOut();	/* what sounds on the port ends with the port or the page */
	function sendOut(bytes) { if (out.send(bytes)) keys.count("outHost", bytes[0]); }

	/* ---------- files ---------- */
	const openFile = async (use, slot, file) => {
		const b = new Uint8Array(await file.arrayBuffer());
		if (P && use === "syx") P.openSyx(file.name, b); else fileToDesk(use, slot, file.name, b);
	};
	const fileToDesk = (use, slot, name, b) => {
		if (use === "sample" && typeof StepList !== "undefined") StepList.will(`${name.replace(/\.\w+$/, "")} into slot ${String(slot + 1).padStart(2, "0")}`);
		const u = enc.encode(use), n = enc.encode(name);
		const all = new Uint8Array(u.length + n.length + b.length);
		all.set(u); all.set(n, u.length); all.set(b, u.length + n.length);
		put(all);
		desk._mdmm_desk_file(u.length, n.length, b.length, slot);
		step();
	};
	function pick(accept, run) {
		const i = document.createElement("input");
		i.type = "file"; i.accept = accept; i.style.display = "none";
		i.onchange = () => { if (i.files[0]) run(i.files[0]); i.remove(); };
		document.body.appendChild(i); i.click();
	}
	if (typeof SampleMic !== "undefined") SampleMic.connect({ ctx: () => ctx, worklet: addTo, load: (slot, name, b) => fileToDesk("sample", slot, name, b), rom: romSlot, slot: slotNow });
	/* what ROM slot i holds from the factory, when the page has the originals: {rate, name, pcm}, or null */
	function romSlot(i) {
		const n = desk ? desk._mdmm_rom(i) : 0; if (!n) return null; const b = desk.HEAPU8.slice(desk._mdmm_packet(), desk._mdmm_packet() + n), v = new DataView(b.buffer);
		return { rate: v.getUint32(0, true), name: new TextDecoder().decode(b.subarray(4, 12)).replace(/\0.*$/, ""), pcm: new Int16Array(b.buffer, 12) };
	}
	/* what sample slot i (or RAM take i) holds now: {rate, pcm}, or null */
	function slotNow(ram, i) {
		const n = desk ? desk._mdmm_desk_sample(ram ? 1 : 0, i) : 0; if (n < 6) return null; const b = desk.HEAPU8.slice(desk._mdmm_packet() + 1, desk._mdmm_packet() + n);
		return { rate: new DataView(b.buffer).getUint32(0, true), pcm: new Int16Array(b.buffer, 4) };
	}
	const choose = m => pick(m.accept, f => openFile(m.use, m.slot, f));
	let written = null;		/* who takes the file the desk writes next, instead of a download */
	function saveAs(name, bytes) {
		const a = document.createElement("a");
		a.href = URL.createObjectURL(new Blob([bytes])); a.download = name;
		document.body.appendChild(a); a.click(); a.remove();
		setTimeout(() => URL.revokeObjectURL(a.href), 60000);
	}
	const dropped = { id: 0, files: [] };
	const kindOf = n => /\.(syx|mid)$/i.test(n) ? "sysex" : !W.mono && /\.(wav|aiff?)$/i.test(n) ? "sample" : "unknown";
	const hasFiles = e => e.dataTransfer && [...e.dataTransfer.types].includes("Files");
	let over = 0;
	addEventListener("dragenter", e => { if (!hasFiles(e)) return; e.preventDefault(); if (!over++) page({ type: "dragFiles", active: true }); });
	addEventListener("dragover", e => { if (hasFiles(e)) { e.preventDefault(); e.dataTransfer.dropEffect = "copy"; } });
	addEventListener("dragleave", e => { if (hasFiles(e) && over && !--over) page({ type: "dragFiles", active: false }); });
	/* a project, before the page: it would say how a ROM is loaded */
	addEventListener("drop", e => {
		const project = hasFiles(e) && [...e.dataTransfer.files].find(f => f.name.toLowerCase().endsWith(EXT));
		if (!project || !started) return;
		e.preventDefault(); e.stopImmediatePropagation(); over = 0;
		page({ type: "dragFiles", active: false }); openProject(project);
	}, true);
	addEventListener("drop", e => {
		if (!hasFiles(e)) return;
		e.preventDefault(); over = 0;
		if (!started) return;
		if (typeof SamplerPage !== "undefined" && SamplerPage.files(e)) { page({ type: "dragFiles", active: false }); return; }	/* sounds, for its library */
		dropped.id++; dropped.files = [...e.dataTransfer.files];
		const z = zoom;
		page({ type: "drop", drop: dropped.id, items: dropped.files.map((f, n) => ({ n, kind: kindOf(f.name), name: f.name })), x: e.clientX / z, y: e.clientY / z });
	});

	/* ---------- what stays between visits, and the project as a file ---------- */
	const EXT = ".mdmmweb", FORMAT = "mdmm-browser-project";
	const JOURNAL_MS = 200, KEEP_MS = 5000;	/* while it plays the machine writes its state a little at a time (webMachine.cpp), so this costs the sound nothing */
	const Keep = {
		on: true, setup: null, state: null, gain: 0, midi: false, midiOut: "", wav: null, timer: 0, askedAt: 0, playing: false, wanted: [],
		box: null,
		/* the documents changed since the kept state (mdmmKept.js): the whole state takes the machine a second or more, a document is
		   there at once. loose: work that is in no document of the journal (samples); asked: of it, what the state asked for has */
		journal: new Map(), soon: 0, loose: false, asked: false, comeback: null, back: false,
		/* the chosen pattern on its own, kept at once: the state with it comes seconds later. at: what the last visit left, until the
		   machine has its state back; then the pattern is chosen again if it is not the state's */
		at: null, pattern: null,
		follow(d) {
			const p = d.pattern && d.pattern.current;
			if (p == null || !started || d.lifecycle !== "ready" || !d.input) return;
			if (!this.back) {
				this.back = true; const want = this.at; this.at = null;
				const moving = (W.mono ? d.song && d.song.songMode : d.songMode) || d.desk && d.desk.chain && d.desk.chain.active;
				const go = this.on && (this.state || this.comeback) && want != null && want !== p && !moving;
				if (go) { this.pattern = want; toTheDesk([{ op: "select", p: want, force: true }]); }
				if (this.comeback) this.bringBack(go ? want : p);
				if (go) return;
			}
			if (p === this.pattern) return;
			this.pattern = p;
			if (this.on && this.box.why !== "other") KeptStore.pattern(this.name, p);
		},
		name: W.name,	/* a page with the originals' data keeps its own work: pages opened from files share one store, and another page's work would hide its songs */
		async open() {
			this.box = KeptStore.of(this.name, why => this.told(why));
			const { kept: k, journal } = await this.box.open(); this.at = KeptStore.patternSince(this.name, Math.max(k && k.at || 0, journal && journal.at || 0)) ?? (journal && journal.pat) ?? (k && k.pat) ?? null;
			if (!k) { if (journal) this.comeback = journal; return; }
			this.on = k.on !== false; this.gain = k.gain || 0; this.midi = !!k.midi; this.midiOut = k.midiOut || ""; this.wav = k.wav || null; midi.off = new Set(k.midiOff || []); midi.plays = k.midiPlays || "track"; zoom = k.zoom || 0;
			if (this.on) { this.setup = k.setup || null; this.state = k.state || null; this.comeback = journal; }
		},
		get settings() { return { gain: this.gain, midi: this.midi, midiOut: this.midiOut, midiOff: [...midi.off], midiPlays: midi.plays, wav: this.wav, zoom: zoomSet ? zoom : 0 }; },
		later() { clearTimeout(this.timer); this.timer = setTimeout(() => this.write(), 400); },
		/* what the page has of the journal; work: some of it is this visit's */
		lines(now) {
			const l = [...this.journal.values()].filter(e => now || !e.done);	/* done: in a state that is on its way into the store */
			return { journal: l.length ? { docs: l.map(({ kind, slot, doc, done }) => ({ kind, slot, doc, done })), pat: this.pattern } : null, work: l.some(e => !e.old) };
		},
		async write(work) {
			clearTimeout(this.timer); clearTimeout(this.soon); this.timer = this.soon = 0;
			if (!this.box || this.comeback || this.returning) return;	/* the last visit's journal goes on from the state that is there */
			const { journal, work: w } = this.lines(), done = [...this.journal].filter(([, e]) => e.done), owed = this.owed = !!work || !!this.owed; this.unsaved = true;
			const good = await this.box.put({ all: { on: this.on, pat: this.pattern !== this.patAsked ? this.pattern : null /* chosen while the state was on its way */, setup: this.on ? this.setup : null, state: this.on ? this.state : null, ...this.settings }, settings: this.settings, journal: this.on ? journal : null, work: owed || w });
			if (good) { this.unsaved = this.owed = false; for (const [k, e] of done) if (this.journal.get(k) === e) this.journal.delete(k); } else for (const [, e] of done) e.done = false;	/* not there: they stay in the journal, and the next state tries again */
			return this.done(good);
		},
		async note(now) {
			clearTimeout(this.soon); this.soon = 0; if (!this.box || !this.on || this.comeback || this.returning) return;
			const { journal, work } = this.lines(now); return this.done(await this.box.put({ journal, work, now }));
		},
		done(good) { if (good && this.on) this.says(""); return good; },
		/* why this machine's work is not kept ("": it is). Two editors of one page share the File menu's line: it says "kept" only when both are */
		says(why) {
			Doc.whys[W.name] = why; const l = Object.keys(Doc.whys).filter(n => Doc.whys[n]), one = P && l.length === 1 ? `your ${l[0]} work` : "your work";
			if (this.memory) page(this.memory);	/* KEEP MEMORY's word in the menu */
			const unkept = !l.length ? "" : Doc.whys[l[0]] === "other" ? `Another tab keeps ${one}, this one does not` : `This browser does not keep ${one}: save it in a file`, auto = unkept ? "" : clock();
			if (Doc.auto !== auto || Doc.unkept !== unkept) { Doc.auto = auto; Doc.unkept = unkept; Doc.tell(); }
		},
		/* the desk published a document: what it was is still in Now */
		change(m) {
			let global = null; if (m.kind === "global") { const n = m.slot ?? m.doc.slot ?? 0; global = this.globals[n]; this.globals[n] = m.doc; }	/* the Monomachine has eight, all read at the start */
			if (!this.on || this.comeback || !started) return;
			const slot = m.slot ?? m.doc.slot, D = Now.docs, w = D.workingKit, old = m.kind === "workingKit" ? w && w.slot === slot ? w.doc : null : m.kind === "global" ? global : (D[m.kind + "s"] || {})[slot];
			if (m.kind === "workingKit" && w && w.slot !== slot && !this.returning && this.journal.delete("workingKit:") && !this.soon) this.soon = setTimeout(() => this.note(), JOURNAL_MS);	/* another kit plays: the one before is saved (its own document) or given up */
			const key = m.kind + ":" + (m.kind === "workingKit" ? "" : slot ?? ""), e = this.journal.get(key); if (e && !m.pending) e.pend = false;	/* the machine has it: the next state does too */
			if (!old || JSON.stringify(old) === JSON.stringify(m.doc)) return;	/* read for the first time, or once more */
			this.journal.set(key, { kind: m.kind, slot, doc: m.doc, pend: !!m.pending, old: this.theirs(key, m.doc) });
			if (!this.returning && !this.soon) this.soon = setTimeout(() => this.note(), JOURNAL_MS);
		},
		/* while the last visit's documents go back in, a change is theirs until the document is what it was; what differs after that is the person's */
		theirs(key, doc) { if (!this.returning) return false; const t = this.returning.get(key), is = JSON.stringify(doc) === t; if (is) this.returning.delete(key + " "); return is || t === undefined || this.returning.has(key + " "); },
		samples(d) { const s = JSON.stringify([d.rom, d.ram]); if (this.slots && this.slots !== s && this.back && !this.comeback) { this.loose = true; this.ask(); } this.slots = s; },
		/* the documents of a page that was closed before the machine gave its state: back in, in the order they need each other */
		async bringBack(pattern) {
			const { docs } = this.comeback, D = () => Now.docs, wait = async (ok, n = 100) => { for (let i = 0; i < n && !ok(); i++) await new Promise(r => setTimeout(r, 50)); return !!ok(); };
			const send = c => new Promise(ok => { const id = this.id = (this.id || 9e8) + 1; this.answers.set(id, ok); setTimeout(() => ok({ ok: false }), 5000); toTheDesk([{ ...c, id }]); });
			const g = Date.now() * 100, order = ["global", "kit", "pattern", "song"]; this.returning = new Map(docs.flatMap(({ kind, slot, doc }) => { const k = kind + ":" + (kind === "workingKit" ? "" : slot ?? ""); return [[k, JSON.stringify(doc)], [k + " ", 1]]; }));
			try {
				for (const e of docs.filter(e => order.includes(e.kind)).sort((a, b) => order.indexOf(a.kind) - order.indexOf(b.kind))) {
					const there = () => e.kind === "global" ? D().global : (D()[e.kind + "s"] || {})[e.slot];
					if (!there() && e.kind !== "global") toTheDesk([{ op: "load", kind: e.kind, slot: e.slot }]);
					this.comeback = null;	/* from here on its documents are in this page's journal */
					if (await wait(there)) await send({ op: "set", kind: e.kind, doc: e.doc, g, force: true });
				}
				this.comeback = null;
				const w = docs.find(e => e.kind === "workingKit"), here = () => D().workingKit && D().workingKit.slot === w.slot;
				if (w) {
					await wait(() => Now.machine && Now.machine.pattern.current === pattern);
					/* only the kit of the pattern that plays: loading another one would give the pattern that kit */
					const own = () => { const p = D().patterns[pattern]; return !!p && p.kit === w.slot; };
					await wait(() => D().workingKit && D().patterns[pattern], 600);	/* a slow computer reads them for a while */
					if (!await wait(() => here() || !!D().workingKit && !own()) || !here() && own()) { await send(W.mono ? { op: "loadKit", k: w.slot, force: true } : { op: "kitLoad", k: w.slot, force: true }); await wait(here); }
					if (here()) await send({ op: "set", kind: "workingKit", doc: w.doc, g, force: true });
				}
			} finally { this.comeback = null; this.returning = false; this.ask(); }
		},
		globals: {}, answers: new Map(), slots: "", returning: false, id: 0,
		ask() { if (this.flying && performance.now() - this.askedAt < 20000) { this.again = true; return; } this.flying = true;	/* one at a time: an answer tells of which question it is only then */ this.askedAt = performance.now(); this.patAsked = this.pattern; for (const e of this.journal.values()) e.asked = !e.pend; this.asked = this.asked || this.loose; this.loose = false; toMachine([Uint8Array.of(KIND.getState)]); },
		tick() {
			if (!started || !this.on || this.comeback || this.returning) return;
			if (performance.now() - this.askedAt >= KEEP_MS) this.ask();
		},
		machine(bytes) {
			const same = this.state && this.state.length === bytes.length && this.state.every((b, i) => b === bytes[i]);
			this.state = bytes; this.flying = false;
			let gone = false, work = this.asked; this.asked = false;
			for (const e of this.journal.values()) if (e.asked) { e.done = gone = true; work ||= !e.old; }	/* this state has them */
			if (!same || this.unsaved || gone) this.write(work); else if (this.box && !this.box.why && !this.comeback) this.done(true);
			if (this.again) { this.again = false; this.ask(); } else for (const w of this.wanted.splice(0)) w();
		},
		/* work that no document shows: samples, waveforms, the machine's first content again */
		more() { if (!this.back || this.comeback || this.returning || !this.on) return; this.loose = true; this.ask(); },
		/* another content: a project, or a new one. Kept at once, for the state of it comes from the machine only later */
		replaced(state) {
			this.journal.clear(); this.comeback = null; this.loose = false; this.state = state.length ? state : null; this.slots = "";
			this.write(true); this.askedAt = performance.now();
		},
		told(why) {
			if (!why) return;
			this.says(why);
			if (why === "other") ask(`The ${W.name} is open in another tab, and that one keeps its work. What you change here is <b>not kept</b>.`, [
				["Keep this tab's work instead", "cream", async () => { const over = this.box.mine(); this.loose = true; this.ask(); await new Promise(ok => this.wanted.push(ok)); await this.write(true); over(); }],
				["Load the newest work", "", () => (P ? parent : window).location.reload()], ["Leave it", "", () => { }]]);
			else alertCard("This browser does not keep your work: its storage is full, or it is not allowed for this page. Save your work in a file before you close the page (File, Save).");
		}
	};
	const b64 = bytes => { let s = ""; for (let i = 0; i < bytes.length; i += 0x8000) s += String.fromCharCode(...bytes.subarray(i, i + 0x8000)); return btoa(s); };
	const from64 = s => Uint8Array.from(atob(s), c => c.charCodeAt(0));
	const stamp = () => { const d = new Date(), two = n => String(n).padStart(2, "0"); return `${d.getFullYear()}-${two(d.getMonth() + 1)}-${two(d.getDate())} ${two(d.getHours())}${two(d.getMinutes())}`; };
	const project = () => new Promise(ok => { Keep.wanted.push(() => ok({ machine: W.name, setup: Keep.setup, gain: Keep.gain, state: b64(Keep.state) })); Keep.ask(); });
	/* with both editors in one page a project has both machines: {machines: [each as in a project of one]} */
	async function projectBytes() {
		const all = P ? await Promise.all(P.apis().map(a => a.project())) : [await project()];
		return enc.encode(JSON.stringify({ format: FORMAT, ...(P ? { version: 2, machines: all } : { version: 1, ...all[0] }) }));
	}
	const newName = () => `${P ? "MD + MM" : W.name} ${stamp()}${EXT}`;
	/* the project file that is open: one for both editors of a page. Where the browser can, Save writes into it again; elsewhere every
	   Save is a download */
	const clock = () => { const d = new Date(), two = n => String(n).padStart(2, "0"); return `${two(d.getHours())}:${two(d.getMinutes())}`; };
	const Doc = P ? P.doc : { name: "", handle: null, saved: "", auto: "", say: "", unkept: "", whys: {}, n: 0, tell: () => tellFiles() };
	const tellFiles = () => page({ type: "files", name: Doc.name, saved: Doc.saved, auto: Doc.auto, unkept: Doc.unkept, say: Doc.say, n: Doc.n, wav: true });
	const KIND_OF_FILE = [{ description: "mdmm project", accept: { "application/x-mdmm-project": [EXT] } }];
	/* a file of the person's choice; undefined: they closed the window; null: this browser has no such window here */
	async function chosen(how, options) {
		if (!window[how]) return null;
		try { const h = await window[how](options); return Array.isArray(h) ? h[0] : h; }
		catch (e) { if (e && e.name === "AbortError") return undefined; return null; }
	}
	/* false: the person closed the window */
	async function saveProject(as) {
		let h = as === true ? null : Doc.handle;
		/* what needs the click comes before the machines are asked for their state */
		if (h && h.requestPermission && await h.requestPermission({ mode: "readwrite" }) !== "granted") h = null;
		if (!h) h = await chosen("showSaveFilePicker", { suggestedName: Doc.name || newName(), types: KIND_OF_FILE });
		if (h === undefined) return false;
		const bytes = await projectBytes();
		let name = Doc.name && as !== true ? Doc.name : newName();
		if (h) { const w = await h.createWritable(); await w.write(bytes); await w.close(); name = h.name; }
		else saveAs(name, bytes);
		Object.assign(Doc, { name, handle: h, saved: clock(), say: h ? `Saved ${name}` : `Saved ${name} in your downloads`, n: Doc.n + 1 }); Doc.tell();
		return true;
	}
	/* ---------- Export as WAV: the sheet is the page's (skins/shared/deskFiles.js), the sound mdmmRender.js makes ---------- */
	const Now = { docs: { patterns: {}, kits: {}, songs: {}, global: null, workingKit: null, sources: {} }, machine: null };	/* what the desk published */
	const hears = m => {
		if (m.type === "reset") { Keep.globals = {}; if (!Keep.comeback && !Keep.returning) { Keep.journal.clear(); Keep.more(); } Now.docs = { patterns: {}, kits: {}, songs: {}, global: null, workingKit: null, sources: {} }; }
		else if (m.type === "machine") { Now.machine = m.doc; Keep.follow(m.doc); }
		else if (m.type === "doc" && typeof storeDoc === "function") { Keep.change(m); storeDoc(Now.docs, m); }
		else if (m.type === "samples") Keep.samples(m.doc);
		else if (m.type === "result" && m.ok && /^wave(Load|Rename|Copy|Erase|Undo)$/.test(m.op)) { Keep.more(); setTimeout(() => Keep.more(), 3000); }	/* the machine takes them a moment later */
		else if (m.type === "result" && Keep.answers.has(m.id)) { Keep.answers.get(m.id)(m); Keep.answers.delete(m.id); }
		else if (m.type === "machineMemory") { Keep.memory = { ...m, saved: true, note: "" }; if (Keep.box && Keep.box.why) { m.saved = false; m.note = Doc.unkept; } }
	};
	const songOf = () => { const g = Now.machine && Now.machine.song; return g && g.current != null ? g.current : 0; };
	const wavFacts = () => { const d = Now.machine || {}; return { name: W.mono ? "MM" : "MD", mono: W.mono, bpm: (W.mono ? d.tempo : (Now.docs.global || {}).tempo) || 120, gain: Keep.gain <= -60 || MutePads.face?.quiet() ? 0 : Math.pow(10, Keep.gain / 20),
		pattern: d.pattern && d.pattern.current != null ? d.pattern.current : 0, song: songOf(), inSong: !!(W.mono ? d.song && d.song.songMode : d.songMode) }; };
	/* with what the machine holds now, unsaved work too */
	async function wavPart(song) {
		const n = songOf();
		if (song && !Now.docs.songs[n]) { toTheDesk([{ op: "load", kind: "song", slot: n }]); for (let i = 0; i < 80 && !Now.docs.songs[n]; i++) await new Promise(ok => setTimeout(ok, 25)); }
		await new Promise(ok => { Keep.wanted.push(ok); Keep.ask(); });
		const docs = Now.docs; return { ...wavFacts(), state: Keep.state, rows: (docs.songs[n] || { rows: [] }).rows, patterns: p => docs.patterns[p] };
	}
	const sides = () => P ? P.apis() : [api];
	let making = null;	/* the export under way: its way to give it up */
	function wavSheet() {
		const all = sides().map(a => a.wavFacts()), me = P ? P.i : 0, title = what => Render.title({ what, lead: me, machines: all });
		page({ type: "fileMenu", do: "wav", names: all.map(m => m.name), pattern: title("pattern"), song: title("song"), first: all[me].inSong ? "song" : "pattern", last: Keep.wav });
	}
	async function wavMake(m) {
		if (making) making.abort();
		const mine = making = new AbortController(), said = x => { if (making === mine) page({ type: "fileMenu", do: "wavPart", ...x }); };
		for (const a of sides()) a.wavChoice({ times: m.times, apart: m.apart, ends: m.ends });
		try {
			const machines = await Promise.all(sides().map(a => a.wavPart(m.what === "song"))), original = await originalBytes.catch(() => null);
			const wasm = await (P ? P.module() : wasmBytes.then(b => WebAssembly.compile(b)));
			const made = await Render.wav({ create: W.create || createMdmm, wasm, original, machines, extras: Extras.on, lead: P ? P.i : 0, what: m.what, times: m.times, apart: m.apart && machines.length > 1, end: m.ends[m.what] }, part => said({ part }), mine.signal);
			for (const f of made) saveAs(f.name, f.bytes);
			said({ end: true, note: `${made.map(f => f.name).join(" and ")} in your downloads` });
		} catch (e) { if (!e || e.name !== "AbortError") said({ end: true, note: e && e.message || String(e) }); }
		if (making === mine) making = null;
	}
	async function files(what, m) {
		switch (what) {
		case "wav": wavSheet(); return true;
		case "wavMake": wavMake(m); return true;
		case "wavStop": if (making) making.abort(); making = null; return true;
		case "save": return saveProject();
		case "saveAs": return saveProject(true);
		case "open": {
			const h = await chosen("showOpenFilePicker", { types: KIND_OF_FILE });
			if (h) await openProject(await h.getFile(), false, h);
			else if (h === null) pick(EXT, openProject);
			return h !== undefined;
		}
		case "new":
			ask(`A new project starts ${P ? "both machines" : `the ${W.name}`} as on the first day, with the songs that come with it. Your patterns, kits, songs and samples are gone then, and Undo can't bring them back.`, [
				["Save them first", "cream", async () => { if (await saveProject()) fresh(); }], ["Start new", "danger", fresh], ["Cancel", "", () => { }]]);
			return true;
		case "forget": Object.assign(Doc, { name: "", handle: null, saved: "" }); Doc.tell(); return true;
		}
		throw new Error("Unknown file command");
	}
	function fresh() {
		for (const a of P ? P.apis() : [{ load }]) a.load({ state: "", setup: {} });
		Object.assign(Doc, { name: "", handle: null, saved: "", say: "New project", n: Doc.n + 1 }); Doc.tell();
	}
	/* a project takes the place of everything the machine holds, and Undo doesn't bring that back: asked first */
	function replaces(file, names, open) {
		const text = document.createElement("i"); text.textContent = file.name;
		ask(`<b>${text.innerHTML}</b> replaces all patterns, kits and songs of the ${names.join(" and the ")}. Undo can't bring them back.`, [
			["Save them first", "cream", async () => { if (await saveProject()) open(); }], ["Replace", "danger", open], ["Cancel", "", () => { }]]);
	}
	async function openProject(file, sure, handle) {
		let p = null;
		try { p = JSON.parse(await file.text()); if (p.format !== FORMAT) p = null; } catch (_) { p = null; }
		if (!p) { alertCard(`${file.name} is not a project of this browser version.`); return; }
		const all = p.machines || [p];
		for (const x of all) if (x.machine === W.name || P && P.names.includes(x.machine)) {
			let good = false;
			try { const state = from64(x.state); good = !!desk._mdmm_state_whole(P ? P.names.indexOf(x.machine) : W.mono ? 1 : 0, put(state)); } catch (_) { /* not even text */ }
			if (!good) { alertCard(`${file.name} is damaged and was not opened. Your work is as it was.`); return; }
		}
		/* Save writes both machines: not into a file that came with one */
		const whole = !P || P.names.every(n => all.some(x => x.machine === n));
		const go = (names, load) => {
			const open = () => { load(); Object.assign(Doc, { name: whole ? file.name : "", handle: whole && handle || null, saved: "", say: `Opened ${file.name}`, n: Doc.n + 1 }); Doc.tell(); };
			if (sure === true) open(); else replaces(file, names, open);
		};
		if (P) { const names = P.names.filter(n => all.some(x => x.machine === n)); if (names.length) go(names, () => P.load(all)); else P.load(all); return; }
		const own = all.find(x => x.machine === W.name);
		if (!own) { alertCard(`${file.name} is a ${p.machine} project. Open it in the ${p.machine} page.`); return; }
		go([W.name], () => load(own));
	}
	function load({ state: packed, setup, gain }) {
		const state = from64(packed);
		if (typeof gain === "number") volume(gain);	/* a file from before has none: MAIN stays */
		desk._mdmm_desk_setup(put(enc.encode(JSON.stringify(setup || {})))); Keep.setup = setup || {};	/* a file without one: none, as New */
		toMachine([withKind(KIND.setState, state)]);
		Keep.replaced(state);
		step();
	}

	/* ---------- zoom and the right-click menu ---------- */
	const ZOOMS = [0.5, 0.6, 0.67, 0.75, 0.8, 0.9, 1, 1.1, 1.25, 1.5, 1.75, 2];
	const WIDTH = 1280, HEIGHT = 720;	/* the smallest window the page is laid out for */
	let zoom = 0, zoomSet = false;
	/* in the page with both editors the frame is made larger and scaled down as a whole: the page sees a window of its
	   own size, so what it measures, places and draws needs to know nothing of the zoom. A page alone zooms itself (CSS) */
	const frame = (() => { try { return window.frameElement?.dataset.zooms === "1" ? window.frameElement : null; } catch { return null; } })();
	const room = () => frame ? [frame.parentElement.clientWidth, frame.parentElement.clientHeight - frame.offsetTop] : [innerWidth, innerHeight];
	const showZoom = () => {
		if (!frame) page({ type: "zoom", zoom });
		else if (frame.style.getPropertyValue("--zoom") !== String(zoom)) frame.style.setProperty("--zoom", String(zoom));
	};
	function fit() { if (!zoomSet) { const [w, h] = room(); zoom = Math.max(0.5, Math.min(1, w / WIDTH, frame ? h / HEIGHT : 1)); showZoom(); } }
	function zoomBy(n) {
		if (!n) { zoomSet = false; fit(); }
		else {
			const up = ZOOMS.find(z => z > zoom + 0.005), down = [...ZOOMS].reverse().find(z => z < zoom - 0.005);
			zoom = (n > 0 ? up : down) || zoom; zoomSet = true; showZoom();
		}
		Keep.later();
	}
	addEventListener("resize", fit);
	let picks = [], original = false;	// original: this page holds the originals' data
	function openMenu() {
		const items = [];
		picks = [];
		const add = (id, label, run, key) => { items.push({ kind: "action", id, label, key: key || "", enabled: true, checked: false, n: picks.length }); picks.push(run); };
		const line = () => items.push({ kind: "separator" });
		const run = what => () => files(what).catch(e => alertCard(`Not done: ${e && e.message || e}`));
		add("project-new", "New project…", run("new"));
		add("project-open", "Open project…", run("open"));
		add("project-save", "Save", run("save"));
		add("project-save-as", "Save as…", run("saveAs"));
		add("project-wav", "Export as WAV…", run("wav"));
		line();
		if (P) {
			add("pair-other", `Go to the ${P.names[1 - P.i]}`, () => P.other(), "`");
			add("pair-sync", "Machinedrum and Monomachine in sync", () => P.setSync(!synced));
			items[items.length - 1].checked = synced;
			line();
		}
		add("audio", "Audio / MIDI…", () => page({ type: "openAudio" }), ",");
		line();
		add("zoom-in", "Larger", () => zoomBy(1));
		add("zoom-out", "Smaller", () => zoomBy(-1));
		add("zoom-fit", "Fit the window", () => zoomBy(0));
		page({ type: "editorMenu", menu: 1, title: `${W.name} Editor, browser version ${W.edition || W.version}`, items });
	}

	/* ---------- a browser in which the machine does not run before the first click or key: the start-up screen waits for one ---------- */
	const NOTE = "Your work is kept in this browser. Right-click the page to save or open a project.", GATE_MS = 5000;
	let waiting = false;
	function gate() {
		waiting = true;
		Boot.gate({ machine: W.name, note: NOTE, start: async () => { waiting = false; await ctx.resume(); } });
	}

	/* ---------- both editors in one page (pair/pair.js): the sync's settings, the key to the other tab, files with both machines ---------- */
	let synced = false, option = null;
	function inPair() {
		/* the hidden editor may not take the keyboard. inert alone does not hold it: focus() on a page that cannot have it still
		   moves the browser's own focus into this frame, and no event tells of it */
		const focus = HTMLElement.prototype.focus;
		HTMLElement.prototype.focus = function (o) { P.inFront ? focus.call(this, o) : P.back(); };
		const all = window.focus;
		window.focus = () => { P.inFront ? all.call(window) : P.back(); };
		/* the engine menu's setting */
		const sel = $("#engsel"), o = option = document.createElement("option");
		o.value = "pairSync"; ENGINE_MENU.find(g => g[0] === "Settings")[1].push("pairSync");
		/* the pages take out what they do not know when they draw the list of engines */
		const put = () => { if (!o.isConnected) sel.appendChild(o); };
		put(); new MutationObserver(put).observe(sel, { childList: true });
		addEventListener("change", e => {
			if (e.target !== sel || sel.value !== "pairSync") return;
			e.stopImmediatePropagation(); sel.value = "own"; P.setSync(!synced);
		}, true);
		addEventListener("keydown", e => {
			if (e.key !== "`" || e.metaKey || e.ctrlKey || e.altKey || e.repeat || e.target.closest("input,textarea,select") || waiting) return;
			e.preventDefault(); e.stopImmediatePropagation(); P.other();
		}, true);
		new MutationObserver(drawSync).observe(document.body, { childList: true });	/* the TEMPO window comes and goes */
		const host = Syx.host, save = host.exportSave, go = host.start;
		host.exportSave = async req => {
			if (!bothOut()) { save(req); return; }
			const note = await P.exportBoth(req);
			if (typeof toast === "function") toast(note);
		};
		host.start = (kinds, skip, o = {}) => { P.importBoth(!!o.checkOnly); go(kinds, skip, o); };
		new MutationObserver(drawFiles).observe($("#syxpop"), { childList: true, attributes: true, attributeFilter: ["hidden", "class"] });
		document.addEventListener("click", e => {
			const b = e.target.closest && e.target.closest("#syxpop [data-both],#syxpop [data-part],#syxpop [data-syxgo=close]"); if (!b) return;
			if (b.dataset.both) { outBoth = b.dataset.both === "1"; drawFiles(); }
			else if (b.dataset.part) P.show(1 - P.i);
			else if ($("#syxpop").classList.contains("syx-preview")) P.dropFiles();	/* Cancel is for both parts */
		}, true);
		document.addEventListener("change", e => { if (e.target.id === "bothparts") P.files.both = e.target.checked; }, true);
	}
	/* the TEMPO window's line, under where the tempo comes from */
	function drawSync() {
		const pop = $("#tempopop"); if (!pop) return;
		let e = pop.querySelector(".pairsync");
		if (!e) {
			e = document.createElement("div"); e.className = "tr pairsync";
			e.innerHTML = `<span class="ilab">MD + MM</span><span class="seg" role="group" aria-label="Machinedrum and Monomachine in sync"><button type="button" data-sync="1">In sync</button><button type="button" data-sync="0">Apart</button></span><span class="note"></span>`;
			e.addEventListener("click", x => { const b = x.target.closest("[data-sync]"); if (b && (b.dataset.sync === "1") !== synced) P.setSync(b.dataset.sync === "1"); });
			pop.querySelector(".tsync").after(e);
		}
		for (const b of e.querySelectorAll("[data-sync]")) b.setAttribute("aria-pressed", String((b.dataset.sync === "1") === synced));
		e.querySelector(".note").textContent = synced ? "one tempo, start, pattern" : "each on its own";
	}
	/* EXPORT SYSEX: this machine or both, both at first while they are in sync. IMPORT SYSEX of a file with both: what the other tab does with its part */
	let outBoth = null;
	const bothOut = () => outBoth == null ? synced : outBoth;
	function drawFiles() {
		const pop = $("#syxpop"); if (!pop || pop.hidden) return;
		let e = pop.querySelector(".webboth"), html = "";
		if (pop.classList.contains("syx-export")) {
			html = `<b>Machines</b><span class="btnrow" role="group" aria-label="Machines">${[[1, "Both in one file"], [0, W.name]].map(([v, t]) => `<button type="button" data-both="${v}" aria-pressed="${bothOut() === !!v}"><i class="led${bothOut() === !!v ? " on" : ""}"></i>${t}</button>`).join("")}</span>`
				+ (bothOut() ? `<span class="note">The same choice from the ${P.names[1 - P.i]}. Each real machine takes its own part.</span>` : "");
			if (!e) { e = document.createElement("div"); e.className = "sxnow webboth"; pop.querySelector(".syxhead").after(e); }
		} else {
			const text = P.files && P.files.text(1 - P.i);
			if (text) {
				const before = pop.classList.contains("syx-preview");
				html = `<b>Also in this file</b><label>${before ? `<input type="checkbox" id="bothparts"${P.files.both ? " checked" : ""}> ` : ""}<strong>${P.names[1 - P.i]}:</strong><span>${text}</span></label><button type="button" data-part="1">Show</button>`;
				if (!e) { e = document.createElement("div"); e.className = "sxnow webboth"; pop.querySelector(".syxfoot").before(e); }
			} else if (e) { e.remove(); return; }
		}
		if (e && e.shown !== html) { e.shown = html; e.innerHTML = html; }
	}
	/* the file the desk writes for this export, instead of a download: {name, bytes, leftOut: what the file has no place for},
	   or null when it has nothing to write. The desk's word follows its file */
	const exportSyx = req => new Promise(ok => {
		const end = r => { clearTimeout(t); written = null; ok(r); }, t = setTimeout(() => end(null), 60000);
		let file = null;
		written = (name, bytes, said) => { if (!said) file = { name, bytes }; else end(file && said.ok ? { ...file, leftOut: said.leftOut || "" } : null); };
		toTheDesk([{ op: "syxExport", ...req }]);
	});
	const api = {
		post: m => toTheDesk([m]),
		extras,
		page: m => window.gm.recv(m),
		hold() { held = []; },
		held() { const h = held; held = null; return h; },
		packets(d) { if (node) node.port.postMessage(d, (d.packets || d).map(p => p.buffer)); },
		midi() { if (midi.state === "new") askMidi(); },
		shown(on) { if (on && zoom) showZoom(); },
		synced(on) { synced = on; if (option) option.textContent = "MD + MM SYNC: " + (on ? "ON" : "OFF"); drawSync(); drawFiles(); },
		/* files of both machines */
		openSyx: (name, bytes) => fileToDesk("syx", 0, name, bytes), alert: text => alertCard(text),
		exportSyx, project, load, saveAs, wavFacts, wavPart, wavChoice(c) { Keep.wav = c; Keep.later(); }, files, tellFiles, get beat() { return Beat; }, get mutes() { return MutePads; }, away(on) { MutePads.face?.away(on); }, get click() { return DeskClick; }, get sounds() { return typeof Presets !== "undefined" && Presets.there() ? Presets : SoundPick; }, get shelf() { return Shelf; },
		filesChanged: () => drawFiles(),
		startImport(check) { const b = $(`#syxpop [data-syxgo="${check ? "verify" : "start"}"]`); if (b && !b.disabled) b.click(); },
		closeImport() { const b = $('#syxpop:not([hidden]) .btnrow [data-syxgo="close"]'); if (b) b.click(); }
	};

	/* ---------- the card for what went wrong ---------- */
	let card = null;
	for (const type of ["keydown", "keyup"])
		addEventListener(type, e => { if (card && !card.hidden && !card.contains(e.target)) { e.stopImmediatePropagation(); e.preventDefault(); } }, true);
	function alertCard(text) {
		if (!card) {
			card = document.createElement("div");
			card.className = "webcard"; card.setAttribute("role", "alertdialog"); card.setAttribute("aria-label", W.name + " Editor");
			document.body.appendChild(card);
		}
		card.hidden = false;
		card.innerHTML = `<div><h1></h1><p class="bad"></p><button type="button">OK</button></div>`;
		card.querySelector("h1").textContent = W.name + " Editor"; card.querySelector("p").textContent = text;
		const b = card.querySelector("button"); b.onclick = () => { card.hidden = true; }; b.focus();
	}
	function fail(text) {
		console.error("[desk]", text);
		alertCard(String(text));
		const b = card.querySelector("button"); b.textContent = "LOAD AGAIN"; b.onclick = () => location.reload();
	}

	/* ---------- the start ---------- */
	const wasmBytes = W.wasm(), originalBytes = W.original();
	originalBytes.catch(() => { });	/* the start says it */
	async function boot() {
		original = !!await originalBytes.catch(() => null);
		if (original) Keep.name += " original";
		await Keep.open();
		zoomSet = zoom > 0;
		const module = await (P ? P.module() : wasmBytes.then(b => WebAssembly.compile(b)));
		const m = await (W.create || createMdmm)({ instantiateWasm: (imports, done) => { WebAssembly.instantiate(module, imports).then(i => done(i, module)); return {}; } });
		const data = await originalBytes.catch(() => null);
		if (data) m._mdmm_original(into(m, new Uint8Array(data)));	/* the sound sets of a new beat */
		m._mdmm_desk_start(W.mono ? 1 : 0);
		desk = m;
		if (Keep.setup) desk._mdmm_desk_setup(put(enc.encode(JSON.stringify(Keep.setup))));
		if (Keep.gain) volume(Keep.gain);
		extras(Extras.on);
		for (const batch of toDesk.splice(0)) window.gmDev(batch);
		zoomSet ? showZoom() : fit();
		setInterval(step, STEP_MS);
		setInterval(() => Keep.tick(), 1000);
		if (Keep.midi) askMidi();
		const patient = setTimeout(() => { if (!told && ctx && ctx.state !== "running" && !(card && !card.hidden)) gate(); }, GATE_MS);
		start().catch(e => { clearTimeout(patient); fail(e && e.message || String(e)); });
	}
	addEventListener("DOMContentLoaded", () => {
		for (const o of document.querySelectorAll('#engsel option[value="rom"], #engsel option[value="hw"], #engsel option[value="plusDrive"]')) o.remove();
		/* no ROM here: the words for the start, and the start-up picture of our own engine from the first moment */
		if (typeof LIFE !== "undefined") { LIFE.loading.label = "LOADING"; LIFE.booting.label = LIFE.animating.label = "STARTING"; }
		if (typeof ENG !== "undefined") { ENG.loading[0] = "LOADING"; ENG.boot[0] = "STARTING"; }
		const update = Boot.update;
		Boot.update = o => update({ ...o, own: true });
		Boot.update({ state: "loading", machine: W.name });
		if (P) { inPair(); P.join(api); }
		boot().catch(e => fail(e && e.message || String(e)));
		window.gm && watch();
	});
	/* what of the machine this script needs to know: whether it plays */
	function watch() {
		const recv = window.gm.recv.bind(window.gm);
		window.gm.recv = (messages, seq) => {
			for (const m of messages) { if (m.type === "telemetry") Keep.playing = !!m.playing; hears(m); }
			recv(messages, seq);
		};
	}
	/* a finger held still on a step (a tablet) opens the step's menu, as the right button does. So a finger's press on the
	   steps waits until it moves (paints from where it began), lifts (a tap) or has been held; Safari on an iPad sends no
	   contextmenu, and without the wait the press has already taken the step away. */
	(() => {
		const HOLD_MS = 450, HOLD_MOVE = 8;
		let held = null, eatClick = false;
		const again = (type, e, more) => new PointerEvent(type, { bubbles: true, cancelable: true, composed: true, pointerId: e.pointerId, pointerType: e.pointerType,
			isPrimary: e.isPrimary, clientX: e.clientX, clientY: e.clientY, screenX: e.screenX, screenY: e.screenY, button: 0, buttons: 1, ...more });
		/* the step there now: a row drawn again meanwhile has new ones */
		const under = e => document.elementFromPoint(e.clientX, e.clientY) || document.body;
		const stop = e => { e.preventDefault(); e.stopImmediatePropagation(); };
		function press() { const h = held; held = null; if (h && !h.menu) { clearTimeout(h.timer); under(h.e).dispatchEvent(again("pointerdown", h.e)); } }
		function menu() {
			if (!held || held.menu) return;
			clearTimeout(held.timer); held.menu = eatClick = true;
			under(held.e).dispatchEvent(again("contextmenu", held.e, { button: 2, buttons: 2 }));
		}
		addEventListener("pointerdown", e => {
			if (!e.isTrusted || e.pointerType !== "touch") return;
			eatClick = false;
			if (held) { if (held.menu) held = null; else press(); return; }
			if (!e.isPrimary || !e.target.closest?.("#seq .st, #seq canvas.roll, #seq .tlane [data-s]")) return;
			stop(e);
			held = { e, timer: setTimeout(menu, HOLD_MS) };
		}, true);
		addEventListener("pointermove", e => {
			if (!held || !e.isTrusted || e.pointerId !== held.e.pointerId) return;
			if (held.menu || Math.hypot(e.clientX - held.e.clientX, e.clientY - held.e.clientY) < HOLD_MOVE) { stop(e); return; }
			press();
		}, true);
		addEventListener("pointerup", e => {
			if (!held || !e.isTrusted || e.pointerId !== held.e.pointerId) return;
			if (held.menu) { stop(e); held = null; } else press();
		}, true);
		addEventListener("pointercancel", e => {
			if (held && e.pointerId === held.e.pointerId) { clearTimeout(held.timer); held = null; }
		}, true);
		/* Chrome's own long press: the same menu, once */
		addEventListener("contextmenu", e => { if (e.isTrusted && (held || eatClick)) { stop(e); menu(); } }, true);
		addEventListener("click", e => { if (e.isTrusted && eatClick) { eatClick = false; stop(e); } }, true);
	})();
	/* the journal at once, for a tab that is closed has no time; a tab only left alone gets the whole state too */
	const leave = () => { if (started && Keep.on && (Keep.soon || Keep.journal.size)) Keep.note(true); if (Keep.timer) Keep.write(); };
	addEventListener("visibilitychange", () => { if (!document.hidden) return; leave(); if (started && Keep.on && !Keep.comeback && !Keep.returning) Keep.ask(); });
	addEventListener("pagehide", () => { leave(); out.quiet(); });
	window.mdmmWeb = { get state() { return { waiting, started, playing: Keep.playing, kept: Keep.state ? Keep.state.length : 0, zoom, audio: ctx && ctx.state }; }, saveProject, openProject };
})();
