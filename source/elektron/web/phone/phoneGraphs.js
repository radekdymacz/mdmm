"use strict";
/* The phone version's pictures: small curves of a group of values, icons for the machines, icons for keys. Pure. */
const clamp = (v, a = 0, b = 127) => Math.max(a, Math.min(b, v));
const roughly = i => { const x = Math.sin(i * 127.1 + 3.7) * 43758.5; return x - Math.floor(x); };

/* which drawing a sound group's screen (the desktop tables' names) gets here */
const DRAW = { room: "env", metal: "spec", strike: "atk", grains: "claps", imp: "env", ingate: "drive", chord: "bars", note: "env", lvbal: "pan", taps: "rtrg", verb: "env", eq3: "eq3",
	comp: "comp", sample: "sample", rec: "env", sidwave: "wave", pulse: "pulse", uni: "uni", sub: "osc", enswave: "wave", morph: "fm", drum: "osc", vowel: "resp", fxin: "drive", hplp: "resp",
	sweep: "trem", carrier: "fm", amp: "ahdr", dist: "drive", flt: "filt", fenv: "ahdr", delay: "rtrg", dflt: "band", am: "trem", peq: "eq" };

/* the sound of a Monomachine's wave as the engine plays it: a DigiPRO wave (catalogue.waves, deskCore/deskWaves.h), as ED.morph and ED.enswave of the
   computer's page draw it: DPRO-WAVE plays the next wave up to WP in each cycle, DPRO-DDRW mixes two; the SID's waves and pulse, SWAVE-ENS's saw to pulse; the first note's drum of DPRO-BBOX from STRT on (ED.sidwave, ED.pulse, ED.drum). null: another group */
function digipro(kind, v, n, waves) {
	const i = a => n.indexOf(a), val = a => v[i(a)] || 0, one = (w, p) => { const x = p * w.length, k = Math.floor(x), a = w[k % w.length]; return a + (w[(k + 1) % w.length] - a) * (x - k); };
	let a, b, mix = null, wp = 0;
	const sid = graph.machine === "SID-6581", high = (at, k, x) => ({ at: u => .48 + .42 * at(u * 2 % 1), x, k });
	if (kind === "sidwave" && waves.sid) {
		const m = waves.sid[0], top = Math.max(1, ...m.map(Math.abs)), w = Math.min(4, val("WAVE") * 5 >> 7);
		return high([p => 1 - 4 * Math.abs(p - .5), p => 2 * p - 1, p => p < .5 ? 1 : -1, p => one(m, p) / top, p => roughly(Math.floor(p * 16)) * 2 - 1][w], undefined, null);
	}
	if (kind === "pulse" && i("PW") >= 0) { const pw = val("PW"), d = sid ? clamp(1 - Math.abs(pw - 64) / 128, .5, .985) : clamp(.5 - Math.abs(pw - 64) / 64 * .46, .03, .97); return high(p => p < d ? 1 : -1, i("PW"), d / 2); }
	if (kind === "enswave" && i("PW") >= 0) {
		const w = val("WAVE") / 256, d = (.01 + val("PW") * 1.96 / 128) % 1, up = .045 - .154 * w, dn = .045 - .027 * w, mean = dn * (1 - d) + (up - dn) / 2, at = p => up + (p >= d ? dn : 0) - (up + dn) * p - mean;
		let top = .001; for (let k = 0; k < 64; k++) top = Math.max(top, Math.abs(at(k / 64)));
		return high(p => at(p) / top, i("WAVE"), val("WAVE") / 127);
	}
	if (kind === "rec" && waves.rec) {
		const shape = waves.rec[val("REC") * waves.rec.length >> 7] || "", s = val("STRT") / 128 * .9; let turn = 0;
		return { at: u => .48 + .42 * (turn ^= 1, turn ? 1 : -1) * (parseInt(shape.substr(Math.min(63, Math.floor((s + u * (1 - s)) * 64)) * 2, 2), 16) || 0) / 255, x: 0, k: i("STRT") };
	}
	if (kind === "drum" && waves.drums) {
		const n = graph.note ?? 48, d = waves.drums[(n % 24 + 24) % 24], N = d.length / 2, top = Math.max(1, ...d.map(Math.abs)), s = val("STRT") / 256, f = 2 ** ((val("PTCH") - 64) / 32 + (Math.floor(n / 24) - 2) / 2); let turn = 0;
		return { at: u => { const k = Math.floor((s + u * f) * N); return .48 + .42 * (k < N ? d[k * 2 + (turn ^= 1)] / top : 0); }, x: s, k: i("STRT") };
	}
	if (kind === "morph" && i("WAVE") >= 0) { const k = val("WAVE") >> 2; a = waves.single[k]; b = waves.single[k + 1]; wp = val("WP") / 128; }
	else if (kind === "morph" && i("WAV1") >= 0) { a = waves.digipro[val("WAV1") >> 1]; b = waves.digipro[val("WAV2") >> 1]; mix = val("MIX") / 127; }
	else if (kind === "enswave" && n.length === 1 && i("WAVE") >= 0) a = b = waves.digipro[val("WAVE") >> 1];
	if (!a || !b) return null;
	const top = Math.max(1, ...a.map(Math.abs), ...b.map(Math.abs));
	return { at: u => { const p = u * 2 % 1, y = mix != null ? one(a, p) * (1 - mix) + one(b, p) * mix : one(p < wp ? b : a, p); return .48 + .42 * y / top; }, x: mix != null ? mix : a === b ? null : wp / 2, k: i(mix != null ? "MIX" : "WP") };
}

