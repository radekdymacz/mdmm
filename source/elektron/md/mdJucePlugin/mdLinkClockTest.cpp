// Ableton Link in the standalone editors: mdLinkSession.h (LINK on and off, the machine's global set and set back, the
// page's transport and tempo) against a machine of a few lines, then two clocks (mdLinkClock.h) on this computer's own
// network, blocks in real time: found, one tempo, started and stopped together, how far apart. No ROM, no sound card.
// 77 (skipped) when no network lets them find each other.

#include "mdLinkSession.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <map>
#include <thread>
#include <vector>

namespace
{
	int g_failed = 0;
	void check(const bool _ok, const char* _what)
	{
		std::printf("%s %s\n", _ok ? "ok  " : "FAIL", _what);
		if(!_ok)
			++g_failed;
	}

	using namespace mdJucePlugin;
	using Value = LinkSession::Value;

	Value msg(const char* _op) { Value v = Value::object(); v.set("op", _op); return v; }

	constexpr int g_frames = 480;
	constexpr double g_rate = 48000;

	// The desk and the machine behind LinkSession, as far as it sees them
	struct Machine
	{
		juce::PropertySet settings;
		LinkClock clock;
		LinkSession::Facts facts;
		std::vector<Value> commands;
		Value link;				// the page's last link message
		bool memoryFollows = false;
		double tempo = 0;
		double now = 0;
		bool slow = false;		// a global takes a while to be written: the desk knows the old one until written()
		int writing = -1;		// and takes no other meanwhile
		std::unique_ptr<LinkSession> session;

		Machine()
		{
			facts.ready = true;
			facts.slot = 0;
			facts.sync = 2;		// TEMPO IN internal, CTRL IN on: a Machinedrum's usual global
			open();
		}
		void open()
		{
			LinkSession::Port p;
			p.toDesk = [this](const Value& _m)
			{
				commands.push_back(_m);
				const auto op = deskCore::opOf(_m);
				if(op == "stop")
					facts.plays = false;
				if(op == "tempo")
					tempo = _m.find("bpm")->asNumber();
				if(op != "followHost")
					return;
				if(slow)
				{
					if(writing >= 0)
						return;
					const auto* s = _m.find("sync");
					writing = s ? static_cast<int>(s->asNumber()) : 3;
					return;
				}
				if(const auto* s = _m.find("sync"))
				{
					facts.sync = static_cast<int>(s->asNumber());
					facts.ownClock = false;
				}
				else
				{
					if(_m.find("start"))
						facts.ownClock = false;
					else if(facts.sync != 3)
						facts.ownClock = true;	// the desk's rule: the person set it
					if(!facts.ownClock)
						facts.sync = 3;
				}
			};
			p.toPage = [this](const Value& _m) { link = _m; };
			p.memoryFollows = [this](const bool _on) { memoryFollows = _on; };
			session = std::make_unique<LinkSession>(clock, settings, std::move(p));
		}
		void written()
		{
			if(writing >= 0)
				facts.sync = writing;
			writing = -1;
		}
		void step(const double _ms = 100) { now += _ms; session->step(facts, now); }
		std::string link_(const char* _key, const bool _v)
		{
			auto m = msg("link");
			m.set(_key, _v);
			const auto refused = session->command(m, facts);
			// Link takes its state over on its own thread as it goes on: a tempo set in that moment would be lost
			std::this_thread::sleep_for(std::chrono::milliseconds(50));
			return refused;
		}
		bool said(const char* _key) const { const auto* v = link.find(_key); return v && v->isBool() && v->asBool(); }
		std::optional<LinkFollower::Transport> block() { return clock.process(g_frames, g_rate, 0, 0); }
	};

	// Live or another Link app on this network: the test would play and stop it, and be played by it
	bool othersOnTheNetwork()
	{
		mdJucePlugin::LinkClock probe;
		probe.setStartStopSync(false);
		probe.enable(true, 120);
		for(int i = 0; i < 15 && !probe.peers(); ++i)
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
		if(!probe.peers())
			return false;
		std::printf("skip: %d other Link app(s) on this network\n", static_cast<int>(probe.peers()));
		return true;
	}

