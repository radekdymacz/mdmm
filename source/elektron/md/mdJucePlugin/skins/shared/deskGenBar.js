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
/* the MUTATE bar's Clear key, beside R and the same key: the track back to the kit's saved sound (the page's revertTrack) */
const clearKey = (can, tip, label) => `<button class="kc cream kclear" id="revert" ${can ? "" : "disabled"} title="${tip}" aria-label="${label}"><small>Clear</small><kbd>↺</kbd></button>`;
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
   as wide as the grid. Left: what a click writes (the trig types, the new note's length). Right: the steps shown (All, 1 to 4),
   Follow, the clipboard's keys, the generator of the selected track, the ? key. */
/* the steps shown: All, and one key for each page the pattern has; [ and ] step through the pages */
const pageSeg = (n, cur, all, follow) => `<span class="pgwrap"><span class="pagectl pgseg" role="group" aria-label="Steps shown"><button class="akey" id="pgall" aria-pressed="${all}" title="Show all steps">All</button>${Array.from({ length: n }, (_, k) => `<button class="akey pl${!all && k === cur ? " cur" : ""}" data-plp="${k}" aria-pressed="${!all && k === cur}" aria-label="Page ${k + 1}: steps ${k * 16 + 1} to ${k * 16 + 16}" title="Steps ${k * 16 + 1} to ${k * 16 + 16}. Keys [ and ]: the page before, the next page"><i class="led"></i>${k + 1}</button>`).join("")}</span><button class="akey" id="pgfollow" aria-pressed="${follow}" title="The page follows the play position"><i class="led"></i>Follow</button></span>`;
/* COPY CLR PASTE and their menu: one set of keys, on the LCD's second line; the pages with an action
   bar of their own (Pattern, Kit) show it there instead (SecKeys.place, from the page's top render), so each key is there once */
const SecKeys = {
	inPage: ws => ws === "seq" || ws === "sound",
	keys: null,
	html() { return `<span class="lcdsec actsec" role="group" aria-label="Clipboard">${this.keys || ""}</span>`; },
	place(ws) {
		const inPage = this.inPage(ws);
		const lcd = document.querySelector(".lcdpanel .lcdsec"); if (!lcd) return;
		if (this.keys == null) this.keys = lcd.innerHTML;
		if (inPage ? lcd.innerHTML : !lcd.innerHTML) lcd.innerHTML = inPage ? "" : this.keys;
	}
};
/* the keys of the page that work on the selected steps: a press on them keeps the selection */
const SEL_KEYS = ".actsec,#lockLane";
const diceSvg = `<svg viewBox="0 0 16 16" aria-hidden="true"><rect x="2.5" y="2.5" width="11" height="11" rx="2.5"/><circle cx="5.6" cy="5.6" r=".9"/><circle cx="10.4" cy="5.6" r=".9"/><circle cx="8" cy="8" r=".9"/><circle cx="5.6" cy="10.4" r=".9"/><circle cx="10.4" cy="10.4" r=".9"/></svg>`;
const actBar = (left, pages, t, name, legend) => `<div class="actbar">${left}<i class="actgap"></i>${pages}${SecKeys.html()}<button class="akey adice" data-genopen="${t}" aria-label="GEN, ${name}" title="GEN: generate ${name}">${diceSvg}</button>${legend}</div>`;

/* the step-gesture popup (the ? key): it opens under the key and is kept fully inside the window, right of the track list (it is measured while hidden, then shifted) */
function legendFit(box) {
	const p = box && box.querySelector(".glegpop"); if (!p) return;
	p.style.transform = ""; const r = p.getBoundingClientRect(), rail = document.querySelector("#rail"), lo = (rail ? rail.getBoundingClientRect().right : 0) + 8, hi = innerWidth - 8;
	const dx = r.left < lo ? lo - r.left : r.right > hi ? hi - r.right : 0; if (dx) p.style.transform = `translateX(${dx}px)`;
}
for (const ev of ["mouseover", "focusin"]) document.addEventListener(ev, e => { const b = e.target.closest?.(".steplegend"); if (b) legendFit(b); });
