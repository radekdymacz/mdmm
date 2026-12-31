"use strict";
/* I-022: type a parameter value (both editors). ⌘-click a value box (Ctrl-click off a Mac), or Enter on a value box that
   has the focus (Tab to it): a field opens over the box with the value as it is shown, selected. Type a value and press
   Enter (or Tab) sets it as one edit (one undo step); Esc, or a click elsewhere, leaves it as it was. Tab with a value
   the box cannot take keeps the field open, marked, as Enter does.
   What may be typed is what the box shows: a number (the nearest value is taken, so 1200 on a box that shows 1196 or
   1210 takes the nearer), a name from a list (a machine, a scale, OFF), as the box writes it, in any case. A number past
   the ends, or a text the box never shows, is refused with the range or the names, and the field stays open. No new
   control: the box itself takes the gesture; double-click is still the default value, a drag still drags.
   The editor gives a host: { range(el) [lo, hi] (the stored values), shown(el, v) the text the box shows for v (or a list:
   the first the box's own, the rest other spellings), get(el), set(el, v), find(el) the box again after a render (or null),
   say(text) }. parse() is pure (deskValueEditTest.js). */
const ValueEdit = (() => {
	const norm = s => String(s).trim().replace(/\s+/g, " ").toLowerCase();
	const tight = s => norm(s).replace(/ /g, "");
	/* a shown text as a number, a unit after it allowed ("12", "+3", "-64", "1.5 s", "50%", "2 bars"); null when the text is
	   not one ("C-4", "1/16", "L12", "OFF") */
	const numOf = s => { const m = /^\s*([+-]?\d+(?:[.,]\d+)?)\s*([a-zµ%°]*)\s*$/i.exec(String(s)); return m ? +m[1].replace(",", ".") : null; };
	const forms = (shown, v) => { const f = shown(v); return Array.isArray(f) ? f.map(String) : [String(f)]; };
	/* text typed -> {v} (a stored value lo..hi) or {error}; empty text: {empty: true} */
	function parse(text, lo, hi, shown) {
		if (!norm(text)) return { empty: true };
		const all = [];
		for (let v = lo; v <= hi; v++) all.push([v, forms(shown, v)]);
		/* 1. as the box writes it (or another spelling the editor gives), any case, spaces aside */
		for (const [v, fs] of all) if (fs.some(f => tight(f) === tight(text))) return { v };
		const nums = [];
		for (const [v, fs] of all) for (const f of fs) { const x = numOf(f); if (x != null) { nums.push([v, x, f]); break; } }
		const x = numOf(text);
		if (nums.length) {
			let min = nums[0], max = nums[0];
			for (const n of nums) { if (n[1] < min[1]) min = n; if (n[1] > max[1]) max = n; }
			if (x == null) return { error: `Not a value of this box: type a number from ${min[2]} to ${max[2]}.` };
			if (x < min[1] - 1e-9 || x > max[1] + 1e-9) return { error: `Out of range: ${min[2]} to ${max[2]}.` };
			/* 2. a number: the value whose number is nearest (ties: the lower stored value) */
			let best = nums[0];
			for (const n of nums) if (Math.abs(n[1] - x) < Math.abs(best[1] - x)) best = n;
			return { v: best[0] };
		}
		const names = all.map(([, fs]) => fs[0]);
		const some = names.length > 6 ? [...names.slice(0, 4), "…", names[names.length - 1]] : names;
		return { error: `Not a value of this box: type one of ${some.join(", ")}.` };
	}

	let cur = null;	/* {el, input, host} while the field is open */
	function open(el, host) {
		close();
		const v = host.get(el);
		if (v == null) { host.say("This value is not known yet."); return false; }
		const r = el.getBoundingClientRect(), w = Math.max(64, r.width);
		const input = document.createElement("input");
		input.type = "text"; input.className = "vedit"; input.spellcheck = false; input.autocomplete = "off";
		input.setAttribute("aria-label", "Type a value for " + (el.getAttribute("aria-label") || "this value") + ", then Enter (Esc: leave it)");
		input.value = forms(v => host.shown(el, v), v)[0];
		Object.assign(input.style, { left: r.left + (r.width - w) / 2 + "px", top: r.top + "px", width: w + "px", height: Math.max(22, r.height) + "px" });
		document.body.appendChild(input);
		cur = { el, input, host };
		input.addEventListener("keydown", e => {
			e.stopPropagation();
			if (e.key === "Enter") { e.preventDefault(); commit(); }
			else if (e.key === "Escape") { e.preventDefault(); close(true); }
			else if (e.key === "Tab") { if (!commit(true)) e.preventDefault(); }	/* refused: the field stays, marked */
			else input.classList.remove("bad");
		});
		input.addEventListener("blur", () => { if (cur && cur.input === input) close(); });
		input.focus(); input.select();
		return true;
	}
	/* Enter (or Tab, leave: the focus moves on): set it (one edit), or say why not and stay open. False: refused */
	function commit(leave) {
		if (!cur) return true;
		const { el, input, host } = cur, box = el.isConnected ? el : host.find(el);
		if (!box) { close(); return true; }
		const [lo, hi] = host.range(box), p = parse(input.value, lo, hi, v => host.shown(box, v));
		if (p.empty) { close(!leave); return true; }
		if (p.error) { input.classList.add("bad"); input.title = p.error; host.say(p.error); input.select(); return false; }
		close(!leave);
		if (host.get(box) !== p.v) host.set(box, p.v);
		return true;
	}
	/* the field goes; refocus: the box takes the focus back (Enter opens the field again) */
	function close(refocus) {
		if (!cur) return;
		const { el, input, host } = cur; cur = null;
		input.remove();
		if (refocus) { const box = el.isConnected ? el : host.find(el); box?.focus?.({ preventScroll: true }); }
	}
	/* the gesture, from the editor's pointerdown on a value box: ⌘-click (Ctrl-click off a Mac), no other modifier */
	const isOpenClick = e => e.button === 0 && typeof Modifiers !== "undefined" && Modifiers.cmd(e) && !e.altKey && !e.shiftKey;
	return { parse, open, commit, close, isOpenClick, get editing() { return cur ? cur.el : null; } };
})();
/* Values turned by the wheel, a trackpad or the arrow keys: a run on one control, with pauses under 0.7 s, is one undo step (both
   editors). The editor says how a step begins and ends: connect({begin() (what it gives back is run.g), end()}). turn(key): the run of
   the control named key, a new one when the last was another's or is over. stop(): something else begins. */
