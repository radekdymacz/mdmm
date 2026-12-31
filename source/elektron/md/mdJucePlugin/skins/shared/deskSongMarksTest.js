"use strict";
/* The marks on an arrangement cell (SongMarks in deskSongSlots.js, both editors, I-039): what a row's tempo, mutes and
   transpose say in the cell's small line, and what the tooltip says. A row with none says nothing.
     node deskSongMarksTest.js */
const fs = require("fs"), path = require("path"), vm = require("vm");

const ctx = vm.createContext({ console, document: undefined });
vm.runInContext(fs.readFileSync(path.join(__dirname, "deskSongSlots.js"), "utf8") + "\nthis.T = { SongMarks, SongLoop, songLength, stepLong, minutes, FirstTempo };", ctx);
const { SongMarks, SongLoop, songLength, stepLong, minutes, FirstTempo } = ctx.T;
let failures = 0;
const check = (ok, what) => { console.log((ok ? "  ok   " : "  FAIL ") + what); if (!ok) failures++; };
const text = (r, k = "md") => SongMarks.marks(r, k).text;

/* ---- none ---- */
check(text({ rep: 1 }) === "" && !SongMarks.marks({ rep: 1 }, "md").any, "MD, a plain row: no marks");
check(text({ rep: 2, ofs: 4, len: 8 }) === "", "repeats and a part are not marks (they keep their own signs)");
check(text({ rep: 1, mutes: [], bpm: undefined }) === "", "no mutes, no tempo: nothing");
check(text({ rep: 1, trn: 64, ttr: Array(12).fill(64) }, "mm") === "" && SongMarks.marks({ rep: 1, trn: 64 }, "mm").title === "", "MM, centred transpose: nothing, and no tooltip");
check(text({ type: "loop", to: 0, count: 2, bpm: 99 }) === "", "a command row has no marks");
check(text(null) === "", "no row: nothing");

/* ---- one thing ---- */
check(text({ rep: 1, bpm: 120 }) === "120", "BPM only: the number");
check(text({ rep: 1, mutes: [2, 5, 7] }) === "M3", "mutes only: M and the count");
check(text({ rep: 1, mutes: [0] }, "mm") === "M1", "one mute: M1");
check(text({ rep: 1, trn: 66 }, "mm") === "+2", "transpose up: +2");
check(text({ rep: 1, trn: 61 }, "mm") === "-3", "transpose down: -3");
const t = Array(12).fill(64); t[3] = 67;
check(text({ rep: 1, ttr: t }, "mm") === "T±", "per-track transpose only: T±");

/* ---- together, in the order tempo, mutes, transpose, per track ---- */
check(text({ rep: 1, bpm: 120, mutes: [1, 2, 3], trn: 66 }, "mm") === "120 M3 +2", "BPM, mutes and transpose: 120 M3 +2");
check(text({ rep: 1, bpm: 87, mutes: [4], trn: 63, ttr: t }, "mm") === "87 M1 -1 T±", "all four: 87 M1 -1 T±");
check(text({ rep: 1, bpm: 300, mutes: Array.from({ length: 16 }, (_, k) => k) }) === "300 M16", "the widest MD mark: 300 M16");

/* ---- the letter codes and the markup ---- */
const codes = (r, k = "md") => SongMarks.marks(r, k).codes;
check(codes({ rep: 1 }) === "" && SongMarks.html({ rep: 1 }, "md") === "", "a plain row: no codes and no markup at all");
check(codes({ rep: 1, bpm: 120, mutes: [1, 2, 3], trn: 66, ttr: t }, "mm") === "BM±T", "all four: codes in the order B tempo, M mutes, ± transpose, T per track");
check(codes({ rep: 1, mutes: [3] }) === "M" && codes({ rep: 1, bpm: 90 }) === "B" && codes({ rep: 1, trn: 66 }, "mm") === "±" && codes({ rep: 1, ttr: t }, "mm") === "T", "one code for one thing");
const h = SongMarks.html({ rep: 1, bpm: 120, mutes: [1] }, "md");
check(/data-rowmarks="1"/.test(h) && /<span class="rt">120 M1<\/span>/.test(h) && /<span class="rg">BM<\/span>/.test(h), "the markup holds the words, the codes present and the click hook: " + h);

