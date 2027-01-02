#!/usr/bin/env node
// The browser version's module without a browser: the machine and the desk as two instances of the WebAssembly module, their
// packets carried by hand as the page's script does (source/elektron/web/page/mdmmWeb.js). Exits 1 on a failure.
//   node scripts/mdmm-web-test.mjs [folder with mdmm.js, default temp/web | a page ("Machinedrum Editor.html")]
//     A page is tested as it is, with the originals' data in it (scripts/mdmm-web-original.mjs): needs only node.
import { rig, check, count, both } from "./mdmm-web-rig.mjs";

for (const mono of both) {
	console.log(mono ? "Monomachine" : "Machinedrum");
	const a = await rig(mono), doc = a.last("machine")?.doc;
	check(doc?.lifecycle === "ready" && (!doc.loading || doc.loading.done === doc.loading.total) && !!a.pattern(), "ready, its pattern read", JSON.stringify([doc?.loading, a.pattern()?.length]));
	check(!/with a ROM/i.test(doc?.capabilities.about), "no offer of a ROM", doc?.capabilities.about);
	a.peak = 0; a.run(300); check(a.peak < 0.001, "silent while stopped");
	a.busy = 0; const from = a.frames;
	check(a.do({ op: "play" }, 4000)?.ok && a.last("telemetry")?.playing, "plays");
	check(a.peak > 0.05 && a.peak < 1.5, "sounds", a.peak.toFixed(2));
	const load = a.busy / ((a.frames - from) / 44.1);
	check(load < 0.5, "faster than real time", (load * 100).toFixed(1) + " %");
	/* every track panned to one side, then to the other: the two outputs are two channels */
	const pan = v => { for (let t = 0; t < (mono ? 6 : 16); t++) a.do(mono ? { op: "param", t, page: 1, i: 6, v, k: 0 } : { op: "param", k: 0, t, i: 18, v }, 10); a.run(1500); a.sides = [0, 0]; a.run(2500); return a.sides[0] / (a.sides[1] || 1e-12); };
	const left = pan(0), right = pan(127);
	check(left > 4 && right < 0.25, "in stereo", `panned left ${left.toFixed(1)}, right ${right.toFixed(2)} (left over right)`);
	a.do({ op: "stop" });

	/* an edited value stays on screen, also when the page is seconds behind the sound */
	const shown = i => { const t = a.page.filter(m => m.type === "doc" && m.kind === "workingKit").pop().doc.tracks[1]; return mono ? t.pages[1][i] : t.effects[i]; };
	for (const lag of [0, 700, 1500, 3000]) {
		a.lag = lag;
		const was = shown(2), seen = new Set();
		let v;
		for (let n = 1; n <= 20; n++) { v = (was + n * 2) % 128; a.say(mono ? { op: "param", t: 1, page: 1, i: 2, v, k: 0, g: lag + 1, id: ++a.id } : { op: "param", k: 0, t: 1, i: 10, v, g: lag + 1, id: ++a.id }); a.run(16); }
		for (let n = 0; n < 80; n++) { a.run(100); seen.add(shown(2)); }
		check(seen.size === 1 && seen.has(v), `a turned value stays, the page ${lag} ms behind`, `${was} > ${v}: ${[...seen]}`);
	}
	a.lag = 0; a.run(500);

	check(a.do({ op: "useRom", name: "x" })?.ok === false, "a ROM command is refused");
	const state = () => { a.toMachine(Uint8Array.of(71)); a.run(50); return Buffer.from(a.state || []); };
	const before = state();
	check(before.length > 1000, "gives its state", before.length);
	a.toMachine(Uint8Array.of(77, 0xb0, mono ? 48 : 16, 5));	a.run(50);	/* a parameter of track 1 */
	check(Buffer.compare(before, state()) !== 0, "a turned parameter is in it");
	const b = await rig(mono); b.toMachine(a.state); b.run(2000); b.toMachine(Uint8Array.of(71)); b.run(50);
	check(b.state && Buffer.compare(Buffer.from(a.state), Buffer.from(b.state)) === 0, "another machine takes it and gives the same");
	check(b.last("machine")?.doc.lifecycle === "ready" && b.pattern() === a.pattern(), "its desk reads the same pattern");
}
console.log(count.failed ? `${count.failed} FAILED` : "mdmm-web-test: PASS");
process.exit(count.failed ? 1 : 0);
