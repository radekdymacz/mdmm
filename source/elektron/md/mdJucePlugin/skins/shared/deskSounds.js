"use strict";
/* Finished sounds by kind, by name and by ear (both editors): the window under the Kit page's SOUNDS key.
   The list is the desk's (catalogue.sounds: name, kind, from, machine) and soundPut puts number n of it on the track, which keeps
   its LEVEL. A click on a sound, or an arrow key, puts it there and plays it: with the track's next hit while the beat runs, else
   at once. All of it is one trial of the core (trialBegin / trialEnd, deskCore.h Core::trial) under one gesture, so one undo step:
   Put back (Esc) takes it back, Keep (Enter, or a click outside) leaves it. Another edit in between ends the trial, kept.
   connect(page): send(message, options), gesture(), list(), track() -> {t, k, machine, label}, refused() -> a reason or "",
   recording(), heard(t): the running pattern plays the track by itself, vel(), toast(text). */
const SoundPick = (() => {
	const KINDS = [["kick", "Kick"], ["snare", "Snare"], ["clap", "Clap"], ["hat", "Hat"], ["cymbal", "Cymbal"], ["tom", "Tom"], ["perc", "Percussion"], ["tone", "Tone"], ["sample", "Samples"],
		["saw", "Saw and pulse"], ["fm", "FM"], ["digital", "Digital"], ["chip", "Chip"], ["voice", "Voice"], ["sine", "Sine and noise"], ["drums", "Drums"]];
	/* 24 x 24, as the phone's */
	const DRUM = "M12 4a8 8 0 1 0 0 16 8 8 0 0 0 0-16zM12 9.5a2.5 2.5 0 1 0 0 5 2.5 2.5 0 0 0 0-5zM6 18l-2 3M18 18l2 3";
	const ICON = { kick: DRUM, drums: DRUM, snare: "M4 9c0-2 3.6-3.5 8-3.5S20 7 20 9s-3.6 3.5-8 3.5S4 11 4 9zM4 9v6c0 2 3.6 3.5 8 3.5s8-1.5 8-3.5V9M8 12.2v5.8M12 12.5v6M16 12.2v5.8",
		clap: "M7 21c-3-2-3.5-5-2-8l3-6 1.5.8L8 12l5-7 1.5 1.2L11 12l5-5 1.3 1.3-6 8.7M17 3v2.5M21 5l-2 1.8M21.5 9.5H19", hat: "M3 9.5c3-1.5 15-1.5 18 0M3 12.5c3 1.5 15 1.5 18 0M12 3v5.5M12 13.5V21M8 21h8",
		cymbal: "M3 11 20 5.5M3 11c3 1 14-2.5 17-5.5M12 8.5V21M8 21h8", tom: "M4 7c0-2 3.6-3 8-3s8 1 8 3-3.6 3-8 3-8-1-8-3zM4 7v10c0 2 3.6 3 8 3s8-1 8-3V7",
		perc: "M12 3a5 5 0 1 0 0 10 5 5 0 0 0 0-10zM12 13v8M10.5 7h.01M13.5 9h.01", tone: "M2 12c3-9 7-9 10 0s7 9 10 0", sine: "M2 12c3-9 7-9 10 0s7 9 10 0", sample: "M3 12h2M7 8v8M10 5v14M13 9v6M16 6v12M19 10v4M22 12h-1",
		saw: "M2 17 9 7v10l7-10v10l6-9", fm: "M2 12c1-8 2-8 3 0s2 8 3 0 2-8 4 0 3 8 5 0 3-8 5 0", digital: "M2 12h2V8h3V5h3v4h2v7h3v3h3v-5h2v-2h2", chip: "M2 17h3V7h6v10h3V7h6v10h2", voice: "M4 12c3-5 13-5 16 0-3 5-13 5-16 0zM4 12h16" };
	const icon = d => `<svg class="sndicon" viewBox="0 0 24 24" aria-hidden="true"><path d="${d}"/></svg>`;
	const text = s => String(s).replace(/[&<>"]/g, c => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" })[c]);
	/* the places in the list that fit: every word typed is in the name, the kit it is from or the machine; no word: the kind.
	   Spaces and hyphens do not count: hihat, hi-hat and hi hat find the same */
	const plain = s => String(s).toLowerCase().replace(/[\s-]+/g, "");
	function find(list, kind, words) {
		const w = words.split(/\s+/).map(plain).filter(Boolean), at = [];
		list.forEach((s, n) => { const all = [s.name, s.from, s.machine, s.kind].map(plain).join(" "); if (w.length ? w.every(x => all.includes(x)) : s.kind === kind) at.push(n); });
		return at;
	}
	/* the kind the window opens on: that of the track's own machine, else the first there is */
	const kindOf = (list, machine) => (list.find(s => s.machine === machine) || list[0] || {}).kind;

	/* the sound a track has now, by its values: {machine, values: a number each}; a changed one is none, -1. own: the places
	   that need not fit (VOL, which the list levels; the depth of an LFO that moved another track); the one that fits there
	   too goes first */
	function present(list, tr, own = []) {
		if (!tr.values) return -1;
		const fits = (s, loose) => s.machine === tr.machine && s.values?.length === tr.values.length * 2 && tr.values.every((v, i) => (loose && own.includes(i)) || parseInt(s.values.substr(i * 2, 2), 16) === v);
		const n = list.findIndex(s => fits(s, false)); return n >= 0 ? n : list.findIndex(s => fits(s, true));
	}

	let page = null, pop = null, anchor = null, now = null, kind = "", words = "", off = 0;
	const q = s => pop && pop.querySelector(s);
	const there = () => !!page && page.list().length > 0;
	/* the key of an empty track (GND-EMPTY, the Kit page): opens the same window */
	const emptyKey = () => there() ? `<button class="akey sndkey" data-soundpick title="Finished sounds, by kind and by name">${icon(ICON.sample)}Choose a sound</button>` : "";
	const key = () => there() ? `<button class="akey sndkey" id="sndbtn" aria-haspopup="dialog" aria-expanded="${!!pop}" title="Finished sounds, by kind and by name: a click puts one on the track and plays it">${icon(ICON.sample)}Sounds</button>` : "";
	/* n: the sound on the track, ok: the one the machine has; g: something was tried */
	const start = tr => { const n = present(page.list(), tr, page.own); return { t: tr.t, k: tr.k, was: page.list()[n]?.name || tr.machine, g: 0, n, ok: n }; };

	function open(a) {
		const no = page.refused(); if (no) { page.toast(no); return; }
		close(true);
		const tr = page.track(); now = start(tr); words = ""; kind = page.list()[now.n]?.kind || kindOf(page.list(), tr.machine); anchor = a;
		pop = document.createElement("div");
		pop.className = "machpop sndpop"; pop.id = "sndpop"; pop.setAttribute("role", "dialog"); pop.setAttribute("aria-label", "Sounds");
		pop.innerHTML = `<div class="mp-fams"></div><div class="mp-right"><div class="mp-head"><input id="sndfind" type="search" placeholder="Find a name" aria-label="Find a sound by name" autocomplete="off" spellcheck="false"><span class="note"></span></div><div class="mp-grid sndgrid" role="listbox" aria-label="Sounds"></div></div>
			<div class="mp-foot"><div class="mp-prev" role="status"></div><div class="sndend"><button data-snd="back"><kbd>Esc</kbd>Put back</button><button data-snd="keep"><kbd>Enter</kbd>Keep</button></div></div>`;
		document.body.appendChild(pop); a?.setAttribute("aria-expanded", "true");
		draw(); place();
		const on = q('.mk[aria-selected="true"]'), grid = q(".sndgrid"); if (on) grid.scrollTop += on.getBoundingClientRect().top - grid.getBoundingClientRect().top - (grid.clientHeight - on.offsetHeight) / 2;
		(on || q(".mk"))?.focus({ preventScroll: true });
	}
	function place() {
		if (!pop || !anchor) return;
		if (!anchor.isConnected) anchor = document.getElementById("sndbtn") || anchor;
		const r = anchor.getBoundingClientRect();
		pop.style.top = r.bottom + scrollY + 6 + "px"; pop.style.left = Math.max(16, Math.min(r.left + scrollX, innerWidth - pop.offsetWidth - 16)) + "px";
		pop.style.setProperty("--room", Math.max(150, innerHeight - r.bottom - 170) + "px");
	}
	function draw() {
		if (!pop) return;
		const list = page.list(), at = find(list, kind, words), seen = q(".sndgrid").scrollTop, was = document.activeElement?.dataset?.n;
		q(".mp-fams").innerHTML = KINDS.filter(([k]) => list.some(s => s.kind === k)).map(([k, name]) => `<button class="mf" data-kind="${k}" aria-pressed="${!words.trim() && k === kind}">${icon(ICON[k])}<span>${name}</span></button>`).join("");
		q(".mp-head .note").textContent = at.length === 1 ? "1 sound" : at.length + " sounds";
		q(".sndgrid").innerHTML = at.map(n => `<button class="mk" role="option" data-n="${n}" aria-selected="${n === now.n}" aria-pressed="${n === now.n}" title="${text(list[n].name)}: ${text(list[n].machine)}, from ${text(list[n].from)}"><b>${text(list[n].name)}</b><span>${text(list[n].from)}</span></button>`).join("") || `<p class="sndnone">No sound has this name.</p>`;
		q(".sndgrid").scrollTop = seen; if (was != null) q(`.mk[data-n="${was}"]`)?.focus({ preventScroll: true });
		line();
	}
	function line() {
		const s = page.list()[now.n], tr = page.track();
		q(".mp-prev").innerHTML = s ? `<b>${text(tr.label)}</b> ${text(s.name)} · ${text(s.machine)}<br>${now.g ? "was " + text(now.was) : "on the track now"}` : `<b>${text(tr.label)}</b> ${text(now.was)}<br>click a sound to hear it`;
		q('[data-snd="back"]').disabled = q('[data-snd="keep"]').disabled = !now.g;
	}
	/* sound n onto the track, then its note: never before the machine took it */
	function hear(n) {
		const no = page.refused(), w = now; if (no) { page.toast(no); return; }
		if (w.n === n && w.ok === n) { note(w.t); return; }
		if (!w.g) { w.g = page.gesture(); page.send({ op: "trialBegin", g: w.g }); }
		w.n = n; mark();
		page.send({ op: "soundPut", k: w.k, t: w.t, n, g: w.g }, { onResult: r => {
			if (now !== w || w.n !== n) { if (r?.ok) w.ok = n; return; }
			if (r && !r.ok) { w.n = w.ok; mark(); page.toast(r.errors?.[0] || "The machine did not take it."); return; }
			w.ok = n; note(w.t);
		} });
	}
	function mark() { pop?.querySelectorAll(".mk").forEach(b => { const on = +b.dataset.n === now.n; b.setAttribute("aria-selected", on); b.setAttribute("aria-pressed", on); }); if (pop) line(); }
	function note(t) {
		if (page.heard(t)) return;
		if (page.recording()) { page.toast("Recording: the sound is on the track, but no note plays (it would be recorded)."); return; }
		clearTimeout(off); page.send({ op: "noteOn", t, vel: page.vel(), pitch: 0 }); off = setTimeout(() => page.send({ op: "noteOff", t, pitch: 0 }), 400);
	}
	function close(keep) {
		if (!pop) return;
		const w = now; pop.remove(); pop = null; now = null; (document.getElementById("sndbtn") || anchor)?.setAttribute("aria-expanded", "false");
		if (!w.g) return;
		page.send({ op: "trialEnd", g: w.g, keep: !!keep }, { onResult: r => { if (!keep && r?.ok) page.toast(r.note || "Something else was changed after it: the sound stays. Undo goes back step by step."); } });
	}
	/* the page drew again: another track, kit or page ends it, kept */
	function follow() {
		if (!pop) return;
		const tr = page.refused() ? null : page.track();
		if (!tr || tr.t !== now.t || tr.k !== now.k || !document.getElementById("sndbtn")) close(true); else place();
	}
	function step(d) {
		const all = [...pop.querySelectorAll(".mk")], i = all.indexOf(document.activeElement), b = all[i < 0 ? 0 : Math.max(0, Math.min(all.length - 1, i + d))];
		if (b && (i < 0 || b !== all[i])) { b.focus(); hear(+b.dataset.n); }
	}
	if (typeof document !== "undefined") {
		document.addEventListener("click", e => {
			const a = e.target.closest?.("#sndbtn"); if (a) { pop ? close(true) : open(a); return; }
			if (e.target.closest?.("[data-soundpick]")) { const k = document.getElementById("sndbtn"); if (k && !pop) open(k); return; }
			if (!pop) return;
			if (!e.target.closest?.("#sndpop")) { close(true); return; }
			const k = e.target.closest(".mf"), m = e.target.closest(".mk"), end = e.target.closest("[data-snd]");
			if (k) { kind = k.dataset.kind; words = q("#sndfind").value = ""; q(".sndgrid").scrollTop = 0; draw(); }
			else if (m) hear(+m.dataset.n);
			else if (end && !end.disabled) { close(end.dataset.snd === "keep"); document.getElementById("sndbtn")?.focus(); }
		}, true);
		document.addEventListener("input", e => { if (pop && e.target.id === "sndfind") { words = e.target.value; draw(); } });
		/* before the page's own keys (deskKeys.js): Space is still theirs, PLAY and STOP */
		addEventListener("keydown", e => {
			if (!pop || e.metaKey || e.ctrlKey || e.altKey) return;
			const typing = e.target.id === "sndfind", inside = !!e.target.closest?.("#sndpop"), d = { ArrowDown: 3, ArrowUp: -3, ArrowRight: 1, ArrowLeft: -1 }[e.key];
			if (e.key === "Escape" || (e.key === "Enter" && (typing || !e.target.closest?.("#sndpop .mf,#sndpop [data-snd]")))) {
				if (e.key === "Enter" && typing && !now.g) step(0); else { close(e.key === "Enter"); document.getElementById("sndbtn")?.focus(); }
			} else if (d && inside && !(typing && Math.abs(d) === 1)) step(typing ? 0 : d);
			else return;
			e.preventDefault(); e.stopImmediatePropagation();
		}, true);
		/* Space went to PLAY: the focused sound is not clicked as well */
		document.addEventListener("keyup", e => { if (pop && e.key === " " && e.target.closest?.("#sndpop .mk")) e.preventDefault(); }, true);
		addEventListener("resize", place);
	}
	/* kinds, face: for the window of a page that has its own (the Monomachine's presets) */
	return { kinds: KINDS, face: k => icon(ICON[k] || k), connect(p) { page = p; }, key, emptyKey, open: () => { const a = document.getElementById("sndbtn"); if (a) open(a); }, close, follow, there, find, kindOf, present, get shown() { return !!pop; } };
})();
if (typeof module !== "undefined") module.exports = { SoundPick };