/* ---- the tooltip ---- */
const tip = SongMarks.marks({ rep: 1, bpm: 120, mutes: [7, 1], trn: 66, ttr: t }, "mm").title;
check(/Tempo 120 BPM/.test(tip) && /Muted: T2, M2/.test(tip) && /Transpose \+2/.test(tip) && /Per track: T4 \+3/.test(tip), "MM tooltip names tempo, the muted tracks (sorted), transpose, per-track values: " + tip);
check(/Muted: Track 3, Track 16/.test(SongMarks.marks({ rep: 1, mutes: [15, 2] }, "md").title), "MD tooltip names the tracks");
check(SongMarks.marks({ rep: 1, bpm: 90 }, "md").any === true, "any is true when there is a mark");

/* ---- how long it is: each row's own tempo, loops, jumps, one round of a song that goes on for ever ---- */
{
	const sum = (rows, again = n => n - 1, long = () => 1) => { const s = songLength(rows, 120, () => 16, long, again); return [s.steps, Math.round(s.seconds * 100) / 100].join(); };
	check(sum([{ pat: 0, rep: 4, bpm: 125 }, { pat: 0, rep: 4, bpm: 90 }, { type: "end" }]) === "128,18.35", "125 and 90 BPM: " + sum([{ pat: 0, rep: 4, bpm: 125 }, { pat: 0, rep: 4, bpm: 90 }]));
	const l = [{ pat: 0, rep: 1 }, { pat: 1, rep: 1, bpm: 60 }, { type: "loop", to: 0, count: 2 }, { type: "end" }];
	check(sum(l) === "64,14", "a loop plays again, at the tempo it came back with: " + sum(l)); check(sum(l, n => n) === "96,22", "one that goes back twice: " + sum(l, n => n));
	check(sum([{ pat: 0, rep: 1 }, { type: "loop", to: 0, count: Infinity }]) === "16,2" && sum([{ type: "jump", to: 2 }, { pat: 0, rep: 9 }, { pat: 0, rep: 1 }]) === "16,2" && sum([{ pat: 0, rep: 1 }], undefined, () => stepLong("2X")) === "16,1" && sum([]) === "0,0", "one round, a jump, a fast pattern, an empty song");
	check(minutes(59.6) === "1:00" && minutes(18.35) === "0:18", "as minutes and seconds");
}
/* ---- a row's own tempo, and the song's first row ---- */
{
	const r = [{ pat: 0 }, { pat: 1 }, { type: "end" }], e = (...a) => JSON.stringify(FirstTempo.edit(r, ...a));
	check(e(0, 1, 90, 125.2) === "[0,125]", "the first row gets the tempo that plays"); r[0].bpm = 125; r[1].bpm = 90;
	check(e(0, 1, 91, 90) === "null" && e(0, 1, undefined, 90) === "[0,null]", "and loses it with that row");
	r[1].bpm = 90; check(e(0, 1, undefined, 90) === "null", "a tempo it had on its own stays");
	delete r[0].bpm; delete r[1].bpm; check(e(0, 0, 90, 125) === "null", "the first row itself: nothing more");
}
/* ---- the song that goes round (SongLoop) ---- */
{
	const a = { pat: 0, rep: 1 }, b = { pat: 1, rep: 1 }, end = { type: "end" }, l = { type: "loop", to: 0, count: Infinity };
	check(!SongLoop.on([a, b, end]) && SongLoop.end([a, b, end]) === 2 && SongLoop.next([a, b, end], 1) === 2 && SongLoop.next([a, b, end], 2) === 2, "no loop: a row is added before END");
	check(SongLoop.on([a, b, l, end]) && SongLoop.row([a, b, l, end]) === 2 && [1, 2, 3].every(i => SongLoop.next([a, b, l, end], i) === 2) && SongLoop.next([a, b, l, end], 0) === 1, "the song goes round: a row is added before its loop");
	check(!SongLoop.on([a, { ...l, count: 4 }, end]) && !SongLoop.on([a, b, { ...l, to: 1 }, end]) && !SongLoop.on([l, a, end]) && !SongLoop.on([end]), "a loop that ends, one of a part and one in the middle are the person's own");
	check(/disabled/.test(SongLoop.key([end])) && /aria-pressed="true"/.test(SongLoop.key([a, l, end])), "the key: off without a pattern, lit while the song goes round");
}
console.log(failures ? `deskSongMarksTest: ${failures} failure(s)` : "deskSongMarksTest: PASS");
process.exit(failures ? 1 : 0);