	void sessionTest()
	{
		Machine m;
		m.step();
		check(!m.said("on") && m.said("available") && m.commands.empty(), "LINK off: the page knows, nothing goes to the machine");
		check(!m.session->take(msg("play"), m.facts), "LINK off: PLAY is the machine's own");

		m.link_("on", true);
		check(m.said("on") && m.settings.getBoolValue("linkOn"), "LINK on, and kept");
		m.step();
		m.step();
		check(m.facts.sync == 3 && m.memoryFollows && m.settings.getValue("linkBefore").startsWith("2"), "the global follows, what it said is kept");
		const auto n = m.commands.size();
		m.step();
		check(m.commands.size() == n, "and is not asked at every step");

		check(m.session->take(msg("play"), m.facts)->ok && m.clock.playing(), "PLAY starts the session");
		m.session->take(msg("play"), m.facts);
		m.block();
		check(m.clock.waiting() || !m.clock.playing(), "the machine waits for the bar");
		check(m.session->take(msg("stop"), m.facts).has_value() == m.clock.playing() || !m.clock.playing(), "STOP stops the session");
		check(!m.clock.playing(), "it is stopped");
		check(!m.session->take(msg("stop"), m.facts), "a second STOP is the machine's own");
		auto t = msg("tempo");
		t.set("bpm", 133.5);
		m.session->take(t, m.facts);
		check(std::abs(m.clock.tempo() - 133.5) < 0.01, "TEMPO is the session's");
		check(!m.session->take(msg("pause"), m.facts)->ok, "PAUSE says why not");
		auto nudge = msg("nudge");
		nudge.set("pct", 0);
		check(m.session->take(nudge, m.facts)->ok, "letting go of NUDGE is no error");
		check(!m.session->take(msg("record"), m.facts), "RECORD arms the machine");
		m.step();
		check(m.clock.playing(), "and starts the session");
		m.session->take(msg("panic"), m.facts);
		check(!m.clock.playing(), "PANIC stops the session");

		// another GLOBAL slot
		m.facts.slot = 4;
		m.facts.sync = 0;
		m.step();
		m.step();
		check(m.facts.sync == 3 && m.settings.getValue("linkBefore") == "2---0---", "another GLOBAL follows too");

		m.link_("on", false);
		m.step();
		check(m.facts.sync == 0, "LINK off: its clock settings are back");
		m.step();
		check(std::abs(m.tempo - 133.5) < 0.01 && m.memoryFollows, "at the session's tempo; the first slot's are still LINK's");
		m.facts.slot = 0;
		m.facts.sync = 3;
		m.step(3000);
		m.step();
		check(m.facts.sync == 2 && !m.settings.getValue("linkBefore").containsAnyOf("0123") && !m.memoryFollows, "the first slot too, once it is active again");

		// the person sets the machine's own clock in GLOBAL
		m.link_("on", true);
		m.step();
		m.step();
		m.facts.sync = 2;
		m.step(2500);	// asks again, the machine says no
		m.step(2500);
		check(!m.said("on") && m.facts.sync == 2, "TEMPO IN set to INT in GLOBAL: LINK goes off and leaves it");

		// LINK off before the machine has LINK's global
		m.slow = true;
		m.link_("on", true);
		m.step();
		check(m.writing == 3 && m.facts.sync == 2, "LINK on: the global is on its way");
		m.link_("on", false);
		m.step();
		m.step();
		check(m.settings.getValue("linkBefore").startsWith("2") && m.memoryFollows, "LINK off at once: what the global said is still kept");
		m.written();
		m.step();
		check(m.facts.sync == 3 && m.writing == 2, "it arrives, and is set back");
		m.written();
		m.step();
		check(m.facts.sync == 2 && !m.settings.getValue("linkBefore").containsAnyOf("0123") && !m.memoryFollows, "as it was before LINK");
		m.link_("on", true);
		m.step();
		m.writing = -1;		// the desk took nothing
		m.link_("on", false);
		m.step();
		m.step(LinkSession::g_writeMs);
		check(!m.settings.getValue("linkBefore").containsAnyOf("0123") && !m.memoryFollows, "one that never arrives is not waited for");
		m.slow = false;

		// EXT from LINK
		m.link_("on", true);
		m.step();
		m.step();
		auto ext = msg("link");
		ext.set("on", false);
		ext.set("ext", true);
		m.session->command(ext, m.facts);
		m.step(3000);
		m.step();
		check(!m.said("on") && m.facts.sync == 3, "from LINK to EXT: TEMPO IN external");

		// closed with LINK on: on again
		m.facts.sync = 2;
		m.link_("on", true);
		m.step();
		m.step();
		m.session.reset();
		m.clock.enable(false);
		m.open();
		m.memoryFollows = false;
		m.step();
		check(m.session->on() && m.memoryFollows, "opened again with LINK on");
		check(m.settings.getValue("linkBefore").startsWith("2"), "what the global said before is not overwritten");

		// a machine on MIDI
		m.facts.wire = true;
		m.step();
		check(!m.said("on") && !m.said("available"), "a real machine over MIDI: no LINK");
		check(!m.link_("on", true).empty(), "and the reason is said");

		// turned on while it plays
		m.facts.wire = false;
		m.facts.sync = 2;
		m.settings.setValue("linkBefore", "");
		m.facts.plays = true;
		m.link_("on", true);
		check(!m.facts.plays && !m.clock.playing(), "LINK on while it plays: it stops");
		m.step();
		m.step();
		check(m.clock.playing(), "and starts with the session once it follows");
		m.link_("on", false);

		// turned on right after STOP: the desk still says that it plays
		const auto linkOnSoonAfter = [&](const std::vector<const char*>& _ops)
		{
			m.facts.sync = 2;
			m.settings.setValue("linkBefore", "");
			m.facts.plays = true;
			for(const auto* o : _ops)
				m.session->passed(msg(o));
			m.step(20);
			m.link_("on", true);
			m.step();
			m.facts.plays = false;
			for(int i = 0; i < 20; ++i)
				m.step();
			const bool started = m.clock.playing();
			m.link_("on", false);
			m.step(3000);
			return started;
		};
		check(!linkOnSoonAfter({"stop"}), "LINK on right after STOP: nothing starts");
		check(!linkOnSoonAfter({"pause"}), "nor right after PAUSE");
		check(linkOnSoonAfter({"stop", "play"}), "STOP, PLAY, LINK on: it plays, so it starts with the session");
		m.facts.plays = false;
		m.session->passed(msg("stop"));
		m.step();
		check(linkOnSoonAfter({}), "a STOP long past does not count: started since (a key on the machine, a MIDI Start)");

		// STOP and PLAY at once, between two looks at the clock: a Start the machine lost then is given again too
		{
			Machine m;
			const auto run = [&](const bool _want) { for(int k = 0; k < 400 && m.clock.running() != _want; ++k) { m.block(); std::this_thread::sleep_for(std::chrono::milliseconds(10)); } return m.clock.running() == _want; };
			m.link_("on", true);
			for(int k = 0; k < 40; ++k)
				m.step();
			(void)m.session->take(msg("play"), m.facts);
			check(run(true), "PLAY: the machine gets its Start");
			m.facts.plays = true;
			for(int k = 0; k < 20; ++k)
				m.step();
			(void)m.session->take(msg("stop"), m.facts);
			m.facts.plays = false;
			check(run(false), "STOP stops it");
			(void)m.session->take(msg("play"), m.facts);
			check(run(true), "PLAY at once: its Start");
			bool again = false;
			for(int k = 0; k < 30 && !again; ++k)
			{
				m.step();
				m.block();
				again = !m.clock.running();		// restart: it waits for its next bar
			}
			check(again, "the machine stands: Start again");
		}
	}

