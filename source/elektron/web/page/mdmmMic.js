"use strict";
/* Recording in the browser version: the microphone or the chosen sound input becomes a take with its silence left out. The Sampler page
   (mdmmSampler.js) has the keys, keeps the takes and sends them to a slot. Taken over from the phone page (phone/phoneSampler.js).
     SampleMic.connect({ctx(), worklet(ctx, code), load(slot, name, bytes), rom(i)})  mdmmWeb.js: the page's sound, the way into the desk, the machine's own samples
     SampleMic.on = f          called when something changed (state) and while it records
     start(), stop()           a take is {pcm, from, to, rate?, plain?}, mono: SampleMic.took(take)
     load(slot, name, take)    into a slot, the way of Load a file: a promise of the desk's last sampleLoad message
     hear(take, done), hush()  a take as it will be
     trim, piece, wav, move    pure, for the test */
const SampleMic = (() => {
	const RATE = 44100, MOST = 20, LEAST = 441, clamp = (v, a, z) => Math.max(a, Math.min(z, v));
	let host = null, state = "", bad = "", turn = 0, level = 0, time = 0, done = null, sent = null, input = "", inputs = [], heard = null, parts = [], rate = RATE;
	const api = { on: () => { }, took: () => { } }, draw = () => api.on();
	/* ---- the take (pure) ---- */
	/* from where it is first heard to where it is last heard, no longer than fits; null: nothing was heard */
	function trim(pcm, most) {
		const W = 220, peaks = []; let top = 0;	/* 5 ms */
		for (let i = 0; i < pcm.length; i += W) { let m = 0; for (let j = i; j < Math.min(pcm.length, i + W); j++) m = Math.max(m, Math.abs(pcm[j])); peaks.push(m); top = Math.max(top, m); }
		if (top < .002) return null;
		const loud = v => v > top * .06, from = Math.max(0, peaks.findIndex(loud) - 1) * W, end = (peaks.length - [...peaks].reverse().findIndex(loud) + 8) * W;
		return { from, to: Math.min(pcm.length, Math.max(from + LEAST, end), from + Math.max(LEAST, Math.floor(most))) };
	}
	/* what goes to the machine: the piece, as loud as it can be (plain: as it is), without a click where it was cut */
	function piece({ pcm, from, to, plain }) {
		const x = pcm.slice(from, to), n = x.length, f = Math.max(1, Math.min(88, n >> 2)); let top = 0; for (const v of x) top = Math.max(top, Math.abs(v));
		const g = plain ? 1 : Math.min(.95 / Math.max(top, 1e-5), 50), cut = !plain || to < pcm.length; for (let i = 0; i < n; i++) x[i] *= g * Math.min(1, from ? i / f : 1, cut ? (n - 1 - i) / f : 1); return x;
	}
	/* own: a slot's own samples go back as they were, with their loop {start, end} or null (mdSamples.cpp) */
	function wav(x, rate = RATE, own) {
		const b = new ArrayBuffer(44 + x.length * 2 + (own === undefined ? 0 : 16)), v = new DataView(b), s = (o, t) => { for (let i = 0; i < t.length; i++) v.setUint8(o + i, t.charCodeAt(i)); };
		s(0, "RIFF"); v.setUint32(4, b.byteLength - 8, true); s(8, "WAVEfmt "); v.setUint32(16, 16, true); v.setUint16(20, 1, true); v.setUint16(22, 1, true); v.setUint32(24, rate, true); v.setUint32(28, rate * 2, true); v.setUint16(32, 2, true); v.setUint16(34, 16, true); s(36, "data"); v.setUint32(40, x.length * 2, true);
		for (let i = 0; i < x.length; i++) v.setInt16(44 + i * 2, clamp(Math.round(x[i] * 32768), -32768, 32767), true); if (own !== undefined) { const o = 44 + x.length * 2; s(o, "mdmm"); v.setUint32(o + 4, 8, true); v.setUint32(o + 8, own ? own.start : 0, true); v.setUint32(o + 12, own ? own.end : 0, true); } return new Uint8Array(b);
	}
	/* an end to a new place. The piece is never longer than what fits: the other end comes along */
	function move(t, end, at, most) {
		const n = t.pcm.length, least = Math.min(LEAST, n); most = Math.max(least, Math.floor(most)); at = Math.round(at);
		if (end) { t.to = clamp(at, least, n); t.from = clamp(t.from, Math.max(0, t.to - most), t.to - least); } else { t.from = clamp(at, 0, n - least); t.to = clamp(t.to, t.from + least, Math.min(n, t.from + most)); }
	}
	/* ---- recording ---- */
	async function start() {
		if (state) return;
		if (!(navigator.mediaDevices && navigator.mediaDevices.getUserMedia)) { bad = "This browser gives the page no microphone here. The page has to be opened over https."; draw(); return; }
		const mine = ++turn; state = "ask"; bad = ""; parts = []; time = level = 0; hush(); draw();
		let stream = null, ctx = null, took = null;
		const off = async () => { if (stream) stream.getTracks().forEach(t => { t.onended = null; t.stop(); }); if (ctx) await ctx.close().catch(() => { }); stream = ctx = null; };
		try {
			if (V.playing) cmd("stop", {});	/* or the microphone hears the beat from the speakers */
			/* without the browser's work for calls: it takes music for noise */
			const plain = { echoCancellation: false, noiseSuppression: false, autoGainControl: false };
			stream = await navigator.mediaDevices.getUserMedia({ audio: input ? { ...plain, deviceId: { exact: input } } : plain });
			if (mine !== turn) { await off(); return; }
			ctx = new AudioContext();	/* the input's own rate: not every browser joins two */
			await ctx.resume();
			rate = ctx.sampleRate; const most = MOST * rate; let n = 0, shown = 0;
			const hear = x => {
				if (state !== "on" || mine !== turn) return;
				parts.push(x); n += x.length; for (const v of x) level = Math.max(level, Math.abs(v));
				if (n - shown > ctx.sampleRate / 20) { shown = n; time = n / rate; draw(); level *= .8; }
				if (n >= most) stop();
			};
			let node;
			try {
				const text = `registerProcessor("mdmm-mic",class extends AudioWorkletProcessor{process(i){const x=i[0];if(x&&x[0]){const o=new Float32Array(x[0]);if(x.length>1)for(let n=0;n<o.length;n++)o[n]=(o[n]+x[1][n])/2;this.port.postMessage(o,[o.buffer]);}return true;}})`;
				await host.worklet(ctx, text);
				node = new AudioWorkletNode(ctx, "mdmm-mic", { numberOfInputs: 1, numberOfOutputs: 1 }); node.port.onmessage = e => hear(e.data);
			} catch (_) { node = ctx.createScriptProcessor(2048, 1, 1); node.onaudioprocess = e => hear(new Float32Array(e.inputBuffer.getChannelData(0))); }
			ctx.createMediaStreamSource(stream).connect(node); node.connect(ctx.destination);	/* it gives silence; without an end nothing would ask it */
			await look();
			if (mine !== turn) { await off(); return; }
			level = 0; state = "on"; draw();
			/* until the key, the longest length, or an input that goes away */
			await new Promise(ok => { done = ok; stream.getTracks().forEach(t => { t.onended = ok; }); });
			done = null; state = "busy"; draw(); await off();
			const all = new Float32Array(n); let at = 0; for (const x of parts) { all.set(x, at); at += x.length; }
			const pcm = await even(all.subarray(0, Math.max(0, n - Math.round(rate * .06))), rate), ends = trim(pcm, MOST * RATE);	/* without the click on Stop */
			if (ends) took = { pcm, ...ends };
			else bad = pcm.length ? "Nothing was heard. Check the input and its level, then record again." : "That was too short. Record again.";
		} catch (e) {
			await off(); if (mine !== turn) return;	/* given up, and perhaps asked again: that one goes on */
			done = null;
			const no = e && e.name;
			if (no === "OverconstrainedError") input = "";
			bad = no === "NotAllowedError" || no === "SecurityError" ? "The microphone is not allowed for this page. Allow it in the browser (beside the address), then click Record again."
				: no === "NotFoundError" || no === "OverconstrainedError" ? "That sound input is not there. Connect one, then click Record again." : "The input did not start. Close other programs that use it, then click Record again.";
			if (!/^(NotAllowed|NotFound|Overconstrained)Error$/.test(no)) console.warn("[desk] microphone:", e);
		}
		state = ""; if (took) api.took(took); draw();
	}
	/* the inputs by name: a browser gives the names once the microphone was allowed */
	async function look() { inputs = (await navigator.mediaDevices?.enumerateDevices().catch(() => []) || []).filter(d => d.kind === "audioinput" && d.deviceId && d.deviceId !== "default" && d.label); }
	function stop() { if (done) done(); else if (state === "ask") { turn++; state = ""; draw(); } }
	async function even(x, rate) {
		if (rate === RATE || !x.length) return x;
		const o = new OfflineAudioContext(1, Math.max(1, Math.ceil(x.length * RATE / rate)), RATE), b = o.createBuffer(1, x.length, rate), s = o.createBufferSource();
		b.copyToChannel(x, 0); s.buffer = b; s.connect(o.destination); s.start(); return (await o.startRendering()).getChannelData(0);
	}
	/* ---- heard as it will be ---- */
	function hush() { if (heard) { heard.onended = null; try { heard.stop(); } catch (_) { /* it is over */ } } heard = null; }
	function hear(take, over) {
		hush(); const ctx = host.ctx(), x = piece(take); if (!ctx) return 0;
		ctx.resume().catch(() => { });
		const b = ctx.createBuffer(1, x.length, take.rate || RATE), s = heard = ctx.createBufferSource(), g = ctx.createGain(); g.gain.value = .3;	/* as a full track plays it (webMachine.cpp) */
		b.copyToChannel(x, 0); s.buffer = b; s.connect(g); g.connect(ctx.destination); s.onended = () => { if (heard === s) { heard = null; over(); } }; s.start(); return x.length / (take.rate || RATE);
	}
	/* ---- into the machine ---- */
	async function load(slot, name, take) {
		if (sent) return { state: "failed", text: "A sample is on its way. Wait a moment." };
		const r = await new Promise(ok => { sent = { slot, ok }; host.load(slot, name + ".wav", wav(piece(take), take.rate, take.own)); setTimeout(() => ok({ state: "late", text: "The sample did not arrive in time. Look at the slot, then try again." }), 60000); });
		sent = null; return r;
	}
	return Object.defineProperties(api, Object.getOwnPropertyDescriptors({
		RATE, MOST, connect(h) { host = h; }, start, stop, look, hear, hush, load, even, rom: i => host.rom && host.rom(i), slot: (ram, i) => host.slot && host.slot(ram, i), trim, piece, wav, move,
		loaded(m) { if (sent && m.slot === sent.slot && m.state !== "sending") sent.ok(m); },
		get state() { return { state, bad, level, time, parts, rate, input, inputs }; }, set input(v) { input = v; }
	}));
})();
if (typeof module !== "undefined") module.exports = { SampleMic };
