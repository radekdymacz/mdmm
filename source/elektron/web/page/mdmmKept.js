"use strict";
/* What a page of the browser version keeps between visits, one machine's part: the store it shares with every other tab of the
   same site, the computer's pages and the phone's alike. In it under the machine's name
     name               {at, state, setup, gain, ...}   the machine's whole state and the page's settings. at: when somebody's work was last written into it
     name + " journal"  {base, tab, at, docs, pat}      the documents that changed since that state (base: its at), by the tab `tab`
                        whose work they are ("": nobody's, only the pattern chosen there); brought back in another tab they stay that tab's
   and in localStorage, for a tab that is closed this instant (the store takes longer than it has), the journal once more.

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
		let at = 0, seen = 0, whose = "", force = false, why = "";
		const say = w => { if (w !== why) { why = w; tell(w); } };
		const swift = j => { try { if (j) localStorage.setItem(quick, JSON.stringify(j)); else localStorage.removeItem(quick); return true; } catch (_) { return false; } };
		const box = {
			get why() { return why; },
			/* {kept, journal}: what was there; the journal only if it goes on from that state */
			async open() {
				const kept = await get(name), j = await get(quick); let q = null;
				try { q = JSON.parse(localStorage.getItem(quick)); } catch (_) { /* none here */ }
				at = kept && kept.at || 0;
				const l = [j, q].filter(x => x && Array.isArray(x.docs) && (x.base || 0) === at).sort((a, b) => b.at - a.at);
				seen = j && j.at || 0; whose = l[0] && l[0].tab || "";	/* the journal in the store as this tab knows it: another tab that goes on writing makes it a newer one */
				return { kept, journal: l[0] || null };
			},
			/* all: the whole record (none: only the journal); settings: the part of it that is no work; journal: {docs, pat} or null for none;
			   work: somebody's work is in it. True when it is in the store */
			async put({ all, settings, journal, work, now }) {
				if (why === "other" && !force) return false;
				const db = await open(), line = j => j && { ...j, at: Date.now(), base: at, tab: work ? me : j.docs.length ? whose || me : "" };
				if (now && journal) swift(line(journal));
				if (!db) { if (work) say("refused"); return false; }
				return new Promise(ok => {
					const was = at, knew = seen; let other = false, over = false;
					const end = good => { if (over) return; over = true; if (other) say("other"); else if (!good) { at = was; seen = knew; if (work) say("refused"); } else if (why === "refused" || force) say(""); if (good && !now) swift(null); ok(good && !other); };
					try {
						const t = db.transaction("kept", "readwrite"), s = t.objectStore("kept"), one = s.get(name), two = s.get(quick);
						t.oncomplete = () => end(true); t.onabort = t.onerror = () => end(false);
						two.onsuccess = () => {
							const k = one.result, j = two.result;
							const foreign = !force && !!k && ((k.at || 0) !== at || !!j && (j.base || 0) === at && !!j.tab && j.tab !== me && j.at !== seen);
							if (foreign) { if (work) other = true; else if (settings) s.put({ ...k, ...settings }, name); return; }
							if (all) { if (work) at = Math.max(Date.now(), at + 1); s.put({ ...all, at }, name); }
							const l = line(journal) || null; s.put(l, quick); seen = l ? l.at : 0;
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