	// Changes close together: Link takes each over on its own thread, and one still queued puts its older tempo back for a
	// moment. What was set last is what is said, and what stays.
	void quickChangesTest()
	{
		LinkClock c;
		c.enable(true, 120);
		std::this_thread::sleep_for(std::chrono::milliseconds(700));	// Link has reset its state (its fallback is 500 ms)
		int said = 0, stayedTempo = 0, stayedStart = 0, transport = 0;
		constexpr int rounds = 300;
		for(int i = 0; i < rounds; ++i)
		{
			const double bpm = 60 + i % 2 * 70 + i % 50;
			c.stop();
			c.setTempo(bpm + 5);
			c.setTempo(bpm);
			if(i % 20)	// else with nothing between: a stop and a start in the same microsecond, on a fast computer
				std::this_thread::sleep_for(std::chrono::microseconds(i % 40 * 5));
			said += std::abs(c.tempo() - bpm) < 0.01;
			c.play();
			transport += c.playing();
			if(i % 10)
				continue;
			std::this_thread::sleep_for(std::chrono::milliseconds(120));	// what Link itself holds now
			stayedTempo += std::abs(c.tempo() - bpm) < 0.01;
			stayedStart += c.playing();
		}
		std::printf("     said %d, playing %d of %d; stayed: tempo %d, start %d of %d\n", said, transport, rounds, stayedTempo, stayedStart, rounds / 10);
		check(said == rounds && transport == rounds, "a tempo and a start are said at once, also with older changes on their way");
		check(stayedTempo == rounds / 10, "the tempo is what stays");
		check(stayedStart == rounds / 10, "and so is the start");
	}

