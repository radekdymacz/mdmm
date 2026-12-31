/* A phone gets its own page with both machines (/play/app/phone), from every /play/ address. */
(function () {
  "use strict";
  window.mdmmPhonePage = function () { return "/play/app/phone" + (/^#m[dm]$/.test(location.hash) ? location.hash : /monomachine/.test(location.pathname) ? "#mm" : /machinedrum/.test(location.pathname) ? "#md" : ""); };
  /* a touch screen of phone size; some phones say their first pointer is a pen or a mouse, so any touch counts, or the phone's own name */
  var touch = window.matchMedia && matchMedia("(any-pointer: coarse)").matches || navigator.maxTouchPoints > 0;
  var named = /iPhone|iPod|Android.+Mobile/.test(navigator.userAgent);
  if (!named && !(touch && Math.min(screen.width, screen.height) < 600)) return;
  window.mdmmPhone = true;
  location.replace(mdmmPhonePage());
})();

/* The page around the editors (/play/; /play/machinedrum/ and /play/monomachine/ open that one, as do #md and #mm). Both are
   one large file with its own MD / MM switch, so it goes into a frame, with a loading line until it is there. A window too small for it loads nothing and offers the phone version first. */
(function () {
  "use strict";
  var MIN = 900;	/* the editor's own layout is 1280 wide and shrinks to fit: under this its text is too small to use */
  if (window.mdmmPhone || !document.getElementById("stage")) return;
  var stage = document.getElementById("stage"), wait = document.getElementById("wait"), small = document.getElementById("small");
  var tabs = document.getElementById("tabs"), frame = null, anyway = false, slow = 0, shown = 0;

  function load() {
    frame = document.createElement("iframe");
    frame.title = stage.dataset.name;
    frame.allow = "midi; microphone; autoplay; fullscreen; clipboard-read; clipboard-write";
    frame.addEventListener("load", function () {
      clearTimeout(slow);
      var ok = false;
      try { ok = !!frame.contentWindow.Pair; } catch (e) {}
      if (!ok) { fail(); return; }
      frame.contentWindow.postMessage({ mdmm: "bar", on: false }, location.origin);	/* the tabs stand in this page's bar */
      shown = setTimeout(show, 200);	/* a page without tabs of its own does not answer */
    });
    frame.src = /^#m[dm]$/.test(location.hash) ? stage.dataset.app.split("#")[0] + location.hash : stage.dataset.app;
    stage.appendChild(frame);
    slow = setTimeout(function () { document.getElementById("waitnote").textContent = "Still loading. A slow connection can take a minute."; }, 12000);
  }
  function show() {
    clearTimeout(shown);
    if (frame.classList.contains("on")) return;
    wait.hidden = true;
    frame.classList.add("on");
    frame.focus();	/* the editor's keys work at once */
  }

  /* A dark editor (its paper is a dark colour): the bar goes darker and the tab in front gets a red line, or the two look the same. */
  function isDark(colour) {
    var probe = document.createElement("canvas").getContext("2d");
    probe.fillStyle = colour; probe.fillRect(0, 0, 1, 1);
    var c = probe.getImageData(0, 0, 1, 1).data;
    return c[0] * 0.3 + c[1] * 0.59 + c[2] * 0.11 < 100;
  }

  /* Light or dark: one choice for the site and both editors, kept under the site's own name (mdmm.theme). The editors also have
     plates of their own in their menus, so the site's choice goes to them only when it is new (mdmm.play: the last one they got). */
  var look = document.createElement("button"), inDark = null;
  look.type = "button"; look.className = "themebtn"; look.hidden = true;
  look.innerHTML = '<svg viewBox="0 0 16 16" aria-hidden="true"><circle cx="8" cy="8" r="6.5" fill="none" stroke="currentColor" stroke-width="1.5"/><path d="M8 1.5a6.5 6.5 0 0 1 0 13z" fill="currentColor"/></svg>';
  tabs.parentNode.appendChild(look);
  function kept(k, v) { try { if (v === undefined) return localStorage.getItem(k); localStorage.setItem(k, v); } catch (e) {} return null; }
  function setLook(dark, m) {
    if (m && typeof m.dark === "boolean") frame.contentWindow.postMessage({ mdmm: "look", dark: dark }, location.origin);
    else {
      var f = frame.contentWindow.document.querySelectorAll("iframe");
      if (f.length < 2 || typeof f[0].contentWindow.setPlate !== "function" || typeof f[1].contentWindow.setPlate !== "function") return;
      f[0].contentWindow.setPlate(dark ? "mk2" : "mk1");	/* MD */
      f[1].contentWindow.setPlate(dark ? "mk2d" : "mk2");	/* MM */
    }
    kept("mdmm.play", dark ? "dark" : "light");
  }
  var last = null;
  look.addEventListener("click", function () { var d = !inDark; kept("mdmm.theme", d ? "dark" : "light"); setLook(d, last); frame.focus(); });
  function looks(m, dark) {
    last = m;
    if (!Array.isArray(m.looks) || !m.looks[0] || !m.looks[1]) return;	/* not up yet */
    var first = look.hidden, want = kept("mdmm.theme");
    inDark = dark; look.hidden = false;
    look.title = "Switch to the " + (dark ? "light" : "dark") + " look"; look.setAttribute("aria-label", look.title);
    if (first && want && want !== kept("mdmm.play")) setLook(want === "dark", m);
  }

  /* The two tabs: the editors' page says their names, which is in front and which plays, and changes them when asked. */
  window.addEventListener("message", function (e) {
    var m = e.data;
    if (!frame || e.source !== frame.contentWindow || e.origin !== location.origin || !m || m.mdmm !== "tabs" || !Array.isArray(m.names)) return;
    var paint = Array.isArray(m.looks) && m.looks[m.front], dark = typeof m.dark === "boolean" ? m.dark : !!(paint && paint.paper && isDark(paint.paper));
    tabs.parentNode.classList.toggle("dark", dark);
    looks(m, dark);
    m.names.forEach(function (name, i) {
      name = ["MD Editor", "MM Editor"][i] || name;
      var b = tabs.children[i];
      if (!b) {
        b = document.createElement("button");
        b.type = "button"; b.setAttribute("role", "tab"); b.appendChild(document.createElement("i"));
        b.appendChild(document.createElement("span"));
        b.addEventListener("click", function () { frame.contentWindow.postMessage({ mdmm: "show", side: i }, location.origin); frame.focus(); });
        tabs.appendChild(b);
      }
      var plays = Array.isArray(m.playing) ? !!m.playing[i] : !!m.playing;
      b.lastChild.textContent = name;
      b.setAttribute("aria-selected", String(i === m.front));
      b.classList.toggle("plays", plays);
      b.style.background = paint && i === m.front ? paint.paper : "";	/* the tab in front has the colours of its editor */
      b.style.color = paint && i === m.front ? paint.ink : "";
      b.title = plays ? name + ", playing" : name;
    });
    tabs.hidden = false;
    show();
  });

  function fail() {
    wait.classList.add("bad");
    wait.querySelector("b").textContent = "The editors did not load.";
    var again = document.createElement("a");
    again.href = location.pathname; again.textContent = "Try again";
    document.getElementById("waitnote").replaceChildren(again);
  }
  document.getElementById("phonepage").href = mdmmPhonePage();
  function fit() {
    var tooSmall = !frame && !anyway && window.innerWidth < MIN;	/* an open editor stays open */
    small.hidden = !tooSmall;
    wait.hidden = tooSmall || !!frame && frame.classList.contains("on");
    if (!tooSmall && !frame) load();
  }
  document.getElementById("anyway").addEventListener("click", function () { anyway = true; fit(); });
  window.addEventListener("resize", fit);
  fit();
})();
