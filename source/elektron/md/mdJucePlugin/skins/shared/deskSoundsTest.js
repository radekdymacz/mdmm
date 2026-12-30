"use strict";
/* The sounds' window (deskSounds.js) without a page: what a name finds, and the kind it opens on.
     node deskSoundsTest.js */
let failures = 0;
const check = (ok, what) => { console.log((ok ? "  ok   " : "  FAIL ") + what); if (!ok) failures++; };
const { SoundPick } = require("./deskSounds.js");
const list = [{ name: "Deep kick", kind: "kick", from: "OWN ANALOG", machine: "TRX-BD" }, { name: "FM kick", kind: "kick", from: "OWN FM", machine: "EFM-BD" }, { name: "Tin snare", kind: "snare", from: "OWN FM", machine: "EFM-SD" }];
const f = (k, w) => SoundPick.find(list, k, w).join();
check(f("kick", "") === "0,1" && f("snare", "  ") === "2", "no word: the kind's sounds, by their place in the list");
check(f("kick", "tin") === "2" && f("snare", "KICK fm") === "1", "a name: every kind, every word, any case");
check(f("kick", "efm") === "1,2" && f("kick", "analog") === "0", "the machine and the kit it is from count too");
const hats = [{ name: "Closed hi hat", kind: "hat", from: "OWN ANALOG", machine: "TRX-CH" }, { name: "Cow-bell", kind: "perc", from: "OWN FM", machine: "EFM-CB" }], h = w => SoundPick.find(hats, "kick", w).join();
check(["hihat", "hi hat", "hi-hat", "HiHat closed", "trxch"].every(w => h(w) === "0") && ["cowbell", "cow bell"].every(w => h(w) === "1"), "spaces and hyphens do not count");
check(h("hatown") === "", "a word does not run from the name into the kit");
check(f("kick", "nothing") === "", "no such sound");
check(SoundPick.kindOf(list, "EFM-SD") === "snare" && SoundPick.kindOf(list, "GND-SIN") === "kick" && SoundPick.kindOf([], "X") === undefined, "it opens on the kind of the track's machine");
const on = [{ machine: "A", values: "010203" }, { machine: "A", values: "010903" }, { machine: "B", values: "010203" }], pr = (machine, values, own) => SoundPick.present(on, { machine, values }, own);
check(pr("A", [1, 2, 3]) === 0 && pr("B", [1, 2, 3]) === 2 && pr("A", [1, 9, 3], [1]) === 1, "the track's sound is known by its machine and its values");
check(pr("A", [1, 5, 3], [1]) === 0 && pr("A", [1, 5, 3]) === -1 && pr("A", [1, 2, 4], [1]) === -1 && pr("A") === -1, "VOL need not fit, another value must");
check(SoundPick.key() === "" && !SoundPick.there(), "no list, no key");
SoundPick.connect({ list: () => list });
check(/id="sndbtn"/.test(SoundPick.key()), "a list: the key");
console.log(failures ? `deskSoundsTest: ${failures} failed` : "deskSoundsTest: all passed");
process.exit(failures ? 1 : 0);
