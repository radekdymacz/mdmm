"use strict";
/* The phone version: a sample of one's own. The microphone or any sound file of the phone is a take; its start and end are dragged,
   it is heard as it will be, and goes into a free slot of the Machinedrum's sampler and onto a drum track. The machine gets it as
   every file (Machine.file: a WAV of 44.1 kHz, mono). The take stays here until the next one, also when the sheet is closed.
   An iPhone plays through the ear piece or very softly while a page has the microphone (WebKit bug 218012), and a page that said
   "playback" gets none at all. So the beat stops, the machines' sound stands still, and both come back once the microphone is off. */
const Mic = {
	RATE: 44100, MOST: 20, LONG: 180, state: "", bad: "", take: null, to: null, turn: 0, level: 0,
	get can() { return !!(navigator.mediaDevices && navigator.mediaDevices.getUserMedia); },
	/* ---- where it goes ---- */
	slots() { const s = models[0].d.samples; return s ? s.rom : []; },
	/* seconds that fit into that slot; the machine keeps four for its recorders, as the desk counts (mdDesk.cpp, sampleRoom) */
	room(slot) { const s = models[0].d.samples; return s ? clamp((s.capacity - s.rom.reduce((n, x) => n + (x.slot === slot ? 0 : x.length), 0)) / this.RATE - 4, 0, this.MOST) : this.MOST; },
	/* opened from Add (track -1: a new one), from a drum's sounds (that track), from the Sampler (its slot, no track) */
	open(to = {}) {
		const free = this.slots().findIndex(x => x.empty), rest = Tracks.rest(0);
		const track = to.track >= 0 ? to.track : to.track === -1 ? rest.free[0] ?? this.spare() : null;
		this.to = { slot: to.slot ?? (free < 0 ? this.slots().length - 1 : free), track, all: rest };
		this.bad = ""; U.menu = false; U.sheet = "mic"; paint();
	},
	/* no empty track: the one that is missed least. Without steps in any pattern of this kit, else in this one, else with the fewest;
	   of the same ones the last, as the first tracks are the kick and the snare */
	spare() { const d = models[0], all = Tracks.played(0), n = t => (d.marks(t).trig.size * 2) + (all >> t & 1); return Array.from({ length: d.tracks }, (_, t) => t).sort((a, b) => n(a) - n(b) || b - a)[0]; },
	/* ---- the microphone ---- */
	async start() {
		if (this.state) return;
		if (!this.can) { this.bad = "This browser gives the page no microphone. Record with the phone's own recorder and open the file here."; paint(); return; }
		const turn = ++this.turn; this.state = "ask"; this.bad = ""; Sound.hush(); paint();
		const session = navigator.audioSession, type = t => { try { if (session) session.type = t; } catch (_) { /* not this browser */ } };
		let stream = null, ctx = null, node = null;
		const off = async () => { if (stream) stream.getTracks().forEach(t => { t.onended = null; t.stop(); }); if (ctx) await Promise.race([ctx.close().catch(() => { }), new Promise(r => setTimeout(r, 500))]); if (turn !== this.turn && this.state) return;	/* asked again meanwhile: the sound is that one's */
			type("playback"); await Sound.hold(false); };
		try {
			type("play-and-record");
			/* asked for inside the tap. Without the phone's work for calls: it takes music for noise */
			const asked = navigator.mediaDevices.getUserMedia({ audio: { echoCancellation: false, noiseSuppression: false, autoGainControl: false } });
			asked.catch(() => { });
			if (models.some(d => d.playing)) await transport(false);
			stream = await asked;
			if (turn !== this.turn) { await off(); return; }
			await Sound.hold(true);
			ctx = new (window.AudioContext || window.webkitAudioContext)();	/* the microphone's own rate: not every browser joins two */
			await Promise.race([ctx.resume(), new Promise(r => setTimeout(r, 1000))]);
			const src = ctx.createMediaStreamSource(stream), parts = [], most = Math.max(1, this.room(this.to.slot)) * ctx.sampleRate; let n = 0, shown = 0;
			const hear = x => {
				if (this.state !== "on") return;
				parts.push(x); n += x.length; for (const v of x) this.level = Math.max(this.level * .9997, Math.abs(v));
				if (n - shown > ctx.sampleRate / 15) { shown = n; this.show(n / ctx.sampleRate, n / most); }
				if (n >= most) this.stop();
			};
			try {
				const code = `registerProcessor("mdmm-mic",class extends AudioWorkletProcessor{process(i){const x=i[0];if(x&&x[0]){const o=new Float32Array(x[0]);if(x.length>1)for(let n=0;n<o.length;n++)o[n]=(o[n]+x[1][n])/2;this.port.postMessage(o,[o.buffer]);}return true;}})`;
				await Sound.add(ctx, code);
				node = new AudioWorkletNode(ctx, "mdmm-mic", { numberOfInputs: 1, numberOfOutputs: 1 }); node.port.onmessage = e => hear(e.data);
			} catch (_) { node = ctx.createScriptProcessor(2048, 1, 1); node.onaudioprocess = e => hear(new Float32Array(e.inputBuffer.getChannelData(0))); }
			src.connect(node); node.connect(ctx.destination);	/* it gives silence; without an end nothing would ask it */
			if (turn !== this.turn) { await off(); return; }
			this.level = 0; this.state = "on"; paint();
			/* until the key, the longest length, a call that takes the microphone, or the page goes away */
			await new Promise(done => { this.done = done; stream.getTracks().forEach(t => { t.onended = done; }); });
			this.state = "busy"; paint(); const rate = ctx.sampleRate; await off(); stream = ctx = null;
			const all = new Float32Array(n); let at = 0; for (const x of parts) { all.set(x, at); at += x.length; }
			await this.have(await this.even(all.subarray(0, Math.max(0, n - Math.round(rate * .06))), rate), "REC");	/* without the finger on Stop */
		} catch (e) {
			await off(); if (turn !== this.turn) return;	/* given up, and perhaps asked again: that one goes on */
			const no = e && e.name;
			this.bad = no === "NotAllowedError" || no === "SecurityError" ? "The microphone is not allowed for this page. Allow it in the browser's settings for this page, then tap Record again." : no === "NotFoundError" ? "No microphone was found." : "The microphone did not start. Close other apps that use it, then tap Record again.";
			if (!/^Not(Allowed|Found)Error$/.test(no)) console.warn("[phone] microphone:", e);	/* those two are an answer, not a fault */
		}
		this.done = null; this.state = ""; paint();
	},
	stop() { if (this.done) this.done(); else if (this.state === "ask") { this.turn++; this.state = ""; paint(); } },
	show(t, part) { const e = $("#mictime"), b = $("#micbar"), l = $("#miclevel"); if (e) e.textContent = t.toFixed(1); if (b) b.style.width = part * 100 + "%"; if (l) l.style.transform = `scaleX(${clamp(1 + 20 * Math.log10(Math.max(this.level, 1e-3)) / 60, 0, 1)})`; },
	/* ---- a file: whatever the phone can play, a voice memo or a video's sound too ---- */
	file() {
		Files.pick("audio/*,video/*,.wav,.aif,.aiff,.mp3,.m4a", async f => {
			if (this.state) return;
			this.state = "busy"; this.bad = ""; paint();
			try {
				if (f.size > 2e8) throw new Error("size");
				const b = await new OfflineAudioContext(1, 1, this.RATE).decodeAudioData(await f.arrayBuffer()), n = Math.min(b.length, this.LONG * b.sampleRate), x = new Float32Array(n);
				for (let c = 0; c < b.numberOfChannels; c++) { const y = b.getChannelData(c); for (let i = 0; i < n; i++) x[i] += y[i] / b.numberOfChannels; }
				await this.have(await this.even(x, b.sampleRate), f.name.replace(/\.[^.]*$/, ""));
			} catch (e) { this.bad = `${f.name} could not be read as sound.`; console.warn("[phone] file:", e); }
			this.state = ""; paint();
		});
	},
	async even(x, rate) {
		if (rate === this.RATE || !x.length) return x;
		const o = new OfflineAudioContext(1, Math.max(1, Math.ceil(x.length * this.RATE / rate)), this.RATE), b = o.createBuffer(1, x.length, rate), s = o.createBufferSource();
		b.copyToChannel(x, 0); s.buffer = b; s.connect(o.destination); s.start(); return (await o.startRendering()).getChannelData(0);
	},
	/* ---- the take ---- */
	/* from where it is first heard to where it is last heard; the ends can be dragged back */
	async have(pcm, name) {
		const W = 220, peaks = []; let top = 0;	/* 5 ms */
		for (let i = 0; i < pcm.length; i += W) { let m = 0; for (let j = i; j < Math.min(pcm.length, i + W); j++) m = Math.max(m, Math.abs(pcm[j])); peaks.push(m); top = Math.max(top, m); }
		if (top < .002) { this.bad = pcm.length ? "Nothing was heard. Go closer to the microphone and record again." : "That was too short. Record again."; return; }
		const loud = v => v > top * .06, a = Math.max(0, peaks.findIndex(loud) - 1), z = peaks.length - [...peaks].reverse().findIndex(loud) + 8, most = this.room(this.to.slot) * this.RATE;
		const from = a * W, to = Math.min(pcm.length, Math.max(from + 441, z * W));
		this.take = { pcm, name: this.named(name), from, to: Math.min(to, from + Math.max(441, most)), view: [0, pcm.length] };
	},
	/* four letters, as the machine has them. A recording counts on */
	named(name) {
		if (name !== "REC") return name.toUpperCase().replace(/[^A-Z0-9]/g, "").slice(0, 4) || "SMPL";
		const has = this.slots().map(x => x.name); for (let i = 1; i < 10; i++) if (!has.includes("REC" + i)) return "REC" + i; return "REC";
	},
	/* what goes to the machine: the piece, as loud as it can be, without a click at its ends */
	piece() {
		const t = this.take, x = t.pcm.slice(t.from, t.to), n = x.length, f = Math.min(88, n >> 2); let top = 0; for (const v of x) top = Math.max(top, Math.abs(v));
		const g = Math.min(.95 / Math.max(top, 1e-5), 50); for (let i = 0; i < n; i++) x[i] *= g * Math.min(1, (t.from ? i / f : 1), (n - 1 - i) / f); return x;
	},
	wav(x) {
		const b = new ArrayBuffer(44 + x.length * 2), v = new DataView(b), s = (o, t) => { for (let i = 0; i < t.length; i++) v.setUint8(o + i, t.charCodeAt(i)); };
		s(0, "RIFF"); v.setUint32(4, 36 + x.length * 2, true); s(8, "WAVEfmt "); v.setUint32(16, 16, true); v.setUint16(20, 1, true); v.setUint16(22, 1, true); v.setUint32(24, this.RATE, true); v.setUint32(28, this.RATE * 2, true); v.setUint16(32, 2, true); v.setUint16(34, 16, true); s(36, "data"); v.setUint32(40, x.length * 2, true);
		for (let i = 0; i < x.length; i++) v.setInt16(44 + i * 2, Math.round(clamp(x[i], -1, 1) * 32767), true); return b;
	},
	/* an end to a new place. The piece is never longer than what fits: the other end comes along */
	move(end, at) {
		const t = this.take, n = t.pcm.length, least = Math.min(441, n), most = Math.max(least, Math.floor(this.room(this.to.slot) * this.RATE)); at = Math.round(at);
		if (end) { t.to = clamp(at, least, n); t.from = clamp(t.from, Math.max(0, t.to - most), t.to - least); } else { t.from = clamp(at, 0, n - least); t.to = clamp(t.to, t.from + least, Math.min(n, t.from + most)); }
	},
	/* ---- into the machine ---- */
	async put(force) {
		const t = this.take, { slot, track } = this.to, m = machines[0], d = models[0], x = this.slots()[slot]; if (!t || this.state || !x) return;
		if (this.room(slot) < .05) { this.bad = "The sampler's memory is full. Choose a slot with a long sample to replace."; paint(); return; }
		if (!x.empty && !force) { askFirst(m, { title: `Replace sample ${slot + 1}?`, message: `<b>${esc(x.name || "No name")}</b> is in that slot, and every track that plays it gets the new one.`, confirm: "Replace", run: () => { U.sheet = "mic"; return this.put(true); } }); U.before = "mic"; return; }
		this.move(1, t.to); this.state = "send"; this.bad = ""; Sound.hush(); paint();
		const ok = await new Promise(done => { this.sent = done; m.file("sample", slot, new File([this.wav(this.piece())], t.name + ".wav")).catch(() => done(false)); setTimeout(() => done(false), 60000); });
		this.sent = null;
		if (!ok) { this.state = ""; this.bad = "The sample did not go into the sampler. Try again."; paint(); return; }
		if (track != null) {
			if (U.mach || S().tr !== track) Tracks.choose(0, track);
			const rom = "ROM-" + String(slot + 1).padStart(2, "0"), g = m.gesture();
			if (await Acts.plain(track, rom, Acts.PLAIN, g)) { await m.send({ op: "params", k: d.kit, g, values: [[track, 17, 127]] });	/* a voice beside drums: its volume all the way up */
				Tracks.add(0, track); S().sec = "syn"; this.state = ""; this.take = null; U.sheet = ""; paint(); hear(track); say(`${t.name} IS ON TRACK ${track + 1}. TAP THE STEPS`); return; }
			this.bad = `The sample is in slot ${slot + 1}, but the track did not take it.`;
		} else { this.take = null; U.sheet = ""; say(`${t.name} IS IN SLOT ${slot + 1}`); }
		this.state = ""; paint();
	},
	/* ---- the sheet ---- */
	wave() {
		const t = this.take, [a, z] = t.view, N = 150, at = i => a + (z - a) * i / N, pc = x => clamp((x - a) / (z - a) * 100, 0, 100), key = a + "." + z;
		if (t.key !== key) {
			let top = .01; const l = Array.from({ length: N }, (_, i) => { let m = 0; for (let j = Math.floor(at(i)), e = Math.max(j + 1, Math.floor(at(i + 1))), s = Math.max(1, e - j >> 8); j < e; j += s) m = Math.max(m, Math.abs(t.pcm[j] || 0)); top = Math.max(top, m); return m; });
			t.key = key; t.path = l.map((m, i) => { const h = Math.max(.6, m / top * 46); return `M${i + .5} ${50 - h}V${50 + h}`; }).join("");
		}
		return `<div class="trim" data-g="trim"><svg viewBox="0 0 ${N} 100" preserveAspectRatio="none" aria-hidden="true"><path d="${t.path}"/></svg><i class="out" style="left:0;width:${pc(t.from)}%"></i><i class="out" style="right:0;width:${100 - pc(t.to)}%"></i><b style="left:${pc(t.from)}%" aria-label="Start"></b><b style="left:${pc(t.to)}%" class="z" aria-label="End"></b></div>`;
	},
	where(t) { const d = models[0], a = this.to.all, n = d.title(t); return a.free.includes(t) ? "New track" : [...Tracks.of(0), ...a.has].filter(x => d.title(x) === n).length > 1 ? `${n} (${t + 1})` : n; },
	html() {
		const s = this.state, t = this.take, w = this.to, err = this.bad ? `<p class="bad" role="alert">${esc(this.bad)}</p>` : "", x = this.slots()[w.slot] || { empty: true };
		if (s === "ask") return [`Record`, `<p>Allow the microphone when the phone asks.</p>${btn("micStop", "", "Cancel", "op")}`];
		if (s === "on") return [`Recording`, `<div class="big"><span id="mictime">0.0</span> s</div><div class="mlv"><i id="miclevel"></i></div><div class="mbar"><i id="micbar"></i></div>${btn("micStop", "", `<i class="sq"></i>Stop`, "op recb on")}`];
		if (s === "busy") return ["Record a sample", "<p>One moment.</p>"];
		if (!t) return ["Record a sample", `${err}<p>Tap, clap, sing or hold the phone to a speaker. Up to ${Math.max(1, Math.floor(this.room(w.slot)))} seconds. The beat stops while it records.</p>${btn("micStart", "", `<i class="recd"></i>Record`, "op recb")}${btn("micFile", "", ico(K.open, 18) + "Open a sound file", "op")}`];
		const rest = w.all, tracks = [...rest.free.slice(0, 1), ...Tracks.of(0), ...rest.has].filter((n, i, l) => l.indexOf(n) === i), sec = (t.to - t.from) / this.RATE, near = t.view[0] > 0 || t.view[1] < t.pcm.length, off = s ? "disabled" : "";
		const l = machines[0].loading1, put = s ? `Loading${l ? " " + Math.round(l.sent / Math.max(1, l.total) * 100) + " %" : ""}` : w.track == null ? `Put into slot ${w.slot + 1}` : rest.free.includes(w.track) ? "Use on a new track" : `Use in place of ${this.where(w.track)}`;
		return [`${t.name}, ${sec.toFixed(2)} s`, `${err}${this.wave()}<div class="keys">${btn("micHear", "", ico(K.hear, 18) + "Play", "op", "", off)}${btn("micNear", "", near ? "Show all" : "Zoom in", "op", "", off)}${btn("micName", "", ico(K.pen, 18) + "Name", "op", "", off)}${btn("micAgain", "", `<i class="recd"></i>Again`, "op", "Record again", off)}</div>
<h3>On track</h3><div class="hs row fix" data-at="on" data-k="mict">${tracks.map(n => btn("micTrack", n, `${ico(rest.free.includes(n) ? K.plus : models[0].icon(n), 20, 1.6, rest.free.includes(n) ? 16 : 24)}${esc(this.where(n))}`, "chip" + (w.track === n ? " on" : ""), "", `aria-pressed="${w.track === n}" ${off}`)).join("")}${btn("micTrack", -1, "No track", "chip" + (w.track == null ? " on" : ""), "", `aria-pressed="${w.track == null}" ${off}`)}</div>
<div class="row micsl"><span class="fill">Sample slot <b>${w.slot + 1}</b> <em>${x.empty ? "free" : esc(x.name || "in use")}</em></span>${btn("micSlot", -1, ico(K.left, 20, 2), "x c", "The slot before", off)}${btn("micSlot", 1, ico(K.right, 20, 2), "x c", "The next slot", off)}</div>${btn("micPut", "", s ? put : ico(K.ok, 18, 2) + esc(put), "op on", "", off)}`];
	}
};
Tools.sheets.mic = () => Mic.html();
Object.assign(Acts, {
	/* v: "new", a track, or "slot" for the one that is open in the Sampler */
	mic(v) { Mic.open(v === "new" ? { track: -1 } : v === "slot" ? { slot: U.slot } : v === "free" ? {} : { track: +v }); },
	micStart() { return Mic.start(); }, micStop() { Mic.stop(); }, micFile() { Mic.file(); }, micPut() { return Mic.put(); },
	micHear() { Sound.play(Mic.piece(), Mic.RATE); }, micAgain() { Mic.take = null; Mic.bad = ""; return Mic.start(); },
	micNear() { const t = Mic.take, n = t.pcm.length, m = (t.to - t.from) * .12; t.view = t.view[0] > 0 || t.view[1] < n ? [0, n] : [Math.max(0, Math.floor(t.from - m)), Math.min(n, Math.ceil(t.to + m))]; paint(); },
	micName() { Tools.askName("Name of the sample", Mic.take.name, 4, "mic", n => { Mic.take.name = Mic.named(n); }); },
	micTrack(v) { Mic.to.track = +v < 0 ? null : +v; paint(); },
	micSlot(v) { const n = Mic.slots().length; Mic.to.slot = (Mic.to.slot + +v + n) % n; paint(); }
});
/* the two ends of the piece: the nearer one goes with the finger, and what is left is heard when it lets go */
G.trim = {
	down(e, el) {
		if (Mic.state) return null;
		const r = el.getBoundingClientRect(), t = Mic.take, [a, z] = t.view, at = x => a + (x - r.left) / r.width * (z - a), x = at(e.clientX), end = Math.abs(x - t.to) < Math.abs(x - t.from) ? 1 : 0;
		Sound.hush(); return { at, end, by: (end ? t.to : t.from) - x };
	},
	move(e, p) { Mic.move(p.end, p.at(e.clientX) + p.by); p.moved = true; paint(); },
	up(e, p) { if (p.moved) Acts.micHear(); }
};
{
	/* beside the sheet: a recording ends and is kept; what is on its way into the machine goes on */
	const close = Acts.close;
	Acts.close = v => { if (U.sheet === "ask" && U.before === "mic") { U.before = ""; U.sheet = "mic"; paint(); return; } if (U.sheet === "mic" && Mic.state) { Mic.stop(); return; } if (U.sheet === "mic") Sound.hush(); close(v); };
	document.addEventListener("visibilitychange", () => { if (document.hidden) Mic.stop(); });
}
