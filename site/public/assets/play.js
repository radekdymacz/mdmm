/* A phone gets its own page with both machines (/play/app/phone), from every /play/ address. */
(function () {
  "use strict";
  if (!window.matchMedia || !matchMedia("(pointer: coarse)").matches || Math.min(screen.width, screen.height) >= 600) return;
  window.mdmmPhone = true;
  location.replace("/play/app/phone" + (/^#m[dm]$/.test(location.hash) ? location.hash : /monomachine/.test(location.pathname) ? "#mm" : /machinedrum/.test(location.pathname) ? "#md" : ""));
})();

/* The page around the editors (/play/; /play/machinedrum/ and /play/monomachine/ open that one, as do #md and #mm). Both are
   one large file with its own MD / MM switch, so it goes into a frame, with a loading line until it is there. A window too small for it says so first and loads nothing. */
(function () {
  "use strict";
  var MIN = 900;	/* the editor's own layout is 1280 wide and shrinks to fit: under this its text is too small to use */
  if (window.mdmmPhone || !document.getElementById("stage")) return;
  var stage = document.getElementById("stage"), wait = document.getElementById("wait"), small = document.getElementById("small");
  var frame = null, anyway = false, slow = 0;

  function load() {
    frame = document.createElement("iframe");
    frame.title = stage.dataset.name;
    frame.allow = "midi; microphone; autoplay; fullscreen; clipboard-read; clipboard-write";
    frame.addEventListener("load", function () {
      clearTimeout(slow);
      var ok = false;
      try { ok = !!frame.contentWindow.Pair; } catch (e) {}
      if (!ok) { fail(); return; }
      wait.hidden = true;
      frame.classList.add("on");
      frame.focus();	/* the editor's keys work at once */
    });
    frame.src = /^#m[dm]$/.test(location.hash) ? stage.dataset.app.split("#")[0] + location.hash : stage.dataset.app;
    stage.appendChild(frame);
    slow = setTimeout(function () { document.getElementById("waitnote").textContent = "Still loading. A slow connection can take a minute."; }, 12000);
  }
  function fail() {
    wait.classList.add("bad");
    wait.querySelector("b").textContent = "The editors did not load.";
    var again = document.createElement("a");
    again.href = location.pathname; again.textContent = "Try again";
    document.getElementById("waitnote").replaceChildren(again);
  }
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
