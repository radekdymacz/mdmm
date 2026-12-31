"use strict";
/* Monomachine Editor: contract documents -> the page's own state, as plain data (DESIGN-UNIFY.md 4.3).
   The page (the approved mockup, mmMockup.js) keeps its state in `S` in editor
   units: enumerations as list indices, swing 50-80 %, transposes centred on 64,
   arp speed and range 1-based, ASSIGN amounts centred on 64. The firmware's
   documents (doc/modern-ux/mm-data-contract.md) are in firmware units. These
   functions translate the documents into the page's units (the view, mmView.js)
   and nothing else: no DOM, no messages. The page never builds a document: an edit
   is an intent (mmDeskEdit.cpp); only an intent's own values come back here
   (valueToFw: a knob's or a lock's value; rowToFw: a song row), and the Control
   workspace's setup (modToFw), which is the plug-in's, not a document.

   Round trip rule: valueToFw(valueToPage(raw)) keeps the raw value inside its
   enumeration band (a value the page cannot show rides along), and
   rowToFw(rowToPage(row), row) == row for every factory and programmed song
   (mmConvertTest.js).

   Track numbers, everywhere: 0-5 the synth tracks, 6-11 the MIDI sequencer tracks, 12-21 T7-T16, which only our
   own engine plays (elektronData/mmLayers.h). The documents keep T7-T16 in `more`, two documents of six tracks
   (the last two not used; not there: nothing on T7-T16 yet). `tracks` of the page's kit is kept by track number,
   so with sixteen tracks it has no entries 6-11. 24-39: the sounds B of T1-T16 (24 + the track's place), three more
   documents of six in a kit's `more`; the page's kit keeps them by number in `second`.

   Depends on the mockup's tables: MACH, PAGES, EN, INPUTS, machName, clamp. The enumeration
   counts (which values are list indices, and how many) are the catalogue's (useCatalogue): the
   plug-in's one table (MmModel::catalogue), given before any document is converted.
   The modulators (modToFw, modToPage) are the Control workspace's setup <-> md-desk/modulators. */
