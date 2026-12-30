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
check(f("kick", "nothing") === "", "no such sound");
check(SoundPick.kindOf(list, "EFM-SD") === "snare" && SoundPick.kindOf(list, "GND-SIN") === "kick" && SoundPick.kindOf([], "X") === undefined, "it opens on the kind of the track's machine");
check(SoundPick.key() === "" && !SoundPick.there(), "no list, no key");
SoundPick.connect({ list: () => list });
check(/id="sndbtn"/.test(SoundPick.key()), "a list: the key");
console.log(failures ? `deskSoundsTest: ${failures} failed` : "deskSoundsTest: all passed");
process.exit(failures ? 1 : 0);
