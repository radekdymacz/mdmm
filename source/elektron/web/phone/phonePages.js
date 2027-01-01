"use strict";
/* The phone version's screens, part 2: what each page looks like (Pages) and what its keys do (Acts), then the start. */
const btn = (a, v, inner, cls = "", label = "", x = "") => `<button type="button" class="${cls}" data-a="${a}"${v !== "" && v != null ? ` data-v="${esc(v)}"` : ""}${label ? ` aria-label="${esc(label)}"` : ""} ${x}>${inner}</button>`;
const seg = (a, list, cur, cls = "") => `<div class="seg fix ${cls}" role="group">${list.map(([v, n, ic]) => btn(a, v, (ic ? ico(ic, 18) : "") + `<span>${esc(n)}</span>`, String(v) === String(cur) ? "on" : "", "", `aria-pressed="${String(v) === String(cur)}"`)).join("")}</div>`;
const LFO_MD = ["tri", "saw", "sqr", "lin", "exp", "rnd"], LFO_MM = ["tri", "saw", "sqr", "exp", "rmp", "rnd"];

const Pages = {
	curveNow: null,
	steps1: p => !["master", "arr", "sampler"].includes(p),
	/* ---- frame ---- */
	header() {
		const d = D(), s = S(), cap = `<div class="glass cap row">${U.page ? "" : this.lookKey("b c")}${btn("undo", "", ico(K.undo), "b c", "Undo")}${btn("menu", "", ico(K.more, 20, 2.4), "b c", "More", `aria-expanded="${U.menu}"`)}</div>`;
		const name = d.ready && U.top === "sound" && !Layers.there() ? `<button type="button" class="nm2" data-a="sheet" data-v="machine" aria-label="Change the machine, ${esc(d.machine(s.tr))}"><b>${esc(d.machine(s.tr))}</b><span>Change ${ico(K.drop, 13, 2.4)}</span></button>` : `<h1 class="vh">${{ play: "Play", seq: "Sequencer", sound: "Sound", mix: "Mix", song: "Song" }[U.top]}</h1>`;
		if (!U.page) return `${name}<div class="glass cap mach row" role="group" aria-label="Instrument">${["MD", "MM"].map((n, i) => btn("mach", i, `<span class="lg">${NAMES[i]}</span><span class="sm">${n}</span>`, (U.mach === i ? "on" : "") + (U.mach !== i && !U.sync && models[i].playing ? " runs" : ""), NAMES[i], `aria-pressed="${U.mach === i}"`)).join("")}</div>${cap}`;
		const title = { pick: "New lock", chan: "Channel", master: d.mm ? "Routing" : "Master effects", arr: "Arrange", sampler: "Sampler" }[U.page];
		const back = btn("back", "", ico(K.back, 22, 1.9), "back c", "Back");
		if (!this.steps1(U.page)) return `${back}<h1 class="c" style="font-size:20px;padding:0">${title}</h1>${cap}`;
		return `${back}<div class="glass cap row" style="min-width:0;overflow:hidden">${btn("prev", "", ico(K.left, 18), "ar c", "Previous track")}<button type="button" class="who c" data-g="pads1" data-t="${s.tr}" aria-label="Play ${esc(d.machine(s.tr))}">${ico(d.icon(s.tr), 24, 1.6, 24)}<span><b role="heading" aria-level="1">${title}</b><span>${s.tr + 1} ${esc(d.machine(s.tr))}</span></span></button>${btn("next", "", ico(K.right, 18), "ar c", "Next track")}</div>${cap}`;
	},
	lookKey(c) { const on = Look.light(U.mach); return btn("look", "", ico(on ? K.moon : K.sun, 20), c, on ? "Dark look" : "Light look"); },
	wideMach() { return ["MD", "MM"].map((n, i) => btn("mach", i, n, "wm" + (U.mach === i ? " on" : ""), NAMES[i], `aria-pressed="${U.mach === i}"`)).join(""); },
	tabs() { return [["play", "Play"], ["seq", "Sequencer"], ["sound", "Sound"], ["mix", "Mix"], ["song", "Song"]].map(([id, n]) => btn("top", id, `<svg viewBox="0 0 24 24" width="26" height="26" aria-hidden="true"><path d="${TABICON[id]}" fill="currentColor"/></svg><span>${n}</span>${id === "mix" && Mutes.solo.size && U.soloKey ? '<i class="so" aria-label="Solo is on">S</i>' : ""}`, U.top === id ? "on" : "", "", U.top === id ? 'aria-current="page"' : "")).join(""); },

	/* ---- Play ---- */
	padKeys() {
		const d = D(), s = S();
		return Array.from({ length: d.tracks }, (_, t) => {
			const m = d.marks(t), cls = `pad${s.tr === t ? " sel" : ""}${Mutes.silent(U.mach, t) ? " mute" : ""}`;
			let p = ""; for (let i = 0; i < 16; i++) p += `M${6 + i * 12.5} 92V${m.trig.has(i) ? 12 : 74}`;
			return `<button type="button" class="${cls}" data-t="${t}" aria-label="Play ${esc(d.machine(t))}"><span class="lab">${ico(d.icon(t), 32, 1.5, 24)}<span>${esc(d.machine(t))}</span></span><b class="tn">${t + 1}</b><span class="st">${line(p, 2)}</span></button>`;
		}).join("");
	},
	/* Play: hit the pads or the note grid, or bend two values with one finger */
	play() {
		const d = D(), s = S(), move = s.way === "move";
		if (d.mm) return `${this.trackKeys()}${move ? this.move() : this.gridHtml("home") + this.gridKeys()}${seg("way", [["pads", "Grid"], ["move", "Joystick"]], s.way, "sm")}${Layers.strip()}`;
		return `${move ? this.trackKeys() + this.move() : `<div class="fill g4 g4x4" data-g="pads">${this.padKeys()}</div>`}<div class="row fix" style="gap:6px"><div class="fill">${seg("way", [["pads", "Pads"], ["move", "Move"]], s.way, "sm")}</div>${s.roll ? btn("rate", "", RATES[s.rate][0], "hold", "Speed of the roll", 'style="width:52px;height:40px;font-family:var(--mono);padding:0"') : ""}${btn("flag", "roll", "Roll", "hold" + (s.roll ? " on" : ""), "Roll: repeat while a pad is held", `style="width:64px;height:40px" aria-pressed="${s.roll}"`)}${btn("flag", "bend", "Bend", "hold" + (s.bend ? " on" : ""), "Bend: push a held pad sideways", `style="width:64px;height:40px" aria-pressed="${s.bend}"`)}</div>`;
	},

	/* ---- the note grid: every pad is in the scale; squares go up in fourths, hexagons put the octave straight above ---- */
	size: {},
	deg(d) { const s = S(), a = SCALES[s.scale], L = a.length; return 12 * (s.oct + 1) + s.root + 12 * Math.floor(d / L) + a[((d % L) + L) % L]; },
	notesOf(d) { const s = S(), all = SCALES[s.scale].length === 12; return (s.chord ? all ? [0, 4, 7] : SCALES[s.scale].length < 7 ? [0, 2, 3] : [0, 2, 4] : [0]).map(i => clamp(this.deg(d + i), 0, 127)); },
	gridHtml(kind) {
		const s = S(), a = SCALES[s.scale], L = a.length, z = this.size[kind] || { w: innerWidth - 24, h: kind === "home" ? innerHeight - 420 : kind === "land" ? innerHeight - 130 : innerHeight - 250 }, cells = [];
		if (!s.hex) {
			const c = kind === "land" ? 8 : 5, n = clamp(Math.round(z.h / (z.w / c)), 3, 9), o = L === 12 ? 5 : L >= 7 ? 3 : 2;
			for (let y = 0; y < n; y++) for (let x = 0; x < c; x++) cells.push([y * o + x, x / c, 1 - (y + 1) / n, 1 / c, 1 / n]);
		} else {
			const c = kind === "land" ? 8 : 4, w = z.w / (c + .5), n = clamp(Math.round(1 + (z.h - w * 1.155) / (w * .866)), 3, 11), h = 1 / (.75 * (n - 1) + 1), up = L === 12 ? 7 : L === 6 ? 4 : Math.ceil(L / 2), two = L === 12 ? 12 : L === 6 ? 7 : L, st = L === 12 ? 2 : 1;
			for (let y = 0; y < n; y++) for (let x = 0; x < c; x++) cells.push([Math.floor(y / 2) * two + (y % 2 ? up : 0) + x * st, (x + (y % 2 ? .5 : 0)) / (c + .5), 1 - h - y * .75 * h, 1 / (c + .5), h]);
		}
		const pc = x => (x * 100).toFixed(2) + "%";
		return `<div class="grid fill${s.hex ? " hex" : ""}" data-g="grid" data-grid="${kind}" role="group" aria-label="Note grid">${cells.map(([d, x, y, w, h]) => { const n = this.deg(d), i = a[d % L]; return `<button type="button" class="cell${i === 0 ? " root" : i === 7 ? " fifth" : ""}" data-d="${d}" data-n="${n}" aria-label="${noteName(n)}" style="left:${pc(x)};top:${pc(y)};width:${pc(w)};height:${pc(h)}"><i>${i === 0 ? noteName(n) : noteName(n).replace(/-?\d+$/, "")}</i></button>`; }).join("")}</div>`;
	},
	gridKeys() {
		const s = S(), n = isFlat(s.root, s.scale) ? NOTE_FLAT : NOTE;
		return `<div class="row fix" style="gap:5px">${btn("sheet", "scale", s.arp ? `<span>${esc(n[s.root])}</span>${esc(s.scale)}` : esc(n[s.root] + " " + s.scale), "key soft fill", "Key and scale", `style="font-size:${s.arp ? 14 : 17}px;height:52px"`)}${s.arp ? btn("arpWay", "", ico(K.arp, 18) + ARPS[s.arpWay || 0], "key", "Order of the notes", 'style="width:48px"') : ""}${s.arp ? btn("rate", "", `<span style="font:600 15px var(--mono)">${RATES[s.rate][0]}</span>Speed`, "key", "Speed of the arpeggio", 'style="width:48px"') : btn("flag", "hex", ico(s.hex ? K.hex : K.squares, 18) + "Shape", "key", "Squares or hexagons", 'style="width:48px"')}${btn("chord", "", ico(K.chord, 18) + "Chord", "key" + (s.chord ? " on" : ""), "Chords", `style="width:48px" aria-pressed="${s.chord}"`)}${btn("flag", "arp", ico(K.arp, 18) + "Arp", "key" + (s.arp ? " on" : ""), "Arpeggio", `style="width:48px" aria-pressed="${s.arp}"`)}<div class="key" style="flex-direction:row;gap:0">${btn("oct", -1, ico(K.minus, 18), "c", "Octave down", 'style="width:34px;height:52px"')}<span style="font-size:16px;width:26px;text-align:center">C${s.oct}</span>${btn("oct", 1, ico(K.plus, 18), "c", "Octave up", 'style="width:34px;height:52px"')}</div></div>`;
	},

	/* ---- the sequencer: the tracks, then the steps (the Monomachine: notes) or the locks of the chosen one ---- */
	/* the tracks, the same on both machines and on every page: all of them at once, eight to a row, numbered, the chosen one lit */
	trackKeys() {
		const d = D(), s = S(), none = t => d.unused(t);
		return `<div class="trk fix${d.tracks < 8 ? " few" : ""}">${Array.from({ length: d.tracks }, (_, t) => btn("track", t, `<b>${t + 1}</b>${none(t) ? "" : ico(d.icon(t), 15, 1.7, 24)}<span>${none(t) ? "" : esc(d.short(t))}</span>`, "tk" + (none(t) ? " none" : "") + (s.tr === t ? " sel" : "") + (Mutes.silent(U.mach, t) ? " mute" : "") + ((d.mm ? d.notes(t).length : d.marks(t).trig.size) ? " has" : ""), `Track ${t + 1}, ${none(t) ? "empty" : d.machine(t)}`, `data-t="${t}" aria-pressed="${s.tr === t}"`)).join("")}</div>`;
	},
	seq() {
		const d = D(), s = S(), lk = s.view === "locks";
		return `${this.trackKeys()}${lk ? this.locks() : d.mm ? this.notes() : this.steps()}${seg("view", [["steps", d.mm ? "Notes" : "Steps"], ["locks", "Locks"]], lk ? "locks" : "steps", "sm")}`.replace(/<div class="seg fix sm"(?![\s\S]*<div class="seg fix sm")[\s\S]*$/, m => `<div class="row fix" style="gap:6px"><div class="fill">${m}</div>${btn("edit", lk ? "track" : "steps", ico(K.edit, 18) + "Edit", "key ed")}</div>`);
	},
	/* ---- Steps ---- */
	bars() { const L = D().len, n = Math.ceil(L / 16), s = S(); if (s.bar >= n) s.bar = 0; return n > 1 ? this.barKeys(n, L) : ""; },
	/* the bars of the pattern, marked where the track has something */
	barKeys(n, L) { const s = S(), m = D().marks(s.tr).trig; return `<div class="seg fix sm" role="group">${Array.from({ length: n }, (_, i) => btn("bar", i, `<span>${i * 16 + 1}–${Math.min(L, i * 16 + 16)}</span>${[...m].some(x => x >> 4 === i) ? '<i class="has"></i>' : ""}`, s.bar === i ? "on" : "", "", `aria-pressed="${s.bar === i}"`)).join("")}</div>`; },
	steps() {
		const d = D(), s = S(), m = d.marks(s.tr), lk = d.locks(s.tr), tools = [["trig", "Trig", K.trig], ["accent", "Accent", K.accent], ["swing", s.tool === "swing" ? `Swing ${value("w").get()} %` : "Swing", K.swing], ["slide", "Slide", K.slide]];
		const bars = this.bars();
		const cells = Array.from({ length: 16 }, (_, j) => {
			const i = s.bar * 16 + j, on = m.trig.has(i), n = [...lk.values()].filter(x => x.has(i)).length, fl = on ? ["accent", "swing", "slide"].filter(k => m[k].has(i)) : [];
			return `<button type="button" class="stp${on ? " on" : i % 4 === 0 ? " q" : ""}${i >= d.len ? " out" : ""}" data-g="step" data-s="${i}" aria-label="Step ${i + 1}${on ? ", on" : ", off"}${n ? `, ${n} locks` : ""}">${on ? '<span class="tr"></span>' : ""}<span class="fl">${fl.map(k => ico(K[k], 16, 2)).join("")}</span><span class="no">${i + 1}</span><span class="dt">${"<i></i>".repeat(Math.min(4, n))}</span></button>`;
		}).join("");
		return `${bars}<div class="fill g4 g4x4">${cells}</div><div class="row fix" style="gap:6px"><div class="fill">${seg("tool", tools, s.tool, "ic")}</div></div>`;
	},
	/* the eight values of a part. make(pid) -> the pad's id and options */
	eight(t, sec, make) { const d = D(); return `<div class="fill g4 g4x2">${d.places(t, sec).map((p, i) => p < 0 ? `<span class="val none" data-k="e${i}"></span>` : make(p)).join("")}</div>`; },
	stepSec(s) { return D().secs.some(x => x[0] === s.sec) ? s.sec : D().secs[0][0]; },
	/* the steps of the bar on the screen, on the Sound page: a tap makes the pads below that step's locks */
	stepKeys() {
		const d = D(), s = S(), m = d.marks(s.tr), lk = [...d.locks(s.tr).values()];
		return `${this.bars()}<div class="stk fix">${Array.from({ length: 16 }, (_, j) => { const i = s.bar * 16 + j; return btn("at", i, `${i + 1}${lk.some(x => x.has(i)) ? "<i></i>" : ""}`, (m.trig.has(i) ? "on" : "") + (s.at === i ? " sel" : "") + (i >= d.len ? " out" : ""), `Step ${i + 1}${m.trig.has(i) ? ", on" : ", off"}`, `data-s="${i}" aria-pressed="${s.at === i}"`); }).join("")}</div>`;
	},
	/* the chosen step's marks, and the way back to the whole sound */
	stepBar() {
		const d = D(), s = S(), m = d.marks(s.tr), on = m.trig.has(s.at), kinds = d.mm ? [["trig", "Trig", K.trig], ["off", "Note off", K.len], ["swing", "Swing", K.swing], ["slide", "Slide", K.slide]] : [["trig", "Trig", K.trig], ["accent", "Accent", K.accent], ["swing", "Swing", K.swing], ["slide", "Slide", K.slide]];
		return `<div class="keys fix sb">${kinds.map(([k, n, ic]) => { const o = m[k].has(s.at) && (k === "trig" || k === "off" || on); return btn("mark", k, ico(ic, 18) + n, "key" + (o ? " on" : ""), n, `aria-pressed="${o}"`); }).join("")}${btn("at", -1, `<b>Step ${s.at + 1}</b>Done`, "key done", "Back to the whole sound")}</div>`;
	},
	/* ---- Locks ---- */
	laneNow() { const d = D(), s = S(), l = d.locks(s.tr), all = d.all(s.tr); if (s.lane < 0 || !all.includes(s.lane)) s.lane = [...l.keys()].find(p => all.includes(p)) ?? (d.mm ? 16 : 12); return s.lane; },
	locks() {
		const d = D(), s = S(), l = d.locks(s.tr), p = this.laneNow(), m = d.marks(s.tr), all = d.all(s.tr), ids = [...l.keys()].filter(x => all.includes(x)); if (!ids.includes(p)) ids.push(p);
		const lane = l.get(p) || new Map();
		const cells = Array.from({ length: 16 }, (_, j) => { const i = s.bar * 16 + j, on = lane.has(i), ok = i < d.len && (d.mm || m.trig.has(i)); return pad(`k.${s.tr}.${p}.${i}`, { n: String(i + 1), grey: !on, blank: !on, cls: (ok ? "" : "no") + (m.trig.has(i) ? " tg" : ""), s: i, tap: "lock" }); }).join("");
		const shapes = [["up", "Ramp up", "M20 80 180 20"], ["down", "Ramp down", "M20 20 180 80"], ["hill", "Hill", "M20 80 100 20 180 80"], ["rnd", "Random", "M20 60H50V25H80V75H110V40H140V65H180"]];
		return `<div class="hs row fix" style="gap:6px">${ids.map(x => btn("lane", x, esc(d.name(s.tr, x)), "chip" + (x === p ? " on" : ""), d.name(s.tr, x) + " locks", `aria-pressed="${x === p}"`)).join("")}${btn("page", "pick", ico(K.plus), "chip add c", "Lock another value")}</div>${this.bars()}<div class="fill g4 g4x4">${cells}</div><div class="keys fix">${shapes.map(([v, n, c]) => btn("shape", v, `<span style="width:44px;height:22px">${line(c, 2)}</span>`, "key", n, 'style="height:46px"')).join("")}${btn("shape", "clear", ico(K.bin), "key", "Clear these locks", 'style="height:46px"')}</div>`;
	},
	pick() {
		const d = D(), s = S(), l = d.locks(s.tr);
		return `<div class="fill scroll pick" style="padding-bottom:10px">${d.secs.map(([sec, n]) => `<section style="margin-bottom:10px"><h2>${n}</h2>${d.groups(s.tr, sec).map(g => `<div class="pg"><span><span class="pc" style="display:block">${line(graph(g.ed, g.k.map(p => d.val(s.tr, p)), g.k.map(p => d.name(s.tr, p)), 40).d, 2.4)}</span><span style="font:500 14px/16px var(--sans)">${esc(g.t)}</span></span><div class="pk">${g.k.map(p => btn("pickLane", p, esc(d.name(s.tr, p)) + (l.has(p) ? "<i></i>" : ""), "", "Lock " + d.name(s.tr, p))).join("")}</div></div>`).join("")}</section>`).join("")}</div>`;
	},
	/* ---- Sound ---- */
	curve(title, ed, ids, right = "") {
		const v = ids.map(value), g = graph(ed, v.map(x => x.get()), v.map(x => x.name.split(" ").pop()));
		this.curveNow = { ids, pts: g.pts };
		return `<div class="curve t" data-g="curve" role="img" aria-label="${esc(title)}, drag to shape">${line(g.d, 3)}<span class="nm">${esc(title)}</span><span class="pts">${g.pts.map(p => `<span class="pt" style="left:${p.x.toFixed(1)}%;top:${p.y.toFixed(1)}%"></span>`).join("")}</span>${right}</div>`;
	},
	/* a small picture on the pads of a group's first value: what kind of value it is */
	sound() {
		const d = D(), s = S(), secs = [...d.secs, ["lfo", "LFO"]], tabs = seg("sec", secs, s.sec);
		if (s.at >= d.len) s.at = -1;
		/* the Monomachine's two sounds (phoneLayers.js): the page is about A + B, or one of them; its strip and its name stay where they are */
		const two = Layers.there(), t = Layers.t, head = this.trackKeys() + (two ? Layers.head() : ""), foot = two ? Layers.strip(true) : "", steps = t < 16 ? this.stepKeys() : "";
		if (two && !Layers.side) return head + Layers.both() + Layers.keys() + foot;
		if (s.sec === "lfo") return head + this.lfo() + tabs + foot;
		graph.mm = d.mm; graph.waves = d.d.catalogue.waves; graph.machine = d.machine(t); graph.note = d.mm ? d.notes(s.tr).map(x => x.n)[0] : undefined;
		if (s.at >= 0 && t < 16) { const on = d.mm || d.marks(s.tr).trig.has(s.at); return `${head}${steps}${this.stepBar()}${this.eight(s.tr, s.sec, p => pad(`k.${s.tr}.${p}.${s.at}`, { n: d.name(s.tr, p), grey: d.lockAt(s.tr, p, s.at) == null, cls: on ? "" : "no" }))}${tabs}${foot}`; }
		const gs = d.groups(t, s.sec), g = gs.find(x => x.k.includes(s.sel)) || gs[0], first = new Map(gs.map(x => [x.k[0], x]));
		return `${head}${steps}${g ? this.curve(g.t, g.ed, g.k.map(p => `p.${t}.${p}`)) : ""}${this.eight(t, s.sec, p => { const x = first.get(p); return pad(`p.${t}.${p}`, { sel: p === s.sel, curve: x && x.ed ? graph(x.ed, x.k.map(q => d.val(t, q)), x.k.map(q => d.name(t, q)), 24).d : "" }); })}${tabs}${foot}`;
	},
	lfo() {
		const d = D(), s = S(), t = Layers.t;
		if (d.mm) {
			const b = 32 + s.lfo * 8, L = d.d.catalogue.lfo, w = d.ix(d.val(t, b + 3), L.waves.length), wn = L.waves[w], base = { TRI: "tri", SAW: "saw", SQR: "sqr", EXP: "exp", RMP: "rmp", RND: "rnd" }, f0 = WAVES[base[wn] || base[wn.replace(/^I/, "")]] || WAVES.tri, inv = !base[wn], f = inv ? u => 1 - f0(u) : f0;
			const now = LFO_MM.indexOf(base[wn] || base[wn.slice(1)]), pg = d.ix(d.val(t, b), L.pages.length), ds = d.dests(t, 4 + s.lfo);
			return `<div class="curve">${line(waveLine(f, 1 + d.val(t, b + 5) / 20, Math.max(.12, d.val(t, b + 7) / 127)), 3)}<span class="nm">${wn}</span><div class="row" style="position:absolute;right:6px;top:6px;gap:4px">${[0, 1, 2].map(i => btn("lfoN", i, i + 1, "", "LFO " + (i + 1), `aria-pressed="${s.lfo === i}" style="width:42px;height:36px;border-radius:9px;font:600 17px var(--mono);background:${s.lfo === i ? "var(--ink)" : "rgba(16,26,38,.14)"};color:${s.lfo === i ? "var(--lcd)" : "var(--ink)"}"`)).join("")}</div></div>
<div class="keys fix">${LFO_MM.map((n, i) => btn("lfoWave", i, `<span style="width:34px;height:22px">${line(waveLine(i === now && inv ? u => 1 - WAVES[n](u) : WAVES[n], n === "rnd" ? 1 : 1.5, 1, 30), 2)}</span>`, "key" + (i === now ? " on" : ""), ["Triangle", "Saw", "Square", "Exponential", "Ramp", "Random"][i] + (i === now ? ", tap to turn it over" : ""), 'style="height:44px"')).join("")}</div>
<div class="fill g4">${[4, 5, 6, 7].map(i => pad(`p.${t}.${b + i}`)).join("")}</div><div class="keys fix">${btn("sheet", "lfoTarget", `${esc(L.pages[pg])} <b style="font:600 16px var(--mono)">${esc(ds[d.ix(d.val(t, b + 1), ds.length)])}</b>`, "op opw", "What the LFO moves")}</div>${seg("lfoTrig", L.trigs.map((n, i) => [i, n[0] + n.slice(1).toLowerCase()]), d.ix(d.val(t, b + 2), L.trigs.length), "sm")}`;
		}
		const k = d.K.tracks[t].lfo, mix = d.val(t, 23) / 127, W = i => WAVES[LFO_MD[i] || "sin"] || WAVES.tri, f = u => W(k.shape1)(u) * (1 - mix) + (1 - W(k.shape2)(u)) * mix;
		const row = (field, cur) => `<div class="keys fix">${LFO_MD.map((n, i) => btn("lfoShape", `${field}${i}`, `<span style="width:34px;height:20px">${line(waveLine(WAVES[n], n === "rnd" ? 1 : 1.5, 1, 30), 2)}</span>`, "key" + (cur === i ? " on" : ""), `Shape ${field}: ${["Triangle", "Saw", "Square", "Linear decay", "Exponential decay", "Random"][i]}`, `style="height:38px" aria-pressed="${cur === i}"`)).join("")}</div>`;
		return `<div class="curve">${line(waveLine(f, 1 + d.val(t, 21) / 18, Math.max(.12, d.val(t, 22) / 127)), 3)}<span class="nm">LFO</span></div>${row(1, k.shape1)}${row(2, k.shape2)}<div class="fill g4" style="grid-template-columns:repeat(3,minmax(0,1fr))">${[[23, "SHMIX"], [21, "SPD"], [22, "DEPTH"]].map(([p, n]) => pad(`p.${t}.${p}`, { n })).join("")}</div><div class="keys fix">${btn("sheet", "lfoTarget", `${k.track + 1} ${esc(d.machine(k.track))} <b style="font:600 16px var(--mono)">${esc(d.name(k.track, k.param) || "–")}</b>`, "op opw", "What the LFO moves")}</div>${seg("lfoTrig", [[0, "Free"], [1, "Trig"], [2, "Hold"]], k.update, "sm")}`;
	},
	/* ---- Move, Joystick ---- */
	move() {
		const d = D(), s = S(), t = s.tr, [a, b] = Bend.pair(), [vx, vy] = s.xyNow || [d.val(t, a), d.val(t, b)], la = d.locks(t).get(a) || new Map(), lb = d.locks(t).get(b) || new Map(), ga = d.group(t, a), gb = d.group(t, b);
		graph.mm = d.mm; graph.waves = d.d.catalogue.waves; graph.machine = d.machine(t); graph.note = d.mm ? d.notes(s.tr).map(x => x.n)[0] : undefined;
		const c = g => g ? graph(g.ed, g.k.map(p => d.val(t, p)), g.k.map(p => d.name(t, p))).d : "", y = v => `clamp(34px,${100 - v / 1.27}%,100% - 34px)`, x = v => `clamp(34px,${v / 1.27}%,100% - 34px)`;
		return `<div class="xy fill" data-g="xy" role="img" aria-label="Two-way pad"><svg class="g" viewBox="0 0 200 100" preserveAspectRatio="none" aria-hidden="true"><path d="M50 0V100M100 0V100M150 0V100M0 25H200M0 50H200M0 75H200" stroke="currentColor" stroke-opacity=".13" stroke-width="1"/><path d="${c(ga)}" stroke="currentColor" stroke-opacity=".7" stroke-width="3"/>${gb && gb.t !== (ga || {}).t ? `<path d="${c(gb)}" stroke="currentColor" stroke-opacity=".3" stroke-width="3"/>` : ""}<path d="${s.trail.map((p, i) => (i ? "L" : "M") + (p[0] / .635).toFixed(1) + " " + (100 - p[1] / 1.27).toFixed(1)).join("") || "M0 0"}" stroke="var(--hot)" stroke-opacity=".5" stroke-width="10"/></svg>${[...la].filter(([q]) => lb.has(q)).slice(0, 16).map(([q, v]) => `<span class="rec" style="left:${x(v)};top:${y(lb.get(q))}"></span>`).join("")}<span class="dot" style="left:${x(vx)};top:${y(vy)}"></span></div>
<div class="fix" style="display:grid;grid-template-columns:minmax(0,1fr) minmax(0,1fr) 58px;gap:8px">${[["mx", a, vx, K.h, "Sideways"], ["my", b, vy, K.v, "Up and down"]].map(([w, p, v, ic, n]) => `<button type="button" class="pickv" data-a="sheet" data-v="${w}" aria-label="${n} moves ${esc(d.name(t, p))}">${ico(ic)}<span>${esc(d.name(t, p))}</span><b>${esc(d.fmt(t, p, v))}</b></button>`).join("")}${btn("moveRec", "", `<svg viewBox="0 0 18 18" width="24" height="24" aria-hidden="true"><circle cx="9" cy="9" r="8" fill="currentColor"/></svg>`, "key red" + (recording() ? " on" : ""), "Record moves as locks", `style="height:58px" aria-pressed="${recording()}"`)}</div>`;
	},
	/* ---- Notes ---- */
	TOP: 96, LOW: 24,
	notes() {
		const d = D(), s = S(), t = s.tr, SW = 30, RH = 28, L = d.len, sc = SCALES[s.scale], rows = this.TOP - this.LOW + 1, H = rows * RH, list = d.notes(t);
		let keys = "", bg = "";
		for (let i = 0; i < rows; i++) { const n = this.TOP - i, k = (n - s.root + 120) % 12, out = !sc.includes(k); keys += `<i class="${k === 0 ? "ro" : out ? "ou" : ""}">${noteName(n)}</i>`; if (out) bg += `M0 ${i * RH}h${L * SW}v${RH}h-${L * SW}z`; }
		let grid = ""; for (let i = 0; i <= L; i++) grid += `<path d="M${i * SW} 0V${H}" class="${i % 16 === 0 ? "l16" : i % 4 === 0 ? "l4" : "l1"}"/>`;
		const show = s.drag ? list.map(q => q.s === s.drag.from.s ? { ...q, s: s.drag.to.s, len: s.drag.to.len, n: q.i === s.drag.from.i ? s.drag.to.n : q.n } : q) : list, cur = s.note && list.findIndex(q => q.s === s.note.s && q.i === s.note.i), sel = cur >= 0 ? show[cur] : null;
		const roll = this.bars() + `<div class="roll fill" data-roll="1"><div style="position:relative;width:${46 + L * SW}px;height:${H}px"><div class="rn" aria-hidden="true">${Array.from({ length: Math.ceil(L / 4) }, (_, i) => `<i style="left:${46 + i * 4 * SW}px">${i * 4 + 1}</i>`).join("")}</div><div class="kn">${keys}</div><div class="t" data-a="addNote" style="position:absolute;left:46px;top:0;width:${L * SW}px;height:${H}px"><svg width="${L * SW}" height="${H}" aria-hidden="true"><path d="${bg}" class="ou"/>${grid}</svg></div><div class="ph" style="display:none"></div>${show.map((q, i) => `<button type="button" class="nt${sel === q ? " sel" : ""}" data-g="note" data-i="${i}" data-k="${q.i}.${i}" aria-label="${noteName(q.n)} at step ${q.s + 1}, length ${q.len}" style="left:${46 + q.s * SW + 1}px;top:${(this.TOP - q.n) * RH + 1}px;width:${Math.min(q.len, L - q.s) * SW - 2}px;height:26px">${noteName(q.n)}</button>`).join("")}</div></div>`;
		const foot = sel ? `<div class="row fix" style="gap:14px;height:52px;font:600 18px var(--mono)"><span class="row" style="gap:6px">${ico(K.v)}${noteName(sel.n)}</span><span class="row" style="gap:6px">${ico(K.h)}${sel.s + 1}</span><span class="row" style="gap:6px">${ico(K.len)}${sel.len}</span><span class="fill"></span>${btn("openStep", sel.s, ico(K.edit), "key", "This step's values", 'style="width:52px;height:46px"')}${btn("dropNote", "", ico(K.bin), "key", "Delete note", 'style="width:52px;height:46px"')}</div>`
			: `<p class="fix row" style="margin:0;height:52px;font:400 16px/20px var(--sans);color:var(--dm)">Tap the grid to add a note. Drag a note, or its end.</p>`;
		return roll + foot;
	},
	/* ---- Mix ---- */
	mix() { return seg("mixTab", [["levels", "Levels"], ["mutes", "Mutes"]], U.mix, "sm") + (U.mix === "mutes" ? Mutes.html() : this.levels()); },
	levels() {
		const d = D(), s = S(), mute = Mutes.muted(U.mach, s.tr);
		const pads = Array.from({ length: d.tracks }, (_, t) => pad(`l.${t}`, { sel: s.tr === t, grey: Mutes.silent(U.mach, t), cls: d.unused(t) ? "idle" : "", tap: "none", attr: `data-lev="${t}"`, mt: d.unused(t) ? null : t, html: `<span class="lab" style="display:flex;flex-direction:column;gap:3px;font:600 15px/18px var(--sans)"><span class="no"><b>${t + 1}</b>${d.unused(t) ? "" : ico(d.icon(t), 22, 1.5, 24)}</span>${esc(d.unused(t) ? "" : innerHeight <= 700 ? d.short(t) : d.machine(t))}</span>`, n: d.machine(t) + " level", v: d.muted(t) ? ico(K.mute, 18) : "" })).join("");
		return `<div class="fill" style="display:grid;grid-template-columns:repeat(4,minmax(0,1fr));grid-auto-rows:minmax(0,1fr);gap:6px">${pads}</div><div class="keys fix">${btn("mute", "", ico(K.mute) + (mute ? "Unmute" : "Mute"), "key big soft" + (mute ? " on" : ""), "", `aria-pressed="${mute}"`)}${btn("page", "chan", ico(K.edit) + "Channel", "key big soft")}${btn("page", "master", ico(d.mm ? K.h : K.verb) + (d.mm ? "Routing" : "Master"), "key big soft")}</div><div class="keys fix">${NAMES.map((n, i) => btn("quiet", i, ico(U.quiet[i] ? K.mute : K.vol, 18) + n, "op both" + (U.quiet[i] ? " off" : ""), U.quiet[i] ? `${n} is silent, tap to hear it` : `${n} is heard, tap to silence it`, `aria-pressed="${!U.quiet[i]}"`)).join("")}</div>`;
	},
	chan() {
		const d = D(), s = S(), t = s.tr, /* one name and one order for these values in every version */ list = d.mm ? [[13, "Volume", K.vol], [14, "Pan", K.h], [12, "Drive", K.drive], [28, "Delay", K.echo], ...(Layers.there() ? [["b62", "Reverb", K.verb], ["b61", "Chorus", K.swing]] : []), ...(Layers.on(t) ? [["b57", "Blend", K.h]] : [])] : [[17, "Volume", K.vol], [18, "Pan", K.h], [16, "Drive", K.drive], [19, "Delay", K.echo], [20, "Reverb", K.verb]], mute = Mutes.muted(U.mach, t);
		return `<div class="fill" style="display:grid;grid-template-columns:repeat(${d.mm ? 2 : 3},minmax(0,1fr));grid-auto-rows:minmax(0,1fr);gap:6px">${pad(`l.${t}`, { n: "Level", html: `<span style="display:flex;flex-direction:column;gap:5px">${ico(K.trig, 24)}Level</span>` })}${list.filter(([p]) => p[0] === "b" || d.name(t, p)).map(([p, n, ic]) => pad(p[0] === "b" ? `p.${16 + t}.${p.slice(1)}` : `p.${t}.${p}`, { n, html: `<span style="display:flex;flex-direction:column;gap:5px">${ico(ic, 24)}${n}</span>` })).join("")}${btn("mute", "", ico(K.mute, 24) + (mute ? "Unmute" : "Mute"), "key soft" + (mute ? " on" : ""), "", `style="height:auto;font-size:17px;grid-column:span ${d.mm ? Layers.there() && Layers.on(t) ? 2 : 1 : 3}" aria-pressed="${mute}"`)}</div>`;
	},
	master() {
		const d = D(), s = S();
		if (d.mm) return `<div class="list fill scroll">${Array.from({ length: d.tracks }, (_, t) => `<div class="li${s.tr === t ? " on" : ""}" style="gap:6px;min-height:62px"><span class="num c">${t + 1}</span><span class="fill" style="font:600 18px var(--sans)">${esc(d.machine(t))}${d.K.tracks[t].outputs & 1 ? "" : `<span style="display:block;font:500 14px/18px var(--sans);color:var(--warn)">Not heard on the phone</span>`}</span>${[["AB", 1], ["CD", 2], ["EF", 4]].map(([n, bit]) => { const on = !!(d.K.tracks[t].outputs & bit); return btn("route", t + "." + bit, n, "op" + (on ? " on" : ""), `${d.machine(t)} to ${n}`, `style="width:54px;font-family:var(--mono)" aria-pressed="${on}"`); }).join("")}</div>`).join("")}<p style="font:400 16px/22px var(--sans);color:var(--dm);padding:0 4px">AB is what you hear. CD and EF are the machine's other outputs, which FX machines can take as their input.</p></div>`;
		const f = MASTER[s.fx];
		return `${this.curve(f[2], f[3], f[4].map((_, i) => `x.${s.fx}.${i}`))}<div class="fill g4 g4x2">${f[4].map((n, i) => pad(`x.${s.fx}.${i}`, { n })).join("")}</div>${seg("fx", MASTER.map((x, i) => [i, x[1]]), s.fx)}`;
	},
	/* ---- Song ---- */
	bank() { const s = S(); return s.bank < 0 ? D().pat >> 4 : s.bank; },
	/* the song in small: all of a short one, of a longer one the row that plays with the next two, and the number of rows */
	strip() {
		const d = D(), all = d.rows.filter(x => x.kind === "pattern"), now = d.d.telemetry && d.playing && d.songMode ? d.d.telemetry.songRow : -1, few = all.length > 4;
		const at = few ? clamp(all.findIndex(x => d.rows.indexOf(x) >= now), 0, all.length - 3) : 0, r = few ? all.slice(at, at + 3) : all;
		return `<span class="strip" data-row="${now}">${r.length ? r.map(x => `<i style="flex:${few ? 1 : x.repeats + 1} 1 0" data-row-now="${d.rows.indexOf(x)}">${patName(x.pattern)}</i>`).join("") + (few ? `<b>${all.length}</b>` : "") : `<i style="flex:1;background:none;color:var(--dm);font-family:var(--sans)">Empty. Tap to arrange</i>`}</span>`;
	},
	song() {
		const chain = S().chain, runs = !chain && D().chains;
		return `${this.patKeys()}<div class="row fix" style="gap:6px">${btn("newBeat", "", ico(K.plus, 18) + "New", "key", "New beat in the next empty pattern", 'style="flex:none;width:52px;height:46px"')}${btn("chain", "", ico(K.chain, 18) + (chain ? "Play" : "Chain"), "key" + (chain || runs ? " on" : ""), chain ? "Play the chain" : runs ? "The chain is on: end it" : "Chain patterns", 'style="flex:none;width:52px;height:46px"')}${btn("page", "arr", `<span class="row" style="gap:6px;font:600 17px var(--sans)">${ico(K.song, 18)}Song</span>${this.strip()}${ico(K.right, 18)}`, "fill row", "Arrange the song", 'style="gap:8px;min-width:0"')}</div>`;
	},
	/* ---- Sampler ---- */
	sampler() {
		const d = D(), s = S(), rom = d.d.samples ? d.d.samples.rom : [], name = i => "ROM-" + String(i + 1).padStart(2, "0"), ram = d.machine(12).startsWith("RAM-R");
		return `<div class="row fix" style="gap:8px">${btn("resample", "", ico(K.smp) + (ram ? "The recorder is on tracks 13 and 14" : "Record the mix into a RAM machine"), "op fill", "", ram ? "disabled" : "")}</div><div class="fill scroll list">${rom.map((x, i) => `<div class="li"><span class="num c">${i + 1}</span>${btn("audition", i, `${esc(x.empty ? "Empty" : x.name || name(i))}<span>${x.empty ? "" : (x.length / Math.max(1, x.rate)).toFixed(2) + " s"}</span>`, "main", "Play sample " + (i + 1), 'style="font-size:17px"')}${btn("slot", i, ico(K.edit), "b c", "Load, copy, rename or erase slot " + (i + 1))}${btn("useSample", i, ico(K.trig), "b c", `Put it on track ${s.tr + 1}`)}</div>`).join("") || '<p style="color:var(--dm)">No samples yet.</p>'}</div>`;
	},
	/* ---- sideways ---- */
	wide() {
		const d = D(), s = S();
		if (!d.mm) {
			const b = Math.min(s.bar, Math.ceil(d.len / 16) - 1) * 16;
			return `<div class="top2">${d.len > 16 ? Array.from({ length: Math.ceil(d.len / 16) }, (_, i) => btn("bar", i, i + 1, s.bar === i ? "on" : "", `Steps ${i * 16 + 1} to ${i * 16 + 16}`)).join("") : ""}${this.lookKey("c")}${btn("undo", "", ico(K.undo), "c", "Undo")}${this.wideMach()}</div><div class="fill scroll">${Array.from({ length: 16 }, (_, t) => { const m = d.marks(t); return `<div class="wide">${btn("track", t, `${t + 1} ${esc(d.machine(t))}`, "nm" + (s.tr === t ? " on" : "") + (Mutes.silent(0, t) ? " mute" : ""))}<div class="cs">${Array.from({ length: 16 }, (_, j) => { const i = b + j; return btn("cell", t + "." + i, "", m.trig.has(i) ? "on" : j % 4 === 0 ? "q" : "", `${d.machine(t)} step ${i + 1}`, `data-g="cell" data-s="${i}" aria-pressed="${m.trig.has(i)}"`); }).join("")}</div>${btn("muteT", t, "M", "mu" + (d.muted(t) ? " on" : ""), "Mute " + d.machine(t), `aria-pressed="${d.muted(t)}"`)}</div>`; }).join("")}</div>`;
		}
		return `<div class="top2">${this.lookKey("c")}${btn("undo", "", ico(K.undo), "c", "Undo")}${this.wideMach()}</div>${this.trackKeys()}<div class="fill row" style="align-items:stretch;gap:10px"><div style="width:min(34%,280px);display:flex;flex-direction:column;gap:6px"><div class="xy fill" data-g="xy" data-stick="1"><svg class="g" viewBox="0 0 200 100" preserveAspectRatio="none" aria-hidden="true"><path d="M100 0V100M0 50H200" stroke="currentColor" stroke-opacity=".25" stroke-width="1"/></svg><span class="dot" style="left:${50 + Stick.x * 42}%;top:${50 - Stick.y * 42}%"></span></div>${Layers.strip("land")}</div><div class="fill" style="display:flex;flex-direction:column;gap:6px;min-width:0">${this.gridHtml("land")}${this.gridKeys()}</div></div>`;
	},
	/* ---- what lies over a page ---- */
	over() {
		/* Keep has its own place, so that a drawer stays still when it comes or goes */
		return `<div>${Keep.on && !recording() ? btn("keep", "", ico(K.keep, 18) + "Keep", "keep", "Keep what you just played") : ""}</div>` + (U.menu ? `<div class="dim high t" data-a="menu" style="background:rgba(0,0,0,.2)"></div>${this.menu()}` : "") + (U.sheet === "beat" || U.sheet === "machine" ? this.sheet() : U.sheet ? `<div class="dim high t${U.sheet === "pattern" ? " over" : ""}" data-a="close"></div>${this.sheet()}` : "");
	},
	menu() {
		const d = D(), s = S(), it = (a, v, ic, n, x = "", more = "") => btn(a, v, ico(ic) + `<span>${n}</span>${x ? `<em>${esc(x)}</em>` : ""}`, "", "", more), song = U.top === "song" && (!U.page || U.page === "arr"), clip = d.M.clipboard || {};
		return `<div class="menu scroll" role="menu">${song ? it("sheet", "songs", K.song, "Songs", String(d.songSlot + 1)) + it("edit", "pattern", K.edit, "Edit pattern", patName(d.pat)) + it("copyPat", "", K.copy, "Copy pattern", patName(d.chosen)) + it("pastePat", "", K.paste, "Paste pattern", patName(d.chosen)) : it("edit", U.top === "sound" ? "sound" : "steps", K.edit, U.top === "sound" ? "Edit sound" : "Edit steps, track", String(s.tr + 1)) + it("copyTrack", "", K.copy, "Copy track", String(s.tr + 1)) + it("pasteTrack", "", K.paste, "Paste track") + it("sheet", "machine", K.machine, "Change machine", d.short(s.tr)) + it("random", "", K.dice, "Randomise sound")}${it("sheet", "pattern", K.squares, "Pattern, kit, tempo")}${it("redo", "", K.redo, "Redo", "", d.canRedo ? "" : "disabled")}${d.mm ? "" : it("page", "sampler", K.smp, "Sampler")}${it("sheet", "files", K.save, "Files")}${it("sheet", "global", K.gear, "Settings")}<hr>${song ? it("clearPat", "", K.bin, "Clear pattern", patName(d.chosen)).replace('class=""', 'class="bad"') : it("clearTrack", "", K.bin, "Clear track", String(s.tr + 1)).replace('class=""', 'class="bad"')}</div>`;
	},
	/* the drawer over the display: patterns and kits to tap, one after the other; it stays until it is closed */
	patKeys(row) {	/* row: the pattern that a song's row has, to choose another one */
		const d = D(), s = S(), pick = row != null, b = pick ? U.gridBank : this.bank(), chain = pick ? null : s.chain || d.chains;
		return `<div class="keys fix" style="gap:4px">${[..."ABCDEFGH"].map((n, i) => btn(pick ? "gridBank" : "bank", i, n, "op" + (b === i ? " on" : ""), "Bank " + n, `aria-pressed="${b === i}" style="height:44px;font-family:var(--mono)"`)).join("")}</div><div class="fill g4 g4x4" data-bank="1">${Array.from({ length: 16 }, (_, i) => {
			const p = b * 16 + i, x = d.pattern(p), h = Array(8).fill(0), on = p === (pick ? row : d.now), nx = !pick && !on && (d.queued === p || d.chosen === p), kit = x && !d.empty(p) ? d.kitLabel(x.kit) : "";
			if (x) for (const t of x.tracks) for (const q of (d.mm ? t.trig : t.trigs)) if (q < x.length) h[Math.floor(q / x.length * 8)]++;
			const top = Math.max(6, ...h), or = chain ? chain.map((c, j) => c === p ? j + 1 : 0).filter(Boolean).join(" ") : "";
			return btn(pick ? "rowTo" : "pat", p, `${patName(p)}${kit ? `<small>${esc(kit)}</small>` : ""}<span class="bars">${h.map(v => `<i style="height:${v ? 15 + v / top * 85 : 6}%"></i>`).join("")}</span>${or ? `<span class="or">${or}</span>` : ""}`, "pt16" + (on ? " on" : nx ? " next" : ""), `Pattern ${patName(p)}${on ? ", playing" : nx ? ", next" : ""}`);
		}).join("")}</div>`;
	},
	drawer() {
		const d = D(), s = S(), n = d.mm ? 128 : 64, k0 = s.kits < 0 ? d.kit >> 4 : s.kits;
		const tabs = seg("drawer", [["pats", "Patterns"], ["kits", "Kits"], ["time", "Tempo"]], U.drawer);
		const body = U.drawer === "pats" ? this.patKeys() + `<div class="keys fix pk4">${btn("newBeat", "", ico(K.plus, 18) + "New beat", "op")}${btn("copyBeat", "", ico(K.twice, 18) + "Duplicate", "op", "Duplicate the beat, with its sounds")}${btn("copyPat", "", ico(K.copy, 18), "op", "Copy the pattern")}${btn("pastePat", "", ico(K.paste, 18), "op", "Paste the pattern")}</div>`
			: U.drawer === "kits" ? `<div class="keys fix" style="gap:4px">${Array.from({ length: n / 16 }, (_, i) => btn("kits", i, i * 16 + 1, "op" + (k0 === i ? " on" : ""), `Kits ${i * 16 + 1} to ${i * 16 + 16}`, `aria-pressed="${k0 === i}" style="height:44px;font-family:var(--mono)"`)).join("")}</div><div class="fill g4 g4x4">${Array.from({ length: 16 }, (_, i) => { const k = k0 * 16 + i, on = k === d.kit, name = d.kitLabel(k); return btn("kitTo", k, `${String(k + 1).padStart(2, "0")}${on ? unsaved(d) : ""}<b>${esc(name || "Empty")}</b>`, "pt16 kt" + (on ? " on" : "") + (name || on ? "" : " none"), `Kit ${k + 1} ${name}`); }).join("")}</div><div class="keys fix ka">${[["saveKit", K.save, "Save"], ["saveAs", K.plus, U.saveAs ? "Tap" : "Save as"], ["kitName", K.pen, "Name"], ["kitCopy", K.copy, "Copy"], ["kitPaste", K.paste, "Paste"], ["kitClear", K.bin, "Clear"], ["kitBack", K.undo, "Reload"]].map(([a, ic, n]) => btn(a, "", ico(ic, 18) + n + (a === "saveKit" ? unsaved(d) : ""), "key" + (a === "saveAs" && U.saveAs ? " on" : ""))).join("")}</div>`
			: `<div class="fill g4">${pad("t", { n: "Tempo", v: String(Math.round(d.bpm * 10) / 10) })}${pad("n", { n: "Steps", v: String(d.len) })}${pad("w", { n: "Swing" })}${btn("speed", "", `<span style="font:600 16px var(--sans)">Speed</span><span style="font:600 22px var(--mono)">${esc(d.P.tempoMultiplier || d.P.multiplier)}</span>`, "key", "Speed", 'style="height:auto;gap:14px"')}</div>${Time.keys()}`;
		return `<div class="sheet drw" role="dialog" aria-label="Patterns and kits" data-k="pattern"><div class="row fix" style="gap:8px"><div class="fill">${tabs}</div>${btn("close", "", ico(K.drop, 22, 2), "x c", "Close")}</div>${body}</div>`;
	},
	sheet() {
		if (U.sheet === "pattern") return this.drawer();
		if (U.sheet === "beat") return this.beat();
		if (U.sheet === "machine") return Sounds.html();
		const d = D(), s = S(), t = U.sheet === "lfoTarget" ? Layers.t : s.tr;
		let h = "", title = "";
		if (U.sheet === "ask") {
			const m = U.ask; title = m.title || (m.message.startsWith("You changed") ? "Save the sounds?" : U.asker.name);
			h = `<p style="color:var(--tx);font-size:18px;line-height:24px">${m.message || "Go on?"}</p>${(m.alternatives || []).map((a, i) => btn("answer", i, esc(a.label), "op on")).join("")}${btn("answer", -1, esc(m.confirm || "Go on"), "op")}${btn("close", "", "Cancel", "op", "", 'style="background:none;color:inherit;box-shadow:inset 0 0 0 1px var(--ln)"')}`;
		} else if (U.sheet === "value") {
			const v = value(U.val), x = v.get(); title = v.title || v.name;
			h = `<div class="big">${esc(v.fmt(x))}</div>` + (v.choices ? `<div class="scroll" style="max-height:40vh"><div class="g4">${v.choices.map((n, i) => btn("choice", i, esc(n), "op" + (d.ix(x, v.choices.length) === i ? " on" : ""))).join("")}</div></div>` : `<div class="keys">${(v.quick ? [-1, 1] : [-10, -1, 1, 10]).map(n => btn("nudge", n, n > 0 ? "+" + n : "−" + -n, "op", "", 'style="height:58px;font:600 20px var(--mono)"')).join("")}</div>${v.quick ? `<div class="keys">${v.quick.filter(n => n <= v.max).map(n => btn("exact", n, n, "op" + (n === x ? " on" : ""), "", 'style="height:58px;font:600 20px var(--mono)"')).join("")}</div>` : ""}${v.keep != null ? `<div class="keys">${btn("exact", v.keep, "Keep the tempo", "op" + (x === v.keep ? " on" : ""))}</div>` : ""}`) + (v.off && v.locked ? btn("unlock", "", ico(K.bin, 18) + "Remove the lock", "op") : "");
		} else if (U.sheet === "name") {
			const n = U.naming; if (!n) return ""; title = n.title;
			h = `<input id="kitname" type="text" value="${esc(n.value)}" maxlength="${n.max}" autocapitalize="characters" autocomplete="off" spellcheck="false" aria-label="${esc(title)}">${btn("named", "", ico(K.ok, 18) + "Rename", "op on")}`;
		} else if (U.sheet === "scale") {
			const n = isFlat(s.root, s.scale) ? NOTE_FLAT : NOTE; title = n[s.root] + " " + s.scale;
			h = `<div class="g4" style="grid-template-columns:repeat(6,minmax(0,1fr))">${n.map((x, i) => btn("root", i, x, "op" + (i === s.root ? " on" : ""), "", 'style="font-family:var(--mono)"')).join("")}</div><div class="g4 scroll" style="grid-template-columns:repeat(2,minmax(0,1fr))">${Object.entries(SCALES).map(([k, a]) => btn("scale", k, `<span>${k}</span><span class="row" style="gap:2px">${Array.from({ length: 12 }, (_, i) => `<i style="width:4px;height:16px;border-radius:1px;background:currentColor;opacity:${a.includes(i) ? 1 : .22}"></i>`).join("")}</span>`, "op opw" + (k === s.scale ? " on" : ""), k)).join("")}</div>`;
		} else if (U.sheet === "mx" || U.sheet === "my" || (U.sheet === "lfoTarget" && !d.mm)) {
			const lfo = U.sheet === "lfoTarget", k = lfo ? d.K.tracks[t].lfo : null, tt = lfo ? k.track : t, cur = lfo ? k.param : Bend.pair()[U.sheet === "mx" ? 0 : 1];
			title = lfo ? "The LFO moves" : U.sheet === "mx" ? "Sideways moves" : "Up and down moves";
			h = (lfo ? `<div class="hs row" style="gap:6px">${Array.from({ length: 16 }, (_, i) => btn("lfoTrack", i, `${i + 1} ${esc(d.machine(i))}`, "chip" + (i === tt ? " on" : ""))).join("")}</div>` : "") + `<div class="scroll pick" style="max-height:52vh">${d.secs.map(([sec, n]) => `<h2 style="margin-top:8px">${n}</h2>${d.groups(tt, sec).map(g => `<div class="pg"><span style="font:500 15px/18px var(--sans);padding-top:14px">${esc(g.t)}</span><div class="pk">${g.k.map(p => btn(lfo ? "lfoParam" : "axis", p, esc(d.name(tt, p)), p === cur ? "on" : "", "", p === cur ? 'style="background:var(--sel);color:var(--si)"' : "")).join("")}</div></div>`).join("")}`).join("")}</div>`;
		} else if (U.sheet === "lfoTarget") {
			const b = 32 + s.lfo * 8, L = d.d.catalogue.lfo, pg = d.ix(d.val(t, b), L.pages.length), ds = d.dests(t, 4 + s.lfo); title = `LFO ${s.lfo + 1} moves`;
			h = `<h3>Page</h3><div class="g4">${L.pages.slice(0, 8).map((n, i) => btn("lfoPage", i, n, "op" + (i === pg ? " on" : ""))).join("")}</div><h3>Value</h3><div class="g4">${ds.map((n, i) => btn("lfoDest", i, esc(n), "op" + (i === d.ix(d.val(t, b + 1), ds.length) ? " on" : ""), "", /^—/.test(n) ? "disabled style='opacity:.3'" : "")).join("")}</div>`;
		} else if (U.sheet === "rowpat") {
			title = `Row ${s.row + 1}`; h = `<div class="rowpat">${this.patKeys(this.rowPattern())}</div>`;
		} else if (Tools.sheets[U.sheet]) {
			[title, h] = Tools.sheets[U.sheet]();
		} else if (U.sheet === "global") {
			title = "Settings"; const g = Math.round(mc().kept.gain || 0), site = /^https?:/.test(location.protocol) && /\/play\//.test(location.pathname);
			h = `<div class="keys">${[-3, 3].map(n => btn("gain", n, n > 0 ? "Louder" : "Quieter", "op")).join("")}<span class="op" style="font-family:var(--mono)">${g > 0 ? "+" : ""}${g} dB</span></div>${btn("sync", "", `<span>Play both machines in sync</span><span class="sw"></span>`, "op opw" + (U.sync ? " on" : ""), "", `aria-pressed="${U.sync}" style="background:none;color:inherit;box-shadow:inset 0 0 0 1px var(--ln);height:52px"`)}${d.mm ? `<div class="g4 tools" style="grid-template-columns:1fr">${pad("z.tune", { n: "Master tune" })}</div>` : btn("extended", "", `<span>Extended patterns, a kit for each</span><span class="sw"></span>`, "op opw" + (d.d.global && d.d.global.extendedMode ? " on" : ""), "", `aria-pressed="${!!(d.d.global && d.d.global.extendedMode)}" style="background:none;color:inherit;box-shadow:inset 0 0 0 1px var(--ln);height:52px"`)}${btn("factory", "", U.sure ? "Tap again to replace everything" : `Bring back the ${NAMES[U.mach]}'s first content`, "op", "", U.sure ? 'style="background:#c62a20;color:#fff"' : "")}${Sound.delay ? `<p>Sound comes about ${Sound.delay} ms after a tap here.${Sound.delay > 80 ? " Wireless headphones and speakers cause most of that: use the phone's speaker or a cable to play." : ""}</p>` : ""}<p>mdmm ${esc(window.MDMM_WEB.edition || window.MDMM_WEB.version)}, on its own sound engine.${site ? ' <a href="/" style="color:inherit">mdmm.dev</a>' : ""}</p>`;
		}
		return `<div class="sheet" role="dialog" aria-modal="true" aria-label="${esc(title)}" data-k="${U.sheet}"><header><h2>${esc(title)}</h2>${Lcd.text && U.sheet !== "ask" ? `<em class="msg" role="status">${esc(Lcd.text)}</em>` : ""}${U.sheet === "ask" ? "" : btn("close", "", ico(K.ok, 24, 2), "x c", "Done")}</header>${h}</div>`;
	},
	/* after a page is on the screen: sizes, and where the roll stands */
	/* the roll stands where it was left; another track or pattern without a note in view: at its notes, all of them or where most are */
	roll(el) {
		const s = S(), d = D(), n = d.notes(s.tr), key = `${s.tr}.${d.pat}`, SW = 30, RH = 28, w = el.clientWidth - 46, h = el.clientHeight;
		if (el._at === key || !h) return;
		const again = el._at == null && s.roll0, at0 = again ? s.roll0 : [el.scrollLeft, el.scrollTop];
		const seen = q => { const x = q.s * SW, y = (this.TOP - q.n) * RH; return x >= at0[0] - SW && x < at0[0] + w && y >= at0[1] - RH / 2 && y < at0[1] + h - RH / 2; };
		if ((again || el._at != null) && (!n.length || n.some(seen))) { el.scrollLeft = at0[0]; el.scrollTop = at0[1]; }
		else {
			const bar = n.some(q => q.s >> 4 === s.bar) ? s.bar : n.length ? n[0].s >> 4 : 0, v = (n.length ? n.filter(q => q.s >> 4 === bar) : []).map(q => q.n).sort((a, b) => a - b);
			const all = v.length ? v[v.length - 1] - v[0] + 2 <= h / RH : false, mid = !v.length ? 60 : all ? (v[0] + v[v.length - 1]) / 2 : v[v.length >> 1];
			el.scrollLeft = bar * 16 * SW; el.scrollTop = Math.max(0, (this.TOP - mid + .5) * RH - h / 2);
		}
		const first = el._at == null; el._at = key;
		const stand = () => { if (!el.isConnected || !el.clientHeight) return; const u = S(); u.roll0 = [el.scrollLeft, el.scrollTop]; const last = Math.ceil(D().len / 16) - 1, bar = clamp(el.scrollLeft + 2 >= el.scrollWidth - el.clientWidth && el.scrollLeft > 0 ? last : Math.floor((el.scrollLeft + el.clientWidth / 3) / (16 * SW)), 0, last); if (bar !== u.bar) { u.bar = bar; paint(); } };
		if (first) el.addEventListener("scroll", stand); stand();
	},
	after() {
		for (const g of $$("#page .grid")) { const r = g.getBoundingClientRect(), k = g.dataset.grid, z = this.size[k]; if (r.height && (!z || Math.abs(z.h - r.height) > 2 || Math.abs(z.w - r.width) > 2)) { this.size[k] = { w: r.width, h: r.height }; paint(); } }
		const roll = $("#page [data-roll]"), s = S();
		/* a list starts at what is chosen: the pattern in Arrange, the sound or the machine that the track has */
		for (const l of $$('#page .pats, #over [data-at="on"]')) if (l._at !== l.dataset.k) {
			l._at = l.dataset.k; const o = l.querySelector(".on"); if (!o) continue;
			const a = l.getBoundingClientRect(), b = o.getBoundingClientRect(); l.scrollLeft += b.left - a.left - (a.width - b.width) / 2; l.scrollTop += b.top - a.top - (a.height - b.height) / 2;
		}
		if (roll) this.roll(roll);
		if (Keep.was !== Keep.on) { Keep.was = Keep.on; Lcd.fit(); }
	}
};
/* the title of an inner page plays the track */
G.pads1 = { down(e, el) { const s = S(), d = D(), n = 12 * (s.oct + 1) + s.root; el.classList.add("on"); d.noteOn(s.tr, .85, n); return { n, t: s.tr, x: e.clientX }; }, move() { }, up(e, p, el) { D().noteOff(p.t, D().mm ? p.n : undefined); $("#top .who") && $("#top .who").classList.remove("on"); const dx = e.clientX - p.x; if (Math.abs(dx) > 44) nextTrack(dx < 0 ? 1 : -1); } };

