// What a MIDI port's messages do in the browser version (source/elektron/web/page/mdmmMidiIn.js), without a browser. Exits 1 on a failure.
import { createRequire } from "module";
import path from "path";
const { MdmmMidiIn, MdmmMidiOut } = createRequire(import.meta.url)(path.join(import.meta.dirname, "../source/elektron/web/page/mdmmMidiIn.js"));
let failed = 0;
const check = (got, want, what) => { const a = JSON.stringify(got), b = JSON.stringify(want); if (a !== b) { failed++; console.log(`FAIL ${what}: ${a}, expected ${b}`); } else console.log("ok   " + what); };
function rig(track = 3) {
	const r = { track, time: 0, said: [] };
	r.midi = new MdmmMidiIn({ machine: d => r.said.push([...d]), track: (s, a, b, t) => r.said.push([s, a, b, "T" + (t + 1)]), selected: () => r.track, now: () => r.time });
	r.do = (port, ...messages) => { for (const m of messages) r.last = r.midi.take(m, port); const s = r.said; r.said = []; return s; };
	return r;
}
{
	const r = rig();
	check(r.do("A", [0x95, 60, 90], [0x95, 64, 80]), [[0x90, 60, 90, "T4"], [0x90, 64, 80, "T4"]], "a chord plays the selected track, on any channel, with its velocities");
	check(r.midi.held, [{ ch: 5, note: 60, t: 3 }, { ch: 5, note: 64, t: 3 }], "the page lights the keys held");
	r.track = 7;
	check(r.do("A", [0x85, 60, 0], [0x95, 64, 0], [0x90, 67, 1]), [[0x80, 60, 0, "T4"], [0x80, 64, 0, "T4"], [0x90, 67, 1, "T8"]], "keys end on the track they began on");
}
{
	const r = rig();
	check(r.do("A", [0xb0, 64, 127], [0x90, 60, 90], [0x80, 60, 0]), [[0x90, 60, 90, "T4"]], "the pedal holds a key let go");
	check(r.do("A", [0x90, 60, 50]), [[0x80, 60, 0, "T4"], [0x90, 60, 50, "T4"]], "the same key again under the pedal ends the old note first");
	check(r.do("A", [0xb0, 64, 0]), [], "pedal up: a key still down plays on");
	check(r.do("A", [0x80, 60, 0]), [[0x80, 60, 0, "T4"]], "and ends when let go");
}
{
	const r = rig();
	check(r.do("A", [0x90, 60, 90]).concat(r.do("B", [0x90, 60, 90], [0x80, 60, 0])), [[0x90, 60, 90, "T4"]], "the same key from a second port sounds once and does not end the first");
	check(r.do("A", [0x80, 60, 0]), [[0x80, 60, 0, "T4"]], "its own port ends it");
	r.time = 20; check(r.do("B", [0x90, 60, 90], [0x80, 60, 0]), [], "an echo after a short note is no new note");
	r.time = 200; check(r.do("B", [0x90, 60, 90]).length, 1, "a second keyboard plays the note later");
	check([r.midi.release("A"), r.midi.release("B"), r.said], [false, true, [[0x80, 60, 0, "T4"]]], "a port that goes away lets go its own keys");
}
{
	const r = rig();
	check(r.do("A", [0xb0, 74, 9], [0xc0, 5], [0xd0, 80], [0xb0, 2, 9]), [], "a controller's knobs and pads leave the sound alone");
	check(r.do("A", [0xe0, 0, 90], [0xb0, 1, 33]), [[0xe0, 0, 90, "T4"], [0xb0, 1, 33, "T4"]], "bend and wheel are the joystick");
	check(r.do("A", [0xf8], [0xfa]).concat(r.do("B", [0xf8])), [[0xf8], [0xfa]], "one port's clock");
	r.time = 1500; check(r.do("B", [0xf8]), [[0xf8]], "another's once that one is silent");
	check(r.midi.counts.inHost.total, 10, "every message counts, also those that do nothing");
}
{
	const r = rig(null);
	check(r.do("A", [0x92, 60, 90], [0xb2, 74, 9], [0xb2, 64, 127], [0x82, 60, 0]), [[0x92, 60, 90], [0xb2, 74, 9], [0xb2, 64, 127], [0x82, 60, 0]], "by channel everything goes to the machine as it came");
	check(r.do("A", [0x91, 60, 90], [0x92, 60, 90]).length, 2, "by channel two channels are two keys");
	r.track = 0;
	check(r.do("A", [0x81, 60, 0]), [[0x81, 60, 0]], "a key from before the change ends by its channel");
}
{
	const r = rig(null);
	r.do("A", [0xb2, 64, 127], [0x92, 60, 90], [0x82, 60, 0]); r.midi.release();
	check(r.do("A"), [[0xb2, 64, 0]], "changing the mode lifts the machine's pedal");
	r.do("A", [0xb2, 64, 127]); r.track = 3;
	check(r.do("A", [0xb2, 64, 0]), [[0xb2, 64, 0]], "a pedal from before the change comes up on its channel");
	r.do("A", [0xb0, 64, 127], [0x90, 60, 90], [0x80, 60, 0]); r.track = null;
	check(r.do("A", [0xb0, 64, 0]), [[0xb0, 64, 0], [0x80, 60, 0, "T4"]], "and one from the selected track's mode ends its notes");
}
{
	const r = rig();
	r.do("A", [0xb0, 64, 127]); r.midi.release("A");
	check(r.do("B", [0x90, 60, 90], [0x80, 60, 0]), [[0x90, 60, 90, "T4"], [0x80, 60, 0, "T4"]], "a port unplugged with only its pedal down lets the pedal go");
	r.do("B", [0xb0, 64, 127]); r.midi.release("A");
	check(r.do("B", [0x90, 60, 90], [0x80, 60, 0]).length, 1, "another port's pedal stays");
	const c = rig(null); c.do("A", [0xb2, 64, 127]); c.midi.release("A");
	check(c.do("A"), [[0xb2, 64, 0]], "by channel too");
}
{
	const port = () => { const p = { sent: [], send: b => { if (p.gone) throw new Error("gone"); p.sent.push([...b]); } }; return p; };
	const a = port(), b = port(), o = new MdmmMidiOut();
	check(o.send([0x90, 60, 90]), false, "no port chosen: nothing goes out");
	o.to(a); o.send([0x90, 60, 90]); o.send([0x93, 62, 90]); o.send([0x90, 64, 90]); o.send([0x80, 64, 0]); o.send([0xf8]); o.to(a);
	check(a.sent.length, 5, "the same port again changes nothing");
	a.sent = []; o.to(b); check(a.sent, [[0x80, 60, 0], [0x83, 62, 0]], "another port: what sounds on the old one ends there");
	check(b.sent, [], "and nothing of it goes to the new one");
	o.send([0x90, 60, 90]); o.send([0x90, 60, 80]); o.send([0x90, 60, 0]); b.sent = []; o.quiet(); o.quiet();
	check(b.sent, [[0x80, 60, 0]], "the page goes: what sounds ends, once");
	o.send([0x90, 61, 90]); b.gone = true; check([o.send([0x90, 62, 90]), (o.to(null), o.on.size)], [false, 0], "a port that went away stops nothing");
}
console.log(failed ? `${failed} FAILED` : "mdmm-web-midi-test: PASS");
process.exit(failed ? 1 : 0);
