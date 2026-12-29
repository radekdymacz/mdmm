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

/* The native engine's start-up picture: "Future Native Audio Engine", 128 x 64, one bit a pixel (the bytes Boot.lcd
   takes). A field of characters settles into a wave, the letters roll until each one stops. Pure: the picture at t ms;
   line: the words at the bottom. From END on only the wave moves. */
const BootArt = (() => {
	const END = 1600, W = 128, H = 64;
	/* rows of a 5-high letter, top first; the width is the row's own */
	const G = Object.fromEntries(`A 010 101 111 101 101|C 011 100 100 100 011|D 110 101 101 101 110|E 111 100 110 100 111|F 111 100 110 100 100|G 011 100 101 101 011
I 1 1 1 1 1|K 101 101 110 101 101|L 100 100 100 100 111|N 1001 1101 1011 1001 1001|O 010 101 101 101 010|P 110 101 110 100 100|R 110 101 110 101 101
S 011 100 010 001 110|T 111 010 010 010 010|U 101 101 101 101 111|V 101 101 101 101 010|Y 101 101 010 010 010
. 000 000 000 000 010|: 000 010 000 010 000|- 000 000 111 000 000|+ 000 010 111 010 000|= 000 111 000 111 000|* 101 010 111 010 101|# 101 111 101 111 101`
		.split(/[|\n]/).map(s => { const [c, ...rows] = s.split(" "); return [c, rows]; }));
	const ROLL = "#*+=:ENTDARU", WORDS = ["FUTURE NATIVE", "AUDIO ENGINE"];
	const noise = n => { const x = Math.sin(n * 127.1 + 11.7) * 43758.5453; return x - Math.floor(x); };
	const widthOf = (s, k) => [...s].reduce((w, c) => w + (G[c] ? G[c][0].length + 1 : 3) * k, -k);
	function frame(t, line = "") {
		const bits = new Uint8Array(W * H / 8);
		const dot = (x, y) => { if (x >= 0 && x < W && y >= 0 && y < H) bits[y * 16 + (x >> 3)] |= 0x80 >> (x & 7); };
		const put = (c, x, y, k) => G[c].forEach((row, j) => [...row].forEach((b, i) => { if (b === "1") for (let a = 0; a < k * k; a++) dot(x + i * k + a % k, y + j * k + (a / k | 0)); }));
		/* the wave: 31 x 10 characters at first, then the four rows over the words */
		const open = Math.max(0, 1 - t / 700), rows = 4 + Math.round(6 * open), s = t / 1000;
		for (let y = 0; y < rows; y++) for (let x = 0; x < 31; x++) {
			const u = x / 31 * 6.283, at = (rows - 1) / 2 * (1 + .92 * Math.sin(u * 1.5 - s * 3.2) * Math.cos(u * .5 + s * .9));
			const d = Math.abs(y - at) + open * 1.6 * (noise(x * 31 + y * 7 + Math.floor(t / 70) * 3) - .5);
			const c = d < .4 ? "#" : d < .75 ? "*" : d < 1.1 ? "+" : d < 1.6 ? "-" : d < 2.2 ? "." : "";
			if (c) put(c, 2 + x * 4, 2 + y * 6, 1);
		}
		/* the words: a letter rolls from its start to its stop */
		let n = 0;
		WORDS.forEach((w, j) => {
			let x = (W - widthOf(w, 2)) >> 1;
			for (const c of w) {
				if (!G[c]) { x += 6; continue; }
				const from = 260 + n * 22, stop = from + 380, step = G[c][0].length * 2 + 2; n++;
				if (t >= from) {
					const roll = t < stop && c !== "I" ? ROLL[Math.floor(noise(n * 17 + Math.floor(t / 55)) * ROLL.length)] : c;
					for (let b = 0; b < 12; b++) for (let a = -1; a < step - 1; a++) { const px = x + a, py = 28 + j * 13 + b - 1; if (px >= 0) bits[py * 16 + (px >> 3)] &= ~(0x80 >> (px & 7)); }
					put(roll, x, 28 + j * 13, 2);
				}
				x += step;
			}
		});
		if (line) { let x = (W - widthOf(line, 1)) >> 1; for (const c of line) { if (G[c]) put(c, x, 57, 1); x += G[c] ? G[c][0].length + 1 : 3; } }
		return bits;
	}
	return { END, frame };
})();

const Boot = (() => {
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
	/* the native engine's picture now; with reduced motion the one it ends on */
	function artBits() {
		const t = performance.now() - art0, still = calm();
		const line = !gated ? "" : gated.busy ? "STARTING" : still || t % 1400 < 1000 ? "CLICK OR PRESS ANY KEY" : "";
		return BootArt.frame(still ? BootArt.END : t, line);
	}
	const draw = () => paint($b("bootlcd"), own ? artBits() : own === false ? lastBits : null);
	const starting = () => shown === "booting" || shown === "loading";
	function tick() {
		raf = 0;
		const now = performance.now();
		if (tail || (own && !card.hidden && (starting() || gated))) {
			if (now - artAt >= 40) { artAt = now; if (tail) paint(tail.querySelector("canvas"), BootArt.frame(now - art0)); else draw(); }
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
		document.body.appendChild(tail); paint(tail.querySelector("canvas"), artBits());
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
		const f = e.dataTransfer.files && e.dataTransfer.files[0], open = !card.hidden && !$b("bootrom").hidden;
		const text = f && /\.syx$/i.test(f.name || "") ? "Use Import SysEx… in the menu to open a .syx." : open ? "Click here to choose the ROM." : "Use LOAD ROM in the engine menu to choose a ROM.";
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
