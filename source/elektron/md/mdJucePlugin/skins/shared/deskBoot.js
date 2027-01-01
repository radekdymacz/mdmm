"use strict";
/* The start-up card (P7), one file for both editors and both mockups (skins/shared/). While
   the firmware starts, a modal card over the whole window (the modal layer's "boot" kind: nothing behind it
   takes a key or a click) shows the machine's own LCD, mirrored big and pixel for pixel, a progress bar and
   what to wait for; it fades out when the machine takes input. The same card is the first run: NO ROM and
   ROM ERROR show a clear "choose your ROM" button (the host's native file chooser) and the ROM folder. The page
   reads no ROM bytes: the host opens, checks and copies the file (Boot.host).
     Boot.update({state, machine, own})  state: "loading" | "booting" | "missing" | "unsupported" | "ready". own: true
                                         when the native engine starts: the card shows its own start-up animation (BootArt)
                                         and no text; undefined: the page does not know the engine yet (no text either,
                                         for a second and a half). The animation never holds a machine that is ready:
                                         the card goes at once, and a picture nothing can click plays it out
     Boot.gate({machine, note, start})   the browser version: sound needs a click or a key first, so the native engine's
                                         screen says CLICK OR PRESS ANY KEY. The first one calls start() inside its own
                                         event; a promise it gives back is waited for (STARTING), and when that fails the
                                         line is there again. note: one line under the screen
     Boot.lcd(bytes)                     the firmware's 128 x 64 screen (1024 bytes, rows of 16, MSB first)
     Boot.rom({ok, text})                the host's verdict on a chosen file
     Boot.showInstalled({machine, os, name, size, inFolder})   the same card while a firmware runs (LOAD ROM):
                                         the current image, a button to choose another, Remove, Show the ROM folder, Close
     Boot.midi({state, machine, text})   HW MIDI with no machine answering: state "connecting" | "lost" | null. Not
                                         modal: a card over the dimmed workspace (body.deskmidi) says what is wrong and
                                         what to do, with AUDIO / MIDI… (openAudio, deskAudio.js) and Use the emulator
                                         (the engine menu's "emu" entry, as if chosen there; without a ROM the native engine's, "own");
                                         the header stays live.
                                         AUDIO / MIDI… shows exactly when the engine menu offers its AUDIO entry (not in
                                         a DAW); a page that changes that entry calls Boot.midiRefresh()
     Boot.audio({plugin, seconds, blocks, realtime})   B-035: how the host runs the audio (the plug-in's "audioRun"
                                         message): while the machine starts, the card says when a plug-in gets no
                                         audio at all, or when the machine runs slower than real time
     Boot.host = {chooseRom(), revealRom(), recheck(), removeRom(info), say(text)}   the app's host calls
   A file dragged onto the page is not opened by the web view (that would replace the page): the card says to click
   the button instead. */

/* The native engine's start-up picture: "Future Native Audio Engine" in ASCII, 160 x 48 characters. A field of
   characters settles into a wave of light and shade; the name stands under it, big letters built from the same small
   characters, and each one rolls until it stops. Pure: the picture at t ms as 48 strings of 160 characters.
   From END on only the wave moves. */
