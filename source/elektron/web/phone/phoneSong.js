"use strict";
/* The phone version: one song for both machines. In sync the Song page is one list: each row is written to both machines' songs
   at the same place, both go into song mode together, and one Undo takes a row back on both. The longer pattern of a row counts,
   the shorter one repeats under it. Two songs that differ (one was changed alone, or on a computer) are shown as they are, the
   machine in front's, with a key for each, until "One song for both" in the menu is pressed: nothing is repaired without a word. */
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
	at(k) {
		const r = models.map(d => d.rows[k]); if (!r[0] || r[0].kind !== "pattern") return null;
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
		const p = u.p[i], tps = this.tps(i, p), full = this.full(i, p), old = u.r && u.r[i];
		let t = Math.max(tps, Math.floor(Math.min(full, u.unit) / tps) * tps); while (t > tps && u.unit % t) t -= tps;
		const n = t / tps, repeats = clamp(Math.round(u.unit / t * u.times) - 1, 0, 63), r = { ...Pages.newRow(p, models[i]), ...(old && old.kind === "pattern" ? old : {}), pattern: p, repeats, tempo: u.tempo };
		return i ? { ...r, offset: 0, length: n } : { ...r, start: 0, end: n };
	},
	/* the most times that both machines can count */
	most(u) { return Math.max(1, Math.min(...[0, 1].map(i => { const r = this.row(i, { ...u, times: 1 }); return Math.floor(64 / (r.repeats + 1)); }))); },
	blank(i, r) { return i ? { ...Pages.newRow(models[1].now, models[1]), kind: r.kind, pattern: 254, length: 0, target: r.target || 0, repeats: r.repeats || 0 } : r.kind === "halt" ? { kind: "halt" } : { kind: r.kind, target: r.target, ...(r.kind === "loop" ? { repeats: r.repeats || 0 } : {}) }; },
	/* what the song on the screen is called; the machines fill a name nobody gave with other signs */
	name() { const d = D(), x = d.song && d.song.name || "", n = /^[?\0]/.test(x) ? "" : x.replace(/[^ -~]/g, "").trim(); return n || "Song " + (d.songSlot + 1); },
	get loops() { const l = D().rows[D().rows.length - 1]; return !!l && l.kind === "loop"; },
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
	/* the song from its first row, or one pattern again */
	async go() {
		const on = !D().songMode; await this.mode(on); if (!on || D().playing) return;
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
	/* the song that is on the screen for both. A song of the other machine is never written over without a question: it takes the same
	   number there when that is empty, else it asks: both to an empty number, or in the place of the other one */
	async same(sure) {
		const a = U.mach, o = 1 - a, s = models[a].songSlot, stopped = await this.still();
		if (sure || this.free(o, models[o].songSlot)) return this.fill([o]);
		if (this.free(o, s)) { if (!stopped) { say("STOP FIRST"); return; } if (await this.load(s, [o])) return this.fill([o]); return; }
		const empty = stopped ? Array.from({ length: 24 }, (_, n) => n).find(n => this.free(0, n) && this.free(1, n)) : undefined, n = this.rows(o, models[o].songSlot);
		U.before = ""; U.asker = machines[a];
		U.ask = { title: "One song for both", message: `Song ${models[o].songSlot + 1} of the ${KINDS[o]} has ${n ? n.length : "its own"} ${n && n.length === 1 ? "row" : "rows"}.`, alternatives: empty == null ? [] : [{ label: `Keep it: both go on in song ${empty + 1}` }], confirm: "Replace it",
			run: async v => { if (v < 0) return this.same(true); const rows = models[a].rows.map(r => ({ ...r })), name = (models[a].song.name || "").trim(), from = models.map(d => d.songSlot); if (await this.load(empty)) await this.fill([a, o], rows, name, from); } };
		U.sheet = "ask"; paint();
	},
	/* those rows into the songs of these machines, as one step for Undo wherever it is pressed; from: the songs they came from, Undo
	   goes back to them */
	async fill(who, rows = models[U.mach].rows.map(r => ({ ...r })), name = "", from = null) {
		const a = U.mach, gs = machines.map(m => m.gesture()), was = [0, 1].map(Undos);
		const ok = await Promise.all(who.map(async i => {
			const m = machines[i], s = models[i].songSlot, g = gs[i];
			if (!this.free(i, s) && !(await m.send({ op: "songClear", s, g, force: true })).ok) return false;
			for (const [k, r] of rows.entries()) {
				const row = i === a ? r : r.kind !== "pattern" ? this.blank(i, r) : this.row(i, { p: [r.pattern, r.pattern], unit: this.once(a, r), times: r.repeats + 1, tempo: r.tempo || null });
				if (!(await m.send({ op: "rowInsert", s, i: k, row, g })).ok) return false;
			}
			if (name && i === a) await m.send({ op: "songRename", s, name, g });
			return true;
		}));
		for (let n = 0; n < 40 && who.some(i => Undos(i) === was[i]); n++) await new Promise(r => setTimeout(r, 25));
		const did = who.filter(i => Undos(i) > was[i]);
		if (did.length) { Beats.done("ONE SONG", 0, 0, did, did.map(i => gs[i]), null); const x = Beats.steps[Beats.steps.length - 1]; x.plain = true; x.here = [0, 1].map(Undos); if (from) x.songs = [from, models.map(d => d.songSlot)]; }
		paint(); if (ok.every(Boolean)) say(this.one ? "ONE SONG FOR BOTH" : "NOT EVERY ROW FITS BOTH");
	},
	/* song mode on both at the same moment: into the song each goes at the end of its pattern, so the shorter one hears of it later */
	async mode(on) {
		const c = { op: "seqMode", song: on };
		if (on && !D().rows.length) { say("TAP A PATTERN FIRST"); return; }
		Sync.drop();
		if (!this.both) { await mc().send(c); if (!on) await this.loop([U.mach]); return; }
		const t = models.map(d => d.len * stepMs(d));
		if (on && models.every(d => d.playing && !d.songMode) && Math.abs(t[0] - t[1]) >= 5) { const lead = t[0] > t[1] ? 0 : 1; Sync.wait = { lead, cmd: c }; await machines[lead].send(c); Sync.step(); }
		else await Machine.together(machines.map(m => [m, c]));
		if (!on) await this.loop([0, 1]);
		say(on ? "THE SONG PLAYS ON BOTH" : "THE PATTERN LOOPS");
	},
	/* one pattern again and again: a chain ends too, once the song is off (the machines keep it behind a song) */
	async loop(who) { for (let n = 0; n < 40 && who.some(i => models[i].songMode); n++) await new Promise(ok => setTimeout(ok, 25)); await Sync.unchain(who); },
	/* how often the row on the screen has played: the machine tells steps and rows, not repeats */
	runs: { row: -1, n: 0, step: -1 },
	tick(d, t) {
		const w = this.runs, row = t.playing && d.songMode ? t.songRow : -1;
		if (row !== w.row) Object.assign(w, { row, n: 0, step: -1 }); else if (row >= 0 && t.step < w.step) w.n++;
		w.step = t.step;
		const e = row >= 0 && $(`#page [data-times="${row}"]`); if (e) { const x = this.count(d, row); if (x && e.textContent !== x) e.textContent = x; }
	},
	count(d, k) {
		const r = d.rows[k], w = this.runs; if (!r || r.kind !== "pattern") return "";
		const u = this.one && this.at(k), times = u ? u.times : r.repeats + 1, each = (r.repeats + 1) / times;
		return w.row === k ? `${Math.floor(w.n / each) % times + 1} / ${times}` : `× ${times}`;
	},
	bars(ds, p) { const h = Array(8).fill(0); for (const d of ds) { const x = d.pattern(p); if (x) for (const t of x.tracks) for (const q of (d.mm ? t.trig : t.trigs)) if (q < x.length) h[Math.floor(q / x.length * 8)]++; } const top = Math.max(6, ...h); return `<span class="bars">${h.map(v => `<i style="height:${v ? 15 + v / top * 85 : 6}%"></i>`).join("")}</span>`; },
	html() {
		const d = D(), one = this.one, rows = d.rows, ds = one ? models : [d], now = d.playing && d.songMode && d.d.telemetry ? d.d.telemetry.songRow : -1, o = 1 - U.mach, short = ["Drums", "Synths"];
		const text = r => r.kind === "loop" ? r.target ? `Back to row ${r.target + 1}` : "From the top" : r.kind === "jump" ? `On to row ${r.target + 1}` : "The song stops";
		const tags = (r, k) => { const x = one && models[o].rows[k], t = []; if (x && x.pattern !== r.pattern && !models[o].empty(x.pattern)) t.push(`${short[o]} ${patName(x.pattern)}`); const silent = (i, y) => Array.from({ length: models[i].tracks }, (_, t1) => t1).filter(t1 => i ? Sixteen.muted(y, t1) : (y.mutes || []).includes(t1)).length, q = silent(U.mach, r) + (x ? silent(o, x) : 0); if (q) t.push(`${q} silent`); if (r.tempo) t.push(`${Math.round(r.tempo)} BPM`); return t.map(n => `<em>${n}</em>`).join(""); };
		const li = (r, k) => `<div class="swrow" data-row="${k}" data-k="r${k}">${btn("rowDel", k, ico(K.bin), "del c", "Delete row " + (k + 1))}<div class="li${S().row === k ? " on" : ""}" data-row-now="${k}"${U.swiped === String(k) ? ' style="transform:translateX(-88px)"' : ""}>${btn("rowPlay", k, String(k + 1), "num", "Play from row " + (k + 1))}${btn("row", k, r.kind === "pattern" ? `${patName(r.pattern)}${this.bars(ds, r.pattern)}<span class="tg">${tags(r, k)}</span>` : `<u>${text(r)}</u><span class="tm">${r.kind === "loop" ? r.repeats ? "× " + r.repeats : "always" : ""}</span>`, "main", "Edit row " + (k + 1))}${r.kind === "pattern" ? btn("rowTimes", k, `<span data-times="${k}">${this.count(d, k)}</span>`, "tm", `How often row ${k + 1} plays`) : ""}</div></div>`;
		const has = Array.from({ length: 128 }, (_, p) => p).filter(p => (this.both ? models : [d]).some(x => !x.empty(p))), list = has.length ? has : [d.pat];
		return `<div class="rw r fix">${btn("songNew", "", ico(K.plus, 18) + "New song", "q")}${btn("sheet", "songs", ico(K.open, 18) + "Open", "q", "Open another song")}${btn("songName", "", ico(K.pen, 18) + "Name", "q", "Name this song")}</div>${this.both && !one ? seg("songOf", [[0, "Drum song"], [1, "Synth song"]], U.mach, "sm") : ""}<div class="fill scroll" data-k="rows"><div class="list rows">${rows.map(li).join("")}</div>${rows.length ? "" : `<p class="hint">A song plays your patterns one after the other. Tap them below in the order you want, or tap New for an empty one with new sounds.</p>`}</div><p class="hint fix">Tap a pattern to add it</p><div class="hs row fix pats" data-k="pats">${btn("songPart", "", ico(K.plus, 20) + "<span>New</span>", "pt16 plus", "A new empty pattern as the next row")}${list.map(p => btn("rowOf", p, patName(p) + this.bars(this.both ? models : [d], p), "pt16" + (p === d.now ? " on" : ""), `Add ${patName(p)} to the song`)).join("")}</div>`;
	},
	/* the sheet of a row that both machines have */
	sheet(k) {
		const u = this.at(k), who = U.rowWho ?? 2, p = who === 1 ? u.p[1] : u.p[who === 0 ? 0 : U.mach];
		const mutes = i => `<div class="g4" style="grid-template-columns:repeat(4,minmax(0,1fr))">${Tracks.of(i).map(t => { const on = i ? Sixteen.muted(u.r[1], t) : (u.r[0].mutes || []).includes(t); return btn("rowMute2", i + "." + t, esc(models[i].title(t)), "op" + (on ? " on" : ""), `${NAMES[i]} track ${t + 1} silent`, `aria-pressed="${on}" style="height:38px"`); }).join("")}</div>`;
		const grid = btn("rowGrid", "", who === 2 && u.p[0] !== u.p[1] ? u.p.map(patName).join(" ") : patName(p), "op gridk", "Choose the pattern");
		if (!U.rowMore) return `<h3>Pattern</h3><div class="keys">${grid}</div><div class="lns sl">${ln("z.stimes", { n: "How often it plays" })}</div>`;
		return seg("rowWho", [[2, "Both"], [0, "Drums"], [1, "Synths"]], who, "sm") + `<div class="keys">${[-16, -1].map(n => btn("rowPat", n, n === -16 ? "− bank" : "−1", "op")).join("")}${grid}${[1, 16].map(n => btn("rowPat", n, n === 16 ? "+ bank" : "+1", "op")).join("")}</div><div class="lns sl three">${ln("z.stimes", { n: "Times" })}${ln("z.ssteps", { n: "Steps" })}${ln("z.stempo", { n: "Tempo" })}</div><h3>Silent drums</h3>${mutes(0)}<h3>Silent synths</h3>${mutes(1)}`;
	},
	field: {
		stimes: () => { const k = S().row, u = Song.at(k); return { name: "TIMES", get: () => (Song.at(k) || u).times, set: (v, g) => Song.turn(k, { ...Song.at(k), times: v }, g), fmt: v => "× " + v, min: 1, max: Song.most(u), k: .12, quick: [1, 2, 4, 8, 16] }; },
		ssteps: () => { const k = S().row, u = Song.at(k), t = Song.tps(U.mach, u.p[U.mach]), top = Math.max(u.unit, ...u.p.map((p, i) => Song.full(i, p))) / t; return { name: "STEPS", get: () => Math.round((Song.at(k) || u).unit / t), set: (v, g) => Song.turn(k, { ...Song.at(k), unit: v * t }, g), fmt: String, min: 1, max: Math.max(2, Math.round(top)) }; },
		stempo: () => { const k = S().row, u = Song.at(k); return { name: "TEMPO", get: () => { const x = (Song.at(k) || u).tempo; return x ? Math.round(x) : 29; }, set: (v, g) => { g = g || mc().gesture(); if (v >= 30) Song.first(k, g); else Song.back(k, g); return Song.turn(k, { ...Song.at(k), tempo: v < 30 ? null : v }, g); }, start: Song.start, keep: 29, fmt: v => v < 30 ? "KEEP" : v + " BPM", min: 29, max: 300 }; }
	}
};
{
	const one = Object.fromEntries(["rowPlay", "rowUp", "rowDel", "rowPat", "rowKind", "rowPaste", "rowCopy", "songTo", "songClear", "songCopy", "songPaste", "songName"].map(n => [n, Acts[n]]));
	const both = (name, run) => { Acts[name] = v => Song.one ? run(v) : one[name](v); };
	Object.assign(Acts, {
		songMode(v) { return Song.mode(v === "1"); }, songSame() { U.menu = false; paint(); return Song.same(); }, songOf(v) { if (+v !== U.mach) Tracks.choose(+v, U.ms[+v].tr).row = -1; U.swiped = ""; paint(); }, songNew() { return Song.fresh(); }, songPart() { return Song.part(); }, songGo() { return Song.go(); }, rowTimes(v) { S().row = +v; Acts.openVal(Song.one ? "z.stimes" : "z.rtimes"); }, rowMore() { U.rowMore = !U.rowMore; paint(); }, rowOf(v) { return Song.add(+v); }, rowAdd() { return Song.add(D().pat); }, rowWho(v) { U.rowWho = +v; paint(); },
		songLoop() { U.menu = false; const d = D(), n = d.rows.length, l = d.rows[n - 1]; if (!n) { say("TAP A PATTERN FIRST"); return; } const off = l.kind === "loop", c = i => off ? { op: "rowDelete", i: n - 1 } : { op: "rowInsert", i: n, row: Song.blank(i, { kind: "loop", target: 0, repeats: 0 }) }; return (Song.one ? Song.write("LOOP", c) : mc().send({ ...c(U.mach), s: d.songSlot }).then(r => r.ok)).then(ok => { if (ok) say(off ? "THE SONG ENDS" : "THE SONG STARTS AGAIN AT ITS END"); paint(); }); },
		rowMute2(v) { const [i, t] = v.split(".").map(Number), k = S().row, r = models[i].rows[k]; machines[i].send({ op: "rowSet", s: models[i].songSlot, i: k, row: i ? Sixteen.mute(r, t) : { ...r, mutes: r.mutes.includes(t) ? r.mutes.filter(x => x !== t) : [...r.mutes, t].sort((a, b) => a - b) } }).then(paint); }
	});
	both("rowUp", v => { if (+v > 0) Song.write("SONG ROW", () => ({ op: "rowMove", from: +v, to: +v - 1 })).then(() => { S().row = +v - 1; paint(); }); });
	both("rowDel", v => { U.swiped = ""; U.sheet = ""; Song.write("SONG ROW", () => ({ op: "rowDelete", i: +v })).then(() => { shown.delete("#page"); say("ROW DELETED. UNDO BRINGS IT BACK"); paint(); }); });
	both("rowPat", v => { const k = S().row, u = Song.at(k), who = U.rowWho ?? 2, p = u.p.map((x, i) => who === 2 ? clamp(u.p[U.mach] + +v, 0, 127) : who === i ? clamp(x + +v, 0, 127) : x), n = { ...u, p, unit: Song.unit(p) }; Song.turn(k, { ...n, times: Math.min(u.times, Song.most(n)) }); });
	both("rowKind", v => { const k = S().row, r = D().rows[k]; if (r.kind === v) return; const p = D().pat; if (v === "pattern") Song.turn(k, { p: [p, p], unit: Song.unit([p, p]), times: 1, tempo: null }); else Song.turn(k, { kind: v, target: v === "loop" ? Math.max(0, k - 1) : v === "jump" ? k + 1 : k, repeats: v === "loop" ? 1 : 0 }); });
	both("rowCopy", () => Promise.all(machines.map((m, i) => m.send({ op: "copyRow", s: models[i].songSlot, i: S().row }))).then(() => say("ROW COPIED")));
	both("rowPaste", () => Song.write("SONG ROW", () => ({ op: "pasteRow", i: S().row })).then(ok => { if (ok) say("ROW PASTED"); paint(); }));
	/* in sync a song's number is one for both, whatever the two songs hold: an empty number is one song at once. The Machinedrum has eight more */
	Acts.songTo = async v => { const s = +v; if (!Song.both || s >= 24) { one.songTo(v); return; } if (models.every(d => s === d.songSlot)) return; if (!await Song.still()) { say("STOP FIRST"); return; } if (await Song.load(s)) say("SONG " + (s + 1)); };
	both("songClear", () => Song.write("SONG", () => ({ op: "songClear", force: true })).then(() => { U.sheet = ""; say("SONG CLEARED. UNDO BRINGS IT BACK"); paint(); }));
	both("songCopy", () => Promise.all(machines.map((m, i) => m.send({ op: "songCopy", s: models[i].songSlot }))).then(() => say("SONG COPIED")));
	both("songPaste", () => Song.write("SONG", () => ({ op: "songPaste", force: true })).then(ok => { if (ok) say("SONG PASTED. UNDO TAKES IT BACK"); paint(); }));
	both("songName", () => Tools.askName("Name of the song", (D().song.name || "").trim(), 14, U.sheet, name => Song.write("SONG NAME", () => ({ op: "songRename", name })).then(() => say("SONG " + name))));
}
