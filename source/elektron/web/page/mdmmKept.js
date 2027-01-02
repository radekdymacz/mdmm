"use strict";
/* What a page of the browser version keeps between visits, one machine's part: the store it shares with every other tab of the
   same site, the computer's pages and the phone's alike. In it under the machine's name
     name               {at, state, setup, gain, ...}   the machine's whole state and the page's settings. at: when somebody's work was last written into it
     name + " journal"  {base, next, tab, at, docs, pat}   the documents that changed since that state (base: its at), by the tab `tab`
                        whose work they are ("": nobody's, only the pattern chosen there); brought back in another tab they stay that tab's
   and in localStorage, for a tab that is closed this instant (the store takes longer than it has), the journal once more, each tab's
   under a name of its own ("... journal <tab>"): one tab's must not take the place of another's.

   Two tabs: each goes on from the state it found. Once another tab has put its own work there, this one's would take its place without
   a word: put() refuses, and why is "other" until the person chose this tab (mine()). A tab nobody worked in says nothing and writes its
   settings only. A store that refuses (full, or not allowed here): why is "refused" until a write goes through again. */
const KeptStore = (() => {
	const me = Date.now().toString(36) + Math.random().toString(36).slice(2, 8);
	let opened = null, there = false;
	const open = () => opened = opened || new Promise(ok => {
		try {
			const r = indexedDB.open("mdmm-browser", 1);
			r.onupgradeneeded = () => r.result.createObjectStore("kept");
			r.onsuccess = () => { there = true; ok(r.result); }; r.onerror = () => ok(null); r.onblocked = () => ok(null);
		} catch (e) { console.warn("[kept] nothing is kept between visits here:", e); ok(null); }
	});
	/* one value, for what is not a machine's (the phone's Undo): true when it is really there */
	async function set(key, value) {
		const db = await open(); if (!db) return false;
		return new Promise(ok => {
			try { const t = db.transaction("kept", "readwrite"); t.oncomplete = () => ok(true); t.onabort = t.onerror = () => ok(false); t.objectStore("kept").put(value, key); }
			catch (_) { ok(false); }
		});
	}
	async function get(key) {
		const db = await open(); if (!db) return null;
		return new Promise(ok => { try { const r = db.transaction("kept").objectStore("kept").get(key); r.onsuccess = () => ok(r.result ?? null); r.onerror = () => ok(null); } catch (_) { ok(null); } });
	}
	/* the chosen pattern by itself, at once: the state with it comes seconds later, and the store takes longer than a closed tab has.
	   patternSince: the one chosen after that time, by whichever page; null: none, the state or the journal has it */
	function pattern(name, p) { try { if (p == null) localStorage.removeItem(name + " pattern"); else localStorage.setItem(name + " pattern", JSON.stringify({ p, at: Date.now() })); } catch (_) { /* none here */ } }
	function patternSince(name, at) { try { const q = JSON.parse(localStorage.getItem(name + " pattern")); return q && q.at > at ? q.p : null; } catch (_) { return null; } }
	/* tell(why): what put() found out, each time it is something else */
	return { get works() { return there; }, get, set, pattern, patternSince, of(name, tell) {
		const quick = name + " journal";
		let at = 0, seen = 0, whose = "", force = false, why = "", last = Promise.resolve(); const known = new Set(), going = new Set();	/* going: the `at` of each state that is on its way into the store */
		const say = w => { if (w !== why) { why = w; tell(w); } };
		const mineHere = quick + " " + me;
		const swift = j => { try { if (j) localStorage.setItem(mineHere, JSON.stringify(j)); else for (const k of [mineHere, ...known]) localStorage.removeItem(k); } catch (_) { /* none here */ } };
		const on = j => !!j && Array.isArray(j.docs) && ((j.base || 0) === at || Array.isArray(j.next) && j.next.includes(at));
		/* the closing journals that are there, [[key, journal]]: those that go on from the state at hand */
		const closing = () => {
			const l = [];
			try { for (let i = 0; i < localStorage.length; i++) { const k = localStorage.key(i); if (k === quick || k.startsWith(quick + " ")) { let j = null; try { j = JSON.parse(localStorage.getItem(k)); } catch (_) { /* no journal */ } l.push([k, j]); } } } catch (_) { /* none here */ }
			return l.filter(([, j]) => on(j));
		};
		/* another tab was closed with work in it since this one opened */
		const closed = () => closing().some(([k, j]) => k !== mineHere && !known.has(k) && j.docs.length && j.tab && j.tab !== me && j.at > seen);
		const box = {
			get why() { return why; },
			/* {kept, journal}: what was there; the journal only if it goes on from that state */
			async open() {
				const kept = await get(name), j = await get(quick);
				at = kept && kept.at || 0;
				/* what goes on from a state that is gone is of no use to anybody */
				try { const use = new Set(closing().map(x => x[0])); for (const k of Object.keys(localStorage)) if (k.startsWith(quick) && !use.has(k)) localStorage.removeItem(k); } catch (_) { /* none here */ }
				const here = closing(); for (const [k] of here) known.add(k);
				/* somebody's work before a mere choice of a pattern, then the newest */
				const l = [j, ...here.map(x => x[1])].filter(on).sort((a, b) => !!b.docs.length - !!a.docs.length || b.at - a.at);
				seen = j && j.at || 0; whose = l[0] && l[0].tab || "";	/* the journal in the store as this tab knows it: another tab that goes on writing makes it a newer one */
				let journal = l[0] || null;
				if (journal && (journal.base || 0) !== at) journal = { ...journal, docs: journal.docs.filter(d => !d.done) };	/* the state on its way arrived: it has these, or newer ones */
				return { kept, journal };
			},
			/* all: the whole record (none: only the journal); settings: the part of it that is no work; journal: {docs, pat} or null for none;
			   work: somebody's work is in it. True when it is in the store */
			put(what) {
				const { journal, work, now } = what;
				if (why === "other" && !force) return Promise.resolve(false);
				if (now && journal) swift(this.line(journal, work));
				const next = what.all && work ? Math.max(Date.now(), at + 1, ...[...going].map(x => x + 1)) : 0; if (next) going.add(next);
				const run = () => this.putNow(what, next).finally(() => going.delete(next)); return last = last.then(run, run);	/* one after the other: each goes on from what the one before left */
			},
			line(j, work) { return j && { ...j, at: Date.now(), base: at, next: [...going], tab: work ? me : j.docs.length ? whose || me : "" }; },
			async putNow({ all, settings, journal, work, now }, next) {
				if (why === "other" && !force) return false;
				const db = await open();
				if (!db) { if (work) say("refused"); return false; }
				return new Promise(ok => {
					let is = at, knows = seen, other = false, over = false, apart = false;
					const end = good => { if (over) return; over = true; going.delete(next); if (good) { at = is; seen = knows; } if (other) say("other"); else if (!good) { if (work) say("refused"); } else if (why === "refused" || force) say(""); if (good && !now && !apart) swift(null); ok(good && !other); };
					try {
						const t = db.transaction("kept", "readwrite"), s = t.objectStore("kept"), one = s.get(name), two = s.get(quick);
						t.oncomplete = () => end(true); t.onabort = t.onerror = () => end(false);
						two.onsuccess = () => {
							const k = one.result, j = two.result;
							const foreign = !force && (!!k && (k.at || 0) !== at || !!j && (j.base || 0) === at && !!j.tab && j.tab !== me && j.at !== seen || closed());
							if (foreign) { apart = true; if (work) other = true; else if (settings) s.put({ ...k, ...settings }, name); return; }
							if (all) { if (work) is = next; s.put({ ...all, at: is }, name); }	/* at follows once it is there: the page may go before */
							const l = this.line(journal, work) || null; if (l) { l.base = is; l.next = []; } s.put(l, quick); knows = l ? l.at : 0;
						};
					} catch (e) { console.warn("[kept] not kept:", e); end(false); }
				});
			},
			/* the person wants this tab's work, whatever another one wrote */
			mine() { force = true; return () => { force = false; }; }
		};
		return box;
	} };
})();

/* EXTRA EFFECTS: one setting of the person's for both machines, on the computer's pages and the phone's (on by default) */
const Extras = (() => {
	const KEY = "mdmm extras"; let on = true;
	try { on = localStorage.getItem(KEY) !== "off"; } catch (_) { /* none here: on, until the page closes as it was set */ }
	return { get on() { return on; }, set(v) { on = v; try { if (on) localStorage.removeItem(KEY); else localStorage.setItem(KEY, "off"); } catch (_) { /* none here */ } } };
})();
