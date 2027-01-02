"use strict";
/* The phone version: the start, after every other file. */
/* on the home screen the page is an app: the whole screen, and a start without Safari's bars. An iPhone lets no page ask for it, so
   the steps are told; Chrome may give the question itself (beforeinstallprompt) */
const Home = {
	ask: null, own: window.top === window, alone: !!navigator.standalone || matchMedia("(display-mode: standalone)").matches,
	ios: /iPhone|iPad|iPod/.test(navigator.userAgent) || /Macintosh/.test(navigator.userAgent) && navigator.maxTouchPoints > 1,
	get can() { return this.own && !this.alone; },
	html() {
		const share = `<svg viewBox="0 0 24 24" width="20" height="20" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true" style="display:inline;vertical-align:-4px"><path d="M12 15V3M8 7l4-4 4 4M7 10H5v11h14V10h-2"/></svg>`;
		const l = this.ios ? [`Tap Share ${share} in the browser's bar. If it is not there, tap the three dots first.`, "Scroll down and tap Add to Home Screen.", "Leave Open as Web App on and tap Add."] : ["Tap the three dots of the browser.", "Tap Add to Home screen, or Install app.", "Tap Add or Install."];
		return (this.ask ? btn("homeAsk", "", ico(K.plus, 18) + "Add it now", "op on") : `<ol class="how">${l.map(x => `<li>${x}</li>`).join("")}</ol>`) + (this.ios ? `<p>The app on the Home Screen keeps its own work. To take yours along, save the project in Files here and open it there.</p>${btn("sheet", "files", ico(K.save, 18) + "Files", "op")}` : "");
	}
};
addEventListener("beforeinstallprompt", e => { e.preventDefault(); Home.ask = e; });
addEventListener("appinstalled", () => { Home.ask = null; Home.alone = true; paint(); });
Tools.sheets.home = () => ["Add to Home Screen", Home.html()];
Acts.homeAsk = () => { const e = Home.ask; Home.ask = null; U.sheet = ""; paint(); if (e) e.prompt(); };
(() => {
	Choices.load(); Look.load();
	const wish = /#mm/i.test(location.hash) ? 1 : /#md/i.test(location.hash) ? 0 : -1; if (wish >= 0) U.mach = wish;
	const on = {
		tick: onStep, levels: (m, l) => Meters.hear(m, l), solo: (m, x) => Mutes.take(m, x), say: (t, m) => { if (!m || m === mc()) say(Words.short(String(t)).toUpperCase()); },
		ask: (m, q) => { if (m !== mc() && U.sheet === "ask") return; askFirst(m, q); },
		fail: t => { const b = $("#boot"); b.classList.remove("gone"); b.innerHTML = `<p></p><button type="button">Load again</button>`; b.querySelector("p").textContent = t; b.onclick = () => location.reload(); },
		/* what page/mdmmKept.js found out about the store */
		unkept: (m, why) => {
			if (!why) { paint(); return; } if (U.sheet === "ask") { if (!U.ask.unkept) setTimeout(() => { if (m.box.why === why) on.unkept(m, why); }, 1000); paint(); return; }	/* after that question */
			if (why === "other") askFirst(m, { unkept: true, title: "Open in another tab", message: "Your work is open in another tab too, and that one keeps it. What you change here is <b>not kept</b>.", alternatives: [{ label: "Load the newest work" }], confirm: "Keep this tab's work", run: async v => { if (v >= 0) { location.reload(); return; } for (const q of machines) if (q.box) await q.takeOver(); say("KEPT: THIS TAB"); } });
			else askFirst(m, { unkept: true, title: "Your work is not kept", message: "This browser's storage is full, or it is not allowed for this page. Save your work in a file before you leave.", alternatives: [], confirm: "Save a file", run: async () => { await Project.save(); } });
		},
		count: (m, was, is, key) => Order.count(machines.indexOf(m), was, is, key), change: () => { Sync.changed(); paint(); }
	};
	NAMES.forEach((n, i) => { const m = new Machine(i === 1, n, on); machines.push(m); models.push(new Model(m)); m.quiet = U.quiet[i]; });
	pointers();
	addEventListener("resize", () => { Screen.fit(); Pages.size = {}; paint(); }); Screen.fit(); new ResizeObserver(() => Lcd.fit()).observe($("#lcd"));
	/* an app: iPhones give a page the whole screen only from the home screen, where it also has its own store */
	const { alone, own } = Home;
	if (own && !alone && /iPhone/.test(navigator.userAgent)) $("#boot p").innerHTML = "For full screen: Share, then Add to Home Screen.<br>Work made here stays here, so add it first. The steps are under the three dots too.";
	if (own && document.querySelector("meta[name=mdmm-offline]") && navigator.serviceWorker) navigator.serviceWorker.register("phone-sw.js").catch(e => console.warn("[phone] starts only with a network:", String(e)));	/* starts without a network: a site that serves this file puts that tag in the page */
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
			const other = machines[1 - mc0].sound().catch(e => console.error("[phone]", e));
			await mc().sound(); await other;
			await Past.load();
			Sound.begin();
			boot.classList.add("gone"); setTimeout(() => boot.remove(), 500);
			paint();
			Sync.even();
		} catch (e) { on.fail(String(e && e.message || e)); }
	};
	boot.addEventListener("click", start); boot.addEventListener("keydown", start);
	document.addEventListener("visibilitychange", () => { Meters.want(); if (document.hidden) { quiet(); Past.write(); for (const m of machines) m.leave(); for (const m of machines) if (m.node && m.kept.on && !m.back && !m.returning) m.ask(); } else Sound.wake(); });
	addEventListener("pagehide", () => { for (const m of machines) m.leave(); });
	window.mdmmPhone = { U, machines, models, get audio() { return Sound.state; }, get inPage() { return Sound.inPage; } };
	paint();
})();
