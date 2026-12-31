"use strict";
/* The shelf (1.0, from Native Groovebox's Live tray), both editors: a strip that opens under the top bar with one bank of
   patterns at the left and one bank of kits at the right, 16 pads each. One click switches; the shelf stays open and the
   page under it stays in use (it is no dialog: nothing is dimmed or locked, every key of the page works on).
     PATTERN or KIT on the LCD opens it, the same field again closes it (the other field moves the focus to its pads);
     Alt+click on either, or the shelf's ALL key, opens the full window (every slot; copy, paste, rename, clear).
     A pattern pad shows its first 16 steps (a mark where any track has a trig) and the kit it plays. NEXT: while the machine
     plays, a click waits for the pattern end; NOW: it switches at once. Shift+click: at once in either.
     NEW BEAT and DUPLICATE (deskBeat.js) take the next free pattern; after New beat the kits' side offers the sounds of the new
     beat (the same as before, a surprise, none) until ALL KITS, a kit's bank or another pattern.
     The banks follow the pattern and the kit that play; a bank key shows another one until they change.
     A right-click on a pad (or the Menu key) offers what the full window has for that slot: copy, paste, save as, rename,
     clear. A pad dragged onto another of its kind is copied there, as in the full window.
   The strip has a second page, the mute pads (deskMutes.js, #shmutes): Shelf.press("mutes") shows them in the same place.
   The shelf owns no slot and asks no question: the page gives it its state and its commands, the ones the full windows use.
     Shelf.connect({ kits, ready(), now(), pattern(p), kit(k), goPattern(p, now), loadKit(k), saveKit(), all(kind), resized(), tips,
                     slot(op, kind, i, from), clip(kind), extend(done) (the Machinedrum's EXTENDED mode), mutes (MutePads.connect) })
       now() -> {pat, queued, playing, song, kit, edited}   pattern(p) -> {name, loaded, has, len, kit (or null), steps: [16 bools]}
       kit(k) -> {name, loaded, empty}   slot: copy, paste, put (from another slot), clear, saveAs, rename (from: the name)   clip -> a slot or null
     Shelf.draw() after anything changed (it writes only what differs, so a pad is never replaced under the pointer).
   Plain DOM, ES2020 (an older WebKit, deskCompat.js). */
