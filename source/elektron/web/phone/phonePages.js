"use strict";
/* The phone version's screens, part 2: what each page looks like (Pages) and what its keys do (Acts), then the start. */
const btn = (a, v, inner, cls = "", label = "", x = "") => `<button type="button" class="${cls}" data-a="${a}"${v !== "" && v != null ? ` data-v="${esc(v)}"` : ""}${label ? ` aria-label="${esc(label)}"` : ""} ${x}>${inner}</button>`;
const seg = (a, list, cur, cls = "") => `<div class="seg fix ${cls}" role="group">${list.map(([v, n, ic]) => btn(a, v, (ic ? ico(ic, 18) : "") + `<span>${esc(n)}</span>`, String(v) === String(cur) ? "on" : "", "", `aria-pressed="${String(v) === String(cur)}"`)).join("")}</div>`;
const LFO_MD = ["tri", "saw", "sqr", "lin", "exp", "rnd"], LFO_MM = ["tri", "saw", "sqr", "exp", "rmp", "rnd"];

const Pages = {
	curveNow: null,
	/* ---- frame ---- the name of what the page is about. A tap on a track's name opens its sounds, on a locked value's the values */
	header() {
		const d = D(), s = S(), it = `<div class="sp"></div>${this.lookKey("ib c")}${btn("undo", "", ico(K.undo, 21), "ib c", "Undo")}${btn("menu", "", ico(K.more, 22, 2.6), "ib c", "More", `aria-expanded="${U.menu}"`)}`;
		const name = (a, b, act = "", label = "", mark = "") => act ? `<button type="button" class="hd" ${act} aria-label="${esc(label)}"><b role="heading" aria-level="1">${esc(a)}${mark}</b><span>${esc(b)}</span></button>` : `<div class="hd"><b role="heading" aria-level="1">${esc(a)}</b><span>${esc(b)}</span></div>`;
		if (U.page) return btn("back", "", ico(K.back, 22, 1.9), "ib c back", "Back") + name({ pick: "What to lock", chan: "Channel", master: "Master", sampler: "Sampler" }[U.page], { chan: d.ready ? d.title(s.tr) : "", pick: d.ready ? d.title(s.tr) : "", master: "Drum effects, synth outputs", sampler: "Samples of the drums" }[U.page]) + it;
		if (!d.ready) return name("mdmm", "") + it;
		if (U.top === "mix") return name("Mix", `${Tracks.list.length} tracks`) + it;
		if (U.top === "song" && U.song === "rows") { const n = Song.list().filter(x => x.r.some(r => r && r.kind === "pattern")).length, x = Song.name(); return name(x, n ? n + (n === 1 ? " part" : " parts") : "Empty", 'data-a="songName"', `${x}, rename`) + `<div class="sp"></div>` + btn("sheet", "songs", "Songs", "q", "Open another song, or start a new one") + it.replace('<div class="sp"></div>', ""); }
		if (U.top === "song") return name("Patterns", "Bank " + "ABCDEFGH"[this.bank()]) + it;
		const t = s.tr, title = d.title(t);
		if (U.top === "sound" && s.at >= 0) return name(`Step ${s.at + 1}`, `${title}, this step`) + btn("at", -1, "Done", "q ink", "Back to the whole sound") + it;
		const two = d.mm && Layers.there(), side = two && U.top === "sound" ? Layers.side : "", l = two ? Layers.label(side) : null, n = l ? nice(l.name) : title;
		return name(n, d.machine(side === "b" ? 16 + t : t), 'data-a="sheet" data-v="machine"', `${n}, choose a sound`, l && l.changed ? '<i class="ud" role="img" aria-label="changed"></i>' : "")
			+ (U.top === "sound" ? btn(two ? side ? "soundAny" : "soundNew" : "random", "", ico(K.dice, 20, 1.6), "ib c di", two ? side ? "Any sound for " + side.toUpperCase() : "A new sound nobody has heard" : "Random values") : "") + it;
	},
	lookKey(c) { const on = Look.light(); return btn("look", "", ico(on ? K.moon : K.sun, 20), c, on ? "Dark look" : "Light look"); },
	tabs() { return [["seq", "Sequencer"], ["sound", "Sound"], ["mix", "Mix"], ["song", "Song"]].map(([id, n]) => btn("top", id, `<svg viewBox="0 0 24 24" width="23" height="23" aria-hidden="true"><path d="${TABICON[id]}" fill="currentColor"/></svg><span>${n}</span>${id === "mix" && Mutes.solo.size && U.soloKey ? '<i class="so" aria-label="Solo is on">S</i>' : ""}`, U.top === id ? "on" : "", "", U.top === id ? 'aria-current="page"' : "")).join(""); },

	/* ---- the tracks: all that are in use, drums then synths, eight to a row, and Add ---- */
	trackKeys() {
		const l = Tracks.list, s = S(), key = ([i, t]) => { const d = models[i], on = i === U.mach && s.tr === t, n = d.unused(t) ? "Empty" : d.short(t), same = l.filter(([j, u]) => j === i && !d.unused(u) && d.short(u) === n); return btn("track", i + "." + t, `${ico(Mutes.muted(i, t) ? K.mute : d.icon(t), 20, 1.7, Mutes.muted(i, t) ? 16 : 24)}<span>${esc(n)}${same.length > 1 ? " " + (same.findIndex(x => x[1] === t) + 1) : ""}</span>`, `tk ${i ? "mm" : "md"}${on ? " sel" : ""}${Mutes.silent(i, t) ? " mute" : ""}${d.marks(t).trig.size ? " has" : ""}`, `${NAMES[i]} track ${t + 1}, ${Tracks.name(i, t)}${Mutes.muted(i, t) ? ", muted" : ""}`, `data-tk="${i}.${t}" data-hold="track" data-k="${i}.${t}" aria-pressed="${on}"`); };
		const add = l.length < 32 ? btn("sheet", "add", ico(K.plus, 20) + "<span>Add</span>", "tk plus", "Add a track", `data-k="add" aria-expanded="${U.sheet === "add"}"`) : "";
		if (l.length < 8) return `<div class="trk fix">${l.map(key).join("")}${add}</div>`;
		/* more than fit: one line that slides, drums, then synths behind a thin rule; Add stays at its end */
		const rows = [0, 1].map(i => l.filter(x => x[0] === i)).filter(x => x.length);
		return `<div class="trk one fix"><div class="hs" data-line="1" data-k="line" data-at="on" data-at1="${U.mach}.${s.tr}">${rows.map(r => r.map(key).join("")).join('<i class="ru" data-k="rule" aria-hidden="true"></i>')}</div>${add}</div>`;
	},
	/* ---- Pads: hit the drums, play the note grid, or bend two values with one finger ---- */
	padKeys() {
		const d = D(), s = S(), l = Tracks.of(0);
		return Array.from({ length: 16 }, (_, n) => { const t = l[n]; return t == null ? n === l.length ? btn("sheet", "add", ico(K.plus, 26, 1.6), "pad none add", "Add a track") : '<span class="pad none"></span>' : `<button type="button" class="pad${s.tr === t ? " sel" : ""}${Mutes.silent(0, t) ? " mute" : ""}" data-t="${t}" data-tk="0.${t}" aria-label="Play ${esc(d.title(t))}">${ico(d.icon(t), 30, 1.5, 24)}<span>${esc(Tracks.name(0, t))}</span></button>`; }).join("");
	},
	play() {
		const d = D(), s = S(), move = s.way === "move", dots = btn("sheet", "more", ico(K.more, 22, 2.6), "q", "More ways to play");
		const n = isFlat(s.root, s.scale) ? NOTE_FLAT : NOTE, back = btn("way", "pads", d.mm ? "Grid" : "Pads", "q");
		if (d.mm) return (move ? this.move() : this.gridHtml("home") + Layers.strip()) + this.mode((move ? back : btn("sheet", "scale", esc(n[s.root] + " " + s.scale), "q", "Key and scale")) + dots);
		return (move ? this.move() : `<div class="fill g4 g4x4 pads" data-g="pads">${this.padKeys()}</div>`) + this.mode((move ? back : btn("flag", "roll", s.roll ? "Roll " + RATES[s.rate][0] : "Roll", "q" + (s.roll ? " lit" : ""), "Roll: repeat while a pad is held", `aria-pressed="${s.roll}"`)) + dots);
	},
	/* the foot of the sequencer: what the page shows, and what belongs to it */
	mode(more) { const s = S(); return U.grip ? Grip.html() : `<div class="rw fix">${seg("view", [["steps", D().mm ? "Notes" : "Steps"], ["locks", "Locks"], ["pads", "Pads"]], s.view)}${more}</div>`; },

	/* ---- the note grid: every pad is in the scale; squares go up in fourths, hexagons put the octave straight above ---- */
	size: {},
	deg(d) { const s = S(), a = SCALES[s.scale], L = a.length; return 12 * (s.oct + 1) + s.root + 12 * Math.floor(d / L) + a[((d % L) + L) % L]; },
	notesOf(d) { const s = S(), all = SCALES[s.scale].length === 12; return (s.chord ? all ? [0, 4, 7] : SCALES[s.scale].length < 7 ? [0, 2, 3] : [0, 2, 4] : [0]).map(i => clamp(this.deg(d + i), 0, 127)); },
	gridHtml(kind) {
		const s = S(), a = SCALES[s.scale], L = a.length, z = this.size[kind] || { w: innerWidth - 32, h: kind === "home" ? innerHeight - 390 : kind === "land" ? innerHeight - 130 : innerHeight - 250 }, cells = [];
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
	/* ---- the sequencer: the tracks, then the steps (a synth: notes), the locks or the pads of the chosen one ---- */
	seq() {
		const d = D(), s = S(); if (s.hold >= d.len) s.hold = -1;
		if (s.view === "pads") return this.trackKeys() + this.play();
		return this.trackKeys() + (s.view === "locks" ? this.lanes() + this.locks() + this.mode(this.dots()) : d.mm ? this.notes() : this.steps() + (s.hold >= 0 && !U.grip ? this.tools() : this.mode(this.dots())));
	},
	/* the bars of a longer pattern, small, marked where the track has something */
	dots() {
		const s = S(), l = D().len, n = Math.ceil(l / 16), m = D().marks(s.tr).trig; if (s.bar >= n) s.bar = 0;
		return `<div class="dots" role="group" aria-label="Bars">${Array.from({ length: n }, (_, i) => btn("bar", i, `${i + 1}${[...m].some(x => x >> 4 === i) ? '<i class="has"></i>' : ""}`, s.bar === i ? "on" : "", `Steps ${i * 16 + 1} to ${Math.min(l, i * 16 + 16)}`, `data-hold="bar" aria-pressed="${s.bar === i}"`)).join("")}${l < 64 && l % 16 === 0 ? btn("barAdd", "", ico(K.plus, 16), "more", "Another bar, with what the last one has") : ""}</div>`;
	},
	/* a held step (drums) or the chosen note (synths): its marks, its values. Lit: all of them have it */
	tools() {
		const d = D(), s = S(), m = d.marks(s.tr), l = d.mm ? [s.note.s] : [s.hold, ...s.also], k = (v, n, on) => btn("tool", v, n, "q" + (on ? " lit" : ""), "", `aria-pressed="${on}"`);
		return `<div class="rw fix tl">${(d.mm ? [["slide", "Slide"], ["swing", "Swing"]] : [["accent", "Accent"], ["swing", "Swing"], ["slide", "Slide"]]).map(([v, n]) => k(v, n, l.every(x => m[v].has(x) && m.trig.has(x)))).join("")}${btn("dropNote", "", "Delete", "q", d.mm ? "Delete note" : "Delete the hits")}${l.length > 1 ? "" : btn("openStep", l[0], "Values", "q", "This step's values")}${btn("toolDone", "", "Done", "q ink")}</div>`;
	},
	steps() {
		const d = D(), s = S(), m = d.marks(s.tr), lk = d.locks(s.tr); if (s.bar >= Math.ceil(d.len / 16)) s.bar = 0;
		return `<div class="fill g4 g4x4">${Array.from({ length: 16 }, (_, j) => {
			const i = s.bar * 16 + j, on = m.trig.has(i), n = [...lk.values()].filter(x => x.has(i)).length, fl = on ? ["accent", "swing", "slide"].filter(k => m[k].has(i)) : [];
			return `<button type="button" class="stp${on ? " on" : ""}${i % 4 ? "" : " q4"}${s.hold === i || s.hold >= 0 && s.also.includes(i) ? " held" : ""}${i >= d.len ? " out" : ""}" data-g="step" data-s="${i}" aria-label="Step ${i + 1}${on ? ", on" : ", off"}${fl.map(k => ", " + k).join("")}${n ? `, ${n} locks` : ""}"><span class="fl">${fl.map(k => ico(K[k], 16, 2)).join("")}</span><span class="no">${i % 4 ? "" : i + 1}</span><span class="dt">${"<i></i>".repeat(Math.min(4, n))}</span></button>`;
		}).join("")}</div>`;
	},
	/* the eight values of a part. make(pid) -> its line */
	eight(t, sec, make) { const d = D(); return `<div class="fill lns val2">${d.places(t, sec).map((p, i) => p < 0 ? `<span data-k="e${i}"></span>` : make(p)).join("")}</div>`; },
	stepSec(s) { return D().secs.some(x => x[0] === s.sec) ? s.sec : D().secs[0][0]; },
	/* the steps of the bar on the screen, on the Sound page: a tap makes the pads below that step's locks */
	stepKeys() {
		const d = D(), s = S(), m = d.marks(s.tr), lk = [...d.locks(s.tr).values()];
		return `<div class="stk fix">${Array.from({ length: 16 }, (_, j) => { const i = s.bar * 16 + j; return btn("at", i, `${i + 1}${lk.some(x => x.has(i)) ? "<i></i>" : ""}`, (m.trig.has(i) ? "on" : "") + (s.at === i ? " sel" : "") + (i >= d.len ? " out" : ""), `Step ${i + 1}${m.trig.has(i) ? ", on" : ", off"}`, `data-s="${i}" aria-pressed="${s.at === i}"`); }).join("")}</div>`;
	},
	/* the chosen step's marks */
	stepBar() {
		const d = D(), s = S(), m = d.marks(s.tr), on = m.trig.has(s.at), kinds = d.mm ? [["trig", "Trig"], ["off", "Note off"], ["swing", "Swing"], ["slide", "Slide"]] : [["trig", "Trig"], ["accent", "Accent"], ["swing", "Swing"], ["slide", "Slide"]];
		return `<div class="rw fix tl">${kinds.map(([k, n]) => { const o = m[k].has(s.at) && (k === "trig" || k === "off" || on); return btn("mark", k, n, "q" + (o ? " lit" : ""), n, `aria-pressed="${o}"`); }).join("")}</div>`;
	},
	/* ---- Locks ---- */
	laneNow() { const d = D(), s = S(), l = d.locks(s.tr), all = d.all(s.tr); if (s.lane < 0 || !all.includes(s.lane)) s.lane = [...l.keys()].find(p => all.includes(p)) ?? (d.mm ? 16 : all.includes(0) ? 0 : 12); return s.lane; },
	/* which value the grid below changes, with the usual ones to tap; a dot: this track has locks of it. Then what a step does */
	lanes() {
		const d = D(), s = S(), t = s.tr, p = this.laneNow(), all = d.all(t), l = d.locks(t), has = x => l.has(x) && l.get(x).size, main = (d.mm ? [16, 17, 10, 13, 28, 0] : /^R[OA]M-/.test(d.machine(t)) ? [0, 4, 5, 12, 13, 17, 6] : [0, 1, 12, 13, 17, 19, 20]).filter(x => all.includes(x));
		const ids = [...main, ...all.filter(x => !main.includes(x) && (has(x) || x === p))], n = words(d.full(t, p)), hits = d.mm || [...d.marks(t).trig].some(x => x >> 4 === s.bar);
		return `<div class="lan fix"><div class="rw"><div class="hs row fill" data-at="on" data-at1="${t}.${p}" data-k="lan">${ids.map(x => btn("laneTo", x, esc(words(d.full(t, x))) + (has(x) ? "<i></i>" : ""), "chip" + (x === p ? " on" : ""), `${d.full(t, x)}${has(x) ? ", has locks" : ""}`, `data-k="${x}" aria-pressed="${x === p}"`)).join("")}</div>${btn("page", "pick", "All", "q", "All values, and shapes to draw")}</div><p>${hits ? `Drag a step to give it its own <b>${esc(n)}</b>` : "No hits here yet. Add some in Steps first"}</p></div>`;
	},
	locks() {
		const d = D(), s = S(), p = this.laneNow(), m = d.marks(s.tr), lane = d.locks(s.tr).get(p) || new Map(); if (s.bar >= Math.ceil(d.len / 16)) s.bar = 0;
		return `<div class="fill g4 g4x4 lks">${Array.from({ length: 16 }, (_, j) => { const i = s.bar * 16 + j, on = lane.has(i), ok = i < d.len && (d.mm || m.trig.has(i)); return pad(`k.${s.tr}.${p}.${i}`, { n: j % 4 ? "" : String(i + 1), grey: !on, cls: (ok ? "" : "no") + (i >= d.len ? " out" : "") + (m.trig.has(i) ? " tg" : ""), s: i, tap: "lock" }); }).join("")}</div>`;
	},
	/* what to lock: what is locked already, a shape for the chosen value, then every value */
	pick() {
		const d = D(), s = S(), l = d.locks(s.tr);
		const p = this.laneNow(), ids = [...l.keys()].filter(x => d.all(s.tr).includes(x)), shapes = [["up", "Ramp up", "M20 80 180 20"], ["down", "Ramp down", "M20 20 180 80"], ["hill", "Hill", "M20 80 100 20 180 80"], ["rnd", "Random", "M20 60H50V25H80V75H110V40H140V65H180"]];
		return `<div class="fill scroll pick" data-k="pick" style="padding-bottom:10px">${ids.length ? `<h2>Locked already</h2><div class="g4 lkd">${ids.map(x => btn("lane", x, esc(words(d.full(s.tr, x))), "op" + (x === p ? " on" : ""), d.full(s.tr, x) + " locks")).join("")}</div>` : ""}<h2>Draw ${esc(words(d.full(s.tr, p)))}</h2><div class="keys shp">${shapes.map(([v, n, c]) => btn("shape", v, `<span style="width:44px;height:22px">${line(c, 2)}</span>`, "op", n)).join("")}${btn("shape", "clear", ico(K.bin), "op", "Clear these locks")}</div>${d.secs.map(([sec, n]) => `<section style="margin-bottom:10px"><h2>${n}</h2>${d.groups(s.tr, sec).map(g => `<div class="pg"><span><span class="pc" style="display:block">${line(graph(g.ed, g.k.map(p => d.val(s.tr, p)), g.k.map(p => d.name(s.tr, p)), 40).d, 2.4)}</span><span style="font:500 14px/16px var(--sans)">${esc(g.t)}</span></span><div class="pk">${g.k.map(p => btn("pickLane", p, esc(d.name(s.tr, p)) + (l.has(p) ? "<i></i>" : ""), "", "Lock " + d.name(s.tr, p))).join("")}</div></div>`).join("")}</section>`).join("")}</div>`;
	},
	/* ---- Sound ---- */
	curve(title, ed, ids, right = "") {
		const v = ids.map(value), g = graph(ed, v.map(x => x.get()), v.map(x => x.name.split(" ").pop()));
		this.curveNow = { ids, ed, pts: g.pts };
		return `<div class="curve t" data-g="curve" role="img" aria-label="${esc(title)}, drag to shape">${line(g.d, 3)}<span class="nm">${esc(title)}</span><span class="pts">${g.pts.map(p => `<span class="pt" style="left:${p.x.toFixed(1)}%;top:${p.y.toFixed(1)}%"></span>`).join("")}</span>${right}</div>`;
	},
	sound() {
		const d = D(), s = S(), secs = [...d.secs, ["lfo", "LFO"]], two = d.mm && Layers.there(); if (s.at >= d.len) s.at = -1;
		if (!secs.some(x => x[0] === s.sec)) s.sec = secs[0][0];
		const tabs = U.grip ? Grip.html() : seg("sec", s.at >= 0 ? d.secs : secs, s.at >= 0 ? this.stepSec(s) : s.sec), used = d.mm && !Extras.on && ((d.M.capabilities || {}).values || {}).extrasUsed, head = this.trackKeys() + (used && s.at < 0 ? btn("extras", "", `<span>Extra effects off: ${esc(used)}</span><b>Turn on</b>`, "op opw fix exoff", `Extra effects are off. In use here: ${used}. Turn them on`) : "");
		if (s.at >= 0) { const on = d.mm || d.marks(s.tr).trig.has(s.at), sec = this.stepSec(s); return `${head}${this.stepBar()}${this.stepKeys()}${this.eight(s.tr, sec, p => ln(`k.${s.tr}.${p}.${s.at}`, { n: words(d.full(s.tr, p)), grey: d.lockAt(s.tr, p, s.at) == null, cls: on ? "" : "no" }))}${tabs}`; }
		/* a synth's two sounds (phoneLayers.js): A + B with what goes over both, or one of them; nothing changes its place */
		const side = Layers.side, t = d.mm ? Layers.t : s.tr;
		graph.mm = d.mm; graph.waves = d.d.catalogue.waves; graph.machine = d.machine(t); graph.note = d.mm ? d.notes(s.tr).map(x => x.n)[0] : undefined;
		if (two && !side) return head + Layers.tabs() + Layers.strip() + Layers.both() + (Grip.html() || seg("over", [[0, "Colour"], [1, "Movement"]], s.over));
		if (s.sec === "lfo") return head + (two ? Layers.tabs() : "") + this.lfo() + tabs;
		const gs = d.groups(t, s.sec), g = gs.find(x => x.k.includes(s.sel)) || gs[0];
		return `${head}${two ? Layers.tabs() : ""}${["syn", "amp", "flt"].includes(s.sec) ? g ? this.curve(g.t, g.ed, g.k.map(p => `p.${t}.${p}`)) : '<div class="curve"></div>' : ""}${this.eight(t, s.sec, p => ln(`p.${t}.${p}`, { sel: p === s.sel }))}${tabs}`;
	},
	lfo() {
		const d = D(), s = S(), t = Layers.t;
		if (d.mm) {
			const b = 32 + s.lfo * 8, L = d.d.catalogue.lfo, w = d.ix(d.val(t, b + 3), L.waves.length), wn = L.waves[w], base = { TRI: "tri", SAW: "saw", SQR: "sqr", EXP: "exp", RMP: "rmp", RND: "rnd" }, f0 = WAVES[base[wn] || base[wn.replace(/^I/, "")]] || WAVES.tri, inv = !base[wn], f = inv ? u => 1 - f0(u) : f0;
			const now = LFO_MM.indexOf(base[wn] || base[wn.slice(1)]), pg = d.ix(d.val(t, b), L.pages.length), ds = d.dests(t, 4 + s.lfo);
			return `<div class="curve">${line(waveLine(f, 1 + d.val(t, b + 5) / 20, Math.max(.12, d.val(t, b + 7) / 127)), 3)}<span class="nm">${wn}</span><div class="dots lfn">${[0, 1, 2].map(i => btn("lfoN", i, i + 1, s.lfo === i ? "on" : "", "LFO " + (i + 1), `aria-pressed="${s.lfo === i}"`)).join("")}</div></div>
<div class="keys fix">${LFO_MM.map((n, i) => btn("lfoWave", i, `<span style="width:34px;height:22px">${line(waveLine(i === now && inv ? u => 1 - WAVES[n](u) : WAVES[n], n === "rnd" ? 1 : 1.5, 1, 30), 2)}</span>`, "key" + (i === now ? " on" : ""), ["Triangle", "Saw", "Square", "Exponential", "Ramp", "Random"][i] + (i === now ? ", tap to turn it over" : ""), 'style="height:44px"')).join("")}</div>
<div class="fill lns val2 half">${[4, 5, 6, 7].map(i => ln(`p.${t}.${b + i}`, { n: ["Range", "Speed", "Interlace", "Depth"][i - 4] })).join("")}</div><div class="keys fix">${btn("sheet", "lfoTarget", `${esc(L.pages[pg])} <b style="font:600 16px var(--mono)">${esc(ds[d.ix(d.val(t, b + 1), ds.length)])}</b>`, "op opw", "What the LFO moves")}</div>${seg("lfoTrig", L.trigs.map((n, i) => [i, n[0] + n.slice(1).toLowerCase()]), d.ix(d.val(t, b + 2), L.trigs.length), "sm")}`;
		}
		const k = d.K.tracks[t].lfo, mix = d.val(t, 23) / 127, W = i => WAVES[LFO_MD[i] || "sin"] || WAVES.tri, f = u => W(k.shape1)(u) * (1 - mix) + (1 - W(k.shape2)(u)) * mix;
		const row = (field, cur) => `<div class="keys fix">${LFO_MD.map((n, i) => btn("lfoShape", `${field}${i}`, `<span style="width:34px;height:20px">${line(waveLine(WAVES[n], n === "rnd" ? 1 : 1.5, 1, 30), 2)}</span>`, "key" + (cur === i ? " on" : ""), `Shape ${field}: ${["Triangle", "Saw", "Square", "Linear decay", "Exponential decay", "Random"][i]}`, `style="height:38px" aria-pressed="${cur === i}"`)).join("")}</div>`;
		return `<div class="curve">${line(waveLine(f, 1 + d.val(t, 21) / 18, Math.max(.12, d.val(t, 22) / 127)), 3)}<span class="nm">LFO</span></div>${row(1, k.shape1)}${row(2, k.shape2)}<div class="fill lns val2 half">${[[21, "Speed"], [22, "Depth"], [23, "Shape mix"]].map(([p, n]) => ln(`p.${t}.${p}`, { n })).join("")}</div><div class="keys fix">${btn("sheet", "lfoTarget", `${esc(d.title(k.track))} <b style="font:600 16px var(--mono)">${esc(d.name(k.track, k.param) || "–")}</b>`, "op opw", "What the LFO moves")}</div>${seg("lfoTrig", [[0, "Free"], [1, "Trig"], [2, "Hold"]], k.update, "sm")}`;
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
	TOP: 96, LOW: 24, KEYS: 40,
	/* a bar is as wide as the phone */
	get SW() { return clamp(Math.floor((innerWidth - 32 - this.KEYS) / 16), 20, 30); },
	notes() {
		const d = D(), s = S(), t = s.tr, SW = this.SW, KW = this.KEYS, RH = 28, L = d.len, sc = SCALES[s.scale], rows = this.TOP - this.LOW + 1, H = rows * RH, list = d.notes(t);
		let keys = "", bg = "";
		for (let i = 0; i < rows; i++) { const n = this.TOP - i, k = (n - s.root + 120) % 12, out = !sc.includes(k); keys += `<i class="${k === 0 ? "ro" : out ? "ou" : ""}">${noteName(n)}</i>`; if (out) bg += `M0 ${i * RH}h${L * SW}v${RH}h-${L * SW}z`; }
		let grid = ""; for (let i = 0; i <= L; i++) grid += `<path d="M${i * SW} 0V${H}" class="${i % 16 === 0 ? "l16" : i % 4 === 0 ? "l4" : "l1"}"/>`;
		const show = s.drag ? list.map(q => q.s === s.drag.from.s ? { ...q, s: s.drag.to.s, len: s.drag.to.len, n: q.i === s.drag.from.i ? s.drag.to.n : q.n } : q) : list, cur = s.note && list.findIndex(q => q.s === s.note.s && q.i === s.note.i), sel = cur >= 0 ? show[cur] : null;
		const roll = `<div class="roll fill" data-roll="1" data-k="roll"><div style="position:relative;width:${KW + L * SW}px;height:${H}px"><div class="rn" aria-hidden="true">${Array.from({ length: Math.ceil(L / 4) }, (_, i) => `<i style="left:${KW + i * 4 * SW}px">${i * 4 + 1}</i>`).join("")}</div><div class="kn">${keys}</div><div class="t" data-a="addNote" style="position:absolute;left:${KW}px;top:0;width:${L * SW}px;height:${H}px"><svg width="${L * SW}" height="${H}" aria-hidden="true"><path d="${bg}" class="ou"/>${grid}</svg></div><div class="ph" style="display:none"></div>${show.map((q, i) => `<button type="button" class="nt${sel === q ? " sel" : ""}" data-g="note" data-i="${i}" data-k="${q.i}.${i}" aria-label="${noteName(q.n)} at step ${q.s + 1}, length ${q.len}" style="left:${KW + q.s * SW + 1}px;top:${(this.TOP - q.n) * RH + 1}px;width:${Math.min(q.len, L - q.s) * SW - 2}px;height:26px">${noteName(q.n)}</button>`).join("")}</div></div>`;
		const foot = sel && !U.grip ? this.tools() : this.mode(this.dots());
		return roll + foot;
	},
	/* ---- Mix: every track that is in use ---- */
	mix() { const mutes = U.mix === "mutes"; return (mutes ? Mutes.html() : this.levels()) + `<div class="rw fix">${seg("mixTab", [["levels", "Levels"], ["mutes", "Mutes"]], U.mix)}${mutes ? Mutes.keys() : btn("page", "chan", "Channel", "q") + btn("page", "master", "Master", "q")}</div>`; },
	levels() {
		const l = Tracks.list, n = l.length;
		return `<div class="fill lns lev${n > 8 ? " two" : ""}${n > 16 ? " many" : ""}">${l.map(([i, t]) => { const d = models[i], off = Mutes.silent(i, t); return ln(`${i}:l.${t}`, { sel: i === U.mach && t === S().tr, cls: (i ? "mm" : "md") + (off ? " off" : ""), tap: "level", attr: `data-tk="${i}.${t}"`, mt: `${i}.${t}`, n: Tracks.name(i, t), tag: ico(off ? K.mute : d.icon(t), 18, 1.7, off ? 16 : 24) }); }).join("")}</div>`;
	},
	chan() {
		const d = D(), s = S(), t = s.tr, /* one name and one order for these values in every version */ list = d.mm ? [[13, "Sound volume"], [14, "Pan"], [12, "Drive"], [28, "Delay"], ...(Layers.there() ? [["b62", "Reverb"], ["b61", "Chorus"]] : []), ...(Layers.on(t) ? [["b57", "Blend"]] : [])] : [[17, "Sound volume"], [18, "Pan"], [16, "Drive"], [19, "Delay"], [20, "Reverb"]], mute = Mutes.muted(U.mach, t);
		return `${this.trackKeys()}<div class="fill lns val2">${ln(`l.${t}`, { n: "Track level" })}${list.filter(([p]) => p[0] === "b" || d.name(t, p)).map(([p, n]) => ln(p[0] === "b" ? `p.${16 + t}.${p.slice(1)}` : `p.${t}.${p}`, { n })).join("")}</div><div class="rw r fix">${btn("mute", "", ico(K.mute, 18) + (mute ? "Muted" : "Mute"), "q" + (mute ? " lit" : ""), "", `aria-pressed="${mute}"`)}</div>`;
	},
	/* the drums' four effects, where each synth goes, and one kind heard alone */
	master() {
		const s = S(), K0 = models[0].K, d = models[1], fx = U.ms[0].fx, f = MASTER[fx], only = U.quiet[0] ? 1 : U.quiet[1] ? 0 : 2;
		const outs = () => `<div class="list fill scroll" data-k="outs">${Tracks.of(1).map(t => `<div class="li">${ico(d.icon(t), 22, 1.6, 24)}<span class="fill nm">${esc(d.title(t))}${d.K.tracks[t].outputs & 1 ? "" : `<span class="warnt">Not heard on the phone</span>`}</span>${[["AB", 1], ["CD", 2], ["EF", 4]].map(([n, bit]) => { const on = !!(d.K.tracks[t].outputs & bit); return btn("route", t + "." + bit, n, "op" + (on ? " on" : ""), `${d.title(t)} to ${n}`, `aria-pressed="${on}"`); }).join("")}</div>`).join("") || "<p>No synths yet.</p>"}<p>AB is what you hear. CD and EF are the synths' other outputs, which FX machines can take as their input.</p></div>`;
		const body = fx > 3 ? d.ready ? outs() : "" : K0 ? `${this.curve(f[2], f[3], f[4].map((_, i) => `0:x.${fx}.${i}`))}<div class="fill lns val2 md">${f[4].map((n, i) => ln(`0:x.${fx}.${i}`, { n: words(ValueNames.of(false, ["CTR-RE", "CTR-GB", "CTR-EQ", "CTR-DX"][fx], n, i) || n) })).join("")}</div>` : "";
		return `${seg("fx", [...MASTER.map((x, i) => [i, x[1]]), [4, "Synths"]], fx)}${body}<div class="rw fix">${seg("quiet", [[2, "Hear all"], [0, "Drums only"], [1, "Synths only"]], only)}</div>`;
	},
	/* ---- Song ---- */
	bank() { const s = S(); return s.bank < 0 ? D().pat >> 4 : s.bank; },
	/* the song in small: all of a short one, of a longer one the row that plays with the next two, and the number of rows */
	song() {
		const chain = S().chain, runs = !chain && Sync.chained, rows = U.song === "rows";
		return `${rows ? Song.html() : this.patKeys()}${Grip.html() || `<div class="rw fix">${seg("songTab", [["rows", "Song"], ["pats", "Patterns"]], U.song)}${rows ? "" : btn("newBeat", "", ico(K.plus, 18) + "New", "q", "New beat in the next empty pattern") + btn("chain", "", chain ? "Play chain" : "Chain", "q" + (chain || runs ? " lit" : ""), chain ? "Play the chain" : runs ? "The chain is on: end it" : "Chain patterns")}</div>`}`;
	},
	/* ---- Sampler ---- */
	sampler() {
		const d = D(), s = S(), rom = d.d.samples ? d.d.samples.rom : [], name = i => "ROM-" + String(i + 1).padStart(2, "0"), ram = d.machine(12).startsWith("RAM-R");
		return `<div class="row fix" style="gap:8px">${btn("mic", "free", `<i class="recd"></i>Record a sample`, "op fill")}</div><div class="row fix" style="gap:8px">${btn("resample", "", ico(K.smp) + (ram ? "The recorder is on two tracks" : "Record the mix into a RAM machine"), "op fill", "", ram ? "disabled" : "")}</div><div class="fill scroll list" data-k="rom">${rom.map((x, i) => `<div class="li"><span class="num c">${i + 1}</span>${btn("audition", i, `${esc(x.empty ? "Empty" : x.name || name(i))}<span>${x.empty ? "" : (x.length / Math.max(1, x.rate)).toFixed(2) + " s"}</span>`, "main", "Play sample " + (i + 1), 'style="font-size:17px"')}${btn("slot", i, ico(K.edit), "b c", "Load, copy, rename or erase slot " + (i + 1))}${btn("useSample", i, ico(K.trig), "b c", `Put it on ${esc(d.title(s.tr))}`)}</div>`).join("") || '<p style="color:var(--dm)">No samples yet.</p>'}</div>`;
	},
	/* ---- sideways ---- */
	wide() {
		const d = D(), s = S(), top = `${this.lookKey("ib c")}${btn("undo", "", ico(K.undo), "ib c", "Undo")}`;
		if (d.mm && !U.lines) return `<div class="top2">${btn("lines", "", "All tracks", "q")}${top}</div><div class="fill row" style="align-items:stretch;gap:10px"><div style="width:min(34%,280px);display:flex;flex-direction:column;gap:6px"><div class="xy fill" data-g="xy" data-stick="1"><svg class="g" viewBox="0 0 200 100" preserveAspectRatio="none" aria-hidden="true"><path d="M100 0V100M0 50H200" stroke="currentColor" stroke-opacity=".25" stroke-width="1"/></svg><span class="dot" style="left:${50 + Stick.x * 42}%;top:${50 - Stick.y * 42}%"></span></div>${Layers.strip()}</div><div class="fill" style="display:flex;flex-direction:column;gap:6px;min-width:0">${this.gridHtml("land")}</div></div>`;
		const len = Math.max(...models.map(x => x.ready ? x.len : 0)), b = Math.min(s.bar, Math.ceil(len / 16) - 1) * 16;
		return `<div class="top2">${len > 16 ? `<div class="dots">${Array.from({ length: Math.ceil(len / 16) }, (_, i) => btn("bar", i, i + 1, b === i * 16 ? "on" : "", `Steps ${i * 16 + 1} to ${i * 16 + 16}`)).join("")}</div>` : ""}${d.mm ? btn("lines", "", "Play it", "q", "The note grid and the joystick") : ""}${top}</div><div class="fill scroll" data-k="wide">${Tracks.list.map(([i, t]) => { const x = models[i], m = x.marks(t), on = i === U.mach && s.tr === t; return `<div class="wide ${i ? "mm" : "md"}">${btn("track", `${i}.${t}`, esc(x.title(t)), "nm" + (on ? " on" : "") + (Mutes.silent(i, t) ? " mute" : ""))}<div class="cs">${Array.from({ length: 16 }, (_, j) => { const n = b + j, y = m.trig.has(n); return btn("cell", `${i}.${t}.${n}`, "", (y ? "on" : j % 4 === 0 ? "q4" : "") + (n >= x.len ? " out" : ""), `${x.title(t)} step ${n + 1}`, `data-g="cell" data-s="${n}" aria-pressed="${y}"`); }).join("")}</div>${btn("muteT", `${i}.${t}`, "M", "mu" + (x.muted(t) ? " on" : ""), "Mute " + x.title(t), `aria-pressed="${x.muted(t)}"`)}</div>`; }).join("")}</div>`;
	},
	/* ---- what lies over a page ---- */
	over() {
		/* Keep has its own place, so that a drawer stays still when it comes or goes */
		return `<div>${Keep.on && !recording() ? btn("keep", "", ico(K.keep, 18) + "Keep", "keep", "Keep what you just played") : ""}</div>` + (U.menu ? `<div class="dim high t" data-a="menu" style="background:rgba(0,0,0,.2)"></div>${this.menu()}` : "") + (U.sheet === "beat" || U.sheet === "machine" || U.sheet === "add" ? `<div class="dim over t" data-a="close"></div>${this.sheet()}` : U.sheet ? `<div class="dim high t${U.sheet === "pattern" ? " over" : ""}" data-a="close"></div>${this.sheet()}` : "");
	},
	menu() {
		const d = D(), it = (a, v, ic, n, x = "", more = "", cls = "") => btn(a, v, ico(ic) + `<span>${n}</span>${x ? `<em>${esc(x)}</em>` : ""}`, cls, "", more), song = U.top === "song" && !U.page, p = patName(d.chosen), t = d.ready ? d.title(S().tr) : "";
		return `<div class="menu scroll" role="menu">${song ? `<h3>Pattern ${p}</h3>` + it("copyPat", "", K.copy, "Copy") + it("pastePat", "", K.paste, "Paste") + it("edit", "pattern", K.edit, "Edit pattern") + it("clearPat", "", K.bin, "Clear", "", "", "bad") + "<h3>Song</h3>" + (U.song === "rows" ? it("songLoop", "", K.loop, "Start again at the end", Song.loops ? "On" : "", `aria-pressed="${Song.loops}"`) : "") + it("sheet", "songs", K.song, "Songs", String(d.songSlot + 1))
			: `<h3>${esc(t)}</h3>` + it("copyTrack", "", K.copy, "Copy") + it("pasteTrack", "", K.paste, "Paste") + it("edit", "steps", K.trig, "Edit steps") + it("edit", "track", K.h, "Edit track") + it("edit", "sound", K.edit, "Edit sound") + (d.mm ? it("edit", "arp", K.arp, "Arpeggiator") : "") + (d.mm && Layers.there() ? it("overRoll", "", K.dice, "Dice, A + B values only") + (Layers.on() ? it("secondOff", "", K.mute, "Sound B off") : "") : "") + it("dropTrack", "", K.minus, "Remove track") + it("clearTrack", "", K.bin, "Clear track", "", "", "bad")}<h3>Everything</h3>${it("redo", "", K.redo, "Redo", "", Past.undone.length || Order.gone.length || models.some(x => x.canRedo) ? "" : "disabled")}${it("sheet", "files", K.save, "Files")}${it("page", "sampler", K.smp, "Sampler")}${it("sheet", "global", K.gear, "Settings")}${Home.can ? it("sheet", "home", K.plus, "Add to Home Screen") : ""}</div>`;
	},
	/* the drawer over the display: patterns and kits to tap, one after the other; it stays until it is closed */
	patKeys(row) {	/* row: the pattern that a song's row has, to choose another one */
		const d = D(), s = S(), pick = row != null, b = pick ? U.gridBank : this.bank(), chain = pick ? null : s.chain || d.chains;
		return `<div class="bnk fix">${[..."ABCDEFGH"].map((n, i) => btn(pick ? "gridBank" : "bank", i, n, b === i ? "on" : "", "Bank " + n, `aria-pressed="${b === i}"`)).join("")}</div><div class="fill g4 g4x4" data-bank="1">${Array.from({ length: 16 }, (_, i) => {
			const p = b * 16 + i, h = Array(8).fill(0), on = p === (pick ? row : d.now), nx = !pick && !on && (d.queued === p || d.chosen === p), of = models.find(m => m.ready && m.d.patterns[p] && !m.empty(p)), kit = of ? of.kitLabel(of.kitOf(p)) : "";
			for (const m of models) { const x = m.pattern(p); if (x) for (const t of x.tracks) for (const q of (m.mm ? t.trig : t.trigs)) if (q < x.length) h[Math.floor(q / x.length * 8)]++; }
			const top = Math.max(6, ...h), or = chain ? chain.map((c, j) => c === p ? j + 1 : 0).filter(Boolean).join(" ") : "";
			return btn(pick ? "rowTo" : "pat", p, `${patName(p)}${kit ? `<small>${esc(kit)}</small>` : ""}<span class="bars">${h.map(v => `<i style="height:${v ? 15 + v / top * 85 : 6}%"></i>`).join("")}</span>${or ? `<span class="or">${or}</span>` : ""}`, "pt16" + (on ? " on" : nx ? " next" : "") + (of ? "" : " none"), `Pattern ${patName(p)}${on ? ", playing" : nx ? ", next" : ""}`, U.top === "song" && !U.sheet ? 'data-hold="pattern"' : "");
		}).join("")}</div>`;
	},
	drawer() {
		const d = D(), s = S(), n = d.mm ? 128 : 64, k0 = s.kits < 0 ? d.kit >> 4 : s.kits;
		const tabs = seg("drawer", [["pats", "Patterns"], ["kits", "Kits"], ["time", "Tempo"]], U.drawer);
		const body = U.drawer === "pats" ? this.patKeys() + `<div class="keys fix pk4">${btn("newBeat", "", ico(K.plus, 18) + "New beat", "op")}${btn("copyBeat", "", ico(K.twice, 18) + "Duplicate", "op", "Duplicate the beat, with its sounds")}${btn("copyPat", "", ico(K.copy, 18), "op", "Copy the pattern")}${btn("pastePat", "", ico(K.paste, 18), "op", "Paste the pattern")}${btn("edit", "pattern", ico(K.edit, 18), "op", "Edit the pattern")}</div>`
			: U.drawer === "kits" ? `<div class="rw fix">${seg("kitsOf", [[0, "Drum kits"], [1, "Synth kits"]], U.mach)}</div><div class="bnk fix">${Array.from({ length: n / 16 }, (_, i) => btn("kits", i, i * 16 + 1, k0 === i ? "on" : "", `Kits ${i * 16 + 1} to ${i * 16 + 16}`, `aria-pressed="${k0 === i}"`)).join("")}</div><div class="fill g4 g4x4">${Array.from({ length: 16 }, (_, i) => { const k = k0 * 16 + i, on = k === d.kit, name = d.kitLabel(k); return btn("kitTo", k, `${String(k + 1).padStart(2, "0")}${on ? unsaved(d) : ""}<b>${esc(name || "Empty")}</b>`, "pt16 kt" + (on ? " on" : "") + (name || on ? "" : " none"), `Kit ${k + 1} ${name}`); }).join("")}</div><div class="keys fix ka">${[["saveKit", K.save, "Save"], ["saveAs", K.plus, U.saveAs ? "Tap" : "Save as"], ["kitName", K.pen, "Name"], ["kitCopy", K.copy, "Copy"], ["kitPaste", K.paste, "Paste"], ["kitClear", K.bin, "Clear"], ["kitBack", K.undo, "Reload"]].map(([a, ic, n]) => btn(a, "", ico(ic, 18) + n + (a === "saveKit" ? unsaved(d) : ""), "key" + (a === "saveAs" && U.saveAs ? " on" : ""))).join("")}</div>`
			: `<div class="fix lns tmp">${ln("t", { n: "Tempo", v: `${Math.round(d.bpm * 10) / 10} BPM` })}</div>${Time.keys()}<div class="fill scroll lns two tm2">${models.map((x, i) => !x.ready ? "" : `<div class="lns ${i ? "mm" : "md"}"><h3>${i ? "Synths" : "Drums"}</h3>${ln(i + ":n", { n: "Steps", v: String(x.len) })}${ln(i + ":w", { n: "Swing" })}${i ? ln("1:z.allNotes", { n: "Transpose" }) : ln("0:z.accent", { n: "Accent" })}${btn("speed", i, `Speed <b>${esc(x.P.tempoMultiplier || x.P.multiplier)}</b>`, "op", `Speed of the ${KINDS[i]}`)}</div>`).join("")}</div>`;
		return `<div class="sheet drw" role="dialog" aria-label="Patterns and kits" data-k="pattern"><div class="row fix" style="gap:8px"><div class="fill">${tabs}</div>${btn("close", "", ico(K.drop, 22, 2), "x c", "Close")}</div>${body}</div>`;
	},
	sheet() {
		if (U.sheet === "pattern") return this.drawer();
		if (U.sheet === "beat") return this.beat();
		if (U.sheet === "machine") return Sounds.html();
		if (U.sheet === "add") return `<div class="sheet drw bt" role="dialog" aria-label="Add a track" data-k="add"><header><h2>Add a track</h2>${btn("close", "", ico(K.ok, 24, 2), "x c", "Done")}</header><div class="fill scroll">${Tracks.html()}</div></div>`;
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
			h = (lfo ? `<div class="hs row" style="gap:6px">${Array.from({ length: 16 }, (_, i) => btn("lfoTrack", i, esc(d.title(i)), "chip" + (i === tt ? " on" : ""))).join("")}</div>` : "") + `<div class="scroll pick" style="max-height:52vh">${d.secs.map(([sec, n]) => `<h2 style="margin-top:8px">${n}</h2>${d.groups(tt, sec).map(g => `<div class="pg"><span style="font:500 15px/18px var(--sans);padding-top:14px">${esc(g.t)}</span><div class="pk">${g.k.map(p => btn(lfo ? "lfoParam" : "axis", p, esc(d.name(tt, p)), p === cur ? "on" : "", "", p === cur ? 'style="background:var(--sel);color:var(--si)"' : "")).join("")}</div></div>`).join("")}`).join("")}</div>`;
		} else if (U.sheet === "lfoTarget") {
			const b = 32 + s.lfo * 8, L = d.d.catalogue.lfo, pg = d.ix(d.val(t, b), L.pages.length), ds = d.dests(t, 4 + s.lfo); title = `LFO ${s.lfo + 1} moves`;
			h = `<h3>Page</h3><div class="g4">${L.pages.slice(0, 8).map((n, i) => btn("lfoPage", i, n, "op" + (i === pg ? " on" : ""))).join("")}</div><h3>Value</h3><div class="g4">${ds.map((n, i) => btn("lfoDest", i, esc(n), "op" + (i === d.ix(d.val(t, b + 1), ds.length) ? " on" : ""), "", /^—/.test(n) ? "disabled style='opacity:.3'" : "")).join("")}</div>`;
		} else if (U.sheet === "rowpat") {
			title = `Row ${s.row + 1}`; h = `<div class="rowpat">${this.patKeys(this.rowPattern())}</div>`;
		} else if (Tools.sheets[U.sheet]) {
			[title, h] = Tools.sheets[U.sheet]();
		} else if (U.sheet === "global") {
			title = "Settings"; const home = Home.can ? btn("sheet", "home", ico(K.plus, 18) + "Add to Home Screen", "op") : "", g = Math.round(mc().kept.gain || 0), site = /^https?:/.test(location.protocol) && /\/play\//.test(location.pathname);
			h = `${home}<div class="keys">${[-3, 3].map(n => btn("gain", n, n > 0 ? "Louder" : "Quieter", "op")).join("")}<span class="op" style="font-family:var(--mono)">${g > 0 ? "+" : ""}${g} dB</span></div>${models[1].d.global ? `<div class="lns mm">${ln("1:z.tune", { n: "Master tune of the synths" })}</div>` : ""}${btn("extended", "", `<span>Drums: a kit for each pattern</span><span class="sw"></span>`, "op opw" + (models[0].d.global && models[0].d.global.extendedMode ? " on" : ""), "", `aria-pressed="${!!(models[0].d.global && models[0].d.global.extendedMode)}"`)}${btn("extras", "", `<span>Extra effects</span><span class="sw"></span>`, "op opw" + (Extras.on ? " on" : ""), "", `aria-pressed="${Extras.on}"`)}<p>What the originals do not have: on the synths a second sound, drive, chorus, reverb, noise, chords and tracks 7 to 16. Off, your kits keep them.</p><div class="keys">${[0, 1].map(i => btn("factory", i, U.sure === i + 1 ? "Tap again to replace" : `Reset the ${KINDS[i]}`, "op" + (U.sure === i + 1 ? " danger" : ""), `Bring back the first content of the ${KINDS[i]}`)).join("")}</div>${Sound.delay ? `<p>Sound comes about ${Sound.delay} ms after a tap here.${Sound.delay > 80 ? " Wireless headphones and speakers cause most of that: use the phone's speaker or a cable to play." : ""}</p>` : ""}<p>mdmm ${esc(window.MDMM_WEB.edition || window.MDMM_WEB.version)}, on its own sound engine.${site ? ' <a href="/" style="color:inherit">mdmm.dev</a>' : ""}</p>`;
		}
		return `<div class="sheet" role="dialog" aria-modal="true" aria-label="${esc(title)}" data-k="${U.sheet}"><header><h2>${esc(title)}</h2>${Lcd.text && U.sheet !== "ask" ? `<em class="msg" role="status">${esc(Lcd.text)}</em>` : ""}${U.sheet === "ask" ? "" : btn("close", "", ico(K.ok, 24, 2), "x c", "Done")}</header>${h}</div>`;
	},
	/* after a page is on the screen: sizes, and where the roll stands */
	/* the roll stands where it was left; another track or pattern without a note in view: at its notes, all of them or where most are */
	roll(el) {
		const s = S(), d = D(), n = d.notes(s.tr), key = `${s.tr}.${d.pat}`, SW = this.SW, RH = 28, w = el.clientWidth - this.KEYS, h = el.clientHeight;
		if (el._at === key || !h) return;
		const again = el._at == null && s.roll0, at0 = again ? s.roll0 : [el.scrollLeft, el.scrollTop];
		const seen = q => { const x = q.s * SW, y = (this.TOP - q.n) * RH; return x >= at0[0] - SW && x < at0[0] + w && y >= at0[1] - RH / 2 && y < at0[1] + h - RH / 2; };
		if (again && s.roll0[2] === key || (again || el._at != null) && (!n.length || n.some(seen))) { el.scrollLeft = at0[0]; el.scrollTop = at0[1]; }
		else {
			const bar = n.some(q => q.s >> 4 === s.bar) ? s.bar : n.length ? n[0].s >> 4 : 0, v = (n.length ? n.filter(q => q.s >> 4 === bar) : []).map(q => q.n).sort((a, b) => a - b);
			const all = v.length ? v[v.length - 1] - v[0] + 2 <= h / RH : false, mid = !v.length ? 60 : all ? (v[0] + v[v.length - 1]) / 2 : v[v.length >> 1];
			el.scrollLeft = bar * 16 * SW; el.scrollTop = Math.max(0, (this.TOP - mid + .5) * RH - h / 2);
		}
		const first = el._at == null; el._at = key;
		const stand = () => { if (!el.isConnected || !el.clientHeight) return; const u = S(); u.roll0 = [el.scrollLeft, el.scrollTop, `${u.tr}.${D().pat}`]; const last = Math.ceil(D().len / 16) - 1, bar = clamp(el.scrollLeft + 2 >= el.scrollWidth - el.clientWidth && el.scrollLeft > 0 ? last : Math.floor((el.scrollLeft + el.clientWidth / 3) / (16 * SW)), 0, last); if (bar !== u.bar) { u.bar = bar; paint(); } };
		if (first) el.addEventListener("scroll", stand); stand();
	},
	/* the line of tracks fades where it goes on */
	lineAt: null,
	edges(l) { l.classList.toggle("lft", l.scrollLeft > 3); l.classList.toggle("rgt", l.scrollLeft < l.scrollWidth - l.clientWidth - 3); },
	after() {
		for (const g of $$("#page .grid")) { const r = g.getBoundingClientRect(), k = g.dataset.grid, z = this.size[k]; if (r.height && (!z || Math.abs(z.h - r.height) > 2 || Math.abs(z.w - r.width) > 2)) { this.size[k] = { w: r.width, h: r.height }; paint(); } }
		const roll = $("#page [data-roll]"), s = S(), trk = $("#page .trk"), low = Math.round((trk ? trk.getBoundingClientRect().bottom : $("#page").getBoundingClientRect().top) + 6) + "px";
		if (this.low !== low) { this.low = low; $("#app").style.setProperty("--low", low); }
		const line = $("#page [data-line]"), stood = this.lineAt;
		if (line && !line._on) {	/* a new page: the line stands where it stood */
			line._on = true; if (stood != null) line.scrollLeft = stood;
			line.addEventListener("scroll", () => { if (line.isConnected) { this.lineAt = line.scrollLeft; this.edges(line); } }, { passive: true });
		}
		if (line) this.edges(line);
		/* a list starts at what is chosen: the pattern in Arrange, the sound or the machine that the track has */
		for (const l of $$('#page .pats, #page [data-at="on"], #over [data-at="on"]')) if (l._at !== (l.dataset.at1 || l.dataset.k)) {
			l._at = l.dataset.at1 || l.dataset.k; const o = l.querySelector(".on, .sel"); if (!o) continue;
			const a = l.getBoundingClientRect(), b = o.getBoundingClientRect(); if (l.dataset.at1 && b.left >= a.left && b.right <= a.right) continue; if (l === line && stood != null && !calm()) { l.scrollTo({ left: l.scrollLeft + b.left - a.left - (a.width - b.width) / 2, behavior: "smooth" }); continue; } l.scrollLeft += b.left - a.left - (a.width - b.width) / 2; l.scrollTop += b.top - a.top - (a.height - b.height) / 2;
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
		if (v === "first" && U.first) S().rec = true;
		Choices.save(); Time.even(); paint();
		say({ click: U.click ? "CLICK ON" : "CLICK OFF", count: U.count ? "A BAR BEFORE EACH RECORDING" : "NO COUNT-IN", first: U.first ? "HIT A PAD TO RECORD" : "PLAY STARTS" }[v]);
	},
	play() {
		const on = !(D().playing || Time.counting), s = S(), l = s.chain;
		/* Play plays what is on the screen: the song on its page, elsewhere the pattern */
		if (on && Song.shown && Song.count) { Song.go(); return; }
		if (on && D().songMode) { Beats.noSong().then(ok => { if (ok) Acts.play(); }); return; }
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
	arpOff() { if (S().arp) Acts.flag("arp"); },
	arpWay(v) { const s = S(); s.arpWay = v == null ? ((s.arpWay || 0) + 1) % ARPS.length : +v; s.arp = true; Choices.save(); paint(); say("ARP " + ARPS[s.arpWay].toUpperCase()); },
	rec() { const s = S(); s.rec = !s.rec; Take.last = 0; Take.watch(); Keep.drop(); paint(); say(s.rec ? D().playing ? "RECORDING" : U.first ? "HIT A PAD TO RECORD" : "RECORDING. PRESS PLAY" : "RECORDING OFF"); },
	look() { Look.set(!Look.light(U.mach)); },
	menu() { U.menu = !U.menu; if (U.menu) U.sheet = ""; paint(); }, close() { if (U.sheet === "pattern") Tracks.home(); U.sheet = U.sheet === "value" && U.under || U.sheet === "rowpat" && "row" || (U.sheet === "name" && U.naming ? U.naming.back : ""); U.under = ""; U.naming = null; U.sure = false; paint(); },
	lines() { quiet(); U.lines = !U.lines; paint(); },
	/* the kits of the other machine, as long as the drawer is open */
	kitsOf(v) { const i = +v; if (i === U.mach) return; quiet(); U.saveAs = false; if (Tracks.from == null) Tracks.from = U.mach; else if (Tracks.from === i) Tracks.from = null; U.mach = i; paint(); },
	sheet(v) { U.menu = false; U.noFile = ""; if (v === "machine") { Sounds.now = null; if (Layers.there()) Layers.open(); } U.sheet = v; U.sure = false; paint(); },
	/* the display: its tempo opens Tempo, its pattern Patterns, its kit Kits */
	display(v, el, e) { const q = e && e.clientX && [...el.querySelectorAll("[data-d]")].find(x => { const r = x.getBoundingClientRect(); return e.clientX > r.left - 6 && e.clientX < r.right + 6 && e.clientY > r.top - 4 && e.clientY < r.bottom + 4; }); if (q) { U.drawer = q.dataset.d; U.saveAs = false; } Acts.sheet("pattern"); },
	top(v) { U.from = ""; const T = TOPS, a = T.indexOf(U.top), b = T.indexOf(v), was = U.page; U.top = v; go("", null, was ? "out" : a === b ? null : b > a ? "left" : "right"); },
	back() { go(UP[U.page]); },
	page(v) { if (v === "sampler" && isMM()) { Tracks.choose(0, Tracks.of(0)[0] ?? U.ms[0].tr); } if (v === "master") U.ms[0].fx = isMM() ? 4 : U.ms[0].fx % 4; go(v); },
	flag(v) { const s = S(); s[v] = !s[v]; if (v === "hex") Pages.size = {}; if (v === "arp" && !s.arp) Arp.stop(); Choices.save(); paint(); say({ roll: s.roll ? "HOLD A PAD TO ROLL" : "ROLL OFF", bend: s.bend ? "PUSH A HELD PAD SIDEWAYS" : "BEND OFF", hex: s.hex ? "HEXAGONS" : "SQUARES", arp: s.arp ? "ARP ON" : "ARP OFF" }[v]); },
	/* the key is for the fingers. Chords that are written in a pattern stay chords, so a line of single notes can go over them */
	chord() {
		const s = S(); s.chord = !s.chord;
		/* our own engine plays keys held together as a chord on their track; POLY, which takes the voices of other tracks, only ends here */
		if (Layers.there()) { Choices.save(); paint(); say(s.chord ? `CHORDS ON TRACK ${s.tr + 1}` : "CHORDS OFF"); if (!s.chord && D().poly && !D().hasChords()) mc().send({ op: "poly", on: false, t: s.tr }); return; }
	 if (!s.chord && D().hasChords()) { Choices.save(); paint(); say("SINGLE NOTES. WRITTEN CHORDS STAY"); return; } mc().send({ op: "poly", on: s.chord, t: s.tr }).then(r => { if (r.ok) say(!s.chord ? "CHORDS OFF" : (n => n && n < 6 ? `CHORDS OF ${n} ${n === 1 ? "NOTE" : "NOTES"}, THE REST PLAYS ON` : `CHORDS ON TRACK ${s.tr + 1}`)(D().M.polyVoices)); }); Choices.save(); paint();
	},
	rate(v) { const s = S(); s.rate = v == null ? (s.rate + 1) % RATES.length : +v; Choices.save(); paint(); say(`${isMM() ? "ARP" : "ROLL"} ${RATES[s.rate][0]}`); },
	oct(v) { const s = S(); s.oct = clamp(s.oct + +v, 0, 7); Choices.save(); paint(); }, root(v) { S().root = +v; Choices.save(); paint(); }, scale(v) { S().scale = v; Pages.size = {}; Choices.save(); paint(); },
	bar(v) { S().bar = +v; S().hold = -1; S().also = []; U.grip = null; const el = $("#page [data-roll]"); if (el) el.scrollLeft = v * 16 * Pages.SW; paint(); }, over(v) { S().over = +v; Choices.save(); paint(); },
	/* the chosen steps or the chosen note get the mark, or lose it when all have it */
	tool(v) {
		const d = D(), s = S(), l = d.mm ? s.note ? [s.note.s] : [] : s.hold < 0 ? [] : [s.hold, ...s.also]; if (!l.length) return;
		const m = d.marks(s.tr), on = !l.every(x => m[v].has(x)), g = mc().gesture(); let own = false;
		for (const x of l) if (m[v].has(x) !== on) { if (own) d.mark(v, s.tr, x, on, g); else { toggleMark(v, s.tr, x, g); own = true; } }
		paint(); say(v === "swing" && on ? `SWING ${value("w").get()} %. MORE OR LESS: TAP THE TEMPO` : l.length > 1 ? StepWords.many(v, l.length, on) : StepWords.one(v, l[0], on));
	},
	toolDone() { const s = S(); s.hold = -1; s.also = []; s.note = null; paint(); }, sec(v) { const s = S(); s.sec = v; s.sel = -1; Choices.save(); paint(); }, fx(v) { U.ms[0].fx = +v; paint(); },
	mark(v) { const d = D(), s = S(), g = mc().gesture(); if (v === "off") { const on = d.marks(s.tr).off.has(s.at); d.setStep(s.tr, s.at, on ? null : { off: true }, g); return; } if (d.mm && v === "trig") { const on = d.marks(s.tr).trig.has(s.at); if (on) d.setStep(s.tr, s.at, null, g); else d.setStep(s.tr, s.at, { n: [12 * (s.oct + 1) + s.root], a: true, f: true, l: true }, g); return; } toggleMark(v, s.tr, s.at, g); },
	lane(v) { Acts.pickLane(v); }, laneTo(v) { S().lane = +v; paint(); }, pickLane(v) { go("", { lane: +v, view: "locks" }); say("NOW DRAG A STEP"); },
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
	addNote(v, el, e) { const r = el.getBoundingClientRect(), d = D(), s = S(), st = clamp(Math.floor((e.clientX - r.left) / Pages.SW), 0, d.len - 1), n = Pages.TOP - Math.floor((e.clientY - r.top) / 28), old = d.stepAt(s.tr, st), g = mc().gesture(); const chord = s.chord && old && old.n ? [...old.n, n] : [n]; const q = d.notes(s.tr).find(x => x.s === st); if (q && q.off >= 0 && !s.chord) d.setStep(s.tr, q.off, null, g); d.putNote(s.tr, st, chord, q && s.chord ? q.len : 2, g); s.note = { s: st, i: chord.length - 1 }; hearNote(s.tr, n); say(`${noteName(n)} STEP ${st + 1}`); },
	dropNote() {
		const d = D(), s = S(), g = mc().gesture();
		if (d.mm) { const q = s.note && d.notes(s.tr).find(x => x.s === s.note.s && x.i === s.note.i); if (q) d.dropNote(s.tr, q, g); }
		else for (const x of [s.hold, ...s.also]) if (d.marks(s.tr).trig.has(x)) d.mark("trig", s.tr, x, false, g);
		s.note = null; s.hold = -1; s.also = []; paint();
	}, openStep(v) { U.from = U.top; U.top = "sound"; if (D().mm && S().side === "b") S().side = "a"; const n = +v; go("", { at: n, bar: n >> 4, sec: Pages.stepSec(S()) }); say(`STEP ${n + 1}: DRAG TO LOCK`); },
	mute() { Mutes.mark(U.mach, S().tr); }, gripSolo() { const k = U.mach + "." + S().tr, on = !Mutes.solo.has(k); U.soloKey = on || Mutes.solo.size > 1; Mutes.alone(k, on); }, gripDone() { U.grip = null; paint(); },
	/* one bar more, with what the last one has: drums and synths */
	async barAdd() {
		const g = mc().gesture(), p = D().pat;
		for (const [i, d] of models.entries()) {
			const l = d.len; if (!d.ready || l > 48 || l % 16) continue; const m = machines[i];
			if (!d.mm && l + 16 > d.P.totalLength) await m.send({ op: "totalLength", p, v: l + 16, g });
			const r = await m.send({ op: "length", p, v: l + 16, g }); if (r.ok) await m.send({ op: "copyStepsTo", p, t: 0, n: d.tracks, from: l - 16, to: l, at: l, g });
		}
		Acts.bar(Math.ceil(D().len / 16) - 1); say(`${D().len} STEPS`);
	}, muteT(v) { Mutes.mark(...v.split(".").map(Number)); },
	songTab(v) { U.song = v; U.grip = null; U.swiped = ""; paint(); }, view(v) { quiet(); U.grip = null; S().hold = -1; S().also = []; S().note = null; S().way = "pads"; S().view = v; Choices.save(); paint(); }, way(v) { quiet(); U.sheet = ""; S().way = v; S().view = "pads"; Choices.save(); paint(); }, drawer(v) { U.drawer = v; U.saveAs = false; paint(); }, kits(v) { S().kits = +v; paint(); },
	/* Sound: a step to lock, the same one again (or Done) for the whole sound */
	at(v) { const s = S(), n = +v; if (n < 0 && U.from === "seq") { s.at = -1; U.from = ""; U.top = "seq"; go("", null, "right"); return; } s.at = n === s.at ? -1 : n; paint(); say(s.at < 0 ? "THE WHOLE SOUND" : D().mm || D().marks(s.tr).trig.has(n) ? `STEP ${n + 1}: DRAG TO LOCK` : `STEP ${n + 1} HAS NO TRIG. TAP TRIG`); },
	kitTo(v) { const k = +v; if (D().pat !== D().now) { const p = D().pat; mc().follow = null; mc().send({ op: "patternKit", p, v: k }).then(r => { if (r.ok) say(`${patName(p)} STARTS WITH KIT ${k + 1}`); }); return; } if (k !== D().kit) mc().send(D().mm ? { op: "loadKit", k } : { op: "kitLoad", k }); },
	cell(v) { const f = { clientX: 0 }, p = G.cell.down(f, { dataset: { v } }); G.cell.up(f, p); },
	route(v) { const [t, bit] = v.split(".").map(Number), d = models[1]; const out = d.K.tracks[t].outputs ^ bit; machines[1].send({ op: "route", k: d.kit, t, out }).then(r => { if (r.ok && !(out & 1)) say(`TRACK ${t + 1} IS NOT HEARD WITHOUT AB`); }); },
	bank(v) { S().bank = +v; paint(); },
	pat(v) { const s = S(); if (s.chain) { const l = s.chain; if (l.includes(+v)) { say("EACH PATTERN ONCE. A SONG CAN REPEAT"); return; } if (l.length && l[0] >> 4 !== +v >> 4) { say("ONE BANK ONLY. A SONG TAKES ALL"); return; } l.push(+v); say("CHAIN " + s.chain.map(patName).slice(-4).join(" ")); paint(); return; } startBeat(+v); },
	chain() { const s = S(); if (!s.chain && Sync.chained) { Sync.unchain().then(() => { say("CHAIN OFF"); paint(); }); return; } if (!s.chain) { s.chain = []; say("TAP PATTERNS, THEN PLAY"); paint(); return; } const l = s.chain; s.chain = null; paint(); if (l.length < 2) { for (const m of Sync.both ? machines : [mc()]) m.send({ op: "chainClear" }); say("CHAIN OFF"); return; } Sync.chain(l); },
	row(v) { U.rowMore = false; if (U.swiped !== "") { U.swiped = ""; shown.delete("#page"); paint(); return; } S().row = +v; U.sheet = "row"; paint(); },
	rowPlay(v) { Sync.run({ op: "playFrom", i: +v }); },
	rowUp(v) { if (+v > 0) mc().send({ op: "rowMove", s: D().songSlot, from: +v, to: +v - 1 }); },
	rowDel(v) { U.swiped = ""; U.sheet = ""; mc().send({ op: "rowDelete", s: D().songSlot, i: +v }).then(() => { shown.delete("#page"); say("ROW DELETED. UNDO BRINGS IT BACK"); paint(); }); },
	rowAdd() { const d = D(), i = d.rows.length; mc().send({ op: "rowInsert", s: d.songSlot, i, row: Pages.newRow(d.pat) }).then(r => { if (r.ok) { S().row = i; U.sheet = "row"; paint(); } }); },
	rowPat(v) { const d = D(), r = d.rows[S().row], p = clamp(r.pattern + +v, 0, 127), n = Pages.newRow(p); mc().send({ op: "rowSet", s: d.songSlot, i: S().row, row: d.mm ? { ...r, pattern: p, length: n.length } : { ...r, pattern: p, start: 0, end: n.end } }); },
	/* one visit to the sheet is one undo step */
	exact(v) { const x = value(U.val); U.valG = U.valG || mc().gesture(); x.set(clamp(+v, x.min ?? 0, x.max ?? 127), U.valG); mc().flush(); paint(); },
	nudge(v) { const x = value(U.val); U.valG = U.valG || mc().gesture(); x.set(clamp((x.start ? x.start(x.get()) : x.get()) + +v, x.min ?? 0, x.max ?? 127), U.valG); mc().flush(); paint(); if (U.val[0] === "k") Peek.hear(U.val, x.get()); else if (U.val[0] === "p") hear(+U.val.split(".")[1]); },
	choice(v) { const x = value(U.val), d = D(); U.valG = U.valG || mc().gesture(); x.set(d.raw(+v, x.choices.length), U.valG); mc().flush(); paint(); }, unlock() { value(U.val).off(); Acts.close(); },
	speed(v) { const d = models[v ?? U.mach], l = ["1X", "2X", "3/4X", "3/2X"], now = d.P.tempoMultiplier || d.P.multiplier; d.m.send({ op: "speed", p: d.pat, v: l[(l.indexOf(now) + 1) % 4] }); },
	saveKit() { mc().send({ op: "saveKit" }).then(r => { if (r.ok) say("KIT SAVED"); }); },
	kitName() { Tools.askName("Name of the kit", D().kitName || "", D().mm ? 11 : 16, "pattern", name => mc().send({ op: "kitName", k: D().kit, name }).then(r => { if (r.ok) say("KIT " + name); })); },
	named() { const n = U.naming, name = $("#kitname").value.toUpperCase().slice(0, n.max); n.run(name); Acts.close(); },
	copyTrack() { const d = D(); mc().send({ op: "trackCopy", p: d.pat, k: d.kit, t: S().tr, what: Pages.parts(d) }).then(r => { if (r.ok) say(`${D().title(S().tr).toUpperCase()} COPIED`); }); Acts.menu(); },
	pasteTrack() { const d = D(); mc().send({ op: "trackPaste", p: d.pat, k: d.kit, to: [S().tr], what: Pages.parts(d) }).then(r => { if (r.ok && r.note) say("PASTED"); }); Acts.menu(); },
	clearTrack() { const d = D(); mc().send({ op: "trackClear", p: d.pat, k: d.kit, t: S().tr, what: [d.mm ? "notes" : "trigs", "slide", "locks"].concat(d.mm ? [] : ["accent"]) }).then(r => { if (r.ok && r.note) say("CLEARED. UNDO BRINGS IT BACK"); }); Acts.menu(); },
	/* the pattern that was tapped, also while it still waits; v: this one. Drums and synths together, one step for Undo */
	async two(make) { const g = mc().gesture(); U.menu = false; paint(); return Promise.all(machines.map((m, i) => { const c = models[i].ready && make(i); return c ? m.send({ ...c, g }) : { ok: true }; })); },
	async copyPat(v) { const p = v ? +v : D().chosen, r = await Acts.two(() => ({ op: "patCopy", p })); if (r.every(x => x.ok)) say(patName(p) + " COPIED"); },
	async pastePat(v) { const p = v ? +v : D().chosen, r = await Acts.two(() => ({ op: "patPaste", p, force: true })); if (r.some(x => x.ok && x.note)) say(`PASTED IN ${patName(p)}. UNDO TAKES IT BACK`); },
	clearPat(v) { const p = v ? +v : D().chosen; askFirst(mc(), { title: `Clear ${patName(p)}?`, message: "Its steps, notes and locks go, for drums and synths. Undo brings them back.", confirm: "Clear", run: async () => { const r = await Acts.two(i => models[i].empty(p) ? null : { op: "patClear", p, force: true }); if (r.every(x => x.ok)) say(patName(p) + " CLEARED. UNDO BRINGS IT BACK"); } }); },
	/* the values of the part that is on the screen */
	random() { const d = D(), t = S().tr, sec = Pages.stepSec(S()); d.setMany(d.places(t, sec).filter(p => p >= 0 && !["VOL", "PAN", "LEV"].includes(d.name(t, p))).map(p => [t, p, Math.floor(Math.random() * 128)]), mc().gesture()).then(() => { hear(t); say("RANDOMISED"); }); },
	/* only the drums (0), only the synths (1), or both (2): the others play on, silent */
	quiet(v) { U.quiet = [+v === 1, +v === 0]; Mutes.hush(); Choices.save(); paint(); say(+v === 2 ? "DRUMS AND SYNTHS" : `ONLY THE ${KINDS[+v].toUpperCase()}`); },
	keep() { Keep.take(); },
	/* an answer to what the machine asked: the alternative's own commands first, then the command again, forced */
	async answer(v) {
		const m = U.ask, from = U.before, plain = c => { const { id, ...x } = c; return x; }, h = U.asker; U.sheet = from || ""; paint();
		if (m.run) { await m.run(+v); return; }
		for (const c of +v < 0 ? [] : m.alternatives[+v].first || []) if (!(await h.send(plain(c))).ok) return;
		await h.send({ ...plain(m.command), force: true }).then(r => { if (r.ok && /^(pat|track)Clear$/.test(m.command.op)) say("CLEARED. UNDO BRINGS IT BACK"); });
	},
	gain(v) { const db = clamp(Math.round(mc().kept.gain || 0) + +v, -30, 6); for (const m of machines) { m.send({ op: "outputGain", db }); m.kept.gain = db; } paint(); },
	extras() { const on = !Extras.on; Extras.set(on); for (const m of machines) m.send({ op: "extras", on }); paint(); say(on ? "EXTRA EFFECTS ON" : "EXTRA EFFECTS OFF. KITS KEEP THEM"); },
	factory(v) { const i = +v; if (U.sure !== i + 1) { U.sure = i + 1; paint(); return; } U.sure = false; U.sheet = ""; Tracks.clear(); machines[i].send({ op: "machineReset", how: "factory" }).then(r => { if (r.ok) say("FIRST CONTENT IS BACK"); }); paint(); },
	audition(v) { mc().send({ op: "audition", bank: "rom", slot: +v }); }, loadSample(v) { mc().send({ op: "chooseSample", slot: +v }); },
	/* a sample machine starts plain: the values of the machine before it would cut the sample short */
	PLAIN: [64, 127, 127, 0, 0, 127, 0, 0],
	async plain(t, name, values, g) { const d = D(), m = d.d.catalogue.machines.find(x => x.machine === name); if (!m) return false; if (d.machine(t) === name) return true; const r = await mc().send({ op: "machine", k: d.kit, t, model: m.model, g }); if (!r.ok) return false; await mc().send({ op: "clearSound", k: d.kit, t, g }); await mc().send({ op: "params", k: d.kit, g, values: values.map((v, i) => [t, i, v]) }); return true; },
	async useSample(v) { const t = S().tr, n = "ROM-" + String(+v + 1).padStart(2, "0"); if (await Acts.plain(t, n, Acts.PLAIN, mc().gesture())) { say(`${n} ON TRACK ${t + 1}`); hear(t); } },
	async resample() { const g = mc().gesture(); if (!await Acts.plain(12, "RAM-R1", [127, 64, 0, 64, 0, 0, 127, 127], g) || !await Acts.plain(13, "RAM-P1", [64, 127, 127, 0, 0, 127, 0, 0], g)) return; D().mark("trig", 12, 0, true, g); Tracks.add(0, 12); Tracks.add(0, 13); say("TRACK 13 RECORDS, 14 PLAYS"); }
};
Pages.rowPattern = () => { const k = S().row, u = Song.one && Song.at(k); if (!u) return (D().rows[k] || {}).pattern ?? D().pat; const who = U.rowWho ?? 2; return who === 2 ? u.p[U.mach] : u.p[who]; };
Pages.parts = d => d.mm ? ["notes", "slide", "swing", "locks", "arp", "sound"] : ["trigs", "accent", "swing", "slide", "locks", "sound"];
Pages.newRow = (p, d = D()) => { const x = d.d.patterns[p], len = x ? x.length : 16; return d.mm ? { kind: "pattern", pattern: p, target: 0, repeats: 0, mutes: 0, midiMutes: 0, offset: 0, length: len, transpose: 0, trackTranspose: [0, 0, 0, 0, 0, 0], midiTranspose: [0, 0, 0, 0, 0, 0], ...(d.wide ? { more: Sixteen.blankRow() } : {}), tempo: null, x3: 0, x21: 0 } : { kind: "pattern", pattern: p, repeats: 0, start: 0, end: len, tempo: null, mutes: [] }; };
