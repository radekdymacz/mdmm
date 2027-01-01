"use strict";
/* The phone version: one song for both machines. In sync the Song page is one list: each row is written to both machines' songs
   at the same place, both go into song mode together, and one Undo takes a row back on both. The longer pattern of a row counts,
   the shorter one repeats under it. Two songs that differ (the original demos, or one that was changed on a computer) are one list
   as well, laid side by side by time, and play as they are. The first change asks, and puts the joined song into an empty number. */
/* four small keys in a row */
const keys4 = l => `<div class="keys k4">${l.map(([a, ic, n]) => btn(a, "", ico(ic, 18) + `<span>${n}</span>`, "op")).join("")}</div>`;
const Song = {
	TICKS: { "1X": 6, "2X": 3, "3/4X": 8, "3/2X": 4 },	/* of a step, 24 a beat */
	tps(i, p) { const x = models[i].d.patterns[p]; return this.TICKS[x && (x.tempoMultiplier || x.multiplier)] || 6; },
	len(i, p) { const x = models[i].d.patterns[p]; return x ? x.length : 16; },
	full(i, p) { return this.len(i, p) * this.tps(i, p); },
	get both() { return U.sync && models.every((d, i) => d.ready && machines[i].up && d.song); },
	/* a row of machine i, as time: once = one time through, all = with its repeats */
	once(i, r) { return (i ? r.length : r.end - r.start) * this.tps(i, r.pattern); },
	all(i, r) { return this.once(i, r) * (r.repeats + 1); },
	alike(a, b) {
		if (a.kind !== b.kind) return false;
		if (a.kind === "halt") return true;
		if (a.kind !== "pattern") return a.target === b.target && (a.kind !== "loop" || a.repeats === b.repeats);
		return this.all(0, a) === this.all(1, b) && Math.round(a.tempo || 0) === Math.round(b.tempo || 0);
	},
	/* the two songs are one list */
	get one() { if (!this.both) return false; const [a, b] = models.map(d => d.rows); return a.length === b.length && a.every((r, k) => this.alike(r, b[k])); },
	/* row k of both: {p: [pattern, pattern], unit: ticks of one time, times, tempo, mutes: [[tracks], [tracks]]} */
	at(k, r = models.map(d => d.rows[k])) {
		if (!r[0] || r[0].kind !== "pattern") return null;
		const o = r.map((x, i) => this.once(i, x)), both = this.meet(...o), unit = both && this.all(0, r[0]) % both === 0 ? both : Math.max(...o);	/* 32 and 48 steps: 96, as 3 and 2 */
		return { p: r.map(x => x.pattern), unit, times: Math.round(this.all(0, r[0]) / unit), tempo: r[0].tempo || null, r };
	},
	/* the first moment that both end together, if no machine has to count past 64 for it */
	meet(a, b) { let x = a, y = b; while (y) [x, y] = [y, x % y]; return Math.max(a, b) / x <= 64 ? a / x * b : 0; },
	/* how long one time of these two patterns is: until both end together, as on the computer; what is empty doesn't count */
	unit(p) {
		const f = p.map((x, i) => this.full(i, x)), none = p.map((x, i) => models[i].empty(x));
		if (none[0] !== none[1]) return f[none[0] ? 1 : 0];
		return this.meet(...f) || Math.max(...f);
	},
	/* machine i's row for it: as much of its pattern as fits a whole number of times */
	row(i, u) {
		const p = u.p[i], tps = this.tps(i, p), old = u.r && u.r[i], from = old && old.kind === "pattern" && old.pattern === p && (i ? old.offset : old.start) || 0, full = Math.max(tps, this.full(i, p) - from * tps);
		let t = Math.max(tps, Math.floor(Math.min(full, u.unit) / tps) * tps); while (t > tps && u.unit % t) t -= tps;
		const n = t / tps, repeats = clamp(Math.round(u.unit / t * u.times) - 1, 0, 63), r = { ...Pages.newRow(p, models[i]), ...(old && old.kind === "pattern" ? old : {}), pattern: p, repeats, tempo: u.tempo };
		return i ? { ...r, offset: from, length: n } : { ...r, start: from, end: from + n };
	},
	/* the most times that both machines can count */
	most(u) { return Math.max(1, Math.min(...[0, 1].map(i => { const r = this.row(i, { ...u, times: 1 }); return Math.floor(64 / (r.repeats + 1)); }))); },
	blank(i, r) { return i ? { ...Pages.newRow(models[1].now, models[1]), kind: r.kind, pattern: 254, length: 0, target: r.target || 0, repeats: r.repeats || 0 } : r.kind === "halt" ? { kind: "halt" } : { kind: r.kind, target: r.target, ...(r.kind === "loop" ? { repeats: r.repeats || 0 } : {}) }; },
	/* what a song is called; the machines fill a name nobody gave with other signs. In sync the drums' name, else the synths' */
	named(x) { const n = x && x.name || ""; return /^[?\0]/.test(n) ? "" : n.replace(/[^ -~]/g, "").trim(); },
	name() { return (this.both ? models : [D()]).map(d => this.named(d.song)).find(Boolean) || "Song " + (D().songSlot + 1); },
	/* ---- two songs that differ, side by side ---- */
	/* machine i's song as it plays: its rows one after the other, loops and jumps followed, to its end or to where it begins again
	   (loop: that row); till: a song without an end goes on until then */
	walk(i, rows = models[i].rows, till = 0) {
		const spans = [], first = {}, left = {}; let k = 0, t = 0, loop = null;
		for (let n = 0; n < 3000 && k >= 0 && k < rows.length; n++) {
			const r = rows[k];
			if (r.kind === "pattern") { const all = this.all(i, r); if (!(k in first)) first[k] = t; if (all > 0) spans.push({ k, r, t, end: t += all }); if (till && t >= till) break; k++; continue; }
			if (r.kind !== "loop" && r.kind !== "jump" || r.target === k) break;
			if (r.target > k) { k = r.target; continue; }
			if (!r.repeats) { if (!till) { loop = r.target; break; } if (!t) break; k = r.target; continue; }
			left[k] = left[k] ?? r.repeats; if (left[k]-- > 0) k = r.target; else { delete left[k]; k++; }
		}
		return { spans, first, end: t, loop };
	},
	/* one list for both: a new row wherever a row of either begins, [the drums' row, the synths' row] of the same length. The shorter
	   song is silent at the end, or goes round if it has no end. exact: written like this, both play what they played */
	merged() {
		const w = [0, 1].map(i => this.walk(i)), T = Math.max(...w.map(x => x.end)), a = w[0].end >= w[1].end ? 0 : 1, out = []; let exact = true;
		const s = w.map((x, i) => (x.loop != null && x.end < T ? this.walk(i, undefined, T) : x).spans), cuts = [...new Set([T, ...s.flatMap(x => x.flatMap(y => [y.t, y.end]))])].filter(t => t <= T).sort((x, y) => x - y), n = [0, 0];
		for (let t = 0, c = 0; t < T;) {
			while (cuts[c] <= t) c++;
			const q = s.map((x, i) => { while (n[i] < x.length && x[n[i]].end <= t) n[i]++; return x[n[i]] || null; }), once = q.map((x, i) => x && this.once(i, x.r)), into = q.map((x, i) => x ? (t - x.t) % once[i] : 0); let end = cuts[c];
			/* a row that is cut in the middle plays the rest of its pattern by itself */
			for (let was = 0; was !== end;) { was = end; q.forEach((x, i) => { if (!x) return; const D = end - t, L = once[i]; if (into[i]) end = Math.min(end, t + L - into[i]); else if (D > L) end = t + Math.floor(D / L) * L; }); }
			const D = end - t, tempo = q.map((x, i) => x && x.t === t && x.r.tempo || 0).find(Boolean) || null;
			const r = q.map((x, i) => {
				const tps = this.tps(i, x ? x.r.pattern : 0), even = D % tps === 0 && into[i] % tps === 0;
				if (!x) { const l = s[i][s[i].length - 1].r, y = { ...this.row(i, { p: [l.pattern, l.pattern], unit: D, times: 1, tempo }), tempo }; if (this.all(i, y) !== D) exact = false; return this.hush(i, y); }
				if (!even) exact = false;
				const more = !into[i] && D % once[i] === 0 ? { repeats: D / once[i] - 1 } : i ? { repeats: 0, offset: x.r.offset + Math.floor(into[i] / tps), length: Math.max(1, Math.floor(D / tps)) } : { repeats: 0, start: x.r.start + Math.floor(into[i] / tps), end: x.r.start + Math.floor(into[i] / tps) + Math.max(1, Math.floor(D / tps)) };
				return { ...x.r, ...more, tempo };
			});
			out.push({ r, t, k: q.map(x => x ? x.k : -1), starts: q.every(x => !x || x.t === t) }); t = end;
		}
		if (w[a].loop != null && out.length) { const k = Math.max(0, out.findIndex(x => x.t >= (w[a].first[w[a].loop] || 0))); out.push({ r: [0, 1].map(i => this.blank(i, { kind: "loop", target: k, repeats: 0 })), t: T, k: [-1, -1] }); }
		return { rows: out, exact: exact && out.length < 195 };
	},
	/* a row of machine i without a sound */
	hush(i, r) { if (!i) return { ...r, mutes: Array.from({ length: 16 }, (_, t) => t) }; for (let t = 0; t < models[1].tracks; t++) if (!Sixteen.muted(r, t)) r = Sixteen.mute(r, t); return r; },
	/* the rows on the screen: {r: [the drums' row, the synths' row]}, one of them alone without sync */
	list() {
		if (!this.both) return D().rows.map(r => ({ r: U.mach ? [null, r] : [r, null] }));
		if (this.one) return models[0].rows.map((r, k) => ({ r: [r, models[1].rows[k]] }));
		const l = models.map(d => d.rows), i = l.findIndex(x => !x.length); return i < 0 ? this.merged().rows : l[1 - i].map(r => ({ r: i ? [r, null] : [null, r] }));
	},
	get count() { return Math.max(...(this.both ? models : [D()]).map(d => d.rows.length)); },
	get shown() { return U.top === "song" && U.song === "rows" && !U.page; },
	/* the row of that list that plays */
	last: -1,
	playing() {
		const k = (this.both ? [0, 1] : [U.mach]).map(i => { const d = models[i]; return d.playing && d.songMode && d.d.telemetry ? d.d.telemetry.songRow : -1; });
		if (!this.both || this.one) return k[this.both ? U.mach : 0];
		if (k.every(x => x < 0)) return this.last = -1;
		const l = this.list(), here = x => x && x.k ? x.k.some(n => n >= 0) && x.k.every((n, i) => n < 0 || n === k[i]) : !!x && k.includes(l.indexOf(x));
		if (here(l[this.last])) return this.last;
		const n = l.findIndex((x, i) => i > this.last && here(x)); return this.last = n >= 0 ? n : l.findIndex(here);
	},
	/* from row k of the list: where two songs differ, from the row before it that both begin together */
	from(k) {
		if (!this.both || this.one) return Sync.run({ op: "playFrom", i: k });
		const l = this.list(); let n = k; while (n > 0 && !(l[n].starts && l[n].k.every(x => x >= 0))) n--;
		if (!l[n] || !l[n].k) return this.go();
		this.last = n - 1; this.twin = l[n].k[1 - U.mach]; if (n !== k) say(`FROM ROW ${n + 1}`);
		return Sync.run({ op: "playFrom", i: l[n].k[U.mach] });
	},
	twin: -1,	/* the row that the other machine starts from */
	get loops() { const l = this.list().pop(); return !!l && l.r.some(r => r && r.kind === "loop"); },
	/* a clean start: the next empty song (the one that is open, when it is empty), and a new beat as its first row, with an empty pattern
	   and a kit of its own. It stops first, for the machines change songs only while they stand still. Nothing that exists is written over */
	async fresh() {
		const who = this.both ? [0, 1] : [U.mach], was = models.map(d => d.songSlot), here = was[who[0]];
		const n = [here, ...Array.from({ length: who.length > 1 || U.mach ? 24 : 32 }, (_, x) => x)].find(x => who.every(i => this.free(i, x)));
		if (n == null) { say("EVERY SONG IS IN USE. CLEAR ONE FIRST"); return; }
		if (Beats.busy) return;
		if (!await Beats.read(who)) { say("STILL READING. TRY AGAIN"); return; }
		if (models.some(d => d.playing)) await transport(false);
		if (!await this.still()) { say("STOP FIRST"); return; }
		if (who.some(i => models[i].songMode) && !await Beats.noSong()) return;
		U.song = "rows"; U.sheet = "";
		const ok = await this.load(n, who); shown.delete("#page"); paint(); if (!ok) { say("NOT DONE"); return; }
		if (Beats.freePattern(who, D().now) == null) { say("NO EMPTY PATTERN LEFT. TAP ONE TO ADD IT"); return; }
		await this.part(`SONG ${n + 1} STARTS WITH `, "NEW SONG", [was, models.map(d => d.songSlot)]);
	},
	/* a new beat that is the song's next row at once */
	part(text, name = "NEW PART", songs = null) {
		const k = this.end(D()), one = this.one;
		return Beats.fresh({ name, songs, text: p => text ? text + patName(p) : `${patName(p)} IS ROW ${k + 1}`, add: async (p, who, g) => {
			const u = { p: [p, p], unit: this.unit([p, p]), times: 1, tempo: null };
			const r = await Promise.all(who.map((i, j) => one || i === U.mach ? machines[i].send({ op: "rowInsert", s: models[i].songSlot, i: k, row: one ? this.row(i, u) : Pages.newRow(p, models[i]), g: g[j] }) : { ok: true }));
			S().row = k; return r.every(x => x.ok);
		} });
	},
	/* the song from its first row; while a pattern plays, the song follows it */
	async go() {
		if (this.both && !this.one && models.some(d => !d.rows.length)) await this.join();
		const was = D().playing; if (!D().songMode) await this.mode(true); if (was || !this.count) return;
		for (let n = 0; n < 40 && !D().songMode; n++) await new Promise(ok => setTimeout(ok, 25));
		await transport(true);
	},
	/* ---- writing: a command for each machine, one undo step for both ---- */
	step: null,
	async write(name, make, g) {
		const two = this.step && g && this.step.g === g ? this.step : this.step = { g, gs: machines.map(m => m.gesture()), was: machines.map((_, i) => Undos(i)), name, on: null };
		const r = await Promise.all(machines.map((m, i) => { const c = make(i); return c ? m.send({ ...c, s: models[i].songSlot, g: two.gs[i] }) : { ok: true }; }));
		const who = [0, 1].filter(i => Undos(i) > two.was[i]);
		if (two.on) Beats.steps = Beats.steps.filter(x => x !== two.on);
		two.on = null;
		if (who.length === 2) { Beats.done(name, 0, 0, who, two.gs, null); two.on = Beats.steps[Beats.steps.length - 1]; two.on.plain = true; }
		return r.every(x => x.ok);
	},
	/* a value under a finger: the newest one goes when the one before has landed */
	next: null, busy: false,
	async turn(k, u, g) {
		this.next = [k, u, g]; if (this.busy) return;
		this.busy = true;
		try { while (this.next) { const [k1, u1, g1] = this.next; this.next = null; await this.write("SONG ROW", i => ({ op: "rowSet", i: k1, row: u1.kind ? this.blank(i, u1) : this.row(i, u1) }), g1); paint(); } } finally { this.busy = false; }
	},
	/* a row without a tempo starts from the one that plays when its value is moved */
	start: v => v < 30 ? Math.round(Sync.bpm && U.sync ? Sync.bpm : D().bpm) : v,
	/* the songs that were open before this step (n 0) or after it (1); not while they play */
	async to(s, n) { if (s.songs && await this.still()) for (const i of [0, 1]) await this.load(s.songs[n][i], [i]); },
	/* a row gets a tempo of its own: the song's first row gets the one that plays now, or it would start in the last row's tempo from the
	   second round on. Rows after it that keep the tempo keep theirs, as before */
	first(k, g) {
		const d = D(), n = d.rows.findIndex(r => r.kind === "pattern"); if (n < 0 || n === k || d.rows[n].tempo) return;
		const tempo = Math.round(Sync.bpm && U.sync ? Sync.bpm : d.tempo); this.gave = { s: d.songSlot, d, n, k, tempo };
		this.lead(n, tempo, g);
	},
	/* that row keeps the tempo again: so does the first row, if its tempo only came from there */
	back(k, g) {
		const w = this.gave, d = D(), r = w && w.d === d && w.s === d.songSlot && w.k === k && d.rows[w.n]; if (!w) return; this.gave = null;
		if (r && Math.round(r.tempo || 0) === w.tempo && !d.rows.some((x, i) => i !== w.n && i !== k && x.tempo)) this.lead(w.n, null, g);
	},
	lead(n, tempo, g) {
		const d = D();
		if (this.one) this.write("SONG ROW", i => ({ op: "rowSet", i: n, row: { ...models[i].rows[n], tempo } }), g);
		else mc().send({ op: "rowSet", s: d.songSlot, i: n, row: { ...d.rows[n], tempo }, g });
	},
	/* the row that a pattern gets: at the end, but before a loop that has no end */
	end(d) { const r = d.rows, l = r[r.length - 1]; return l && l.kind === "loop" && !l.repeats ? r.length - 1 : r.length; },
	async add(p) {
		const d = D();
		if (!this.one) { const k = this.end(d), r = await mc().send({ op: "rowInsert", s: d.songSlot, i: k, row: Pages.newRow(p) }); if (r.ok) { S().row = k; say(`${patName(p)} IS ROW ${k + 1}`); } return; }
		const u = { p: [p, p], unit: this.unit([p, p]), times: 1, tempo: null }, k = this.end(d);
		if (!await this.write("SONG ROW", i => ({ op: "rowInsert", i: k, row: this.row(i, u) }))) return;
		S().row = k; say(`${patName(p)} IS ROW ${k + 1}`); paint();
	},
	/* what song s of machine i holds; null: not read yet */
	rows(i, s) { const x = models[i].d.songs[s], e = x ? x.rows.findIndex(r => r.kind === "end") : -1; return x ? e < 0 ? x.rows : x.rows.slice(0, e) : null; },
	free(i, s) { const r = this.rows(i, s); return !!r && !r.length; },
	/* nothing plays; the Monomachine tells a third of a second late that it stopped */
	async still() { for (let n = 0; n < 40 && !D().playing && models.some(d => d.playing); n++) await new Promise(ok => setTimeout(ok, 25)); return models.every(d => !d.playing); },
	/* both machines to song s; true when they are there */
	async load(s, who = [0, 1]) {
		const r = await Promise.all(who.filter(i => models[i].songSlot !== s).map(i => machines[i].send({ op: i ? "loadSong" : "selectSong", s })));
		for (let n = 0; n < 40 && r.every(x => x.ok) && who.some(i => models[i].songSlot !== s); n++) await new Promise(ok => setTimeout(ok, 25));
		for (const i of who) U.ms[i].row = -1;
		return who.every(i => models[i].songSlot === s);
	},
	/* two songs that differ become one before the first change, then does that change (then). With nothing on one machine the other
	   one's rows are both's, at once. Else it asks: the joined song goes into an empty number and the two stay as they are */
	async join(then) {
		const l = models.map(d => d.rows), o = l.findIndex(x => !x.length), done = async ok => { if (ok && this.one) { if (then) await then(); } else if (!ok) say("NOT DONE"); return ok; };
		if (this.one) return done(true);
		if (o >= 0) return done(await this.fill([o], this.copies(1 - o)));
		const m = this.merged(), rows = m.exact ? [0, 1].map(i => m.rows.map(x => x.r[i])) : this.copies(0), names = this.name(), s = models.map(d => d.songSlot);
		const free = Array.from({ length: 24 }, (_, n) => n).find(n => this.free(0, n) && this.free(1, n)), lone = names === "Song " + (D().songSlot + 1);
		U.before = ""; U.asker = mc();
		U.ask = { title: "Change this song?", message: `${m.exact ? "Its drums and synths have rows of their own. To change it, they are put into one list" : "Its drums and synths don't fit into one list. To change it, both get the rows of the drums"}${free == null ? ". No song number is free, so it takes the place of this one. Undo brings it back." : `, in song ${free + 1}. This one stays as it is.`}`, alternatives: [], confirm: "Make one song",
			run: async () => {
				if (models.some(d => d.playing)) await transport(false); if (!await this.still()) { say("STOP FIRST"); return; }
				say("MAKING ONE SONG", true);
				const to = free == null || await this.load(free);
				await done(to && await this.fill([0, 1], rows, lone ? "" : names, free == null ? null : s));
			} };
		U.sheet = "ask"; paint();
	},
	/* machine a's rows for both */
	copies(a) { const l = models[a].rows, other = l.map(r => r.kind !== "pattern" ? this.blank(1 - a, r) : this.row(1 - a, { p: [r.pattern, r.pattern], unit: this.once(a, r), times: r.repeats + 1, tempo: r.tempo || null })); return a ? [other, l] : [l, other]; },
	/* rows[i] into the song of machine i, for these machines, as one step for Undo; from: the songs they came from, Undo goes back to them */
	async fill(who, rows, name = "", from = null) {
		const gs = machines.map(m => m.gesture()), was = [0, 1].map(Undos);
		const ok = await Promise.all(who.map(async i => {
			const m = machines[i], s = models[i].songSlot, g = gs[i];
			if (!this.free(i, s) && !(await m.send({ op: "songClear", s, g, force: true })).ok) return false;
			for (const [k, row] of rows[i].entries()) if (!(await m.send({ op: "rowInsert", s, i: k, row, g })).ok) return false;
			if (name) await m.send({ op: "songRename", s, name: name.slice(0, 14), g });
			return true;
		}));
		for (let n = 0; n < 40 && (who.some(i => Undos(i) === was[i]) || !this.one); n++) await new Promise(r => setTimeout(r, 25));
		const did = who.filter(i => Undos(i) > was[i]);
		if (did.length) { Beats.done("ONE SONG", 0, 0, did, did.map(i => gs[i]), null); const x = Beats.steps[Beats.steps.length - 1]; x.plain = true; x.here = [0, 1].map(Undos); if (from) x.songs = [from, models.map(d => d.songSlot)]; }
		paint(); if (this.one && ok.every(Boolean)) say("ONE SONG FOR BOTH"); return this.one && ok.every(Boolean);
	},
	/* song mode on both at the same moment: into the song each goes at the end of its pattern, so the shorter one hears of it later */
	async mode(on) {
		const c = { op: "seqMode", song: on };
		if (on && !this.count) { say("TAP A PATTERN FIRST"); return; }
		Sync.drop();
		if (!this.both) { await mc().send(c); if (!on) await this.loop([U.mach]); return; }
		const t = models.map(d => d.len * stepMs(d));
		if (on && models.every(d => d.playing && !d.songMode) && Math.abs(t[0] - t[1]) >= 5) { const lead = t[0] > t[1] ? 0 : 1; Sync.wait = { lead, cmd: c }; await machines[lead].send(c); Sync.step(); }
		else await Machine.together(machines.map(m => [m, c]));
		if (!on) await this.loop([0, 1]);
		say(on ? "THE SONG PLAYS" : "THE PATTERN LOOPS");
	},
	/* one pattern again and again: a chain ends too, once the song is off (the machines keep it behind a song) */
	async loop(who) { for (let n = 0; n < 40 && who.some(i => models[i].songMode); n++) await new Promise(ok => setTimeout(ok, 25)); await Sync.unchain(who); },
	/* how often the row on the screen has played: the machine tells steps and rows, not repeats */
	runs: { row: -1, n: 0, step: -1 },
	tick(d, t) {
		const w = this.runs, row = t.playing && d.songMode ? t.songRow : -1;
		if (row !== w.row) Object.assign(w, { row, n: 0, step: -1 }); else if (row >= 0 && t.step < w.step) w.n++;
		w.step = t.step;
		const e = row >= 0 && $(`#page [data-times="${row}"]`); if (e) { const x = this.times(d, row); if (x && e.textContent !== x) e.textContent = x; }
	},
	times(d, k) {
		const r = d.rows[k], w = this.runs; if (this.both && !this.one || !r || r.kind !== "pattern") return "";
		const u = this.one && this.at(k), times = u ? u.times : r.repeats + 1, each = (r.repeats + 1) / times;
		return w.row === k ? `${Math.floor(w.n / each) % times + 1} / ${times}` : `× ${times}`;
	},
	/* l: [[a model, its pattern]] in small */
	bars(l) { const h = Array(8).fill(0); for (const [d, p] of l) { const x = d.pattern(p); if (x) for (const t of x.tracks) for (const q of (d.mm ? t.trig : t.trigs)) if (q < x.length) h[Math.floor(q / x.length * 8)]++; } const top = Math.max(6, ...h); return `<span class="bars">${h.map(v => `<i style="height:${v ? 15 + v / top * 85 : 6}%"></i>`).join("")}</span>`; },
	html() {
		const d = D(), l = this.list(), apart = this.both && !this.one, short = ["Drums", "Synths"];
		const text = r => r.kind === "loop" ? r.target ? `Back to row ${r.target + 1}` : "From the top" : r.kind === "jump" ? `On to row ${r.target + 1}` : "The song stops";
		const silent = (i, r) => Array.from({ length: models[i].tracks }, (_, t) => t).filter(t => i ? Sixteen.muted(r, t) : (r.mutes || []).includes(t)).length;
		const li = ({ r: two }, k) => {
			const here = [0, 1].filter(i => two[i]), q = here.map(i => silent(i, two[i])), off = here.filter((i, j) => q[j] === models[i].tracks), a = here.find(i => !off.includes(i) && !models[i].empty(two[i].pattern)) ?? here[0], r = two[a], t = [];
			if (r.kind === "pattern") {
				for (const i of here) if (i !== a && two[i].pattern !== r.pattern && !off.includes(i) && !models[i].empty(two[i].pattern)) t.push(`${short[i]} ${patName(two[i].pattern)}`);
				for (const i of off) t.push(`No ${short[i].toLowerCase()}`);
				const n = q.reduce((x, y, j) => x + (off.includes(here[j]) ? 0 : y), 0); if (n) t.push(`${n} silent`); if (r.tempo) t.push(`${Math.round(r.tempo)} BPM`);
			}
			const u = apart && here.length > 1 && r.kind === "pattern" ? this.at(k, two) : null, times = u ? "× " + u.times : apart ? "× " + ((r.repeats || 0) + 1) : this.times(d, k);
			return `<div class="swrow" data-row="${k}" data-k="r${k}">${btn("rowDel", k, ico(K.bin), "del c", "Delete row " + (k + 1))}<div class="li${S().row === k ? " on" : ""}" data-row-now="${k}"${U.swiped === String(k) ? ' style="transform:translateX(-88px)"' : ""}>${btn("rowPlay", k, String(k + 1), "num", "Play from row " + (k + 1))}${btn("row", k, r.kind === "pattern" ? `${patName(r.pattern)}${this.bars(here.filter(i => !off.includes(i)).map(i => [models[i], two[i].pattern]))}<span class="tg">${t.map(n => `<em>${n}</em>`).join("")}</span>` : `<u>${text(r)}</u><span class="tm">${r.kind === "loop" ? r.repeats ? "× " + r.repeats : "always" : ""}</span>`, "main", "Edit row " + (k + 1))}${r.kind === "pattern" ? btn("rowTimes", k, `<span data-times="${k}">${times}</span>`, "tm", `How often row ${k + 1} plays`) : ""}</div></div>`;
		};
		const ds = this.both ? models : [d], has = Array.from({ length: 128 }, (_, p) => p).filter(p => ds.some(x => !x.empty(p))), pats = has.length ? has : [d.pat], turn = d.playing && (l.length || d.songMode);
		return `<div class="fill scroll" data-k="rows"><div class="list rows">${l.map(li).join("")}</div>${l.length ? "" : `<p class="hint">A song plays your patterns one after the other. Tap them below in the order you want, or tap New for an empty one with new sounds, or Styles for ready-made parts.</p>`}</div><div class="rw addl fix"><p class="hint">Tap a pattern to add it</p>${turn ? btn("songTurn", "", d.songMode ? "Loop this pattern" : "Go to the song", "q", d.songMode ? "Leave the song: this pattern again and again" : "The song starts when this pattern ends") : ""}</div><div class="hs row fix pats" data-k="pats">${btn("songPart", "", ico(K.plus, 20) + "<span>New</span>", "pt16 plus", "A new empty pattern as the next row")}${btn("styles", "", ico(K.song, 20) + "<span>Styles</span>", "pt16 plus", "Ready-made parts to hear and add")}${pats.map(p => btn("rowOf", p, patName(p) + this.bars(ds.map(x => [x, p])), "pt16" + (p === d.now ? " on" : ""), `Add ${patName(p)} to the song`)).join("")}</div>`;
	},
	/* ---- the songs to choose from ---- */
	/* song s of the list: what it is called and how long it is; null: nothing in it on either */
	about(s) {
		const who = this.both && s < 24 ? [0, 1] : [s < 24 ? U.mach : 0], r = who.map(i => this.rows(i, s) || []); if (r.every(x => !x.length)) return null;
		const name = who.map(i => this.named(models[i].d.songs[s])).find(Boolean) || "Song " + (s + 1), w = who.map((i, j) => this.walk(i, r[j])), a = w.reduce((m, x, j) => x.end > w[m].end ? j : m, 0);
		let sec = 0, bpm = Sync.bpm && U.sync ? Sync.bpm : D().bpm; for (const x of w[a].spans) { if (x.r.tempo) bpm = x.r.tempo; sec += (x.end - x.t) / 24 * 60 / bpm; }
		return { name, time: `${Math.floor(Math.round(sec) / 60)}:${String(Math.round(sec) % 60).padStart(2, "0")}` };
	},
	library() {
		const d = D(), now = d.songSlot, top = U.mach && !this.both ? 24 : 32, l = Array.from({ length: top }, (_, s) => [s, this.about(s)]).filter(([s, x]) => x || s === now || U.allSongs);
		const tools = keys4([["songName", K.pen, "Rename"], ["songCopy", K.copy, "Copy"], ["songPaste", K.paste, "Paste"], ["songClear", K.bin, "Clear"]]);
		return ["Songs", btn("songNew", "", ico(K.plus, 18) + "New song", "op on") + `<div class="scroll lib" data-k="lib">${l.map(([s, x]) => `<div class="song${s === now ? " on" : ""}">${btn("songTo", s, `<span class="num">${s + 1}</span><b>${esc(x ? x.name : "Empty")}</b><i>${x ? x.time : ""}</i>`, "", `${x ? x.name : "Empty song"}, number ${s + 1}${s === now ? ", open" : ""}`, `aria-pressed="${s === now}"`)}${s === now ? tools : ""}</div>`).join("")}</div>` + btn("allSongs", "", U.allSongs ? "Only the songs in use" : "Show the empty numbers too", "op")];
	},
	/* the sheet of a row that both machines have */
	sheet(k) {
		const u = this.at(k), who = U.rowWho ?? 2, p = who === 1 ? u.p[1] : u.p[who === 0 ? 0 : U.mach];
		const mutes = i => `<div class="g4" style="grid-template-columns:repeat(4,minmax(0,1fr))">${Tracks.of(i).map(t => { const on = i ? Sixteen.muted(u.r[1], t) : (u.r[0].mutes || []).includes(t); return btn("rowMute2", i + "." + t, esc(models[i].title(t)), "op" + (on ? " on" : ""), `${NAMES[i]} track ${t + 1} silent`, `aria-pressed="${on}" style="height:38px"`); }).join("")}</div>`;
		const grid = btn("rowGrid", "", who === 2 && u.p[0] !== u.p[1] ? u.p.map(patName).join(" ") : patName(p), "op gridk", "Choose the pattern");
		if (!U.rowMore) return `<h3>Pattern</h3><div class="keys">${grid}</div><div class="lns sl">${ln("z.stimes", { n: "How often it plays" })}</div>`;
		return seg("rowWho", [[2, "Both"], [0, "Drums"], [1, "Synths"]], who, "sm") + `<div class="keys">${[-16, -1].map(n => btn("rowPat", n, n === -16 ? "− bank" : "−1", "op")).join("")}${grid}${[1, 16].map(n => btn("rowPat", n, n === 16 ? "+ bank" : "+1", "op")).join("")}</div><div class="lns sl three">${ln("z.stimes", { n: "Times" })}${ln("z.ssteps", { n: "Steps" })}${ln("z.stempo", { n: "Tempo" })}${who ? ln("z.snotes", { n: "Notes" }) : ""}</div><h3>Silent drums</h3>${mutes(0)}<h3>Silent synths</h3>${mutes(1)}`;
	},
	field: {
		stimes: () => { const k = S().row, u = Song.at(k); return { name: "TIMES", get: () => (Song.at(k) || u).times, set: (v, g) => Song.turn(k, { ...Song.at(k), times: v }, g), fmt: v => "× " + v, min: 1, max: Song.most(u), k: .12, quick: [1, 2, 4, 8, 16] }; },
		ssteps: () => { const k = S().row, u = Song.at(k), t = Song.tps(U.mach, u.p[U.mach]), top = Math.max(u.unit, ...u.p.map((p, i) => Song.full(i, p))) / t; return { name: "STEPS", get: () => Math.round((Song.at(k) || u).unit / t), set: (v, g) => Song.turn(k, { ...Song.at(k), unit: v * t }, g), fmt: String, min: 1, max: Math.max(2, Math.round(top)) }; },
		snotes: () => { const k = S().row; return { name: "TRANSPOSE", signed: true, get: () => (models[1].rows[k] || {}).transpose || 0, set: (v, g) => machines[1].turn("row", { op: "rowSet", s: models[1].songSlot, i: k, row: { ...models[1].rows[k], transpose: v }, ...(g ? { g } : {}) }), fmt: v => (v > 0 ? "+" : "") + v, min: -24, max: 24 }; },
		stempo: () => { const k = S().row, u = Song.at(k); return { name: "TEMPO", get: () => { const x = (Song.at(k) || u).tempo; return x ? Math.round(x) : 29; }, set: (v, g) => { g = g || mc().gesture(); if (v >= 30) Song.first(k, g); else Song.back(k, g); return Song.turn(k, { ...Song.at(k), tempo: v < 30 ? null : v }, g); }, start: Song.start, keep: 29, fmt: v => v < 30 ? "KEEP" : v + " BPM", min: 29, max: 300 }; }
	}
};
{
	const one = Object.fromEntries(["rowUp", "rowDel", "rowPat", "rowKind", "rowPaste", "rowCopy", "songTo", "songClear", "songCopy", "songPaste", "songName"].map(n => [n, Acts[n]]));
	const rowOpen = Acts.row, whole = run => v => Song.both && !Song.one ? Song.join(() => run(v)) : run(v);
	/* a change of a row; of two songs that differ it makes one before */
	const both = (name, run) => { Acts[name] = whole(v => Song.one ? run(v) : one[name](v)); };
	/* the whole song of each */
	const each = (name, run) => { Acts[name] = v => Song.both ? run(v) : one[name](v); };
	Object.assign(Acts, {
		songMode(v) { return Song.mode(v === "1"); }, songTurn() { return Song.mode(!D().songMode); }, songNew() { return Song.fresh(); }, songPart: whole(() => Song.part()), songGo() { return Song.go(); }, rowTimes: whole(v => { S().row = +v; Acts.openVal(Song.one ? "z.stimes" : "z.rtimes"); }), rowMore() { U.rowMore = !U.rowMore; paint(); }, rowOf: whole(v => Song.add(+v)), rowAdd: whole(() => Song.add(D().pat)), rowWho(v) { U.rowWho = +v; paint(); }, rowPlay(v) { return Song.from(+v); },
		row(v) { if (U.swiped !== "") { U.swiped = ""; shown.delete("#page"); paint(); return; } return whole(() => rowOpen(v))(v); },
		songLoop: whole(() => { U.menu = false; const d = D(), n = d.rows.length, l = d.rows[n - 1]; if (!n) { say("TAP A PATTERN FIRST"); return; } const off = l.kind === "loop", c = i => off ? { op: "rowDelete", i: n - 1 } : { op: "rowInsert", i: n, row: Song.blank(i, { kind: "loop", target: 0, repeats: 0 }) }; return (Song.one ? Song.write("LOOP", c) : mc().send({ ...c(U.mach), s: d.songSlot }).then(r => r.ok)).then(ok => { if (ok) say(off ? "THE SONG ENDS" : "THE SONG STARTS AGAIN AT ITS END"); paint(); }); }),
		rowMute2(v) { const [i, t] = v.split(".").map(Number), k = S().row, r = models[i].rows[k]; machines[i].send({ op: "rowSet", s: models[i].songSlot, i: k, row: i ? Sixteen.mute(r, t) : { ...r, mutes: r.mutes.includes(t) ? r.mutes.filter(x => x !== t) : [...r.mutes, t].sort((a, b) => a - b) } }).then(paint); }
	});
	both("rowUp", v => { if (+v > 0) Song.write("SONG ROW", () => ({ op: "rowMove", from: +v, to: +v - 1 })).then(() => { S().row = +v - 1; paint(); }); });
	both("rowDel", v => { U.swiped = ""; U.sheet = ""; Song.write("SONG ROW", () => ({ op: "rowDelete", i: +v })).then(() => { shown.delete("#page"); say("ROW DELETED. UNDO BRINGS IT BACK"); paint(); }); });
	both("rowPat", v => { const k = S().row, u = Song.at(k), who = U.rowWho ?? 2, p = u.p.map((x, i) => who === 2 ? clamp(u.p[U.mach] + +v, 0, 127) : who === i ? clamp(x + +v, 0, 127) : x), n = { ...u, p, unit: Song.unit(p) }; Song.turn(k, { ...n, times: Math.min(u.times, Song.most(n)) }); });
	both("rowKind", v => { const k = S().row, r = D().rows[k]; if (r.kind === v) return; const p = D().pat; if (v === "pattern") Song.turn(k, { p: [p, p], unit: Song.unit([p, p]), times: 1, tempo: null }); else Song.turn(k, { kind: v, target: v === "loop" ? Math.max(0, k - 1) : v === "jump" ? k + 1 : k, repeats: v === "loop" ? 1 : 0 }); });
	both("rowCopy", () => Promise.all(machines.map((m, i) => m.send({ op: "copyRow", s: models[i].songSlot, i: S().row }))).then(() => say("ROW COPIED")));
	both("rowPaste", () => Song.write("SONG ROW", () => ({ op: "pasteRow", i: S().row })).then(ok => { if (ok) say("ROW PASTED"); paint(); }));
	/* in sync a song's number is one for both, whatever the two songs hold: an empty number is one song at once. The Machinedrum has eight more */
	Acts.songTo = async v => { const s = +v; if (!Song.both || s >= 24) { one.songTo(v); return; } if (models.every(d => s === d.songSlot)) return;
		const on = D().playing; if (models.some(d => d.playing)) await transport(false); if (!await Song.still()) { say("STOP FIRST"); return; }
		if (await Song.load(s)) { U.song = "rows"; paint(); say(Song.count ? Song.name().toUpperCase() : "EMPTY SONG"); if (on && Song.count) await Song.go(); } };
	each("songClear", () => Song.write("SONG", () => ({ op: "songClear", force: true })).then(() => { U.sheet = ""; say("SONG CLEARED. UNDO BRINGS IT BACK"); paint(); }));
	each("songCopy", () => Promise.all(machines.map((m, i) => m.send({ op: "songCopy", s: models[i].songSlot }))).then(() => say("SONG COPIED")));
	each("songPaste", () => Song.write("SONG", () => ({ op: "songPaste", force: true })).then(ok => { if (ok) say("SONG PASTED. UNDO TAKES IT BACK"); paint(); }));
	each("songName", () => Tools.askName("Name of the song", (/^Song \d+$/.test(Song.name()) ? "" : Song.name()).slice(0, 14), 14, U.sheet, name => Song.write("SONG NAME", () => ({ op: "songRename", name })).then(() => say("SONG " + name))));
}