/* AMP DIST of the Monomachine, in to out: below 64 quieter, above it a hard clip (ED.dist, fnaMmChainFloat.h) */
function mmDist(v) {
	if (v < 64) { const q = Math.exp(.0388485 * (4 * v - 256)); return u => u * q; }
	const d = v / 64 - 1, j = Math.floor(d * 256), x2 = j * j / 1079.9, s = j < 33 ? 1 / (1 + x2) : Math.max(1 / Math.sqrt(2 + 2 * x2), .35355), G = (.016211 + .98378 * d * d) / .016211;
	return u => clamp(.28 * G * u, -1, 1) * s / .28;
}

/* a group's curve in a 200 x 100 field and its handles: {d, pts: [{x, y (percent), kx, ky (which value a drag sideways, up moves)}]}
   v: the values 0-127, n: their names */
function graph(kind, v, n = [], fine = 72) {
	const waves = graph.mm && graph.waves ? digipro(kind, v, n, graph.waves) : null;
	kind = waves ? "digipro" : DRAW[kind] || kind;
	const p = i => v[i] == null ? .5 : v[i] / 127, pts = [];
	let d = "";
	const L = (x, y, m) => { d += (m ? "M" : "L") + (x * 200).toFixed(1) + " " + ((1 - y) * 88 + 6).toFixed(1); };
	const curve = f => { for (let i = 0; i <= fine; i++) L(i / fine, clamp(f(i / fine), 0, 1), !i); };
	const dot = (x, y, kx, ky) => pts.push({ x: clamp(x, .03, .97) * 100, y: (1 - clamp(y, .04, .96)) * 88 + 6, kx, ky });
	const at = (...names) => names.map(a => n.indexOf(a)).find(i => i >= 0) ?? -1, tau = 6.283;
	switch (kind) {
	case "digipro": for (let i = 0; i <= fine * 3; i++) L(i / fine / 3, waves.at(i / fine / 3), !i); if (waves.x != null) dot(waves.x, .92, waves.k, undefined); break;
	case "pitch": {
		const r = at("RAMP", "BUMP", "BEND"), e = at("RDEC", "BENV"), f = u => .12 + .35 * p(0) + .5 * (r < 0 ? 0 : n[r] === "BEND" ? p(r) - .5 : p(r)) * Math.exp(-u * (3 + 16 * (1 - (e < 0 ? .5 : p(e)))));
		curve(f); dot(.96, f(.96), undefined, 0); if (r >= 0) dot(e < 0 ? .06 : .06 + .5 * p(e), f(e < 0 ? .06 : .06 + .5 * p(e)), e < 0 ? undefined : e, r); break;
	}
	case "env": {
		const e = Math.max(0, at("DEC", "ADEC", "FDEC", "LEN", "SUS")), h = at("HOLD", "AHLD", "FHLD", "HLD"), a = at("ATT", "FATK", "ATCK"), A = a < 0 ? .015 : .015 + .2 * p(a), H = A + (h < 0 ? 0 : .3 * p(h)), f = u => Math.exp(-u * (1.2 + 11 * (1 - p(e))));
		curve(u => u < A ? u / A * .95 : u < H ? .95 : f(u - H) * .95);
		if (a >= 0) dot(A, .95, a); if (h >= 0) dot(H, .95, h); dot(H + .06 + .45 * p(e), f(.06 + .45 * p(e)) * .95, e); break;
	}
	case "ahdr": {
		const h = at("HOLD"), e = Math.max(1, at("DEC")), l = at("REL"), A = .02 + .22 * p(0), H = A + (h < 0 ? .02 : .22 * p(h)), D = H + .06 + .3 * p(e), R = l < 0 ? D : D + .02 + .18 * p(l);
		L(0, .03, 1); L(A, .94); L(H, .94);
		for (let i = 1; i <= 16; i++) L(H + (D - H) * i / 16, .3 + .64 * Math.exp(-3 * i / 16));
		for (let i = 1; i <= 12; i++) L(D + (R - D + .001) * i / 12, .33 * Math.exp(-3 * i / 12) + .03);
		L(1, .04); dot(A, .94, 0); if (h >= 0) dot(H, .94, h); dot((H + D) / 2, .44, e); if (l >= 0) dot(R - .02, .08, l); break;
	}
	case "wave": { const g = 1 + 9 * p(v.length - 1); curve(u => .5 + .42 * Math.tanh(g * (Math.sin(u * tau * 2) + .3 * p(0) * Math.sin(u * tau * 6))) / Math.tanh(g)); dot(.12, .92, 0, v.length - 1); break; }
	case "pulse": { const w = .5 + .45 * (p(0) - .5) * 2 * .9; curve(u => (u * 3) % 1 < w ? .9 : .1); dot(w / 3, .9, 0, 1); break; }
	case "uni": curve(u => .5 + .4 * (.6 * (((u * 3) % 1) * 2 - 1) + .4 * p(0) * (((u * (3 + 1.5 * p(1))) % 1) * 2 - 1))); dot(.5, .5, 1, 0); break;
	case "osc": curve(u => .5 + .45 * Math.sin(u * tau * (3 + 9 * p(0))) * Math.exp(-u * (1 + 7 * (1 - p(1))))); dot(.1 + .5 * p(1), .5, 1, 0); break;
	case "fm": curve(u => .5 + .42 * Math.sin(u * tau * 2 + (.4 + 4 * p(v.length > 1 ? 1 : 0)) * Math.sin(u * tau * Math.round(2 + 7 * p(0))))); dot(.15 + .7 * p(0), .15 + .7 * p(1), 0, v.length > 1 ? 1 : 0); break;
	case "noise": curve(u => .5 + .46 * (roughly(Math.round(u * fine)) * 2 - 1) * (.2 + .8 * p(0)) * Math.exp(-u * (1 + 6 * (1 - p(1))))); dot(.2 + .5 * p(1), .5, v.length > 1 ? 1 : 0, 0); break;
	case "atk": curve(u => .08 + .85 * p(0) * Math.exp(-u * 30) + (.3 * p(1) * roughly(Math.round(u * fine)) + .4) * Math.exp(-u * 4)); dot(.02, .48 + .45 * p(0), undefined, 0); if (v.length > 1) dot(.25, .3 + .2 * p(1), undefined, 1); break;
	case "resp": {
		const one = v.length < 2, h = .1 + .35 * p(0), l = one ? 2 : .55 + .42 * p(1);
		curve(u => .06 + .74 / (1 + Math.exp(-(u - h) * 28)) / (1 + Math.exp((u - l) * 28))); dot(h, .45, 0); if (!one) dot(l, .45, 1); break;
	}
	case "filt": case "band": {
		const w = Math.max(1, at("FLTW", "WDTH", "DWID")), q = at("FLTQ", "HPQ"), r = at("LPQ"), h = .04 + .6 * p(0), l = clamp(h + .04 + .75 * p(w), 0, 1.05), Q = q < 0 ? 0 : p(q), R = r < 0 ? 0 : p(r);
		const f = u => .05 + .6 / (1 + Math.exp(-(u - h) * 30)) / (1 + Math.exp((u - l) * 30)) + .33 * Q * Math.exp(-(((u - h - .03) / .045) ** 2)) + .33 * R * Math.exp(-(((u - l + .03) / .045) ** 2));
		curve(f); dot(h + .03, f(h + .03), 0, q < 0 ? undefined : q); dot(l - .03, f(l - .03), w, r < 0 ? undefined : r); break;
	}
	case "eq": { const f = u => .5 + (p(1) - .5) * .86 * Math.exp(-(((u - .12 - .76 * p(0)) / .13) ** 2)); curve(f); dot(.12 + .76 * p(0), f(.12 + .76 * p(0)), 0, 1); break; }
	case "eq3": {
		const q = (nm, i) => { const j = at(nm); return j < 0 ? i : j; }, LF = q("LF", 0), LG = q("LG", 1), PF = q("PF", 2), PG = q("PG", 3), PQ = q("PQ", 4), HF = q("HF", 5), HG = q("HG", 6);
		const lf = .02 + .3 * p(LF), hf = .68 + .3 * p(HF), pf = .1 + .8 * p(PF), w = .05 + .18 * (1 - p(PQ));
		const f = u => .5 + (p(LG) - .5) * .8 / (1 + Math.exp((u - lf) * 30)) + (p(HG) - .5) * .8 / (1 + Math.exp(-(u - hf) * 30)) + (p(PG) - .5) * .8 * Math.exp(-(((u - pf) / w) ** 2));
		curve(f); dot(.03, f(.03), LF, LG); dot(pf, f(pf), PF, PG); dot(.97, f(.97), HF, HG); break;
	}
	case "comp": {
		const i = at("TRHD", "THRS"), r = at("RTIO", "RAT"), T = .2 + .7 * p(i < 0 ? 0 : i), k = 1 - .9 * p(r < 0 ? 1 : r);
		L(0, .04, 1); L(T, .04 + T * .9); L(1, .04 + (T + (1 - T) * k) * .9); dot(T, .04 + T * .9, i < 0 ? 0 : i); dot(.95, .04 + (T + (.95 - T) * k) * .9, undefined, r < 0 ? 1 : r); break;
	}
	case "srr": { const s = Math.round(30 - 26 * p(0)); curve(u => .5 + .42 * Math.sin(Math.floor(u * s) / s * tau * 1.5)); dot(.12 + .76 * p(0), .1, 0); break; }
	case "drive": {
		if (graph.mm && n[0] === "DIST" && v.length === 1) { const f = mmDist(v[0]); curve(u => .5 + .44 / 1.3 * f(u * 2 - 1)); dot(.8, .5 + .44 / 1.3 * f(.6), undefined, 0); break; }
		 const g = 1 + 7 * (n[0] === "DIST" && v.length === 1 ? Math.abs(p(0) - (graph.mm ? .5 : 0)) * (graph.mm ? 2 : 1) : p(0)); curve(u => .5 + .44 * Math.tanh((u * 2 - 1) * g) / Math.tanh(g)); dot(.5 + .5 / g, .5 + .44 * .76 / Math.tanh(g), undefined, 0); break; }
	case "pan": { const x = .08 + .84 * p(1), y = .12 + .8 * p(0); L(.03, .04, 1); L(.97, .04); L(.5, .04, 1); L(.5, .14); L(x, .04, 1); L(x, y); dot(x, y, 1, 0); break; }
	case "sends": L(.3, .04, 1); L(.3, .1 + .82 * p(0)); L(.7, .04, 1); L(.7, .1 + .82 * p(1)); dot(.3, .1 + .82 * p(0), undefined, 0); dot(.7, .1 + .82 * p(1), undefined, 1); break;
	case "bars": v.forEach((_, i) => { const x = (i + .5) / v.length; L(x, .02, 1); L(x, .06 + .86 * p(i)); dot(x, .06 + .86 * p(i), undefined, i); }); break;
	case "rtrg": {
		const f = at("FB", "DFB"), t = Math.max(0, at("TIME", "DTIM", "RTIM")), g = .04 + .2 * p(t), k = f < 0 && at("RTRG") >= 0 ? 1 + Math.round(p(at("RTRG")) * 7) : 14, keep = f < 0 ? .85 : .2 + .78 * p(f);
		for (let i = 0; i <= k && .03 + i * g < 1; i++) { L(.03 + i * g, .02, 1); L(.03 + i * g, .92 * Math.pow(keep, i)); }
		dot(.03 + g, .92 * keep, t, f < 0 ? at("RTRG") : f); break;
	}
	case "spec": for (let i = 0; i < 16; i++) { const h = clamp(.12 + .78 * Math.pow(.62 + .36 * p(0), i) * (.55 + .45 * roughly(i + Math.round(p(1) * 9))), 0, 1); L((i + .5) / 16, .02, 1); L((i + .5) / 16, h); } dot(.1 + .8 * p(0), .6, 0, v.length > 1 ? 1 : 0); break;
	case "claps": { const w = .05 + .07 * p(1); curve(u => { let s = 0; for (let i = 0; i < 4; i++) if (u > i * w) s = Math.max(s, Math.exp(-(u - i * w) * (i === 3 ? 5 : 26))); return .05 + .88 * s; }); dot(3 * w, .93, 1, 0); break; }
	case "trem": curve(u => .5 + .44 * (.1 + .9 * p(0)) * Math.sin(u * tau * (1 + 7 * p(1)))); dot(.12 + .76 * p(1), .5 + .4 * p(0), v.length > 1 ? 1 : 0, 0); break;
	case "sample": { const a = p(0), b = p(1); for (let i = 0; i < 60; i++) { const x = (i + .5) / 60, h = (.1 + .38 * roughly(i)) * Math.exp(-(i % 15) / 7) * (x >= Math.min(a, b) && x <= Math.max(a, b) ? 1 : .25); L(x, .5 - h, 1); L(x, .5 + h); } dot(a, .5, 0); dot(b, .5, 1); break; }
	default: L(0, .06, 1); L(1, .94); dot(p(0), .06 + .88 * p(0), 0, 0);	/* one value: where it stands between low and high */
	}
	return { d, pts };
}