	// The Monomachine stores a changed global and runs on it only seconds later (SYSEX RECV left, SET ACTIVE GLOBAL): a
	// Start before that is lost. Real blocks: the follower's bar comes in real time.
	void lostStartTest()
	{
		Machine m;
		const auto run = [&m](const int _ms, const auto& _until)
		{
			// a block of 10 ms every 10 ms, as a sound card asks: slept between them instead, a computer that sleeps 12 ms
			// for 10 plays a fifth too slow, and the follower rightly starts again
			auto next = std::chrono::steady_clock::now();
			for(int i = 0; i < _ms / 10 && !_until(); ++i)
			{
				const auto t = m.block();
				(void)t;
				m.step(10);
				std::this_thread::sleep_until(next += std::chrono::milliseconds(10));
			}
			return _until();
		};
		const auto never = [] { return false; };
		m.link_("on", true);
		auto fast = msg("tempo");
		fast.set("bpm", 240);	// a bar a second
		m.session->take(fast, m.facts);
		m.facts.applied = false;
		m.step();
		m.step();
		check(m.facts.sync == 3, "the global says it follows, the machine does not run on it yet");
		const auto a = m.session->take(msg("play"), m.facts);
		check(a && a->ok && !a->note.empty() && m.clock.playing(), "PLAY then starts the session and says what it waits for");
		check(!run(1500, [&] { return m.clock.running(); }) && m.said("waiting"), "no Start goes to the machine, the page says it waits");
		m.facts.applied = true;
		check(!run(200, [&] { return m.clock.running(); }), "nor right after the global is made active");
		check(run(2000, [&] { return m.clock.running(); }), "then it starts at a bar");
		m.facts.plays = true;
		run(700, never);
		m.facts.applied = false;	// another setting changed on the GLOBAL page while it plays
		check(!run(1000, [&] { return !m.clock.running(); }), "a global written while it plays does not stop it");
		m.facts.applied = true;
		m.facts.plays = false;		// a song ended, its own STOP
		check(!run(2500, [&] { return !m.clock.running(); }), "a machine that has played and stands is left alone");

		m.session->take(msg("stop"), m.facts);
		run(100, never);
		m.session->take(msg("play"), m.facts);
		check(run(2000, [&] { return m.clock.running(); }), "STOP and PLAY: started");
		check(run(2500, [&] { return !m.clock.running(); }), "a Start the machine did not take: it is stopped");
		check(run(2000, [&] { return m.clock.running(); }), "and started again at a bar");
		int starts = 1;
		bool was = true;
		run(9000, [&] { const bool is = m.clock.running(); starts += is && !was; was = is; return false; });
		check(starts == LinkSession::g_starts && m.clock.playing(), "three times at most, the session plays on");
		m.link_("on", false);
	}

