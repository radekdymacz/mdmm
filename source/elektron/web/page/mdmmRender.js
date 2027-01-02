/* Export as WAV: what the machines would play, made into a file by instances of the module of their own (webMachine.h),
   here on the page's thread in small parts. The machines that play know nothing of it. One file for the computer's pages
   (page/mdmmWeb.js) and the phone; it knows no screen.
     const job = {
       create, wasm, original     how an instance is made: MDMM_WEB's createMdmm, a WebAssembly.Module, the original data's bytes or null
       machines: [{ name: "MD", mono: false, state, bpm, gain, pattern, song, rows, patterns }]
                                  state: the bytes a project keeps (webWire.h, State); gain: the page's volume of it, 1 (two
                                  machines keep their balance); pattern: the slot that plays; song: the song's slot;
                                  rows: its rows as the document has them; patterns: p => that pattern's document
       lead: 0                    the machine whose pattern or song gives the name
       extras: true               false: without the extra effects
       what: "pattern" | "song", times: 1 to 8, apart: false | true, end: "loop" | "ring" }
     Render.wav(job, onProgress 0..1, signal) -> [{ name: "E02 125 BPM.wav", bytes }], or an AbortError
     Render.title(job)            "E02 125 BPM" or "Song 01"
     Render.length(job)           its length in frames without the ring-out; 0: nothing to play
   Loop: the file joins its own start without a gap or a click, the tail of its end is in its start. Ring out: the last
   sounds end by themselves. A song that goes round is there once. */