const BootArt = (() => {
	const END = 1600, COLS = 160, ROWS = 48, TOP = 20;	// the wave's rows; the words begin under them
	const RAMP = " .:-=+*#%@", EDGE = " .+#@@";
	/* a letter's strokes on a 6 x 8 field, as lines through points */
	const arc = (cx, cy, rx, ry, a, b) => Array.from({ length: 9 }, (_, i) => { const w = (a + (b - a) * i / 8) * Math.PI / 180; return [cx + rx * Math.cos(w), cy + ry * Math.sin(w)]; });
	const G = {
		A: [[[0, 8], [3, 0], [6, 8]], [[1.2, 5.4], [4.8, 5.4]]], D: [[[0, 0], [0, 8]], [[0, 0], [2.6, 0], ...arc(2.6, 4, 3.4, 4, -90, 90), [0, 8]]],
		E: [[[6, 0], [0, 0], [0, 8], [6, 8]], [[0, 4], [4.8, 4]]], F: [[[6, 0], [0, 0], [0, 8]], [[0, 4], [4.8, 4]]],
		G: [[...arc(3, 4, 3, 4, -40, -360), [3.4, 4]].slice(0, 9).concat([[6, 4.4], [3.4, 4.4]])], I: [[[0, 0], [0, 8]]], N: [[[0, 8], [0, 0], [6, 8], [6, 0]]],
		O: [arc(3, 4, 3, 4, 0, 180).concat(arc(3, 4, 3, 4, 180, 360))], R: [[[0, 8], [0, 0], [3.4, 0], ...arc(3.4, 2.2, 2.4, 2.2, -90, 90), [0, 4.4]], [[3, 4.4], [6, 8]]],
		T: [[[0, 0], [6, 0]], [[3, 0], [3, 8]]], U: [[[0, 0], [0, 5], ...arc(3, 5, 3, 3, 180, 0), [6, 0]]], V: [[[0, 0], [3, 8], [6, 0]]]
	};
	const ROLL = "ENTDARUGOF", WORDS = ["FUTURE NATIVE", "AUDIO ENGINE"];
	const LW = 10, LH = 10, GAP = 2, wide = c => c === " " ? 5 : c === "I" ? 4 : c === "N" ? 12 : LW;
	const noise = n => { const x = Math.sin(n * 127.1 + 11.7) * 43758.5453; return x - Math.floor(x); };
	const far = (px, py, [ax, ay], [bx, by]) => { const dx = bx - ax, dy = by - ay, l = dx * dx + dy * dy, k = l ? Math.max(0, Math.min(1, ((px - ax) * dx + (py - ay) * dy) / l)) : 0; return Math.hypot(px - ax - k * dx, py - ay - k * dy); };
	/* a letter as rows of characters, dense inside and thin at its edge; made once */
	const made = {};
	const letter = c => made[c] = made[c] || Array.from({ length: LH }, (_, j) => Array.from({ length: wide(c) }, (_, i) => {
		/* a character is 3 wide and 5 high: distances are measured in these */
		const s = 3, X = 6 / (Math.max(LW, wide(c)) - 4), Y = 8 / (LH - 1.6), px = (i - 1.5) * s, py = (j - .3) * 5;
		const P = ([x, y]) => [x / X * s, y / Y * 5];
		let d = 99; for (const line of G[c]) for (let k = 1; k < line.length; k++) d = Math.min(d, far(px, py, P(line[k - 1]), P(line[k])));
		return EDGE[Math.round(Math.max(0, Math.min(1, (5.6 - d) / 1.9)) * (EDGE.length - 1))];
	}));
	function frame(t) {
		const out = Array.from({ length: ROWS }, () => new Array(COLS).fill(" "));
		const open = Math.max(0, 1 - t / 800), s = t / 1000, rows = TOP + Math.round((ROWS - TOP) * open), mid = (rows - 1) / 2, amp = mid * .62;
		for (let x = 0; x < COLS; x++) {
			const u = x / COLS * 6.283, a = mid + amp * Math.sin(u * 1.5 - s * 2.6) * Math.cos(u * .5 + s * .8), b = mid + amp * .9 * Math.sin(u * 2.1 + 1.3 - s * 1.7), c = mid + amp * .7 * Math.sin(u * 3.3 + s * 2.2);
			for (let y = 0; y < rows; y++) {
				let v = .95 * Math.exp(-(((y - a) / 2.6) ** 2)) + .5 * Math.exp(-(((y - b) / 3.6) ** 2)) + .28 * Math.exp(-(((y - c) / 1.5) ** 2));
				v *= .78 + .22 * Math.sin(u * 9 + y * .7 - s * 4);
				if (open) v += open * .9 * (noise(x * 31 + y * 173 + Math.floor(t / 70) * 7) - .45);
				out[y][x] = RAMP[Math.max(0, Math.min(RAMP.length - 1, Math.floor(v * RAMP.length)))];
			}
		}
		let n = 0;
		WORDS.forEach((w, j) => {
			let x = (COLS - [...w].reduce((k, c) => k + wide(c) + GAP, -GAP)) >> 1; const y = TOP + 1 + j * (LH + 1);
			for (const c of w) {
				if (c !== " ") {
					const from = 260 + n * 22, stop = from + 380; n++;
					if (t >= from) letter(t < stop && c !== "I" ? ROLL[Math.floor(noise(n * 17 + Math.floor(t / 55)) * ROLL.length)] : c).forEach((row, a) => { for (let i = -1; i <= row.length; i++) out[y + a][x + i] = row[i] || " "; });
				}
				x += wide(c) + GAP;
			}
		});
		for (let y = TOP + 1 + 2 * (LH + 1); y < ROWS && !open; y++) out[y].fill(" ");
		return out.map(r => r.join(""));
	}
	return { END, COLS, ROWS, frame };
})();

