"use strict";
/* The sound library of the Sampler page (mdmmSampler.js): what it holds, where it is kept, and how files get in and out. No page in here.
   Three sources: recordings and the person's own files, kept in a store of their own in this browser ("mdmm-sounds"; the list and the
   audio apart, so the list opens without any audio), and what is built in: the machine's own samples (from the module) and the starter
   sounds, twelve files beside the page that are fetched when one of their sounds is first wanted. Of a built-in sound the store keeps only
   what the person changed: star, kind, start and end.
     a sound  {id, src: "rec" | "file" | "built", name, kind, folder, len, rate, wave, fav, from, to, ...}; lengths in samples
     open({rom(i), starter: address}), on(): something changed
     here(s): its samples if they are at hand, pcm(s): a promise of them
     add(sound, samples), set(s), remove(s), read(files, progress), save()
     four, kindOf, wave, heights, aiff, riff, zip, unzip   pure, for the test */
const SoundLibrary = (() => {
	const RATE = 44100, MOST = 120 * RATE, KEEP = 60, STORE = "mdmm-sounds", AUDIO = /\.(wav|wave|aiff?|aifc|mp3|m4a|aac|flac|ogg|oga|opus)$/i, ZIP = /\.zip$/i;
	const KINDS = [["kick", "Kick"], ["snare", "Snare"], ["clap", "Clap"], ["hat", "Hat"], ["cymbal", "Cymbal"], ["tom", "Tom"], ["perc", "Perc"], ["bass", "Bass"], ["synth", "Synth"], ["voice", "Voice"], ["fx", "Effect"], ["loop", "Loop"]];
	const ALSO = { kick: "bass drum bd", snare: "sd snare drum", clap: "cp hand clap", hat: "hi hat hihat hh", cymbal: "cy crash ride", perc: "percussion", synth: "chord pad lead", voice: "vocal vox", fx: "effect noise", loop: "break beat" };
	const byId = new Map(), cache = new Map(), pinned = new Set(), packs = {}, marks = new Map(); let db = null, lines = null, count = 0, host = {}, asked = false, wire = null, starting = null;
	const api = { on() { } };

	/* ===== names and kinds (pure) ===== */
	const split = s => String(s).replace(/([a-z])([A-Z])/g, "$1 $2");
	/* a word of the file's name, then of its folder; else Perc */
	const WORDS = [["loop", /\b(loops?|breaks?|breakbeat|beats?|grooves?|bpm|d?lp)\b/], ["kick", /kick|\bbd\b|bass ?drum/], ["clap", /claps?\b|\bcp\b|\bsnaps?\b/], ["snare", /snare|\bsd\b|\bsn\b/], ["hat", /hats?\b|\bhh\b|\boh\b|\bch\b/], ["cymbal", /cymbal|\bcym?\b|crash|\bride/], ["tom", /\btoms?\b/],
		["perc", /\bperc|\brim|conga|bongo|cowbell|shaker|tamb|clave|\bblock/], ["bass", /bass|\bsub\b|\bbs\b/], ["voice", /\bvox|\bvoc|voice|choir|\bsing|\bspeak/], ["fx", /\bfx\b|\bsfx\b|noise|riser?\b|sweep|impact|effect|\bzap|laser/], ["synth", /synth|\bpads?\b|chords?\b|\bchd\b|\blead|\bkeys?\b|\bstabs?\b|string|\bstr\b|piano|organ|\barp|pluck/]];
	function kindOf(name, folder = "") {
		for (const t of [name, folder]) { const w = split(t).toLowerCase().replace(/[^a-z]+/g, " ").trim(), k = WORDS.find(([, r]) => r.test(w)); if (k) return k[0]; if (/808/.test(t)) return "bass"; }
		return "perc";
	}
	/* four letters for the machine, from a name: the drums' words become its own two letters (Deep kick = DEBD), a note or a chord is left
	   out; one word gives four letters, two give two each, three two, one and one; with a figure the first letters and its last two figures */
	const NOTE = /^[A-G][#b]?(m|maj|min|sus|dim|aug)?\d*$/, CODE = ["BD", "SD", "CP", "OH", "HH", "TM", "BS"];
	const DRUM = { kick: [/\b(bass drum|kick|bd)\b/gi, "BD"], snare: [/\b(snare|sd)\b/gi, "SD"], clap: [/\b(clap|cp)\b/gi, "CP"], hat: [/\b(open (hi ?)?hat|(hi ?)?hat open|oh)\b/gi, "OH", /\b((hi ?)?hat|hh)\b/gi, "HH"], tom: [/\btom\b/gi, "TM"], bass: [/\bbass\b/gi, "BS"] };
	function four(name, kind) {
		const t = split(name).split(/[^A-Za-z0-9#]+/).filter(Boolean), no = t.filter(x => !NOTE.test(x)), plain = (no.length ? no : t).join(" ").replace(/([A-Za-z])(?=\d)|(\d)(?=[A-Za-z])/g, "$& "), c = DRUM[kind] || [];
		let s = plain; for (let i = 0; i < c.length; i += 2) s = s.replace(c[i], c[i + 1]); if (CODE.includes(s)) s = plain;
		const w = s.toUpperCase().match(/[A-Z]+|\d+/g) || ["SMPL"], a = w.filter(x => !/\d/.test(x)), d = w.filter(x => /\d/.test(x)).map(x => x.slice(-2).padStart(2, "0")).pop();
		if (!a.length) return d; if (d) return (c.length && a.find(x => CODE.includes(x)) || (a[1] ? a[0][0] + a[1][0] : a[0].slice(0, 2))) + d;
		return a.length === 1 ? a[0].slice(0, 4) : a[0].slice(0, 2) + (a.length === 2 ? a[1].slice(0, 2) : a[1][0] + a[2][0]);
	}

	/* ===== samples (pure) ===== */
	const CH = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
	/* the small picture of the list: 32 heights, one letter each */
	function wave(x) { const h = []; let top = 1e-4; for (let c = 0; c < 32; c++) { let m = 0; for (let i = Math.floor(c * x.length / 32), e = Math.floor((c + 1) * x.length / 32); i < e; i++) m = Math.max(m, Math.abs(x[i])); h.push(m); top = Math.max(top, m); } return h.map(v => CH[Math.round(v / top * 60)]).join(""); }
	const heights = w => Array.from(w, c => CH.indexOf(c) / 63);
	const to16 = x => { const o = new Int16Array(x.length); for (let i = 0; i < x.length; i++) o[i] = Math.max(-32768, Math.min(32767, Math.round(x[i] * 32768))); return o; };
	const from16 = x => { const o = new Float32Array(x.length); for (let i = 0; i < x.length; i++) o[i] = x[i] / 32768; return o; };
	const hash = x => { let h = 2166136261; for (let i = 0; i < x.length; i++) h = Math.imul(h ^ (x[i] & 0xffff), 16777619); return (h >>> 0).toString(36) + "." + x.length; };
	/* AIFF and AIFF-C without compression: not every browser reads them. {rate, channels: [samples]} or null */
	function aiff(b) {
		const v = new DataView(b.buffer, b.byteOffset, b.byteLength), id = o => String.fromCharCode(b[o], b[o + 1], b[o + 2], b[o + 3]); if (b.length < 54 || id(0) !== "FORM" || !/^AIF[FC]$/.test(id(8))) return null;
		let ch = 0, n = 0, bits = 0, rate = 0, type = "NONE", data = -1, size = 0;
		for (let o = 12; o + 8 <= b.length; o += 8 + v.getUint32(o + 4) + (v.getUint32(o + 4) & 1)) {
			if (id(o) === "COMM") { ch = v.getUint16(o + 8); n = v.getUint32(o + 10); bits = v.getUint16(o + 14); rate = (v.getUint32(o + 18) * 2 ** 32 + v.getUint32(o + 22)) * 2 ** ((v.getUint16(o + 16) & 0x7fff) - 16383 - 63); if (id(8) === "AIFC") type = id(o + 26); }
			else if (id(o) === "SSND") { data = o + 16 + v.getUint32(o + 8); size = v.getUint32(o + 4) - 8; }
		}
		const little = type === "sowt", real = /^fl32$/i.test(type); return data < 0 || !(real || little || type === "NONE" || type === "twos") ? null : samples(b, { ch, rate, bits, real, little, data, size: Math.min(size, n * ch * Math.ceil(bits / 8)) });
	}
	/* WAV, exactly: a browser turns 16 bits into other numbers and back into slightly different ones */
	function riff(b) {
		const v = new DataView(b.buffer, b.byteOffset, b.byteLength), id = o => String.fromCharCode(b[o], b[o + 1], b[o + 2], b[o + 3]); if (b.length < 44 || id(0) !== "RIFF" || id(8) !== "WAVE") return null;
		let f = null; for (let o = 12; o + 8 <= b.length; o += 8 + v.getUint32(o + 4, true) + (v.getUint32(o + 4, true) & 1)) {
			if (id(o) === "fmt ") { let kind = v.getUint16(o + 8, true); if (kind === 0xfffe && o + 34 <= b.length) kind = v.getUint16(o + 32, true); f = { ch: v.getUint16(o + 10, true), rate: v.getUint32(o + 12, true), bits: v.getUint16(o + 22, true), real: kind === 3, kind, little: true }; }
			else if (id(o) === "data") return !f || !(f.kind === 1 || (f.kind === 3 && f.bits === 32)) ? null : samples(b, { ...f, data: o + 8, size: v.getUint32(o + 4, true) });
		}
		return null;
	}
	function samples(b, { ch, rate, bits, real, little, data, size }) {
		const v = new DataView(b.buffer, b.byteOffset, b.byteLength), w = Math.ceil(bits / 8); if (!ch || !rate || w < 1 || w > 4) return null; const n = Math.floor(Math.min(size, b.length - data) / (ch * w)), full = 256 ** w, low = w === 1 && little, channels = Array.from({ length: ch }, () => new Float32Array(Math.max(0, n)));	/* 8 bits in a WAV have no sign */
		for (let i = 0, o = data; i < n; i++) for (let c = 0; c < ch; c++, o += w) { if (real) { channels[c][i] = v.getFloat32(o, little); continue; } let s = 0; for (let k = 0; k < w; k++) s = s * 256 + b[little ? o + w - 1 - k : o + k]; channels[c][i] = (low ? s - 128 : s >= full / 2 ? s - full : s) / (full / 2); }
		return { rate, channels };
	}
	const mono = l => { if (l.length === 1) return l[0]; const o = new Float32Array(l[0].length); for (const c of l) for (let i = 0; i < o.length; i++) o[i] += c[i] / l.length; return o; };
	/* a FLAC file can have a note in front (ID3) that not every browser skips */
	const bare = b => { if (b[0] !== 0x49 || b[1] !== 0x44 || b[2] !== 0x33) return b; const at = 10 + (b[6] << 21 | b[7] << 14 | b[8] << 7 | b[9]); return b[at] === 0x66 && b[at + 1] === 0x4c && b[at + 2] === 0x61 && b[at + 3] === 0x43 ? b.subarray(at) : b; };
	/* any audio file as mono samples at 44.1 kHz */
	async function decode(bytes) {
		const b = bare(bytes), a = aiff(b) || riff(b);
		if (a) { const x = mono(a.channels); if (a.rate === RATE || !x.length) return x; const q = new OfflineAudioContext(1, Math.ceil(x.length * RATE / a.rate), RATE), f = q.createBuffer(1, x.length, a.rate), s = q.createBufferSource(); f.copyToChannel(x, 0); s.buffer = f; s.connect(q.destination); s.start(); return (await q.startRendering()).getChannelData(0); }
		const r = await new OfflineAudioContext(1, 1, RATE).decodeAudioData(b.slice().buffer); return mono(Array.from({ length: r.numberOfChannels }, (_, c) => r.getChannelData(c)));
	}

	/* ===== a .zip: the copy of the library. Written without compression, read with or without (pure) ===== */
	let table = null;
	function crc(b) { if (!table) table = Uint32Array.from({ length: 256 }, (_, n) => { for (let k = 0; k < 8; k++) n = n & 1 ? n >>> 1 ^ 0xedb88320 : n >>> 1; return n; }); let c = 0xffffffff; for (let i = 0; i < b.length; i++) c = table[(c ^ b[i]) & 255] ^ c >>> 8; return ~c >>> 0; }
	/* files: an async run of [name, bytes] */
	async function zip(files) {
		const parts = [], dir = []; let at = 0;
		const head = (sig, extra, size) => { const v = new DataView(new ArrayBuffer(size)); v.setUint32(0, sig, true); extra(v); return new Uint8Array(v.buffer); };
		for await (const [name, b] of files) {
			const n = new TextEncoder().encode(name), sum = crc(b), same = (v, o) => { v.setUint16(o, 20, true); v.setUint16(o + 2, 0x800, true); v.setUint16(o + 8, 0x21, true); v.setUint32(o + 10, sum, true); v.setUint32(o + 14, b.length, true); v.setUint32(o + 18, b.length, true); v.setUint16(o + 22, n.length, true); }, here = at;
			if (at + b.length > 0xfff00000 || dir.length > 130000) throw new Error("The library is too large for one file.");
			parts.push(new Blob([head(0x04034b50, v => same(v, 4), 30), n, b])); at += 30 + n.length + b.length;
			dir.push(head(0x02014b50, v => { v.setUint16(4, 20, true); same(v, 6); v.setUint32(42, here, true); }, 46), n);
		}
		const size = dir.reduce((s, x) => s + x.length, 0); return new Blob([...parts, ...dir, head(0x06054b50, v => { v.setUint16(8, dir.length / 2, true); v.setUint16(10, dir.length / 2, true); v.setUint32(12, size, true); v.setUint32(16, at, true); }, 22)], { type: "application/zip" });
	}
	/* [{name, bytes(): a promise}] */
	async function unzip(blob) {
		const get = async (a, n) => new Uint8Array(await blob.slice(a, a + n).arrayBuffer()), tail = Math.max(0, blob.size - 65558), e = await get(tail, blob.size - tail), no = () => new Error("This .zip file can't be read.");
		let o = e.length - 22; while (o >= 0 && !(e[o] === 0x50 && e[o + 1] === 0x4b && e[o + 2] === 5 && e[o + 3] === 6)) o--; if (o < 0) throw no();
		const q = new DataView(e.buffer, o), n = q.getUint16(10, true), size = q.getUint32(12, true), from = q.getUint32(16, true); if (n === 0xffff || from === 0xffffffff) throw no();
		const d = await get(from, size), v = new DataView(d.buffer), l = [];
		for (let i = 0, p = 0; i < n && p + 46 <= d.length; i++) {
			if (v.getUint32(p, true) !== 0x02014b50) throw no(); const how = v.getUint16(p + 10, true), packed = v.getUint32(p + 20, true), nl = v.getUint16(p + 28, true), at = v.getUint32(p + 42, true), name = new TextDecoder().decode(d.subarray(p + 46, p + 46 + nl)); p += 46 + nl + v.getUint16(p + 30, true) + v.getUint16(p + 32, true);
			if (!name.endsWith("/")) l.push({ name, bytes: async () => { const h = new DataView((await get(at, 30)).buffer), b = await get(at + 30 + h.getUint16(26, true) + h.getUint16(28, true), packed); if (!how) return b; if (how !== 8) throw no(); return new Uint8Array(await new Response(new Blob([b]).stream().pipeThrough(new DecompressionStream("deflate-raw"))).arrayBuffer()); } });
		}
		return l;
	}

	/* ===== the store ===== */
	const done = r => new Promise((ok, no) => { r.onsuccess = () => ok(r.result); r.onerror = () => no(r.error); });
	const write = (stores, f) => new Promise((ok, no) => { if (!db) { no(new Error("no store")); return; } const t = db.transaction(stores, "readwrite"); t.oncomplete = () => { if (wire) wire.postMessage(1); ok(); }; t.onerror = t.onabort = () => no(t.error || new Error("not kept")); f(...stores.map(s => t.objectStore(s))); });
	const row = s => { const o = { ...s }; for (const k of ["find", "order"]) delete o[k]; return o; };
	function put(s) { byId.set(s.id, s); s.find = null; lines = null; return s; }
	const marked = s => { const m = marks.get(s.id); if (m) Object.assign(s, m); return s; };
	async function load() {
		const t = db.transaction(["sounds", "marks"]), [l, m] = await Promise.all([done(t.objectStore("sounds").getAll()), done(t.objectStore("marks").getAll())]), ids = new Set(l.map(s => s.id));
		marks.clear(); for (const x of m) { const { id, ...o } = x; marks.set(id, o); }
		for (const s of [...byId.values()]) if (s.src === "built") marked(s); else if (!ids.has(s.id) && !pinned.has(s.id)) byId.delete(s.id);
		for (const s of l) put(Object.assign(byId.get(s.id) || {}, s)); lines = null;
	}
	async function open(h) {
		host = h;
		for (let i = 0; i < 48; i++) { const r = host.rom && host.rom(i); if (r && r.pcm.length) { const x = from16(r.pcm), id = "rom" + i; put({ id, src: "built", name: r.name.trim() || "ROM-" + (i + 1), kind: kindOf(r.name), folder: "Built in", code: r.name.trim(), len: x.length, rate: r.rate || RATE, wave: wave(x), fav: false, from: 0, to: x.length, order: i }); pinned.add(id); cache.set(id, x); } }
		try {
			const r = indexedDB.open(STORE, 1); r.onupgradeneeded = () => { r.result.createObjectStore("sounds", { keyPath: "id" }); r.result.createObjectStore("marks", { keyPath: "id" }); r.result.createObjectStore("audio"); };
			db = await done(r); db.onversionchange = () => db.close(); await load();
			/* another page of this browser changed it */
			if (typeof BroadcastChannel !== "undefined") { wire = new BroadcastChannel(STORE); wire.onmessage = () => load().then(api.on, () => { }); }
		} catch (e) { db = null; console.warn("[desk] the sound library is not kept between visits here:", e); }
		api.on(); starter();
	}
	/* the list of the starter sounds; the page works without it */
	function starter() {
		if (!host.starter || starting) return starting; return starting = fetch(host.starter + "sounds.json").then(r => { if (!r.ok) throw new Error(r.status); return r.json(); }).then(async d => {
			d.sounds.forEach((q, i) => put(marked({ id: "+" + q.name, src: "built", name: q.name, kind: q.kind, folder: q.folder, code: q.slot, len: q.n, rate: RATE, wave: q.wave, fav: false, from: 0, to: q.n, order: 100 + i, pack: q.kind, at: q.at }))); api.on();
			for (const k of ["kick", "snare", "clap", "hat"]) await pack(k).catch(() => { });
		}).catch(e => { starting = null; console.warn("[desk] no starter sounds here:", e.message || e); });
	}
	function pack(k) {
		const p = packs[k] || (packs[k] = { x: null }); if (p.x || p.wait) return p.wait || Promise.resolve(p.x);
		return p.wait = fetch(host.starter + k + ".flac").then(r => { if (!r.ok) throw new Error(r.status); return r.arrayBuffer(); }).then(b => decode(new Uint8Array(b))).then(x => p.x = x).finally(() => { p.wait = null; });
	}
	function here(s) { if (s.pack) { const p = packs[s.pack]; return p && p.x ? p.x.subarray(s.at, s.at + s.len) : null; } const x = cache.get(s.id); if (x && !pinned.has(s.id)) { cache.delete(s.id); cache.set(s.id, x); } return x || null; }
	function hold(id, x) { cache.set(id, x); let n = cache.size - pinned.size - KEEP; for (const k of cache.keys()) { if (n <= 0) break; if (!pinned.has(k) && k !== id) { cache.delete(k); n--; } } return x; }
	async function pcm(s) { const x = here(s); if (x) return x; if (s.pack) { await pack(s.pack); return here(s); } const b = db && await done(db.transaction("audio").objectStore("audio").get(s.id)); if (!b) throw new Error("gone"); return hold(s.id, from16(b)); }

	/* ===== what changes it ===== */
	/* keeps a sound: {src, name, folder, from, to, ...} and its samples. One that is there already is given back as it is */
	async function add(o, x) {
		const b = to16(x.length > MOST ? x.subarray(0, MOST) : x), h = hash(b), old = [...byId.values()].find(s => s.hash === h && s.src === o.src && s.name === o.name && s.folder === o.folder); if (old) return { s: old, old: true };
		const f = from16(b), s = put({ kind: kindOf(o.name, o.folder), fav: false, from: 0, to: b.length, date: Date.now(), ...o, id: Date.now().toString(36) + "-" + (++count).toString(36) + Math.random().toString(36).slice(2, 6), len: b.length, rate: RATE, wave: wave(f), hash: h });
		pinned.add(s.id); cache.set(s.id, f);	/* until the store has it */
		if (!asked && navigator.storage && navigator.storage.persist) { asked = true; navigator.storage.persist().catch(() => { }); }
		try { await write(["sounds", "audio"], (l, a) => { l.put(row(s)); a.put(b, s.id); }); pinned.delete(s.id); } catch (e) { s.loose = true; console.warn("[desk] a sound is not kept:", e); }
		return { s, old: false };
	}
	/* s changed: name, kind, star, start or end */
	function set(s) {
		put(s); const m = { fav: s.fav, kind: s.kind, from: s.from, to: s.to }; if (s.src === "built") marks.set(s.id, m);
		return (s.src === "built" ? write(["marks"], k => k.put({ id: s.id, ...m })) : s.loose ? Promise.resolve() : write(["sounds"], l => l.put(row(s)))).catch(e => console.warn("[desk] a change of the library is not kept:", e));
	}
	function remove(s) { byId.delete(s.id); cache.delete(s.id); pinned.delete(s.id); lines = null; return write(["sounds", "audio"], (l, a) => { l.delete(s.id); a.delete(s.id); }).catch(() => { }); }

	/* ===== files in and out ===== */
	/* what was dropped, or null when no sound can be in it. At once: a drop's items are gone after its event */
	function collect(dt) {
		const l = [...dt.items].filter(i => i.kind === "file").map(i => ({ e: i.webkitGetAsEntry && i.webkitGetAsEntry(), f: i.getAsFile() })).filter(i => i.f || i.e), dir = l.some(i => i.e && i.e.isDirectory), pack = l.some(i => i.f && ZIP.test(i.f.name));
		if (!dir && !l.some(i => i.f && (AUDIO.test(i.f.name) || ZIP.test(i.f.name)))) return null;
		const walk = async (e, path) => {
			if (e.isFile) return AUDIO.test(e.name) ? [{ file: await new Promise((ok, no) => e.file(ok, no)), folder: path }] : [];
			const r = e.createReader(), all = []; for (; ;) { const k = await new Promise((ok, no) => r.readEntries(ok, no)); if (!k.length) break; all.push(...k); }
			const out = []; for (const k of all) out.push(...await walk(k, path ? path + " / " + e.name : e.name)); return out;
		};
		return { many: dir || pack, files: (async () => { const out = []; for (const i of l) if (i.e && i.e.isDirectory) out.push(...await walk(i.e, "")); else if (i.f) out.push({ file: i.f, folder: "" }); return out; })() };
	}
	/* from a file chooser: a chosen folder gives its files their path */
	const listed = files => [...files].map(f => ({ file: f, folder: (f.webkitRelativePath || "").split("/").slice(0, -1).join(" / ") }));
	const FORMAT = "mdmm-sound-library", stem = n => n.split("/").pop().replace(/\.[a-z0-9]+$/i, "") || "Sound";
	/* reads files, folders and saved libraries: {sounds, added, bad: [names]}. progress(n, all) after each */
	async function read(l, progress = () => { }) {
		const todo = [], sounds = [], bad = []; let added = 0, n = 0;
		for (const { file, folder } of l) {
			if (AUDIO.test(file.name)) { todo.push({ name: stem(file.name), folder: folder || "Added files", src: "file", bytes: async () => new Uint8Array(await file.arrayBuffer()) }); continue; }
			if (!ZIP.test(file.name)) { if (!/^\./.test(file.name) && !folder) bad.push(file.name); continue; }
			try {
				const z = (await unzip(file)).filter(e => !/(^|\/)(\.|__MACOSX)/.test(e.name)), i = z.find(e => e.name === "library.json"), d = i ? JSON.parse(new TextDecoder().decode(await i.bytes())) : null, of = new Map(d && d.format === FORMAT ? d.sounds.map(s => [s.file, s]) : []);
				for (const e of z) if (AUDIO.test(e.name)) { const s = of.get(e.name); todo.push({ name: stem(e.name), src: "file", folder: e.name.split("/").slice(0, -1).join(" / ") || stem(file.name), ...(s && { name: String(s.name), kind: KINDS.some(k => k[0] === s.kind) ? s.kind : "perc", src: s.src === "rec" ? "rec" : "file", folder: String(s.folder), fav: !!s.fav, date: +s.date || Date.now(), ends: [+s.from, +s.to] }), bytes: e.bytes }); }
				if (d && d.format === FORMAT) for (const m of d.marks || []) { const s = byId.get(m.id); if (s && s.src === "built") { s.fav = !!m.fav; if (KINDS.some(k => k[0] === m.kind)) s.kind = m.kind; if (m.from >= 0 && m.to <= s.len && m.to > m.from) { s.from = m.from; s.to = m.to; } set(s); } }
			} catch (e) { bad.push(file.name); console.warn("[desk]", file.name, e); }
		}
		for (const { bytes, ends, ...o } of todo) {
			try { const x = await decode(await bytes()); if (!x.length) throw new Error("empty"); if (ends && ends[0] >= 0 && ends[1] <= x.length && ends[1] > ends[0]) { o.from = ends[0]; o.to = ends[1]; } if (x.length > MOST) o.cut = true; const r = await add(o, x); sounds.push(r.s); if (!r.old) added++; } catch (e) { bad.push(o.name); console.warn("[desk]", o.name, e); }
			progress(++n, todo.length);
		}
		if (added) api.on(); return { sounds, added, bad };
	}
	function wav16(b) { const o = new Uint8Array(44 + b.length * 2), v = new DataView(o.buffer); [0x46464952, 36 + b.length * 2, 0x45564157, 0x20746d66, 16, 0x10001, RATE, RATE * 2, 0x100002, 0x61746164, b.length * 2].forEach((x, i) => v.setUint32(i * 4, x, true)); for (let i = 0; i < b.length; i++) v.setInt16(44 + i * 2, b[i], true); return o; }
	/* the person's own sounds as WAV files in their folders, and a list: it opens without mdmm too */
	async function save() {
		const own = all().filter(s => s.src !== "built"), used = new Set(), clean = t => String(t).replace(/[\\:*?"<>|\u0000-\u001f]+/g, "-").replace(/^\.+/, "").trim() || "Sounds", list = [];
		async function* files() {
			for (const s of own) {
				const dir = s.src === "rec" ? "Recorded" : s.folder.split(" / ").map(x => clean(x.replace(/\//g, "-"))).join("/"), base = dir + "/" + clean(s.name.replace(/\//g, "-")); let f = base + ".wav"; for (let n = 2; used.has(f.toLowerCase()); n++) f = `${base} (${n}).wav`; used.add(f.toLowerCase());
				const x = await pcm(s); list.push({ file: f, name: s.name, kind: s.kind, src: s.src, folder: s.folder, fav: s.fav, from: s.from, to: s.to, date: s.date }); yield [f, wav16(to16(x))];
			}
			yield ["library.json", new TextEncoder().encode(JSON.stringify({ format: FORMAT, version: 1, sounds: list, marks: [...marks].map(([id, m]) => ({ id, ...m })) }, null, 1))];
		}
		return zip(files());
	}

	/* ===== what is there ===== */
	const SRC = { file: 0, rec: 1, built: 2 }, nat = typeof Intl !== "undefined" ? new Intl.Collator("en", { numeric: true }) : { compare: (a, b) => a < b ? -1 : a > b };
	/* the order of the list: own files by folder, recordings with the newest first, the machine's own, the starter sounds */
	const all = () => lines || (lines = [...byId.values()].sort((a, b) => SRC[a.src] - SRC[b.src] || (a.src === "file" ? nat.compare(a.folder, b.folder) || nat.compare(a.name, b.name) : a.src === "rec" ? b.date - a.date || (a.id < b.id ? 1 : -1) : a.order - b.order)));
	const fold = s => String(s).toLowerCase().replace(/[\s-]+/g, "");
	function search({ from = "all", kind = "", words = "" }) { const w = words.split(/\s+/).map(fold).filter(Boolean); return all().filter(s => (from === "all" || (from === "fav" ? s.fav : s.src === from)) && (!kind || s.kind === kind) && (!w.length || (s.find = s.find || fold([s.name, s.kind, ALSO[s.kind] || "", (KINDS.find(k => k[0] === s.kind) || [])[1], s.folder].join(" ")), w.every(x => s.find.includes(x))))); }
	return Object.defineProperties(api, Object.getOwnPropertyDescriptors({
		KINDS, MOST, AUDIO, open, starter, here, pcm, pack, add, set, remove, collect, listed, read, save, all, search, get: id => byId.get(id) || null, code: s => s.code || four(s.name, s.kind),
		four, kindOf, wave, heights, aiff, riff, zip, unzip, decode, get kept() { return !!db; }
	}));
})();
if (typeof module !== "undefined") module.exports = { SoundLibrary };
