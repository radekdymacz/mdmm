"use strict";
/* One Undo in the browser version: the Undo key takes back the newest step, whatever it was. The machine's document has its own list
   (deskHistory.h), and this page only knows its counts; a change of a sample slot is not in it, nor are the values of a sample that no track
   plays. So this keeps the order of all steps, and what the slots held before and after.
     a step       {words, doc (how many steps of the machine's list), smp (slot -> what it held, what it holds), own (a slot's values)}
     together()   several changes as one step: a sound into a slot and onto a track
   A step that is only the machine's own is taken back by the machine as before (undo() is false then). No page in here. */
const StepList = (() => {
	let host = null, list = [], undone = [], slots = null, u = 0, r = 0, fresh = true, calm = 0, join = null, busy = false, asked = 0, order = 0, words = "", press = 0, down = false;
	const KEPT = 20e6;	/* samples kept for Undo: 40 MB, more than six full sample memories */
	const top = () => list[list.length - 1] || null, wait = ms => new Promise(ok => setTimeout(ok, ms)), two = n => String(n).padStart(2, "0");
	const until = async (f, ms) => { for (const e = Date.now() + ms; !f();) { if (Date.now() > e) return false; await wait(15); } return true; };
	const plain = e => !e.smp.size && !e.own.size && e.doc <= 1;	/* the machine's own undo does it */
	const changed = () => { if (host) host.changed(); };
	function add(w) { const e = { words: w, doc: 0, smp: new Map(), own: new Map(), order, at: Date.now(), press }; list.push(e); undone = []; return e; }
	function into(w) { if (!join) return add(w); undone = []; return join.entry || (join.entry = add(join.words)); }

	/* ---- the machine's list: its counts say what happened to it ---- */
	function doc(h) {
		const n = h.undoCount || 0, m = h.redoCount || 0, dn = n - u, dm = m - r; u = n; r = m;
		if (fresh || busy || !dn && !dm) { fresh = false; return; }
		if (dn > 0 && dm < 0 && asked) { asked = Math.max(0, asked - dn); for (let i = 0; i < dn; i++) { const e = undone.pop(); if (e) list.push(e); } }	/* done again elsewhere */
		else if (dn > 0) for (let i = 0; i < dn; i++) into("").doc++;
		else if (dn < 0) for (let i = 0; i < -dn; i++) {
			let k = list.length - 1; while (k >= 0 && !list[k].doc) k--; if (k < 0) break;
			const e = list[k]; if (plain(e)) { list.splice(k, 1); if (dm > 0) undone.push(e); } else e.doc--;
		}
		else if (!m) undone = undone.filter(e => !e.doc);	/* a drag that goes on after an undo */
		changed();
	}

	/* ---- the 48 slots: what changed in them is a step, whoever did it ---- */
	const sign = s => !s || s.empty ? "" : [s.length, s.rate, s.name, s.loop ? s.loop.start + "-" + s.loop.end : "", (s.peaks || []).join()].join("|");
	const held = (s, i) => { const x = s && !s.empty ? host.slot(i) : null; return x ? { pcm: x.pcm, rate: x.rate, name: String(s.name || "").trim(), loop: s.loop || null } : null; };
	function bank(d) {
		const rom = d && d.rom; if (!rom || !host) return;
		if (!slots || Date.now() < calm && !order) { slots = rom.map((s, i) => ({ sign: sign(s), held: held(s, i) })); return; }
		let e = null;
		rom.forEach((s, i) => {
			const x = sign(s), old = slots[i]; if (x === old.sign) return; const now = held(s, i); slots[i] = { sign: x, held: now }; if (busy) return;
			const t = top(); e = e || (!join && order && t && t.order === order && t.smp.size ? t : into(words || "slot " + two(i + 1)));
			const c = e.smp.get(i); if (c) c.after = now; else e.smp.set(i, { before: old.held, after: now });
		});
		if (!e) return; undone = [];
		let n = 0; for (let k = list.length - 1; k >= 0; k--) { for (const c of list[k].smp.values()) n += (c.before ? c.before.pcm.length : 0) + (c.after ? c.after.pcm.length : 0); if (n > KEPT && k < list.length - 1) { list.splice(0, k + 1); break; } }
		changed();
	}
	/* the values of a sample on no track, known by key; null: as it is */
	function own(key, before, after) {
		if (busy || !host) return; const t = top(), on = !join && t && !t.doc && !t.smp.size && t.own.has(key) && t.press === press && (down || Date.now() - t.at < 800), e = on ? t : into(host.ownWords(key));
		const c = e.own.get(key); if (c) c.after = after; else e.own.set(key, { before, after }); e.at = Date.now(); e.press = press; undone = []; changed();
	}

	/* what goes out: whose change the next news are */
	const two1 = m => "slot " + two(m.slot + 1), SAMPLE = { sampleErase: m => `${two1(m)} erased`, sampleEraseAll: () => "all samples erased", samplePaste: m => `paste into ${two1(m)}`, ramToRom: m => `RAM ${m.ram + 1} into ${two1(m)}`, sampleName: m => `name of ${two1(m)}` };
	function sent(m) { if (m.op === "redo") asked++; else if (m.op === "undo") asked = 0; if (SAMPLE[m.op]) will(SAMPLE[m.op](m)); }
	function will(w) { order++; words = w; }
	function hear(m) {
		if (m.type === "reset") { list = []; undone = []; slots = null; u = r = asked = order = 0; words = ""; fresh = true; calm = Date.now() + 1500; join = null; }
		else if (m.type === "machine") doc(m.doc.history || {}); else if (m.type === "samples") bank(m.doc);
	}

	/* ---- back and again ---- */
	async function command(op) { const n = u; let bad = ""; Bridge.send({ op }, { onResult: q => { if (!q.ok) bad = (q.errors || [])[0] || "The machine did not take it."; } }); await until(() => u !== n || bad, 2000); return bad; }
	async function put(e, again) {
		const l = [...e.smp].map(([i, c]) => [i, again ? c.after : c.before]).sort((a, b) => !!a[1] - !!b[1]);	/* what is emptied first makes the room */
		for (const [i, x] of l) {
			if (!x) { if (!slots[i].held) continue; await until(() => !host.erasing(), 6000); host.erase(i);	/* one at a time: the machine is at it a little longer than the slot holds something */
				if (!await until(() => !slots[i].held && !host.erasing(), 6000)) return "The slot could not be emptied."; continue; }
			await until(() => !host.erasing(), 6000); const q = await host.load(i, x); if (q) return q; await until(() => slots[i].held && Math.abs(slots[i].held.pcm.length - x.pcm.length) <= 1, 3000);
		}
		return "";
	}
	async function go(e, again, drop) {
		busy = true; (again ? undone : list).pop(); changed(); let bad = "";
		try {
			if (!again) for (let i = 0; i < e.doc && !bad; i++) bad = await command("undo");
			if (!bad) bad = await put(e, again);
			for (const [k, c] of e.own) host.own(k, again ? c.after : c.before);
			if (again) for (let i = 0; i < e.doc && !bad; i++) bad = await command("redo");
		} finally { busy = false; if (!drop) (again ? list : undone).push(e); changed(); }
		if (bad) host.say(bad); else if (!drop) host.say(`${again ? "Done again" : "Undone"}: ${e.words}`);
	}
	/* true: this has it, or nothing is to be done now */
	function step(l, again) { if (!host) return false; if (busy || join || host.sending()) { host.say("One moment: a sample is on its way."); return true; } const e = l[l.length - 1]; if (!e) return !again ? false : true; if (plain(e)) return false; go(e, again); return true; }

	return {
		connect(h) { host = h; Bridge.onSend(sent); Bridge.onMessage(hear); addEventListener("pointerdown", () => { press++; down = true; }, true); for (const t of ["pointerup", "pointercancel"]) addEventListener(t, () => { down = false; }, true); },
		hear, own, will, top, undo: () => step(list, false), redo: () => step(undone, true),
		/* run() with all its changes as one step, or as more of the step e when that is still the newest. Returns the step, null: nothing changed */
		async together(w, run, e) { if (join) { await run(); return join && join.entry; } const j = join = { words: w, entry: e && top() === e ? e : null }; try { if (j.entry) j.entry.words = w; await run(); } finally { if (join === j) join = null; } changed(); return j.entry; },
		/* the running together() by other words: less was done than asked */
		name(w) { if (join) { join.words = w; if (join.entry) join.entry.words = w; } },
		/* run() sends edits of the machine's document: done when they are in its list */
		async edit(run) { const n = u; run(); await until(() => u !== n, 1000); },
		/* a step taken back as if it had never been */
		async drop(e) { if (top() !== e || busy) return false; await go(e, false, true); return true; },
		get busy() { return busy; }, get undos() { return list.length + Math.max(0, u - list.reduce((n, e) => n + e.doc, 0)); }, get redos() { return undone.length; },
		/* the words of the newest step when they are not the machine's */
		tip(again) { const l = again ? undone : list, e = l[l.length - 1]; return e && e.words || ""; }
	};
})();
if (typeof module !== "undefined") module.exports = { StepList };