/* the LFO's six shapes a key shows, and their names on each machine */
const WAVES = {
	tri: u => u < .5 ? u * 2 : 2 - u * 2, saw: u => 1 - u, up: u => u, sqr: u => u < .5 ? 1 : 0, lin: u => Math.max(0, 1 - u * 1.4), exp: u => Math.exp(-u * 4), iexp: u => 1 - Math.exp(-u * 4),
	rmp: u => u < .7 ? u / .7 : 1, rnd: u => roughly(Math.floor(u * 4) + 2), sin: u => .5 + .5 * Math.sin(u * 6.283)
};
/* cycles of a wave over 200 x 100 */
function waveLine(f, cycles, depth = 1, fine = 96) {
	let d = "";
	for (let i = 0; i <= fine; i++) { const u = i / fine * cycles; d += (i ? "L" : "M") + (i / fine * 200).toFixed(1) + " " + (50 - (f(u % 1) - .5) * 80 * depth).toFixed(1); }
	return d;
}

const ICONS = (() => {
	const drums = {
		bd: "M12 4a8 8 0 1 0 0 16 8 8 0 0 0 0-16zM12 9.5a2.5 2.5 0 1 0 0 5 2.5 2.5 0 0 0 0-5zM6 18l-2 3M18 18l2 3", sd: "M4 9c0-2 3.6-3.5 8-3.5S20 7 20 9s-3.6 3.5-8 3.5S4 11 4 9zM4 9v6c0 2 3.6 3.5 8 3.5s8-1.5 8-3.5V9M8 12.2v5.8M12 12.5v6M16 12.2v5.8",
		xt: "M4 7c0-2 3.6-3 8-3s8 1 8 3-3.6 3-8 3-8-1-8-3zM4 7v10c0 2 3.6 3 8 3s8-1 8-3V7", ch: "M3 9.5c3-1.5 15-1.5 18 0M3 12.5c3 1.5 15 1.5 18 0M12 3v5.5M12 13.5V21M8 21h8", cy: "M3 11 20 5.5M3 11c3 1 14-2.5 17-5.5M12 8.5V21M8 21h8",
		cp: "M7 21c-3-2-3.5-5-2-8l3-6 1.5.8L8 12l5-7 1.5 1.2L11 12l5-5 1.3 1.3-6 8.7M17 3v2.5M21 5l-2 1.8M21.5 9.5H19", rs: "M4 14c0-2.5 3.6-4 8-4s8 1.5 8 4-3.6 4-8 4-8-1.5-8-4zM3 4l13 11", cb: "M9 7h6l4 12H5zM10 7V4h4v3",
		ma: "M12 3a5 5 0 1 0 0 10 5 5 0 0 0 0-10zM12 13v8M10.5 7h.01M13.5 9h.01", cl: "M4 8 18 4l1.5 3.5-14 4zM5 17l14-3.5 1 3.5-14 3.5z", smp: "M3 12h2M7 8v8M10 5v14M13 9v6M16 6v12M19 10v4M22 12h-1", fx: "M4 7h9M17 7h3M4 17h3M11 17h9M15 4.500v5M9 14.500v5",
		inp: "M12 3a3 3 0 0 0-3 3v6a3 3 0 0 0 6 0V6a3 3 0 0 0-3-3zM6 11v1a6 6 0 0 0 12 0v-1M12 18v3", sine: "M2 12c3-9 7-9 10 0s7 9 10 0", none: "M5 12h14", midi: "M12 3a9 9 0 1 0 0 18 9 9 0 0 0 0-18zM8 12h.01M16 12h.01M9.200 9h.01M14.800 9h.01M12 7.800h.01"
	};
	const synths = {
		FM: "M2 12c1-8 2-8 3 0s2 8 3 0 2-8 4 0 3 8 5 0 3-8 5 0", SAW: "M2 17 9 7v10l7-10v10l6-9", SQR: "M2 17h3V7h6v10h3V7h6v10h2", DP: "M2 12h2V8h3V5h3v4h2v7h3v3h3v-5h2v-2h2", ENS: "M2 8c3-4 6-4 10 0s7 4 10 0M2 13c3-4 6-4 10 0s7 4 10 0M2 18c3-4 6-4 10 0s7 4 10 0",
		VO: "M4 12c3-5 13-5 16 0-3 5-13 5-16 0zM4 12h16", FX: drums.fx, SIN: drums.sine, NOI: "M2 12l2-5 2 9 2-12 2 14 2-10 2 6 2-9 2 12 2-7 2 4", OFF: drums.none, BOX: drums.bd
	};
	return {
		md(m) {
			if (!m || m === "GND-EMPTY") return drums.none;
			const [f, ...r] = m.split("-"), c = r.join("-");
			if (/^(ROM|RAM)/.test(f)) return drums.smp;
			if (f === "INP") return drums.inp;
			if (f === "MID") return drums.midi;
			if (f === "CTR" || f === "NFX") return drums.fx;
			if (f === "GND") return drums.sine;
			return drums[{ BD: "bd", B2: "bd", SD: "sd", S2: "sd", BR: "sd", XT: "xt", MT: "xt", HT: "xt", LT: "xt", XC: "xt", BC: "xt", ML: "xt", CP: "cp", RS: "rs", CB: "cb", CH: "ch", OH: "ch", HH: "ch", CY: "cy", RC: "cy", CC: "cy", TR: "cb", MA: "ma", SH: "ma", TA: "ma", CL: "cl" }[c.split("-").pop()] || "bd"];
		},
		mm(m) { return synths[/^FM/.test(m) ? "FM" : m === "SWAVE-SAW" ? "SAW" : m === "SWAVE-ENS" ? "ENS" : m === "DPRO-BBOX" ? "BOX" : /^(SID|SWAVE)/.test(m) ? "SQR" : /^DPRO/.test(m) ? "DP" : /^VO/.test(m) ? "VO" : /^FX/.test(m) ? "FX" : m === "GND-NOIS" ? "NOI" : m === "GND-GND" ? "OFF" : "SIN"]; }
	};
})();