const ValueRun = (() => {
	const MS = 700, now = () => performance.now();
	let host = null, run = null, timer = 0;
	const live = () => run && now() - run.at <= MS ? run : null;
	function stop() { if (!run) return; clearTimeout(timer); run = null; host.end?.(); }
	function turn(key) {
		if (!live() || run.key !== key) { stop(); run = { key, at: now(), g: null }; run.g = host.begin?.(); }
		run.at = now(); clearTimeout(timer); timer = setTimeout(stop, MS + 10);
		return run;
	}
	/* a click ends it, and any key that turns no value */
	if (typeof document !== "undefined" && document.addEventListener) {
		document.addEventListener("pointerdown", stop, true);
		document.addEventListener("keydown", e => { if (run && (e.ctrlKey || e.metaKey || e.altKey || !/^(Arrow|Page|Shift$)/.test(e.key))) stop(); }, true);
	}
	/* a value box or fader by what it is, as it can be drawn again meanwhile */
	const keyOf = el => Object.entries(el.dataset).filter(([k]) => ["g", "n", "t", "i", "src", "li", "l2"].includes(k)).map(x => x.join("=")).join(" ");
	return { connect(h) { host = h; }, turn, stop, keyOf, get on() { return !!live(); }, MS };
})();
/* A double-click puts a value to its default, a second quick drag doesn't. The browser calls two presses near each other a
   double-click also when each was a drag, so small quick drags on one box threw the value back to its default at the second release.
   still(): neither of the last two presses moved the pointer (a drag's first value is 2 px away). */
const DoubleClick = (() => {
	const FAR = 2;
	let last = [];	/* the two last presses: where, and how far the pointer went from there */
	const down = e => { last = [...last.slice(-1), { id: e.pointerId, x: e.clientX, y: e.clientY, far: 0 }]; };
	const move = e => { const p = last[last.length - 1]; if (p && !p.up && p.id === e.pointerId) p.far = Math.max(p.far, Math.abs(e.clientX - p.x), Math.abs(e.clientY - p.y)); };
	const up = e => { move(e); const p = last[last.length - 1]; if (p) p.up = true; };
	if (typeof window !== "undefined" && window.addEventListener) {
		window.addEventListener("pointerdown", down, true); window.addEventListener("pointermove", move, true);
		window.addEventListener("pointerup", up, true); window.addEventListener("pointercancel", up, true);
	}
	return { down, move, up, still: () => last.every(p => p.far < FAR) };
})();
if (typeof module !== "undefined") module.exports = { ValueEdit, ValueRun, DoubleClick };
