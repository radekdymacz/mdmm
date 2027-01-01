"use strict";
/* The phone version's tools (doc/modern-ux/WEB.md): what the desktop editors do beside playing, drawing and shaping. Sheets
   over a page: Edit (steps, track, sound, pattern, the Monomachine's arpeggiator and track setup), Songs, a song's row, a kit's
   place, a sample's slot. Each is [title, content]; phonePages.js puts it in a sheet. */
const Tools = (() => {
	const op = (a, v, ic, n, cls = "", x = "") => btn(a, v, (ic ? ico(ic, 18) : "") + `<span>${esc(n)}</span>`, "op" + (cls ? " " + cls : ""), "", x);
	const keys = (...l) => `<div class="keys">${l.join("")}</div>`, h3 = n => `<h3>${esc(n)}</h3>`;
	const grid = (n, l) => `<div class="g4" style="grid-template-columns:repeat(${n},minmax(0,1fr))">${l.join("")}</div>`;
	const pad = (id, o = {}) => ln(id, o), pads = (...l) => `<div class="lns sl${l.length === 1 ? "" : l.length === 3 ? " three" : " two"}">${l.join("")}</div>`;
	const KEYS = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"], bit = (m, t) => !!((m ?? 0) >> t & 1);
	const send = (m, say1) => mc().send(m).then(r => { if (r.ok && say1) say(say1); return r; });
	/* the block Steps works on: the bar on the screen, one track or all */
	const block = () => { const d = D(), s = S(), from = Math.min(s.bar, Math.ceil(d.len / 16) - 1) * 16; return { p: d.pat, t: U.allTracks ? 0 : s.tr, n: U.allTracks ? d.tracks : 1, from, to: Math.min(d.len, from + 16) }; };
	const range = b => `${b.from + 1}–${b.to}`;
	const row = () => D().rows[S().row], blank = kind => { const d = D(); return d.mm ? { ...Pages.newRow(d.pat), kind, pattern: 254, length: 0 } : { kind }; };
	const setRow = (r, g) => { if (!r.tempo && row().tempo) Song.back(S().row, g = g || mc().gesture()); if (r.tempo && r.tempo !== row().tempo) Song.first(S().row, g = g || mc().gesture()); return Song.one ? Song.turn(S().row, r, g) : mc().turn("row", { op: "rowSet", s: D().songSlot, i: S().row, row: r, ...(g ? { g } : {}) }); };
	const signed = v => (v > 0 ? "+" : "") + v;

	/* ---- values a pad can hold: "z.name[.more]" ---- */
	const arp = (f, name, min, max, fmt) => () => { const d = D(), t = S().tr; return { name, get: () => d.P.tracks[t].arp[f], set: (v, g) => mc().turn("arp" + f, { op: "arp", p: d.pat, t, field: f, v, g }), fmt, min, max }; };
	const inRow = (name, get, put, fmt, min, max, two, more = {}) => () => ({ ...more, name, signed: two, get: () => get(row()), set: (v, g) => setRow(put(row(), v), g), fmt, min, max });
	const FIELD = {
		accent: () => { const d = D(); return { name: "ACCENT AMOUNT", get: () => Math.round((d.P.accentAmount || 0) * 15 / 127), set: (v, g) => d.m.turn("acc", { op: "accentAmount", p: d.pat, v, g }), fmt: String, min: 0, max: 15 }; },
		/* so many hits, as far apart as they can be; a Monomachine track repeats the note it has there, or its key */
		even: () => {
			const d = D(), t = S().tr, b = { ...block(), t: S().tr }, n = b.to - b.from, on = () => [...d.marks(t).trig].filter(x => x >= b.from && x < b.to);
			return { name: "HITS", get: () => on().length, fmt: String, min: 0, max: n, set: (v, g) => {
				const want = Array.from({ length: n }, (_, i) => i).filter(i => (i * v) % n < v).map(i => b.from + i);
				if (!d.mm) { mc().turn("even", { op: "steps", p: d.pat, rows: [{ t, on: want }], from: b.from, to: b.to, g }); return; }
				const has = on(), near = d.notes(t).find(q => q.s >= b.from) || d.notes(t)[0], note = near ? near.n : 12 * (S().oct + 1) + S().root;
				for (const x of has) if (!want.includes(x)) d.setStep(t, x, null, g);
				for (const x of want) if (!has.includes(x)) d.setStep(t, x, { n: [note], a: true, f: true, l: true }, g);
			} };
		},
		allNotes: () => { const d = D(); return { name: "PATTERN TRANSPOSE", get: () => d.P.patternTranspose || 0, set: (v, g) => d.m.turn("ptr", { op: "transpose", p: d.pat, v, g }), fmt: signed, min: -24, max: 24, signed: true }; },
		notes: () => { const d = D(), t = S().tr; return { name: "TRACK TRANSPOSE", get: () => d.P.tracks[t].transpose || 0, set: (v, g) => mc().turn("ttr", { op: "transpose", p: d.pat, t, v, g }), fmt: signed, min: -24, max: 24, signed: true }; },
		aspeed: arp("speed", "ARP SPEED", 0, 127, v => String(v + 1)), arange: arp("range", "ARP RANGE", 0, 8, v => String(v + 1)), alen: arp("length", "ARP LENGTH", 1, 16, String), ajump: arp("ojmp", "OCTAVE JUMP", 0, 15, String),
		astep: i => { const d = D(), t = S().tr; return { name: `ARP STEP ${+i + 1}`, get: () => { const v = d.P.tracks[t].arp.steps[i]; return v === 255 ? -25 : v - 64; }, set: (v, g) => mc().turn("as" + i, { op: "arp", p: d.pat, t, field: "step", i: +i, v: v < -24 ? 255 : v + 64, g }), fmt: v => v < -24 ? "—" : signed(v), min: -25, max: 24, signed: true }; },
		menv: i => { const d = D(); return { name: "ALL TRACKS " + ["ATTACK", "DECAY", "SUSTAIN", "RELEASE", "GLIDE"][i], get: () => d.K.tracks[0].multiEnv[i], set: (v, g) => mc().turn("me" + i, { op: "multiEnv", k: d.kit, i: +i, v, g }), fmt: String }; },
		tune: () => ({ name: "MASTER TUNE", get: () => models[1].d.global.masterTune, set: (v, g) => machines[1].turn("tune", { op: "masterTune", v, g }), fmt: v => (v / 10).toFixed(1) + " Hz", min: 4200, max: 4600 }),
		/* what velocity and the key move: source 4 or 5, two places each */
		apage: (src, r) => assign(+src, +r, "page"), adest: (src, r) => assign(+src, +r, "dest"), aadd: (src, r) => assign(+src, +r, "add"),
		rfrom: inRow("FROM STEP", r => D().mm ? r.offset : r.start, (r, v) => D().mm ? { ...r, offset: v } : { ...r, start: Math.min(v, r.end - 1) }, v => String(v + 1), 0, 63),
		rlen: inRow("STEPS", r => D().mm ? r.length : r.end - r.start, (r, v) => D().mm ? { ...r, length: v } : { ...r, end: Math.min(64, r.start + v) }, String, 1, 64),
		rtempo: inRow("TEMPO", r => r.tempo == null ? 29 : Math.round(r.tempo), (r, v) => ({ ...r, tempo: v < 30 ? null : v }), v => v < 30 ? "KEEP" : v + " BPM", 29, 300, false, { start: v => Song.start(v), keep: 29 }),
		rtr: inRow("TRANSPOSE", r => r.transpose, (r, v) => ({ ...r, transpose: v }), signed, -24, 24, true),
		rtimes: inRow("TIMES", r => r.repeats, (r, v) => ({ ...r, repeats: v }), v => row() && row().kind === "loop" ? v ? "× " + v : "ALWAYS" : "× " + (v + 1), 0, 63),
/* a loop goes back, a jump forward; a loop on the first row and a jump past the end are not there */
		rgo: () => { const i = S().row, loop = row() && row().kind === "loop"; return { name: "GO TO ROW", get: () => row().target, set: (v, g) => setRow({ ...row(), target: v }, g), fmt: v => v >= D().rows.length ? "END" : String(v + 1), min: loop ? 0 : i + 1, max: loop ? Math.max(1, i - 1) : Math.max(i + 2, D().rows.length) }; }
	};
	function assign(src, r, what) {
		const d = D(), t = S().tr, at = src * 2 + r, a = d.K.tracks[t].assign, pages = d.d.catalogue.lfo.pages;
		const dest = () => { const p = a.page[at], l = d.d.catalogue.lfo; return p === 0 ? l.pitchDests : p < 8 ? d.names(t).slice((p - 1) * 8, p * 8) : d.d.catalogue.fixedPages[6]; };
		const o = { page: ["PAGE", 0, pages.length - 1, v => pages[v] || "—"], dest: ["VALUE", 0, 7, v => (dest() || [])[v] || "—"], add: ["AMOUNT", -64, 63, signed] }[what];
		return { name: `${src === 4 ? "VELOCITY" : "KEY"} ${r + 1} ${o[0]}`, get: () => a[what][at], set: (v, g) => mc().turn(`as${at}${what}`, { op: "assign", k: d.kit, t, src, row: r, [what]: v, g }), fmt: o[3], min: o[1], max: o[2], signed: what === "add" };
	}

	/* ---- the sheets ---- */
	const EDIT = {
		steps() {
			const d = D(), b = block(), more = b.from + 16 < d.len;
			return seg("allTracks", [[0, "This track"], [1, `All ${KINDS[U.mach]}`]], U.allTracks ? 1 : 0) + Pages.dots() + h3(`Steps ${range(b)}`)
				+ keys(op("stCopy", "", K.copy, "Copy"), op("stPaste", "", K.paste, "Paste"), op("stClear", "", K.bin, "Clear")) + (more ? op("stNext", "", K.right, "Repeat in the next bar") : d.len <= 32 ? op("double", "", K.right, `Repeat it all: ${d.len * 2} steps`) : "")
				+ (U.allTracks ? "" : h3("Spread evenly") + pads(pad("z.even", { n: "Hits in this bar" })));
		},
		track() {
			const d = D(), t = S().tr, x = d.P.tracks[t];
			return h3("Move the steps") + keys(...[-4, -1, 1, 4].map(n => op("rotate", n, "", (n < 0 ? "← " : "") + Math.abs(n) + (n > 0 ? " →" : ""))))
				+ (d.mm ? h3("Transpose") + pads(pad("z.notes", { n: "This track" }), pad("z.allNotes", { n: "All synths" })) + seg("trScale", [[0, "Off"], [1, "Fixed"], [2, "Major"], [3, "Minor"]], x.scale || 0, "sm") + (x.scale > 1 ? grid(6, KEYS.map((n, i) => op("trKey", i, "", n, x.key === i ? "on" : ""))) : "") : "")
				+ keys(op("clearLocks", "", K.bin, "Clear locks"), op("clearTrack2", "", K.bin, "Clear track"));
		},
		sound() {
			const d = D(), t = S().tr, k = d.K.tracks[t], M = d.K.trackMasks;
			const head = keys(op("sndCopy", "", K.copy, "Copy"), op("sndPaste", "", K.paste, "Paste"), op("sndClear", "", K.bin, "Clear")) + op("sndBack", "", K.undo, "Back to the saved kit");
			if (!d.mm) return head + ["mute", "trig"].map(kind => { const cur = k[kind + "Group"]; return h3(kind === "mute" ? "It cuts off track" : "It also plays track") + grid(4, Array.from({ length: 16 }, (_, i) => op("group", kind + i, "", `${i + 1} ${d.unused(i) ? "–" : d.short(i)}`, (cur === i ? "on" : "") + (i === t ? " off" : ""), i === t ? "disabled" : ""))); }).join("");
			return head + h3("Glide") + seg("porta", [["always", "Always"], ["legato", "Tied notes"]], bit(M.portamento, t) ? "always" : "legato", "sm")
				+ h3("Tied notes start again") + keys(...[["amp", "Amp", M.legatoAmp], ["filter", "Filter", M.legatoFilter], ["lfo", "LFO", M.legatoLfo]].map(([e, n, m]) => op("legato", e, "", n, bit(m, t) ? "on" : "", `aria-pressed="${bit(m, t)}"`)))
				+ h3("Its notes also play") + grid(4, [op("trigPos", -1, "", "None", k.trigPos == null ? "on" : ""), ...Array.from({ length: t > 5 ? d.tracks : 6 }, (_, i) => op("trigPos", i, "", `${i + 1} ${d.unused(i) ? "–" : d.short(i)}`, k.trigPos === i ? "on" : "", i === t ? "disabled" : ""))])
				+ (/^FX-/.test(d.machine(t)) ? h3("It hears") + grid(3, ["Track before", "In A", "In B", "In A+B", "Bus AB", "Bus CD", "Bus EF"].map((n, i) => op("fxIn", i, "", n, k.input === i ? "on" : ""))) : "")
				+ [[4, "Velocity moves"], [5, "The key moves"]].map(([src, n]) => h3(n) + [0, 1].map(r => pads(...["apage", "adest", "aadd"].map((f, i) => pad(`z.${f}.${src}.${r}`, { n: ["Page", "Value", "Amount"][i] })))).join("")).join("")
				+ h3("Envelope of all tracks") + pads(...["Atk", "Dec", "Sus", "Rel", "Glide"].map((n, i) => pad(`z.menv.${i}`, { n })));
		},
		arp() {
			const a = D().P.tracks[S().tr].arp;
			return `<p>It plays the notes of this track's steps, one after the other.</p>` + seg("arpMode", ["Off", "Key", "SID", "Add"].map((n, i) => [i, n]), a.mode) + seg("arpPlay", ["True", "Up", "Down", "Cycle", "Random"].map((n, i) => [i, n]), a.play, "sm")
				+ pads(pad("z.aspeed", { n: "Speed" }), pad("z.arange", { n: "Octaves" }), pad("z.alen", { n: "Length" }), pad("z.ajump", { n: "Jump" }))
				+ h3("It starts again") + keys(...["Amp", "Filter", "LFO"].map((n, i) => op("arpTrig", i, "", n, bit(a.trigs, i) ? "on" : "", `aria-pressed="${bit(a.trigs, i)}"`)))
				+ h3("Steps: up or down in notes, right down for silent") + `<div class="g4 tp st">${Array.from({ length: a.length }, (_, i) => window.pad(`z.astep.${i}`, { n: String(i + 1) })).join("")}</div>`;
		},
		pattern() {
			const d = D();
			return `<p>${patName(d.pat)}, ${models.map((x, i) => `${KINDS[i]} ${x.len}`).join(", ")} steps</p>` + keys(op("double", "", K.copy, "Double the length", "", models.every(x => x.len > 32) ? "disabled" : ""), op("clearPat2", d.pat, K.bin, "Clear"))
				+ keys(op("copyPat", d.pat, K.copy, "Copy"), op("pastePat", d.pat, K.paste, "Paste")) + models.map((x, i) => !x.ready ? "" : `<div class="${i ? "mm" : "md"}">${h3(i ? "Synths" : "Drums")}${pads(pad(i + ":n", { n: "Steps" }), pad(i + ":w", { n: "Swing" }), i ? pad("1:z.allNotes", { n: "Transpose" }) : pad("0:z.accent", { n: "Accent" }))}</div>`).join("");
		}
	};
	const sheets = {
		/* more ways to play, from the dots of Pads */
		more() {
			const d = D(), s = S(), flag = (v, n, on) => op("flag", v, "", n, on ? "on" : "", `aria-pressed="${!!on}"`), speed = seg("rate", RATES.map((r, i) => [i, r[0]]), s.rate, "sm"), way = (v, n) => op("way", s.way === v ? "pads" : v, "", n, s.way === v ? "on" : "");
			if (!d.mm) return ["Play the drums", h3("Roll speed") + speed + h3("A held pad") + keys(flag("bend", "Bend: push it sideways", s.bend)) + h3("Two values, one finger") + keys(way("move", "Move"))];
			return ["Play the synth", h3("Octave") + `<div class="keys">${op("oct", -1, K.minus, "Lower")}<span class="op pl0">C${s.oct}</span>${op("oct", 1, K.plus, "Higher")}</div>` + h3("Notes") + keys(op("chord", "", K.chord, "Chords", s.chord ? "on" : "", `aria-pressed="${!!s.chord}"`), flag("hex", "Hexagons", s.hex), way("move", "Joystick"))
				+ h3("Arpeggio") + keys(op("arpOff", "", "", "Off", s.arp ? "" : "on"), ...ARPS.map((n, i) => op("arpWay", i, "", n, s.arp && (s.arpWay || 0) === i ? "on" : ""))) + speed];
		},
		edit() {
			const d = D(), tabs = [["steps", "Steps"], ["track", "Track"], ["sound", "Sound"], ...(d.mm ? [["arp", "Arp"]] : []), ["pattern", "Pattern"]], tab = tabs.some(x => x[0] === U.edit) ? U.edit : "steps";
			return ["Edit " + (tab === "pattern" ? "pattern" : d.title(S().tr)), seg("editTab", tabs, tab, "sm") + `<div class="scroll tools">${EDIT[tab]()}</div>`];
		},
		songs() {
			const d = D(), n = d.mm ? 24 : 32, now = d.songSlot, name = x => x ? (x.name || "").replace(/[^ -~]/g, "").trim() : "";
			return ["Songs", btn("songNew", "", ico(K.plus, 18) + "New song", "op on") + `<div class="scroll tools">${grid(4, Array.from({ length: n }, (_, i) => { const x = d.d.songs[i], has = x && x.rows.some(r => r.kind !== "end") || Song.both && i < 24 && !!(Song.rows(1 - U.mach, i) || []).length; if (!has && i !== now && !U.allSongs) return ""; return btn("songTo", i, `${String(i + 1).padStart(2, "0")}<b>${esc(has ? /^[?\0]/.test(x.name || "") ? "Song" : name(x) || "Song" : name(x) && !/^[?\0]/.test(x.name) ? name(x) : "Empty")}</b>`, "pt16 kt sg" + (i === now ? " on" : has ? "" : " none"), `Song ${i + 1}`); }))}</div>` + op("allSongs", "", "", U.allSongs ? "Only the songs in use" : `All ${n} numbers`)
				+ keys(op("songName", "", K.pen, "Rename"), op("songCopy", "", K.copy, "Copy")) + keys(op("songPaste", "", K.paste, "Paste"), op("songClear", "", K.bin, "Clear"))];
		},
		row() {
			const d = D(), s = S(), r = row(); if (!r) return ["Row", ""];
			const mute = i => d.mm ? Sixteen.muted(r, i) : (r.mutes || []).includes(i), last = s.row === 0;
			const kind = seg("rowKind", [["pattern", "Pattern"], ...(last ? [] : [["loop", "Loop"]]), ["jump", "Jump"], ["halt", "Halt"]], r.kind, "sm");
			const both = Song.one, body = r.kind === "pattern" ? both ? Song.sheet(s.row) : `<div class="keys">${[-16, -1].map(n => op("rowPat", n, "", n === -16 ? "− bank" : "−1")).join("")}${btn("rowGrid", "", patName(r.pattern), "op gridk", "Choose the pattern")}${[1, 16].map(n => op("rowPat", n, "", n === 16 ? "+ bank" : "+1")).join("")}</div>`
				+ (!U.rowMore ? pads(pad("z.rtimes", { n: "Times" })) : pads(pad("z.rtimes", { n: "Times" }), pad("z.rfrom", { n: "From" }), pad("z.rlen", { n: "Steps" }), pad("z.rtempo", { n: "Tempo" }), ...(d.mm ? [pad("z.rtr", { n: "Notes" })] : [])) + h3("Silent tracks") + grid(8, Array.from({ length: d.tracks }, (_, i) => op("rowMute", i, "", String(i + 1), mute(i) ? "on" : "", `aria-pressed="${mute(i)}"`))))
				: r.kind === "halt" ? "<p>The song stops here.</p>" : pads(pad("z.rgo", { n: "Go to row" }), ...(r.kind === "loop" ? [pad("z.rtimes", { n: "Times" })] : []));
			const more = !!U.rowMore, plain = r.kind === "pattern" && !more;
			return ["Row " + (s.row + 1), `<div class="scroll tools">${plain ? "" : kind}${body}</div>` + (more ? keys(op("rowCopy", "", K.copy, "Copy"), op("rowPaste", "", K.paste, "Paste")) : "") + keys(...(s.row ? [op("rowUp", s.row, K.up, "Move up")] : []), op("rowDel", s.row, K.bin, "Delete"), op("rowMore", "", "", more ? "Less" : "More", more ? "on" : "", `aria-pressed="${more}"`))];
		},
		sample() {
			const d = D(), i = U.slot, x = d.d.samples && d.d.samples.rom[i]; if (!x) return ["Sample", ""];
			const no = x.empty ? "disabled" : "", l = D().m.loading1;	/* a sample goes into the machine as it did over MIDI: that takes a while */
			return [`Sample ${i + 1}`, `<p>${l && l.slot === i ? `Loading ${esc(l.name)}: ${Math.round(l.sent / l.total * 100)} %` : x.empty ? "Empty" : `${esc(x.name || "No name")}, ${(x.length / Math.max(1, x.rate)).toFixed(2)} seconds`}</p>` + keys(op("audition", i, K.vol, "Play", "", no), op("useSample", i, K.trig, `On ${d.title(S().tr)}`))
				+ keys(btn("mic", "slot", `<i class="recd"></i>Record`, "op"), op("loadSample", i, K.open, "Load a file"), op("smName", "", K.pen, "Rename", "", no)) + keys(op("smCopy", "", K.copy, "Copy", "", no), op("smPaste", "", K.paste, "Paste"), op("smErase", "", K.bin, "Erase", "", no))
				+ op("smUndo", "", K.undo, "Undo the last sample change")];
		}
	};

	/* ---- what the keys do ---- */
	const again = "UNDO BRINGS IT BACK", slotNow = () => U.slot;
	Object.assign(Acts, {
		editTab(v) { U.edit = v; paint(); }, allTracks(v) { U.allTracks = v === "1"; paint(); },
		edit(v) { U.menu = false; U.edit = v; U.sheet = "edit"; paint(); },
		stCopy() { const b = block(); send({ op: "copySteps", ...b }, `STEPS ${range(b)} COPIED`); },
		stPaste() { const b = block(); send({ op: "pasteSteps", p: b.p, t: b.t, from: b.from }, "PASTED"); },
		stClear() { send({ op: "clearSteps", ...block() }, "CLEARED. " + again); },
		stNext() { const b = block(); send({ op: "copyStepsTo", ...b, at: b.from + 16 }).then(r => { if (r.ok) { S().bar = b.from / 16 + 1; paint(); say("REPEATED"); } }); },
		rotate(v) { send({ op: "rotate", p: D().pat, t: S().tr, by: +v }, v > 0 ? "LATER" : "EARLIER"); },
		trScale(v) { send({ op: "transpose", p: D().pat, t: S().tr, scale: +v }); }, trKey(v) { send({ op: "transpose", p: D().pat, t: S().tr, key: +v }); },
		clearLocks() { send({ op: "clearLocks", p: D().pat, t: S().tr }, "LOCKS CLEARED. " + again); },
		clearTrack2() { Acts.clearTrack(); U.menu = false; }, clearPat2(v) { Acts.clearPat(v); U.menu = false; },
		double() { const p = D().pat; Acts.two(i => models[i].len > 32 ? null : { op: "doublePattern", p }).then(r => { if (r.every(x => x.ok)) say(`${D().len} STEPS`); }); },
		sndCopy() { send({ op: "copySound", k: D().kit, t: S().tr }, "SOUND COPIED"); }, sndPaste() { send({ op: "pasteSound", k: D().kit, t: S().tr }, "SOUND PASTED").then(r => { if (r.ok) hear(S().tr); }); },
		sndClear() { send({ op: "clearSound", k: D().kit, t: S().tr }, "SOUND CLEARED. " + again); }, sndBack() { send({ op: "revertTrack", k: D().kit, t: S().tr }, "AS THE KIT HAS IT").then(r => { if (r.ok) hear(S().tr); }); },
		group(v) { const kind = v.replace(/\d+/, ""), to = +v.replace(/\D+/, ""), d = D(), t = S().tr; send({ op: "group", k: d.kit, t, kind, target: d.K.tracks[t][kind + "Group"] === to ? null : to }); },
		porta(v) { send({ op: "portamento", k: D().kit, t: S().tr, v }); },
		legato(v) { const d = D(), t = S().tr, m = d.K.trackMasks[{ amp: "legatoAmp", filter: "legatoFilter", lfo: "legatoLfo" }[v]]; send({ op: "legato", k: d.kit, t, env: v, on: !bit(m, t) }); },
		trigPos(v) { send({ op: "trigPos", k: D().kit, t: S().tr, v: +v < 0 ? null : +v }); }, fxIn(v) { send({ op: "input", k: D().kit, t: S().tr, v: +v }); },
		arpMode(v) { send({ op: "arp", p: D().pat, t: S().tr, field: "mode", v: +v }); }, arpPlay(v) { send({ op: "arp", p: D().pat, t: S().tr, field: "play", v: +v }); },
		arpTrig(v) { const d = D(), t = S().tr; send({ op: "arp", p: d.pat, t, field: "trigs", v: d.P.tracks[t].arp.trigs ^ 1 << +v }); },
		/* songs. One is chosen while the machine stands still */
		async songTo(v) { const i = +v, d = D(); if (i === d.songSlot) return; if (d.playing) { say("STOP FIRST"); return; } const r = await send(d.mm ? { op: "loadSong", s: i } : { op: "selectSong", s: i }); if (r.ok) { S().row = -1; say("SONG " + (i + 1)); } },
		allSongs() { U.allSongs = !U.allSongs; paint(); },
		songName() { const d = D(), s = d.songSlot; askName("Name of the song", (d.song && d.song.name || "").trim(), d.mm ? 14 : 16, U.sheet, name => send({ op: "songRename", s, name }, "SONG " + name)); },
		songCopy() { send({ op: "songCopy", s: D().songSlot }, "SONG COPIED"); }, songPaste() { send({ op: "songPaste", s: D().songSlot }).then(r => { if (r.ok && r.note) say("SONG PASTED"); }); },
		songClear() { send({ op: "songClear", s: D().songSlot }).then(r => { if (r.ok && r.note) say("SONG CLEARED"); }); },
		rowKind(v) { const r = row(), i = S().row; if (r.kind === v) return; setRow(v === "pattern" ? Pages.newRow(D().pat) : { ...blank(v), ...(v !== "halt" ? { target: v === "loop" ? Math.max(0, i - 1) : i + 1 } : D().mm ? { target: i } : {}), ...(v === "loop" ? { repeats: 1 } : {}) }); },
		rowMute(v) { const r = row(), t = +v; setRow(D().mm ? Sixteen.mute(r, t) : { ...r, mutes: r.mutes.includes(t) ? r.mutes.filter(x => x !== t) : [...r.mutes, t].sort((a, b) => a - b) }); },
		rowCopy() { send({ op: "copyRow", s: D().songSlot, i: S().row }, "ROW COPIED"); }, rowPaste() { send({ op: "pasteRow", s: D().songSlot, i: S().row }, "ROW PASTED"); },
		/* kits: Save as takes the next place that is tapped */
		saveAs() { U.saveAs = !U.saveAs; paint(); say(U.saveAs ? "TAP A PLACE FOR THE KIT" : "NOT SAVED"); },
		kitCopy() { send({ op: "kitCopy", k: D().kit }, "KIT COPIED"); }, kitPaste() { send({ op: "kitPaste", k: D().kit }).then(r => { if (r.ok && r.note) say("KIT PASTED"); }); },
		kitClear() { send({ op: "kitClear", k: D().kit }).then(r => { if (r.ok && r.note) say("KIT CLEARED"); }); }, kitBack() { send({ op: D().mm ? "loadKit" : "reloadKit" }).then(r => { if (r.ok && U.sheet !== "ask") say("THE KIT AS IT WAS SAVED"); }); },
		slot(v) { U.slot = +v; U.sheet = "sample"; paint(); },
		smCopy() { send({ op: "sampleCopy", bank: "rom", slot: slotNow() }, "SAMPLE COPIED"); }, smPaste() { send({ op: "samplePaste", slot: slotNow() }, "PASTING"); },
		/* the desk erases with the panel's keys, which our own machine does not have. So the slot gets a sample of no length, as SDS. Its
		   own sample is sent once more before, with its name: the desk keeps what it replaces, and "Undo the last sample change" brings it back */
		async smErase() {
			const m = machines[0], slot = slotNow(), x = () => D().d.samples.rom[slot], was = x(), until = async (ok, ms) => { for (let n = 0; n < ms / 50 && !ok(); n++) await new Promise(r => setTimeout(r, 50)); return ok(); };
			if (!was || was.empty || m.loading1) return;
			if (D().playing && S().rec) { say("STOP RECORDING FIRST"); return; }
			const done = new Promise(ok => { Mic.sent = ok; setTimeout(() => ok(false), 60000); }), r = await m.send({ op: "sampleName", slot, name: (was.name || "").trim() || "SMPL" }), kept = r.ok && await done; Mic.sent = null;
			if (!kept) { say("NOT ERASED"); return; }
			const data = [0xf0, 0x7e, 0, 2, 0, ...Array(120).fill(0)]; data.push(data.slice(1).reduce((a, b) => a ^ b, 0) & 127, 0xf7);
			m.midi(0xf0, 0x7e, 0, 1, slot, 0, 16, 0x14, 0x31, 1, ...Array(10).fill(0), 0xf7); m.midi(...data);
			say(await until(() => x().empty, 3000) ? `SAMPLE ${slot + 1} ERASED. UNDO IS BELOW` : "NOT ERASED"); paint();
		},
		smUndo() { send({ op: "sampleUndo" }, "THE SAMPLE BEFORE"); },
		smName() { const x = D().d.samples.rom[U.slot], slot = U.slot; askName("Name of the sample", x.name || "", 4, "sample", name => send({ op: "sampleName", slot, name }, "SAMPLE " + name)); },
		extended() { machines[0].send({ op: "extended", on: !models[0].d.global.extendedMode }); }
	});
	const kitTo = Acts.kitTo;
	Acts.kitTo = v => { if (!U.saveAs) { kitTo(v); return; } U.saveAs = false; const k = +v; send(D().mm ? { op: "saveKit", k } : { op: "kitSaveAs", k }).then(r => { if (r.ok && !U.ask) say("KIT SAVED IN " + (k + 1)); }); paint(); };
	/* a name: the input is in the page, so that a frame without prompt() has it too */
	function askName(title, value, max, back, run) { U.naming = { title, value, max, back, run }; U.sheet = "name"; paint(); setTimeout(() => { const i = $("#kitname"); if (i) { i.focus(); i.select(); } }, 60); }
	return { sheets, value: id => { const [, f, ...x] = id.split("."); const F = FIELD[f] || Song.field[f]; return F ? F(...x) : null; }, askName, op, keys };
})();
