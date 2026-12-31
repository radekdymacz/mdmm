/* Shared page behaviour: theme toggle, hero plate switch, the step-key accent, version label.
   No network. The only storage is this visitor's theme choice. */
(function () {
  "use strict";
  var root = document.documentElement;
  var C = window.MDMM_CONFIG || {};

  /* theme: light by default; dark only when chosen here */
  function label() {
    var next = root.dataset.theme === "dark" ? "light" : "dark";
    document.querySelectorAll("[data-theme-toggle]").forEach(function (b) {
      b.setAttribute("aria-label", "Switch to " + next + " theme");
      b.title = "Switch to " + next + " theme";
    });
  }
  document.querySelectorAll("[data-theme-toggle]").forEach(function (b) {
    b.addEventListener("click", function () {
      var next = root.dataset.theme === "dark" ? "light" : "dark";
      if (window.mdmmTheme) window.mdmmTheme(next); else root.dataset.theme = next;
      try { localStorage.setItem("mdmm.theme", next); } catch (e) {}
      label();
    });
  });
  label();

  /* version, from config (no API call) */
  if (C.version) document.querySelectorAll("[data-version]").forEach(function (el) { el.textContent = C.edition || "v" + C.version; });
  if (C.edition) document.querySelectorAll("[data-candidate]").forEach(function (el) { el.hidden = false; });
  if (C.version) document.querySelectorAll("[data-version-notes]").forEach(function (el) { el.href = "/releases/" + C.version + "/"; });

  /* hero: two windows; a click on the one at the back brings it forward, and the phone and the tour follow */
  var hero = document.getElementById("hero-shot");
  if (hero) {
    var show = function (m) {
      hero.dataset.machine = m;
      hero.querySelectorAll("[data-ed]").forEach(function (b) { b.setAttribute("aria-pressed", String(b.dataset.ed === m)); });
      document.querySelectorAll("[data-tourset]").forEach(function (el) { el.hidden = el.dataset.tourset !== m; });
      document.querySelectorAll("[data-tourm]").forEach(function (b) { b.setAttribute("aria-pressed", String(b.dataset.tourm === m)); });
    };
    hero.querySelectorAll("[data-ed]").forEach(function (b) { b.addEventListener("click", function () { show(b.dataset.ed); }); });
    document.querySelectorAll("[data-tourm]").forEach(function (b) { b.addEventListener("click", function () { show(b.dataset.tourm); }); });
  }

  /* the editor's step keys: one 16-step row, LED bars, an accent and locks,
     and the soft playhead column gliding at 120 BPM (16ths = 125 ms) */
  var box = document.querySelector("[data-keys]");
  if (box) {
    var row = ["on", "", "", "on lk", "", "", "on", "", "on acc", "", "", "on", "", "on lk", "on", ""];
    var cells = row.map(function (c, i) {
      var k = document.createElement("i");
      k.className = (i % 4 === 0 ? "q " : "") + c;
      box.appendChild(k);
      return k;
    });
    var reduce = window.matchMedia && matchMedia("(prefers-reduced-motion: reduce)").matches;
    if (!reduce) {
      var ph = document.createElement("span");
      ph.className = "ph jump";
      box.appendChild(ph);
      var step = 0;
      var place = function () {
        var c = cells[step];
        ph.style.width = c.offsetWidth + "px";
        ph.style.transform = "translateX(" + (c.offsetLeft - 6) + "px)";
      };
      setInterval(function () {
        if (document.hidden) return;
        step = (step + 1) % 16;
        ph.classList.toggle("jump", step === 0);
        place();
      }, 125);
      place();
    }
  }
})();
