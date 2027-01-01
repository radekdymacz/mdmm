#pragma once

#include <string>
#include <vector>

#include "mdpanel.h"

namespace md
{
	// A named key press as the panel row states to send, each held for a moment,
	// ending with the release. Names (MD, the Machinedrum Editor's vocabulary):
	// "play", "stop", "record", "page" (SYNTHESIS/EFFECTS/ROUTING), "trig1".."trig16",
	// "recordPlay": hold RECORD, press PLAY (live recording), "bankGroup" (A-D / E-H), and
	// "chain:<k>:<t>,<t>,..." (P4): hold bank key k (0-3 = A/E..D/H), press the TRIG keys
	// t (0-15) one after another while holding each (they end up held together, which is
	// what makes a chain; pressed and released one by one they only select), release all.
	// One TRIG key is a pattern pick (it ends a chain). Both models (MM-P8: the Monomachine's
	// BANK keys, the same TRIG rows).
	// "hold:function" and "release:function": FUNCTION down, and up again later (Control All, manual
	// p.37: FUNCTION held while a DATA ENTRY knob turns moves that knob on every track). The same for
	// "exit" and "trig1".."trig16" (0.6 wave 7: EXIT/NO and a TRIG key held while live recording erase that
	// track's trigs as they play, MD manual p.40; EXIT held alone, the Monomachine's, manual 1-49).
	// "kit", "enter", "exit", "up", "down": those keys pressed once (0.6 wave 12: KIT > LOAD KIT > UNDO KIT);
	// "left", "right" and "patternSong" (PATTERN/SONG, with FUNCTION held the global menu) the same (0.9 sample erase probe).
	// Empty if unknown.
	std::vector<PanelPacket> panelKeySequence(MachineModel _model, const std::string& _key);

	// How long state _index of a key's sequence is held on the Machinedrum, in ms of machine time. "recordPlay" is over
	// 30 ms after PLAY: a TRIG key right behind it ("First hit starts") must count for step 1, and with 40 ms a state it
	// came 120 ms after PLAY, a step later at 120 BPM.
	constexpr uint32_t panelKeyHoldMs(const bool _recordPlay, const size_t _index) { return _recordPlay && _index ? 10 : 40; }

}