const Acts = {
	mixTab(v) { quiet(); U.mix = v; Choices.save(); paint(); }, onBar() { U.onBar = !U.onBar; if (!U.onBar && Mutes.wait.size) Mutes.go(); Choices.save(); paint(); say(U.onBar ? "MUTES WAIT FOR THE BAR" : "MUTES AT ONCE"); },
	soloKey() { U.soloKey = !U.soloKey; if (!U.soloKey) Mutes.end(); paint(); say(U.soloKey ? "TAP A TRACK TO HEAR IT ALONE" : "SOLO OFF"); }, allOn() { U.soloKey = false; Mutes.allOn(); },
	time(v) {
		U[v] = !U[v];
		if (v === "first" && U.first) for (const s of U.ms) s.rec = true;
		Choices.save(); Time.even(); paint();
		say({ click: U.click ? "CLICK ON" : "CLICK OFF", count: U.count ? "A BAR BEFORE EACH RECORDING" : "NO COUNT-IN", first: U.first ? "HIT A PAD TO RECORD" : "PLAY STARTS" }[v]);
	},
	play() {
		const on = !(D().playing || Time.counting), s = S(), l = s.chain;
		if (on && l && l.length > 1) { Acts.chain(); return; }
		if (on && l) { s.chain = null; if (l.length) { startBeat(l[0]).then(ok => { if (ok) transport(true); }); return; } }
		if (on && s.rec && !U.count) say("RECORDING"); else if (on && D().chains && !D().songMode) say("CHAIN " + D().chains.map(patName).slice(0, 4).join(" "));
		transport(on); if (!on) Arp.stop();
	},
	openVal(v) { Lcd.clear(); U.under = U.sheet; U.sheet = "value"; U.val = v; U.valG = 0; paint(); },
	gridBank(v) { U.gridBank = +v; paint(); },
	/* a song row's pattern from the grid of all of them */
	rowGrid() { const r = Pages.rowPattern(); U.gridBank = r >> 4; U.sheet = "rowpat"; paint(); },
	rowTo(v) { const was = Pages.rowPattern(); U.sheet = "row"; if (+v !== was) Acts.rowPat(+v - was); paint(); say(`ROW ${S().row + 1}: ${patName(+v)}`); },
	arpWay() { const s = S(); s.arpWay = ((s.arpWay || 0) + 1) % ARPS.length; Choices.save(); paint(); say("ARP " + ARPS[s.arpWay].toUpperCase()); },
	rec() { const s = S(); s.rec = !s.rec; Take.last = 0; Take.watch(); Keep.drop(); paint(); say(s.rec ? D().playing ? "RECORDING" : U.first ? "HIT A PAD TO RECORD" : "RECORDING. PRESS PLAY" : "RECORDING OFF"); },
	look() { Look.set(!Look.light(U.mach)); },
	/* what an undo step was, and where, when that is not the pattern on the screen */
	undone(n) { const w = mc().labels[n], p = mc().places[n], far = p != null && p !== D().pat && !(w || "").includes(patName(p)); return (far ? " IN " + patName(p) : "") + (w ? ": " + w : ""); },
	undo(v) {
		Take.watch();
		if (mc().taking) {
			const n = Take.mach === U.mach ? performance.now() - Take.last : 1e9;
			if (n < 200 && v !== "now") { setTimeout(() => Acts.undo("now"), 200 - n); return; }	/* the newest hit is still on its way: this Undo is for it too */
			if (Take.over()) { say("NOTHING MORE IN THIS TAKE"); return; }
			Take.last = 0;
		}
		if (Beats.undo()) return;
		const m = mc(); m.floor = Math.min(m.floor || 0, Undos(U.mach)); if (!D().canUndo || Undos(U.mach) <= m.floor) { say("NOTHING TO UNDO"); return; }
		const w = this.undone(Undos(U.mach)); m.undoing = (m.undoing || 0) + 1; m.send({ op: "undo" }).then(r => { m.undoing--; if (r.ok) say("UNDONE" + w.toUpperCase()); });
	},
	redo() { U.menu = false; if (Beats.redo()) { paint(); return; } const w = this.undone(Undos(U.mach) + 1); mc().send({ op: "redo" }).then(r => { if (r.ok) say(w ? "AGAIN" + w : "REDO"); }); },
	menu() { U.menu = !U.menu; paint(); }, tabs() { U.tabs = !U.tabs; paint(); }, close() { U.sheet = U.sheet === "value" && U.under || U.sheet === "rowpat" && "row" || (U.sheet === "name" && U.naming ? U.naming.back : ""); U.under = ""; U.naming = null; U.sure = false; paint(); },
	sheet(v) { U.menu = false; U.noFile = ""; if (v === "machine") { Sounds.now = null; if (Layers.there()) Layers.open(); } U.sheet = v; U.sure = false; paint(); },
	/* the display: its tempo opens Tempo, its pattern Patterns, its kit Kits */
	display(v, el, e) { const q = e && e.clientX && [...el.querySelectorAll("[data-d]")].find(x => { const r = x.getBoundingClientRect(); return e.clientX > r.left - 6 && e.clientX < r.right + 6 && e.clientY > r.top - 4 && e.clientY < r.bottom + 4; }); if (q) { U.drawer = q.dataset.d; U.saveAs = false; } Acts.sheet("pattern"); },
	top(v) { U.from = ""; const T = TOPS, a = T.indexOf(U.top), b = T.indexOf(v), was = U.page; U.top = v; go("", null, was ? "out" : a === b ? null : b > a ? "left" : "right"); },
	mach(v) { if (+v === U.mach) return; U.from = ""; quiet(); Keep.drop(); U.mach = +v; const beat = U.sheet === "beat"; go("", null, +v ? "left" : "right"); mc().sound(); if (beat) { U.sheet = "beat"; paint(); } if (Mutes.out(U.mach)) Mutes.say(); else if (U.quiet[U.mach]) say(`${NAMES[U.mach].toUpperCase()} IS SILENT, SEE MIX`); },
	back() { go(UP[U.page]); }, prev() { nextTrack(-1); }, next() { nextTrack(1); },
	page(v) { go(v, v === "sound" && S().sec === "lfo" ? {} : null); },
	flag(v) { const s = S(); s[v] = !s[v]; if (v === "hex") Pages.size = {}; if (v === "arp" && !s.arp) Arp.stop(); Choices.save(); paint(); say({ roll: s.roll ? "HOLD A PAD TO ROLL" : "ROLL OFF", bend: s.bend ? "PUSH A HELD PAD SIDEWAYS" : "BEND OFF", hex: s.hex ? "HEXAGONS" : "SQUARES", arp: s.arp ? "ARP ON" : "ARP OFF" }[v]); },
	/* the key is for the fingers. Chords that are written in a pattern stay chords, so a line of single notes can go over them */
	chord() {
		const s = S(); s.chord = !s.chord;
		/* our own engine plays keys held together as a chord on their track; POLY, which takes the voices of other tracks, only ends here */
		if (Layers.there()) { Choices.save(); paint(); say(s.chord ? `CHORDS ON TRACK ${s.tr + 1}` : "CHORDS OFF"); if (!s.chord && D().poly && !D().hasChords()) mc().send({ op: "poly", on: false, t: s.tr }); return; }
	 if (!s.chord && D().hasChords()) { Choices.save(); paint(); say("SINGLE NOTES. WRITTEN CHORDS STAY"); return; } mc().send({ op: "poly", on: s.chord, t: s.tr }).then(r => { if (r.ok) say(!s.chord ? "CHORDS OFF" : (n => n && n < 6 ? `CHORDS OF ${n} ${n === 1 ? "NOTE" : "NOTES"}, THE REST PLAYS ON` : `CHORDS ON TRACK ${s.tr + 1}`)(D().M.polyVoices)); }); Choices.save(); paint();
	},
	rate() { const s = S(); s.rate = (s.rate + 1) % RATES.length; Choices.save(); paint(); say(`${isMM() ? "ARP" : "ROLL"} ${RATES[s.rate][0]}`); },
	oct(v) { const s = S(); s.oct = clamp(s.oct + +v, 0, 7); Choices.save(); paint(); }, root(v) { S().root = +v; Choices.save(); paint(); }, scale(v) { S().scale = v; Pages.size = {}; Choices.save(); paint(); },
	bar(v) { S().bar = +v; const el = $("#page [data-roll]"); if (el) el.scrollLeft = v * 480; paint(); }, tool(v) { if (v === "swing" && S().tool === v) { Acts.openVal("w"); return; } S().tool = v; paint(); if (v === "swing") say(`SWING ${value("w").get()} %${value("w").get() === 50 ? " IS NONE" : ""}. TAP AGAIN TO SET IT`); }, sec(v) { const s = S(); s.sec = v; s.sel = -1; Choices.save(); paint(); }, fx(v) { S().fx = +v; paint(); },
	mark(v) { const d = D(), s = S(), g = mc().gesture(); if (v === "off") { const on = d.marks(s.tr).off.has(s.at); d.setStep(s.tr, s.at, on ? null : { off: true }, g); return; } if (d.mm && v === "trig") { const on = d.marks(s.tr).trig.has(s.at); if (on) d.setStep(s.tr, s.at, null, g); else d.setStep(s.tr, s.at, { n: [12 * (s.oct + 1) + s.root], a: true, f: true, l: true }, g); return; } toggleMark(v, s.tr, s.at, g); },
	lane(v) { S().lane = +v; paint(); }, pickLane(v) { go("", { lane: +v, view: "locks" }); say("NOW DRAG A STEP"); },
	shape(v) {
		const d = D(), s = S(), p = s.lane, m = d.marks(s.tr), g = mc().gesture();
		if (v === "clear") { d.clearLane(s.tr, p); say("CLEARED"); return; }
		const st = Array.from({ length: d.len }, (_, i) => i).filter(i => d.mm || m.trig.has(i)), f = { up: u => u, down: u => 1 - u, hill: u => 1 - Math.abs(u * 2 - 1), rnd: () => Math.random() }[v];
		if (!st.length) { say("NO TRIGS TO LOCK"); return; }
		for (const i of st) d.lock(s.tr, p, i, clamp(Math.round(f(d.len > 1 ? i / (d.len - 1) : 0) * 127)), g); say("DRAWN");
	},
	lfoN(v) { S().lfo = +v; paint(); },
	lfoWave(v) { const d = D(), s = S(), b = 32 + s.lfo * 8, L = d.d.catalogue.lfo.waves, now = L[d.ix(d.val(Layers.t, b + 3), L.length)], name = ["TRI", "SAW", "SQR", "EXP", "RMP", "RND"][+v], want = now === name && L.includes("I" + name) ? "I" + name : name; d.set(Layers.t, b + 3, d.raw(L.indexOf(want), L.length), 0); },
	lfoTrig(v) { const d = D(), s = S(); if (d.mm) d.set(Layers.t, 32 + s.lfo * 8 + 2, d.raw(+v, d.d.catalogue.lfo.trigs.length), 0); else mc().send({ op: "lfo", k: d.kit, t: s.tr, field: "update", v: +v }); },
	lfoShape(v) { mc().send({ op: "lfo", k: D().kit, t: S().tr, field: "shape" + v[0], v: +v.slice(1) }); },
	lfoTrack(v) { mc().send({ op: "lfo", k: D().kit, t: S().tr, field: "track", v: +v }); }, lfoParam(v) { mc().send({ op: "lfo", k: D().kit, t: S().tr, field: "param", v: +v }); Acts.close(); },
	lfoPage(v) { const d = D(), s = S(); d.set(Layers.t, 32 + s.lfo * 8, d.raw(+v, d.d.catalogue.lfo.pages.length), 0); }, lfoDest(v) { const d = D(), s = S(); d.set(Layers.t, 33 + s.lfo * 8, d.raw(+v, 8), 0); Acts.close(); },
	axis(v) { const s = S(); s[U.sheet] = +v; s.trail = []; Choices.save(); Acts.close(); },
	moveRec() { const s = S(), on = recording(); s.rec = !on; Take.watch(); if (!on && !D().playing) transport(true); Take.last = 0; paint(); say(on ? "RECORDING OFF" : "MOVE TO RECORD"); },
	addNote(v, el, e) { const r = el.getBoundingClientRect(), d = D(), s = S(), st = clamp(Math.floor((e.clientX - r.left) / 30), 0, d.len - 1), n = Pages.TOP - Math.floor((e.clientY - r.top) / 28), old = d.stepAt(s.tr, st), g = mc().gesture(); const chord = s.chord && old && old.n ? [...old.n, n] : [n]; const q = d.notes(s.tr).find(x => x.s === st); if (q && q.off >= 0 && !s.chord) d.setStep(s.tr, q.off, null, g); d.putNote(s.tr, st, chord, q && s.chord ? q.len : 2, g); s.note = { s: st, i: chord.length - 1 }; hearNote(s.tr, n); say(`${noteName(n)} STEP ${st + 1}`); },
	dropNote() { const d = D(), s = S(), q = s.note && d.notes(s.tr).find(x => x.s === s.note.s && x.i === s.note.i); if (q) d.dropNote(s.tr, q, mc().gesture()); s.note = null; paint(); }, openStep(v) { U.from = U.top; U.top = "sound"; const n = +v; go("", { at: n, bar: n >> 4, sec: Pages.stepSec(S()) }); say(`STEP ${n + 1}: DRAG TO LOCK`); },
	mute() { Mutes.mark(U.mach, S().tr); }, muteT(v) { Mutes.mark(U.mach, +v); }, track(v) { const s = S(); U.from = ""; s.tr = +v; s.lane = s.sel = -1; s.at = -1; s.note = null; s.trail = []; if (!D().playing) hear(+v); paint(); },
	view(v) { S().view = v; Choices.save(); paint(); }, way(v) { quiet(); S().way = v; Choices.save(); paint(); }, drawer(v) { U.drawer = v; U.saveAs = false; paint(); }, kits(v) { S().kits = +v; paint(); },
	/* Sound: a step to lock, the same one again (or Done) for the whole sound */
	at(v) { const s = S(), n = +v; if (n < 0 && U.from === "seq") { s.at = -1; U.from = ""; U.top = "seq"; go("", null, "right"); return; } s.at = n === s.at ? -1 : n; paint(); say(s.at < 0 ? "THE WHOLE SOUND" : D().mm || D().marks(s.tr).trig.has(n) ? `STEP ${n + 1}: DRAG TO LOCK` : `STEP ${n + 1} HAS NO TRIG. TAP TRIG`); },
	kitTo(v) { const k = +v; if (D().pat !== D().now) { const p = D().pat; mc().follow = null; mc().send({ op: "patternKit", p, v: k }).then(r => { if (r.ok) say(`${patName(p)} STARTS WITH KIT ${k + 1}`); }); return; } if (k !== D().kit) mc().send(D().mm ? { op: "loadKit", k } : { op: "kitLoad", k }); },
	cell(v) { const [t, s] = v.split(".").map(Number), d = D(), on = !d.marks(t).trig.has(s); d.mark("trig", t, s, on, mc().gesture()); S().tr = t; if (on) hear(t); },
	route(v) { const [t, bit] = v.split(".").map(Number), d = D(); const out = d.K.tracks[t].outputs ^ bit; mc().send({ op: "route", k: d.kit, t, out }).then(r => { if (r.ok && !(out & 1)) say(`TRACK ${t + 1} IS NOT HEARD WITHOUT AB`); }); },
	bank(v) { S().bank = +v; paint(); },
	pat(v) { const s = S(); if (s.chain) { const l = s.chain; if (l.includes(+v)) { say("EACH PATTERN ONCE. A SONG CAN REPEAT"); return; } if (l.length && l[0] >> 4 !== +v >> 4) { say("ONE BANK ONLY. A SONG TAKES ALL"); return; } l.push(+v); say("CHAIN " + s.chain.map(patName).slice(-4).join(" ")); paint(); return; } startBeat(+v); },
	chain() { const s = S(); if (!s.chain && Sync.chained) { Sync.unchain().then(() => { say("CHAIN OFF"); paint(); }); return; } if (!s.chain) { s.chain = []; say("TAP PATTERNS, THEN PLAY"); paint(); return; } const l = s.chain; s.chain = null; paint(); if (l.length < 2) { for (const m of Sync.both ? machines : [mc()]) m.send({ op: "chainClear" }); say("CHAIN OFF"); return; } Sync.chain(l); },
	row(v) { if (U.swiped !== "") { U.swiped = ""; shown.delete("#page"); paint(); return; } S().row = +v; U.sheet = "row"; paint(); },
	rowPlay(v) { Sync.run({ op: "playFrom", i: +v }); },
	rowUp(v) { if (+v > 0) mc().send({ op: "rowMove", s: D().songSlot, from: +v, to: +v - 1 }); },
	rowDel(v) { U.swiped = ""; U.sheet = ""; mc().send({ op: "rowDelete", s: D().songSlot, i: +v }).then(() => { shown.delete("#page"); say("ROW DELETED. UNDO BRINGS IT BACK"); paint(); }); },
	rowAdd() { const d = D(), i = d.rows.length; mc().send({ op: "rowInsert", s: d.songSlot, i, row: Pages.newRow(d.pat) }).then(r => { if (r.ok) { S().row = i; U.sheet = "row"; paint(); } }); },
	rowPat(v) { const d = D(), r = d.rows[S().row], p = clamp(r.pattern + +v, 0, 127), n = Pages.newRow(p); mc().send({ op: "rowSet", s: d.songSlot, i: S().row, row: d.mm ? { ...r, pattern: p, length: n.length } : { ...r, pattern: p, start: 0, end: n.end } }); },
	/* one visit to the sheet is one undo step */
	exact(v) { const x = value(U.val); U.valG = U.valG || mc().gesture(); x.set(clamp(+v, x.min ?? 0, x.max ?? 127), U.valG); mc().flush(); paint(); },
	nudge(v) { const x = value(U.val); U.valG = U.valG || mc().gesture(); x.set(clamp((x.start ? x.start(x.get()) : x.get()) + +v, x.min ?? 0, x.max ?? 127), U.valG); mc().flush(); paint(); if (/^[pk]/.test(U.val)) hear(+U.val.split(".")[1]); },
	choice(v) { const x = value(U.val), d = D(); U.valG = U.valG || mc().gesture(); x.set(d.raw(+v, x.choices.length), U.valG); mc().flush(); paint(); }, unlock() { value(U.val).off(); Acts.close(); },
	speed() { const d = D(), l = ["1X", "2X", "3/4X", "3/2X"], now = d.P.tempoMultiplier || d.P.multiplier; mc().send({ op: "speed", p: d.pat, v: l[(l.indexOf(now) + 1) % 4] }); },
	saveKit() { mc().send({ op: "saveKit" }).then(r => { if (r.ok) say("KIT SAVED"); }); },
	kitName() { Tools.askName("Name of the kit", D().kitName || "", D().mm ? 11 : 16, "pattern", name => mc().send({ op: "kitName", k: D().kit, name }).then(r => { if (r.ok) say("KIT " + name); })); },
	named() { const n = U.naming, name = $("#kitname").value.toUpperCase().slice(0, n.max); n.run(name); Acts.close(); },
	copyTrack() { const d = D(); mc().send({ op: "trackCopy", p: d.pat, k: d.kit, t: S().tr, what: Pages.parts(d) }).then(r => { if (r.ok) say(`TRACK ${S().tr + 1} COPIED`); }); Acts.menu(); },
	pasteTrack() { const d = D(); mc().send({ op: "trackPaste", p: d.pat, k: d.kit, to: [S().tr], what: Pages.parts(d) }).then(r => { if (r.ok && r.note) say("PASTED"); }); Acts.menu(); },
	clearTrack() { const d = D(); mc().send({ op: "trackClear", p: d.pat, k: d.kit, t: S().tr, what: [d.mm ? "notes" : "trigs", "slide", "locks"].concat(d.mm ? [] : ["accent"]) }).then(r => { if (r.ok && r.note) say("CLEARED. UNDO BRINGS IT BACK"); }); Acts.menu(); },
	/* the pattern that was tapped, also while it still waits; v: this one */
	copyPat(v) { const p = v ? +v : D().chosen; mc().send({ op: "patCopy", p }).then(r => { if (r.ok) say(patName(p) + " COPIED"); }); U.menu = false; paint(); }, pastePat(v) { const p = v ? +v : D().chosen; mc().send({ op: "patPaste", p }).then(r => { if (r.ok && r.note) say(`PASTED IN ${patName(p)}${U.sync ? `, ${NAMES[U.mach].toUpperCase()}` : ""}`); }); U.menu = false; paint(); }, clearPat(v) { const p = v ? +v : D().chosen; mc().send({ op: "patClear", p }).then(r => { if (r.ok && r.note) say(patName(p) + " CLEARED. UNDO BRINGS IT BACK"); }); Acts.menu(); },
	random() { const d = D(), t = S().tr, sec = Pages.stepSec(S()); d.setMany(d.places(t, sec).filter(p => p >= 0 && !["VOL", "PAN", "LEV"].includes(d.name(t, p))).map(p => [t, p, Math.floor(Math.random() * 128)]), mc().gesture()).then(() => { hear(t); say("RANDOMISED"); }); Acts.menu(); },
	/* one machine alone: the other plays on, silent */
	quiet(v) { const i = +v; U.quiet[i] = !U.quiet[i]; if (U.quiet[i] && U.quiet[1 - i]) U.quiet[1 - i] = false; Mutes.hush(); Choices.save(); paint(); say(U.quiet[i] ? `ONLY THE ${NAMES[1 - i].toUpperCase()}` : "BOTH MACHINES HEARD"); },
	sync() { U.menu = false; Sync.set(!U.sync); },
	keep() { Keep.take(); },
	/* an answer to what the machine asked: the alternative's own commands first, then the command again, forced */
	async answer(v) {
		const m = U.ask, from = U.before, plain = c => { const { id, ...x } = c; return x; }, h = U.asker; U.sheet = from || ""; paint();
		if (m.run) { await m.run(+v); return; }
		for (const c of +v < 0 ? [] : m.alternatives[+v].first || []) if (!(await h.send(plain(c))).ok) return;
		await h.send({ ...plain(m.command), force: true }).then(r => { if (r.ok && /^(pat|track)Clear$/.test(m.command.op)) say("CLEARED. UNDO BRINGS IT BACK"); });
	},
	gain(v) { const db = clamp(Math.round(mc().kept.gain || 0) + +v, -30, 6); mc().send({ op: "outputGain", db }); mc().kept.gain = db; paint(); },
	factory() { if (!U.sure) { U.sure = true; paint(); return; } U.sure = false; U.sheet = ""; mc().send({ op: "machineReset", how: "factory" }).then(r => { if (r.ok) say("FIRST CONTENT IS BACK"); }); paint(); },
	audition(v) { mc().send({ op: "audition", bank: "rom", slot: +v }); }, loadSample(v) { mc().send({ op: "chooseSample", slot: +v }); },
	/* a sample machine starts plain: the values of the machine before it would cut the sample short */
	async plain(t, name, values, g) { const d = D(), m = d.d.catalogue.machines.find(x => x.machine === name); if (!m) return false; if (d.machine(t) === name) return true; const r = await mc().send({ op: "machine", k: d.kit, t, model: m.model, g }); if (!r.ok) return false; await mc().send({ op: "clearSound", k: d.kit, t, g }); await mc().send({ op: "params", k: d.kit, g, values: values.map((v, i) => [t, i, v]) }); return true; },
	async useSample(v) { const t = S().tr, n = "ROM-" + String(+v + 1).padStart(2, "0"); if (await Acts.plain(t, n, [64, 127, 127, 0, 0, 127, 0, 0], mc().gesture())) { say(`${n} ON TRACK ${t + 1}`); hear(t); } },
	async resample() { const g = mc().gesture(); if (!await Acts.plain(12, "RAM-R1", [127, 64, 0, 64, 0, 0, 127, 127], g) || !await Acts.plain(13, "RAM-P1", [64, 127, 127, 0, 0, 127, 0, 0], g)) return; D().mark("trig", 12, 0, true, g); say("TRACK 13 RECORDS, 14 PLAYS"); }
};
Pages.rowPattern = () => { const k = S().row; if (!Song.one) return D().rows[k].pattern; const u = Song.at(k), who = U.rowWho ?? 2; return who === 2 ? u.p[U.mach] : u.p[who]; };
Pages.parts = d => d.mm ? ["notes", "slide", "swing", "locks", "arp", "sound"] : ["trigs", "accent", "swing", "slide", "locks", "sound"];
Pages.newRow = (p, d = D()) => { const x = d.d.patterns[p], len = x ? x.length : 16; return d.mm ? { kind: "pattern", pattern: p, target: 0, repeats: 0, mutes: 0, midiMutes: 0, offset: 0, length: len, transpose: 0, trackTranspose: [0, 0, 0, 0, 0, 0], midiTranspose: [0, 0, 0, 0, 0, 0], ...(d.wide ? { more: Sixteen.blankRow() } : {}), tempo: null, x3: 0, x21: 0 } : { kind: "pattern", pattern: p, repeats: 0, start: 0, end: len, tempo: null, mutes: [] }; };