/* keys: 16 x 16, strokes */
const K = {
	sun: "M8 5a3 3 0 1 0 0 6 3 3 0 0 0 0-6zM8 1v1.500M8 13.500V15M1 8h1.500M13.500 8H15M3.050 3.050l1.060 1.060M11.890 11.890l1.060 1.060M3.050 12.950l1.060-1.060M11.890 4.110l1.060-1.060", moon: "M13.500 9.700A6 6 0 1 1 6.300 2.500a4.800 4.800 0 0 0 7.200 7.200z",
	bar: "M2.500 4v8M13.500 4v8M2.500 8h11", solo: "M3 11V8a5 5 0 0 1 10 0v3M3 9.500h2.500v4H3zM10.500 9.500H13v4h-2.500z", click: "M5.500 2.500h5l2.500 11H3zM4 10h8M8 10l3.500-6.500", count: "M2 8h1.500M5.500 8H7M9 8h1.500M13.500 3v10", first: "M8 13.500V8M5.500 9.500a4 4 0 1 1 5 0M8 6.500h.01", erase: "M6 13 2.500 9.500l7-7L14 7l-6 6zM5.500 6.500 10 11M6 13h8",
	hear: "M5 3.500v9l7-4.500z", empty: "M4 3h8v10H4z", twice: "M5.500 5.500h8v8h-8zM10.500 5.500v-3h-8v8h3M9.500 7.500v4M7.500 9.500h4",
	pen: "M2.500 13.500l.7-3L10.500 3.200l2.300 2.300-7.300 7.300zM9 4.700l2.300 2.300",
	back: "M10 2.5 4.500 8l5.500 5.500M4.500 8H14", left: "M10 3 5 8l5 5", right: "M6 3l5 5-5 5", undo: "M5.500 3 2.500 6l3 3M2.500 6H10a3.500 3.500 0 0 1 0 7H6", redo: "M10.500 3l3 3-3 3M13.500 6H6a3.500 3.500 0 0 0 0 7h4", more: "M3 8h.01M8 8h.01M13 8h.01",
	drop: "m3 6 5 5 5-5", plus: "M8 3v10M3 8h10", minus: "M3 8h10", bin: "M3 4.500h10M6 4.500V3h4v1.500M4.500 4.500l.6 8.500h5.800l.6-8.500M6.800 7v3.500M9.200 7v3.500", ok: "m3 8.500 3.500 3.500L13 4.500", keep: "M8 2v7M5 6.500l3 3 3-3M2.500 10v3.500h11V10",
	roll: "M2 3.500v9M6 3.500v9M9.500 3.500v9M12 3.500v9M14 3.500v9", bend: "M2 13c5 0 3-10 8-10M10 3h4M12 1l2 2-2 2M3 5h.01", edit: "M2 5h7M13 5h1M2 11h1M7 11h7M11 3a2 2 0 1 0 0 4 2 2 0 0 0 0-4zM5 9a2 2 0 1 0 0 4 2 2 0 0 0 0-4z",
	mute: "M2 6h3l4-3v10l-4-3H2zM11.500 5.500 15 10.500M15 5.500l-3.500 5", vol: "M2 6h3l4-3v10l-4-3H2zM11.500 6c1 1.200 1 2.800 0 4", h: "M2 8h12M5 5 2 8l3 3M11 5l3 3-3 3", v: "M8 2v12M5 5l3-3 3 3M5 11l3 3 3-3", len: "M2 4v8M14 4v8M4.500 8h7",
	trig: "M4 3h8v10H4z", accent: "M3 4l10 4-10 4", swing: "M3 3v10M10 3v10M13 3v10", slide: "M2 12c6 0 6-8 12-8", drive: "M2 11h2c1 0 1-7 2-7h3c1 0 1 7 2 7h3", echo: "M2 3v10M6 5v8M10 8v5M14 10.500V13", verb: "M8 8h.01M5.500 5.500a3.500 3.500 0 0 0 0 5M10.500 5.500a3.500 3.500 0 0 1 0 5M3 3a7 7 0 0 0 0 10M13 3a7 7 0 0 1 0 10",
	squares: "M2.500 2.500h4.500v4.500H2.500zM9 2.500h4.500v4.500H9zM2.500 9h4.500v4.500H2.500zM9 9h4.500v4.500H9z", hex: "M8 1.500 13.600 4.800v6.400L8 14.500l-5.600-3.300V4.800z", chord: "M3 12.500h10M3 8.500h10M3 4.500h10", arp: "M2.500 13h2.500M5 10h2.500M7.500 7H10M10 4h3.500",
	song: "M2 3.500h8M2 8h12M2 12.500h6", copy: "M5.500 5.500h8v8h-8zM10.500 5.500v-3h-8v8h3", paste: "M4 3h8v11H4zM6 3V1.800h4V3M6 7h4M6 10h4", dice: "M3 3h10v10H3zM5.800 5.800h.01M10.200 10.200h.01M8 8h.01M10.200 5.800h.01M5.800 10.200h.01", save: "M3 3h8l2 2v8H3zM5.500 3v3.500h5V3M5.500 13V9.500h5V13",
	loop: "M3 6.500a2.500 2.500 0 0 1 2.500-2.500H13M11 2l2 2-2 2M13 9.500a2.500 2.500 0 0 1-2.500 2.500H3M5 14l-2-2 2-2", machine: "M2.500 4h11v8h-11zM5 6.500h.01M8 6.500h.01M11 6.500h.01M5 9.500h6", smp: "M2 8h1M5 5v6M8 3v10M11 6v4M14 8h-1", gear: "M8 5.500a2.500 2.500 0 1 0 0 5 2.500 2.500 0 0 0 0-5zM8 1.500v2M8 12.500v2M1.500 8h2M12.500 8h2M3.400 3.400l1.400 1.400M11.200 11.200l1.400 1.400M12.600 3.400l-1.400 1.400M4.800 11.200l-1.400 1.400", open: "M2 13V4h4l1.500 2H14v7z", up: "M4 10l4-4 4 4", chain: "M6.500 9.500l3-3M7 4.500l1.500-1.500a3 3 0 0 1 4.500 4.500L11.500 9M9 11.500 7.500 13A3 3 0 0 1 3 8.500L4.500 7", play: "M4.500 3v10l8.500-5z"
};
/* the tabs: 24 x 24, filled */
const TABICON = {
	play: "M3 4h5v5H3zM9.500 4h5v5h-5zM16 4h5v5h-5zM3 10h5v5H3zM9.500 10h5v5h-5zM16 10h5v5h-5zM3 16h5v5H3zM9.500 16h5v5h-5zM16 16h5v5h-5z",
	seq: "M3 5h3v6H3zM7.500 5h3v6h-3zM12 5h3v6h-3zM16.500 5H21v6h-4.500zM3 13h3v6H3zM7.500 13h3v2h-3zM12 13h3v6h-3zM16.500 13H21v2h-4.500z",
	sound: "M3 19 7 5h2.500l3.500 10 2.500-6h2L21 15v4h-3l-1.700-5-2.300 5h-2.500L8.300 9.500 5.700 19z",
	mix: "M4 3h2v9H4zM4 17h2v4H4zM2.500 13h5v3h-5zM11 3h2v3h-2zM11 11h2v10h-2zM9.500 7h5v3h-5zM18 3h2v11h-2zM18 19h2v2h-2zM16.500 15h5v3h-5z",
	song: "M3 5h12v3H3zM3 10.500h18v3H3zM3 16h8v3H3z"
};