const MmConvert = (() => {
	const clone = o => JSON.parse(JSON.stringify(o));
	const cl = (v, a = 0, b = 127) => Math.max(a, Math.min(b, Math.round(v)));
	const ID2M = {};
	for (const [name, m] of Object.entries(MACH)) ID2M[m.id] = name;
	/* ASSIGN tabs -> firmware source (6 sources x 2 rows; source 1, JOY L, is
	   what JOY R/L becomes with mirror off and has no tab of its own). */
	const TABS = [["JOY RL", 0], ["JOY U", 2], ["JOY D", 3], ["VEL", 4], ["KEY", 5]];
	/* the catalogue's enumeration counts: lfo = the LFO page's PAGE DEST TRIG WAVE MULT, synth =
	   {machine: {slot: n}} (none before the catalogue) */
	let COUNTS = { lfo: [], synth: {} };
	/* B-049: the AMPLIFICATION envelope's times as OS 1.32B plays them, per value (the catalogue's ampEnvelope,
	   measured; none before the catalogue) */
	let AMP = null;
	/* takes the catalogue ("mm-desk/catalogue"); returns where the mockup's own tables (MACH, EN: its
	   names and labels) differ from it, for a log line and the tests */
	function useCatalogue(cat) {
		const lfo = cat.lfo, synth = {}, off = [];
		for (const m of cat.machines) {
			synth[m.name] = {};
			for (const [i, list] of Object.entries(m.enums || {})) synth[m.name][i] = list.length;
			const mine = MACH[m.name];
			if (!mine) { off.push("machine " + m.name + " is not in the mockup"); continue; }
			m.synth.forEach((n, i) => {
				const name = mine.p[i] || "";
				if (name !== n) off.push(`${m.name} slot ${i + 1}: mockup ${name || "-"}, catalogue ${n || "-"}`);
				const en = name && (EN[m.name + "." + name] || EN[name]);
				if (en && en.length !== (synth[m.name][i] || 0)) off.push(`${m.name} ${name}: mockup ${en.length} values, catalogue ${synth[m.name][i] || 0}`);
			});
		}
		/* the LFO page: PAGE, DEST (a page's parameters), TRIG, WAVE, MULT */
		COUNTS = { lfo: [lfo.pages.length, cat.machines[0].synth.length, lfo.trigs.length, lfo.waves.length, lfo.mults.length], synth };
		AMP = cat.ampEnvelope || null;
		if (!AMP) off.push("no ampEnvelope: the amp envelope's times are not drawn");
		return off;
	}

	/* enumerations: index = floor(v * n / 128), value = ceil(i * 128 / n) (MM-P1, the catalogue's enumRule) */
	const eIdx = (v, n) => Math.min(n - 1, Math.floor(v * n / 128));
	const eVal = (i, n) => Math.min(127, Math.ceil(i * 128 / n));
	function enumN(machine, page, i) {
		if (page.startsWith("LF")) return COUNTS.lfo[i] || 0;
		if (page !== "SYN") return 0;
		return (COUNTS.synth[machine] || {})[i] || 0;
	}
	const valueToPage = (m, pg, i, raw) => { const n = enumN(m, pg, i); return n ? eIdx(raw, n) : raw; };
	/* back to firmware units; an unchanged index keeps the base's raw value */
	function valueToFw(m, pg, i, v, baseRaw) {
		const n = enumN(m, pg, i);
		if (!n) return cl(v);
		if (baseRaw != null && eIdx(baseRaw, n) === v) return baseRaw;
		return eVal(cl(v, 0, n - 1), n);
	}
	/* B-049: the AMP page's envelope in time. ATK, DEC and REL are times, not the tempo's; HOLD counts sixteenths of
	   the tempo (15000 / bpm ms each). attackMs: the trig to 90 %. fallMs: DEC after HOLD and REL after a NOTE OFF, the
	   ms to fall 20 dB (the fall is exponential), Infinity at 127 (DEC 127 holds until the NOTE OFF, REL 127 never
	   fades). valueFor: the value whose time is nearest (a dragged handle). All null before the catalogue. */
	const ampEnv = {
		ready: () => !!AMP,
		attackMs: v => AMP ? AMP.attackMs[cl(v)] : null,
		holdMs: (v, bpm) => AMP ? AMP.holdSixteenths[cl(v)] * 15000 / (bpm || 120) : null,
		fallMs: v => AMP ? (AMP.fallMs[cl(v)] ?? Infinity) : null,
		valueFor(kind, ms, bpm) {
			if (!AMP) return null;
			const at = kind === "attack" ? ampEnv.attackMs : kind === "hold" ? v => ampEnv.holdMs(v, bpm) : ampEnv.fallMs;
			let best = 0;
			for (let v = 1; v < 128; v++) if (Math.abs(at(v) - ms) < Math.abs(at(best) - ms)) best = v;
			return best;
		}
	};
	const machineName = id => ID2M[id] ?? null;
	const bit = (mask, t) => (mask >> t) & 1;

	/* ---------------- T7-T16 ---------------- */
	const FIRST = 12, END = 22;	// T7 and the end
	const SECOND = 24, SECONDS = 40;	// the first track's sound B and the end
	const isSecond = t => t >= SECOND;
	const isSynth = t => t < 6 || t >= FIRST;
	const secondOf = t => SECOND + (t < 6 ? t : t - 6);
	/* a document's part with track t, and t's place there: the document itself, or a layer of its `more` */
	const partOf = (d, t) => t < FIRST ? d : d.more?.[Math.floor((t - FIRST) / 6)];
	const placeIn = t => t < FIRST ? t : (t - FIRST) % 6;
	/* the layers with the number of their first track: [part, first] (`all`: the engine plays sixteen tracks) */
	const partsOf = (d, all, blank) => all ? [[d, 0], [d.more?.[0] ?? blank(), FIRST], [d.more?.[1] ?? blank(), FIRST + 6]] : [[d, 0]];
	/* what T7-T16 are without a `more` (mmBlankLayer): a Ground sine each, no steps */
	const LFO0 = [0, 64, 0, 0, 0, 64, 0, 0];	// DEST 4 of 8: 2OCT
	const blankTrack = () => ({
		machine: MACH["GND-SIN"].id, input: null, outputs: 1, trigPos: null,
		pages: [[...synDefaults("GND-SIN")], [0, 0, 64, 64, 64, 64, 64, 0], [0, 127, 0, 0, 0, 32, 64, 64], [64, 64, 0, 64, 64, 28, 0, 127], LFO0, LFO0, LFO0, [6, 100, 64, 0, 0, 0, 0, 0]],
		assign: { page: Array(12).fill(0), dest: [1, ...Array(11).fill(0)], add: [63, ...Array(11).fill(0)] }
	});
	const blankKit = () => ({
		levels: Array(6).fill(100), tracks: Array.from({ length: 6 }, blankTrack),
		trackMasks: { mirror: 0, hpf: 0, lpf: 0, portamento: 0, legatoAmp: 0, legatoFilter: 0, legatoLfo: 0 }
	});
	/* what goes with a sound B, beside its seven pages: MIX (its page 7: on, BLEND, movement, speed, DRIVE, WIDE, SPACE, VOICES)
	   and TEX (page 8, kept in its multiEnv: NOISE, its kind, BREATHE, RATE, VARY, WEAR); mmLayers.h has the start values */
	const MIX0 = [0, 64, 0, 24, 0, 0, 0, 0], TEX0 = [0, 0, 0, 48, 0, 0];
	const EXTRA = { 7: "MIX", 8: "TEX" };
	const blankSeconds = () => { const k = blankKit(); for (const x of k.tracks) { x.pages[7] = [...MIX0]; x.multiEnv = [...TEX0]; } return k; };
	const secondTrack = (part, x, k, first) => { const s = kitTrack(part, x, k, first); s.v.MIX = [...x.pages[7]]; s.v.TEX = [...(x.multiEnv || TEX0)]; return s; };
	const blankSecond = t => { const k = blankSeconds(); return secondTrack(k, k.tracks[0], 0, t); };
	const ODD = Array.from({ length: 32 }, (_, k) => k * 2 + 1);
	const blankPattern = () => ({
		tracks: Array.from({ length: 6 }, () => ({ trig: [], amp: [], filter: [], lfo: [], noteOff: [], notes: [], chord: [], slide: [], swing: ODD, transpose: 0, scale: 0, key: 0,
			arp: { mode: 0, play: 0, speed: 5, range: 0, ojmp: 0, trigs: 7, length: 8, steps: Array(16).fill(64) } })),
		chordNotes: [], locks: []
	});

	/* ---------------- kit ---------------- */
	/* -> the page's kit (captureKit() shape). `global` gives the MIDI tracks' channel and CCs; `all`: with T7-T16. */
	function kitToPage(d, global, all) {
		const tracks = [];
		for (const [part, first] of partsOf(d, all, blankKit)) part.tracks.forEach((x, t) => { if (first + t < END) tracks[first + t] = kitTrack(part, x, t, first); });
		let second;
		if (all) {
			second = [];
			for (let n = 0; n < 3; n++) {
				const part = d.more?.[2 + n] ?? blankSeconds(), first = SECOND + 6 * n;
				part.tracks.forEach((x, k) => { if (first + k < SECONDS) second[first + k] = secondTrack(part, x, k, first); });
			}
		}
		const midi = d.tracks.map((x, t) => ({
			v: { MID: [...x.pages[7]] },
			cc: global ? [...global.midiSeq.ccs[t]] : [1, 2, 7, 10],
			ch: global ? global.midiSeq.channels[t] + 1 : 11 + t,
			name: "MIDI " + (t + 1)
		}));
		const e = d.tracks[0].multiEnv || [0, 0, 0, 0, 0, 0];
		/* MULTI TRIG (MM-P4): the page counts the split track from 1 */
		const mt = d.multiTrig;
		const multi = mt ? { mode: mt.mode, splitKey: mt.splitKey, splitTrack: mt.splitTrack + 1, timing: mt.timing } : undefined;
		return { tracks, second, midi, multi, menv: { ATK: e[0], DEC: e[1], SUS: e[2], REL: e[3], PORT: e[4] } };
	}
	/* track t of a part of the kit. T7-T16's trig position is a place among the sixteen (0-15): here its track number */
	function kitTrack(d, x, t, first) {
		const M = d.trackMasks, to = x.trigPos ?? null;
		const m = machineName(x.machine) ?? "GND-GND";
		const v = {};
		PAGES.forEach((pg, p) => v[pg] = x.pages[p].map((r, i) => valueToPage(m, pg, i, r)));
		const tabs = {};
		TABS.forEach(([tab, src]) => tabs[tab] = [0, 1].map(r => {
			const k = src * 2 + r;
			return { pg: x.assign.page[k], d: x.assign.dest[k], add: cl(x.assign.add[k] + 64) };
		}));
		return {
			m, name: machName(m), v, lev: d.levels[t],
			out: { AB: !!(x.outputs & 1), CD: !!(x.outputs & 2), EF: !!(x.outputs & 4) },
			inp: x.input == null ? null : INPUTS[x.input] ?? INPUTS[0], trigpos: first && to > 5 ? to + 6 : to, port: bit(M.portamento, t) ? 0 : 1,
			leg: { amp: bit(M.legatoAmp, t), flt: bit(M.legatoFilter, t), lfo: bit(M.legatoLfo, t) },
			assign: { mirr: !!bit(M.mirror, t), hpf: !!bit(M.hpf, t), lpf: !!bit(M.lpf, t), tabs }
		};
	}
	const kitName = d => d.nameBytes && /^ff/i.test(d.nameBytes) ? "" : d.name;
	/* An unused slot: the firmware marks it with a first name byte of 0xff. A cleared kit is empty too (no name, six
	   GND-SIN tracks, or sixteen); any other kit without a name is a kit. */
	const kitEmpty = d => !!(d.nameBytes && /^ff/i.test(d.nameBytes)) || (!d.name.trim() && [d, ...(d.more || [])].every(p => (p.tracks || []).every(t => machineName(t.machine) === "GND-SIN")));

	/* ---------------- pattern ---------------- */
	function arpToPage(a, synth) {
		return {
			MODE: a.mode, PLAY: a.play, SPD: a.speed + 1, RNGE: a.range + 1, OJMP: a.ojmp,
			amp: synth ? a.trigs & 1 : 1, flt: synth ? (a.trigs >> 1) & 1 : 1, lfo: synth ? (a.trigs >> 2) & 1 : 1,
			len: a.length, rhy: a.steps.map(v => v !== 255), ofs: a.steps.map(v => v === 255 ? 0 : v - 64)
		};
	}
	const trnToPage = x => ({ TRACK: x.transpose + 64, SCALE: x.scale, KEY: x.key });
	/* lock key as the page writes it: synth track "t|PG.i", a MIDI track's page "(t+6)|MID.i" */
	const lockKey = (track, page, param) => page === 7 ? (track + 6) + "|MID." + param : track + "|" + PAGES[page] + "." + param;
	function parseLockKey(k) {
		const [t, pid] = k.split("|"), [pg, i] = pid.split(".");
		return pg === "MID" ? { track: +t - 6, page: 7, param: +i } : { track: +t, page: PAGES.indexOf(pg), param: +i };
	}
	const hasTrigs = d => [d, ...(d.more || [])].some(p => p.tracks.some(x => x.trig.length || x.amp.length || x.filter.length || x.lfo.length))
		|| d.midiTracks.some(x => x.trig.length);

	/* -> the page's pattern (capturePat() shape; `tr` by track number). `kit` (a page kit) names the machines for the
	   locks; `all`: with T7-T16. */
	function patternToPage(d, kit, all) {
		const tr = [], parts = partsOf(d, all, blankPattern);
		for (const [part, first] of parts) part.tracks.forEach((x, t) => {
			if (first + t >= END) return;
			const T = new Set(x.trig), A = new Set(x.amp), F = new Set(x.filter), L = new Set(x.lfo), O = new Set(x.noteOff);
			const N = new Map(x.notes), C = new Set(x.chord), chord = {};
			part.chordNotes.forEach(([ct, s, n]) => { if (ct === t) (chord[s] = chord[s] || []).push(n); });
			const steps = Array(64).fill(null);
			for (let s = 0; s < 64; s++) {
				if (O.has(s)) { steps[s] = { off: 1 }; continue; }
				if (!(T.has(s) || A.has(s) || F.has(s) || L.has(s))) continue;
				const st = { a: +A.has(s), f: +F.has(s), l: +L.has(s) };
				if (N.has(s)) st.n = [N.get(s), ...(C.has(s) ? chord[s] || [] : [])];	// no note: pitchless
				if (!T.has(s)) st.notrig = 1;	// envelope bits without the trig bit (TRIG SELECT)
				steps[s] = st;
			}
			tr[first + t] = { steps, slide: [...x.slide], swing: [...x.swing], arp: arpToPage(x.arp, true), tr: trnToPage(x) };
		});
		d.midiTracks.forEach((x, t) => {
			const T = new Set(x.trig), N = new Set(x.note), O = new Set(x.noteOff), notes = {};
			d.midiNotes.forEach(([mt, s, n]) => { if (mt === t) (notes[s] = notes[s] || []).push(n); });
			const steps = Array(64).fill(null);
			for (let s = 0; s < 64; s++) {
				if (O.has(s)) { steps[s] = { off: 1 }; continue; }
				if (!T.has(s)) continue;
				const st = { a: 1, f: 1, l: 1 };
				// The pool can retain entries whose note bit is clear. As in the core's stepAt, those
				// are not new pitches: showing them would write them back during a track edit.
				if (N.has(s) && notes[s]) st.n = notes[s];
				steps[s] = st;
			}
			tr[6 + t] = { steps, slide: [...x.slide], swing: [...x.swing], arp: arpToPage(x.arp, false), tr: trnToPage(x) };
		});
		const locks = parts.flatMap(([part, first]) => part.locks.filter(l => first + l.track < END).map(l => {
			const t = first + l.track, m = kit?.tracks[t]?.m, pg = l.page === 7 ? "MID" : PAGES[l.page];
			return [lockKey(t, l.page, l.param), l.steps.map(([s, v]) => [s, l.page === 7 ? v : valueToPage(m, pg, l.param, v)])];
		}));
		return { len: d.length, mult: d.multiplier, swingAmt: d.swingAmount + 50, patTrn: d.patternTranspose + 64, tr, locks };
	}

	/* ---------------- song ---------------- */
	/* the rows with T7-T16's transposes and mutes beside each (`more`), as the row commands carry them */
	const songRows = d => d.more ? d.rows.map((r, i) => r.more ? r : Object.assign({}, r, { more: d.more.map(l => ({ mutes: l.rows[i]?.mutes ?? 0, trackTranspose: l.rows[i]?.trackTranspose ?? Array(6).fill(0) })) })) : d.rows;
	/* a song row -> the page's (`i` its place: a HALT row's target; `lenOf(pattern)`: that pattern's length, for
	   "full pattern" rows) */
	function rowToPage(r, i, lenOf) {
		if (r.kind === "end") return { type: "end" };
		if (r.kind === "loop") return { type: "loop", to: r.target, count: r.repeats || Infinity };
		if (r.kind === "jump") return { type: "jump", to: r.target };
		if (r.kind === "halt") return { type: "halt", to: i };
		const o = { pat: r.pattern, rep: r.repeats + 1 };
		if (r.transpose) o.trn = r.transpose + 64;
		const tt = [...r.trackTranspose, ...r.midiTranspose, ...(r.more || []).flatMap(l => l.trackTranspose)].slice(0, END);
		if (tt.some(Boolean)) o.ttr = tt.map(v => v + 64);
		if (r.offset) o.ofs = r.offset;
		if (r.length !== lenOf(r.pattern) - r.offset) o.len = r.length;
		if (r.tempo != null) o.bpm = r.tempo;
		const mu = [];
		for (let k = 0; k < 6; k++) if (bit(r.mutes, k)) mu.push(k);
		for (let k = 0; k < 6; k++) if (bit(r.midiMutes, k)) mu.push(k + 6);
		(r.more || []).forEach((l, n) => { for (let k = 0; k < 6; k++) if (bit(l.mutes, k) && FIRST + 6 * n + k < END) mu.push(FIRST + 6 * n + k); });
		if (mu.length) o.mutes = mu;
		return o;
	}
	const songToPage = (d, lenOf) => songRows(d).map((r, i) => rowToPage(r, i, lenOf));
	/* the page's row -> a song row for the row intents (rowSet, rowInsert), at place `i`, on top of `b` (the row it
	   replaces: what the page does not show rides along); `all`: the engine plays sixteen tracks */
	const ROW0 = { kind: "pattern", pattern: 0, target: 0, repeats: 0, mutes: 0, midiMutes: 0, offset: 0, length: 16, transpose: 0,
		trackTranspose: [0, 0, 0, 0, 0, 0], midiTranspose: [0, 0, 0, 0, 0, 0], tempo: null, x3: 0, x21: 0 };
	function rowToFw(r, b, i, lenOf, all) {
		const o = clone(b || ROW0);
		const kind = r.type || "pattern";
		o.kind = kind;
		if (kind === "end") { o.pattern = 255; return o; }
		if (kind !== "pattern") {
			o.pattern = 254;
			o.target = cl(kind === "halt" ? i : r.to, 0, 199);
			o.repeats = kind === "loop" ? (r.count === Infinity ? 0 : cl(r.count, 1, 63)) : o.repeats;
			return o;
		}
		o.pattern = cl(r.pat);
		o.repeats = cl(r.rep - 1, 0, 63);
		o.transpose = r.trn != null ? cl(r.trn) - 64 : 0;
		const tt = r.ttr || Array(12).fill(64);
		o.trackTranspose = tt.slice(0, 6).map(v => cl(v) - 64);
		const more = all || b?.more;
		if (more) o.more = [0, 1].map(n => ({
			mutes: (r.mutes || []).filter(k => k >= FIRST + 6 * n && k < FIRST + 6 * (n + 1)).reduce((m, k) => m | 1 << (k - FIRST - 6 * n), 0),
			trackTranspose: Array.from({ length: 6 }, (_, k) => cl(tt[FIRST + 6 * n + k] ?? 64) - 64)
		}));
		o.midiTranspose = tt.slice(6, 12).map(v => cl(v) - 64);
		o.offset = cl(r.ofs || 0, 0, 63);
		o.length = cl(r.len ?? (lenOf(o.pattern) - o.offset), 1, 64);
		o.tempo = r.bpm != null ? r.bpm : null;
		const mu = r.mutes || [];
		o.mutes = mu.filter(k => k < 6).reduce((m, k) => m | 1 << k, 0);
		o.midiMutes = mu.filter(k => k >= 6 && k < FIRST).reduce((m, k) => m | 1 << (k - 6), 0);
		return o;
	}

	/* ---------------- global ---------------- */
	/* MULTI MAP (MULTIMAP EDIT, MM-P4): the page's rows {hi, pat (-1 = CUR), ofs (0 = ---, else offset + 1),
	   len, trn (64-centred), tim (0 DIR, 1 2 4 8 16 32)}; the ranges end where an upper key repeats */
	const s8 = v => v > 127 ? v - 256 : v;
	function mapToPage(g) {
		const [hi, pat, ofs, len, trn, tim] = g.multiMap, rows = [];
		for (let r = 0; r < hi.length; r++) {
			if (r && hi[r] <= hi[r - 1]) break;
			rows.push({ hi: hi[r], pat: pat[r] === 255 ? -1 : pat[r], ofs: ofs[r] === 255 ? 0 : ofs[r] + 1, len: len[r], trn: cl(s8(trn[r]) + 64), tim: tim[r] });
		}
		return rows;
	}
	/* ---------------- modulators (md-desk/modulators, run by the plug-in) ---------------- */
	/* The Control workspace's app sources and links (ctlSetup(): LFO {SHAPE, RATE, DEPTH}, Random
	   {RATE, SMOOTH}; links {src, t, pid "SYN.3", min, max, curve, inv}) <-> the plug-in's setup.
	   A link's param is the kit document's page index * 8 + the parameter (PAGES order). The page's
	   LFO shapes are LWAVE indices (TRI SAW SQR EXP RMP RND, the page's SAW falls); the ModEngine's
	   are 0 triangle, 1 saw (rising), 2 square, 3 linear decay, 4 exp decay, 5 random. Targets on
	   MIDI tracks (t 6-11, the MID page) are not modulated by the plug-in: they are left out. */
	const SHAPE_FW = { 0: 0, 2: 3, 4: 2, 6: 4, 8: 1, 10: 5 };
	const SHAPE_PAGE = { 0: 0, 1: 8, 2: 4, 3: 2, 4: 6, 5: 10 };
	const RATES = ["1/16", "1/8", "1/4", "1/2", "1", "2", "4"];
	function modToFw(setup) {
		const sources = setup.sources.map(x => ({
			id: x.id, label: x.label, kind: x.kind === "lfo" ? "lfo" : "random",
			shape: x.kind === "lfo" ? SHAPE_FW[x.SHAPE] ?? SHAPE_FW[x.SHAPE & ~1] ?? 0 : 0,
			rate: RATES.includes(x.RATE) ? x.RATE : "1/2",
			depth: x.kind === "lfo" ? cl(x.DEPTH ?? 100, 0, 100) : 100,
			smooth: x.kind === "lfo" ? 30 : cl(x.SMOOTH ?? 30)
		}));
		const links = setup.links.map(l => {
			const [pg, i] = l.pid.split("."), p = PAGES.indexOf(pg);
			if (!(l.t >= 0 && l.t < END && isSynth(l.t)) || p < 0) return null;
			return { source: l.src, track: l.t, param: p * 8 + +i, min: cl(l.min), max: cl(l.max), curve: l.curve, invert: !!l.inv };
		}).filter(Boolean);
		return { schema: "mm-desk/modulators", version: 1, sources, links };
	}
	/* only links from a source of the setup: the plug-in's codec leaves the others out, and a link from any other id (an
	   old page's knob link) is not an app link; the knob rows are the plug-in's mappings now (the learn document) */
	function modToPage(d) {
		const ids = new Set(d.sources.map(x => x.id));
		return {
			sources: d.sources.map(x => x.kind === "lfo"
				? { id: x.id, kind: "lfo", label: x.label, val: 64, SHAPE: SHAPE_PAGE[x.shape] ?? 0, RATE: x.rate, DEPTH: x.depth }
				: { id: x.id, kind: "rnd", label: x.label, val: 64, RATE: x.rate, SMOOTH: x.smooth, _t: 64 }),
			links: d.links.filter(l => ids.has(l.source)).map(l => ({ src: l.source, t: l.track, pid: PAGES[l.param >> 3] + "." + (l.param & 7), min: l.min, max: l.max, curve: l.curve, inv: !!l.invert }))
		};
	}

	return {
		kitToPage, kitName, kitEmpty, patternToPage, songToPage, rowToPage, rowToFw, songRows, isSynth, partOf, placeIn, mapToPage,
		modToFw, modToPage, hasTrigs, machineName, isSecond, secondOf, blankSecond, EXTRA, useCatalogue, ampEnv, enumN, valueToPage, valueToFw, lockKey, parseLockKey, TABS
	};
})();
