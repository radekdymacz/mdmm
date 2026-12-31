"use strict";
/* What an Undo takes back, in words. All pages (the phone's too).
     Words.of(d, command)  a command of the contract as a few words, "TRIG, TRACK 5", or null. d: {mm, name(t, pid) (a value's name), track(t) (its number; without: t + 1)}
     Words.short(text)     what a desk says, for a display of two short lines
     UndoWords             the computer's pages: remembers the words of each undo step by its number, as the machine counts them.
       connect({d, counts() -> {undo, redo}, recording(), drawn() (draws the two keys' tooltips again)})
       next(words)         the next edit is known by these words: what the person did, where the command says less
       name(words)         the newest step is known by these words
       note(result)        the answer to an undo or redo as one line: "Undone: trig, track 5", "Done again: ..."
       tips(undo, redo)    the two keys' tooltips name the step they would take
   Plain DOM, ES2020. */
const Words = {
	/* what a desk says, for a display of two short lines: its first sentence, without the computer's words */
	short(t) { t = t.replace(/<[^>]+>/g, "").replace(/\s*\([^)]*\)/g, "").replace(/\bthe plug-in\b/gi, "mdmm").replace(/\bSysEx 0x[0-9A-F]+\s*/gi, ""); const s = t.split(/[.:;] |\.$/)[0].trim(); return s.length <= 46 ? s : s.slice(0, 45).replace(/\s+\S*$/, "") + "…"; },
	list: {
		trig: "TRIG", accent: "ACCENT", slide: "SLIDE", swingStep: "SWING", step: "NOTE", steps: "STEPS", lock: "LOCK", clearLane: "LOCKS CLEARED", clearLocks: "LOCKS CLEARED", clearSteps: "STEPS CLEARED", clearPattern: "PATTERN CLEARED", patClear: "PATTERN CLEARED",
		pasteSteps: "STEPS PASTED", copyStepsTo: "STEPS COPIED", rotate: "STEPS MOVED", doublePattern: "DOUBLE LENGTH", length: "LENGTH", totalLength: "LENGTH", speed: "SPEED", swing: "SWING", accentAmount: "ACCENT AMOUNT", transpose: "TRANSPOSE", arp: "ARP",
		param: "VALUE", params: "VALUES", level: "LEVEL", tweak: "ALL TRACKS", machine: "MACHINE", soundPut: "SOUND", soundMake: "NEW SOUND", soundSet: "SOUND", clearSound: "SOUND CLEARED", lfo: "LFO", route: "OUTPUT", masterFx: "MASTER", kitName: "KIT NAME", trackPaste: "TRACK PASTED", trackClear: "TRACK CLEARED", revertTrack: "SOUND BACK",
		patPaste: "PATTERN PASTED", patCopyTo: "PATTERN COPIED", patternKit: "KIT OF THE PATTERN", kitPaste: "KIT PASTED", kitClear: "KIT CLEARED", kitCopyTo: "KIT COPIED", kitStarter: "SOUNDS", kitRename: "KIT NAME", saveKit: "KIT SAVED", kitSaveAs: "KIT SAVED",
		rowSet: "SONG ROW", rowInsert: "SONG ROW ADDED", rowDelete: "SONG ROW DELETED", rowMove: "SONG ROW MOVED", pasteRow: "SONG ROW PASTED", songPaste: "SONG PASTED", songClear: "SONG CLEARED", songRename: "SONG NAME", songCopyTo: "SONG COPIED", tempo: "TEMPO", set: "WORK FROM BEFORE THE RESTART",
		/* the computer's pages only */
		assign: "ASSIGN", clearStepLocks: "LOCKS CLEARED", group: "GROUP", input: "INPUT", legato: "LEGATO", markMode: "ALL TRACKS", masterTune: "TUNING", midiTrack: "MIDI TRACK", multiEnv: "MULTI ENVELOPE", multiMap: "MULTI MAP",
		multiMapDelete: "MULTI MAP", multiMapSplit: "MULTI MAP", multiTrig: "MULTI TRIG", pasteSound: "SOUND PASTED", portamento: "PORTAMENTO", routing: "OUTPUT", tonal: "TONAL", extended: "KIT MODE", trigPos: "TRIG POSITION", globalSet: "GLOBAL", globalPaste: "GLOBAL PASTED"
	},
	take: () => null,	/* the gesture of the take being recorded; the phone's */
	of(d, c) {
		const w = this.list[c.op]; if (!w) return null;
		if (c.g && c.g === this.take()) return "RECORDING";	/* a take is one step */
		const t = typeof c.t === "number" ? ` TRACK ${d.track ? d.track(c.t) : c.t + 1}` : "", s = typeof c.s === "number" && t ? ` STEP ${c.s + 1}` : "";
		if ((c.op === "param" || c.op === "lock") && t) { const n = d.name(c.t, d.mm ? (c.page || 0) * 8 + c.i : c.i); return `${c.op === "lock" ? "LOCK " : ""}${n || "VALUE"},${s || t}`; }
		if (c.op === "steps" && c.rows && c.rows.length === 1) return `STEPS, TRACK ${d.track ? d.track(c.rows[0].t) : c.rows[0].t + 1}${c.to - c.from === 1 ? ` STEP ${c.from + 1}` : ""}`;
		return w + (t ? "," + t : "") + s;
	}
};
const UndoWords = (() => {
	let host = null, labels = [], over = null, word = null, at = 0, count = 0, redos = 0, again = false, turned = false, step = 0;	/* step: the gesture of the last command */
	const asked = new Map(), low = t => t.toLowerCase().replace(/\b([a-km]\d+|(lfo|eq|midi)\d*)\b/g, x => x.toUpperCase()),	/* E04, K12, M1, LFO stay */ LATE = 3000;
	/* every command on its way out (Bridge.onSend) */
	function sent(m) {
		if (!host) return;
		if (m.op === "undo" || m.op === "redo") { const n = host.counts().undo; asked.set(m.id, labels[m.op === "undo" ? n : n + 1] || null); if (asked.size > 20) asked.delete(asked.keys().next().value); again = m.op === "redo"; return; }
		/* an unused LFO that takes the value just moved as its target: the step keeps the value's name */
		const g = m.g || 0, target = host.d.mm ? m.op === "param" && m.page >= 4 && m.page <= 6 && m.i < 2 : m.op === "lfo";
		if (target && g && g === step) return;
		step = g;
		const w = Words.of(host.d, m) && over || Words.of(host.d, m); if (w) { over = null; word = m.op === "set" ? null : w; turned = ["param", "params", "level", "tweak", "lfo"].includes(m.op); at = Date.now(); again = false; }
	}
	/* the machine's news: a step more is the last command's; without one it is what the machine recorded */
	function hear(m) {
		if (!host || m.type !== "machine" && m.type !== "reset") return;
		if (m.type === "reset") { labels = []; word = null; count = redos = 0; again = false; return; }
		const h = m.doc.history || {}, n = h.undoCount || 0;
		const r = h.redoCount || 0, now = word && Date.now() - at < LATE ? word : null;
		/* a take being recorded: its steps are its rounds, with the values turned in them; another edit in it keeps its words */
		if (h.take != null && n > count && !r && !again) { for (let i = Math.max(count, n - h.take) + 1; i <= n; i++) labels[i] = now && !turned ? now : "RECORDING"; labels.length = n + 1; word = null; count = n; redos = r; return; }
		if (n > count && !r && !(again || !now && n + r === count + redos)) { for (let i = count + 1; i <= n; i++) labels[i] = now || (host.recording() ? "RECORDING" : null); labels.length = n + 1; word = null; }
		if (n > count) again = false;
		count = n; redos = r;
	}
	/* the newest step by another name: a new beat is several commands */
	function name(w) { if (!host) return; labels[host.counts().undo] = w; host.drawn?.(); }
	function note(r) {
		if (!asked.has(r.id) || r.note && !/^(Undo|Redo)\b/.test(r.note)) return r.note;	/* the machine's own words: "Undone: recording", "Nothing more in this take" */
		const w = asked.get(r.id), u = r.op ? r.op === "undo" : /^Undo/.test(r.note || "");
		return w ? (r.note || (u ? "Undo" : "Redo")).replace(/^(Undo|Redo)( in [A-H]\d\d)?/, (_, x, at) => `${u ? "Undone" : "Done again"}${at || ""}: ${low(w)}`) : r.note;
	}
	function tips(undo, redo) {
		if (!host) return;
		const { undo: n } = host.counts(), set = (e, name, w, keys) => { const t = `${name}${w ? ": " + low(w) : ""} (${keys})`; if (e && e.title !== t && e.dataset.undoTip !== t) { e.title = e.dataset.undoTip = t; } };
		set(undo, "Undo", labels[n], Modifiers.say("Cmd+Z")); set(redo, "Redo", labels[n + 1], Modifiers.say("Shift+Cmd+Z"));
	}
	return { next(w) { over = w; }, connect(h) { host = h; Bridge.onSend(sent); Bridge.onMessage(hear); }, sent, hear, note, name, tips, label: i => labels[i] || null };
})();
if (typeof module !== "undefined") module.exports = { Words, UndoWords };
