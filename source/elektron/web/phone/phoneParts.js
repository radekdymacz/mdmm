"use strict";
/* The phone version: ready-made parts for the song (the music is in phoneStyles.js). A tap on a part plays it from an empty pattern,
   another tap puts the next part into the same place, Add keeps it there as the song's next row, and closing the sheet takes back what
   was only heard. What a part needs (pattern, kit, row) is one Undo step; the parts of a style share one kit. */
const Parts = {
	id: Styles.list[0].id, now: null, added: {}, busy: false, ours: false,
	get style() { return Styles.of(this.id); },
	/* the kit that a part of this style brought before, on each machine */
	kits(s, who) { const k = who.map(i => { const l = models[i].d.kits; return Object.keys(l).map(Number).find(n => l[n].name.trim() === s.kit && !models[i].kitEmpty(n)); }); return k.every(x => x != null) ? k : null; },
	/* an empty pattern and, for a style's first part, an empty kit each; null: none left */
	async place(s, n = 1) {
		if (!await Beats.noSong()) return null;
		const who = Beats.who, from = D().now; if (!await Beats.read(who)) { say("STILL READING. TRY AGAIN"); return null; }
		const ps = []; for (let p = from; ps.length < n;) { p = Beats.freePattern(who, p); if (p == null || ps.includes(p)) { say("NO EMPTY PATTERN LEFT"); return null; } ps.push(p); }
		const had = this.kits(s, who), k = had ? null : who.map(i => Beats.freeKit(i)); if (k && k.some(x => x == null)) { say("NO EMPTY KIT LEFT"); return null; }
		/* the kit that plays is left: its changes are kept in it, and the display says so */
		const saved = who.filter(i => models[i].edited), was = who.map(Undos); await Promise.all(saved.map(i => machines[i].send({ op: "saveKit" })));
		if (k) who.forEach((i, j) => Tracks.forget(i, k[j]));
		return { style: s.id, ps, p: ps[0], k, kit: had || k, from, who, g: who.map(i => machines[i].gesture()), old: who.map(i => models[i].kit), empty: !Song.count, was, saved: saved.map(i => `${i ? "SYNTH" : "DRUM"} KIT ${models[i].kit + 1}`) };
	},
	/* part into the place. The first one opens the Undo step, the others go into the same */
	async put(b, s, part, p = b.p) {
		const ok = await Styles.write(p, b.open ? null : b.k, s, part, b.who, b.g, b.kit); if (!ok) { await this.fail(b); return false; }
		if (!b.open) { b.open = true; if (b.empty) await this.tempo(b, s.bpm); Beats.done("STYLE", b.from, b.p, b.who, b.g, b.old); b.step = Beats.steps[Beats.steps.length - 1]; } else Beats.grew();
		b.part = part; await Beats.landed(b.who, p, b.kit); return true;
	},
	/* something was refused: what landed, on one machine or both, goes again */
	async fail(b) {
		for (let n = 0, last = ""; n < 20; n++) { const x = b.who.map(Undos).join(); if (n > 5 && x === last) break; last = x; await new Promise(ok => setTimeout(ok, 50)); }
		if (b.step) Beats.grew();
		else {
			const j = b.who.map((_, n) => n).filter(n => Undos(b.who[n]) > b.was[n]), of = l => j.map(n => l[n]);
			if (j.length) { Beats.done("STYLE", b.from, b.p, of(b.who), of(b.g), of(b.old)); b.step = Beats.steps[Beats.steps.length - 1]; }
		}
		await this.stop(); this.now = b; await this.back(); say("THIS PART DOESN'T FIT HERE. NOTHING ADDED");
	},
	/* said once: the changed kits that were saved on the way */
	kept(b) { const l = b.saved.splice(0); return l.length ? `. ${l.join(" AND ")} SAVED` : ""; },
	/* an empty song takes the style's tempo; else the parts follow the song */
	async tempo(b, bpm) { if (U.sync) { Sync.bpm = bpm; Sync.hold = performance.now() + 700; } await Promise.all(b.who.map((i, j) => machines[i].send({ op: "tempo", bpm, g: b.g[j] }))); },
	async rows(b, s, l) {
		for (const [p, times] of l) {
			const k = Song.end(D()), u = { p: [p, p], unit: Song.unit([p, p]), times, tempo: b.empty && !Song.count ? s.bpm : null };
			const r = await Promise.all(b.who.map((i, j) => machines[i].send({ op: "rowInsert", s: models[i].songSlot, i: k, row: Song.row(i, u), g: b.g[j] }))); if (!r.every(x => x.ok)) return false;
			for (let n = 0; n < 40 && b.who.some(i => models[i].rows.length <= k); n++) await new Promise(ok => setTimeout(ok, 10));
			S().row = k;
		}
		Beats.grew(); return true;
	},
	async run(job) { if (this.busy) return; this.busy = true; paint(); try { await job(); } finally { this.busy = false; paint(); } },
	async stop() { if (models.some(d => d.playing)) await transport(false); await Song.still(); },
	hear(part) {
		return this.run(async () => {
			const s = this.style, same = this.now && this.now.part === part && this.now.style === s.id, on = models.some(d => d.playing);
			await this.stop(); if (same && on) return;
			if (!same) { if (this.now && this.now.style !== s.id) await this.back(); const b = this.now || await this.place(s); if (!b || !await this.put(b, s, part)) return; this.now = b; }
			const b = this.now; if (D().now !== b.p) { await Sync.pattern(b.p, true); await Beats.arrive(b.who, b.p, b.kit); }
			if (U.sheet !== "styles") { await this.back(); return; }
			this.ours = true; await transport(true); say(`${s.name} ${Styles.NAMES[part]}`.toUpperCase() + this.kept(b));
		});
	},
	add(part) {
		return this.run(async () => {
			const s = this.style, key = s.id + "." + part, name = Styles.NAMES[part].toUpperCase(), p = this.added[key];
			if (!this.now && p != null && !models.every(d => d.empty(p))) { await Song.add(p); say(`${name} IS ROW ${S().row + 1}`); return; }	/* once more */
			if (this.now && this.now.style !== s.id) { await this.stop(); await this.back(); }
			const b = this.now || await this.place(s); if (!b || b.part !== part && !await this.put(b, s, part)) return;
			this.now = null; if (!await this.rows(b, s, [[b.p, 1]])) { await this.fail(b); return; }
			this.added[key] = b.p; say(`${name} IS ROW ${S().row + 1}` + this.kept(b));
		});
	},
	/* every part in the order of a whole song */
	all() {
		return this.run(async () => {
			const s = this.style, l = [...new Set(s.song.map(x => x[0]))]; await this.stop(); await this.back();
			const b = await this.place(s, l.length); if (!b) return;
			say("ADDING THE SONG", true);
			for (const [i, part] of l.entries()) if (!await this.put(b, s, part, b.ps[i])) return;
			if (!await this.rows(b, s, s.song.map(([part, times]) => [b.ps[l.indexOf(part)], times]))) { await this.fail(b); return; }
			this.ours = false; await Sync.pattern(b.p, true); await Beats.arrive(b.who, b.p, b.kit);
			S().row = -1; U.sheet = ""; say(`${s.name.toUpperCase()}: ${s.song.length} ROWS. TAP PLAY` + this.kept(b));
		});
	},
	/* what was only heard goes again */
	async back() {
		const b = this.now; this.now = null; if (!b || !b.step || Beats.steps[Beats.steps.length - 1] !== b.step) return;
		Beats.undo(b.step.who[0]); for (let n = 0; n < 200 && Beats.backing; n++) await new Promise(ok => setTimeout(ok, 25));
		Lcd.clear();
	},
	/* the sheet is closed */
	async leave() { const mine = this.ours; this.ours = false; if (this.busy) return; if (mine) await this.stop(); await this.back(); paint(); }
};
Tools.sheets.styles = () => {
	const s = Parts.style, b = Parts.now, on = models.some(d => d.playing), here = part => b && b.style === s.id && b.part === part, steps = (n => n % 16 ? `${n} steps` : n === 16 ? "1 bar" : `${n / 16} bars`);
	return ["Styles", seg("style", Styles.list.map(x => [x.id, x.name]), s.id) + `<div class="scroll lib" data-k="parts">${Object.keys(s.parts).map(part => `<div class="song part${here(part) ? " on" : ""}">${btn("partHear", part, `<span class="num">${ico(here(part) && on ? K.stop : K.hear, 20)}</span><b>${Styles.NAMES[part]}</b><i>${steps(Styles.steps(s, part))}</i>`, "", `${here(part) && on ? "Stop" : "Hear"} ${s.name}, ${Styles.NAMES[part]}`, `aria-pressed="${!!here(part)}"`)}${btn("partAdd", part, ico(K.plus, 18) + "Add", "op", `Add ${Styles.NAMES[part]} to the song`)}</div>`).join("")}</div>` + btn("partAll", "", ico(K.plus, 18) + (Song.count ? "Add all to this song" : "Add all as a song"), "op on", `Add a whole song in the style ${s.name}`)];
};
Object.assign(Acts, {
	style(v) { Parts.id = v; paint(); }, partHear(v) { return Parts.hear(v); }, partAdd(v) { return Parts.add(v); }, partAll() { return Parts.all(); },
	styles() { const go = () => { Parts.added = {}; U.menu = false; U.sheet = "styles"; paint(); }; return Song.both && !Song.one ? Song.join(go) : go(); }
});
/* the sheet closed in any way, by its key, beside it or with another page */
for (const n of ["close", "top", "sheet"]) { const was = Acts[n]; Acts[n] = v => { const on = U.sheet === "styles", r = was(v); if (on && U.sheet !== "styles") Parts.leave(); return r; }; }
