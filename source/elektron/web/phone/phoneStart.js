"use strict";
/* The phone version: the start, after every other file. */
(() => {
	Choices.load(); Look.load();
	const wish = /#mm/i.test(location.hash) ? 1 : /#md/i.test(location.hash) ? 0 : -1; if (wish >= 0) U.mach = wish;
	const on = {
		tick: onStep, levels: (m, l) => Meters.hear(m, l), solo: (m, x) => Mutes.take(m, x), say: (t, m) => { if (!m || m === mc()) say(Words.short(String(t)).toUpperCase()); },
		ask: (m, q) => { if (m !== mc() && U.sheet === "ask") return; askFirst(m, q); },
		fail: t => { const b = $("#boot"); b.classList.remove("gone"); b.innerHTML = `<p></p><button type="button">Load again</button>`; b.querySelector("p").textContent = t; b.onclick = () => location.reload(); },
		count: (m, was, is, key) => Order.count(machines.indexOf(m), was, is, key), change: () => { Sync.changed(); paint(); }
	};
	NAMES.forEach((n, i) => { const m = new Machine(i === 1, n, on); machines.push(m); models.push(new Model(m)); m.quiet = U.quiet[i]; });
	pointers();
	addEventListener("resize", () => { Screen.fit(); Pages.size = {}; paint(); }); Screen.fit(); new ResizeObserver(() => Lcd.fit()).observe($("#lcd"));
	/* an app: iPhones give a page the whole screen only from the home screen, where it also has its own store */
	const alone = navigator.standalone || matchMedia("(display-mode: standalone)").matches, own = window.top === window;
	if (own && !alone && /iPhone/.test(navigator.userAgent)) $("#boot p").innerHTML = "For full screen: Share, then Add to Home Screen.<br>Work made here stays here, so add it first.";
	if (own && document.querySelector("meta[name=mdmm-offline]") && navigator.serviceWorker) navigator.serviceWorker.register("phone-sw.js").catch(() => {});	/* starts without a network: a site that serves this file puts that tag in the page */
	const boot = $("#boot"), pre = boot.querySelector("pre"), t0 = performance.now();
	/* the start-up picture of the editors. Upright, the four words stand under each other at twice the size: [row, from, to] in the picture */
	const words = [[21, 6, 78], [21, 85, 153], [32, 14, 68], [32, 75, 146]];
	const tall = rows => innerWidth > innerHeight ? rows : rows.slice(3, 18).map(r => r.slice(40, 120)).concat(words.flatMap(([y, a, b]) => rows.slice(y, y + 11).map(r => { const w = r.slice(a, b), l = (80 - w.length) >> 1; return " ".repeat(l) + w.padEnd(80 - l); })));
	const fit = () => { pre.style.transform = "none"; const k = Math.min(2, innerWidth * .94 / Math.max(1, pre.scrollWidth), innerHeight * .6 / Math.max(1, pre.scrollHeight)); pre.style.transform = `scale(${k})`; pre.style.margin = `${-pre.offsetHeight * (1 - k) / 2}px ${-pre.scrollWidth * (1 - k) / 2}px`; };
	const draw = () => { if (boot.classList.contains("gone")) return; pre.textContent = tall(BootArt.frame(calm() ? BootArt.END : performance.now() - t0)).join("\n"); setTimeout(draw, 60); };
	draw(); fit(); addEventListener("resize", fit);
	mc().load().then(() => paint()).catch(e => on.fail(String(e && e.message || e)));
	const start = async () => {
		if (boot.onclick || start.done) return;
		start.done = true;
		Sound.open();
		if (own && !alone && /Android/.test(navigator.userAgent)) document.documentElement.requestFullscreen?.({ navigationUI: "hide" }).catch(() => {});
		boot.querySelector("b").textContent = "STARTING";
		const mc0 = U.mach;
		try {
			await mc().sound();
			boot.classList.add("gone"); setTimeout(() => boot.remove(), 500);
			paint();
			setTimeout(() => machines[1 - mc0].sound().then(() => { Sync.even(); paint(); }).catch(e => console.error("[phone]", e)), 100);	/* the other machine: ready before it is asked for */
		} catch (e) { on.fail(String(e && e.message || e)); }
	};
	boot.addEventListener("click", start); boot.addEventListener("keydown", start);
	document.addEventListener("visibilitychange", () => { Meters.want(); if (document.hidden) { quiet(); for (const m of machines) if (m.journalTimer) m.writeJournal(); for (const m of machines) if (m.node && m.kept.on) m.ask(); } else Sound.wake(); });
	window.mdmmPhone = { U, machines, models, get audio() { return Sound.state; }, get inPage() { return Sound.inPage; } };
	paint();
})();
