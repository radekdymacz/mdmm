/* phoneStyles.js */
"use strict";
/* The phone version: ready-made parts by style. A style is a family that makes a song: one kit for both machines and parts that
   belong together. Data first, then Styles.write, which puts one part into an empty pattern (and its kit into an empty kit) with
   the contract's commands; who finds the places, makes the song's row and closes the Undo step is phoneBeats.js.
   Drums: a line a drum, a bar between two spaces, a sign a step: "." nothing, 1 to 9 how hard. The Machinedrum knows no such
   strength, so a hit carries a lock of its VOL (9 is the kit's own, each step down about 3 dB): the quiet hits are what makes it
   sound played. "-" is a bar with nothing, "=" the bar before again.
   Synths: a line a track, bars between two "|": "step note+note/steps"; "43*2" is that note every two steps, the whole bar. */
const Styles = {
	/* the drums' places, as in the kits the engine starts with; G: quiet strokes on the snare, F: the hi-hat closed by foot, B: the ride's bell */
	PLACE: { K: 0, S: 1, L: 2, M: 3, H: 4, C: 5, R: 6, T: 7, c: 8, o: 9, X: 10, r: 11, B: 12, G: 13, F: 14 },
	/* an empty kit's master effects can be anything; its EQ GAIN is often down */
	MASTER: { gateBox: [0, 10, 56, 50, 20, 110, 127, 80], rhythmEcho: [24, 0, 0, 40, 10, 110, 20, 90], eq: [30, 64, 100, 64, 64, 64, 60, 112], dynamix: [20, 60, 100, 30, 40, 10, 10, 0] },
	VOL: [0, 26, 34, 42, 53, 64, 76, 86, 96, 108],
	list: [
		{
			id: "pop", name: "Pop", bpm: 108, bar: 16, kit: "POP",
			/* drum: machine, its eight values, level, pan, reverb, more effects {place: value} */
			drums: {
				K: ["TRX-BD", [54, 56, 34, 36, 60, 20, 30, 16], 120, 64, 0], S: ["TRX-SD", [60, 50, 30, 40, 100, 90, 64, 24], 104, 64, 20],
				L: ["TRX-XT", [34, 52, 24, 40, 40, 16], 100, 40, 14], M: ["TRX-XT", [48, 48, 24, 40, 40, 16], 98, 60, 14], H: ["TRX-XT", [62, 44, 24, 40, 40, 16], 96, 86, 14],
				C: ["TRX-CP", [40, 64, 60, 90, 40, 70, 60, 64], 112, 64, 26], R: ["P-I-RS", [72, 40, 64, 40, 40, 40], 60, 50, 22], T: ["E12-SH", [64, 96, 0, 0, 0, 0, 0, 64], 66, 84, 6],
				c: ["E12-CH", [66, 80, 20, 0, 0, 0, 0, 64], 74, 52, 2], o: ["E12-OH", [66, 90, 20, 127, 0, 0, 0, 64], 70, 52, 6], X: ["E12-CC", [64, 110, 0, 0, 0, 0, 0, 64], 88, 36, 18],
				G: ["TRX-SD", [60, 36, 20, 30, 60, 90, 64, 0], 96, 64, 12]
			},
			/* synth: a finished sound's name, its level, notes at once */
			synths: [["WARM ENGINE", 100, 1], ["MIDNIGHT TINE", 92, 4], ["GLASS RAIN", 84, 1]],
			song: [["intro", 1], ["verse", 2], ["fill", 1], ["chorus", 2], ["verse", 2], ["fill", 1], ["chorus", 2], ["ending", 1]],
			parts: {
				intro: { bars: 4,
					d: { T: "4253425342534253 = = 42534253425.....", R: "......6.....5... ......6.......5. ......6.....5... ......6.........", c: "- - 6.4.5.4.6.4.5.4. 6.4.5.4.6.4.....",
						K: "- - 8.........7..... 8.........7.....", S: "- - - ............4679", X: "5............... - - -" },
					s: ["- | - | 0 48/9 10 48/5 | 0 55/9 10 55/4", "0 50+57+60+65/16 | 0 53+57+60+64/16 | 0 52+55+60+62/16 | 0 50+55+59+62/12", "- | 8 72/2 11 69/2 14 67/2 | - | 8 74/2 11 71/2"] },
				verse: { bars: 4,
					d: { K: "9.........8..... 9......6..8..... 9.....7...8..6.. 9..6......8....5", S: "....9.......9... = = ....9.......9.6.", G: ".......2.2...... .......2.......3 .........2.....2 .......2.2......",
						c: "7.4.6.4.7.4.6.43 7.4.6.4.7.4.6.4. 7.4.634.7.4.6.4. 7.4.6.4.7.4.6...", o: "- - - ..............6." },
					s: ["0 50/6 10 50/3 14 53/2 | 0 53/6 7 53/2 10 53/3 14 52/2 | 0 48/8 10 48/2 13 55/2 | 0 55/6 7 55/2 10 55/3 15 52/1",
						"0 50+57+60+65/8 10 50+57+60+65/5 | 0 53+57+60+64/8 10 53+57+60+64/5 | 0 52+55+60+62/8 10 52+55+60+62/5 | 0 50+55+59+62/8 10 50+55+60+62/5", "- | 11 72/2 14 69/2 | - | 6 67/2 9 71/2 12 74/3"] },
				fill: { bars: 1,
					d: { K: "9.......8...8...", S: "....9...67......", H: "..........67....", M: "............78..", L: "..............89", c: "7.4.6.4.........", C: "....7..........." },
					s: ["0 55/8 8 55/2 12 43/3", "0 50+55+60+62/7 8 50+55+59+62/7", "-"] },
				chorus: { bars: 4,
					d: { K: "9...8...9.6.8... 9...8...9...8..6 9...8...9.6.8... 9...8...9..68...", S: "....9.......9... = = ....9.......9.57", C: "....8.......8... = = =", c: "5...6...5...6... = = =",
						o: "..7...7...7...8. ..7...7...7...7. ..7...7...7...8. ..7...7...7.....", T: "5364536453645364 = = =", X: "8............... - - -" },
					s: ["0 53/3 6 53/2 8 53/2 10 65/2 14 53/2 | 0 55/3 6 55/2 8 55/2 10 67/2 14 55/2 | 0 52/3 6 52/2 8 52/2 10 64/2 14 52/2 | 0 57/3 6 57/2 8 57/2 11 57/1 12 55/3",
						"0 53+57+60+64/6 6 53+57+60+64/9 | 0 55+59+62+64/6 6 55+59+62+64/9 | 0 52+55+59+62/6 6 52+55+59+62/9 | 0 52+57+60+67/6 6 52+57+60+64/9",
						"0 72/2 3 69/2 6 67/4 12 69/2 14 72/2 | 0 74/4 6 71/2 8 67/6 | 0 71/2 3 67/2 6 64/4 12 67/2 14 71/2 | 0 72/6 8 71/2 10 69/5"] },
				ending: { bars: 2,
					d: { K: "9...8...9...8... 9..9..9.........", S: "....9.......9.67 ...9..9.........", C: "....8.......8... ...7..8.........", c: "5...6...5...6... 7...............", o: "..7...7...7..... -", T: "5364536453645364 -", X: "- ......9........." },
					s: ["0 53/3 6 53/2 8 55/3 14 55/2 | 0 48/2 3 48/2 6 48/10", "0 53+57+60+64/7 8 55+59+62+64/7 | 0 52+55+60+62/2 3 52+55+60+62/2 6 48+55+60+64/10", "0 72/2 3 69/2 6 67/2 8 71/2 11 74/2 | 6 72/10"] }
			}
		},
		{
			id: "indie", name: "Indie", bpm: 148, bar: 16, kit: "INDIE",
			drums: {
				K: ["P-I-BD", [60, 24, 90, 90, 60, 90], 108, 64, 4], S: ["P-I-SD", [58, 60, 84, 30, 64, 120, 90], 104, 64, 22],
				L: ["E12-LT", [56, 100, 0, 0, 0, 0, 0, 64], 92, 44, 16], M: ["E12-LT", [70, 90, 0, 0, 0, 0, 0, 64], 112, 60, 14], R: ["P-I-RS", [64, 50, 64, 50, 60, 50], 70, 54, 14],
				T: ["E12-TA", [64, 96, 0, 0, 0, 0, 0, 64], 92, 86, 10], c: ["E12-CH", [58, 96, 0, 0, 0, 0, 0, 64], 82, 46, 4], o: ["E12-OH", [58, 100, 0, 127, 0, 0, 0, 64], 76, 46, 8],
				X: ["E12-CC", [60, 120, 0, 0, 0, 0, 0, 64], 92, 84, 18], G: ["P-I-SD", [58, 44, 40, 30, 64, 120, 60], 92, 64, 10]
			},
			synths: [["PULSE CHECK", 100, 1], ["COPPER STRINGS", 90, 4], ["LONG DISTANCE GUITAR", 88, 1]],
			song: [["intro", 1], ["verse", 2], ["fill", 1], ["chorus", 2], ["verse", 2], ["fill", 1], ["chorus", 2], ["ending", 1]],
			parts: {
				intro: { bars: 4,
					d: { K: "9.......8....... 9.......8.....6. 9.......8....... 9.......8.......", L: "8..6..7.8..6..7. 8..6..7.8..67... 8..6..7.8..6..7. 8..6..7.........", M: "- ..............7. - -", T: "....6.......6... = = =", S: "- - - ........6.7.8.9.", X: "6............... - - -" },
					s: ["0 43/16 | 0 43/16 | 0 48/16 | 0 48/12", "0 67/3 3 62/3 6 59/2 8 67/3 11 62/3 14 66/2 | 0 67/3 3 62/3 6 59/2 8 67/3 11 62/3 14 69/2 | 0 67/3 3 64/3 6 60/2 8 67/3 11 64/3 14 66/2 | 0 67/3 3 64/3 6 60/2 8 62/8", "-"] },
				verse: { bars: 4,
					d: { K: "9.....8...8..... 9.....8.8......6 9.....8...8..... 9.....8.8.......", S: "....9.......9... = = ....9.....8...9.", G: "- .........2.2.... .......2........ -", c: "8.5.7.5.8.5.7.5. 8.5.7.5.8.5.7.5. 8.5.7.558.5.7.5. 8.5.7.5.8.5.7...", X: "- - - -", T: "- - - -" },
					s: ["43*2 | 0 47/2 2 47/2 4 47/2 6 47/2 8 47/2 10 47/2 12 47/2 14 45/2 | 48*2 | 0 48/2 2 48/2 4 48/2 6 48/2 8 48/2 10 48/2 12 45/2 14 42/2",
						"0 67/3 3 62/3 6 59/2 8 67/3 11 62/3 14 66/2 | 0 66/3 3 62/3 6 59/2 8 66/3 11 62/3 14 64/2 | 0 67/3 3 64/3 6 60/2 8 67/3 11 64/3 14 66/2 | 0 69/3 3 64/3 6 60/2 8 67/3 11 66/3 14 62/2", "-"] },
				fill: { bars: 1,
					d: { K: "9...9...9...9...", S: "5.5.6.6.7.7.8.99", L: "7...7...8...8...", T: "6...6...6...6..." },
					s: ["50*2", "0 50+57+62+66/8 8 52+57+62+67/8", "-"] },
				chorus: { bars: 4,
					d: { K: "9.8...8.9.8..... 9.....8.8.8...8. 9.8...8.9.....8. 9...8.8...8.8...", S: "....9.......9... = = ....9.......9.8.", o: "8.6.8.6.8.6.8.6. = = 8.6.8.6.8.6.8...", T: "....7.......7... ....7.......7.5. ....7.......7... ....7.......7.5.", X: "9............... - 7............... -" },
					s: ["52*2 | 48*2 | 55*2 | 0 50/2 2 50/2 4 50/2 6 50/2 8 50/2 10 50/2 12 54/2 14 50/2",
						"0 52+59+64+67/3 3 52+59+64+67/3 6 52+59+64+67/6 12 52+59+64+67/4 | 0 52+55+60+67/3 3 52+55+60+67/3 6 52+55+60+67/6 12 52+55+60+67/4 | 0 50+55+59+67/3 3 50+55+59+67/3 6 50+55+59+67/6 12 50+55+59+67/4 | 0 50+57+62+66/3 3 50+57+62+66/3 6 50+57+62+67/6 12 50+57+62+66/4",
						"0 71/6 6 74/4 10 71/2 12 69/4 | 0 67/11 12 64/4 | 0 67/6 6 69/4 10 71/6 | 0 69/10 10 66/6"] },
				ending: { bars: 2,
					d: { K: "9.8...8.9.8...8. 9...............", S: "....9.....8...9. -", o: "8.6.8.6.8.6.8... -", T: "....7.......7... -", X: "8............... 9...............", L: "- 9..............." },
					s: ["48*2 | 0 43/16", "0 52+55+60+67/6 6 52+55+60+67/4 10 52+55+60+67/6 | 0 50+55+59+67/16", "0 64/6 6 67/4 10 69/6 | 0 71/16"] }
			}
		},
		{
			id: "prog", name: "Prog 7/8", bpm: 126, bar: 14, kit: "PROG",
			drums: {
				K: ["P-I-BD", [58, 22, 96, 94, 62, 94], 112, 64, 2], S: ["P-I-SD", [62, 62, 92, 24, 80, 124, 100], 110, 64, 22], L: ["E12-LT", [52, 104, 0, 0, 0, 0, 0, 64], 116, 34, 16],
				M: ["E12-LT", [68, 96, 0, 0, 0, 0, 0, 64], 114, 56, 16], H: ["E12-HT", [64, 96, 0, 0, 0, 0, 0, 64], 110, 84, 16], R: ["P-I-RS", [68, 44, 64, 46, 50, 46], 76, 58, 24],
				c: ["E12-CH", [64, 70, 0, 0, 0, 0, 0, 64], 80, 44, 2], o: ["E12-OH", [64, 70, 0, 127, 0, 0, 0, 64], 78, 44, 6], X: ["E12-CC", [66, 120, 0, 0, 0, 0, 0, 64], 92, 82, 20], r: ["E12-RC", [62, 110, 0, 0, 0, 0, 0, 64], 74, 88, 10],
				B: ["E12-RC", [64, 110, 0, 110, 0, 0, 0, 64], 74, 88, 10], G: ["P-I-SD", [62, 44, 36, 24, 80, 124, 60], 96, 64, 8], F: ["E12-CH", [50, 44, 0, 0, 0, 0, 0, 64], 118, 40, 0]
			},
			synths: [["RUBBER SOUL FM", 104, 1], ["SLOW HARBOUR", 84, 4], ["SILVER THREAD", 84, 1]],
			song: [["intro", 1], ["verse", 2], ["fill", 1], ["chorus", 2], ["verse", 2], ["fill", 1], ["chorus", 2], ["ending", 1]],
			parts: {
				intro: { bars: 4,
					d: { F: "5...5...5...5. ..5...5...5... 5...5...5...5. ..5...5...5...", r: "6.....4...5... ....5.....4... 6.....4...5... ....5.........", R: "......6....... - ......6......5 -", K: "- - 8............. 8............." , G: "- - - ......34.45.67" },
					s: ["- | - | 0 36/14 | 0 38/10", "0 55+59+62+66/28 | - | 0 55+59+64+66/14 | 0 54+57+62+64/14", "0 64/3 3 71/3 6 74/6 | - | 0 64/3 3 71/3 6 78/6 | 8 73/4"] },
				verse: { bars: 4,
					d: { K: "9..7......8... ...8....7..... 9..7....8..... ..8......7....", S: "......9....... ..........9... ......9.....5. ....9.....8...", G: ".....2.2...3.. .2...2......2. ....2....2.... .2....2.2...2.", c: "7.5.6.5.7.5.6. = 7..5..6.5..6.. 7.5.6.5.6.5...", o: "- - - ............7.", F: "4...4...4...4. ..4...4...4... 4...4...4...4. ..4...4...4..." },
					s: ["0 40/3 3 40/2 10 43/3 | 3 40/4 8 47/3 | 0 36/3 3 36/4 8 43/4 | 2 38/5 9 45/4", "0 55+59+62+66/28 | - | 0 55+59+64+66/14 | 0 54+57+62+64/14",
						"0 64/3 3 71/3 6 74/2 8 73/2 10 69/2 12 66/2 | 0 67/2 3 71/3 6 78/2 8 76/2 11 71/3 | 0 64/3 3 71/3 6 74/2 8 78/2 10 76/2 12 71/2 | 0 66/2 3 69/3 6 74/2 8 73/4 12 69/2"] },
				fill: { bars: 1,
					d: { K: "8..8..8...8...", S: ".56....7...8..", H: "....67........", M: "........78....", L: "............89", F: "4...4...4...4." },
					s: ["0 35/2 3 35/2 6 42/2 10 47/3", "0 54+57+62+64/14", "-"] },
				chorus: { bars: 4,
					d: { K: "9..8..7....... 9....7....8... 9..8..7....7.. 9.....8....8..", S: "........9..... ........9....4 ........9..... ....8...9.....", G: "- ..2........2.. ............2. ..2...........", r: "8.5.7.5.8.5.7. ..5...5...5... 8.5.7.5.8.5.7. 8.5.7.5.8.....", B: "- 7...7...7...7. - -", X: "9............. - - -", H: "- - - ..........6...", M: "- - - ...........7..", L: "- - - ............89", F: "4...4...4...4. ..4...4...4... 4...4...4...4. ..4...4...4..." },
					s: ["0 36/3 3 36/2 6 36/7 | 0 38/5 5 38/4 10 45/4 | 0 35/3 3 35/3 6 42/4 11 35/3 | 0 40/6 6 40/4 11 43/3", "0 55+59+62+64/14 | 0 54+57+62+64/14 | 0 54+57+62+66/14 | 0 55+59+62+66/14",
						"0 79/6 6 78/4 10 74/4 | 0 76/8 8 78/6 | 0 74/6 6 73/4 10 69/4 | 0 71/14"] },
				ending: { bars: 2,
					d: { K: "9..8..8.8..9.. 9..8..9.......", S: "...6.......8.. ...8..9.......", c: "8..8..8.8..8.. 8..8..........", X: "- ......9.......", F: "4...4....4.... -" },
					s: ["0 40/2 3 43/2 6 45/1 8 47/2 11 42/2 | 0 36/2 3 38/2 6 40/8", "- | 6 52+59+62+66/8", "0 64/2 3 67/2 6 69/1 8 71/2 11 66/2 | 0 72/2 3 74/2 6 76/8"] }
			}
		}
	],
	NAMES: { intro: "Intro", verse: "Verse", chorus: "Chorus", fill: "Fill", ending: "Ending" },
	of(id) { return this.list.find(s => s.id === id); },
	steps: (s, part) => s.bar * s.parts[part].bars,
	/* ---- the data as hits and notes ---- */
	bars(text, sep) { const out = []; for (const b of text.split(sep)) { const x = b.trim(); out.push(x === "=" ? out[out.length - 1] : x === "-" ? "" : x); } return out; },
	/* {drum: [[step, 1 to 9]]} */
	hits(s, part) {
		const out = {};
		for (const [n, line] of Object.entries(s.parts[part].d)) { const l = out[n] = []; this.bars(line, " ").forEach((b, i) => [...b].forEach((c, k) => { if (c !== ".") l.push([i * s.bar + k, +c]); })); }
		return out;
	},
	/* a list a synth: [{s, n: [notes], len}] */
	notes(s, part) {
		const end = this.steps(s, part);
		return s.parts[part].s.map(line => this.bars(line, "|").flatMap((b, i) => {
			const every = /^(\d+)\*(\d+)$/.exec(b), at = i * s.bar; if (!b) return [];
			if (every) return Array.from({ length: s.bar / every[2] }, (_, k) => ({ s: at + k * every[2], n: [+every[1]], len: +every[2] }));
			const w = b.split(" "), out = []; for (let k = 0; k < w.length; k += 2) { const [n, len] = w[k + 1].split("/"); out.push({ s: at + +w[k], n: n.split("+").map(Number), len: Math.min(+len, end - at - +w[k]) }); }
			return out;
		}));
	},
	/* ---- documents ---- */
	/* a place's own document, to write into: an empty place of the original content still holds bytes of what was there once (the rest of
	   a longer name, old locks and notes behind the used ones), which don't fit what comes in */
	bare(doc) {
		const d = structuredClone(doc), f = d.firmware;
		if (f) { delete f.nameTail; delete f.lockPoolHidden; for (const n of ["lockRows", "midiNotes", "chordNotes"]) if (f[n]) f[n] = []; }
		if (d.more) d.more = d.more.map(x => x && this.bare(x));
		return d;
	},
	drumKit(s, k, name) {
		const cat = models[0].d.catalogue.machines, old = models[0].d.kits[k], places = Object.fromEntries(Object.entries(s.drums).map(([n, d]) => [this.PLACE[n], d]));
		return { ...this.bare(old), slot: k, name, masterFx: structuredClone(this.MASTER), tracks: old.tracks.map((_, t) => {
			const d = places[t], blank = { synth: Array(8).fill(0), effects: [0, 0, 64, 64, 0, 127, 0, 0], lfo: { track: t, param: 0, shape1: 0, shape2: 1, update: 1 }, trigGroup: null };
			if (!d) return { model: 0, machine: "GND-EMPTY", level: 100, ...blank, routing: [0, 100, 64, 0, 0, 64, 0, 0], muteGroup: null };
			const [machine, v, level, pan, reverb] = d;
			return { model: cat.find(m => m.machine === machine).model, machine, level, ...blank, synth: [...v, 0, 0, 0, 0, 0, 0, 0, 0].slice(0, 8), routing: [0, this.VOL[9], pan, 0, reverb, 64, 0, 0], muteGroup: t === this.PLACE.c ? this.PLACE.o : null };
		}) };
	},
	drumPattern(s, part, p, k) {
		const old = models[0].d.patterns[p], hits = this.hits(s, part), n = this.steps(s, part), by = Object.fromEntries(Object.entries(hits).map(([d, l]) => [this.PLACE[d], l]));
		return { ...this.bare(old), slot: p, kit: k, length: n, totalLength: Math.ceil(n / 16) * 16, tempoMultiplier: "1X", swingAmount: 0, accent: { editAll: 0, steps: [] },
			tracks: old.tracks.map((t, i) => ({ ...structuredClone(t), trigs: (by[i] || []).map(h => h[0]), accent: [], slide: [] })),
			locks: Object.entries(by).filter(([, l]) => l.some(h => h[1] !== 9)).map(([t, l]) => ({ track: +t, param: 17, steps: l.filter(h => h[1] !== 9).map(([at, v]) => [at, this.VOL[v]]) })) };
	},
	/* a finished sound of the catalogue on each track: A's seven pages, B's machine and its seven, then BLEND and the texture, two hex digits a value (phoneLayers.js) */
	synthKit(s, k, name) {
		const old = models[1].d.kits[k], cat = models[1].d.catalogue, blank = Sixteen.blankSound({ tracks: [{ multiEnv: [0, 0, 127, 127, 0, 0] }] });
		const layer = b => ({ ...this.bare(old), more: undefined, slot: k, name, levels: Array(6).fill(100), tracks: blank.tracks.map(t => ({ ...structuredClone(t), extra: "0000", ...(b ? { pages: [...t.pages.slice(0, 7), [0, 64, 0, 24, 0, 0, 0, 0]], multiEnv: [0, 0, 0, 48, 0, 0] } : {}) })) });
		const A = layer(false), more = [layer(false), layer(false), layer(true), layer(true), layer(true)], B = more[2], page = (v, n) => Array.from({ length: 7 }, (_, i) => v.slice(n + i * 8, n + i * 8 + 8));
		s.synths.forEach(([sound, level, voices], t) => {
			const x = cat.sounds.find(q => q.name === sound), v = x && x.values.match(/../g).map(h => parseInt(h, 16)); if (!x || v.length !== 127) throw new Error("No sound " + sound);
			const a = cat.machines.find(m => m.name === x.machine), b = cat.machines.find(m => m.id === v[56]);
			Object.assign(A.tracks[t], { machine: a.id, machineName: a.name, pages: [...page(v, 0), A.tracks[t].pages[7]] });
			Object.assign(B.tracks[t], { machine: b.id, machineName: b.name, pages: [...page(v, 57), v.slice(113, 120).concat(Math.max(v[120], voices - 1))], multiEnv: v.slice(121) });
			A.levels[t] = level;
		});
		return { ...A, more };
	},
	synthPattern(s, part, p, k) {
		const old = this.bare(models[1].d.patterns[p]), n = this.steps(s, part), chordNotes = [], plain = Sixteen.blankSteps().tracks[0];
		const tracks = old.tracks.map((t, i) => {
			const l = this.notes(s, part)[i] || [], trig = l.map(x => x.s), on = new Set(trig);
			for (const x of l) for (const q of x.n.slice(1)) chordNotes.push([i, x.s, q]);
			return { ...t, transpose: plain.transpose, scale: plain.scale, key: plain.key, arp: structuredClone(plain.arp), trig, amp: trig, filter: trig, lfo: trig, notes: l.map(x => [x.s, x.n[0]]), chord: l.filter(x => x.n.length > 1).map(x => x.s), noteOff: [...new Set(l.map(x => x.s + x.len))].filter(e => e < n && !on.has(e)).sort((a, b) => a - b), slide: [] };
		});
		return { ...old, slot: p, kit: k, length: n, multiplier: "1X", swingAmount: 0, patternTranspose: 0, tracks, chordNotes, locks: [] };
	},
	/* ---- a part into the empty pattern p, its sounds into the empty kit k[j] (null: the kit is there already, kit: its number). who: the machines, 0 drums, 1 synths; g: an Undo step for each. true: all of it landed */
	async write(p, k, s, part, who, g, kit = k) {
		/* a machine that refuses, or a document that can't be made, ends only its own: the other one is waited for */
		const ok = await Promise.all(who.map(async (i, j) => { try {
			const send = async c => (await machines[i].send({ force: true, g: g[j], ...c })).ok;
			if (k && k[j] != null) {
				if (!i) { if (!await send({ op: "set", kind: "kit", doc: this.drumKit(s, k[j], s.kit) })) return false; }
				else if (!await send({ op: "set", kind: "kit", doc: this.synthKit(s, k[j], s.kit) })) return false;
			}
			const at = k && k[j] != null ? k[j] : kit[j];
			return send({ op: "set", kind: "pattern", doc: i ? this.synthPattern(s, part, p, at) : this.drumPattern(s, part, p, at) });
		} catch (e) { console.warn(e); return false; } }));
		return ok.every(Boolean);
	}
};
