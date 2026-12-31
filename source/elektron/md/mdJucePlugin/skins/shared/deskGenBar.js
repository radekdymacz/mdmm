"use strict";
/* The GEN bar (Sequence) and the MUTATE bar (Sound), both editors (DESIGN-generators.md §5; the look:
   deskGenBar.css): the bars' pieces as markup, and their clicks, keys and wheel. Each page builds its bars from
   these pieces (mdDeskGenUi.js; the MM mockup's 76-gen.js) and keeps what is its machine's: the specs, the run, the
   trial, what a change writes. The handlers call the page's functions by name, at the event, so the page defines
   them: genDefaults(), randomise(all), genKind(kind), genMode(mode), genVal(key, d) and, for a scope chip,
   S.mut.scope (a Set, replaced per change), renderMutStrip(), mutLive(). A value's drag is each page's own (the MD
   holds it in its one gesture slot, Held). */

/* a group: a title on a thin rule over its controls */
const gbg = (label, body, cls = "", tip = "") => `<div class="gbg ${cls}"${tip ? ` title="${tip}"` : ""}><span class="gbl">${label}</span><div class="gbc">${body}</div></div>`;
/* a value: an LCD window, its label inside (drag up or down, wheel, arrows, click) */
const gv = (k, label, v, tip) => `<span class="gv" data-gv="${k}" role="spinbutton" tabindex="0" aria-label="${label}" aria-valuenow="${parseInt(v) || 0}" title="${tip}. Drag up or down, scroll, or click (⇧-click: down)."><small>${label}</small><b>${v}</b></span>`;
/* a key of a bar: a small square cap with its key on it (the keyboard shortcut too) and a tiny label over it */
const kc = (attr, act, cap, label, tip, off = false, cls = "", on = null) => `<button class="kc ${cls}${on ? " on" : ""}" ${attr}="${act}" ${off ? "disabled" : ""}${on != null ? ` aria-pressed="${on}"` : ""} title="${tip}" aria-label="${label}"><small>${label}</small><kbd>${cap}</kbd></button>`;
/* the bars' one randomise key: R, with its "all" chord over it */
const randKey = tip => `<button class="kc cream krand" data-rand="1" title="${tip}" aria-label="Randomise"><small>Random <em>⌥R all</em></small><kbd>R</kbd></button>`;
/* the same key in the MUTATE bar (Kit): the dice */
const mutRandKey = tip => `<button class="kc krand" data-rand="1" title="${tip}" aria-label="Randomise">${rowIcon("dice")}</button>`;
/* the MUTATE bar's Clear key, beside R and the same key: the track back to the kit's saved sound (the page's revertTrack) */
const clearKey = (can, tip, label) => `<button class="kc kclear" id="revert" ${can ? "" : "disabled"} title="${tip}" aria-label="${label}">${rowIcon("revert")}</button>`;
/* the bar's title and what it acts on (Alt: all, in the LED's colour) */
/* the part of the summary line that goes first when the bar is narrow (B-114: under 1500 px the line has room for "8 on"
   and what a run changed, not for the cycle or the range; the whole line is in the tooltip) */
const gopt = t => `<span class="gopt">${t}</span>`;
const plainText = h => String(h).replace(/<[^>]+>/g, "");
const gtitle = (name, target, all, tip) => `<div class="gbt" title="${tip}"><b>${name}</b><span class="${all ? "all" : ""}">${target}</span></div>`;
/* an LED radio row: items [[key, words]], tips {key: tip} */
const gseg = (attr, cur, items, tips) => `<span class="seg">${items.map(([k, n]) => `<button ${attr}="${k}" aria-pressed="${cur === k}" title="${tips[k]}">${n}</button>`).join("")}</span>`;

/* the bars' clicks: Defaults, the R key (⌥ or FN: every track; ⌘ is not "all", DESIGN-keymap.md P3), MODE, WRITE,
   a value (click: up, ⇧-click: down; not after its drag), a scope chip or a group's title (MUTATE's scope) */