const Render = (() => {
	const RATE = 44100, BLOCK = 128, SLICE_MS = 24, SETTLE = 22016, RING_MAX = 20 * RATE, QUIET = 1e-4, FADE = RATE, JOIN = 441;
	/* frames from a step to its sound, Machinedrum and Monomachine, measured: left out, so a hit stands on its step. The voices take a
	   trig every 64 (16) frames; with SETTLE a multiple of both the first step lies in the middle of what that adds, and none is
	   further than 1 ms from its place */
	const HEARD = [266, 96];
	const KIND = { midi: 77, setState: 83, key: 75, monoKeys: 67, extras: 88 };	/* webWire.h */
	const two = n => String(n).padStart(2, "0");
	/* ---- how long ---- */
	const tempo24 = bpm => Math.min(300 * 24, Math.max(30 * 24, Math.round((bpm || 120) * 24)));	/* the machines count tempo in 24ths */
	const step = t24 => RATE * 60 * 24 / t24 / 4;
	const unit = d => 1 / ({ "2X": 2, "3/4X": .75, "3/2X": 1.5 }[d.tempoMultiplier || d.multiplier] || 1);
	const doc = (m, p) => m.patterns(p) || {};
	const pass = m => { const d = doc(m, m.pattern); return (d.length || 16) * unit(d) * step(tempo24(m.bpm)); };
	/* the rows in the order they play; one that goes back for ever ends it */
	function through(m) {
		let t = tempo24(m.bpm), frames = 0;
		const left = new Map();
		for (let i = 0, guard = 0; guard < 20000 && i >= 0; ++guard) {
			const r = m.rows[i]; if (!r) break;
			if (r.kind === "pattern") {
				const d = doc(m, r.pattern), full = d.length || 16;
				if (r.tempo != null) t = tempo24(r.tempo);
				frames += (m.mono ? r.length || full - (r.offset || 0) : (r.end || full) - (r.start || 0)) * ((r.repeats || 0) + 1) * unit(d) * step(t);
				i++;
			} else if (r.kind === "jump" || r.kind === "loop" && !r.repeats) { if (r.target <= i) break; i = r.target; }
			else if (r.kind === "loop") {
				const n = left.has(i) ? left.get(i) : r.repeats;
				if (n > 0) { left.set(i, n - 1); i = r.target; } else { left.delete(i); i++; }
			} else break;
		}
		return frames;
	}
	const lengths = job => job.what === "song" ? job.machines.map(m => Math.round(through(m)))
		: job.machines.map(() => Math.round(Math.max(...job.machines.map(pass)) * job.times));
	const length = job => Math.max(0, ...lengths(job));
	const title = job => { const m = job.machines[job.lead || 0]; return job.what === "song" ? `Song ${two(m.song + 1)}` : `${"ABCDEFGH"[m.pattern >> 4]}${two((m.pattern & 15) + 1)} ${Math.round(tempo24(m.bpm) / 2.4) / 10} BPM`; };
	/* ---- a machine of its own ---- */
	async function machine(job, m) {
		const w = await job.create({ instantiateWasm: (imports, done) => { WebAssembly.instantiate(job.wasm, imports).then(i => done(i, job.wasm)); return {}; } });
		const say = (kind, ...bytes) => { const at = w._mdmm_in(bytes.length + 1); w.HEAPU8.set([kind, ...bytes], at); w._mdmm_machine_receive(bytes.length + 1); };
		const sysex = (...b) => say(KIND.midi, 0xf0, 0, 0x20, 0x3c, m.mono ? 3 : 2, 0, ...b, 0xf7);
		if (job.original) { const d = new Uint8Array(job.original); const at = w._mdmm_in(d.length); w.HEAPU8.set(d, at); w._mdmm_original(d.length); }
		w._mdmm_machine_start(m.mono ? 1 : 0);
		const at = w._mdmm_in(m.state.length + 1); w.HEAPU8[at] = KIND.setState; w.HEAPU8.set(m.state, at + 1); w._mdmm_machine_receive(m.state.length + 1);
		if (job.extras === false) say(KIND.extras, 0);
		const t = tempo24(m.bpm);
		sysex(0x71, 0x10, job.what === "song" ? 1 : 0);
		sysex(0x61, t >> 7, t & 127);
		return {
			late: HEARD[m.mono ? 1 : 0],
			/* a machine that waits for a clock from outside gets one tick of it, and goes on by its own tempo */
			play() { if (m.mono) say(KIND.monoKeys, 0); else say(KIND.key, ...new TextEncoder().encode("play")); say(KIND.midi, 0xf8); },
			stop() { if (m.mono) say(KIND.monoKeys, 1); else say(KIND.key, ...new TextEncoder().encode("stop")); },
			render(n) { w._mdmm_machine_render(0, n); const o = w._mdmm_machine_output() >> 2; return [w.HEAPF32.subarray(o, o + n), w.HEAPF32.subarray(o + BLOCK, o + BLOCK + n)]; },
			clear() { w._mdmm_machine_take(0); while (w._mdmm_next()) w._mdmm_packet(); }	/* what it would tell a desk */
		};
	}
	/* the page has its turn between two parts, also behind another tab (timers wait a second there) */
	const turn = () => new Promise(ok => { const c = new MessageChannel(); c.port1.onmessage = () => { c.port1.close(); ok(); }; c.port2.postMessage(0); });
	async function wav(job, onProgress = () => { }, signal) {
		const own = lengths(job), total = Math.max(0, ...own);
		if (!total) throw new Error(job.what === "song" ? "The song is empty." : "There is nothing to play.");
		const from = [], check = () => { if (signal && signal.aborted) throw new DOMException("Given up.", "AbortError"); };
		let until = performance.now() + SLICE_MS;
		const breathe = async done => { if (performance.now() < until) return; onProgress(Math.min(1, done)); await turn(); check(); until = performance.now() + SLICE_MS; };
		/* a pattern goes round by itself: one time more, and the first is left out. Where the shorter pattern doesn't end with
		   the longer one, and in a song, the ring-out is laid over the start instead. No two times are quite the same where an
		   oscillator or an LFO runs freely: the first 10 ms go over from what follows the end */
		const passes = job.what === "pattern" ? job.machines.map(pass) : [], longest = Math.max(...passes);
		const loop = job.end === "loop", round = loop && passes.length > 0 && passes.every(p => { const n = longest / p; return Math.abs(n - Math.round(n)) < 1e-6; });
		const before = round ? Math.round(longest) : 0, tail = round ? JOIN : RING_MAX;
		const files = (job.apart ? job.machines.map((_, i) => [i]) : [job.machines.map((_, i) => i)]).map(of => ({ of, l: new Float32Array(total + tail), r: new Float32Array(total + tail), end: total }));
		const loudest = Math.max(...job.machines.map(m => m.gain == null ? 1 : m.gain)), work = before + total + tail;
		for (const [i, m] of job.machines.entries()) {
			if (!own[i]) continue;		/* its song is empty: it stays silent, as with Play */
			const x = await machine(job, m), f = files.find(f => f.of.includes(i)), gain = job.apart || !(loudest > 0) ? 1 : (m.gain == null ? 1 : m.gain) / loudest;
			for (let n = 0; n < SETTLE; n += BLOCK) x.render(BLOCK);
			x.play();
			const stop = round ? Infinity : own[i], last = x.late + before + total, whole = last + tail;
			let at = 0, stopped = false, quiet = 0, blocks = 0;
			while (at < whole) {
				if (at === stop && !stopped) { x.stop(); stopped = true; }
				const n = Math.min(BLOCK, whole - at, at < stop ? stop - at : BLOCK), [l, r] = x.render(n);
				let peak = 0;
				for (let k = 0, to = at - x.late - before; k < n; ++k, ++to) {
					if (to < 0) continue;
					const a = l[k] * gain, b = r[k] * gain;
					f.l[to] += a; f.r[to] += b;
					peak = Math.max(peak, Math.abs(a), Math.abs(b));
				}
				at += n;
				if (!round && at >= last) { quiet = peak < QUIET ? quiet + n : 0; if (quiet >= RATE / 2) break; }
				if (!(++blocks % 16)) { x.clear(); await breathe((i + at / work) / job.machines.length * .97); }
			}
			const end = at - x.late - before - quiet;
			if (!round) {
				if (quiet < RATE / 2) for (let k = Math.max(total, end - FADE); k < end; ++k) { const g = (end - k) / FADE; f.l[k] *= g; f.r[k] *= g; }	/* it would sound for ever */
				f.end = Math.max(f.end, end);
			}
		}
		const name = title(job), made = [];
		for (const f of files) {
			if (!f.of.some(i => own[i])) continue;
			if (round) for (let k = 0; k < JOIN; ++k) { const g = k / JOIN; f.l[k] = f.l[k] * g + f.l[total + k] * (1 - g); f.r[k] = f.r[k] * g + f.r[total + k] * (1 - g); }
			else if (loop) { for (let k = total; k < f.end; ++k) { f.l[k % total] += f.l[k]; f.r[k % total] += f.r[k]; } f.end = total; }
			made.push({ name: `${name}${job.apart && files.length > 1 ? " " + job.machines[f.of[0]].name : ""}.wav`, bytes: await pack(f, loop, () => breathe(.97)) });
		}
		check(); onProgress(1);
		return made;
	}
	/* through the page's limiter (mdmm-limit in mdmmWorklet.js, the same lines) into 24 bits */
	async function pack({ l, r, end }, loop, breathe) {
		const bytes = new Uint8Array(44 + end * 6), v = new DataView(bytes.buffer), TOP = .944, back = 1 - Math.exp(-1 / (.08 * RATE));
		const word = (at, s) => { for (let i = 0; i < 4; ++i) bytes[at + i] = s.charCodeAt(i); };
		word(0, "RIFF"); v.setUint32(4, 36 + end * 6, true); word(8, "WAVE"); word(12, "fmt "); v.setUint32(16, 16, true); v.setUint16(20, 1, true); v.setUint16(22, 2, true);
		v.setUint32(24, RATE, true); v.setUint32(28, RATE * 6, true); v.setUint16(32, 6, true); v.setUint16(34, 24, true); word(36, "data"); v.setUint32(40, end * 6, true);
		let g = 1, at = 44;
		const put = s => { const n = Math.max(-8388607, Math.min(8388607, Math.round(s * 8388607))); bytes[at++] = n; bytes[at++] = n >> 8; bytes[at++] = n >> 16; };
		const next = i => { const p = Math.max(Math.abs(l[i]), Math.abs(r[i])); g += (1 - g) * back; if (p * g > TOP) g = TOP / p; };
		if (loop) for (let i = Math.max(0, end - 2 * RATE); i < end; ++i) next(i);	/* the start goes on from the end, here too */
		for (let i = 0; i < end; ++i) { next(i); put(l[i] * g); put(r[i] * g); if (!(i & 16383)) await breathe(); }
		return bytes;
	}
	return { wav, length, title };
})();
if (typeof module !== "undefined") module.exports = { Render };