/* ---------- the start ---------- */
(() => {
	Choices.load(); Look.load();
	if (/#mm/i.test(location.hash)) U.mach = 1; else if (/#md/i.test(location.hash)) U.mach = 0;
	const on = {
		tick: onStep, levels: (m, l) => Meters.hear(m, l), solo: (m, x) => Mutes.take(m, x), say: (t, m) => { if (!m || m === mc()) say(Words.short(String(t)).toUpperCase()); },
		ask: (m, q) => { if (m !== mc() && U.sheet === "ask") return; askFirst(m, q); },
		fail: t => { const b = $("#boot"); b.classList.remove("gone"); b.innerHTML = `<p></p><button type="button">Load again</button>`; b.querySelector("p").textContent = t; b.onclick = () => location.reload(); },
		change: m => { Sync.changed(); if (m === mc()) paint(); }
	};
	NAMES.forEach((n, i) => { const m = new Machine(i === 1, n, on); machines.push(m); models.push(new Model(m)); m.quiet = U.quiet[i]; });
	pointers();
	addEventListener("resize", () => { Screen.fit(); Pages.size = {}; paint(); }); Screen.fit(); new ResizeObserver(() => Lcd.fit()).observe($("#lcd"));
	/* an app: iPhones give a page the whole screen only from the home screen, where it also has its own store */
	const alone = navigator.standalone || matchMedia("(display-mode: standalone)").matches, own = window.top === window;
	if (own && !alone && /iPhone/.test(navigator.userAgent)) $("#boot p").innerHTML = "For full screen: Share, then Add to Home Screen.<br>Work made here stays here, so add it first.";
	if (own && document.querySelector("meta[name=mdmm-offline]") && navigator.serviceWorker) navigator.serviceWorker.register("phone-sw.js").catch(() => {});	/* starts without a network: a site that serves this file puts that tag in the page */
	const boot = $("#boot"), pre = boot.querySelector("pre"), t0 = performance.now();
	/* the start-up picture of the editors. Upright, the four words stand under each other at twice the size: [row, from, to] in the picture */
	const words = [[21, 6, 78], [21, 85, 153], [32, 14, 68], [32, 75, 146]];
	const tall = rows => innerWidth > innerHeight ? rows : rows.slice(3, 18).map(r => r.slice(40, 120)).concat(words.flatMap(([y, a, b]) => rows.slice(y, y + 11).map(r => { const w = r.slice(a, b), l = (80 - w.length) >> 1; return " ".repeat(l) + w.padEnd(80 - l); })));
	const fit = () => { pre.style.transform = "none"; const k = Math.min(2, innerWidth * .94 / Math.max(1, pre.scrollWidth), innerHeight * .6 / Math.max(1, pre.scrollHeight)); pre.style.transform = `scale(${k})`; pre.style.margin = `${-pre.offsetHeight * (1 - k) / 2}px ${-pre.scrollWidth * (1 - k) / 2}px`; };
	const draw = () => { if (boot.classList.contains("gone")) return; pre.textContent = tall(BootArt.frame(calm() ? BootArt.END : performance.now() - t0)).join("\n"); setTimeout(draw, 60); };
	draw(); fit(); addEventListener("resize", fit);
	mc().load().then(() => paint()).catch(e => on.fail(String(e && e.message || e)));
	const start = async () => {
		if (boot.onclick || start.done) return;
		start.done = true;
		Sound.open();
		if (own && !alone && /Android/.test(navigator.userAgent)) document.documentElement.requestFullscreen?.({ navigationUI: "hide" }).catch(() => {});
		boot.querySelector("b").textContent = "STARTING";
		try {
			await mc().sound();
			boot.classList.add("gone"); setTimeout(() => boot.remove(), 500);
			paint();
			setTimeout(() => machines[1 - U.mach].sound().then(() => { Sync.even(); paint(); }).catch(e => console.error("[phone]", e)), 100);	/* the other machine: ready before it is asked for */
		} catch (e) { on.fail(String(e && e.message || e)); }
	};
	boot.addEventListener("click", start); boot.addEventListener("keydown", start);
	document.addEventListener("visibilitychange", () => { Meters.want(); if (document.hidden) { quiet(); for (const m of machines) if (m.journalTimer) m.writeJournal(); for (const m of machines) if (m.node && m.kept.on) m.ask(); } else Sound.wake(); });
	window.mdmmPhone = { U, machines, models, get audio() { return Sound.state; }, get inPage() { return Sound.inPage; } };
	paint();
})();