const Shelf = (() => {
	const two = n => String(n).padStart(2, "0"), BANK = 16;
	const esc = t => String(t).replace(/[&<>"]/g, c => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" })[c]);
	let host = null, open = null, mode = "next", bank = { pat: 0, kit: 0 }, seen = { pat: -1, kit: -1 }, el = null, choosing = null, offered = "";
	const pads = { pat: [], kit: [] };
	const set = (e, k, v) => { if (e.getAttribute(k) !== v) e.setAttribute(k, v); };
	const text = (e, v) => { if (e.textContent !== v) e.textContent = v; };
	/* the marks of 16 steps as one path, in a box of 64 x 6: a trig a full bar, no trig a dot at the foot */
	function marks(steps) {
		let on = "", off = "";
		for (let i = 0; i < 16; i++) { const x = i * 4 + (i >> 2) * 0.6; if (steps && steps[i]) on += `M${x.toFixed(1)} 0h2.2v6h-2.2z`; else off += `M${x.toFixed(1)} 5h2.2v1h-2.2z`; }
		return { on, off };
	}
	function bankOf(kind, i) { return Math.floor(i / BANK); }
	const bankName = (kind, b) => kind === "pat" ? "ABCDEFGH"[b] : `${b * BANK + 1}–${b * BANK + BANK}`;
	function build() {
		const banks = (kind, n) => `<div class="shbanks" role="group" aria-label="${kind === "pat" ? "Pattern" : "Kit"} bank">` + Array.from({ length: n }, (_, b) =>
			`<button type="button" data-shbank="${kind}:${b}" aria-pressed="false" title="${kind === "pat" ? "Patterns" : "Kits"} ${kind === "pat" ? bankName(kind, b) + "01 to " + bankName(kind, b) + "16" : bankName(kind, b).replace("–", " to ")}">${bankName(kind, b)}</button>`).join("") + "</div>";
		const pad = kind => Array.from({ length: BANK }, (_, i) => `<button type="button" class="shpad sh${kind}" data-shpad="${kind}:${i}"><span class="shtop"><b></b><small></small></span>` +
			(kind === "pat" ? `<svg viewBox="0 0 64 6" preserveAspectRatio="none" aria-hidden="true"><path class="off"/><path class="on"/></svg>` : `<span class="shname"></span>`) + "</button>").join("");
		const T = host.tips || {};
		el.innerHTML = `<div id="shmutes" hidden></div><section class="shgroup" id="shpats" aria-label="Patterns"><header><span class="cap">Patterns</span>${banks("pat", 8)}<span class="shgap"></span>` + (Beat.on ?
			`<button type="button" class="shall shdo" data-shbeat="new" title="${Modifiers.say("New beat: the next free pattern, with a kit of its own (N)")}">${rowIcon("add")}<span>New beat</span></button><button type="button" class="shall shdo" data-shbeat="copy" title="${Modifiers.say("Duplicate: the pattern and its kit into the next free pattern, which plays on from the pattern's end (⌥N)")}">${rowIcon("copy")}<span>Duplicate</span></button>` : "") +
			`<div class="shbanks shmode" role="group" aria-label="When a pattern starts"><button type="button" data-shmode="next" aria-pressed="true" title="While the machine plays, a pattern starts when the one that plays ends">Next</button><button type="button" data-shmode="now" aria-pressed="false" title="${T.now || "A pattern starts at once"}">Now</button></div>` +
			`<button type="button" class="shall" data-shall="pat" title="All 128 patterns in one window: copy, paste, clear (Alt+click on PATTERN)">All</button></header><div class="shpads">${pad("pat")}</div></section>` +
			`<section class="shgroup" id="shkits" aria-label="Kits"><header><span class="cap">Kits</span>${banks("kit", Math.ceil(host.kits / BANK))}<span class="shgap"></span>` +
			`<button type="button" class="shall" data-shsave title="${T.save || "Save the kit"}">Save</button>` +
			`<button type="button" class="shall" data-shall="kit" title="All ${host.kits} kits in one window: save as, copy, paste, rename, clear (Alt+click on KIT)">All</button></header><div class="shpads">${pad("kit")}</div></section>` +
			`<section class="shgroup" id="shsounds" aria-label="The new beat's sounds" hidden><header><span class="cap" id="shbeat"></span><span class="shgap"></span><button type="button" class="shall" data-shsound="kits" title="Back to the kits">All kits</button></header><p id="shclassic" hidden><span>Classic mode: a pattern has no kit of its own, so the new beat plays the kit that is loaded.</span><button type="button" class="shall" data-shextend title="In Extended mode each pattern brings its kit: the new beat gets one, with sounds to choose">Extended</button></p><div class="shpads"><span id="shsets" hidden></span>` +
			[["same", "copy", "Same sounds", "The kit of the pattern before, as a copy"], ["surprise", "dice", "Surprise me", "Another of the machine's kits, as a copy. Again: another one"], ["empty", "page", "Empty", "No machine on any track: build the kit yourself"]].map(([id, icon, name, tip]) =>
				`<button type="button" class="shpad shsound" data-shsound="${id}" aria-pressed="false" title="${tip}">${rowIcon(icon)}<span class="shname">${name}</span></button>`).join("") + "</div></section>";
		for (const b of el.querySelectorAll("[data-shpad]")) { const kind = b.dataset.shpad.split(":")[0]; pads[kind].push({ b, id: b.querySelector("b"), sub: b.querySelector("small"), on: b.querySelector(".on"), off: b.querySelector(".off"), name: b.querySelector(".shname") }); }
	}
	/* the bank follows what plays (or waits) when that changes; a song goes through patterns by itself: the bank stays */
	function follow(n) {
		const p = n.queued != null ? n.queued : n.pat;
		if (p !== seen.pat) { if (seen.pat < 0 || !n.song) bank.pat = bankOf("pat", p); seen.pat = p; }
		if (n.kit !== seen.kit) { if (seen.kit < 0 || !n.song) bank.kit = bankOf("kit", n.kit); seen.kit = n.kit; }
	}
	function draw() {
		if (!host || !open) return;
		const mutes = open === "mutes"; el.classList.toggle("mutes", mutes); el.querySelector("#shmutes").hidden = !mutes; el.querySelector("#shpats").hidden = mutes;
		if (mutes) { el.querySelector("#shkits").hidden = el.querySelector("#shsounds").hidden = true; MutePads.draw(); return; }
		const n = host.now(), ready = host.ready(), b = Beat.fresh(); follow(n);
		if (choosing && choosing !== b && !(choosing.links === false && n.pat === choosing.to)) choosing = null;
		el.querySelector("#shkits").hidden = !!choosing; el.querySelector("#shsounds").hidden = !choosing;
		const classic = !!choosing && choosing.links === false; el.querySelector("#shclassic").hidden = !classic; el.querySelector("#shsounds .shpads").hidden = classic;
		if (classic) text(el.querySelector("#shbeat"), host.pattern(choosing.to).name);
		else if (choosing) {
			text(el.querySelector("#shbeat"), `${host.pattern(b.to).name}: choose its sounds`);
			const c = b.chosen == null ? "same" : String(b.chosen), sets = Beat.sets(), both = Beat.partner?.sets?.(), kits = i => both ? both.map(l => l[i]?.kit || "").join(" + ") : sets[i].kit, names = sets.map((s, i) => s.name + kits(i)).join();
			if (names !== offered) {	/* the engine's sound sets, once the machine has said them */
				offered = names; for (const x of el.querySelectorAll("[data-shset]")) x.remove();
				el.querySelector("#shsets").insertAdjacentHTML("afterend", sets.map((s, i) => sets.some((_, j) => j < i && kits(j) === kits(i)) ? "" : `<button type="button" class="shpad shsound" data-shset data-shsound="${i}" aria-pressed="false" title="${esc(s.name)}: ${esc(kits(i))}"><span class="shtop"><small>${esc(s.kit)}</small></span><span class="shname">${esc(s.name)}</span></button>`).join(""));
			}
			for (const x of el.querySelectorAll(".shsound")) { const on = x.dataset.shsound === c; set(x, "aria-pressed", String(on)); x.classList.toggle("cur", on); }
		}
		for (const x of el.querySelectorAll("[data-shbeat]")) x.disabled = !ready;
		for (const b of el.querySelectorAll("[data-shbank]")) { const [kind, i] = b.dataset.shbank.split(":"); set(b, "aria-pressed", String(+i === bank[kind])); b.classList.toggle("has", bankOf(kind, kind === "pat" ? n.pat : n.kit) === +i); }
		for (const b of el.querySelectorAll("[data-shmode]")) set(b, "aria-pressed", String(b.dataset.shmode === mode));
		const sv = el.querySelector("[data-shsave]"); sv.disabled = !ready || !n.edited; sv.classList.toggle("lit", !!n.edited);
		pads.pat.forEach((o, i) => {
			const p = bank.pat * BANK + i, d = host.pattern(p), cur = p === n.pat, q = n.queued != null && p === n.queued && !cur, m = marks(d.loaded ? d.steps : null);
			text(o.id, d.name); text(o.sub, !d.loaded ? "…" : d.has || cur ? (d.kit != null ? "K" + two(d.kit + 1) : String(d.len)) : "");
			set(o.on, "d", m.on); set(o.off, "d", m.off);
			o.b.className = "shpad shpat" + (cur ? " cur" : "") + (q ? " q" : "") + (d.loaded && !d.has && !cur ? " empty" : ""); o.b.disabled = !ready; set(o.b, "draggable", String(!!host.slot && d.loaded && (d.has || cur)));
			set(o.b, "aria-pressed", String(cur));
			set(o.b, "title", `${d.name} · ${!d.loaded ? "still being read" : d.has ? d.len + " steps" + (d.kit != null ? " · plays kit K" + two(d.kit + 1) + (host.kit(d.kit).name ? " " + host.kit(d.kit).name : "") : "") : "empty"}${cur ? " · current" : ""}${q ? " · waits for the pattern end" : ""}. ${n.playing && mode === "next" ? "Click: starts at the pattern end. Shift+click: now" : "Click switches"}`);
		});
		pads.kit.forEach((o, i) => {
			const k = bank.kit * BANK + i, d = host.kit(k), cur = k === n.kit;
			text(o.id, "K" + two(k + 1)); text(o.sub, cur && n.edited ? "edited" : ""); text(o.name, !d.loaded ? "…" : d.empty && !cur ? "empty" : d.name || "(no name)");
			o.b.className = "shpad shkit" + (cur ? " cur" : "") + (d.loaded && d.empty && !cur ? " empty" : ""); o.b.disabled = !ready; set(o.b, "draggable", String(!!host.slot && d.loaded && (!d.empty || cur)));
			set(o.b, "aria-pressed", String(cur));
			set(o.b, "title", `K${two(k + 1)} ${!d.loaded ? "still being read" : d.name || (d.empty ? "empty" : "(no name)")}${cur ? " · current kit" + (n.edited ? ", edited" : "") : d.loaded && d.empty ? ". Click: what to do with it" : ". Click loads it. " + ((host.tips || {}).kit || "")}`);
		});
	}
	/* what a right-click on a pad offers; the machine's own questions (over a used slot, unsaved edits) come after it */
	function padMenu(kind, i) {
		const pat = kind === "pat", d = pat ? host.pattern(i) : host.kit(i), n = host.now(), cur = i === (pat ? n.pat : n.kit), clip = host.clip(kind), used = d.loaded && (cur || (pat ? d.has : !d.empty));
		const it = (id, label, enabled, run) => ({ id: "shelf-" + id, label, enabled: host.ready() && enabled, run: run || (() => host.slot(id, kind, i)) });
		const out = pat ? [it("go", n.playing ? "Play at the pattern's end" : "Open", !cur || n.queued != null, () => host.goPattern(i, false)), it("now", "Play now", n.playing && !cur, () => host.goPattern(i, true))]
			: [it("go", "Load", !cur, () => host.loadKit(i)), it("saveAs", cur ? "Save" : "Save the current kit here", cur ? !!n.edited : d.loaded)];
		if (!pat && d.loaded && !used) out.reverse();	/* an empty place: saving is what it is for */
		out.push("-"); if (!pat) out.push(it("rename", "Rename", used, () => rename(i)));
		out.push(it("copy", "Copy", used), it("paste", clip == null ? "Paste" : `Paste ${pat ? host.pattern(clip).name : "K" + two(clip + 1)}`, clip != null && clip !== i && d.loaded));
		if (pat && cur && Beat.on) out.push(it("duplicate", "Duplicate", true, () => beat(true)));
		out.push("-", it("clear", "Clear", used)); return out;
	}
	function menu(e) {
		const p = e.target.closest("[data-shpad]"); if (!p || !host.slot) return;
		const [kind, j] = p.dataset.shpad.split(":"), i = bank[kind] * BANK + +j; e.preventDefault(); e.stopPropagation();
		slotMenu(e, p, kind, i);
	}
	/* the same menu wherever a slot is shown (the display, the Song page's pads); more: entries of that place, first */
	function slotMenu(e, p, kind, i, more = []) {
		if (!host || !host.slot) return;
		const r = p.getBoundingClientRect(), at = e.clientX || e.clientY ? [e.clientX, e.clientY] : [r.left + 8, r.bottom - 8];
		DeskMenu.open([...more, ...(more.length ? ["-"] : []), ...padMenu(kind, i)], at[0], at[1], { title: kind === "pat" ? host.pattern(i).name : `K${two(i + 1)} ${host.kit(i).name}`.trim() });
	}
	/* a right-click on the display's pattern or kit */
	function fieldMenu(e) {
		const f = e.target.closest?.(".patf,#kitf"); if (!f || !host || !host.ready() || !host.slot) return;
		const kind = f.id === "kitf" ? "kit" : "pat"; e.preventDefault(); slotMenu(e, f, kind, host.now()[kind]);
	}
	/* a kit's name typed on its pad: Enter or a click elsewhere keeps it, Esc leaves the old one */
	function rename(i) {
		if (!open || open === "mutes") show("kit");
		if (i < bank.kit * BANK || i >= (bank.kit + 1) * BANK) { bank.kit = Math.floor(i / BANK); draw(); }
		const o = pads.kit[i - bank.kit * BANK]; if (!o) return;
		const x = document.createElement("input"), was = host.kit(i).name; let done = false;
		x.id = "shname"; x.type = "text"; x.maxLength = host.nameLength || 16; x.value = was; x.spellcheck = false; x.autocomplete = "off"; x.setAttribute("aria-label", `Name of kit K${two(i + 1)}`);
		o.b.parentNode.append(x); Object.assign(x.style, { left: o.b.offsetLeft + "px", top: o.b.offsetTop + "px", width: o.b.offsetWidth + "px", height: o.b.offsetHeight + "px" });
		const end = ok => { if (done) return; done = true; const v = x.value; x.remove(); if (ok && v !== was) host.slot("rename", "kit", i, v); };
		x.addEventListener("keydown", e => { e.stopPropagation(); if (e.key === "Enter" || e.key === "Escape") { e.preventDefault(); end(e.key === "Enter"); o.b.focus({ preventScroll: true }); } });
		x.addEventListener("blur", () => end(true)); x.focus({ preventScroll: true }); x.select();
	}
	let drag = null;
	const over = t => { for (const x of el.querySelectorAll(".over")) if (x !== t) x.classList.remove("over"); if (t) t.classList.add("over"); };
	const slotOf = p => { const [kind, j] = p.dataset.shpad.split(":"); return { kind, i: bank[kind] * BANK + +j }; };
	function dragging(e) {
		const p = e.target.closest && e.target.closest("[data-shpad]");
		if (e.type === "dragstart") { if (!p) return; drag = slotOf(p); e.dataTransfer.effectAllowed = "copy"; try { e.dataTransfer.setData("text/plain", String(drag.i)); } catch (_) { } p.classList.add("dragging"); return; }
		if (e.type === "dragend") { drag = null; over(null); for (const x of el.querySelectorAll(".dragging")) x.classList.remove("dragging"); return; }
		if (!drag) return;
		const to = p && slotOf(p), ok = to && to.kind === drag.kind; over(ok ? p : null); if (!ok) return;
		e.preventDefault(); e.dataTransfer.dropEffect = "copy";
		if (e.type === "drop") { const from = drag.i; drag = null; over(null); if (from !== to.i) host.slot("put", to.kind, to.i, from); }
	}
	const field = kind => document.querySelector({ kit: "#kitf", mutes: "#mutekey" }[kind] || "#pat");
	function mark() { for (const k of ["pat", "kit", "mutes"]) { const f = field(k); if (f) set(f, "aria-expanded", String(open === k)); } }
	function focusPad(kind) { if (kind === "mutes") { el.querySelector("[data-mtpad]")?.focus({ preventScroll: true }); return; } const c = pads[kind].find(o => o.b.classList.contains("cur")) || pads[kind][0]; if (c) c.b.focus({ preventScroll: true }); }
	function show(kind) {
		if (!host) return; const was = open; if (was === "mutes" && kind !== was) MutePads.release(); open = kind;
		if (!was) { seen = { pat: -1, kit: -1 }; el.hidden = false; document.documentElement.classList.add("shelfopen"); }
		draw(); mark(); if (!was && host.resized) host.resized();
	}
	function close(back) {
		if (!open) return; const k = open; if (k === "mutes") MutePads.release(); open = null; el.hidden = true; document.documentElement.classList.remove("shelfopen"); mark();
		if (back) field(k)?.focus(); if (host.resized) host.resized();
	}
	/* a click on an LCD field: true when the shelf took it (with Alt the full window opens) */
	function press(kind, e, keyboard) {
		if (!host) return false; if (e && e.altKey && kind !== "mutes") { host.all(kind); return true; }
		if (open === kind) close(false); else { show(kind); if (keyboard) focusPad(kind); }
		return true;
	}
	function click(e) {
		const t = e.target.closest("button"); if (!t || t.disabled || !el.contains(t) || open === "mutes") return;
		if (t.dataset.shbank) { const [kind, b] = t.dataset.shbank.split(":"); bank[kind] = +b; draw(); }
		else if (t.dataset.shbeat) beat(t.dataset.shbeat === "copy");
		else if ("shextend" in t.dataset) extend();
		else if (t.dataset.shsound) sound(t.dataset.shsound);
		else if (t.dataset.shmode) { mode = t.dataset.shmode; draw(); }
		else if (t.dataset.shall) host.all(t.dataset.shall);
		else if ("shsave" in t.dataset) host.saveKit();
		else if (t.dataset.shpad) {
			const [kind, i] = t.dataset.shpad.split(":"), s = bank[kind] * BANK + +i, n = host.now();
			if (kind === "pat") host.goPattern(s, (s !== n.pat || n.queued != null) && (mode === "now" || e.shiftKey));	/* the one that plays: ends a chain */
			else if (s !== n.kit) { const d = host.kit(s); if (d.loaded && d.empty && host.slot) slotMenu(e, t, "kit", s); else host.loadKit(s); }	/* an empty kit would replace 16 sounds with silence: it asks what to do */
		}
	}
	/* New beat (its sounds are offered here) or Duplicate; the shelf opens, so the new pattern shows */
	async function beat(copy) {
		if (!host || !Beat.on) return;
		const b = await (copy ? Beat.duplicate() : Beat.newBeat()); if (!b) return;
		if (!open || open === "mutes") show("pat");
		if (!copy && document.querySelector('#tabs [data-ws="song"][aria-selected="true"]')) document.querySelector('#tabs [data-ws="seq"]').click();	/* to its steps */
		if (!copy) { for (let i = 0; i < 100 && (b.links ? Beat.fresh() !== b : host.now().pat !== b.to); i++) await new Promise(r => setTimeout(r, 40)); choosing = b.links || !host.extend ? Beat.fresh() : b; }
		draw();
	}
	/* Extended: the new beat once more, now with a kit of its own. With steps in it already it stays, and the next one has its kit */
	async function extend() {
		const b = choosing, wait = async f => { for (let i = 0; i < 100 && !f(); i++) await new Promise(r => setTimeout(r, 40)); }; if (!b) return;
		const again = !host.pattern(b.to).has && Beat.undo(); choosing = null;
		if (again) await wait(() => !Beat.busy && host.now().pat === b.from);
		await new Promise(r => host.extend(r)); draw();
		if (again) { await new Promise(r => setTimeout(r, 300)); await beat(false); } else Beat.say("EXTENDED: THE NEXT NEW BEAT HAS A KIT OF ITS OWN");
	}
	async function sound(id) {
		const b = choosing; if (!b) return;
		if (id === "kits") { choosing = null; draw(); return; }
		await Beat.pick(/^\d+$/.test(id) ? +id : id);
		draw();
	}
	/* the arrows move over the pads (8 to a row), Esc closes: only while the focus is on the shelf */
	function key(e) {
		if (e.metaKey || e.ctrlKey || e.altKey) return;
		if (e.key === "Escape") { close(true); e.preventDefault(); e.stopPropagation(); return; }
		if (e.key === "Enter") { e.stopPropagation(); return; }	/* a button's own */
		if (open === "mutes") { const all = [...el.querySelectorAll("[data-mtpad]")], at = all.indexOf(e.target), go = { ArrowLeft: -1, ArrowRight: 1, ArrowUp: -8, ArrowDown: 8 }[e.key]; if (at >= 0 && go) { e.preventDefault(); e.stopPropagation(); all[at + go]?.focus({ preventScroll: true }); } return; }
		const p = e.target.closest("[data-shpad]"), d = { ArrowLeft: -1, ArrowRight: 1, ArrowUp: -8, ArrowDown: 8 }[e.key]; if (!p || !d) return;
		const [kind, i] = p.dataset.shpad.split(":"); let to = +i + d, k = kind; e.preventDefault(); e.stopPropagation();
		if (d === 1 && +i % 8 === 7 && kind === "pat") { k = "kit"; to = +i - 7; } else if (d === -1 && +i % 8 === 0 && kind === "kit") { k = "pat"; to = +i + 7; }
		if (to >= 0 && to < BANK) pads[k][to].b.focus({ preventScroll: true });
	}
	/* Esc closes it from the page too, when nothing else takes the key (a dialog, a menu, a field, a selection) */
	function pageKey(e) {
		if (!open || e.key !== "Escape" || e.defaultPrevented || e.target.closest?.("input,textarea,select,[contenteditable]")) return;
		close(false); e.preventDefault();
	}
	function connect(h) { host = h; document.addEventListener("keydown", pageKey); document.addEventListener("contextmenu", fieldMenu, true); el = document.querySelector("#shelf"); build(); el.addEventListener("click", click); el.addEventListener("keydown", key); el.addEventListener("contextmenu", menu);
		if (h.slot) for (const t of ["dragstart", "dragover", "drop", "dragend"]) el.addEventListener(t, dragging);
		mark(); MutePads.connect(host.mutes); }
	return { connect, draw, beat, padMenu, slotMenu, get dragging() { return drag; }, press, close, mark, marks, get open() { return open; }, get bank() { return Object.assign({}, bank); } };
})();
if (typeof module !== "undefined") module.exports = { Shelf };
