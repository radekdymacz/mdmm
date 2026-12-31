"use strict";
/* The scale grid (1.0): every pad is a note of the chosen scale, a row up is a fourth higher. The scales, the key and the
   places are the phone version's (web/phone/phoneModel.js SCALES, phonePages.js deg / notesOf), so what the fingers learn on
   one works on the other; deskScalesTest.js holds the two together. d: a pad's place in the scale, 0 the key note at the
   lower left. The letter keys follow: A S D F G H J K L are the places from the key note up, W E T Y U O P the same places an
   octave higher. Pure, no page. ES2020. */
const Scales = (() => {
	const ALL = { Minor: [0, 2, 3, 5, 7, 8, 10], Major: [0, 2, 4, 5, 7, 9, 11], Dorian: [0, 2, 3, 5, 7, 9, 10], Phrygian: [0, 1, 3, 5, 7, 8, 10], Lydian: [0, 2, 4, 6, 7, 9, 11], Harmonic: [0, 2, 3, 5, 7, 8, 11],
		"Minor 5": [0, 3, 5, 7, 10], "Major 5": [0, 2, 4, 7, 9], Blues: [0, 3, 5, 6, 7, 10], "All notes": [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11] };
	const SHARP = ["C", "C♯", "D", "D♯", "E", "F", "F♯", "G", "G♯", "A", "A♯", "B"], FLAT = ["C", "D♭", "D", "E♭", "E", "F", "G♭", "G", "A♭", "A", "B♭", "B"];
	const flat = (root, scale) => [5, 10, 3, 8, 1].includes((root + ({ Major: 0, Lydian: 7, Dorian: 10, Phrygian: 8, "Major 5": 0 }[scale] ?? 3)) % 12);
	const names = (root, scale) => flat(root, scale) ? FLAT : SHARP;
	const mod = (d, L) => ((d % L) + L) % L;
	const note = (g, base, d) => { const a = ALL[g.scale], L = a.length; return base + g.root + 12 * Math.floor(d / L) + a[mod(d, L)]; };
	/* the notes a pad plays: one, or a chord of three in the scale; those over the top of MIDI are left out */
	const notes = (g, base, d) => { const L = ALL[g.scale].length; return (g.chord ? L === 12 ? [0, 4, 7] : L < 7 ? [0, 2, 3] : [0, 2, 4] : [0]).map(i => note(g, base, d + i)).filter(n => n >= 0 && n <= 127); };
	const rowUp = scale => { const L = ALL[scale].length; return L === 12 ? 5 : L >= 7 ? 3 : 2; };
	/* the pads, top row first: {d, n, kind} kind "root", "fifth" or "" */
	const cells = (g, base, cols, rows) => { const a = ALL[g.scale], up = rowUp(g.scale), out = [];
		for (let y = rows - 1; y >= 0; y--) for (let x = 0; x < cols; x++) { const d = y * up + x, i = a[d % a.length]; out.push({ d, n: note(g, base, d), kind: i === 0 ? "root" : i === 7 ? "fifth" : "" }); }
		return out; };
	const LOW = ["A", "S", "D", "F", "G", "H", "J", "K", "L"], HIGH = ["W", "E", "T", "Y", "U", "O", "P"];
	const letter = (scale, k) => { const i = LOW.indexOf(k), j = HIGH.indexOf(k); return i >= 0 ? i : j >= 0 ? ALL[scale].length + j : null; };
	const valid = g => ({ on: !!(g && g.on), root: g && Number.isInteger(g.root) && g.root >= 0 && g.root < 12 ? g.root : 0, scale: g && ALL[g.scale] ? g.scale : "Minor", chord: false });
	return { ALL, names, note, notes, rowUp, cells, letter, valid };
})();
if (typeof module !== "undefined") module.exports = { Scales };
