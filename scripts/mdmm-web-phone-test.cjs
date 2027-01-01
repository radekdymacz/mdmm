// The phone version (source/elektron/web/phone) in a real browser with real touches: pads with several fingers, steps, drags,
// locks, recording, Keep, mix, song, the Monomachine's grid, notes, chords, joystick, both machines at once, a reload.
//   node scripts/mdmm-web-phone-test.cjs [folder with the pages] [folder for the screenshots]
// Needs what mdmm-web-page-test.cjs needs. About eight minutes; exits 1 on a failure.
const { chromium } = require(process.env.MDMM_PLAYWRIGHT || "playwright");
const path = require("path"),
  fs = require("fs"),
  ROOT = path.resolve(__dirname, "..");
const PAGES = path.resolve(
    process.argv[2] || path.join(ROOT, "temp/web-pages"),
  ),
  SHOTS =
    path.resolve(process.argv[3] || path.join(ROOT, "temp/web-shots")) + "/";
fs.mkdirSync(SHOTS, { recursive: true });
(async () => {
  const b = await chromium.launch({ args: ["--mute-audio", "--use-fake-ui-for-media-stream", "--use-fake-device-for-media-stream"] });
  let bad = 0;
  const ck = (n, ok, x = "") => {
    if (!ok) bad++;
    console.log((ok ? "ok   " : "FAIL ") + n, x);
  };
  const c = await b.newContext({
    viewport: { width: 390, height: 760 },
    hasTouch: true,
    isMobile: true,
  });
  const log = [];
  await c.addInitScript(() => {
    const k = AudioNode.prototype.connect;
    AudioNode.prototype.connect = function (d, ...a) {
      if (d === this.context.destination) {
        const an = this.context.createAnalyser();
        an.fftSize = 16384;
        k.call(this, an);
        (window.__ans = window.__ans || []).push(an);
      }
      return k.call(this, d, ...a);
    };
    window.__level = () =>
      Math.max(
        0,
        ...(window.__ans || []).map((a) => {
          const f = new Float32Array(16384);
          a.getFloatTimeDomainData(f);
          return Math.max(...f.map(Math.abs));
        }),
      );
    window.__seen = new Set();
  });
  const open = async (h) => {
    const p = await c.newPage();
    p.on("console", (m) => {
      if (m.type() !== "log")
        log.push(m.type() + ": " + m.text().slice(0, 300));
    });
    p.on("pageerror", (e) =>
      log.push("PAGEERROR " + String(e.stack).slice(0, 500)),
    );
    await p.goto(
      "file://" + encodeURI(path.join(PAGES, "Phone Editor.html")) + h,
    );
    await p.waitForTimeout(700);
    await p.touchscreen.tap(195, 380);
    await p.waitForFunction(() => !document.querySelector("#boot"), null, {
      timeout: 15000,
    });
    await p.waitForTimeout(1200);
    p.cdp = await c.newCDPSession(p);
    /* the page has one list of tracks: a machine is chosen with one of its tracks */
    await p.evaluate(() => {
      window.machTo = (i) => { Tracks.choose(+i, U.ms[+i].tr); paint(); };
      window.padsTo = () => { Acts.top("seq"); Acts.view("pads"); };
      window.stepsTo = () => { Acts.top("seq"); Acts.view("steps"); };
      window.rowsTo = () => { Acts.top("song"); Acts.songTab("rows"); };
    });
    return p;
  };
  /* a first visit that opens on the Monomachine: the tempo is the Machinedrum's there too */
  {
    const c2 = await b.newContext({
        viewport: { width: 390, height: 844 },
        hasTouch: true,
        isMobile: true,
      }),
      q = await c2.newPage();
    await q.goto(
      "file://" + encodeURI(path.join(PAGES, "Phone Editor.html")) + "#mm",
    );
    await q.waitForTimeout(700);
    await q.touchscreen.tap(195, 380);
    await q.waitForTimeout(9000);
    const t = await q.evaluate(() => [U.mach, ...models.map((m) => m.tempo)]);
    ck(
      "opened on the Monomachine: the content's tempo on both",
      t[0] === 1 && t[1] === t[2] && t[1] === 125,
      t.join(),
    );
    await c2.close();
  }
  let p = await open("#md");
  const T = (type, pts) =>
    p.cdp.send("Input.dispatchTouchEvent", {
      type,
      touchPoints: pts.map((q, i) => ({ x: q[0], y: q[1], id: q[2] ?? i })),
    });
  const w = (ms) => p.waitForTimeout(ms),
    ev = (f, a) => p.evaluate(f, a);
  const mid = async (s) => {
    const r = await p.locator(s).first().boundingBox({ timeout: 3000 });
    if (!r) throw new Error("not there: " + s);
    return [r.x + r.width / 2, r.y + r.height / 2, r];
  };
  const tap = async (s) => {
    await p.locator(s).first().scrollIntoViewIfNeeded({ timeout: 3000 }).catch(() => {});
    const [x, y] = await mid(s);
    await p.touchscreen.tap(x, y);
    await w(450);
  };
  /* a drag from the middle of something, dx and dy in all */
  const drag = async (s, dx, dy, n = 8, ms = 16) => {
    const [x, y] = Array.isArray(s) ? s : await mid(s);
    await T("touchStart", [[x, y]]);
    for (let i = 1; i <= n; i++) {
      await T("touchMove", [[x + (dx * i) / n, y + (dy * i) / n]]);
      await w(ms);
    }
    await T("touchEnd", []);
    await w(400);
  };
  const hold = async (s, ms = 600) => {
    const [x, y] = await mid(s);
    await T("touchStart", [[x, y]]);
    await w(ms);
    await T("touchEnd", []);
    await w(400);
  };
  try {
    ck(
      "it opens on the Sequencer, with four tabs and no switch",
      await ev(
        () =>
          U.top === "seq" &&
          document.querySelectorAll(".stp").length === 16 &&
          document.querySelectorAll("#tabs button").length === 4 &&
          !document.querySelector('[data-a="mach"],[data-a="sync"]'),
      ),
    );
    ck(
      "the tracks of both machines are one list: those that play, and Add",
      await ev(() => {
        const l = [...document.querySelectorAll(".trk [data-a=track]")].map((e) => e.dataset.v);
        return l.length < 32 && l.some((k) => k[0] === "0") && l.some((k) => k[0] === "1") && l.join() === Tracks.list.map((x) => x.join(".")).join() && Tracks.list.every(([i, t]) => models[i].marks(t).trig.size) && !!document.querySelector('.trk [data-v="add"]');
      }),
      await ev(() => Tracks.list.map((x) => x.join(".")).join()),
    );
    await tap('[data-a="view"][data-v="pads"]');
    let a = await mid('.pad[data-t="0"]'),
      k = await mid('.pad[data-t="5"]');
    await T("touchStart", [[a[0], a[1]]]);
    /* the first sound of all: a busy computer's audio thread can still be starting */
    for (let i = 0; i < 10 && (await ev(() => __level())) <= 0.01; i++) await w(100);
    ck(
      "a pad sounds",
      (await ev(() => __level())) > 0.01,
      await ev(() => __level()),
    );
    await T("touchStart", [
      [a[0], a[1]],
      [k[0], k[1]],
    ]);
    await w(80);
    ck(
      "two fingers, two pads lit",
      (await ev(() => document.querySelectorAll("#page .pad.down").length)) ===
        2,
      await ev(() => document.querySelectorAll("#page .pad.down").length),
    );
    await T("touchEnd", []);
    await w(200);
    ck(
      "pads let go",
      (await ev(() => document.querySelectorAll("#page .pad.down").length)) ===
        0,
    );
    ck("the pad chose its track", (await ev(() => S().tr)) === 5);
    /* a pattern comes when both machines are at an end: up to four bars */
    const pat = (n) =>
      p
        .waitForFunction((n) => D().pat === n, n, { timeout: 12000 })
        .catch(() => {});
    /* steps */
    await ev(() => {
      S().tr = 0;
      paint();
    });
    await tap('[data-a="view"][data-v="steps"]');
    const tr = () => ev(() => [...D().marks(S().tr).trig].join());
    const t0 = await tr();
    await tap('[data-g="step"][data-s="2"]');
    const t1 = await tr();
    ck("a tap puts a trig", t1 !== t0 && t1.split(",").includes("2"), t1);
    const s4 = await mid('[data-g="step"][data-s="5"]'),
      s7 = await mid('[data-g="step"][data-s="7"]');
    await T("touchStart", [[s4[0], s4[1]]]);
    for (let i = 1; i <= 8; i++) {
      await T("touchMove", [[s4[0] + ((s7[0] - s4[0]) * i) / 8, s4[1]]]);
      await w(16);
    }
    await T("touchEnd", []);
    await w(400);
    const t2 = await tr();
    ck(
      "a stroke draws trigs",
      ["5", "6", "7"].every((x) => t2.split(",").includes(x)),
      t2,
    );
    await tap('[data-a="undo"]');
    ck("undo takes the stroke back", (await tr()) === t1, await tr());
    /* sound: drag */
    await hold('[data-g="step"][data-s="4"]');
    ck(
      "a held step has its tools below, and stays as it was",
      (await ev(() => S().hold === 4 && !!document.querySelector('[data-a="openStep"]'))) && (await tr()) === t1,
    );
    await tap('[data-g="step"][data-s="8"]');
    await tap('[data-a="tool"][data-v="accent"]');
    ck(
      "a tap adds a step to it, and Accent goes to both",
      await ev(() => [4, 8].every((x) => D().marks(0).accent.has(x)) && S().also.join() === "8" && !document.querySelector('[data-a="openStep"]')),
      await ev(() => [...D().marks(0).accent].join()),
    );
    await tap('[data-a="undo"]');
    ck("one Undo takes both accents back", await ev(() => ![4, 8].some((x) => D().marks(0).accent.has(x))));
    await tap('[data-g="step"][data-s="8"]');
    await tap('[data-a="openStep"]');
    ck("Values opens the step in Sound", (await ev(() => U.top + S().at)) === "sound4" && (await tr()) === t1);
    await tap('[data-a="sec"]');
    const sl = await mid(".ln[data-v='k.0.1.4']"),
      lockOf = (t, k, i) => ev(([t, k, i]) => D().lockAt(t, k, i), [t, k, i]),
      b0 = await ev(() => D().val(0, 1));
    await T("touchStart", [[sl[0], sl[1]]]);
    for (let i = 1; i <= 8; i++) {
      await T("touchMove", [[sl[0], sl[1] - i * 5]]);
      await w(16);
    }
    await T("touchEnd", []);
    await w(300);
    ck(
      "a drag locks that step only",
      (await lockOf(0, 1, 4)) > b0 && (await ev(() => D().val(0, 1))) === b0,
      b0 + " > " + (await lockOf(0, 1, 4)),
    );
    await p.screenshot({ path: SHOTS + "phone-step-sound.png" });
    await tap('.stk [data-a="at"][data-v="4"]');
    ck("the same step again: the whole sound", (await ev(() => S().at)) === -1);
    const v = await mid('.ln[data-v="p.0.1"]'),
      v0 = await ev(() => D().val(0, 1));
    await T("touchStart", [[v[0], v[1]]]);
    for (let i = 1; i <= 10; i++) {
      await T("touchMove", [[v[0], v[1] + i * 8]]);
      await w(16);
    }
    const lcd = await ev(() => document.querySelector("#lcd").innerText);
    await T("touchEnd", []);
    await w(300);
    const v1 = await ev(() => D().val(0, 1));
    ck(
      "a drag turns the value down",
      v1 < v0 - 10,
      v0 + " > " + v1 + " LCD: " + lcd.replace(/\n/g, " "),
    );
    await tap('.ln[data-v="p.0.1"]');
    ck("a tap opens the exact value", (await ev(() => U.sheet)) === "value");
    await tap('[data-a="nudge"][data-v="10"]');
    ck("+10", (await ev(() => D().val(0, 1))) === Math.min(127, v1 + 10));
    await tap(".sheet .x");
    await w(350);
    const cu = await mid(".curve .pt");
    await T("touchStart", [[cu[0], cu[1]]]);
    const c0 = await ev(() => String(D().val(0, 1)));
    for (let i = 1; i <= 8; i++) {
      await T("touchMove", [[cu[0] + i * 8, cu[1] - i * 5]]);
      await w(16);
    }
    await T("touchEnd", []);
    await w(300);
    ck(
      "the curve's handle moves values",
      (await ev(() => String(D().val(0, 1)))) !== c0,
      JSON.stringify([
        cu,
        await ev(() => [
          U.sheet,
          document.querySelector("#lcd").innerText,
          Pages.curveNow,
        ]),
      ]),
    );
    /* locks */
    await tap('[data-a="top"][data-v="seq"]');
    ck("the held step is let go", await ev(() => S().hold < 0));
    {
    /* a swipe over the grid: another bar, and nothing else */
    await ev(async () => {
      await Acts.barAdd();
      await new Promise((r) => setTimeout(r, 400));
      Acts.bar(0);
    });
    await w(300);
    const swipe = async (s, dx, rest = 0) => {
        const a = await mid(s);
        await T("touchStart", [[a[0], a[1]]]);
        await w(rest);
        for (let i = 1; i <= 6; i++) {
          await T("touchMove", [[a[0] + (dx * i) / 6, a[1]]]);
          await w(12);
        }
        await T("touchEnd", []);
        await w(400);
      },
      now = () => ev(() => [[...D().marks(0).trig].join(), D().locks(0).size, Undos(0)].join("/")),
      was = await now(),
      bars = [];
    for (const [s, dx] of [[2, -120], [18, -120], [17, 120], [1, 120]]) {
      await swipe(`[data-g="step"][data-s="${s}"]`, dx);
      bars.push(await ev(() => S().bar));
    }
    ck("a swipe over the steps goes to the next bar and back, no further", bars.join() === "1,1,0,0", bars.join());
    await ev(() => Acts.view("locks"));
    await w(300);
    await swipe('.val[data-s="2"]', -120);
    ck("over the locks too", (await ev(() => S().bar)) === 1);
    ck("it changes no step, no lock and leaves no Undo step", (await now()) === was, was + " > " + (await now()));
    await ev(() => {
      Acts.view("steps");
      Acts.bar(0);
    });
    await w(300);
    await swipe('[data-g="step"][data-s="1"]', 180, 260);
    ck("a drag after a rest still draws steps", (await ev(() => S().bar)) === 0 && (await ev(() => Undos(0))) > +was.split("/")[2], await now());
    await ev(async () => {
      await mc().send({ op: "undo" });
      await mc().send({ op: "undo" });
    });
    await w(400);
    ck("one bar again", (await ev(() => D().len)) === 16, await ev(() => D().len));
    }
    /* all tracks in one line */
    {
      const line = () =>
        ev(() => {
          const l = $("[data-line]"),
            a = l.getBoundingClientRect(),
            r = l.querySelector(".sel").getBoundingClientRect();
          return { x: l.scrollLeft, end: l.scrollWidth - l.clientWidth, sel: U.mach + "." + S().tr, seen: r.left >= a.left - 1 && r.right <= a.right + 1, y: a.y + a.height / 2, one: document.querySelectorAll("#page .trk .ru").length === 1 };
        });
      const a = await line();
      await T("touchStart", [[300, a.y]]);
      for (let i = 1; i <= 10; i++) {
        await T("touchMove", [[300 - i * 20, a.y]]);
        await w(16);
      }
      await T("touchEnd", []);
      await w(900);
      const z = await line();
      ck("the tracks are one line that slides, and a swipe chooses none", a.one && a.end > 20 && z.x > a.x && z.sel === a.sel, JSON.stringify([a, z]));
      const last = await ev(() => Tracks.list.at(-1));
      await ev(([i, t]) => { Tracks.choose(i, t); paint(); }, last);
      await w(900);
      const e = await line();
      ck("the chosen track comes into view", e.seen && e.sel === last.join("."), JSON.stringify(e));
      await ev(() => { Tracks.choose(0, 0); paint(); });
      await w(900);
      ck("and the first one again", (await line()).seen);
    }
    await tap('[data-a="view"][data-v="locks"]');
    await ev(() => D().lock(0, 1, 4, null, mc().gesture()));
    await w(300);
    const L = () =>
      ev(() =>
        [...(D().locks(0).get(S().lane) || [])].map((x) => x.join(":")).join(),
      );
    const lk = await mid('.val[data-s="2"]');
    await T("touchStart", [[lk[0], lk[1]]]);
    for (let i = 1; i <= 8; i++) {
      await T("touchMove", [[lk[0], lk[1] - i * 8]]);
      await w(16);
    }
    await T("touchEnd", []);
    await w(300);
    ck("a drag writes a lock", /^2:/.test(await L()), await L());
    await p.screenshot({ path: SHOTS + "phone-locks.png" });
    await tap('.val[data-s="2"]');
    ck("a tap takes the lock away", !(await L()), await L());
    ck(
      "the line above the steps names the value",
      (await ev(() => $(".lan p b").textContent)) ===
        (await ev(() => words(D().full(0, S().lane)))),
    );
    /* a step dragged while nothing plays is heard with its own value; the track then has its own again */
    await ev(() => {
      const m = mc(),
        f = m.midi;
      window.hits = [];
      m.midi = function (...b) {
        if (b[1] === 0x7d) hits.push(b);
        return f.apply(this, b);
      };
    });
    const own = await ev(() => D().val(0, S().lane));
    await T("touchStart", [[lk[0], lk[1]]]);
    for (let i = 1; i <= 6; i++) {
      await T("touchMove", [[lk[0], lk[1] - i * 8]]);
      await w(40);
    }
    await T("touchEnd", []);
    await w(300);
    ck(
      "a dragged step is heard with its lock, the track keeps its own value",
      (await ev(() => {
        const b = hits.at(-1) || [],
          l = D().lockAt(0, S().lane, 2);
        delete mc().midi;
        return b.some(
          (x, i) => i > 5 && i % 2 === 0 && x === S().lane && b[i + 1] === l,
        );
      })) && (await ev(() => D().val(0, S().lane))) === own,
      own,
    );
    /* the Sound page follows the locks while it plays */
    const seen = await ev(async () => {
      const d = D(),
        p = S().lane,
        g = mc().gesture();
      d.lock(0, p, 2, 99, g);
      U.top = "sound";
      S().sec = d.secs.find(([x]) =>
        d.groups(0, x).some((q) => q.k.includes(p)),
      )[0];
      paint();
      await new Promise((r) => setTimeout(r, 300));
      const at = () => $(`.ln[data-v="p.0.${p}"] .v`).textContent,
        l = new Set(),
        t = setInterval(() => l.add(at()), 15);
      await Acts.play();
      await new Promise((r) => setTimeout(r, 2200));
      await Acts.play();
      clearInterval(t);
      await new Promise((r) => setTimeout(r, 400));
      const o = {
        lock: l.has(d.fmt(0, p, 99)),
        own: l.has(d.fmt(0, p, d.val(0, p))),
        after: at() === d.fmt(0, p, d.val(0, p)),
      };
      d.lock(0, p, 2, null, mc().gesture());
      U.top = "seq";
      paint();
      await new Promise((r) => setTimeout(r, 300));
      return o;
    });
    ck(
      "Sound shows the step's lock, then its own value",
      seen.lock && seen.own && seen.after,
      JSON.stringify(seen),
    );
    await tap('.lan [data-a="page"]');
    ck("All opens what to lock", (await ev(() => U.page)) === "pick");
    await p.screenshot({ path: SHOTS + "phone-pick.png" });
    await tap('[data-a="shape"][data-v="up"]');
    await tap('[data-a="back"]');
    ck(
      "a shape fills the trigs",
      (await L()).split(",").length >= 4,
      await L(),
    );
    /* play, record */
    await tap('[data-a="view"][data-v="pads"]');
    await tap('[data-a="rec"]');
    await tap('[data-a="play"]');
    await w(700);
    ck(
      "it plays, the other machine with it",
      await ev(() => models.every((m) => m.playing)),
    );
    const m0 = await ev(() => [...D().marks(5).trig].length);
    const pd = await mid('.pad[data-t="5"]');
    for (let i = 0; i < 4; i++) {
      await p.touchscreen.tap(pd[0], pd[1]);
      await w(260);
    }
    await w(500);
    ck(
      "record writes pads",
      (await ev(() => [...D().marks(5).trig].length)) > m0,
      await ev(() => [...D().marks(5).trig].join()),
    );
    await tap('[data-a="top"][data-v="sound"]');
    await tap('[data-a="track"][data-v="0.0"]');
    const lr = await mid(".ln[data-v='p.0.4']"),
      r0 = await ev(() => D().val(0, 4));
    await T("touchStart", [[lr[0], lr[1]]]);
    for (let i = 1; i <= 24; i++) {
      await T("touchMove", [[lr[0], lr[1] - i * 3]]);
      await w(100);
    }
    await T("touchEnd", []);
    await w(1500);
    ck(
      "record writes a drag as locks",
      (await ev(() => (D().locks(0).get(4) || new Map()).size)) >= 3 &&
        (await ev(() => D().val(0, 4))) === r0,
      r0 +
        " > " +
        (await ev(
          () =>
            D().val(0, 4) +
            ", locks " +
            [...(D().locks(0).get(4) || [])].join(" "),
        )),
    );
    await tap('[data-a="top"][data-v="seq"]');
    ck("music sounds", (await ev(() => __level())) > 0.02);
    await tap('[data-a="rec"]');
    const k0 = await ev(() => [...D().marks(1).trig].length),
      pk = await mid('.pad[data-t="1"]');
    for (let i = 0; i < 3; i++) {
      await p.touchscreen.tap(pk[0], pk[1]);
      await w(300);
    }
    ck("Keep is offered", await ev(() => !!document.querySelector(".keep")));
    await tap(".keep");
    ck(
      "Keep writes them",
      (await ev(() => [...D().marks(1).trig].length)) > k0,
      await ev(() => [...D().marks(1).trig].join()),
    );
    await tap('[data-a="flag"][data-v="roll"]');
    await T("touchStart", [[pd[0], pd[1]]]);
    await w(900);
    await T("touchEnd", []);
    await tap('[data-a="flag"][data-v="roll"]');
    /* mix */
    await tap('[data-a="top"][data-v="mix"]');
    const mx = await mid('.ln[data-v="0:l.8"]'),
      l0 = await ev(() => models[0].level(8));
    await T("touchStart", [[mx[0], mx[1]]]);
    for (let i = 1; i <= 8; i++) {
      await T("touchMove", [[mx[0], mx[1] + i * 6]]);
      await w(16);
    }
    await T("touchEnd", []);
    await w(300);
    ck(
      "a level is dragged",
      (await ev(() => models[0].level(8))) < l0,
      l0 + " > " + (await ev(() => models[0].level(8))),
    );
    ck("Mix has every track that is in use, of both machines", await ev(() => document.querySelectorAll("#page .lev .ln").length === Tracks.list.length && !!document.querySelector('[data-v="1:l.0"]')));
    {
      const [x, y, box] = await mid('.ln[data-v="1:l.1"]');
      await p.touchscreen.tap(box.x + 14, y);
      await w(500);
      ck("the picture of a line mutes its track", await ev(() => models[1].muted(1) && !U.page));
      await p.touchscreen.tap(box.x + 14, y);
      await w(500);
      await p.touchscreen.tap(x, y);
      await w(500);
      ck("its name opens the channel, with that machine's values", await ev(() => !models[1].muted(1) && U.page === "chan" && isMM() && S().tr === 1));
    }
    await tap('[data-a="track"][data-v="0.0"]');
    await tap('[data-a="mute"]');
    ck("mute", await ev(() => D().muted(S().tr)));
    await tap('[data-a="mute"]');
    await tap('[data-a="back"]');
    /* song */
    await tap('[data-a="top"][data-v="song"]');
    await tap('[data-a="songTab"][data-v="pats"]');
    await tap('[data-a="pat"][data-v="1"]');
    await w(300);
    ck(
      "the machine asks about the edited kit",
      (await ev(() => U.sheet)) === "ask",
    );
    await p.screenshot({ path: SHOTS + "phone-ask.png" });
    await tap('[data-a="answer"]');
    await pat(1);
    ck(
      "a pattern is chosen",
      (await ev(() => D().pat)) === 1,
      await ev(() => D().pat + " " + D().queued),
    );
    /* the drawer, a new beat, another machine on a track */
    await tap('[data-zone="lcd"] [data-a="display"]');
    ck(
      "the display opens the drawer",
      await ev(() => !!document.querySelector(".drw")),
    );
    await tap('.drw [data-a="pat"][data-v="2"]');
    await pat(2);
    ck(
      "a pattern from the drawer, which stays",
      await ev(() => D().pat === 2 && !!document.querySelector(".drw")),
    );
    await tap('[data-a="drawer"][data-v="kits"]');
    await tap('[data-a="kitTo"][data-v="1"]');
    await w(600);
    ck("a kit from the drawer", (await ev(() => D().kit)) === 1);
    await p.screenshot({ path: SHOTS + "phone-drawer.png" });
    await tap('[data-a="drawer"][data-v="pats"]');
    const kn = await ev(() => D().kitName);
    await tap('.drw [data-a="newBeat"]');
    await pat(4);
    await w(1500);
    ck(
      "a new beat: empty, with a kit of its own from the first sound set, and the sheet to choose another",
      await ev(
        (kn) =>
          D().empty(D().pat) &&
          D().kitName !== kn &&
          D().kitName === Beats.kitName(0, D().pat, Beats.names[0].name) &&
          U.top === "seq" &&
          U.sheet === "beat" &&
          Tracks.list.map((x) => x.join(".")).join() === "0.0,0.1,0.8,1.0",
        kn,
      ),
      await ev(() => patName(D().pat) + " " + D().kitName),
    );
    await tap('[data-a="top"][data-v="sound"]');
    await tap("#top .hd");
    ck(
      "the sound's name opens the sounds",
      (await ev(() => U.sheet)) === "machine",
    );
    {
      const sound = () => ev(() => JSON.stringify(D().K.tracks[S().tr])), was = await sound(), u0 = await ev(() => Undos(U.mach));
      for (const n of [1, 2]) { await tap(`#over .snd >> nth=${n}`); await w(300); }
      ck("the sounds of a kind: each tap puts one on the track, the list stays", (await ev(() => U.sheet)) === "machine" && (await sound()) !== was, await ev(() => Lcd.text));
      await tap('[data-a="soundTab"][data-v="machines"]');
      await tap('[data-a="setMachine"] >> nth=3');
      await w(400);
      ck("sounds and machines tried on one track are one step", (await ev(() => Undos(U.mach))) === u0 + 1, await ev(() => D().machine(S().tr)));
      await p.screenshot({ path: SHOTS + "phone-sounds.png" });
      await tap('[data-a="soundBack"]');
      await w(500);
      ck("Put back: every value as before", (await sound()) === was && !(await ev(() => U.sheet)) && (await ev(() => Undos(U.mach))) === u0);
    }
    await tap('[data-a="top"][data-v="song"]');
    await tap('[data-a="songTab"][data-v="rows"]');
    await ev(async () => { if (Song.both && !Song.one) await Song.join(); });
    await w(300);
    await tap(".pats [data-a=rowOf]");
    await w(300);
    ck("a tapped pattern is a row, in both songs", await ev(() => Song.one && models.every((d) => d.rows.length > 0)), await ev(() => JSON.stringify(models.map((d) => d.rows.length))));
    {
      /* the simple song: a new one, times by a tap, playing it, the one before opened again; keys act when the finger lands */
      const down = async (sel, ms, look) => { const at = await mid(sel); await T("touchStart", [[at[0], at[1]]]); await w(ms); const x = await ev(look); await T("touchEnd", []); await w(300); return x; };
      const here = await ev(() => D().songSlot), played = await ev(() => D().playing), pat = await ev(() => [D().pat, U.mach, S().tr, S().view]);
      ck("a tab answers when the finger lands", (await down('[data-a="top"][data-v="mix"]', 60, () => U.top)) === "mix");
      ck("and the finger's end does not press again", (await ev(() => U.top)) === "mix");
      await tap('[data-a="top"][data-v="song"]');
      await ev(() => transport(false)); await w(500); await tap('[data-a="play"]'); await w(1500);
      ck("Play on the Song page: both play the song", await ev(() => models.every((d) => d.playing && d.songMode)));
      const had = await ev(() => ({ used: Object.keys(models[0].d.patterns).map(Number).filter((p) => models.some((d) => !d.empty(p))), kits: models.map((d) => Object.keys(d.d.kits).map(Number).filter((k) => !d.kitEmpty(k))), now: models.map((d) => d.now), count: Object.keys(models[0].d.patterns).filter((p) => !models[0].empty(+p)).length }));
      await tap('[data-a="sheet"][data-v="songs"].q'); await tap('[data-a="songNew"]'); await w(3000);
      ck("New song: it stops; an empty number on both with a new empty pattern and its own kits as the first row", await ev(([n, had]) => { const p = D().now; return models.every((d, i) => !d.playing && !d.songMode && d.songSlot === models[0].songSlot && d.songSlot !== n && d.rows.length === 1 && d.rows[0].pattern === p && d.empty(p) && d.kit === d.kitOf(p) && !had.kits[i].includes(d.kit)) && !had.used.includes(p); }, [here, had]), await ev(() => JSON.stringify(models.map((d) => [d.songSlot, d.now, d.kit, d.rows.length]))));
      await ev(() => { Acts.close(); Acts.top("song"); }); await w(300); await tap('[data-a="songPart"]'); await w(2000);
      ck("New among the patterns: one more of them as the next row", await ev(() => models.every((d) => d.rows.length === 2 && d.rows[1].pattern === d.now && d.empty(d.now) && d.rows[0].pattern !== d.now)));
      await ev(() => { Acts.close(); Acts.undo(); }); await w(1800); await ev(() => Acts.undo()); await w(1800);
      ck("Undo takes them back, and the song before is open", await ev(([n, had]) => models.every((d, i) => d.songSlot === n && d.now === had.now[i]) && Object.keys(models[0].d.patterns).filter((p) => !models[0].empty(+p)).length === had.count, [here, had]), await ev(() => JSON.stringify(models.map((d) => [d.songSlot, d.now]))));
      ck("no empty pattern left: an empty song, and it says so", await ev(async () => { const f = Beats.freePattern; Beats.freePattern = () => null; await Song.fresh(); Beats.freePattern = f; return /NO EMPTY PATTERN/.test(Lcd.text) && models.every((d) => !d.rows.length); }));
      await ev(() => Acts.top("song")); await w(300);
      await tap('[data-a="sheet"][data-v="songs"].q'); await tap(`[data-a="songTo"][data-v="${here}"]`); await w(600);
      ck("Open: the song before, on both", await ev((n) => models.every((d) => d.songSlot === n && d.rows.length), here));
      await ev(() => Acts.close()); await w(200);
      await ev(() => { S().tr = 0; U.mach = 0; Acts.top("seq"); Acts.view("steps"); }); await w(300);
      const s0 = await ev(() => +document.querySelector(".stp:not(.on):not(.out)").dataset.s), n0 = await ev(() => D().marks(0).trig.size);
      ck("a step lights when the finger lands", await down(`.stp[data-s="${s0}"]`, 80, () => document.querySelectorAll(".stp.on").length) === 1 + (await ev((b) => [...D().marks(0).trig].filter((s) => s >> 4 === b).length, s0 >> 4)) - (await ev((s) => +D().marks(0).trig.has(s), s0)));
      ck("one step, once", (await ev(() => D().marks(0).trig.size)) === n0 + 1);
      await ev(() => Acts.undo()); await w(400);
      const held = await down(`.stp[data-s="${s0}"]`, 550, () => S().hold);
      ck("a held step opens its tools and stays empty", held === s0 && (await ev(() => D().marks(0).trig.size)) === n0);
      await ev(() => { S().hold = -1; Acts.top("song"); }); await w(300);
      ck("the way to the Home Screen: in the menu, not in the app itself", await ev(() => { const a = Pages.menu().includes('data-v="home"'), was = Home.alone; Home.alone = true; const b = Pages.menu().includes('data-v="home"'); Home.alone = was; return a && !b; }));
      /* Keep comes after two played notes: what is on the sheet stays (the keys and the second lines went with it, 1 January) */
      await ev(() => { U.mach = 1; S().tr = 0; Acts.top("sound"); Acts.sheet("machine"); Acts.soundTab("sounds"); }); await w(400);
      if (await ev(() => !document.querySelector("#over .snd i") && !!document.querySelector("#over .chip"))) await tap("#over .chip");
      if (await ev(() => !!document.querySelector("#over .kb"))) {
        const seen = () => ev(() => [Keep.on, ...["#over .kb .cell i", "#over .snd i"].map((q) => document.querySelector(q).getBoundingClientRect().height > 8)].join());
        const k0 = await seen(); await tap('#over .kb .cell[data-d="0"]'); await tap('#over .kb .cell[data-d="2"]'); const k1 = await seen();
        ck("the sheet's keys and the sounds' second lines stay when Keep comes", k0 === "false,true,true" && k1 === "true,true,true", k0 + " > " + k1);
      }
      await ev(() => { Keep.drop(); Acts.close(); Acts.top("seq"); Acts.top("song"); }); await w(200);
      await ev(async ([p, m, t, v]) => { await Sync.pattern(p, true); U.mach = m; S().tr = t; S().view = v; paint(); }, pat); await w(400);
      if (played) { await ev(() => Acts.top("seq")); await tap('[data-a="play"]'); await w(900); await ev(() => Acts.top("song")); await w(200); }	/* the pattern: a song of one row would end */
    }
    const rowNo = 0;
    await tap(`[data-a="row"][data-v="${rowNo}"]`);
    const tm = await mid('.sheet .ln[data-v="z.stimes"]');
    await T("touchStart", [[tm[0], tm[1]]]);
    for (let i = 1; i <= 12 && (await ev(() => Song.at(S().row).times)) < 2; i++) {
      await T("touchMove", [[tm[0], tm[1] - i * 3]]);
      await w(80);
    }
    await T("touchEnd", []);
    await w(300);
    ck("a row's times, the same on both", await ev(() => Song.at(S().row).times >= 2 && Song.one), await ev(() => JSON.stringify(models.map((d) => d.rows[S().row].repeats))));
    {
      /* the walk by hand, 2026-12-30: tempo of the first row, one undo step a visit, rows that end together */
      const r = await ev(async () => {
        const z = (t) => new Promise((ok) => setTimeout(ok, t)), tempos = () => models.map((d) => d.rows.filter((x) => x.kind === "pattern").map((x) => x.tempo)), out = {};
        await Song.add(1); await z(500);
        S().row = D().rows.length - 1; Object.assign(U, { sheet: "value", val: "z.stempo", valG: 0 }); paint(); await z(200);
        out.playing = Math.round(D().bpm); Acts.nudge(10); await z(300); out.start = value("z.stempo").get(); await Acts.undo(); await z(600); Acts.close();
        out.marked = [1, 2, 3].map((t) => Sounds.present(t));
        S().row = D().rows.length - 1; Tools.value("z.stempo").set(90, 0); await z(700);
        out.tempo = tempos(); await Acts.undo(); await z(700); out.undone = tempos();
        out.unit = [Song.meet(192, 288), Song.meet(96, 192)];
        S().row = 0; const u = Undos(U.mach);
        Object.assign(U, { sheet: "value", val: "z.stimes", valG: 0 }); paint(); await z(200);
        Acts.exact(4); await z(300); Acts.nudge(1); await z(300); Acts.nudge(1); await z(500);
        out.times = Song.at(0).times; out.steps = Undos(U.mach) - u; await Acts.undo(); await z(500); Acts.close();
        S().row = D().rows.length - 1; await Acts.rowDel(String(S().row)); await z(500);
        out.end = [Song.one, D().rows.length]; S().row = 0; return out;
      });
      ck("a row's own tempo: the song's first row gets the one that plays, one Undo", r.tempo.every((l) => l[0] >= 30 && l[l.length - 1] === 90) && r.undone.every((l) => l.every((x) => !x)), JSON.stringify(r));
      ck("one visit to a value is one undo step", r.times === 6 && r.steps === 1, r.steps);
      ck("a row without a tempo starts from the one that plays", r.start === r.playing + 10, [r.playing, r.start]);
      ck("the sounds list knows the track's sound by its values", r.marked.every((n) => n >= 0), r.marked);
      ck("32 and 48 steps end together", r.unit.join() === "576,192", r.unit);
      for (const k of ["time", "kits", "pats"]) {
        await ev(() => { Acts.close(); Lcd.clear(); }); await w(600);
        const at = await mid(`#lcd [data-d="${k}"]`); await p.touchscreen.tap(at[0], at[1]); await w(400);
        ck(`the display opens ${k}`, (await ev(() => U.sheet + U.drawer)) === "pattern" + k);
      }
      await ev(() => Acts.close());
      const long = await ev(() => { say("CHAIN ON THE MONOMACHINE ONLY: THE LENGTHS DIFFER. A SONG FITS THEM"); const e = $("#lcd .ms"), x = [e.scrollWidth <= e.clientWidth, e.offsetHeight <= 48]; Lcd.clear(); return x; });
      ck("the longest message fits the display", long.every(Boolean), long);
      await w(300); await tap('[data-a="row"][data-v="0"]');
    }
    await tap('[data-a="rowMore"]');
    await tap('[data-a="rowPat"][data-v="1"]');
    await p.screenshot({ path: SHOTS + "phone-row.png" });
    await tap(".sheet .x");
    await tap(".pats [data-a=rowOf]");
    await w(300);
    const rw = await mid('[data-row="1"] .main'),
      n0 = await ev(() => D().rows.length);
    await T("touchStart", [[rw[0] + 60, rw[1]]]);
    for (let i = 1; i <= 8; i++) {
      await T("touchMove", [[rw[0] + 60 - i * 15, rw[1]]]);
      await w(16);
    }
    await T("touchEnd", []);
    await w(400);
    await p.screenshot({ path: SHOTS + "phone-swipe.png" });
    await tap('[data-row="1"] .del');
    ck(
      "a swiped row is deleted",
      (await ev(() => D().rows.length)) === n0 - 1,
      n0,
    );
    await tap('[data-a="play"]');
    await w(300);
    ck("it stops", !(await ev(() => D().playing)));
    /* add a track, take it off again */
    await tap('[data-a="top"][data-v="seq"]');
    {
      const list = () => ev(() => Tracks.list.map((x) => x.join(".")).join()), l0 = await list();
      await tap('.trk [data-v="add"]');
      await p.screenshot({ path: SHOTS + "phone-add.png" });
      await tap('#over .md [data-a="addTrack"]');
      const l1 = await list();
      ck("Add puts a drum on the list and chooses it", l1.split(",").length === l0.split(",").length + 1 && (await ev(() => U.mach === 0 && !U.sheet)), l0 + " > " + l1);
      await tap('.trk [data-v="add"]');
      await tap('#over .mm [data-a="addTrack"]');
      const l2 = await list();
      ck("and a synth: the controls are the synth's", l2.split(",").length === l1.split(",").length + 1 && (await ev(() => U.mach === 1 && !!document.querySelector("[data-roll]"))), l2);
      for (const n of [1, 2]) { await tap('[data-a="menu"]'); await tap('#over [data-a="dropTrack"]'); if (n === 1) await ev((v) => Acts.track(v), l1.split(",").find((x) => !l0.split(",").includes(x))); await w(400); }
      ck("Remove track takes them off again", (await list()) === l0, await list());
    }
    /* what is held has its tools in the row below */
    await tap('[data-a="view"][data-v="steps"]');
    await hold('[data-a="track"][data-v="0.1"]');
    ck("a held track is chosen and has its tools", await ev(() => S().tr === 1 && U.grip && U.grip.kind === "track" && !!document.querySelector('[data-a="gripSolo"]')));
    await tap('[data-a="gripSolo"]');
    ck("Solo there plays it alone", await ev(() => Mutes.solo.has("0.1") && Mutes.silent(0, 0) && Mutes.silent(1, 0)));
    await tap('[data-a="gripSolo"]');
    await tap('[data-a="gripDone"]');
    ck("and Done brings the row back", await ev(() => !Mutes.solo.size && !U.grip && !!document.querySelector(".dots")));
    /* a second bar for both machines, one Undo */
    {
      const len = () => ev(() => models.map((d) => d.len).join()), n0 = await len(), k0 = await ev(() => D().marks(1).trig.size);
      const u0 = await ev(() => Order.list.length);
      if (await ev(() => !!document.querySelector('[data-a="barAdd"]'))) {
        await tap('[data-a="barAdd"]');
        await w(500);
        ck("a bar more, on both, with what the last one has", (await len()) !== n0 && (await ev(() => D().marks(1).trig.size)) === k0 * 2, n0 + " > " + (await len()));
        await hold('[data-a="bar"][data-v="1"]');
        ck("a held bar has its tools", await ev(() => U.grip && U.grip.kind === "bar" && !!document.querySelector('[data-a="stNext"], [data-a="stCopy"]')));
        await tap('[data-a="gripDone"]');
        await tap('[data-a="undo"]');
        await w(500);
        ck("one Undo takes the bar back on both", (await len()) === n0 && (await ev(() => D().marks(1).trig.size)) === k0, await len());
      } else ck("a bar can be added", false, n0);
    }
    /* Monomachine */
    await tap('[data-a="track"][data-v="1.0"]');
    await tap('[data-a="view"][data-v="pads"]');
    ck("a synth's track brings the Monomachine's controls", await ev(() => isMM() && mc().up && !!document.querySelector(".grid .cell")));
    const g1 = await mid('.cell[data-d="3"]'),
      g2 = await mid('.cell[data-d="7"]');
    await T("touchStart", [[g1[0], g1[1]]]);
    await w(250);
    const lv = await ev(() => __level());
    await T("touchMove", [[g2[0], g2[1]]]);
    await w(100);
    ck(
      "the grid sounds and slides",
      lv > 0.004 &&
        (await ev(() => !!document.querySelector('.cell.on[data-d="7"]'))),
      lv,
    );
    await T("touchEnd", []);
    await w(900);
    ck("a tap chooses a track", (await ev(() => S().tr)) === 0);
    ck(
      "all tracks are in reach, without scrolling",
      await ev(
        () =>
          [...document.querySelectorAll(".trk .tk")].length === Tracks.list.length + 1 &&
          [...document.querySelectorAll(".trk .tk")].every((e) => {
            const r = e.getBoundingClientRect();
            return r.left >= 0 && r.right <= innerWidth && r.height >= 30;
          }),
      ),
    );
    await tap('[data-a="view"][data-v="steps"]');
    const r = await mid("[data-roll]"),
      nn = () => ev(() => D().notes(S().tr).length),
      q0 = await nn();
    await p.touchscreen.tap(r[0] - 60, r[1] + 100);
    await w(500);
    ck("a tap adds a note", (await nn()) === q0 + 1, q0 + " > " + (await nn()));
    await p.screenshot({ path: SHOTS + "phone-notes.png" });
    const nt = await mid(".nt.sel"),
      b4 = await ev(() =>
        JSON.stringify(
          D()
            .notes(S().tr)
            .find((q) => q.s === S().note.s),
        ),
      );
    await T("touchStart", [[nt[0] - 8, nt[1]]]);
    for (let i = 1; i <= 8; i++) {
      await T("touchMove", [[nt[0] - 8, nt[1] - i * 7]]);
      await w(16);
    }
    await T("touchEnd", []);
    await w(500);
    const af = await ev(() =>
      JSON.stringify(
        S().note &&
          D()
            .notes(S().tr)
            .find((q) => q.s === S().note.s),
      ),
    );
    ck(
      "a note is dragged",
      af !== b4 && (await nn()) === q0 + 1,
      b4 + " > " + af,
    );
    await tap('[data-a="dropNote"]');
    ck("and deleted", (await nn()) === q0, await nn());
    await tap('[data-a="view"][data-v="pads"]');
    await tap('[data-a="sheet"][data-v="more"]');
    await p.screenshot({ path: SHOTS + "phone-more.png" });
    await tap('[data-a="chord"]');
    ck("chords on the track itself, without POLY", await ev(() => S().chord && !D().poly));
    await tap(".sheet .x");
    const g3 = await mid('.cell[data-d="4"]');
    await T("touchStart", [[g3[0], g3[1]]]);
    await w(250);
    ck(
      "a chord sounds",
      (await ev(() => __level())) > 0.004,
      await ev(() => __level()),
    );
    await T("touchEnd", []);
    await tap('[data-a="sheet"][data-v="more"]');
    await tap('[data-a="chord"]');
    ck("chords off", !(await ev(() => S().chord)));
    await tap('[data-a="arpWay"][data-v="0"]');
    await tap(".sheet .x");
    await T("touchStart", [
      [g3[0], g3[1]],
      [g1[0], g1[1]],
    ]);
    await w(700);
    await T("touchEnd", []);
    ck("the arpeggio is let go with the fingers", await ev(() => S().arp && !Touch.grid.size));
    await tap('[data-a="sheet"][data-v="more"]');
    await tap('[data-a="arpOff"]');
    await tap('[data-a="way"][data-v="move"]');
    const xy = await mid(".xy");
    await T("touchStart", [[xy[0], xy[1]]]);
    for (let i = 1; i <= 10; i++) {
      await T("touchMove", [[xy[0] + i * 8, xy[1] - i * 10]]);
      await w(20);
    }
    await T("touchEnd", []);
    await w(400);
    ck(
      "the stick moves values",
      await ev(() => {
        const [x, y] = Bend.pair();
        return D().val(S().tr, x) > 60 && D().val(S().tr, y) > 60;
      }),
      await ev(() =>
        Bend.pair()
          .map((q) => D().val(S().tr, q))
          .join(),
      ),
    );
    /* nothing a finger does moves or zooms the page */
    ck(
      "a drag never reaches the page",
      await ev(() => {
        const free = (el) => {
          const t = (y) =>
              new window.Touch({
                identifier: 1,
                target: el,
                clientX: 100,
                clientY: y,
              }),
            go = (type, y) => {
              const e = new TouchEvent(type, {
                touches: [t(y)],
                bubbles: true,
                cancelable: true,
              });
              el.dispatchEvent(e);
              return !e.defaultPrevented;
            };
          go("touchstart", 200);
          return go("touchmove", 300);
        };
        return !["#top", "#page", "#lcd", "#tabs", "#app"].some((q) =>
          free(document.querySelector(q)),
        );
      }),
    );
    /* sync: a pattern goes to both, at one moment, also where one is longer */
    await ev(async () => {
      for (const m of machines) await m.send({ op: "saveKit" });
      Acts.play();
    });
    await w(1200);
    const met = await ev(async () => {
      const to = models[0].pat === 1 ? 2 : 1;
      Acts.pat(String(to));
      const off = [];
      for (let i = 0; i < 1200 && off.length < 40; i++) {
        /* both in the new pattern: the same step of the same bar */
        if (models.every((m) => m.pat === to && m.step >= 0 && !m.next))
          off.push(((models[0].step - models[1].step + 40) % 16) - 8);
        await new Promise((r) => setTimeout(r, 10));
      }
      return off;
    });
    ck(
      "both change pattern together",
      met.length === 40 &&
        met.every((d) => Math.abs(d) <= 1) &&
        met.filter((d) => d === 0).length > 20,
      met.join(" "),
    );
    await ev(() => Acts.play());
    await w(400);
    await ev(async () => {
      await mc().send({ op: "swing", p: D().pat, v: 62 });
      await new Promise((r) => setTimeout(r, 400));
    });
    ck("swing reads as it was set", (await ev(() => value("w").get())) === 62);
    /* one machine alone */
    await ev(() => {
      machTo(0);
      Acts.top("mix");
      Acts.page("master");
      Acts.play();
    });
    await w(1500);
    await tap('[data-a="quiet"][data-v="0"]');
    ck(
      "Master plays the drums only, and the synths go on",
      await ev(
        () =>
          machines[1].quiet &&
          !machines[0].quiet &&
          models.every((m) => m.playing),
      ),
    );
    await tap('[data-a="quiet"][data-v="2"]');
    ck("and both again", await ev(() => machines.every((m) => !m.quiet)));
    await tap('[data-a="back"]');
    ck(
      "a hit colours the icon only",
      await ev(async () => {
        for (let i = 0; i < 40; i++) {
          const e = document.querySelector("#page .ln.hit"),
            o = document.querySelector("#page .ln:not(.hit):not(.sel)");
          if (e && o && !e.classList.contains("sel")) return getComputedStyle(e).backgroundColor === getComputedStyle(o).backgroundColor && getComputedStyle(e.querySelector("svg")).color !== getComputedStyle(o.querySelector("svg")).color;
          await new Promise((r) => setTimeout(r, 25));
        }
        return false;
      }),
    );
    await tap('[data-a="play"]');
    await w(400);
    await ev(() => machTo(1));
    ck(
      "no sync key on the page",
      !(await ev(() => document.querySelector('[data-a="sync"]'))),
    );
    await ev(() => Acts.sheet("global"));
    await w(400);
    await p.screenshot({ path: SHOTS + "phone-settings.png" });
    await tap(".sheet .x");
    /* both, reload */
    await tap('[data-a="play"]');
    await w(900);
    ck(
      "both machines play, at one tempo",
      await ev(
        () =>
          models.every((m) => m.playing) &&
          Math.abs(models[0].bpm - models[1].bpm) < 0.05,
      ),
      await ev(() => models.map((m) => m.bpm).join()),
    );
    await tap('[data-a="play"]');
    await w(400);
    ck("both stop", await ev(() => models.every((m) => !m.playing)));
    /* swipes, one Undo for both machines, the kits of the other one, sideways */
    {
      await ev(() => { machTo(0); stepsTo(); Acts.track("0.0"); });
      await w(500);
      const at = () => ev(() => U.mach + "." + S().tr), l = await ev(() => Tracks.list.map((x) => x.join("."))), tl = await mid("#top .hd");
      await drag([tl[0], tl[1]], -90, 0);
      const second = await at();
      await drag([tl[0], tl[1]], 90, 0);
      await drag([tl[0], tl[1]], 90, 0);
      ck("a swipe over the name goes to the next track, and round to the synths", second === l[1] && (await at()) === l[l.length - 1], second + " " + (await at()));
      await ev(() => Acts.track("0.0"));
      await w(300);
      const p0 = await ev(() => D().pat), lc = await mid("#lcd [data-d=pats]");
      await drag([lc[0], lc[1]], p0 > 0 ? 90 : -90, 0);
      await pat(p0 > 0 ? p0 - 1 : 1);
      ck("a swipe over the display goes to another pattern", await ev((p0) => models.every((d) => d.pat === (p0 > 0 ? p0 - 1 : 1)), p0), p0);
      await ev((p0) => Sync.pattern(p0, true), p0);
      await w(1500);
      await tap('[data-a="top"][data-v="song"]');
      await tap('[data-a="songTab"][data-v="pats"]');
      const bk = await ev(() => Pages.bank()), bm = await mid("#page [data-bank]");
      await drag([bm[0], bm[1] + 4], -120, 0);
      ck("a swipe over the patterns goes to the next bank", (await ev(() => Pages.bank())) === (bk + 1) % 8);
      await drag([bm[0], bm[1] + 4], 120, 0);
      const cur = await ev(() => D().now);
      await hold(`#page [data-a="pat"][data-v="${cur}"]`);
      ck("a held pattern has Copy, Paste and Clear, and does not start", await ev((c) => U.grip && U.grip.kind === "pattern" && ["copyPat", "pastePat", "clearPat"].every((a) => document.querySelector(`#page [data-a="${a}"][data-v="${c}"]`)), cur));
      await tap('[data-a="gripDone"]');
      /* a step of the drums, a note of the synths, then two Undos and two Redos */
      const n = () => ev(() => [models[0].marks(0).trig.size, models[1].marks(1).trig.size].join());
      const n0 = await n();
      await ev(() => { Acts.track("0.0"); D().mark("trig", 0, 7, !D().marks(0).trig.has(7), mc().gesture()); });
      await w(500);
      const n1 = await n();
      await ev(() => { Acts.track("1.1"); D().setStep(1, 9, { n: [60], a: true, f: true, l: true }, mc().gesture()); });
      await w(500);
      const n2 = await n();
      await tap('[data-a="undo"]'); await w(300);
      const b1 = await n();
      await tap('[data-a="undo"]'); await w(300);
      const b2 = await n();
      await ev(() => Acts.redo()); await w(500); await ev(() => Acts.redo()); await w(500);
      const f2 = await n();
      await tap('[data-a="undo"]'); await tap('[data-a="undo"]'); await w(300);
      ck("Undo takes back the newest first, on whichever machine, and Redo brings both back", n2 !== n1 && n1 !== n0 && b1 === n1 && b2 === n0 && f2 === n2, [n0, n1, n2, b1, b2, f2].join(" | "));
      /* kits of the synths while a drum is chosen */
      await ev(() => { Acts.track("0.0"); U.drawer = "kits"; Acts.sheet("pattern"); });
      await w(400);
      await tap('[data-a="kitsOf"][data-v="1"]');
      const other = await ev(() => document.querySelectorAll('#over [data-a="kitTo"]').length === 16 && U.mach === 1);
      await tap('.drw [data-a="close"]');
      ck("the drawer shows the synths' kits, and the drum is still the chosen track", other && (await at()) === "0.0");
      /* sideways: the steps of all tracks */
      await p.setViewportSize({ width: 760, height: 360 });
      await w(700);
      const c0 = await ev(() => D().marks(0).trig.has(3)), cl = await mid('[data-a="cell"][data-v="0.0.3"]');
      await p.touchscreen.tap(cl[0], cl[1]);
      await w(400);
      ck("sideways: every track's steps, a tap sets one", (await ev(() => D().marks(0).trig.has(3))) === !c0 && (await ev(() => document.querySelectorAll("#page .wide").length === Tracks.list.length)));
      await p.screenshot({ path: SHOTS + "phone-wide.png" });
      await ev(() => Acts.undo());
      await p.setViewportSize({ width: 390, height: 760 });
      await w(700);
      ck("and back upright", await ev(() => document.querySelectorAll(".stp, #page .pt16").length === 16));
      await ev(() => machTo(1));
    }
    // the Monomachine's track 9: one of the ten our own engine adds; and play right after an edit
    const nine = await p.evaluate(async () => {
      const z = (t) => new Promise((r) => setTimeout(r, t)),
        out = {},
        was = U.mach,
        mm = models[1],
        m = machines[1],
        t = 8;
      machTo(1);
      await z(500);
      const first = JSON.stringify(mm.P.tracks[2]),
        model = mm.d.catalogue.machines.find((x) => x.name === "SWAVE-SAW").id;
      out["there are 16"] = mm.tracks === 16;
      await m.send({ op: "machine", k: mm.kit, t, model });
      mm.setStep(t, 0, { n: [48, 55], a: true, f: true, l: true });
      mm.lock(t, 17, 0, 90);
      mm.setLevel(t, 101);
      await z(700);
      out["another machine"] = mm.machine(t) === "SWAVE-SAW";
      out["a chord"] =
        mm
          .notes(t)
          .map((q) => q.n)
          .join() === "48,55";
      out["a lock"] = mm.lockAt(t, 17, 0) === 90;
      out["its level"] = mm.level(t) === 101;
      out["track 3 as it was"] = JSON.stringify(mm.P.tracks[2]) === first;
      await mm.mute(t, true);
      await z(300);
      out["muted"] = mm.muted(t) && !mm.muted(2);
      await mm.mute(t, false);
      mm.setStep(t, 1, { n: [50], a: true, f: true, l: true });
      /* the first look before Play: on a busy computer the timer can come after the start */
      const seen = models.map((d) => [d.playing]),
        iv = setInterval(
          () =>
            models.forEach(
              (d, i) => d.playing !== seen[i].at(-1) && seen[i].push(d.playing),
            ),
          5,
        );
      await Acts.play();
      await z(1500);
      clearInterval(iv);
      out["play right after an edit starts both once"] = seen.every(
        (l) => l.join() === "false,true",
      ) || JSON.stringify(seen);
      await Acts.play();
      await z(500);
      machTo(String(was));
      await z(400);
      return out;
    });
    for (const [n, good] of Object.entries(nine)) ck("track 9: " + n, good && typeof good !== "string", good === true ? "" : good);
    // the tools of phoneTools.js: steps, a sound and an LFO's shape, on the machine that is shown
    const tools = await p.evaluate(async () => {
      const z = (t) => new Promise((r) => setTimeout(r, t)),
        out = {};
      const steps = () => [...D().marks(0).trig].join();
      const back = [S().tr, S().bar];
      S().tr = 0;
      S().bar = 0;
      const n = steps();
      Acts.stCopy();
      await z(400);
      Acts.stClear();
      await z(400);
      out["steps cleared"] = ![...D().marks(0).trig].some((x) => x < 16);
      Acts.stPaste();
      await z(400);
      out["steps pasted"] = steps() === n;
      Acts.rotate("1");
      await z(400);
      out["steps moved"] = steps() !== n;
      Acts.rotate("-1");
      await z(400);
      out["steps moved back"] = steps() === n;
      const m = D().machine(0);
      Acts.sndCopy();
      await z(400);
      S().tr = 2;
      Acts.sndPaste();
      await z(600);
      out["sound pasted"] = D().machine(2) === m;
      [S().tr, S().bar] = back;
      Acts.close();
      return out;
    });
    for (const [n, good] of Object.entries(tools)) ck("tools: " + n, good);
    // the Song page with a song of 64 rows
    const song = await p.evaluate(async () => {
      const z = (t) => new Promise((r) => setTimeout(r, t)),
        back = [U.page, U.top, U.song],
        d = D();
      const row = { ...Pages.newRow(0), kind: "pattern", repeats: 3 };
      Object.defineProperty(d, "rows", {
        configurable: true,
        value: Array.from({ length: 64 }, (_, i) => ({ ...row, pattern: i })),
      });
      U.top = "song";
      U.song = "pats";
      go("");
      await z(600);
      const r = ["songTab", "newBeat", "chain"].map((n) =>
        document.querySelector(`#page [data-a="${n}"]`).getBoundingClientRect(),
      );
      delete d.rows;
      [U.page, U.top, U.song] = back;
      go(U.page);
      await z(400);
      return r.map((q) => [Math.round(q.left), Math.round(q.right)]);
    });
    ck(
      "a long song: Patterns and Song, New and Chain beside each other, on the screen",
      song.every(([l, r]) => r - l >= 48) &&
        song[0][1] <= song[1][0] &&
        song[1][1] <= song[2][0] &&
        song[2][1] <= 390,
      JSON.stringify(song),
    );
    // while the pattern plays: a pattern tapped, but not reached yet, is the one that Paste means; a new beat starts at once
    for (const i of [0, 1]) {
      const r = await p.evaluate(async (i) => {
        const z = (t) => new Promise((r) => setTimeout(r, t)),
          until = async (f, ms) => {
            const t = performance.now();
            while (!f() && performance.now() - t < ms) await z(20);
            return f();
          };
        const back = [U.page, U.top, U.mach, models.map((m) => m.pat)],
          out = {};
        U.mach = i;
        const d = D(),
          steps = (q) => JSON.stringify(d.pattern(q).tracks[0]);
        await until(
          () => models.every((x) => Object.keys(x.d.patterns).length >= 128),
          20000,
        );
        const free = Array.from({ length: 100 }, (_, q) => q + 20).filter((q) =>
          models.every((x) => x.empty(q)),
        );
        for (const m of machines) await m.send({ op: "saveKit" });
        await until(() => !models.some((x) => x.edited), 5000);
        await transport(true);
        await until(() => models.every((x) => x.playing), 5000);
        await until(() => d.step >= 0 && d.step < d.len / 4, 9000);
        const old = d.pat,
          was = steps(old),
          to = free[0];
        await d.mark("trig", 0, 0, true);
        await z(1200);
        const from = steps(old);
        Acts.copyPat();
        await z(300);
        await until(() => d.step >= 0 && d.step < d.len / 4, 9000);
        await Sync.pattern(to);
        out.waits = d.pat === old;
        out.chosen = d.chosen === to;
        Acts.pastePat();
        await until(() => !d.empty(to), 4000);
        out.pasted = !d.empty(to);
        out.untouched = steps(old) === from;
        await until(() => d.pat === to, 15000);
        out.arrives = d.pat === to && d.chosen === to;
        await z(500);
        await until(() => d.step >= 0 && d.step < d.len / 4, 9000);
        // tapped as a finger does it, and pasted at once: its kit is still being made
        const cur = d.pat,
          kept = steps(cur),
          quick = free[1];
        Acts.pat(quick);
        await z(60);
        out.quickChosen = d.chosen === quick && d.pat === cur;
        Acts.pastePat();
        await until(() => !d.empty(quick), 4000);
        out.quickPasted = !d.empty(quick) && steps(cur) === kept;
        await until(() => d.pat === quick, 15000);
        out.quickArrives = d.pat === quick;
        await z(500);
        await until(() => d.step >= 0 && d.step < d.len / 4, 9000);
        const t = performance.now();
        await Acts.newBeat();
        out.newBeat = d.pat !== to && d.empty(d.pat) && d.playing;
        out.fast = performance.now() - t < 5000;
        out.both = models.every((x) => x.pat === d.pat && x.playing);
        out.took = Math.round(performance.now() - t);
        await transport(false);
        await z(600);
        await d.m.send({ op: "patClear", p: to });
        await z(600);
        await d.m.send({ op: "patClear", p: quick });
        await z(600);
        await Sync.pattern(back[3][0], true);
        await z(1500);
        [U.page, U.top, U.mach] = back;
        go(U.page);
        return out;
      }, i);
      const { took, ...good } = r;
      ck(
        `${i ? "Monomachine" : "Machinedrum"}, playing: Paste goes into the tapped pattern, a new beat starts at once`,
        Object.values(good).every(Boolean),
        JSON.stringify(r),
      );
    }
    // chains, a song's tempo, the note roll's place, a track without the output that is heard
    const more = await p.evaluate(async () => {
      const z = (t) => new Promise((r) => setTimeout(r, t)),
        until = async (f, ms) => {
          const t = performance.now();
          while (!f() && performance.now() - t < ms) await z(20);
          return !!f();
        };
      const back = [U.page, U.top, U.mach, S().tr],
        out = {},
        md = models[0],
        chained = (d) => !!(d.M.desk && d.M.desk.chain && d.M.desk.chain.active);
      const free = Array.from({ length: 100 }, (_, q) => q + 20).filter((q) =>
        models.every((x) => x.empty(q)),
      );
      for (const m of machines) await m.send({ op: "saveKit" });
      await z(800);
      // two empty patterns of the same length on both
      U.mach = 0;
      S().chain = free.slice(0, 2);
      Acts.chain();
      out["a chain from stop runs on both"] = await until(
        () => models.every((d) => d.playing && chained(d)),
        8000,
      );
      const seen = [new Set(), new Set()];
      await until(() => {
        models.forEach((d, i) => seen[i].add(d.pat));
        return seen.every((x) => x.size > 1);
      }, 12000);
      out["and both go on to its next pattern"] = seen.every((x) => x.size > 1);
      await transport(false);
      await z(600);
      for (const m of machines) await m.send({ op: "chainClear" });
      await z(600);
      await Sync.pattern(back[2] ? 0 : 0, true);
      await z(1500);
      const v = md.val(0, 0);
      await md.setMany([[0, 0, v ^ 1]]);
      await until(() => md.edited, 3000);
      S().chain = free.slice(0, 2);
      Acts.chain();
      out["a chain asks before it drops unsaved sounds"] = await until(
        () => U.sheet === "ask" && !models.some((d) => d.playing),
        2000,
      );
      Acts.close();
      await z(300);
      await md.setMany([[0, 0, v]]);
      await z(300);
      await machines[0].send({ op: "saveKit" });
      await z(500);
      // a row with its own tempo
      const bpm = md.bpm,
        song = md.songMode;
      await machines[0].send({
        op: "rowInsert",
        s: md.songSlot,
        i: 0,
        row: { ...Pages.newRow(0), tempo: 101 },
      });
      await z(400);
      await machines[0].send({ op: "seqMode", song: true });
      await z(400);
      await transport(true);
      out["a song's tempo is on both and on the display"] = await until(
        () =>
          models.every((d) => d.playing && Math.round(d.bpm) === 101) &&
          /101 BPM/.test(document.querySelector("#lcd").textContent),
        5000,
      );
      await transport(false);
      await z(300);
      await machines[0].send({ op: "seqMode", song: false });
      await z(500);
      out["also after the song"] = models.every(
        (d) => Math.round(d.bpm) === 101,
      );
      await machines[0].send({ op: "rowDelete", s: md.songSlot, i: 0 });
      await z(300);
      if (song) await machines[0].send({ op: "seqMode", song: true });
      Sync.bpm = bpm;
      for (const m of machines) await m.send({ op: "tempo", bpm });
      await z(800);
      out["the tempo set by hand counts again"] = models.every(
        (d) => Math.round(d.bpm) === Math.round(bpm),
      );
      // the roll keeps its place when its page is left
      U.mach = 1;
      S().tr = 0;
      U.top = "seq";
      go("", { view: "steps" });
      await z(500);
      const roll = document.querySelector("#page [data-roll]"),
        at = (roll.scrollTop = 400);
      await z(200);
      U.top = "mix";
      go("");
      await z(300);
      roll.dispatchEvent(new Event("scroll"));
      U.top = "seq";
      go("");
      await z(500);
      out["the note roll keeps its place"] =
        document.querySelector("#page [data-roll]").scrollTop === at;
      S().roll0 = null;
      Acts.page("master");
      await z(300);
      Acts.route("0.2");
      await z(300);
      Acts.route("0.1");
      out["a track that can't be heard says so"] = await until(
        () =>
          /Not heard on the phone/.test(
            document.querySelector("#page").textContent,
          ) && /NOT HEARD/.test(Lcd.text),
        2000,
      );
      Acts.route("0.1");
      await z(300);
      Acts.route("0.2");
      await z(300);
      [U.page, U.top, U.mach, S().tr] = back;
      go(U.page);
      await z(500);
      return out;
    });
    for (const [n, good] of Object.entries(more)) ck(n, good);
    // a new beat with copied sounds, then one Undo: both machines are back, with their sounds
    const undone = await p.evaluate(async () => {
      const z = (t) => new Promise((r) => setTimeout(r, t)),
        out = {},
        back = [U.page, U.top, U.mach];
      for (const m of machines) await m.send({ op: "saveKit" });
      await z(800);
      U.mach = 0;
      const from = models.map((d) => d.pat),
        kits = models.map((d) => d.kitName);
      // an empty pattern whose own kits are empty too
      await startBeat(
        Array.from({ length: 128 }, (_, q) => q).find((q) =>
          models.every((d) => d.empty(q) && d.kitEmpty(d.kitOf(q))),
        ),
        true,
      );
      await z(1500);
      const p = D().pat,
        made = models.map((d) => d.kitName);
      out["a new beat has the sounds that played"] =
        p !== from[0] && made.every((n, i) => n === Beats.kitName(i, p, kits[i])) && models.every((d) => !d.kitEmpty(d.kit));
      out.info = [from, p, kits, made, models.map((d) => d.kit), Sync.both].join(" | ");
      out["copied"] = Beats.steps.length > 0 && Beats.steps[Beats.steps.length - 1].who.length === 2;
      Acts.undo();
      await z(2500);
      out["one Undo goes back on both, with the sounds"] =
        models.every((d, i) => d.pat === from[i] && d.kitName === kits[i]) &&
        models.every((d) => !d.kitEmpty(d.kit));
      [U.page, U.top, U.mach] = back;
      go(U.page);
      await z(500);
      return out;
    });
    const { info, ...undoing } = undone;
    for (const [n, good] of Object.entries(undoing)) ck(n, good, good ? "" : info);
    // a project of the computer's page: one file with both machines
    {
      const text = await p.evaluate(async () => {
        const l = [];
        for (const m of machines)
          l.push(await m.project());
        return JSON.stringify({
          format: Files.FORMAT,
          version: 2,
          machines: l.map(({ machine, setup, state }) => ({
            machine,
            setup,
            state,
          })),
        });
      });
      const levels = () => ev(() => models.map((d) => d.level(0)).join()),
        openIt = async (body, name = "both.mdmmweb") => {
          await p.evaluate(
            ([body, name]) => Acts.openFile(new File([body], name)),
            [body, name],
          );
          await w(300);
        };
      const was = await levels();
      await p.evaluate(async () => {
        for (const m of machines) {
          await m.send({ op: "level", k: models[machines.indexOf(m)].kit, t: 0, v: 13 });
          await m.send({ op: "saveKit" });
        }
      });
      await w(1500);
      const other = await levels();
      await openIt("no project");
      ck(
        "a file that is no project: it says so and asks nothing",
        await ev(() => U.sheet === "files" && /is not an mdmm project/.test(document.querySelector(".sheet").textContent)),
      );
      await openIt(text);
      const asked = await ev(() => U.sheet === "ask" && document.querySelector("#app, body").textContent.includes("Replace your work?"));
      await p.screenshot({ path: SHOTS + "phone-open.png" });
      await ev(() => Acts.close());
      await w(1500);
      ck(
        "opening a file asks, and Cancel changes nothing",
        asked && other === "13,13" && (await levels()) === other,
        other,
      );
      await openIt(text);
      const got = [];
      p.on("download", (d) => got.push(d.suggestedFilename()));
      await ev(() => Acts.answer(0));
      await w(9000);
      ck(
        "a file with both machines: saves both first, then opens both",
        got.length === 1 && /^MD \+ MM .*\.mdmmweb$/.test(got[0]) && (await levels()) === was,
        [got.join(), was, await levels()].join(" | "),
      );
      // of one machine, while the other one is on the screen
      const one = JSON.parse(text);
      await p.evaluate(async () => {
        window.__was = U.mach;
        U.mach = 0;
        paint();
        for (const m of machines) await m.send({ op: "level", k: models[machines.indexOf(m)].kit, t: 0, v: 14 });
      });
      await w(800);
      await openIt(
        JSON.stringify({ format: one.format, version: 1, ...one.machines[1] }),
      );
      await ev(() => Acts.answer(-1));
      await w(6000);
      ck(
        "a file of one machine goes into that one alone",
        (await levels()) === "14," + was.split(",")[1],
        await levels(),
      );
      await openIt(text);
      await ev(() => Acts.answer(-1));
      await w(6000);
      await ev(() => {
        U.mach = __was;
        go(U.page);
      });
    }
    // new beats and copies: a kit of their own, one Undo for both machines, Files, and what an Undo says
    {
      await ev(() => { window.__back = [U.page, U.top, U.mach]; });
      const beats = await p.evaluate(async () => {
        const z = (t) => new Promise((r) => setTimeout(r, t)),
          until = async (f, ms) => { const t = performance.now(); while (!f() && performance.now() - t < ms) await z(20); return !!f(); },
          out = {}, md = models[0], all = (f) => models.every(f), sound = (d, k) => JSON.stringify(d.d.kits[k].tracks), steps = (d, q) => JSON.stringify(d.pattern(q).tracks.map((t) => (d.mm ? t.trig : t.trigs)));
        for (const m of machines) await m.send({ op: "saveKit" });
        await transport(false); await z(500);
        U.mach = 0; await Sync.pattern(1, true); await until(() => all((d) => d.now === 1), 4000); await Beats.read([0, 1]); await z(800);
        const from = 1, kits = models.map((d) => JSON.stringify(d.d.kits)), undos = models.map((_, i) => Undos(i)), back = () => until(() => all((d, i) => d.now === from && Undos(i) === undos[i]), 5000);
        await Beats.fresh();
        out["a new beat: the same free pattern and a free kit on both"] = all((d) => d.now === md.now && d.empty(d.now) && d.kitOf(d.now) === d.kit) && all((d, i) => /[!-~]/.test(d.kitName) && Undos(i) === undos[i] + 1);
        Beats.choose("2"); await z(900);
        out["another sound set: still one step"] = all((d, i) => d.kitName === Beats.kitName(i, d.now, Beats.names[2].name) && Undos(i) === undos[i] + 1);
        Beats.choose("same"); await z(900);
        out["the same sounds"] = all((d) => sound(d, d.kit) === sound(d, d.kitOf(from)));
        Acts.undo(); out["one Undo takes it back on both, kits too"] = (await back()) && (await until(() => all((d, i) => JSON.stringify(d.d.kits) === kits[i]), 3000));
        await z(500); await Beats.fresh(); Acts.close(); Acts.undo(); out["and once more"] = await back(); await z(500);
        await transport(true); await z(800);
        const p0 = models.map((d) => steps(d, from)), s0 = md.val(0, 0);
        await Beats.copy();
        const to = md.pat;
        out["a copy waits for the end, and is on the screen"] = to !== from && all((d) => d.now === from && d.pat === to && d.queued === to);
        md.mark("trig", 15, 1, !md.marks(15).trig.has(1), machines[0].gesture()); md.set(0, 0, s0 ^ 9, machines[0].gesture()); machines[0].flush();
        await until(() => all((d) => d.now === to), 12000); await z(700);
        out["steps and sounds changed meanwhile are in the copy, not in the beat it came from"] = steps(md, from) === p0[0] && steps(md, to) !== p0[0] && md.val(0, 0) === (s0 ^ 9) && md.d.kits[md.kitOf(from)].tracks[0].synth[0] === s0 && all((d) => d.playing);
        for (let i = 0; i < 8 && md.now !== from; i++) { Acts.undo(); await z(900); }
        out["Undo, step by step, ends at the beat it came from"] = await back();
        out["it says so"] = /BACK TO/.test(Lcd.text);
        // the sounds of a new beat are heard while it plays; two quick Undos wait for each other; Redo brings both halves back
        const hits = [], on = md.noteOn;
        md.noteOn = function (...x) { hits.push(x[0]); return on.apply(this, x); };
        await Beats.fresh(); await until(() => U.sheet === "beat", 3000); hits.length = 0;
        await Beats.choose("1"); await z(2500); delete md.noteOn;
        out["a sound set is heard while the new beat plays"] = hits.length > 5 && all((d) => d.playing && d.empty(d.now));
        const beat = md.now;
        Acts.close(); await Beats.copy(); await Beats.fresh(); Acts.close(); await z(300);
        Acts.undo(); await z(100); Acts.undo();
        out["two quick Undos take both back"] = await until(() => !Beats.backing && all((d, i) => d.now === from && Undos(i) === undos[i]), 9000);
        Acts.redo();
        out["Redo brings the new beat back on both"] = await until(() => !Beats.backing && all((d, i) => d.now === beat && Undos(i) === undos[i] + 1 && d.kit === d.kitOf(beat)), 6000);
        Acts.undo(); await back();
        await transport(false); await z(400);
        await Sync.pattern(0, true); await z(900);
        md.mark("trig", 2, 5, !md.marks(2).trig.has(5), machines[0].gesture()); await z(300);
        Acts.undo(); await z(200); out["Undo says what it takes back"] = Lcd.text === "UNDONE: TRIG, TRACK 3 STEP 6";
        // changed while the state is not asked for: it is in the journal
        await z(300); machines[0].journal.clear(); md.mark("trig", 2, 5, !md.marks(2).trig.has(5), machines[0].gesture());
        out["a change is kept by itself"] = await until(() => machines[0].journal.has("pattern:0"), 1000);
        await z(300);
        Acts.undo(); await z(300);
        // extended patterns off: a pattern brings no kit, and Undo of a new beat still brings the sounds back
        await machines[0].send({ op: "extended", on: false }); await until(() => md.d.global && !md.d.global.extendedMode, 3000);
        const kit0 = md.kit; await transport(true); await z(600); await Beats.fresh(); Acts.close(); await z(500); Acts.undo();
        out["Undo of a new beat with extended patterns off: the old kit"] = (await until(() => !Beats.backing && md.kit === kit0 && !md.kitEmpty(kit0), 8000)) && JSON.stringify(md.K.tracks[0].synth) === JSON.stringify(md.d.kits[kit0].tracks[0].synth);
        await transport(false); await z(400);
        await machines[0].send({ op: "extended", on: true }); await until(() => md.d.global && md.d.global.extendedMode, 3000);
        // a song that is on: New beat turns it off on both
        await Promise.all(machines.map((m) => m.send({ op: "seqMode", song: true }))); await until(() => all((d) => d.songMode), 3000);
        const at0 = models.map((d) => d.now); await Beats.fresh(); Acts.close();
        out["New beat in song mode: pattern mode, the new beat on both"] = all((d) => !d.songMode && d.empty(d.now) && d.now === md.now && d.kitOf(d.now) === d.kit) && md.now !== at0[0];
        Acts.undo(); await until(() => !Beats.backing && all((d, i) => d.now === at0[i]), 6000);
        Acts.sheet("files"); await z(200);
        out["Files: New, Open, Save"] = ["newProject", "open", "save"].every((a) => document.querySelector(`.sheet [data-a="${a}"]`));
        Acts.newProject(); await z(200);
        out["New asks, without a tick"] = U.sheet === "ask" && !document.querySelector(".sheet header button");
        Acts.close();
        return out;
      });
      for (const [n, good] of Object.entries(beats)) ck(n, good);
      await ev(() => { [U.page, U.top, U.mach] = __back; go(U.page); });
      await w(500);
    }
    // a held roll stays on the steps
    {
      await ev(() => {
        window.__back = [U.page, U.top, U.mach, S().way];
        U.mach = 0;
        U.top = "seq";
        S().view = "pads";
        S().way = "pads";
        S().roll = true;
        go("");
        window.__hits = [];
        const d = D(),
          k = d.noteOn;
        d.noteOn = function (...a) {
          __hits.push(performance.now());
          return k.apply(this, a);
        };
        return transport(true);
      });
      await w(1500);
      const [x, y] = await mid('.pad[data-t="0"]');
      await T("touchStart", [[x, y]]);
      await w(6000);
      await T("touchEnd", []);
      const r = await ev(() => {
        const ms = stepMs(D()),
          h = __hits.slice(1),
          n = h.length - 1;
        delete D().noteOn;
        S().roll = false;
        transport(false);
        return {
          ms,
          n,
          mean: (h[n] - h[0]) / n,
          off: Math.max(...h.map((t, i) => Math.abs(t - h[0] - i * ms))),
          grid: Math.max(
            ...h.map((t) => {
              const e = (t - machines[0].beat) / ms;
              return Math.abs(e - Math.round(e));
            }),
          ),
        };
      });
      ck(
        "a held roll stays on the steps",
        r.n > 40 && Math.abs(r.mean - r.ms) < 1 && r.off < r.ms / 3,
        JSON.stringify(r),
      );
      await ev(() => {
        [U.page, U.top, U.mach, S().way] = __back;
        go(U.page);
      });
      await w(500);
    }
    const was = await ev(() =>
      JSON.stringify([
        models[0].d.patterns[0].tracks[0],
        models[0].d.songs[0].rows,
        models[1].d.patterns[0].tracks[0].notes,
      ]),
    );
    await w(2500);
    await p.close();
    p = await open("");
    ck("the page opens where it was", await ev(() => isMM()));
    await p.waitForFunction(
      () => models.every((m) => m.d.patterns[0] && m.d.songs),
      null,
      { timeout: 20000 },
    );
    await w(1500);
    const now = await p.evaluate(() =>
      JSON.stringify([
        models[0].d.patterns[0] && models[0].d.patterns[0].tracks[0],
        models[0].d.songs[0] && models[0].d.songs[0].rows,
        models[1].d.patterns[0].tracks[0].notes,
      ]),
    );
    ck(
      "the work is kept",
      now === was,
      now === was ? "" : was.slice(0, 300) + "\n" + now.slice(0, 300),
    );
    // a song brings the kits of its rows: asked first, on both machines
    const played = await p.evaluate(async () => {
      const z = (t) => new Promise((r) => setTimeout(r, t)),
        until = async (f, ms) => {
          const t = performance.now();
          while (!f() && performance.now() - t < ms) await z(20);
          return !!f();
        };
      const back = U.mach;
      const was = [U.sync, machines.map((m) => m.up), models.map((d) => [d.songMode, d.pat, d.kit, d.edited, d.rows.length])];
      if (!U.sync) Sync.set(true);
      await Sync.other.sound();
      await until(() => machines.every((m) => m.up), 8000);
      await Sync.run({ op: "stop" });
      await Sync.pattern(0, true);
      await until(() => models.every((d) => d.pat === 0 && d.ready), 5000);
      const out = { was },
        kits = models.map((d) => d.kit);
      for (const i of [0, 1]) {
        U.mach = i;
        const d = D(),
          s = d.songSlot,
          other = 9;
        await mc().send({ op: "patternKit", p: other, v: d.kit + 1 });
        await until(() => d.kitOf(other) === d.kit + 1, 3000);
        while (d.rows.length) {
          await mc().send({ op: "rowDelete", s, i: 0 });
          const n = d.rows.length;
          await until(() => d.rows.length < n, 300);
        }
        const put = await mc().send({ op: "rowInsert", s, i: 0, row: Pages.newRow(other) });
        out.put = [...(out.put || []), put.ok || put.errors];
        await mc().send({ op: "seqMode", song: true });
        await mc().send({ op: "level", k: d.kit, t: 0, v: 41 + i });
      }
      out.ready = await until(() => models.every((d) => d.songMode && d.edited && d.rows.length === 1), 6000);
      out.state = models.map((d) => [d.songMode, d.edited, d.rows.length, d.kit, d.pat]);
      const q = Sync.run({ op: "play" });
      out.asked = await until(() => U.sheet === "ask", 3000);
      out.text = out.asked ? U.ask.message : "";
      Acts.answer("0");
      await q;
      out.plays = await until(() => models.every((d) => d.playing), 8000);
      out.brought = await until(() => models.every((d, i) => d.kit !== kits[i]), 5000);
      await z(800);
      out.kept = models.map((d, i) => JSON.stringify(d.d.kits[kits[i]]).includes(String(41 + i)));
      await Sync.run({ op: "stop" });
      for (const m of machines) await m.send({ op: "seqMode", song: false });
      U.mach = back;
      return out;
    });
    ck(
      "PLAY in song mode asks about the changed kits, saves both and plays",
      played.ready && played.asked && /Machinedrum[^]*Monomachine/.test(played.text) && played.plays && played.brought && played.kept.every(Boolean),
      JSON.stringify(played),
    );
    // tempo, mutes, the song and the words
    const news = await p.evaluate(async () => {
      const z = (t) => new Promise((r) => setTimeout(r, t)),
        until = async (f, ms) => { const t = performance.now(); while (!f() && performance.now() - t < ms) await z(10); return !!f(); },
        out = {}, all = (f) => models.every(f), silent = () => models.map((d) => Array.from({ length: d.tracks }, (_, t) => t).filter((t) => d.muted(t)).join());
      await Sync.run({ op: "stop" });
      if (!U.sync) Sync.set(true);
      await Sync.other.sound(); await until(() => machines.every((m) => m.up) && all((d) => !d.playing), 8000);
      Acts.close(); machTo(0); Acts.top("mix");
      // the count-in: both wait a bar, then start together
      const start = [];
      S().rec = true; U.count = true;
      const t0 = performance.now(), bar = 240000 / D().bpm, q = Sync.run({ op: "play" });
      const poll = setInterval(() => { for (const i of [0, 1]) if (start[i] == null && models[i].playing) start[i] = performance.now() - t0; }, 5);
      out["a count-in: nothing plays yet"] = await until(() => Time.counting, 2500) && all((d) => !d.playing);
      await until(() => start[0] != null && start[1] != null, 9000); clearInterval(poll); await q;
      out["after a bar both start"] = start.length === 2 && Math.min(...start) > bar * 0.9 && Math.abs(start[0] - start[1]) < 60 || JSON.stringify(start);
      S().rec = false; U.count = false;
      // mutes: several at once, on the bar, all off
      Acts.mixTab("mutes");
      const had = silent();
      Mutes.allOn(); await until(() => silent().every((x) => !x), 1500);
      Mutes.send([[0, 0, true], [0, 2, true], [1, 1, true]]);
      out["three mutes on both machines at once"] = await until(() => silent().join("|") === "0,2|1", 1500) || silent().join("|");
      Mutes.allOn(); await until(() => silent().every((x) => !x), 1500);
      if (!U.onBar) Acts.onBar();
      Mutes.tap(0, 1); Mutes.tap(1, 0);
      out["on the bar they wait"] = Mutes.wait.size === 2 && silent().every((x) => !x);
      out["and come with it, together"] = await until(() => silent().join("|") === "1|0", 9000) || silent().join("|");
      Acts.onBar(); Mutes.allOn();
      out["All on"] = await until(() => silent().every((x) => !x), 1500) && document.querySelectorAll('.mk[data-g="mute"]').length === Tracks.list.length;
      await Sync.run({ op: "stop" });
      // the channel: the same names in the same order on both
      const names = [];
      for (const m of ["0", "1"]) { machTo(m); Acts.page("chan"); await z(100); names.push([...document.querySelectorAll("#page .ln .n")].map((e) => e.innerText.trim())); }
      out["one name and one order for a channel's values"] = names[0].join() === "Track level,Sound volume,Pan,Drive,Delay,Reverb" && names[1].filter((n) => n !== "Blend").join() === "Track level,Sound volume,Pan,Drive,Delay,Reverb,Chorus" || JSON.stringify(names);
      out["the joystick starts on the low-pass"] = Bend.pair().map((x) => D().name(S().tr, x)).join() === "WDTH,LPQ";
      // one song
      machTo(0); Acts.top("song"); Acts.songTab("rows"); await z(100);
      await Acts.songClear(); await until(() => all((d) => !d.rows.length), 1500);
      const u = [0, 1].map(Undos);
      await Song.add(0); await Song.add(1);
      out["two rows in both songs"] = Song.one && all((d) => d.rows.length === 2);
      Acts.undo(); await until(() => all((d) => d.rows.length === 1), 1500);
      out["one Undo takes a row back on both"] = Song.one && all((d) => d.rows.length === 1);
      await until(() => !Beats.backing, 1000); await Song.add(1);
      const rows = [[], []], at = [];
      await Song.mode(true); await until(() => all((d) => d.songMode), 2000);
      Sync.run({ op: "play", force: true });
      const see = setInterval(() => { for (const i of [0, 1]) { const t = models[i].d.telemetry; if (t && t.playing && rows[i][rows[i].length - 1] !== t.songRow) { rows[i].push(t.songRow); if (t.songRow === 1) at[i] = performance.now(); } } }, 5);
      await until(() => at[0] && at[1], 30000);
      out["the rows change together"] = Math.abs(at[0] - at[1]) < 60 || JSON.stringify([rows, at]);
      await Song.add(0);
      out["a row added while the last one plays is heard"] = await until(() => all((d) => d.d.telemetry.songRow === 2), 30000) || JSON.stringify(rows);
      clearInterval(see); await Sync.run({ op: "stop" }); await Song.mode(false);
      await machines[1].send({ op: "rowDelete", s: models[1].songSlot, i: 0 }); await until(() => !Song.one, 1500); paint(); await z(100);
      // two songs that differ: one list, side by side by time, and the first change makes one of a copy
      {
        const list = () => document.querySelectorAll("#page [data-row]").length, slot = models[1].songSlot, put = async (i, rows) => { await machines[i].send({ op: "songClear", s: slot, force: true }); for (const [k, r] of rows.entries()) await machines[i].send({ op: "rowInsert", s: slot, i: k, row: r.kind ? Song.blank(i, r) : { ...Pages.newRow(0, models[i]), ...r } }); };
        await put(0, [{}, { repeats: 2 }, { start: 4, end: 12, tempo: 140 }, { mutes: [1, 2] }, { kind: "loop", target: 1, repeats: 1 }]);
        await put(1, [{ repeats: 1 }, { offset: 12, length: 4 }, { length: 8, repeats: 2 }, { kind: "loop", target: 0, repeats: 0 }]);
        await until(() => models[0].rows.length === 5 && models[1].rows.length === 4, 2000); paint(); await z(100);
        const sound = (rows, T) => [0, 1].map((i) => { const o = []; for (const s of Song.walk(i, rows ? rows[i] : undefined, T).spans) { const r = s.r, tps = Song.tps(i, r.pattern), L = Song.once(i, r); for (let q = s.t; q < s.end && o.length < T / 6; q += tps) o.push([r.pattern, (i ? r.offset : r.start) + ((q - s.t) % L) / tps, JSON.stringify(r.mutes)].join()); } return o.join(" "); });
        const T = Math.max(...[0, 1].map((i) => Song.walk(i).end)), was = sound(null, T), m = Song.merged(), docs = () => JSON.stringify(models.map((d) => d.d.songs[slot].rows)), kept = docs();
        out["songs that differ are one list, with no key for each"] = !Song.one && m.exact && list() === m.rows.length && !/Drum song|Synth song/.test(document.querySelector("#app").innerText) || JSON.stringify([m.exact, list(), m.rows.length]);
        Acts.row("1"); await z(60); out["a change asks first"] = U.sheet === "ask" && docs() === kept || U.sheet; Acts.close();
        Acts.row("1"); await z(60); await Acts.answer("-1"); await until(() => Song.one && U.sheet === "row", 4000);
        const now = sound(models.map((d) => d.rows), T);
        out["then a copy in an empty number is one song, which opens the row that was tapped"] = Song.one && U.sheet === "row" && S().row === 1 && all((d) => d.songSlot !== slot) || JSON.stringify([Song.one, U.sheet, models.map((d) => d.songSlot)]);
        out["it plays the same steps, rows and mutes on both"] = now.every((x, i) => x.startsWith(was[i])) || JSON.stringify([was, now]);
        out["and the two stay as they were"] = docs() === kept;
        Acts.close(); Acts.undo(); await until(() => !Beats.backing && all((d) => d.songSlot === slot), 3000); out["one Undo is back at the two"] = all((d) => d.songSlot === slot) && docs() === kept && !Song.one;
        await put(1, []); await until(() => !models[1].rows.length, 2000); await Acts.rowOf("0"); await until(() => Song.one, 2000);
        out["with nothing on one machine it asks nothing"] = Song.one && U.sheet !== "ask" && models[0].rows.length === 6 || JSON.stringify([U.sheet, models.map((d) => d.rows.length)]);
        const none = Array.from({ length: 24 }, (_, n) => n).find((n) => Song.free(0, n) && Song.free(1, n));
        Acts.songTab("rows"); Acts.play(); await until(() => all((d) => d.playing && d.songMode), 4000); out["Play on the Song page plays the song"] = all((d) => d.playing && d.songMode);
        await Acts.songTo(String(none)); out["another song can be opened while one plays"] = Song.one && all((d) => d.songSlot === none && !d.playing);
        await Acts.songTo(String(slot)); Acts.top("seq"); await z(60); await Song.mode(true); await until(() => all((d) => d.songMode), 2000); Acts.play(); await until(() => all((d) => d.playing && !d.songMode), 4000);
        out["Play on the other pages plays the pattern"] = all((d) => d.playing && !d.songMode); await transport(false); await until(() => all((d) => !d.playing), 2000);
      }
      // ready-made parts: hear, add, close, one Undo for each
      {
        const idle = () => until(() => !Parts.busy && !Beats.backing, 20000), used = () => models.map((d) => Array.from({ length: 128 }, (_, n) => n).filter((n) => !d.empty(n)).join()).join("|"), undos = () => [0, 1].map(Undos).join();
        const slot = models[0].songSlot; machTo(0); Acts.top("song"); Acts.songTab("rows"); await Acts.songTo(String(Array.from({ length: 24 }, (_, n) => n).find((n) => Song.free(0, n) && Song.free(1, n)))); await z(300); Acts.close();
        const was = used(), u0 = undos(), now0 = D().now, bpm0 = Math.round(D().bpm), s = Styles.list[0];
        Acts.styles(); await z(60); out["Styles: every style and its parts"] = document.querySelectorAll('#over [data-a="style"]').length === Styles.list.length && document.querySelectorAll('#over [data-a="partHear"]').length === Object.keys(s.parts).length;
        await Parts.hear("verse"); await idle(); out["a part is heard from an empty pattern, with its kit, at the style's tempo"] = await until(() => all((d) => d.playing && d.now === Parts.now.p && d.kitName.trim() === s.kit && Math.round(d.bpm) === s.bpm), 3000) && !Song.count || JSON.stringify(models.map((d) => [d.playing, d.now, d.kitName, d.bpm]));
        const p1 = Parts.now.p; await Parts.hear("chorus"); await idle(); out["the next one takes its place"] = Parts.now.p === p1 && all((d) => d.len === Styles.steps(s, "chorus"));
        Acts.close(); await z(50); await idle(); await until(() => undos() === u0 && all((d) => !d.playing), 4000); await z(300);
        out["closing takes back what was only heard"] = used() === was && undos() === u0 && all((d) => d.now === now0) && Math.round(D().bpm) === bpm0 || JSON.stringify([used(), was, undos(), u0, D().now, now0, D().bpm, bpm0]);
        Acts.styles(); await Parts.hear("verse"); await idle(); await Parts.add("verse"); await idle(); await Parts.add("fill"); await idle(); await Parts.add("verse"); await idle(); Acts.close(); await z(400);
        out["Add: rows on both, one kit for the parts, a part added twice is one pattern"] = Song.one && all((d) => d.rows.length === 3 && d.rows[0].pattern === d.rows[2].pattern && d.kitOf(d.rows[0].pattern) === d.kitOf(d.rows[1].pattern)) || JSON.stringify(models.map((d) => d.rows.map((r) => r.pattern)));
        for (let n = 0; n < 3; n++) { Acts.undo(); await z(100); await until(() => !Beats.backing, 6000); await z(300); }
        out["an Undo for each"] = used() === was && !Song.count && undos() === u0 || JSON.stringify([used(), was, undos(), u0]);
        Acts.styles(); Acts.style(Styles.list[2].id); await Parts.all(); await idle(); const l = Styles.list[2].song;
        out["a whole song in one tap"] = Song.one && U.sheet === "" && all((d) => d.rows.length === l.length && d.rows.every((r, k) => r.repeats + 1 === l[k][1] && Song.len(models.indexOf(d), r.pattern) === Styles.steps(Styles.list[2], l[k][0]))) || JSON.stringify(models.map((d) => d.rows.map((r) => [r.pattern, r.repeats])));
        Acts.undo(); await z(100); await until(() => !Beats.backing, 6000); await z(300); out["and one Undo takes it back"] = used() === was && !Song.count && undos() === u0 || JSON.stringify([used(), was, undos(), u0]);
        // places that hold old bytes, as the original's empty ones do; and a machine that refuses
        const junk = async () => {
          const ps = []; for (let p = D().now; ps.length < 5;) ps.push(p = Beats.freePattern([0, 1], p));
          const c0 = structuredClone(models[0].d.kits[Beats.freeKit(0)]), r = [];
          c0.name = "-"; c0.firmware.nameTail = [72, 65, 82, 68, 32, 75, 73, 84, 32, 79, 78, 69, 33]; r.push(await machines[0].send({ op: "set", kind: "kit", doc: c0, force: true }));
          for (const p of ps) for (const i of [0, 1]) { const d = structuredClone(models[i].d.patterns[p]); if (i) { d.firmware.chordNotes = [[4, "0705"], [382, "0102"]]; d.firmware.midiNotes = [[798, "0102"]]; d.firmware.lockRows = [[62 * 64 - 2, "0506"]]; d.tracks.forEach((x) => { x.transpose = 5; }); } else d.firmware.lockPoolHidden = [[4095, 3], [1, 4]]; r.push(await machines[i].send({ op: "set", kind: "pattern", doc: d, force: true })); }
          await z(300); return r.every((x) => x.ok) && models[0].d.kits[c0.slot].firmware.nameTail.length >= 13 && models[1].d.patterns[ps[0]].firmware.chordNotes.length > 1;
        };
        out["empty places with old bytes can be made"] = await junk(); const u1 = undos(), docs = () => JSON.stringify(models.map((d) => [d.d.patterns, d.d.kits])), d1 = docs();
        for (const [n, x] of Styles.list.entries()) {
          Acts.styles(); Acts.style(x.id); await Parts.hear("verse"); await idle(); const on = all((d) => d.playing && d.kitName.trim() === x.kit), flat = models[1].d.patterns[D().now].tracks.every((q) => !q.transpose); Acts.close(); await z(50); await idle(); await until(() => undos() === u1, 4000);
          Acts.styles(); await Parts.all(); await idle(); const rows = all((d) => d.rows.length === x.song.length); Acts.undo(); await z(100); await until(() => !Beats.backing, 6000); await z(300);
          out[x.name + " goes into empty places that hold old bytes, and out again"] = on && flat && rows && docs() === d1 || JSON.stringify([on, flat, rows, docs() === d1, Lcd.text]);
        }
        for (const bad of [0, 1]) for (const late of [0, 3]) {
          const m = machines[bad], send = m.send; let n = 0; m.send = function (c) { return c.op === "set" && c.kind === "pattern" && n++ >= late ? Promise.resolve({ ok: false, errors: ["no"] }) : send.call(this, c); };
          Acts.styles(); Acts.style("prog"); if (late) await Parts.all(); else await Parts.hear("verse"); await idle(); delete m.send; const lcd = Lcd.text; Acts.close(); await z(500); await idle();
          out[`${bad ? "the synths" : "the drums"} refuse ${late ? "in the middle of a song" : "a part"}: nothing stays on either machine`] = undos() === u1 && docs() === d1 && !Song.count && /NOTHING ADDED/.test(lcd) || JSON.stringify([undos(), u1, docs() === d1, Song.count, lcd]);
        }
        /* a changed kit is saved on the way: it is said, kept, and Undo still takes the change back */
        machTo(0); const v0 = D().val(0, 0), v1 = v0 === 77 ? 78 : 77; D().set(0, 0, v1); await until(() => D().edited, 1500); Acts.styles(); await Parts.hear("verse"); await idle(); const told = Lcd.text; Acts.close(); await z(50); await idle(); await z(500);
        const held = D().val(0, 0) === v1; Acts.undo(); await z(600); out["a changed kit is saved, the display says so, and Undo takes the change back"] = /DRUM KIT \d+ SAVED/.test(told) && held && D().val(0, 0) === v0 || JSON.stringify([told, held, D().val(0, 0), v0]);
        Parts.id = Styles.list[0].id; await Acts.songTo(String(slot));
      }
      // the words
      const words = [];
      for (const m of ["0", "1"]) for (const t of ["seq", "sound", "mix", "song"]) { machTo(m); Acts.top(t); await z(60); words.push(document.querySelector("#app").innerText, ...[...document.querySelectorAll("#app [aria-label]")].map((e) => e.getAttribute("aria-label"))); for (const x of ["pattern", "machine", "files", "global"]) { Acts.sheet(x); await z(60); words.push(document.querySelector("#app").innerText); Acts.close(); } }
      const odd = words.join("\n").match(/0x[0-9A-F]{2}|NOT VERIFIED|plug-in/i);
      out["no page speaks of plug-ins, codes or what is not verified"] = !odd || odd[0];
      out["a desk's long note fits the display"] = Words.short("Chained: the machine plays them in this order from the pattern end, and loops").length <= 46 && Words.short("Bank A (SysEx 0x59). The plug-in waits") === "Bank A" || Words.short("Bank A (SysEx 0x59). The plug-in waits");
      // the small points of the journey review
      Acts.close(); machTo(0); Acts.top("seq"); await z(150);
      {
        const p = Array.from({ length: 128 }, (_, n) => n).find((n) => all((d) => d.pattern(n) && d.empty(n))), k0 = Beats.freeKit(0), kept = models[0].kitOf(p), empty = models[1].empty;
        models[0].d.patterns[p].kit = k0; models[1].empty = function (n) { return n === p ? false : empty.call(this, n); };
        out["a kit whose pattern has steps on the other machine only is not free"] = Beats.freeKit(0) !== k0; delete models[1].empty; models[0].d.patterns[p].kit = kept;
      }
      out["a mark on many steps is said"] = StepWords.many("accent", 8, true) === "ACCENT ON 8 STEPS" && StepWords.many("accent", 8, false) === "ACCENT OFF 8 STEPS" && StepWords.many("trig", 8, true) === "8 STEPS ON" && StepWords.one("slide", 5, true) === "SLIDE 6 ON";
      { S().hold = 0; S().also = []; const had = D().marks(S().tr).swing.has(0); Acts.tool("swing"); await z(60); const a = Lcd.text; Acts.tool("swing"); await z(300); out["Swing says its amount, and where to change it"] = /^SWING \d+ %. MORE OR LESS: TAP THE TEMPO$/.test(had ? Lcd.text : a) || JSON.stringify([a, Lcd.text]); Acts.toolDone(); await z(100); }
      Acts.openStep(0); await z(60); Acts.at("-1"); await z(60); out["Done on a step goes back to the steps"] = U.top === "seq";
      Acts.edit("pattern"); await z(60); say("COPIED"); out["an open sheet shows what the display says"] = document.querySelector("#over .msg").innerText === "COPIED"; Acts.close();
      Acts.top("song"); Acts.songTab("pats"); await z(60); S().chain = null;
      { Acts.chain(); Acts.pat("0"); Acts.pat("0"); const l = [...S().chain]; Acts.pat("16"); out["a chain takes each pattern once and one bank"] = l.join() === "0" && S().chain.join() === "0"; S().chain = null; }
      Acts.songTab("rows"); S().row = 0; U.sheet = "row"; paint(); Acts.rowGrid(); await z(60);
      { const was = Pages.rowPattern(), to = was === 1 ? 0 : 1; document.querySelector(`#over [data-a="rowTo"][data-v="${to}"]`).click(); out["a song row's pattern is chosen in the grid"] = await until(() => Pages.rowPattern() === to, 2000) && U.sheet === "row" && Song.one; }
      Acts.close(); machTo(1); Acts.top("seq"); await z(200);
      let shown = !!document.querySelector(".roll .rn");
      for (const t of [0, 1]) { Acts.track("1." + t); await z(200); const r = document.querySelector("#page [data-roll]"), b = r.getBoundingClientRect(), l = D().notes(t); if (l.length && !l.some((q) => { const x = Pages.KEYS + q.s * Pages.SW - r.scrollLeft, y = (Pages.TOP - q.n) * 28 - r.scrollTop; return x >= 0 && x < b.width && y > -28 && y < b.height; })) shown = false; }
      out["the roll shows notes of the track, and counts the steps"] = shown;
      Acts.sheet("machine"); Acts.soundTab("machines"); await z(100);
      out["the Monomachine's machines say what they are"] = /Noise/.test(document.querySelector("#over").innerText); Acts.close();
      // levels in Mix, what stands apart, a track without a sound, sound as a file
      machTo(0); Acts.top("mix"); Acts.mixTab("levels"); await Sync.run({ op: "play", force: true });
      out["Mix shows how loud a track is"] = await until(() => [...document.querySelectorAll("#page [data-mt]")].some((e) => +e.style.getPropertyValue("--l") > .3), 6000);
      padsTo(); await z(300);
      out["and asks for nothing once it is left"] = !Meters.on;
      out["value names in full"] = /[a-z] /.test(models[1].full(0, 8 + 4) + " ") && models[1].full(0, 9) === "Hold time" || models[1].full(0, 9);
      { const o = { ...Wav.o }; Acts.sheet("wav"); Acts.wavWhat("pattern"); Acts.wavTimes("1"); Acts.wavApart("0"); await Acts.wavMake() ; await until(() => !Wav.at, 60000); await z(50);
        const f = Wav.made && Wav.made[0]; out["the pattern as a WAV while it plays"] = !!f && /BPM\.wav$/.test(f.name) && f.bytes.length > 1e5 && D().playing && !!document.querySelector('#over [data-a="wavShare"]') || Wav.bad || "none";
        Wav.make(); await z(200); Acts.wavStop(); await z(300); out["given up, no file"] = !Wav.at && !Wav.made && !Wav.bad; U.wav = o; Acts.close(); }
      await Sync.run({ op: "stop" });
      { Acts.sheet("wav"); Acts.wavWhat("pattern"); await Wav.make(); await z(50); const fresh = !Wav.old, key = () => document.querySelector("#over .keys .on").dataset.a, a = key(); D().mark("trig", 3, 1, true); await until(() => Wav.old, 3000); paint(); await z(60);
        out["a file from before the last change says so, and Export is back"] = fresh && a === "wavShare" && Wav.old && key() === "wavMake" || JSON.stringify([fresh, a, Wav.old, key()]); Acts.close(); await Acts.undo(); }
      { Acts.top("mix"); Acts.mixTab("mutes"); const before = JSON.stringify([0, 1].map((i) => models[i].M.mutes || models[i].M.desk.mutes)); Acts.soloKey(); Mutes.tap ? 0 : 0; Mutes.alone("0.0", true); await z(900); Acts.top("sound"); await z(300);
        const on = !!document.querySelector("#tabs .so") && machines[1].quiet && Mutes.silent(0, 1) && !models[0].muted(1) && !Mutes.silent(0, 0); Acts.top("mix"); Acts.soloKey(); await z(900);
        out["a solo stays while its sound is shaped, and ends with its key"] = on && !Mutes.solo.size && !machines[1].quiet && !models[0].muted(1) && !document.querySelector("#tabs .so") && !models[1].muted(0) || JSON.stringify([on, before]); Acts.mixTab("levels"); }
      { const list = (f) => Array.from({ length: 16 }, (_, t) => t).filter(f).join(), own = () => list((t) => models[0].muted(t)), dead = () => list((t) => Mutes.silent(0, t)), rest = list((t) => t > 0);
        Acts.soloKey(); Mutes.alone("0.0", true); await z(800); Acts.muteT("0.2"); await z(900);
        out["M under a solo changes only the own mutes"] = own() === "2" && dead() === rest || JSON.stringify([own(), dead()]);
        const kept = machines[0].kept.setup.solo; out["the project has the solo as the computer's page writes it"] = !!kept && kept.tracks.join() === "0" || JSON.stringify(kept || null);
        await models[0].mute(5, true); await z(800); out["a mute that a song's row brings leaves the solo alone"] = own() === "2,5" && dead() === rest; await models[0].mute(5, false);
        { const dim = [], dark = (q) => document.querySelectorAll("#page " + q).length, k = Mutes.solo.size; for (const m of ["0", "1"]) { machTo(m); await z(200); padsTo(); S().way = "pads"; paint(); await z(60); if (m === "0") dim.push(dark(".pad.mute")); Acts.top("seq"); await z(60); dim.push(dark(".tk.mute")); Acts.top("mix"); Acts.mixTab("levels"); await z(60); dim.push(dark(".lev .off")); }
          machTo(0); await z(200); out["what a solo silences looks silent on Play, in the Sequencer and in Mix"] = (() => { const n = Tracks.list.length - 1; return k === 1 && dim.join() === [Tracks.of(0).length - 1, n, n, n, n].join(); })() || JSON.stringify([k, dim]); Acts.mixTab("mutes"); }
        Mutes.forget(); await z(300); Mutes.take(machines[0], { tracks: [0] }); await z(300); out["a project's solo is taken up"] = U.soloKey && machines[1].quiet && dead() === rest;
        Acts.soloKey(); await z(900); out["and leaves its own mutes"] = own() === "2" && dead() === "2" && !machines[1].quiet; await models[0].mute(2, false); await z(300); }
      { for (let t = 6; t < 16; t++) await models[1].mute(t, true); await z(800); Acts.allOn(); await z(900);
        out["All on reaches the Monomachine's empty tracks too"] = !Array.from({ length: 16 }, (_, t) => t).some((t) => models[1].muted(t)); }
      { const [a, b] = [0, 1]; for (const m of machines) await m.send({ op: "saveKit" }); await z(600); if (!D().rows.length) await Song.add(a); await z(300);
        await Song.mode(true); await until(() => all((d) => d.songMode), 2000); await Sync.run({ op: "play", force: true }); await z(500); Acts.pat(String(b)); await z(600);
        const said = Lcd.text; out["a pattern tapped while the song is on comes, and the song ends"] = await until(() => all((d) => !d.songMode && d.now === b), 9000) && /^SONG OFF/.test(said) || JSON.stringify([said, U.sheet, models.map((d) => [d.songMode, d.now])]); await Sync.run({ op: "stop" }); await z(300); }
      { const was = localStorage.getItem("mdmm-phone"); U.quiet = [false, true]; U.wav = { times: 8 }; Choices.save(); U.quiet = [false, false]; U.wav = null; Choices.load(); out["the WAV choice and the silenced machine are kept"] = U.quiet[1] && Wav.o.times === 8 && Wav.o.ends.song === "ring"; localStorage.setItem("mdmm-phone", was); U.quiet = [false, false]; U.wav = null; Choices.load(); }
      { const l = D().machine; D().machine = () => "GND-EMPTY"; D().noteOn(6, 1, 48); out["a track without a sound says so"] = Lcd.text === "NO SOUND ON TRACK 7. TAP SOUND" || Lcd.text; delete D().machine; }
      { U.sync = false; const p = D().now === 2 ? 1 : 2; D().picked = { p: D().now, at: 0 }; const t = models[1].now; await mc().send({ op: "selectPattern", p, force: true }).catch(() => 0); await until(() => D().now === p, 3000); U.sync = true; paint(); await z(2600);
        out["machines on different patterns are named"] = models[0].now === models[1].now || /^MD \w\d\d {2}MM/.test(Apart.text) || JSON.stringify([Apart.text, models.map((d) => [d.now, d.chosen, d.ahead])]); D().picked = null; }
      { await transport(false); const was = models.map((d) => d.d.patterns[0].length); await machines[0].send({ op: "length", p: 0, v: 16 }); await machines[1].send({ op: "length", p: 0, v: 64 });
        for (const m of machines) for (const p of [20, 21]) await m.send({ op: "length", p, v: 16 });
        await Sync.pattern(1, true); await until(() => all((d) => d.now === 1), 2000); await Sync.pattern(0, true); await until(() => all((d) => d.now === 0), 2000); const kept = machines.map((m) => m.keptPattern(0)).join(); out["the chosen pattern is kept at once"] = kept === "0,0" || kept;
        await Sync.run({ op: "play", force: true }); await z(2600); S().chain = [20, 21]; Acts.chain(); let alone = 0; const t0 = performance.now(), iv = setInterval(() => { if (models[0].now >= 20 && models[1].now < 20) alone ||= performance.now(); else if (alone > 1) { alone = performance.now() - alone; alone = alone < 1200 ? 1 : 0.5; } }, 5);
        const met = await until(() => all((d) => d.now === 20), 12000); await z(50); clearInterval(iv); out["a chain chosen while patterns of different length play starts on both at once"] = met && alone !== 0.5 && performance.now() - t0 > 2500 || JSON.stringify([met, alone]);
        /* Stop and Play: from the first pattern on both, and on through the chain */
        const again = async () => { await transport(true); const from = models.map((d) => d.now).join(); return from === "20,20" && await until(() => all((d) => d.chain && d.playing && d.now === 21), 5000) && await until(() => all((d) => d.now === 20), 5000) || JSON.stringify([from, models.map((d) => [d.now, d.chain, d.playing])]); };
        await z(1900); await transport(false); await z(500); out["Play after Stop starts the chain again on both"] = await again();
        const at = []; for (let i = 0; i < 3; i++) { const p = 21 - (i & 1); await until(() => models[0].now === p, 4000); const t = performance.now(); await until(() => models[1].now === p, 4000); at.push(Math.round(performance.now() - t)); } out["the Monomachine's number comes with the pattern"] = at.every((t) => t < 700) || at.join();
        await Sync.pattern(0, true); await until(() => all((d) => d.now === 0), 9000); await z(600); S().chain = [20, 21]; Acts.top("song"); Acts.songTab("pats"); Acts.chain(); await z(250);
        const seen = []; for (const m of ["0", "1"]) { machTo(m); S().bank = 1; paint(); await z(60); seen.push([...document.querySelectorAll("#page .or")].map((e) => e.textContent).join(""), !!document.querySelector('#page [data-a="chain"].lit')); } out["a waiting chain shows on both sides"] = !!Sync.wait && seen.join() === "12,true,12,true" || JSON.stringify([!!Sync.wait, seen]);
        await transport(false); await z(400); out["Play after a Stop while the chain waits starts it on both"] = await again(); machTo(0);
        await transport(false); await Song.mode(false); await z(300); const off = models.map((d) => !d.chain); if (!D().rows.length) await Song.add(0);
        S().chain = [20, 21]; Acts.chain(); await until(() => all((d) => d.chain && d.playing), 4000); await transport(false); await z(300); await Song.mode(true); await until(() => all((d) => d.songMode), 2000); await Song.mode(false); await z(500);
        off.push(...models.map((d) => !d.chain && !d.songMode)); out["Loop the pattern ends a chain on both, also behind a song"] = off.every(Boolean) || off.join();
        S().chain = [20, 21]; Acts.chain(); await until(() => all((d) => d.chain && d.playing), 4000); await transport(false); await z(300); await Song.mode(true); await until(() => all((d) => d.songMode), 2000); await Sync.pattern(0, true); await z(700);
        out["and so does a pattern tapped while the song is on"] = all((d) => !d.chain && !d.songMode && d.now === 0) || JSON.stringify(models.map((d) => [d.now, d.chain, d.songMode]));
        await Sync.unchain(); for (const [i, m] of machines.entries()) await m.send({ op: "length", p: 0, v: was[i] }); await Sync.pattern(0, true); await z(500); }
      /* Undo while recording: a step for each round, and never out of the take */
      for (const i of [0, 1]) {
        machTo(String(i)); await z(300); await transport(false); const d = models[i], was = d.d.patterns[0].length; for (const m of machines) await m.send({ op: "length", p: 0, v: 16 }); await Sync.pattern(0, true); await z(300);
        const T = Array.from({ length: 16 }, (_, t) => t).filter((t) => !d.marks(t).trig.size).slice(0, 3), has = () => T.map((t) => d.marks(t).trig.size).join(), start = has(); S().rec = true; U.count = U.first = false; const u0 = Undos(i);
        const put = (t) => i ? d.putNote(t, nearStep().s, [48], 1, Take.id()) : hit(t, .5), stepIs = (n) => until(() => d.playing && d.step === n, 4000);
        await transport(true, true); await stepIs(3); put(T[0]); await stepIs(6); put(T[0]);
        await stepIs(4); put(T[1]); await stepIs(9); put(T[1]); await stepIs(15); await z(stepMs(d) * .75); put(T[2]); await stepIs(5); put(T[2]); await z(300);
        const all = has(), seen = [Undos(i) - u0], word = []; for (let k = 0; k < 4; k++) { Acts.undo(); await z(450); seen.push(has()); word.push(Lcd.text); }
        const a = start.split(",").map(Number), more = (l) => l.map((x, k) => a[k] + x).join();
        out[`each Undo takes one round of a recording, ${NAMES[i]}`] = seen.join("|") === ["3", more([2, 2, 0]), more([2, 0, 0]), start, start].join("|") && word[3] === "NOTHING MORE IN THIS TAKE" && all === more([2, 2, 2]) || JSON.stringify([start, all, seen, word]);
        put(T[0]); await z(400); const one = Undos(i) - u0; S().rec = false; Take.watch(); Acts.undo(); await z(400); out[`after it Undo goes on, ${NAMES[i]}`] = one === 1 && has() === start && !machines[i].taking || JSON.stringify([one, has()]);
        await transport(false); for (const m of machines) await m.send({ op: "length", p: 0, v: was }); await z(200);
      }
      { machTo(0); await z(300); const d = models[0], was = d.d.patterns[0].length; for (const m of machines) await m.send({ op: "length", p: 0, v: 16 }); await Sync.pattern(0, true); await z(300);
        const t = Array.from({ length: 16 }, (_, x) => x).find((x) => !d.marks(x).trig.size), g = mc().gesture(); for (const s of [0, 4, 8, 12]) d.mark("trig", t, s, true, g); S().tr = t; S().rec = true; await z(300);
        const u0 = Undos(0), el = document.createElement("i"); await transport(true, true); await until(() => d.playing && d.step === 10, 4000); const p = G.erase.down({}, el); await z(2600); G.erase.up({}, p); await z(300);
        const left = d.marks(t).trig.size, n = Undos(0) - u0; Acts.undo(); await z(500); out["one press of Erase is one Undo, over the end of a round too"] = left === 0 && n === 1 && d.marks(t).trig.size === 4 || JSON.stringify([left, n, d.marks(t).trig.size]);
        await transport(false); S().rec = false; Take.watch(); await Sync.pattern(1, true); await until(() => all((x) => x.now === 1), 3000); await z(300); Acts.undo(); await z(400); const far = Lcd.text; Acts.redo(); await z(400); out["Undo names a pattern that isn't on the screen"] = /^UNDONE IN A01: /.test(far) && /^AGAIN IN A01: /.test(Lcd.text) || JSON.stringify([far, Lcd.text]);
        await Sync.pattern(0, true); for (const m of machines) await m.send({ op: "length", p: 0, v: was }); await z(300); }
      { const look = async (i) => { machTo(String(i)); await z(80); return [document.querySelector("#app").classList.contains("lt"), getComputedStyle(document.querySelector("#app")).backgroundColor].join(); };
        const DK = "false,rgb(25, 26, 25)", LT = "true,rgb(220, 221, 217)", had = Look.names.map(([k]) => localStorage.getItem(k)); Look.names.forEach(([k]) => localStorage.removeItem(k)); Look.load(); paint();
        const first = [await look(0), await look(1)].join("|"); document.querySelector('#top [data-a="look"]').click(); const dark = [await look(0), await look(1), localStorage.getItem("mddesk.plate"), localStorage.getItem("mmeditor.plate")].join("|"); document.querySelector('#top [data-a="look"]').click(); Look.now = [null, null]; Look.load(); const light = [await look(0), await look(1), localStorage.getItem("mddesk.plate"), localStorage.getItem("mmeditor.plate")].join("|");
        out["one key makes both machines dark or light, and it is remembered"] = first === LT + "|" + LT && dark === [DK, DK, "mk2", "mk2d"].join("|") && light === [LT, LT, "mk1", "mk2"].join("|") || JSON.stringify([first, dark, light]);
        Look.names.forEach(([k], i) => had[i] == null ? localStorage.removeItem(k) : localStorage.setItem(k, had[i])); Look.load(); paint(); }
      /* the Monomachine's two sounds (phoneLayers.js) */
      { machTo(1); Acts.close(); Acts.top("sound"); await z(100); const d = D(), t = S().tr, was = Layers.data(), u = Undos(1), find = (n) => Layers.list.find((s) => s.name === n), back = async () => { while (Undos(1) > u) { mc().send({ op: "undo" }); const n = Undos(1); for (let i = 0; i < 50 && Undos(1) === n; i++) await z(20); } };
        await Layers.choose(find("SLOW HARBOUR")); await Layers.choose(find("TIDE CLOCK")); await z(200); const [now, u1] = [Layers.now(""), Undos(1)];
        out["a finished sound sets both sounds, is known by its values, and two tries are one step"] = now.same && now.x.name === "TIDE CLOCK" && Layers.on() && u1 === u + 1 || JSON.stringify([now, u1 - u]);
        d.set(16 + t, 57, 100, mc().gesture()); mc().flush(); await z(250); const a = Layers.data().slice(0, 114); Acts.side("b"); await Layers.step(1); await z(200);
        out["BLEND is kept, B changes alone and the name says it"] = d.val(16 + t, 57) === 100 && Layers.data().slice(0, 114) === a && Layers.t === 16 + t && Layers.label("").name !== "TIDE CLOCK" && !Layers.label("b").changed || JSON.stringify([d.val(16 + t, 57), Layers.t, Layers.label("")]);
        const v = d.val(16 + t, 63); Acts.side(""); await Acts.overRoll(); await z(200); out["the dice leaves the voices"] = d.val(16 + t, 63) === v; await back(); await z(200);
        out["and all of it can be undone"] = Layers.data() === was;
        await Layers.choose(find("SLOW HARBOUR")); await z(200); const kept = Layers.data(), k = Undos(1); Acts.sheet("machine"); await Layers.choose(find("TIDE CLOCK")); await z(200); await Acts.soundBack(); await z(300);
        out["Put back leaves no empty step"] = Layers.data() === kept && Undos(1) === k || JSON.stringify([Layers.data() === kept, Undos(1) - k]); Acts.close(); Acts.sheet("machine"); await Layers.choose(find("TIDE CLOCK")); d.set(16 + t, 57, 9, mc().gesture()); mc().flush(); await z(250); await Acts.soundBack(); await z(300);
        out["also after another change it brings the sound back"] = Layers.data() === kept; Acts.close(); await back(); await z(200);
        const T = 11, n0 = Undos(1); d.putNote(T, 0, [48, 52, 55], 4, mc().gesture()); await z(400); out["a written chord gets its voices, in one step"] = d.val(16 + T, 63) === 2 && d.notes(T).length === 3 && Undos(1) === n0 + 1 || JSON.stringify([d.val(16 + T, 63), Undos(1) - n0]); await back(); }
      machTo(0); padsTo();
      return out;
    });
    for (const [n, ok] of Object.entries(news)) ck(n, ok === true, ok === true ? "" : ok);
    {
      /* a sample of one's own (phoneSampler.js); the browser's pretended microphone beeps every second */
      const go = (ms) => p.waitForFunction(() => !Mic.state || Mic.state === "on", null, { timeout: ms });
      await ev(async () => { Acts.close(); machTo(0); stepsTo(); if (!D().playing) await transport(true); Acts.sheet("add"); });
      await w(300);
      await tap('#over [data-a="mic"]'); await w(200);
      await tap('[data-a="micStart"]'); await p.waitForFunction(() => Mic.state === "on", null, { timeout: 8000 });
      ck("Record: the beat stops and the machines' sound stands still", await ev(() => !models.some((d) => d.playing) && Sound.state === "suspended"));
      await w(2600);
      ck("it counts and shows how loud it is", await ev(() => +$("#mictime").textContent > 1.5 && Mic.level > .01), await ev(() => $("#mictime").textContent + " " + Mic.level));
      await tap('[data-a="micStop"]'); await go(5000); await w(300);
      ck("Stop: a take with its silence left out, and the sound is back", await ev(() => { const t = Mic.take; return !!t && t.to - t.from > 400 && t.to - t.from < t.pcm.length && /^REC\d$/.test(t.name) && Sound.state === "running"; }), await ev(() => JSON.stringify([Mic.bad, Mic.take && [Mic.take.from, Mic.take.to, Mic.take.pcm.length], Sound.state])));
      await p.screenshot({ path: SHOTS + "phone-record.png" });
      const end = await ev(() => { const r = $(".trim").getBoundingClientRect(), t = Mic.take; t.to = t.pcm.length; t.from = 0; paint(); return [r.right, r.top + 40, r.width, t.to]; });
      await w(100);
      await T("touchStart", [[end[0] - 2, end[1]]]); for (let i = 1; i <= 6; i++) { await T("touchMove", [[end[0] - 2 - i * end[2] / 12, end[1]]]); await w(20); } await T("touchEnd", []); await w(200);
      ck("its end goes with the finger", await ev((n) => Math.abs(Mic.take.to / n - .5) < .04 && Mic.take.from === 0, end[3]), await ev(() => Mic.take.to));
      const was = await ev(() => { const s = Mic.slots(), t = Mic.to.track; return { slot: Mic.to.slot, free: s[Mic.to.slot].empty, used: s.filter((x) => !x.empty).length, t, name: D().machine(t), undo: Undos(0) }; });
      await tap('[data-a="micPut"]'); await go(20000); await w(600);
      ck("Use: into a free slot and on the track, heard, in one step", await ev((a) => { const d = models[0], x = d.d.samples.rom[a.slot]; return a.free && !x.empty && d.d.samples.rom.filter((y) => !y.empty).length === a.used + 1 && !U.sheet && S().tr === a.t && d.machine(a.t) === "ROM-" + String(a.slot + 1).padStart(2, "0") && d.title(a.t) === x.name.trim() && Undos(0) === a.undo + 1; }, was), await ev(() => JSON.stringify([Mic.bad, U.sheet, S().tr, models[0].title(S().tr), Undos(0)])) + JSON.stringify(was));
      await ev(() => Acts.undo()); await w(500);
      ck("Undo: the track's sound before; the sample stays in its slot", await ev((a) => models[0].machine(a.t) === a.name && !models[0].d.samples.rom[a.slot].empty, was));
      await ev((a) => { Mic.take = { pcm: new Float32Array(9000).fill(.5), name: "NEXT", from: 0, to: 9000, view: [0, 9000] }; Mic.open({ slot: a.slot }); }, was); await w(200);
      await tap('[data-a="micPut"]'); await w(300);
      ck("a slot in use asks first; Cancel leaves it and the take", await ev(() => U.sheet === "ask" && /Replace/.test(U.ask.title)));
      await tap('.sheet [data-a="close"]');
      ck("and comes back to the take", await ev((a) => U.sheet === "mic" && Mic.take.name === "NEXT" && models[0].d.samples.rom[a.slot].name.trim() !== "NEXT", was));
      ck("no microphone allowed: it says what to do, and the sound is back", await ev(async () => { const m = navigator.mediaDevices, k = m.getUserMedia; m.getUserMedia = () => Promise.reject(new DOMException("", "NotAllowedError")); Mic.take = null; await Mic.start(); delete m.getUserMedia; if (m.getUserMedia !== k) m.getUserMedia = k; await new Promise((r) => setTimeout(r, 300)); return /not allowed/.test(Mic.bad) && !Mic.state && Sound.state === "running"; }));
      await ev(() => { Mic.bad = ""; Acts.close(); });
      ck("no empty track: the recording is offered a track that plays nothing, if there is one", await ev(() => { const n = (t) => D().marks(t).trig.size * 2 + (Tracks.played(0) >> t & 1), t = Mic.spare(); return Array.from({ length: 16 }, (_, x) => x).every((x) => n(x) >= n(t)); }));
      const slot = () => ev((n) => JSON.stringify(models[0].d.samples.rom[n]), was.slot), full = await slot();
      await ev((n) => { Acts.page("sampler"); Acts.slot(n); }, was.slot); await w(300);
      await tap('[data-a="smErase"]'); await p.waitForFunction((n) => models[0].d.samples.rom[n].empty, was.slot, { timeout: 15000 }).catch(() => {}); await w(300);
      ck("Erase: the slot is empty", await ev((n) => models[0].d.samples.rom[n].empty, was.slot), await ev(() => Lcd.text));
      await tap('[data-a="smUndo"]'); await p.waitForFunction((n) => !models[0].d.samples.rom[n].empty, was.slot, { timeout: 15000 }).catch(() => {}); await w(300);
      ck("its Undo brings the very sample back", (await slot()) === full);
      await ev(() => { Acts.close(); Acts.top("seq"); });
    }
    {
      /* Undo after the page was closed (phonePast.js) */
      const sum = (q) => q.evaluate(() => JSON.stringify(models.map((d) => [d.d.patterns[d.pat], d.d.workingKit.doc]))), all = (q) => q.waitForFunction(() => models.every((d, i) => Object.keys(d.d.patterns).length >= 128 && Object.keys(d.d.kits).length >= (i ? 128 : 64)), null, { timeout: 60000 });
      await ev(async () => { await transport(false); Past.clear(); }); await w(800);
      const s0 = await sum(p), s = await ev(() => [...Array(16).keys()].find((n) => !models[0].marks(12).trig.has(n)));
      await ev((n) => models[0].mark("trig", 12, n, true), s); await w(600); const s1 = await sum(p);
      await ev(() => models[1].set(0, 8, models[1].val(0, 8) === 77 ? 50 : 77, 0)); await w(600); const s2 = await sum(p);
      await w(6500); await p.close();
      const q = await open(""), un = async (a) => { await q.evaluate((x) => Acts[x](), a); await q.waitForTimeout(1000); return sum(q); }; await all(q); await q.waitForTimeout(1500);
      ck("closed and opened: the work is the same", (await sum(q)) === s2);
      ck("Undo takes back what was done before, one step each", (await un("undo")) === s1 && (await un("undo")) === s0, await q.evaluate(() => Lcd.text));
      ck("and Redo does it again", (await un("redo")) === s1 && (await un("redo")) === s2, await q.evaluate(() => Lcd.text));
      await q.evaluate(() => { const e = Past.steps[Past.steps.length - 1]; e.changes[0].after = { ...e.changes[0].after, other: 1 }; });
      ck("work that is not as the step left it is not touched", (await un("undo")) === s2 && (await q.evaluate(() => Lcd.text)) === "NOTHING TO UNDO", await q.evaluate(() => Lcd.text));
    }
  } catch (e) {
    ck("the test ran to its end", false, String(e.stack).slice(0, 600));
    await p.screenshot({ path: SHOTS + "phone-fail.png" });
  }
  ck(
    "no errors in the page",
    !log.length,
    [...new Set(log)].slice(0, 12).join("\n"),
  );
  console.log(bad ? bad + " failed" : "all passed");
  await b.close();
  process.exit(bad ? 1 : 0);
})();
