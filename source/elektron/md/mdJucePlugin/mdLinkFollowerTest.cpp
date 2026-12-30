// mdLinkFollower.h: an Ableton Link session's beats and transport as the transport a DAW would report. No Link, no JUCE.

#include "mdLinkFollower.h"

#include <cstdio>

namespace
{
	int g_failed = 0;
	void check(const bool _ok, const char* _what)
	{
		std::printf("%s %s\n", _ok ? "ok  " : "FAIL", _what);
		if(!_ok)
			++g_failed;
	}

	using mdJucePlugin::LinkFollower;

	// A session at a tempo, seen by a sound card whose clock runs a little off
	struct Rig
	{
		LinkFollower follower;
		LinkFollower::Block b;
		double card = 1.0;		// session seconds in one second of the card
		LinkFollower::Transport t;

		Rig() { b.seconds = 512 / 48000.0; b.ready = true; }
		void step()
		{
			t = follower.process(b);
			b.beat += b.tempo / 60 * b.seconds * card;
		}
		void run(const double _seconds) { for(double s = 0; s < _seconds; s += b.seconds) step(); }
		double blockBeats() const { return b.tempo / 60 * b.seconds; }
		// How far the last block's position is from the session's bar
		double phase() const
		{
			const double at = b.beat - b.tempo / 60 * b.seconds * card;
			return std::remainder(t.ppq - at, 4.0);
		}
	};
}

int main()
{
	{
		Rig r;
		r.b.beat = 1.3;
		r.run(1);
		check(!r.t.playing && r.t.bpm == 120, "stopped: the session's tempo, no transport");
		r.b.playing = true;
		r.b.startBeat = r.b.beat;
		const double bar = std::ceil(r.b.beat / 4) * 4;
		r.step();
		check(!r.t.playing && r.follower.waiting() && r.t.ppq < 0, "a start waits for the next bar");
		while(!r.t.playing && r.b.beat < 100)
			r.step();
		check(r.b.beat - r.blockBeats() <= bar && r.b.beat > bar, "it starts in the block that holds the bar");
		check(r.t.ppq <= 0 && r.t.ppq > -r.blockBeats(), "and its position is the bar's 0 at the right sample");
		double prev = r.t.ppq;
		double worst = 0;
		for(int i = 0; i < 2000; ++i)
		{
			const double bpm = r.t.bpm;
			r.step();
			worst = std::max(worst, std::abs(r.t.ppq - prev - bpm / 60 * r.b.seconds));
			prev = r.t.ppq;
		}
		check(worst < 1e-9 && std::abs(r.phase()) < 1e-6, "it runs on without a jump, on the beat");
		r.b.playing = false;
		r.step();
		check(!r.t.playing && !r.follower.playing(), "the session's stop stops it at once");
	}
	{
		Rig r;
		r.card = 1.0005;	// far worse than real cards
		r.b.playing = true;
		r.b.startBeat = 0;
		r.b.beat = -0.5;
		r.run(1);
		const bool started = r.t.playing;
		double worst = 0;
		bool stopped = false;
		for(int i = 0; i < 60000; ++i)
		{
			r.step();
			stopped |= !r.t.playing;
			worst = std::max(worst, std::abs(r.phase()));
		}
		check(started && !stopped, "a drifting sound card: no relocation in ten minutes");
		check(worst < 0.002, "and it stays on the beat (within 1 ms)");
	}
	{
		Rig r;
		r.b.playing = true;
		r.b.startBeat = 0;
		r.b.beat = 0.03;	// noticed 15 ms late
		r.step();
		check(r.t.playing || r.b.beat < 0.06, "a start noticed a moment late still counts");
		Rig j;
		j.b.playing = true;
		j.b.startBeat = 0;
		j.b.beat = 17.0;
		j.step();
		check(!j.t.playing && j.follower.waiting(), "joining a session that plays: waits");
		while(!j.t.playing && j.b.beat < 100)
			j.step();
		check(j.b.beat > 20 && j.b.beat < 20.1 && std::abs(j.phase()) < 1e-6, "and starts at its next bar");
		// a tempo change
		j.b.tempo = 174;
		bool stopped = false;
		for(int i = 0; i < 500; ++i)
		{
			j.step();
			stopped |= !j.t.playing;
		}
		check(!stopped && std::abs(j.t.bpm - 174) < 0.5 && std::abs(j.phase()) < 0.001, "the session's tempo changes without a restart");
		// another session took over
		j.b.beat += 1.5;
		j.step();
		check(!j.t.playing && j.follower.waiting(), "the beat jumped: stop");
		while(!j.t.playing && j.b.beat < 1000)
			j.step();
		check(std::abs(j.phase()) < 1e-6, "and start again on the bar");
		// asked to start again
		++j.b.restart;
		j.step();
		check(!j.t.playing, "start again: one block of stop at least");
		j.run(3);
		check(j.t.playing && std::abs(j.phase()) < 0.001, "then the next bar");
		j.b.ready = false;
		j.step();
		check(!j.t.playing && !j.follower.waiting(), "a machine that does not follow gets no transport");
	}
	std::printf(g_failed ? "%d failed\n" : "all ok\n", g_failed);
	return g_failed ? 1 : 0;
}