document.addEventListener("click", e => {
	const g = e.target.closest("[data-gen]"); if (g && !g.disabled) { if (g.dataset.gen === "fill") genDefaults(); return; }
	const rk = e.target.closest("[data-rand]"); if (rk && !rk.disabled) { randomise(e.altKey); return; }
	const k = e.target.closest("[data-genkind]"); if (k) { genKind(k.dataset.genkind); return; }
	const md = e.target.closest("[data-genmode]"); if (md) { genMode(md.dataset.genmode); return; }
	const v = e.target.closest(".gv[data-gv]"); if (v && !v.dataset.dragged) { genVal(v.dataset.gv, e.shiftKey ? -1 : 1); return; }
	const c = e.target.closest("[data-mutg],[data-mutsg]"); if (c) {
		const id = c.dataset.mutg || c.dataset.mutsg, scope = new Set(S.mut.scope); scope.has(id) ? scope.delete(id) : scope.add(id); S.mut.scope = scope;
		renderMutStrip(); mutLive(); e.stopPropagation();
	}
}, true);
/* a focused value: the arrows move it (⇧: by 10), and it keeps the focus across the bar's redraw */
document.addEventListener("keydown", e => {
	const v = e.target.closest?.(".gv[data-gv]"); if (!v) return; const d = { ArrowUp: 1, ArrowRight: 1, ArrowDown: -1, ArrowLeft: -1 }[e.key]; if (d == null) return;
	e.preventDefault(); e.stopPropagation(); const k = v.dataset.gv; genVal(k, d * (e.shiftKey ? 10 : 1)); document.querySelector(`.gv[data-gv="${k}"]`)?.focus();
}, true);
/* the wheel over a value (⇧: by 10) */
document.addEventListener("wheel", e => { const v = e.target.closest?.(".gv[data-gv]"); if (!v) return; e.preventDefault(); genVal(v.dataset.gv, ((e.deltaY || e.deltaX) < 0 ? 1 : -1) * (e.shiftKey ? 10 : 1)); }, { passive: false });
/* how much a dragged value moves a notch: the percentages two */
const gvDragStep = k => k === "dens" || k === "amt" || k === "racc" ? 2 : 1;

/* ===== The Pattern page's action bar (Radek, 2026-12-29: "buttons actions are in one place"): one row over the grid,
   one group that ends at the grid's right edge: what a click writes (the trig types, the new note's length), the steps shown
   (All, 1 to 4), Follow, the clipboard's keys, the generator of the selected track, the ? key. */
/* The rows' icons (Radek, 2026-12-29: "text heavy, use nice icons"): one set, on the lock shapes' 16 x 16 grid with their
   line (.rowicon, deskGenBar.css). Every key that has one keeps its words as its tooltip and its accessible name. Words stay
   where the machines have them: trig types, pages, parameters. */
