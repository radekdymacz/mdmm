"use strict";
/* The phone version: the sounds and the machines of a track, over the display and under the tracks. It stays open: each tap puts a
   sound on the track and plays it, or it is heard with the track's next hit. Everything tried on one track is one undo step;
   Put back takes it all back, Keep (or going away) leaves it. The finished sounds are the desk's (catalogue.sounds, soundPut). */
const Sounds = {
	tab: "sounds", kind: ["", ""], now: null,
	KINDS: [
		[["kick", "Kick", "TRX-BD"], ["snare", "Snare", "TRX-SD"], ["clap", "Clap", "TRX-CP"], ["hat", "Hat", "TRX-CH"], ["cymbal", "Cymbal", "TRX-CY"], ["tom", "Tom", "TRX-XT"], ["perc", "Percussion", "TRX-MA"], ["tone", "Tone", "GND-SIN"], ["sample", "Samples", "ROM-01"]],
		[["saw", "Saw and pulse", "SWAVE-SAW"], ["fm", "FM", "FM+STAT"], ["digital", "Digital", "DPRO-WAVE"], ["chip", "Chip", "SID-6581"], ["voice", "Voice", "VO-6"], ["sine", "Sine and noise", "GND-SIN"], ["drums", "Drums", "DPRO-BBOX"], ["pads", "Pads", "SWAVE-ENS"], ["brass", "Brass", "SWAVE-SAW"], ["plucks", "Plucks", "FM+PAR"], ["keys", "Keys", "FM+STAT"], ["organs", "Organs", "DPRO-DENS"], ["leads", "Leads", "SWAVE-PULS"], ["bass", "Bass", "GND-SIN"]]
	],
	/* a Monomachine machine: its letters, and what they stand for under them */
	words(n) { const s = n.replace(/^(GND|SWAVE|DPRO|FX)[-+]/, ""), w = { "GND-GND": "No sound", "SID-6581": "SID chip" }[n] || MMX.machName(n).replace(/^(SuperWave|DigiPRO|FM\+|SID|VO-6) /, ""); return `<span>${esc(s)}${w && !s.includes(w) ? `<i>${esc(w[0].toUpperCase() + w.slice(1))}</i>` : ""}</span>`; },
	FAMILIES: { GND: "Basics", TRX: "TRX, analogue drums", EFM: "EFM, FM drums", E12: "E12, sampled drums", "P-I": "P-I, physical models", INP: "Audio input", MID: "MIDI", CTR: "Control", ROM: "Samples", RAM: "Recorder", NFX: "Neighbour effects", SID: "SID", SWAVE: "SuperWave", DPRO: "DigiPRO", FM: "FM+", VO: "VO-6", FX: "Effects" },
	get list() { return D().d.catalogue.sounds || []; },
	/* what is tried on this track, from here on; another track, kit or machine starts anew */
	session() {
		const d = D(), t = S().tr, w = this.now;
		if (w && w.mach === U.mach && w.t === t && w.k === d.kit) return w;
		const name = d.machine(t), all = this.list, own = all.find(x => x.machine === name), icon = d.icon(t), like = this.KINDS[U.mach].find(([k, , m]) => ICONS[d.mm ? "mm" : "md"](m) === icon && all.some(x => x.kind === k));
		this.kind[U.mach] = !U.mach && /^ROM-/.test(name) ? "sample" : own ? own.kind : like ? like[0] : this.kind[U.mach] || (all[0] || {}).kind;
		const x = d.K.tracks[t];
		return this.now = { mach: U.mach, t, k: d.kit, g: mc().gesture(), steps: Undos(U.mach), name, n: this.present(t), tried: false, lfo: d.mm ? null : { ...x.lfo }, values: Array.from({ length: d.mm ? 56 : 24 }, (_, p) => [t, p, d.val(t, p)]).filter(x => Number.isInteger(x[2])) };
	},
	/* the finished sound that the track has now: the one that was put on it, else the one with its values, wherever its kit was copied
	   to (New beat): a kit that carries the sound's name has them. Volume and how deep its LFO goes are the list's own */
	present(t) {
		const d = D(), l = this.list, at = this.put1, m = d.machine(t), kits = new Map();
		if (at && at.mach === U.mach && at.t === t && at.k === d.kit && l[at.n] && l[at.n].machine === m) return at.n;
		const own = d.mm ? [13] : [17, 22], pages = d.mm ? 56 : 24, values = (k, i) => { const x = k.tracks[i]; return Array.from({ length: pages }, (_, p) => own.includes(p) ? 0 : (d.mm ? x.pages[p >> 3][p & 7] : p < 8 ? x.synth[p] : p < 16 ? x.effects[p - 8] : x.routing[p - 16]) ?? 0).join(); };
		for (let k = 0; k < (d.mm ? 128 : 64); k++) { const x = d.kitAt(k), n = x && (x.name || "").trim(); if (n) kits.set(n, [...(kits.get(n) || []), x]); }
		const now = values(d.K, t);
		return l.findIndex(x => {
			if (x.machine !== m) return false;
			const s = d.mm ? x.name : x.from, one = /^(.*) (\d+)$/.exec(s), same = (k, i) => k.tracks[i] && ((d.mm ? k.tracks[i].machineName : k.tracks[i].machine) || "") === m && values(k, i) === now;
			return one && (kits.get(one[1]) || []).some(k => same(k, one[2] - 1)) || !d.mm && (kits.get(s) || []).some(k => k.tracks.some((_, i) => same(k, i)));
		});
	},
	async put(c, n, text) {
		const d = D(), w = this.session(), r = await mc().send({ ...c, k: w.k, g: w.g, ...(c.op === "params" ? {} : { t: w.t }) });
		if (!r.ok || this.now !== w) return;
		w.tried = true; this.put1 = c.op === "soundPut" ? { mach: w.mach, t: w.t, k: w.k, n } : null; if (c.op !== "params") { w.n = n; w.last = text; S().sel = S().lane = -1; }
		this.hear(w.t); say(text); paint();
	},
	/* while the beat plays the track's next hit plays it, if it has one */
	hear(t) { const d = D(); if (d.playing && d.marks(t).trig.size) return; const n = 12 * (S().oct + 1) + S().root; setTimeout(() => { d.noteOn(t, .85, n); if (d.mm) setTimeout(() => d.noteOff(t, n), 300); }, 25); },
	was(name) { const w = this.session(); return name === w.name ? name : `${name}, WAS ${w.name}`; },
	async back() {
		const d = D(), w = this.now;
		if (!w || !w.tried) { Acts.close(); return; }
		this.now = null;
		if (Undos(w.mach) === w.steps + 1 && /^(SOUND|MACHINE|VALUES)/.test(mc().labels[w.steps + 1])) await mc().send({ op: "undo" });
		else {	/* something else was done meanwhile, a recorded hit: that stays */
			const m = d.d.catalogue.machines.find(x => (x.machine || x.name) === w.name), g = mc().gesture();
			if (m) await mc().send({ op: "machine", k: w.k, t: w.t, model: d.mm ? m.id : m.model, g });
			if (w.lfo) for (const [field, v] of Object.entries(w.lfo)) if (Number.isInteger(v)) await mc().send({ op: "lfo", k: w.k, t: w.t, field, v, g });
			await d.setMany(w.values, g);
		}
		Acts.close(); this.hear(w.t); say(`${w.name} IS BACK`);
	},
	/* Samples: a new one from the microphone, then those in the sampler, then the finished sounds */
	own(t) { const cur = D().machine(t); return btn("mic", t, `<span><b>Record a sample</b><i>Microphone or sound file</i></span><i class="recd"></i>`, "snd") + Mic.slots().map((x, n) => { if (x.empty) return ""; const on = cur === "ROM-" + String(n + 1).padStart(2, "0"); return btn("sampleOn", n, `<span><b>${esc(x.name || "Sample " + (n + 1))}</b><i>Slot ${n + 1}, ${(x.length / Math.max(1, x.rate)).toFixed(2)} s</i></span>${on ? ico(K.vol, 22) : ""}`, "snd" + (on ? " on" : ""), "", `aria-pressed="${on}"`); }).join(""); },
	html() {
		if (Layers.there()) return Layers.sheet();	/* the Monomachine on our own engine */
		const d = D(), w = this.session(), i = U.mach, all = this.list, sounds = this.tab === "sounds" && all.length, cur = d.machine(w.t);
		let body;
		if (sounds) {
			const kinds = this.KINDS[i].filter(([k]) => all.some(x => x.kind === k) || !i && k === "sample");
			body = `<div class="hs row fix" style="gap:6px" data-at="on" data-k="kinds${i}.${w.t}">${kinds.map(([k, n, m]) => btn("soundKind", k, ico(ICONS[d.mm ? "mm" : "md"](m), 22, 1.5, 24) + n, "chip" + (this.kind[i] === k ? " on" : ""), "", `aria-pressed="${this.kind[i] === k}"`)).join("")}</div><div class="fill scroll snds" data-at="on" data-k="s${i}${this.kind[i]}.${w.t}">${!i && this.kind[i] === "sample" ? this.own(w.t) : ""}${all.map((x, n) => x.kind !== this.kind[i] ? "" : btn("sound", n, `<span><b>${esc(x.name)}</b><i>${esc(x.from)}</i></span>${w.n === n ? ico(K.vol, 22) : ""}`, "snd" + (w.n === n ? " on" : ""), "", `aria-pressed="${w.n === n}"`)).join("")}</div>`;
		} else {
			const fam = new Map();
			for (const m of d.d.catalogue.machines) if (!(m.own && w.t < 6) && (d.mm || !m.os || m.os === "1.63" || d.K.firmware.format.version >= 64) && !["INP", "MID"].includes(m.family)) { if (!fam.has(m.family)) fam.set(m.family, []); fam.get(m.family).push(m); }
			body = `<div class="fill scroll" data-at="on" data-k="m${i}">${[...fam].map(([f, l]) => `<h3 style="margin:10px 0 6px">${this.FAMILIES[f] || this.FAMILIES[f.replace("+", "")] || f}</h3><div class="g4" style="grid-template-columns:repeat(3,minmax(0,1fr))">${l.map(m => { const n = m.machine || m.name; return btn("setMachine", (d.mm ? m.id : m.model) + "/" + n, ico(ICONS[d.mm ? "mm" : "md"](n), 20, 1.6, 24) + (d.mm ? this.words(n) : esc(n.replace(/^(TRX|EFM|E12|GND|CTR|P-I|NFX)[-+]/, ""))), "op" + (n === cur ? " on" : ""), n); }).join("")}</div>`).join("")}</div>`;
		}
		return `<div class="sheet drw bt sn" role="dialog" aria-label="Sounds for ${esc(d.title(w.t))}" data-k="machine"><div class="row fix" style="gap:8px"><div class="fill">${all.length ? seg("soundTab", [["sounds", "Sounds"], ["machines", "Machines"]], sounds ? "sounds" : "machines") : `<h2>Machines</h2>`}</div></div>${body}<div class="keys fix">${btn("soundBack", "", ico(K.undo, 18) + "Put back", "op", "", w.tried ? "" : "disabled")}${btn("soundMix", "", ico(K.dice, 18) + "Randomise", "op")}${btn("close", "", ico(K.ok, 18, 2) + "Done", "op on")}</div></div>`;
	}
};
Object.assign(Acts, {
	soundTab(v) { Sounds.tab = v; paint(); }, soundKind(v) { Sounds.kind[U.mach] = v; paint(); }, soundBack() { return Layers.there() ? Layers.back() : Sounds.back(); },
	async sampleOn(v) { const w = Sounds.session(), n = "ROM-" + String(+v + 1).padStart(2, "0"); if (!await Acts.plain(w.t, n, Acts.PLAIN, w.g) || Sounds.now !== w) return; w.tried = true; w.n = -1; S().sel = S().lane = -1; Sounds.hear(w.t); say(D().title(w.t)); paint(); },
	sound(v) { const x = Sounds.list[+v]; if (x) return Sounds.put({ op: "soundPut", n: +v }, +v, x.name.toUpperCase()); },
	setMachine(v) { const [id, n] = v.split("/"); return Sounds.put({ op: "machine", model: +id }, -1, Sounds.was(n)); },
	soundMix() { const d = D(), t = S().tr; return Sounds.put({ op: "params", values: d.places(t, "syn").filter(p => p >= 0 && !["VOL", "PAN", "LEV"].includes(d.name(t, p))).map(p => { const v = Math.floor(Math.random() * 128); return d.mm ? [t, p >> 3, p & 7, v] : [t, p, v]; }) }, 0, "RANDOMISED"); }
});
{
	/* away from the sheet with another machine on the track: its own values are the new ones */
	const close = Acts.close;
	Acts.close = v => { const w = U.sheet === "machine" && Sounds.now; close(v); if (w && w.tried && w.mach === U.mach && w.t === S().tr && D().machine(w.t) !== w.name) { S().sec = "syn"; S().sel = -1; Sounds.now = null; paint(); } };
}