	// Blocks of both clocks in real time
	struct Pair
	{
		LinkClock a, b;
		std::optional<LinkFollower::Transport> ta, tb;
		std::chrono::steady_clock::time_point next = std::chrono::steady_clock::now();

		void step()
		{
			std::this_thread::sleep_until(next);
			next += std::chrono::microseconds(static_cast<int64_t>(g_frames / g_rate * 1e6));
			ta = a.process(g_frames, g_rate, 0, 0);
			tb = b.process(g_frames, g_rate, 0, 0);
		}
		template<typename F> bool until(const double _seconds, F&& _what)
		{
			for(double s = 0; s < _seconds; s += g_frames / g_rate)
			{
				step();
				if(_what())
					return true;
			}
			return false;
		}
		bool never() const { return false; }
	};

	bool pairTest()
	{
		Pair p;
		p.a.setStartStopSync(true);
		p.b.setStartStopSync(true);
		p.a.enable(true, 124);
		p.until(1.5, [&] { return false; });	// Link takes the older session, and one within 0.5 s for as old
		p.b.enable(true, 90);
		if(!p.until(8, [&] { return p.a.peers() == 1 && p.b.peers() == 1; }))
		{
			std::printf("skip two clocks: they do not find each other on this network\n");
			return false;
		}
		check(true, "two clocks find each other");
		check(p.until(3, [&] { return std::abs(p.b.tempo() - 124) < 0.01; }), "the one that joins takes the session's tempo");
		p.b.setTempo(140);
		check(p.until(2, [&] { return std::abs(p.a.tempo() - 140) < 0.01; }), "a tempo set on one is the other's");

		p.a.setMachineReady(true);
		p.b.setMachineReady(true);
		p.a.play();
		int blocks = 0, first = -1, second = -1;
		p.until(6, [&]
		{
			++blocks;
			if(p.ta->playing && first < 0) first = blocks;
			if(p.tb->playing && second < 0) second = blocks;
			return first > 0 && second > 0;
		});
		check(first > 0 && std::abs(first - second) <= 1, "PLAY on one starts both at the same bar");
		double worst = 0;
		bool stopped = false;
		p.until(1, [&] { return false; });
		p.until(8, [&]
		{
			stopped |= !p.ta->playing || !p.tb->playing;
			worst = std::max(worst, std::abs(p.ta->ppq - p.tb->ppq));
			return false;
		});
		std::printf("     apart at most %.3f ms in 8 seconds\n", worst * 60 / 140 * 1000);
		check(!stopped && worst * 60 / 140 < 0.003, "and they stay within 3 ms");
		p.b.setTempo(100);
		stopped = false;
		p.until(3, [&] { stopped |= !p.ta->playing || !p.tb->playing; return false; });
		check(!stopped && std::abs(p.ta->bpm - 100) < 1 && std::abs(p.ta->ppq - p.tb->ppq) < 0.02, "a tempo change does not stop them");
		p.b.stop();
		check(p.until(2, [&] { return !p.ta->playing && !p.tb->playing; }), "STOP on the other stops both");

		p.b.setStartStopSync(false);
		p.a.play();
		p.until(3, [&] { return p.ta->playing; });
		check(p.ta->playing && !p.tb->playing, "start and stop not shared: only the one");
		p.a.enable(false);
		p.step();
		check(p.ta && !p.ta->playing, "LINK off: a stopped transport from it, not none");
		check(p.until(5, [&] { return p.b.peers() == 0; }), "and the other is alone");
		return true;
	}
}

int main()
{
	if(othersOnTheNetwork())
		return 77;
	sessionTest();
	quickChangesTest();
	lostStartTest();
	const bool ran = pairTest();
	std::printf(g_failed ? "%d failed\n" : "all ok\n", g_failed);
	return g_failed ? 1 : ran ? 0 : 77;
}
