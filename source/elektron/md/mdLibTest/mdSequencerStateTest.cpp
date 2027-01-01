// md::SequencerState and md::panelKeySequence without firmware (P3).
#include "mdLib/mdpanelsequence.h"
#include "mdLib/mdsequencerstate.h"

#include <cstdio>

namespace
{
	int g_failures = 0;
	void check(const bool _c, const char* _what)
	{
		if(!_c)
		{
			std::fprintf(stderr, "FAIL: %s\n", _what);
			++g_failures;
		}
	}
	constexpr uint64_t ms(const uint64_t _ms) { return _ms * md::g_samplerate / 1000; }
}

int main()
{
	{
		// B-087: the first read, the stopped byte still 0 (a firmware setting up its RAM): where the step is, not a move
		md::SequencerState first;
		first.update(5, 0, 0x06, ms(10));
		check(!first.playing() && !first.recording(), "B-087: the first step read is no move: not playing");
		first.update(6, 0, 0x06, ms(100));
		check(first.playing(), "B-087: the step moves after it: plays");
	}
	md::SequencerState s;
	s.update(0, 1, 0x06, ms(10));
	check(!s.playing() && !s.recording() && !s.gridEdit(), "boot: stopped");
	// Playing: the stopped byte is 0 and the step moves.
	s.update(1, 0, 0x06, ms(120));
	check(s.playing() && !s.recording(), "a moving step with the stopped byte clear plays");
	// Pause (or STOP pressed twice): the byte stays 0 but the step stops moving.
	s.update(1, 0, 0x06, ms(400));
	check(s.playing(), "still playing 0.4 s after the last step (slow tempo)");
	s.update(1, 0, 0x06, ms(400));
	check(!s.playing(), "stopped 0.8 s after the last step");
	// STOP from playing: the byte says so at once.
	s.update(2, 0, 0x06, ms(100));
	s.update(3, 1, 0x06, ms(10));
	check(!s.playing(), "the stopped byte stops at once");
	// Live recording: the RECORD LED blinks while playing.
	s.update(4, 0, 0x16, ms(100));
	check(s.recording() && !s.gridEdit(), "RECORD LED turns on while playing: live recording");
	s.update(5, 0, 0x06, ms(360));
	check(s.recording(), "and blinks off");
	s.update(6, 0, 0x06, ms(700));
	check(!s.recording() && s.playing(), "steady off: recording left, still playing");
	// Grid edit: steady RECORD LED.
	s.update(7, 0, 0x16, ms(100));
	s.update(8, 0, 0x16, ms(700));
	check(!s.recording() && s.gridEdit(), "steady RECORD LED: grid edit");

	const auto rp = md::panelKeySequence(md::MachineModel::Machinedrum, "recordPlay");
	check(rp.size() == 4 && rp[0].mask == 0x02 && rp[1].mask == 0x06 && rp[2].mask == 0x02 && rp[3].mask == 0,
		"recordPlay holds RECORD, presses PLAY, releases both");
	check(md::panelKeyHoldMs(true, 0) == 40 && md::panelKeyHoldMs(true, 1) + md::panelKeyHoldMs(true, 2) + md::panelKeyHoldMs(true, 3) < 40
		&& md::panelKeyHoldMs(false, 1) == 40, "a key behind recordPlay comes within a third of a step at 120 BPM");
	const auto t16 = md::panelKeySequence(md::MachineModel::Machinedrum, "trig16");
	check(t16.size() == 2 && t16[0].row == 0x21 && t16[0].mask == 0x80 && t16[1].mask == 0, "trig16 is TRIG key 16");
	check(md::panelKeySequence(md::MachineModel::Machinedrum, "trig17").empty(), "no TRIG key 17");
	check(md::panelKeySequence(md::MachineModel::Machinedrum, "page").size() == 2, "the page key");
	// 0.6 wave 7: keys held down and let go later (live recording's erase): one state each
	{
		using md::panelKeySequence;
		const auto mdm = md::MachineModel::Machinedrum;
		const auto exitDown = panelKeySequence(mdm, "hold:exit"), exitUp = panelKeySequence(mdm, "release:exit");
		check(exitDown.size() == 1 && exitDown[0] == *md::panelPacket(mdm, md::PanelControl::Exit), "hold:exit is EXIT down");
		check(exitUp.size() == 1 && exitUp[0].row == exitDown[0].row && exitUp[0].mask == 0, "release:exit lets its row go");
		const auto t14 = panelKeySequence(mdm, "hold:trig14");
		check(t14.size() == 1 && t14[0] == *md::panelPacket(mdm, md::PanelControl::Trigger14), "hold:trig14 is TRIG 14 down");
		check(panelKeySequence(mdm, "hold:trig17").empty() && panelKeySequence(mdm, "hold:trig").empty()
			&& panelKeySequence(mdm, "hold:play").empty(), "no other keys are held");
		// MD-140: a DATA ENTRY knob's switch held (EXIT/NO + a knob removes that parameter's locks while live recording)
		const auto knobC = panelKeySequence(mdm, "hold:knobC"), knobCUp = panelKeySequence(mdm, "release:knobC");
		check(knobC.size() == 1 && knobC[0] == *md::panelEncoderPressPacket(mdm, md::PanelEncoder::DataEntryC), "hold:knobC is knob C pressed");
		check(knobCUp.size() == 1 && knobCUp[0].row == knobC[0].row && knobCUp[0].mask == 0, "release:knobC lets its row go");
		check(panelKeySequence(mdm, "hold:knobI").empty() && panelKeySequence(mdm, "hold:knob").empty(), "knobs A to H only");
	}
	// P4: a chain holds the bank key and the TRIG keys together, in order.
	const auto ch = md::panelKeySequence(md::MachineModel::Machinedrum, "chain:1:2,9,0");
	check(ch.size() == 7 && ch[0].row == 0x23 && ch[0].mask == 0x02 && ch[1].row == 0x20 && ch[1].mask == 0x04
		&& ch[2].row == 0x21 && ch[2].mask == 0x02 && ch[3].row == 0x20 && ch[3].mask == 0x05
		&& ch[4].mask == 0 && ch[5].mask == 0 && ch[6].row == 0x23 && ch[6].mask == 0,
		"chain:1:2,9,0 holds B/F, adds TRIG 3, 10, 1, releases all");
	check(md::panelKeySequence(md::MachineModel::Machinedrum, "chain:4:1").empty()
		&& md::panelKeySequence(md::MachineModel::Machinedrum, "chain:0:16").empty(), "no bank key 5, no TRIG 17");
	check(md::panelKeySequence(md::MachineModel::Machinedrum, "bankGroup").size() == 2, "BANK GROUP key");
	// P4: the start-up animation latch.
	md::BootAnimation b;
	check(b.state() == -1, "boot: unknown before the first byte");
	b.update(0, ms(100));
	check(b.state() == 1, "main screen byte 00: the animation runs");
	b.update(0, ms(12000));
	b.update(0x27, ms(10));
	check(b.state() == 0, "non-zero: over");
	b.update(0, ms(10));
	check(b.state() == 0, "one-shot: stays over");
	md::BootAnimation early;
	early.update(0x20, ms(10));
	early.update(0x20, ms(5000));
	check(early.state() == 1, "0x20 (a status request answered as the firmware took MIDI): the animation still runs");
	early.update(0x27, ms(10));
	check(early.state() == 0, "then the main screen: over");
	md::BootAnimation late;
	late.update(0x27, ms(10));
	check(late.state() == 0, "already past the animation: over at once");
	md::BootAnimation stuck;
	stuck.update(0, ms(31000));
	check(stuck.state() == 0, "30 s timeout");
	if(g_failures)
		return 1;
	std::puts("mdSequencerStateTest: PASS");
	return 0;
}
