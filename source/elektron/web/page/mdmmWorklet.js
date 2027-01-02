/* The machine's half in the browser: our own virtual Machinedrum or Monomachine (webMachine.h) in the audio worklet. The
   page (mdmmWeb.js) hands over the module's bytes and carries packets (webWire.h) both ways through the port. This file
   follows the module's own script in one worklet file (scripts/mdmm-web.mjs). */
const QUANTA_PER_TAKE = 3;	/* the machine's facts go to the desk about every 9 ms */
/* Packets that two machines on one page must take at the same instant: {together: id, of: 2, packets}. The machines share
   this scope and its thread, so each waits until all have their part and takes it at its next quantum, which is the same one. */
const together = new Map();
const LOAD_MS = 1000, LOAD_PART_MS = 100;
/* The time this thread worked, for both machines of a page: every GUARD_MS each hears the share, and near all of it plays fewer
   voices (Monomachine::setLoad) before the sound breaks up. */
let module = null;	/* one for both machines of a page: compiled once */
const GUARD_MS = 50;
const thread = { busy: 0, from: 0, share: 0, n: 0 };

registerProcessor("mdmm-machine", class extends AudioWorkletProcessor {
	constructor({ processorOptions: o }) {
		super();
		this.reserve = o.reserve || 1;	/* the phone's blocks are shorter: voices are given up earlier there */
		this.queue = [];	/* what came before the module was ready */
		this.quanta = 0;
		this.unseen = false;	/* the page still works on the last facts */
		this.load = { busy: 0, part: 0, worst: 0, from: Date.now(), partFrom: Date.now() };
		this.port.onmessage = e => (this.m ? this.receive(e.data) : this.queue.push(e.data));
		const wasm = module = module || new WebAssembly.Module(o.wasm);
		createMdmm({
			instantiateWasm: (imports, done) => { const i = new WebAssembly.Instance(wasm, imports); done(i, wasm); return i.exports; }
		}).then(m => {
			if (o.original) {
				const data = new Uint8Array(o.original);
				const room = m._mdmm_in(data.length); m.HEAPU8.set(data, room);	/* the memory may grow in between */
				let at = m._mdmm_original(data.length), error = "";
				for (; m.HEAPU8[at]; at++) error += String.fromCharCode(m.HEAPU8[at]);
				if (error) throw new Error(error);
			}
			m._mdmm_machine_start(o.mono ? 1 : 0);
			this.m = m;
			for (const d of this.queue.splice(0)) this.receive(d);
			this.port.postMessage({ up: true });
		}).catch(e => this.port.postMessage({ error: String(e && e.stack || e) }));
	}
	receive(d) {
		const m = this.m;
		if (d.seen) { this.unseen = false; return; }
		if (d.tick != null) { this.idle(d.tick); return; }	/* also one of 0 frames */
		if (d.gain != null) { m._mdmm_machine_gain(d.gain); return; }
		if (this.wait) { this.wait.after.push(d); return; }	/* what comes later stays later */
		if (d.together != null) {
			together.set(d.together, (together.get(d.together) || 0) + 1);
			this.wait = { id: d.together, of: d.of, packets: d.packets, after: [], left: 100 };
			return;
		}
		for (const p of d) {
			const at = m._mdmm_in(p.length); m.HEAPU8.set(p, at);
			m._mdmm_machine_receive(p.length);
		}
	}
	/* the sound has not started (a browser waits for the first click or key): the page's ticks keep the machine going, unheard */
	idle(frames) {
		if (Date.now() - (this.heard || 0) < 200) return;
		this.meet();
		for (let left = Math.min(frames, 4096); left > 0; left -= 128) this.m._mdmm_machine_render(0, 128);
		this.take();
	}
	/* packets for both machines, once both have their part */
	meet() {
		const w = this.wait;
		if (!w || !(together.get(w.id) >= w.of || !--w.left)) return;	/* 0.3 s without the other: alone */
		this.wait = null;
		this.receive(w.packets);
		for (const d of w.after) this.receive(d);
	}
	process(inputs, outputs) {
		const m = this.m, out = outputs[0], n = out[0].length;
		if (!m) return true;
		this.meet();
		const t0 = this.heard = Date.now(), input = inputs[0];
		if (input && input.length) {
			const at = m._mdmm_machine_input() >> 2;
			m.HEAPF32.set(input[0], at);
			m.HEAPF32.set(input[1] || input[0], at + n);
		}
		m._mdmm_machine_render(input && input.length ? 1 : 0, n);
		const at = m._mdmm_machine_output() >> 2;
		for (let c = 0; c < out.length; c++) out[c].set(m.HEAPF32.subarray(at + c * n, at + (c + 1) * n));
		if (++this.quanta >= QUANTA_PER_TAKE) {
			this.quanta = 0;
			this.take();
		}
		this.measure(t0);
		return true;
	}
	take() {
		const m = this.m, facts = !this.unseen;	/* a slow page gets fewer of them, not a queue that grows */
		m._mdmm_machine_take(facts ? 1 : 0);
		this.unseen = true;
		const packets = [];
		for (let s; (s = m._mdmm_next());) { const p = m._mdmm_packet(); packets.push(m.HEAPU8.slice(p, p + s)); }
		if (packets.length) this.port.postMessage({ packets, facts }, packets.map(p => p.buffer));
	}
	/* The scope has only the clock in whole milliseconds: over a second its rounding averages out. */
	measure(t0) {
		const l = this.load, now = Date.now();
		l.busy += now - t0; l.part += now - t0;
		thread.busy += now - t0;
		if (now - thread.from >= GUARD_MS) { thread.share = now - thread.from < 4 * GUARD_MS ? thread.busy / (now - thread.from) : 0; thread.busy = 0; thread.from = now; thread.n++; }
		if (this.guarded !== thread.n) { this.guarded = thread.n; this.m._mdmm_machine_load(Math.min(1, thread.share * this.reserve)); }
		if (now - l.partFrom >= LOAD_PART_MS) { l.worst = Math.max(l.worst, l.part / (now - l.partFrom)); l.part = 0; l.partFrom = now; }
		if (now - l.from < LOAD_MS) return;
		this.port.postMessage({ load: l.busy / (now - l.from), worst: Math.min(1, l.worst) });
		l.busy = l.worst = 0; l.from = now;
	}
});

/* The end of the mix where both machines share a page: two machines together can go over full scale, here it is caught at once, without looking
   ahead (the browser's own compressor holds every sound back by 6 ms for that). Below the limit nothing changes. */
registerProcessor("mdmm-limit", class extends AudioWorkletProcessor {
	constructor() { super(); this.gain = 1; this.back = 1 - Math.exp(-1 / (.08 * sampleRate)); }
	process([input], [out]) {
		if (!input.length) return true;
		const l = input[0], r = input[1] || l, L = out[0], R = out[1] || out[0], TOP = .944;
		let g = this.gain;
		for (let i = 0; i < l.length; i++) {
			const peak = Math.max(Math.abs(l[i]), Math.abs(r[i]));
			g += (1 - g) * this.back;
			if (peak * g > TOP) g = TOP / peak;
			L[i] = l[i] * g; R[i] = r[i] * g;
		}
		this.gain = g > .99999 ? 1 : g;
		return true;
	}
});