const iconDot = (x, y) => `<circle cx="${x}" cy="${y}" r="1.1" fill="currentColor" stroke="none"/>`;
const ROW_ICONS = {
	pads: `<rect x="2.5" y="2.5" width="4.5" height="4.5" rx=".8"/><rect x="9" y="2.5" width="4.5" height="4.5" rx=".8" fill="currentColor"/><rect x="2.5" y="9" width="4.5" height="4.5" rx=".8" fill="currentColor"/><rect x="9" y="9" width="4.5" height="4.5" rx=".8"/>`,
	copy: `<rect x="5.5" y="5.5" width="8" height="8" rx="1"/><path d="M10.5 2.5h-7a1 1 0 0 0-1 1v7"/>`,
	paste: `<path d="M5.5 3.5H4a1 1 0 0 0-1 1v8a1 1 0 0 0 1 1h8a1 1 0 0 0 1-1v-8a1 1 0 0 0-1-1h-1.5"/><rect x="5.5" y="2" width="5" height="3" rx=".8"/><path d="M8 7.5v3.5M6.3 9.5 8 11.2l1.7-1.7"/>`,
	clear: `<path d="M2.5 4.5h11M6 4.5v-2h4v2M4 4.5l.7 9h6.6l.7-9M6.7 7.5v3.5M9.3 7.5v3.5"/>`,
	more: `<path d="m4 6.2 4 4 4-4"/>`,
	follow: `<path d="M2 2.5h5L4.5 5.2zM4.5 5.2v8.3M7.5 9h6M11 6.5 13.5 9 11 11.5"/>`,
	dice: `<rect x="2.5" y="2.5" width="11" height="11" rx="2"/>${iconDot(5.6, 5.6)}${iconDot(10.4, 5.6)}${iconDot(8, 8)}${iconDot(5.6, 10.4)}${iconDot(10.4, 10.4)}`,
	note: `<circle cx="5.2" cy="11.8" r="2"/><path d="M7.2 11.8V2.8l4.8 1.6v3"/>`,
	lock: `<rect x="3" y="7" width="10" height="7" rx="1.5"/><path d="M5.5 7V5a2.5 2.5 0 0 1 5 0v2"/>`,
	human: `<path d="M2.5 8h11" stroke-dasharray="1.5 2.5"/>${iconDot(3.5, 5.5)}${iconDot(8, 10.8)}${iconDot(12.5, 4.3)}`,
	closer: `<path d="M2.5 8h11M8 1.5v4M6.3 4 8 5.7 9.7 4M8 14.5v-4M6.3 12 8 10.3 9.7 12"/>`,
	further: `<path d="M2.5 8h11M8 5.7v-4M6.3 3.2 8 1.5l1.7 1.7M8 10.3v4M6.3 12.8 8 14.5l1.7-1.7"/>`,
	invert: `<path d="M4.5 13V3M2.5 5l2-2 2 2M11.5 3v10M9.5 11l2 2 2-2"/>`,
	arp: `<path d="M2.5 13H5v-3h3V7h3V4h2.5"/>`,
	transpose: `<path d="M3 5.5h6M3 10.5h6M12.5 2.5v11M10.8 4.2l1.7-1.7 1.7 1.7M10.8 11.8l1.7 1.7 1.7-1.7"/>`,
	trigset: `<path d="M2 13.5 4.5 3 7 9h4l3 4.5"/>`,
	midi: `<circle cx="8" cy="8" r="5.5"/>${iconDot(5.2, 8.6)}${iconDot(10.8, 8.6)}${iconDot(8, 5.4)}`,
	revert: `<path d="M3 8a5 5 0 1 0 1.8-3.8M4.5 1.8v2.7h2.7"/>`,
	undo: `<path d="M5.5 3 2.5 6l3 3M2.5 6H9a4 4 0 0 1 0 8H6"/>`,
	redo: `<path d="m10.5 3 3 3-3 3M13.5 6H7a4 4 0 0 0 0 8h3"/>`,
	add: `<path d="M8 3v10M3 8h10"/>`,
	page: `<path d="M4 2.5h5L12 5.5v8H4z"/>`,
	close: `<path d="m4 4 8 8M12 4l-8 8"/>`,
	help: `<path d="M5.5 6a2.5 2.5 0 1 1 3.6 2.2C8.3 8.6 8 9 8 10"/>${iconDot(8, 12.7)}`,
	learn: `<circle cx="7" cy="9" r="4.5"/><path d="M7 9 4.7 6.7M12.5 2v4M10.5 4h4"/>`,
	control: `<circle cx="4.7" cy="5" r="2.5"/><circle cx="11.3" cy="5" r="2.5"/><path d="M4.7 5V3.2M11.3 5l1.2-1.2M3 10.5V14M8 10.5V14M13 10.5V14"/>`,
	playfrom: `<path d="M3 2.5v11M6 3.8v8.4L13 8z"/>`,
	left: `<path d="M13 8H3M6.5 4.5 3 8l3.5 3.5"/>`,
	right: `<path d="M3 8h10M9.5 4.5 13 8l-3.5 3.5"/>`,
	up: `<path d="M8 13V3M4.5 6.5 8 3l3.5 3.5"/>`,
	down: `<path d="M8 3v10M4.5 9.5 8 13l3.5-3.5"/>`,
	leftright: `<path d="M2 8h12M4.5 5.5 2 8l2.5 2.5M11.5 5.5 14 8l-2.5 2.5"/>`,
	dup: `<rect x="2.5" y="4" width="5" height="8" rx="1"/><path d="M12 5.5v5M9.5 8h5"/>`,
	loop: `<path d="M4.5 4.5H11A2.5 2.5 0 0 1 13.5 7M6.5 2.5l-2 2 2 2M11.5 11.5H5A2.5 2.5 0 0 1 2.5 9M9.5 13.5l2-2-2-2"/>`,
	hold: `<path d="M2.5 11.5h11M2.5 11.5V8a2 2 0 0 1 2-2h7a2 2 0 0 1 2 2v3.5M8 1.5V6"/>`,
	region: `<path d="M2.5 5.5v-3h3M10.5 2.5h3v3M13.5 10.5v3h-3M5.5 13.5h-3v-3"/>${iconDot(8, 8)}`,
	mirror: `<path d="M8 2v12" stroke-dasharray="2 2"/><path d="M5.5 4.5 2 8l3.5 3.5zM10.5 4.5 14 8l-3.5 3.5z"/>`,
	out: `<path d="M2 8h7.5M6.7 5.2 9.5 8l-2.8 2.8"/><circle cx="12.3" cy="8" r="1.9"/>`,
	in: `<circle cx="3.7" cy="8" r="1.9"/><path d="M6.5 8H14M11.2 5.2 14 8l-2.8 2.8"/>`,
	click: `<path d="M5.5 2.5h5l2.500 11H3zM4 10h8M8 10l3.500-6.500"/>`,
	erase: `<path d="M2.5 9.500 8.500 3.500l4.500 4.500-5 5H5.500zM5.500 6.500l4.500 4.500M8 13h5.500"/>`,
	trig: `<path d="M3 13V4M3 4l9 4-9 3"/>`,
	countin: `<path d="M2 8h1.500M5.500 8H7M9 8h1.500M13.500 3v10"/>`,
	rec: `<circle cx="8" cy="8" r="5"/><circle cx="8" cy="8" r="2" fill="currentColor" stroke="none"/>`
};
const rowIcon = name => `<svg class="rowicon" viewBox="0 0 16 16" aria-hidden="true">${ROW_ICONS[name]}</svg>`;
/* the key over the rail that opens the mute pads (deskMutes.js) */
const muteKey = () => `<button class="iconkey mutekey" id="mutekey" aria-label="Mute pads" aria-expanded="${Shelf.open === "mutes"}" title="${attrText(Modifiers.say("Mute pads: every track under your fingers. Tap: mute, hold: solo (⇧M)"))}">${rowIcon("pads")}</button>`;
const attrText = s => String(s).replace(/[&<>"]/g, c => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c]));
/* an action's key: the icon alone; the name (and its key) is the tooltip's first words, the name is what a screen reader says */
const iconKey = (icon, name, tip, attrs, cls = "") => `<button class="ikey${cls ? " " + cls : ""}" ${attrs} aria-label="${attrText(name)}" title="${attrText(tip ? name + ": " + tip : name)}">${rowIcon(icon)}</button>`;
/* a page's help: a small ? whose tooltip is the text, in place of a line on the page */
const helpDot = (text, cls = "") => `<i class="hlp${cls ? " " + cls : ""}" role="note" aria-label="${attrText(text)}" title="${attrText(text)}">?</i>`;
/* the steps shown: All, and one key for each page the pattern has; [ and ] step through the pages */
const pageSeg = (n, cur, all, follow) => `<span class="pgwrap"><span class="pagectl pgseg" role="group" aria-label="Steps shown"><button class="akey" id="pgall" aria-pressed="${all}" title="Show all steps">All</button>${Array.from({ length: n }, (_, k) => `<button class="akey pl${!all && k === cur ? " cur" : ""}" data-plp="${k}" aria-pressed="${!all && k === cur}" aria-label="Page ${k + 1}: steps ${k * 16 + 1} to ${k * 16 + 16}" title="Steps ${k * 16 + 1} to ${k * 16 + 16}. Keys [ and ]: the page before, the next page"><i class="led"></i>${k + 1}</button>`).join("")}</span><button class="akey" id="pgfollow" aria-pressed="${follow}" aria-label="Follow" title="Follow: the page follows the play position">${rowIcon("follow")}</button></span>`;
/* COPY CLR PASTE: one rule on every page: icons, in the row of keys of what they act on (Pattern and Kit the action bar, Song the
   selected row, Perform the assign), and none where they do nothing (Mix, Sampler). The LCD's own words are the source of the keys;
   SecKeys.place (from the page's top render) takes them off the LCD */
const SecKeys = {
	inPage: ws => ["seq", "sound", "song", "perform"].includes(ws),
	keys: null,
	html() { return `<span class="lcdsec actsec" role="group" aria-label="Clipboard">${this.icons()}</span>`; },
	/* the LCD's keys with icons in place of their words */
	icons() {
		return (this.keys || "").replace(/(<button[^>]*data-sec="(copy|clear|paste)"[^>]*)>[^<]*</g, (_, b, k) => `${b} aria-label="${k[0].toUpperCase() + k.slice(1)}">${rowIcon(k)}<`)
			.replace(/(<button[^>]*data-secwhat[^>]*>)[^<]*</, (_, b) => `${b}${rowIcon("more")}<`);
	},
	/* some of the keys alone, for a row of keys of a page (Song's selected row has a delete of its own) */
	some(...kinds) { return kinds.map(k => `<button class="ikey" data-sec="${k}" aria-label="${k[0].toUpperCase() + k.slice(1)}" title="${k[0].toUpperCase() + k.slice(1)}${{ copy: " (⌘C)", paste: " (⌘V)" }[k] || ""}">${rowIcon(k)}</button>`).join(""); },
	/* Clear's face: with Alt it is the whole pattern (the page's altLabels) */
	clearFace(b, all) { if (!b.closest(".lcdpanel")) b.setAttribute("aria-label", all ? "Clear all" : "Clear"); else b.textContent = all ? "All" : "Clr"; },
	place(ws) {
		const lcd = document.querySelector(".lcdpanel .lcdsec"); if (!lcd) return;
		if (this.keys == null) this.keys = lcd.innerHTML;
		if (lcd.innerHTML) lcd.innerHTML = "";
	}
};
/* the keys of the page that work on the selected steps: a press on them keeps the selection */
const SEL_KEYS = ".actsec,#lockLane";
const diceSvg = rowIcon("dice");
const actBar = (left, pages, t, name, legend) => `<div class="actbar"><i class="actgap"></i>${left}${pages}${SecKeys.html()}<button class="akey adice" data-genopen="${t}" aria-label="GEN, ${name}" title="GEN: generate ${name}">${diceSvg}</button>${legend}</div>`;

/* the step-gesture popup (the ? key): it opens under the key and is kept fully inside the window, right of the track list (it is measured while hidden, then shifted) */
function legendFit(box) {
	const p = box && box.querySelector(".glegpop"); if (!p) return;
	p.style.transform = ""; const r = p.getBoundingClientRect(), rail = document.querySelector("#rail"), lo = (rail ? rail.getBoundingClientRect().right : 0) + 8, hi = innerWidth - 8;
	const dx = r.left < lo ? lo - r.left : r.right > hi ? hi - r.right : 0; if (dx) p.style.transform = `translateX(${dx}px)`;
}
for (const ev of ["mouseover", "focusin"]) document.addEventListener(ev, e => { const b = e.target.closest?.(".steplegend"); if (b) legendFit(b); });

/* A right-click on a track's name: its actions, each the same as its key. page: {ready, mute, solo, playing, can(id), run(id)};
   run gets the track selected already; no what (the mixer): without copy, paste, randomise and clear */
function trackMenu(e, title, page) {
	const it = (id, label, key, checked) => ({ id: "track-" + id, label, key, checked, enabled: page.can(id), run: () => page.run(id) });
	e.preventDefault();
	const at = e.target.getBoundingClientRect(), x = e.clientX || at.left + 8, y = e.clientY || at.bottom;
	DeskMenu.open([it("hear", "Play once"), it("mute", "Mute", "M", page.mute), it("solo", "Solo", "", page.solo), "-", it("machine", "Change machine"), ...(SoundPick.there() ? [it("sounds", "Sounds")] : []),
		...(page.what ? [it("copy", page.what + ": copy", "⌘C"), it("paste", page.what + ": paste", "⌘V"), it("random", page.what + ": randomise", page.rKey === false ? "" : "R"), "-", it("clear", page.what + ": clear", "Delete")] : [])], x, y, { title });
}
/* Song: a right-click on a row of the arrangement selects it and offers its actions, the same as the keys under Selected
   row. row: {end: the END row, cmd: a loop, jump or halt row, first, last: no row to move past}; act: the page's songAction */
function songRowMenu(e, row, title, act) {
	const it = (id, label, a, on, key) => ({ id, label, key, enabled: on, run: () => act(a) });
	e.preventDefault();
	DeskMenu.open([it("rowfrom", "Play from here", "from", !row.end, "Enter"), "-", it("rowdup", "Duplicate", "dup", !row.end && !row.cmd), it("rowloop", "Add loop", "loop", true),
		it("rowleft", "Move left", "up", !row.end && !row.first), it("rowright", "Move right", "down", !row.end && !row.last), "-", it("rowdel", "Remove", "del", !row.end, "Delete")], e.clientX, e.clientY, { title });
}