const Boot = (() => {
	const ART_W = 640, ART_H = 340;	// the start-up picture on the page, in px
	const EXPECT = { Machinedrum: 14000, Monomachine: 11000 };	// ms from the first BOOTING OS to input (measured)
	const card = document.createElement("div");
	card.id = "bootcard"; card.className = "bootcard"; card.hidden = true;
	card.setAttribute("role", "dialog"); card.setAttribute("aria-modal", "true"); card.setAttribute("aria-labelledby", "boott");
	card.innerHTML = `<div class="bootbox" tabindex="-1">
 <div class="bootlcd"><canvas id="bootlcd" width="128" height="64" aria-label="The machine's own screen"></canvas></div>
 <h2 id="boott">Starting…</h2>
 <div class="bootbar" id="bootbar" role="progressbar" aria-valuemin="0" aria-valuemax="100"><i></i></div>
 <p class="bootline" id="bootline">Keys work when the start-up animation ends.</p>
 <p class="bootnote" id="bootnote" hidden></p>
 <div class="bootrom" id="bootrom" hidden>
  <p class="bootcur" id="bootcur" hidden></p>
  <p class="bootpick" id="bootpick" hidden></p>
  <button class="bootzone" data-bootrom="choose" aria-describedby="bootres"><b id="bootzone"></b><span>Click here to choose the file. The editor checks it and copies it into its ROM folder.</span></button>
  <p class="bootres" id="bootres" role="status"></p>
  <p class="bootpriv">The firmware stays on this computer: the editor checks it and copies it into its ROM folder, and sends it nowhere. <button class="linkkey" data-bootrom="folder">Show the ROM folder</button> <button class="linkkey" data-bootrom="recheck">Check again</button> <button class="linkkey" data-bootrom="remove" hidden>Remove the ROM</button> <button class="linkkey" data-bootrom="close" hidden>Close</button></p>
 </div>
</div>`;
	document.body.appendChild(card);
	const $b = id => card.querySelector("#" + id);
	let shown = null, t0 = 0, raf = 0, machine = "Machinedrum", lastBits = null, manage = null;
	/* the native engine: own (true, false, undefined: not known yet), when its picture began, the browser's gate */
	let own = false, art0 = 0, artAt = 0, gated = null, told = false, tail = null, tailT = 0, unknownT = 0;
	const calm = () => typeof matchMedia === "function" && matchMedia("(prefers-reduced-motion:reduce)").matches;
	const cssv = n => getComputedStyle(document.documentElement).getPropertyValue(n).trim();
	function paint(c, bits) {
		const g = c.getContext("2d");
		g.fillStyle = cssv("--lcd") || "#b8c4b0"; g.fillRect(0, 0, 128, 64);
		if (!bits) return;
		g.fillStyle = cssv("--ink") || "#1a2418";
		for (let y = 0; y < 64; y++) for (let x = 0; x < 128; x++) if (bits[y * 16 + (x >> 3)] & (0x80 >> (x & 7))) g.fillRect(x, y, 1, 1);
	}
	/* the native engine's picture on canvas c: characters in the page's mono font, as sharp as the screen can show them; line:
	   the words at the bottom, in the LCD's own letters. With reduced motion the picture it ends on */
	function paintArt(c, line = "") {
		const t = performance.now() - art0, w = c.clientWidth || 640, h = w * ART_H / ART_W, k = (typeof devicePixelRatio === "number" && devicePixelRatio) || 1, g = c.getContext("2d");
		const W = Math.round(w * k), H = Math.round(h * k), css = getComputedStyle(document.documentElement);
		if (c.width !== W || c.height !== H) { c.width = W; c.height = H; }
		g.fillStyle = css.getPropertyValue("--lcd").trim() || "#b8c4b0"; g.fillRect(0, 0, W, H);
		g.fillStyle = css.getPropertyValue("--ink").trim() || "#1a2418";
		const mono = css.getPropertyValue("--mono").trim() || "monospace";
		g.font = `700 100px ${mono}`;
		const px = W / BootArt.COLS / (g.measureText("M").width / 100), lh = H / BootArt.ROWS;
		g.font = `700 ${px}px ${mono}`; g.textBaseline = "middle"; g.textAlign = "left";
		BootArt.frame(calm() ? BootArt.END : t).forEach((r, y) => { if (r.trim()) g.fillText(r, 0, (y + .5) * lh); });
		if (line) { g.font = `${Math.round(14 * k * w / ART_W)}px ${css.getPropertyValue("--pix").trim() || mono}`; g.textAlign = "center"; g.fillText(line, W / 2, H * .945); }
	}
	const gateLine = () => !gated ? "" : gated.busy ? "STARTING" : calm() || (performance.now() - art0) % 1400 < 1000 ? "CLICK OR PRESS ANY KEY" : "";
	/* the firmware's screen is 128 x 64 pixels; the native engine's picture has its canvas at the screen's own resolution */
	function draw() {
		const c = $b("bootlcd");
		if (own) { paintArt(c, gateLine()); return; }
		if (c.width !== 128 || c.height !== 64) { c.width = 128; c.height = 64; }
		paint(c, own === false ? lastBits : null);
	}
	const starting = () => shown === "booting" || shown === "loading";
	function tick() {
		raf = 0;
		const now = performance.now();
		if (tail || (own && !card.hidden && (starting() || gated))) {
			if (now - artAt >= (now - art0 < BootArt.END ? 40 : 66)) { artAt = now; if (tail) paintArt(tail.querySelector("canvas")); else draw(); }	/* 25 pictures a second, 15 when only the wave moves */
		}
		else if (shown !== "booting") return;
		if (shown === "booting" && own === false) {
			const f = Math.min(.95, (now - t0) / (EXPECT[machine] || 14000));
			$b("bootbar").querySelector("i").style.width = (f * 100).toFixed(1) + "%";
			$b("bootbar").setAttribute("aria-valuenow", Math.round(f * 100));
		}
		run();
	}
	/* no word about the engine for a while: the card says what it is doing */
	function unknown() { clearTimeout(unknownT); if (own === undefined && starting()) unknownT = setTimeout(() => { if (own !== undefined || !starting()) return; own = false; dress(); }, 1500); }
	function run() { if (!raf) raf = requestAnimationFrame(tick); }
	/* the card's dress: with the native engine (or no engine known yet) the screen alone, no title and no bar */
	function dress() {
		card.classList.toggle("own", own !== false && (starting() || !!gated));
		$b("bootlcd").setAttribute("aria-label", own ? "Future Native Audio Engine" + (gated && !gated.busy ? ". Click or press any key" : "") : "The machine's own screen");
		$b("bootnote").textContent = gated ? gated.note || "" : ""; $b("bootnote").hidden = !(gated && gated.note);
		bootLine();
	}
	/* the machine is ready before the picture has ended: the card (and the modal layer) goes now, a copy that takes no click
	   and no key plays the rest over the editor; the first press or key ends it */
	function endTail() { if (!tail) return; clearTimeout(tailT); const e = tail; tail = null; e.classList.add("out"); setTimeout(() => e.remove(), 380); }
	function playOut() {
		const left = BootArt.END - (performance.now() - art0);
		if (calm() || left < 120) return false;
		tail = card.cloneNode(true); tail.id = ""; tail.className = "bootcard own boottail"; tail.setAttribute("aria-hidden", "true"); tail.removeAttribute("role"); tail.removeAttribute("aria-modal");
		for (const e of tail.querySelectorAll("[id]")) e.removeAttribute("id");
		document.body.appendChild(tail); paintArt(tail.querySelector("canvas"));
		tailT = setTimeout(endTail, left); run();
		return true;
	}
	for (const type of ["pointerdown", "keydown"]) addEventListener(type, endTail, true);
	/* the browser version's first click or key (Boot.gate): nothing behind the card gets it */
	const PASSIVE = ["Escape", "Shift", "Control", "Alt", "Meta", "CapsLock", "Fn"];	/* no browser gives sound for these */
	function open(e) {
		if (!gated) return;
		if (e.type === "keydown" && (e.metaKey || e.ctrlKey || e.altKey || PASSIVE.includes(e.key))) return;
		e.preventDefault(); e.stopImmediatePropagation();
		if (gated.busy || e.repeat) return;
		const g = gated; g.busy = true; dress(); draw();
		let p; try { p = Promise.resolve(g.start()); } catch (x) { p = Promise.reject(x); }
		p.then(() => { gated = null; const st = g.state; shown = shown || "booting"; update({ state: st, own: true }); }, x => { g.busy = false; dress(); draw(); if (typeof console !== "undefined") console.error("[boot]", x); });
	}
	for (const type of ["click", "keydown"]) addEventListener(type, open, true);
	for (const type of ["pointerdown", "mousedown"]) addEventListener(type, e => { if (gated && e.button === 0) e.stopImmediatePropagation(); }, true);
	function gate(o) {
		machine = o.machine || machine; endTail(); leaveManage();
		gated = { note: o.note, start: o.start, busy: false, state: told ? shown || "ready" : "booting" };
		if (!own || !starting()) art0 = performance.now();
		own = true; shown = "booting";
		card.classList.remove("out", "rom", "ind"); $b("bootrom").hidden = true;
		$b("boott").textContent = `${machine} Editor`;
		dress(); card.hidden = false; draw(); run();
	}
	/* B-035: what the start-up card says about the audio, or "" (pure: the "audioRun" message) */
	function audioWord(a) {
		if (!a) return "";
		if (a.plugin && !a.blocks && a.seconds >= 5) return "The host is not running audio for this plug-in: check the audio engine/device is on and the track or plug-in is not deactivated.";
		if (a.realtime != null && a.realtime > 0 && a.realtime < 0.95) return `The machine runs at ${a.realtime.toFixed(1)}× real time: try a larger buffer.`;
		return "";
	}
	let audioRun = null;
	const BOOTLINE = "Keys work when the start-up animation ends.";
	/* the line under the bar while the machine starts: the audio's word when there is one */
	function bootLine() {
		if (!starting()) return;
		const w = audioWord(audioRun), el = $b("bootline");
		el.textContent = w || BOOTLINE; el.classList.toggle("warn", !!w); el.hidden = own !== false && !w;
	}
	function audio(a) { audioRun = a; bootLine(); }
	function romName(m) { return m === "Monomachine" ? "Monomachine SFX-60 OS 1.32B" : "Machinedrum OS 1.63"; }
	/* the machines whose newer OS is added from its update file, on top of the user's own image (mdRomInstall.h) */
	const UPDATES = { Machinedrum: "an OS X.14 update (.syx)", Monomachine: "em's firmware patch (.zip)" };
	const esc = t => String(t).replace(/[&<>"]/g, c => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" })[c]);
	const links = (m) => {	// which of the card's links show: the first-run ones, or the installed firmware's
		card.querySelector('[data-bootrom="recheck"]').hidden = m;
		card.querySelector('[data-bootrom="remove"]').hidden = !m;
		card.querySelector('[data-bootrom="close"]').hidden = !m;
	};
	function leaveManage() { if (!manage) return; manage = null; card.classList.remove("manage"); $b("bootcur").hidden = true; $b("bootpick").hidden = true; links(false); }
	/* LOAD ROM with a firmware running: the same card, the current image on one line */
	function showInstalled(o) {
		machine = o.machine || machine; manage = o; shown = "manage";
		card.classList.remove("out", "ind"); card.classList.add("rom", "manage");
		$b("boott").textContent = `${machine} firmware`;
		$b("bootline").hidden = true; $b("bootrom").hidden = false;
		$b("bootzone").textContent = `Choose another ${romName(machine)} ROM (.bin or .zip)${UPDATES[machine] ? ` or ${UPDATES[machine]}` : ""} to add it`;
		const cur = $b("bootcur");
		cur.innerHTML = `<b>${esc(o.os)}</b><span class="bootfile" title="${esc(o.name)}${o.inFolder ? "" : " (outside the editor's ROM folder)"}">${esc(o.name)}</span><i>${(o.size / 1048576).toFixed(1)} MiB</i>`;
		cur.hidden = false;
		/* several images in the ROM folder: this instance runs the one chosen here (kept with the project) */
		const pick = $b("bootpick"), idle = o.running === false, others = (o.roms || []).filter(n => idle || n !== o.name);
		pick.innerHTML = others.length ? `<span>${idle ? "Not running: the native engine plays. In the ROM folder:" : "Also in the ROM folder:"}</span> ` + others.map(n => `<button class="linkkey" data-bootuse="${esc(n)}" title="Run ${esc(n)} in this instance">Use ${esc(n)}</button>`).join(" ") : "";
		pick.hidden = !others.length;
		$b("bootres").textContent = ""; $b("bootres").className = "bootres";
		links(true);
		card.hidden = false;
	}
	function update(o) {
		machine = o.machine || machine;
		const st = o.state === "animating" ? "booting" : o.state;
		told = true;
		if (gated) { gated.state = st || "ready"; return; }	/* the first click or key comes first */
		if (manage) { if (st === "ready" || !st) return; leaveManage(); shown = null; }
		if (st === "ready" || !st) {
			/* the app says which engine plays with the word that it is ready: the picture starts here, and plays over the editor */
			if (o.own === true && !own && !card.hidden && starting()) { own = true; art0 = performance.now(); }
			if (shown && !card.hidden && own && starting() && playOut()) card.hidden = true;
			else if (shown && !card.hidden) { card.classList.add("out"); setTimeout(() => { if (shown === null) { card.hidden = true; card.classList.remove("out"); } }, 380); }
			shown = null; return;
		}
		card.classList.remove("out"); endTail();
		const was = own && starting();
		own = "own" in o ? o.own : false;
		if (st !== shown) {
			if (st === "booting" || st === "loading") t0 = performance.now();
			shown = st;
		}
		if (own === undefined && t0 && performance.now() - t0 > 1500) own = false;
		if (own && !was) art0 = performance.now();
		const rom = st === "missing" || st === "unsupported";
		card.classList.toggle("rom", rom);
		card.classList.toggle("ind", st === "loading");
		$b("boott").textContent = rom ? (st === "missing" ? `${machine} firmware needed` : `This is not the ${machine}'s firmware`) : st === "loading" ? `Preparing the ${machine}…` : `Starting the ${machine}…`;
		$b("bootline").textContent = st === "unsupported" ? "The ROM in the ROM folder is another OS or a damaged dump." : rom ? "" : BOOTLINE;
		$b("bootline").classList.remove("warn");
		$b("bootline").hidden = st === "missing";
		dress();
		$b("bootrom").hidden = !rom;
		if (rom) $b("bootzone").textContent = `Choose your ${romName(machine)} ROM (.bin or .zip, 8 MB)`;
		card.hidden = false;
		draw();
		if (st === "booting" || (own && st === "loading")) run();
		unknown();
	}
	function lcd(bits) { lastBits = bits; if (!card.hidden) draw(); }
	function rom(r) {
		if (manage && r.ok) { leaveManage(); shown = null; card.hidden = true; return; }	// the machine starts again on the new image
		const el = $b("bootres");
		el.textContent = r.text || ""; el.className = "bootres " + (r.ok ? "ok" : "bad");
		if (r.ok) { $b("boott").textContent = `Starting the ${machine}…`; t0 = performance.now(); }
	}
	card.addEventListener("click", e => {
		const u = e.target.closest("[data-bootuse]");
		if (u && Boot.host && Boot.host.useRom) { Boot.host.useRom(u.dataset.bootuse); return; }
		const k = e.target.closest("[data-bootrom]"); if (!k || !Boot.host) return;
		const a = k.dataset.bootrom;
		if (a === "choose") Boot.host.chooseRom(); else if (a === "recheck") Boot.host.recheck(); else if (a === "folder") Boot.host.revealRom();
		else if (a === "remove" && manage && Boot.host.removeRom) Boot.host.removeRom(manage);
		else if (a === "close") { leaveManage(); shown = null; card.hidden = true; }
	});
	/* a dragged file: the web view must not open it (it would replace the page), and the card points at the button */
	const files = e => e.dataTransfer && Array.prototype.indexOf.call(e.dataTransfer.types || [], "Files") >= 0;
	document.addEventListener("dragover", e => { if (files(e)) { e.preventDefault(); e.dataTransfer.dropEffect = "none"; } }, true);
	document.addEventListener("drop", e => {
		if (!files(e)) return;
		e.preventDefault();
		if (window.MDMM_WEB) return;	/* the browser version takes files (mdmmWeb.js) */
		const f = e.dataTransfer.files && e.dataTransfer.files[0], open = !card.hidden && !$b("bootrom").hidden;
		const text = f && /\.syx$/i.test(f.name || "") ? "Use Import SysEx… in the menu to open a .syx." : open ? "Click here to choose the ROM." : /\.(bin|rom)$/i.test(f && f.name || "") ? "Use LOAD ROM in the engine menu to choose a ROM." : /\.(machinedrum|monomachine|mdmmweb)$/i.test(f && f.name || "") ? "Use File, Open to open a project." : "The editor takes no dropped files here.";
		if (!open) { if (Boot.host && Boot.host.say) Boot.host.say(text); } else rom({ ok: false, text });
	}, true);
	/* HW MIDI with no machine answering (yet): not the start-up card (the header, its engine menu and AUDIO / MIDI stay
	   live) but a card over the dimmed workspace that says what is wrong and what to do */
	const wait = document.createElement("div");
	wait.id = "bootmidi"; wait.className = "bootmidi"; wait.hidden = true; wait.setAttribute("role", "status");
	wait.innerHTML = `<div class="bmhead"><i class="bmled" aria-hidden="true"></i><h2 id="bmt"></h2></div>
 <p class="bmtext" id="bmtext"></p>
 <p class="bmhint" id="bmhint"></p>
 <div class="bmkeys"><button type="button" class="cream" data-bootmidi="audio">AUDIO / MIDI…</button><button type="button" data-bootmidi="emu">Use the emulator</button></div>`;
	document.body.appendChild(wait);
	const menuOption = v => { const o = document.querySelector(`#engsel option[value="${v}"]`); return o && !o.disabled && !o.hidden ? o : null; };
	let midiLast = null;
	function midi(o) {
		midiLast = o;
		const st = o && (o.state === "connecting" || o.state === "lost") ? o.state : null;
		document.body.classList.toggle("deskmidi", !!st);
		wait.hidden = !st;
		if (!st) return;
		const m = o.machine || machine;
		wait.classList.toggle("lost", st === "lost");
		wait.querySelector("#bmt").textContent = st === "lost" ? `No ${m} answers on MIDI` : `Connecting to the ${m}…`;
		wait.querySelector("#bmtext").textContent = o.text || (st === "lost" ? `The ${m} has not answered on the MIDI in and out.` : `Waiting for the ${m} to answer on the MIDI in and out.`);
		wait.querySelector("#bmhint").textContent = st === "lost"
			? `Choose its MIDI in and out in AUDIO / MIDI (in a DAW: route the track's MIDI to and from it). Editing waits until it answers.`
			: `Editing starts when it answers. Not connected yet? Choose its MIDI in and out in AUDIO / MIDI (in a DAW: route the track's MIDI to and from it).`;
		wait.querySelector('[data-bootmidi="audio"]').hidden = typeof openAudio !== "function" || !menuOption("audio");
		wait.querySelector('[data-bootmidi="emu"]').hidden = !menuOption("emu") && !menuOption("own");
		wait.querySelector('[data-bootmidi="emu"]').textContent = menuOption("emu") ? "Use the emulator" : "Use the native engine";
	}
	wait.addEventListener("click", e => {
		const k = e.target.closest("[data-bootmidi]"); if (!k) return;
		e.stopPropagation();
		if (k.dataset.bootmidi === "audio" && typeof openAudio === "function" && menuOption("audio")) openAudio();
		else if (k.dataset.bootmidi === "emu") {
			const sel = document.getElementById("engsel"); const v = menuOption("emu") ? "emu" : "own"; if (!sel || !menuOption(v)) return;
			sel.value = v; sel.dispatchEvent(new Event("change", { bubbles: true }));
		}
	});
	return { update, gate, lcd, rom, showInstalled, midi, midiRefresh: () => midi(midiLast), audio, audioWord, host: null, state: () => shown };
})();
