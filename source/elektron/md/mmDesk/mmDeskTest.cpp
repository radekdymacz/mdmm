// Pure tests for the Monomachine desk: the SYSEX RECV session and the desk
// against a scripted machine (no firmware). The firmware smoke test is
// mdLibTest/mmDeskFirmwareTest.

#include "mmDeskTransport.h"
#include "mmDesk.h"
#include "mmDeskMachine.h"
#include "mmIntentCases.h"

#include "deskCore/deskContract.h"
#include "deskCore/deskKinds.h"
#include "deskCore/deskSounds.h"
#include "deskCore/deskWaves.h"
#include "deskHost/deskHost.h"

#include "elektronData/mmCommands.h"
#include "elektronData/mmDump.h"
#include "elektronData/sysex7bit.h"
#include "elektronData/factoryGlobals.h"
#include "elektronData/mmJson.h"
#include "elektronData/mmLayers.h"
#include "elektronData/mmMachines.h"
#include "elektronData/mmValidate.h"
#include "elektronData/mmWave.h"
#include "elektronData/syxImport.h"

#include "elektronData/jsonSchema.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <string>

namespace
{
	namespace ed = elektronData;
	using Bytes = std::vector<uint8_t>;
	using ed::json::Value;
	int g_failures = 0;
	// Every message a desk published in these tests; main() checks them against the contract (P6).
	std::vector<Value> g_published;

	void check(const bool _ok, const char* _what)
	{
		std::printf("  %s %s\n", _ok ? "ok  " : "FAIL", _what);
		if(!_ok)
			++g_failures;
	}

	mmDesk::Telemetry screen(const mmDesk::Screen _s)
	{
		mmDesk::Telemetry t;
		t.valid = true;
		t.screen = _s;
		t.recvActive = _s == mmDesk::Screen::GlobalEdit;
		return t;
	}

	void recvTaking()
	{
		std::puts("RECV session: a dump being taken");
		mmDesk::RecvSession r;
		r.want({0xf0, 1, 0xf7});
		auto t = screen(mmDesk::Screen::GlobalEdit);
		t.recvCount = 7;
		r.tick(0, t);
		check(r.parked() && r.taking(), "B-099: parked, the dump goes on the next tick: taking (a key now reaches the machine before it)");
		auto out = r.tick(10, t);
		check(out.sends.size() == 1 && r.taking(), "the dump sent, the RECV count not moved: taking (a key now is lost)");
		t.recvErrors = 1;
		r.tick(20, t);
		check(r.taking(), "B-099: a message counted (an error counts too): still taking for settleMs");
		r.tick(20 + r.settleMs, t);
		check(!r.taking(), "settleMs after: taken");
		r.want({0xf0, 2, 0xf7});
		r.tick(200, t);
		check(r.taking(), "another dump sent: taking again");
		t.recvCount = 8;
		r.tick(210, t);
		r.tick(300, t);
		check(!r.taking() && r.parked(), "taken: keys work on SYSEX RECV, still parked");
		// B-099: the machine clears its count as it opens SYSEX RECV, and the screen may show first
		mmDesk::RecvSession c;
		c.want({0xf0, 1, 0xf7});
		auto u = screen(mmDesk::Screen::GlobalEdit);
		u.recvCount = 5;
		c.tick(0, u);
		u.recvCount = 0;
		c.tick(10, u);
		c.tick(100, u);
		check(c.taking(), "B-099: parked on the old count, the count cleared, the dump not counted: taking");
		u.recvCount = 1;
		c.tick(110, u);
		c.tick(200, u);
		check(!c.taking(), "B-099: counted from the cleared count: taken");
	}

	void recvSession()
	{
		std::puts("RECV session");
		mmDesk::RecvSession r;
		auto out = r.tick(0, screen(mmDesk::Screen::Main));
		check(out.keys.empty() && r.state() == mmDesk::RecvSession::State::Idle, "nothing to send: stays idle");
		r.want({0xf0, 1, 0xf7});
		out = r.tick(10, screen(mmDesk::Screen::Main));
		check(out.keys == mmDesk::RecvSession::enterMacro() && r.state() == mmDesk::RecvSession::State::Entering, "from the main screen: the macro");
		out = r.tick(400, screen(mmDesk::Screen::Global));
		check(out.sends.empty(), "no send before SYSEX RECV");
		out = r.tick(850, screen(mmDesk::Screen::GlobalEdit));
		out = r.tick(860, screen(mmDesk::Screen::GlobalEdit));
		check(out.sends.size() == 1 && r.parked(), "parked: the dump goes out");
		out = r.tick(1500, screen(mmDesk::Screen::GlobalEdit));
		check(out.keys.empty() && r.parked(), "stays parked while quiet for less than the idle time");
		out = r.tick(4000, screen(mmDesk::Screen::GlobalEdit));
		check(out.keys == mmDesk::RecvSession::exitKeys() && r.state() == mmDesk::RecvSession::State::Leaving, "idle: EXIT back");
		r.tick(4300, screen(mmDesk::Screen::Main));
		check(r.state() == mmDesk::RecvSession::State::Idle, "back on the main screen");
		r.want({0xf0, 2, 0xf7});
		out = r.tick(4400, screen(mmDesk::Screen::Other));
		check(out.keys == mmDesk::RecvSession::exitKeys() && r.state() == mmDesk::RecvSession::State::ToMain, "from another screen: EXIT first");
		out = r.tick(4650, screen(mmDesk::Screen::Main));
		check(out.keys == mmDesk::RecvSession::enterMacro(), "then the macro");
		for(double t = 4700; t < 40000 && r.state() != mmDesk::RecvSession::State::Failed; t += 100)
			r.tick(t, screen(mmDesk::Screen::Main));
		check(r.state() == mmDesk::RecvSession::State::Failed, "a screen that never comes fails after three tries");
		{
			// a global that is applied only off this screen (Ableton Link's): left soon, but not before it is taken
			mmDesk::RecvSession link;
			link.want({0xf0, 1, 0xf7});
			link.tick(0, screen(mmDesk::Screen::Main));
			link.tick(850, screen(mmDesk::Screen::GlobalEdit));
			auto on = screen(mmDesk::Screen::GlobalEdit);
			check(link.tick(860, on).sends.size() == 1, "a global goes out");
			link.leaveSoon = true;
			check(link.tick(1400, on).keys.empty() && link.parked(), "leaveSoon: stays until the machine has taken it");
			on.recvCount = 1;
			check(link.tick(1410, on).keys.empty() && link.parked(), "and a moment more");
			check(link.tick(1600, on).keys == mmDesk::RecvSession::exitKeys(), "then EXIT, not after the idle time");
		}
		check(mmDesk::RecvSession::enterMacro().size() == 36, "the macro is 36 keys with GLOBAL 1 active (GLOBAL counts as one)");
		{
			// A loaded CI runner advances much less emulator time than wall time. The entry macro must
			// finish before any retry keys, and a pause must not consume the parked idle time either.
			mmDesk::RecvSession slow;
			auto tel = screen(mmDesk::Screen::Main);
			tel.machineMs = 1000;
			slow.want({0xf0, 1, 0xf7}, 51);
			check(slow.tick(0, tel).keys == mmDesk::RecvSession::enterMacro(), "slow machine: entry starts");
			tel.screen = mmDesk::Screen::Global;
			bool untouched = true;
			for(int i = 1; i <= 70; ++i)
			{
				tel.machineMs = 1000 + 10 * i;
				const auto next = slow.tick(1000 * i, tel);
				untouched = untouched && next.keys.empty() && next.sends.empty() && next.gaveUp.empty();
			}
			check(untouched && slow.state() == mmDesk::RecvSession::State::Entering,
				"70 seconds of wall time, 700 ms of machine time: no retry over the unfinished macro");
			tel = screen(mmDesk::Screen::GlobalEdit);
			tel.machineMs = 1800;
			slow.tick(80000, tel);
			tel.machineMs = 1810;
			check(slow.tick(81000, tel).sends.size() == 1, "the slow machine reached RECV: the dump goes out");
			check(slow.tick(681000, tel).keys.empty() && slow.parked(), "paused for ten minutes: still parked");
			tel.machineMs = 5000;
			check(slow.tick(682000, tel).keys == mmDesk::RecvSession::exitKeys(), "three machine seconds idle: leave RECV");
		}
		{
			// B-067: on the SLOT screen the cursor goes to the active global before ENTER (ENTER on another slot makes
			// it active): GLOBAL 7 is two to the right of slot 1, one row down
			const auto k = mmDesk::RecvSession::enterMacro(6);
			const std::vector<mmDesk::Key> slot7{mmDesk::Key::Global, mmDesk::Key::Up, mmDesk::Key::Up, mmDesk::Key::Up, mmDesk::Key::Left,
				mmDesk::Key::Left, mmDesk::Key::Left, mmDesk::Key::Left, mmDesk::Key::Right, mmDesk::Key::Right, mmDesk::Key::Down, mmDesk::Key::Enter};
			check(k.size() == 39 && std::equal(slot7.begin(), slot7.end(), k.begin()), "GLOBAL 7 active: the cursor to slot 7, then ENTER");
			mmDesk::RecvSession g;
			g.activeGlobal = 6;
			g.want({0xf0, 3, 0xf7});
			check(g.tick(10, screen(mmDesk::Screen::Main)).keys == k, "the session presses the active global's macro");
			check(mmDesk::RecvSession::isEnterMacro(k) && !mmDesk::RecvSession::isEnterMacro(mmDesk::RecvSession::exitKeys()), "isEnterMacro knows it");
		}

		// Release review A1: a screen that never comes is given up (the tags say whose dumps they were) and the
		// panel is left alone; so is a dump that waits while telemetry is never valid.
		{
			mmDesk::RecvSession g;
			g.want({0xf0, 3, 0xf7}, 11);
			g.want({0xf0, 4, 0xf7}, 12);
			std::vector<uint32_t> gaveUp;
			double t = 0;
			int failures = 0;
			auto was = g.state();
			for(; t < 120000 && gaveUp.empty(); t += 100)
			{
				out = g.tick(t, screen(mmDesk::Screen::Main));
				gaveUp = out.gaveUp;
				failures += g.state() == mmDesk::RecvSession::State::Failed && was != mmDesk::RecvSession::State::Failed;
				was = g.state();
			}
			check(gaveUp == std::vector<uint32_t>({11, 12}), "a screen that never comes: the queue is given up, with its tags");
			check(failures == 2 && t < 40000, "after two failed tries (bounded)");
			check(g.queued() == 0, "nothing waits any more");
			size_t keys = 0;
			for(; t < 200000; t += 100)
				keys += g.tick(t, screen(mmDesk::Screen::Main)).keys.size();
			check(keys == 0 && g.state() == mmDesk::RecvSession::State::Idle, "then the panel is left alone");

			mmDesk::RecvSession v;
			v.want({0xf0, 5, 0xf7}, 21);
			mmDesk::Telemetry invalid;
			gaveUp.clear();
			for(t = 0; t < 120000 && gaveUp.empty(); t += 100)
				gaveUp = v.tick(t, invalid).gaveUp;
			check(gaveUp == std::vector<uint32_t>({21}) && t <= v.maxWaitMs + 200, "no valid telemetry: given up after maxWaitMs");

			// The give-up clocks are the machine's: an emulator that stands still (a DAW that stopped
			// processing) fails nothing; once it runs again they go on.
			mmDesk::RecvSession f;
			f.want({0xf0, 6, 0xf7}, 31);
			auto frozen = screen(mmDesk::Screen::Main);
			frozen.blocks = 7;
			size_t frozenKeys = 0;
			gaveUp.clear();
			frozenKeys += f.tick(0, frozen).keys.size();	// it runs: the macro goes
			frozen.blocks = 8;
			frozenKeys += f.tick(100, frozen).keys.size();
			for(t = 200; t < 600000 && gaveUp.empty(); t += 100)
			{
				out = f.tick(t, frozen);
				gaveUp = out.gaveUp;
				frozenKeys += out.keys.size();
			}
			check(gaveUp.empty() && f.queued() == 1 && frozenKeys == mmDesk::RecvSession::enterMacro().size(),
				"the emulator stands still for ten minutes: nothing is given up, no more keys");
			double resumed = t;
			for(; t < resumed + 120000 && gaveUp.empty(); t += 100)
			{
				++frozen.blocks;
				gaveUp = f.tick(t, frozen).gaveUp;
			}
			check(gaveUp == std::vector<uint32_t>({31}) && t - resumed < 40000, "running again: given up on the machine's time");

			// maxWaitMs is the oldest dump's age: a newer one does not restart it.
			mmDesk::RecvSession o;
			o.want({0xf0, 7, 0xf7}, 41);
			gaveUp.clear();
			for(t = 0; t < 120000 && gaveUp.empty(); t += 100)
			{
				if(t == 30000)
					o.want({0xf0, 8, 0xf7}, 42);
				gaveUp = o.tick(t, invalid).gaveUp;
			}
			check(gaveUp == std::vector<uint32_t>({41, 42}) && t <= o.maxWaitMs + 200, "the oldest dump's age: given up at maxWaitMs, the newer one with it");
		}
	}

	// A tiny scripted machine: keeps dumps per slot (only on SYSEX RECV), answers requests and status.
	struct FakeMachine
	{
		std::map<std::pair<uint8_t, uint8_t>, Bytes> slots;
		mmDesk::Screen screenWord = mmDesk::Screen::Main;
		int keysPressed = 0;
		uint8_t pattern = 3, kit = 5, global = 0, songMode = 0;
		std::vector<uint8_t> activations;	// every SET ACTIVE GLOBAL (0x56) taken, in order
		std::vector<Bytes> applied;			// the slot's stored global each 0x56 applied (B-071)
		uint32_t recvTaken = 0;	// dumps taken on SYSEX RECV (the RECV count, RAM 0x26a3c4)
		bool slow = false;		// dumps stay on their way (inFlight) until taken by hand
		int recording = -1;		// the recording mode the telemetry says (-1 unknown)
		int stepCursor = -1;	// STEP RECORDING's cursor (RAM 0x2bff09)
		std::vector<mmDesk::Key> keyLog;	// every key pressed, in order
		std::vector<Bytes> replies;
		std::vector<Bytes> ignored;
		std::vector<Bytes> inFlight;

		std::map<int, int> seen;
		void take(const Bytes& _m)
		{
			if(_m.size() > 6) ++seen[_m[6]];
			if(_m.size() < 8 || _m[4] != 3)
				return;
			const auto cmd = _m[6];
			if(cmd == 0x67 || cmd == 0x52 || cmd == 0x69 || cmd == 0x50)
			{
				if(screenWord == mmDesk::Screen::GlobalEdit && slow)
				{
					inFlight.push_back(_m);
					return;
				}
				if(screenWord == mmDesk::Screen::GlobalEdit)
				{
					slots[{cmd, _m[9]}] = _m;
					++recvTaken;
				}
				else
					ignored.push_back(_m);
				return;
			}
			if(cmd == 0x68 || cmd == 0x53 || cmd == 0x6a || cmd == 0x51)
			{
				const auto it = slots.find({static_cast<uint8_t>(cmd - 1), _m[7]});
				if(it != slots.end())
					replies.push_back(it->second);
				return;
			}
			if(cmd == 0x56 && _m.size() > 7)
			{
				global = _m[7];
				activations.push_back(_m[7]);
				applied.push_back(slots[{0x50, _m[7]}]);
				return;
			}
			if(cmd == 0x57 && _m.size() > 7)
			{
				pattern = _m[7];	// LOAD PATTERN while stopped: the machine switches at once
				return;
			}
			if(cmd == 0x71 && _m.size() > 9 && _m[7] == 0x10)
			{
				songMode = _m[8];	// SET STATUS: SONG or PATTERN mode
				return;
			}
			if(cmd == 0x70)
			{
				const uint8_t v = _m[7] == 0x04 ? pattern : _m[7] == 0x02 ? kit : _m[7] == 0x01 ? global : _m[7] == 0x10 ? songMode : 0;
				replies.push_back({0xf0, 0, 0x20, 0x3c, 3, 0, 0x72, _m[7], v, 0xf7});
			}
		}
	};

	ed::MmPattern emptyPattern(const uint8_t _slot)
	{
		ed::MmPattern p;
		p.position = _slot;
		for(auto& t : p.notes) t.fill(0xff);
		for(auto& r : p.lockRows) r.fill(0xff);
		p.midiNotes.fill(0xffff);
		p.chordNotes.fill(0xffff);
		for(size_t t = 0; t < 6; ++t)
			for(auto* a : {&p.arp, &p.midiArp})
			{
				a->speed[t] = 5;
				a->length[t] = 8;
				a->steps[t].fill(0x40);
			}
		return p;
	}

	// 0.9 wave 2: the DIGIPRO MGR session (mmWaveRecv.h): RECEIVE > ORG and ERASE by the panel, one job at a time
	void waveRecv()
	{
		using W = mmDesk::WaveRecv;
		std::puts("DIGIPRO MGR session");
		check(W::isReceiveMacro(W::receiveMacro(3)) && !W::isReceiveMacro(mmDesk::RecvSession::enterMacro(3)),
			"the receive macro is not SYSEX RECV's");
		check(W::eraseMacroWave(W::eraseMacro(2, -1)) == -1 && W::eraseMacroWave(W::eraseMacro(0, 63)) == 63
			&& !W::eraseMacroWave(W::receiveMacro(0)), "the erase macro names its position (ALL is -1)");
		{
			const auto k = W::receiveMacro(0), r = mmDesk::RecvSession::enterMacro(0);
			check(std::equal(r.begin(), r.end() - 4, k.begin()) && k.back() == mmDesk::Key::Enter, "the way into FILE is SYSEX RECV's, then DIGIPRO MGR");
		}
		W w;
		auto out = w.tick(0, screen(mmDesk::Screen::Main));
		check(out.keys.empty() && w.idle(), "nothing asked: idle");
		w.want({0xf0, 0x5d, 1, 0xf7});
		w.want({0xf0, 0x5d, 2, 0xf7});
		out = w.tick(10, screen(mmDesk::Screen::Main));
		check(out.keys == W::receiveMacro(0) && w.state() == W::State::Entering && w.queued() == 2, "from the main screen: the RECEIVE macro");
		size_t sent = 0;
		double t = 20;
		for(; t < 20000 && w.state() != W::State::Parked; t += 10)
			sent += w.tick(t, screen(mmDesk::Screen::GlobalEdit)).sends.size();
		check(w.state() == W::State::Parked && sent == 0, "parked once the keys are through and the screen settled; nothing sent before");
		out = w.tick(t, screen(mmDesk::Screen::GlobalEdit));
		check(out.sends.size() == 2 && w.queued() == 0, "both dumps go in one RECEIVE");
		bool wrote = false;
		for(t += 10; t < 40000 && !wrote; t += 10)
			wrote = w.tick(t, screen(mmDesk::Screen::GlobalEdit)).keys == W::writeKeys();
		check(wrote && w.state() == W::State::Writing, "quiet: [EXIT/NO] writes the waveforms");
		bool left = false;
		const double wroteAt = t;
		for(; t < 60000 && !left; t += 10)
			left = w.tick(t, screen(mmDesk::Screen::GlobalEdit)).keys == W::exitKeys();
		check(left && t - wroteAt >= w.writeMs, "EXIT back after the writing time");
		bool finished = false;
		for(; t < 70000 && !finished; t += 10)
			finished = w.tick(t, screen(mmDesk::Screen::Main)).finished;
		check(finished && w.idle(), "back on the main screen: the job is finished");

		w.erase(5);
		out = w.tick(t, screen(mmDesk::Screen::Other));
		check(out.keys == W::exitKeys() && w.state() == W::State::ToMain, "an erase from another screen: EXIT first");
		bool macro = false;
		for(t += 10; t < 80000 && !macro; t += 10)
		{
			out = w.tick(t, screen(mmDesk::Screen::Main));
			macro = W::eraseMacroWave(out.keys) == 5;
		}
		check(macro, "then the ERASE macro for W06");
		finished = false;
		bool anySend = false;
		for(; t < 120000 && !finished; t += 10)
		{
			out = w.tick(t, screen(w.state() == W::State::Leaving ? mmDesk::Screen::Main : mmDesk::Screen::GlobalEdit));
			anySend = anySend || !out.sends.empty();
			finished = out.finished;
		}
		check(finished && !anySend && w.idle(), "the erase ends with nothing sent");

		W f;
		f.want({0xf0, 0x5d, 3, 0xf7});
		bool gaveUp = false;
		for(double u = 0; u < 60000 && !gaveUp; u += 10)
			gaveUp = f.tick(u, screen(mmDesk::Screen::Main)).gaveUp;
		check(gaveUp && f.queued() == 0 && f.quiet() && !f.idle(), "a screen that never comes: given up, the panel left alone");
	}

	// 0.9 wave 2: the adapter's DigiPRO way (sendWaves, eraseWave, waveWork, wavesSendNow) on the emulator and over HW MIDI
	void waveDesk()
	{
		using W = mmDesk::WaveRecv;
		constexpr uint8_t waveDump = 0x5d;
		std::puts("DigiPRO manager through the adapter");
		std::vector<float> saw(256);
		for(size_t i = 0; i < saw.size(); ++i)
			saw[i] = static_cast<float>(i) / 256.f - 0.5f;
		std::string why;
		const auto wave = ed::mmWaveFromCycle(saw, 7, "SAW", why);
		check(wave.has_value(), "a waveform to send");
		if(!wave)
			return;
		const auto dump = ed::encodeMmWave(*wave);
		double now = 0;
		auto screenWord = mmDesk::Screen::Main;
		bool onWaves = false;
		std::vector<Bytes> taken, wire;
		std::vector<int> erased;
		mmDesk::Desk::Port port;
		port.device.sendSysex = [&](const Bytes& _b)
		{
			wire.push_back(_b);
			if(_b.size() > 6 && _b[6] == waveDump && onWaves && screenWord == mmDesk::Screen::GlobalEdit)
				taken.push_back(_b);
		};
		port.device.sendParam = [](uint8_t, uint8_t, uint8_t, uint8_t) {};
		port.device.sendNrpn = [](uint8_t, uint8_t, uint8_t) {};
		bool recvMacro = false;
		port.device.pressKeys = [&](const std::vector<mmDesk::Key>& _k)
		{
			if(W::isReceiveMacro(_k))
			{
				onWaves = true;
				screenWord = mmDesk::Screen::GlobalEdit;
			}
			else if(const auto e = W::eraseMacroWave(_k))
			{
				onWaves = true;
				erased.push_back(*e);
				screenWord = mmDesk::Screen::GlobalEdit;
			}
			else if(mmDesk::RecvSession::isEnterMacro(_k))
			{
				recvMacro = true;
				screenWord = mmDesk::Screen::GlobalEdit;
			}
			else if(_k == mmDesk::RecvSession::exitKeys())
			{
				onWaves = false;
				screenWord = mmDesk::Screen::Main;
			}
			return true;
		};
		port.toPage = [&](const Value& _v) { g_published.push_back(_v); };
		port.device.nowMs = [&] { return now; };
		{
			mmDesk::Desk d(port);
			d.onPageMessage(*ed::json::parse(R"({"op":"ready"})"));
			d.setProbe(mmDesk::Desk::Probe::Running);
			const auto run = [&](const double _ms)
			{
				for(double t = 0; t < _ms; t += 10)
				{
					now += 10;
					d.onTelemetry(screen(screenWord));
					d.tick();
				}
			};
			run(200);
			check(d.machine().sendWaves({dump}).empty(), "the emulator takes waveform dumps");
			check(d.machine().waveWork().queued == 1 && d.machine().waveWork().finished == 0, "one waits");
			for(int i = 0; i < 3000 && d.machine().waveWork().finished == 0; ++i)
				run(10);
			check(d.machine().waveWork().finished == 1 && !d.machine().waveWork().busy, "the receive job ends");
			check(taken.size() == 1 && taken[0] == dump && !recvMacro, "the dump reached DIGIPRO MGR > RECEIVE, not SYSEX RECV");
			check(d.machine().eraseWave(7).empty(), "an erase is taken");
			for(int i = 0; i < 3000 && d.machine().waveWork().finished == 1; ++i)
				run(10);
			check(d.machine().waveWork().finished == 2 && erased == std::vector<int>{7}, "the panel erased W08");
			check(!d.machine().eraseWave(64).empty(), "no position 65");

			// B-195: while a waveform's dump may be on its way back (a 0x5E sent), the desk asks the machine nothing: a
			// Monomachine that makes a status reply while it sends the dump can hang (mmDigiproManagerFirmwareTest)
			const auto asked = [&](const uint8_t _cmd)
			{
				int n = 0;
				for(const auto& m : wire)
					n += m.size() > 6 && m[6] == _cmd;
				return n;
			};
			wire.clear();
			run(1500);
			check(asked(0x70) > 0, "the desk polls the machine's status");
			check(d.machine().sendAsIs(ed::mmWaveRequest(7), false).empty() && asked(0x5e) == 1, "a waveform request goes");
			wire.clear();
			run(1500);
			check(asked(0x70) == 0, "no status poll while the waveform's dump may be coming (B-195)");
			d.onDeviceSysex(dump);
			run(1500);
			check(asked(0x70) > 0, "the dump is in: the polls go on");
			check(d.machine().sendAsIs(ed::mmWaveRequest(9), false).empty(), "a request for a factory waveform (no answer)");
			wire.clear();
			run(2000);
			check(asked(0x70) == 0, "no poll while its dump could still come");
			run(1500);
			check(asked(0x70) > 0, "the polls go on once a whole dump's time is over");

			// B-195 (the full firmware E2E): a waveform asked for while SYSEX RECV is parked (an edit just went) waits
			// for that session to leave, then goes; the two sessions never wait for each other
			recvMacro = false;
			taken.clear();
			const auto finishedBefore = d.machine().waveWork().finished;
			check(d.machine().sendAsIs(ed::mmLoadKit(3), true).empty(), "a dump for SYSEX RECV");
			for(int i = 0; i < 300 && !recvMacro; ++i)
				run(10);
			run(200);
			check(recvMacro && screenWord == mmDesk::Screen::GlobalEdit, "SYSEX RECV is open, the session parked");
			check(d.machine().sendWaves({dump}).empty(), "a waveform while SYSEX RECV is parked");
			for(int i = 0; i < 3000 && d.machine().waveWork().finished == finishedBefore; ++i)
				run(10);
			check(d.machine().waveWork().finished == finishedBefore + 1 && taken.size() == 1,
				"SYSEX RECV left, then the waveform reached DIGIPRO MGR > RECEIVE (B-195)");
		}
		{
			mmDesk::Desk d(port, mmDesk::wireProfile());
			d.onPageMessage(*ed::json::parse(R"({"op":"ready"})"));
			wire.clear();
			check(d.machine().sendWaves({dump}).empty() && !d.machine().waveWork().waitsFor.empty() && d.machine().waveWork().queued == 1,
				"over HW MIDI the dump waits for the person's RECEIVE");
			check(!d.machine().eraseWave(3).empty(), "over HW MIDI the editor cannot erase (the panel's ERASE)");
			for(int i = 0; i < 20; ++i)
			{
				now += 100;
				d.tick();
			}
			bool early = false;
			for(const auto& m : wire)
				early = early || (m.size() > 6 && m[6] == waveDump);
			check(!early, "nothing goes before the person says so");
			check(d.machine().wavesSendNow().empty() && !wire.empty() && wire.back() == dump && d.machine().waveWork().queued == 0
				&& d.machine().waveWork().finished == 1, "Send: the dump goes");
		}
	}

	void desk()
	{
		std::puts("desk against a scripted machine");
		FakeMachine m;
		for(uint8_t s = 0; s < 128; ++s)
		{
			m.slots[{0x67, s}] = ed::encodeMmPattern(emptyPattern(s));
			ed::MmKit k;
			k.position = s;
			k.machines.fill(1);
			k.trigPos.fill(0xff);
			m.slots[{0x52, s}] = ed::encodeMmKit(k);
		}
		for(uint8_t s = 0; s < 24; ++s)
		{
			ed::MmSong so;
			so.position = s;
			so.rows[0].bytes[0] = 0xff;
			// An END row as the firmware writes it: no tempo change (0xffff), the contract's null.
			so.rows[0].bytes[ed::mmSongRow::g_tempo] = so.rows[0].bytes[ed::mmSongRow::g_tempo + 1] = 0xff;
			m.slots[{0x69, s}] = ed::encodeMmSong(so);
		}
		for(uint8_t s = 0; s < 8; ++s)
		{
			ed::MmGlobal g;
			g.position = s;
			m.slots[{0x50, s}] = ed::encodeMmGlobal(g);
		}
		double now = 0;
		std::vector<Value> page;
		std::vector<std::tuple<uint8_t, uint8_t, uint8_t, uint8_t>> params;
		mmDesk::Desk::Port port;
		port.device.sendSysex = [&](const Bytes& _b) { m.take(_b); };
		port.device.sendParam = [&](uint8_t _t, uint8_t _p, uint8_t _i, uint8_t _v) { params.emplace_back(_t, _p, _i, _v); };
		port.device.sendNrpn = [](uint8_t, uint8_t, uint8_t) {};
		port.device.pressKeys = [&](const std::vector<mmDesk::Key>& _k)
		{
			m.keysPressed += static_cast<int>(_k.size());
			m.keyLog.insert(m.keyLog.end(), _k.begin(), _k.end());
			if(mmDesk::RecvSession::isEnterMacro(_k))
				m.screenWord = mmDesk::Screen::GlobalEdit;
			else if(_k == mmDesk::RecvSession::exitKeys())
				m.screenWord = mmDesk::Screen::Main;
			return true;
		};
		port.toPage = [&](const Value& _v) { page.push_back(_v); g_published.push_back(_v); };
		port.device.nowMs = [&] { return now; };
		auto noNotes = port;
		std::vector<std::array<uint8_t, 3>> notes;
		port.device.sendNote = [&](uint8_t _c, uint8_t _n, uint8_t _v) { notes.push_back({_c, _n, _v}); };
		mmDesk::Desk d(port);
		const auto run = [&](const double _ms)
		{
			for(double t = 0; t < _ms; t += 10)
			{
				now += 10;
				mmDesk::Telemetry tel = screen(m.screenWord);
				tel.recvCount = m.recvTaken;
				tel.recording = m.recording;
				tel.stepCursor = m.stepCursor;
				d.onTelemetry(tel);
				d.tick();
				auto replies = std::move(m.replies);
				m.replies.clear();
				for(const auto& r : replies)
					d.onDeviceSysex(r);
			}
		};
		const auto msg = [&](const std::string& _json) { d.onPageMessage(*ed::json::parse(_json)); };
		msg(R"({"op":"ready"})");
		msg(R"({"op":"set","kind":"pattern","doc":{}})");
		const auto lastResult = [&]
		{
			for(auto it = page.rbegin(); it != page.rend(); ++it)
				if(it->find("type")->asString() == "result")
					return *it;
			return Value();
		};
		check(!lastResult().find("ok")->asBool(), "busy before the engine is ready");
		d.setProbe(mmDesk::Desk::Probe::Running);
		run(400);
		check(d.currentPattern() == 3 && d.currentKit() == 5, "status: pattern and kit");
		std::printf("  (loaded %zu, fake decode %d)", d.loaded(), (int)ed::decodeMmPattern(m.slots[{0x67, 3}]).has_value());
		for(const auto& [c, n] : m.seen) std::printf(" %02x:%d", c, n);
		std::printf("\n");
		check(d.pattern(3).has_value(), "the current pattern loaded first");

		// B-169: MIDI Learn's global targets are the page's own commands (swing here; the multi envelope, tune and tempo
		// have the same path)
		{
			check(mmDesk::Desk::learnGlobals().size() == static_cast<size_t>(mmDesk::g_mmLearnGlobals)
				&& mmDesk::Desk::learnGlobals()[0].name == "TEMPO" && mmDesk::Desk::learnGlobals()[7].name == "SWING",
				"the learn globals are as many as the setup spec says, named as the page");
			const auto absolute = static_cast<uint8_t>(deskCore::LearnMode::Absolute);
			d.applyLearnGlobals({{7, absolute, false, 127}});
			check(d.pattern(3) && d.pattern(3)->swingAmount == 30, "a learned CC sets the pattern's swing through the swing command (80 %)");
			d.applyLearnGlobals({{7, absolute, false, 0}});
			check(d.pattern(3) && d.pattern(3)->swingAmount == 0, "and back to 50 %");
			d.applyLearnGlobals({{99, absolute, false, 5}});
			run(2000);
			// part 2: the pattern's and the tracks' transpose, the arpeggiator, ASSIGN and the MIDI page, each through its own command
			const auto& list = mmDesk::Desk::learnGlobals();
			const auto idOf = [&](const std::string& _name)
			{
				for(size_t i = 0; i < list.size(); ++i)
					if(list[i].name == _name)
						return static_cast<uint16_t>(i);
				check(false, ("a learn global named " + _name).c_str());
				return uint16_t{0};
			};
			// the actions: a press is the page's own command
			const auto press = [&](const std::string& _name) { d.applyLearnGlobals({{idOf(_name), absolute, false, 100, true}}); run(300); };
			check(idOf("PLAY") == 591 && idOf("T1 MUTE") == 613 && idOf("M6 SELECT") == 636, "the actions follow the values, their ids fixed");
			page.clear();
			press("M2 SELECT");
			check(std::any_of(page.begin(), page.end(), [](const Value& _m) { return _m.find("type")->asString() == "selectTrack" && _m.find("t")->asNumber() == 7; }),
				"a track key asks the page to select the track");
			const auto pick = [&](const std::string& _name, const uint8_t _cc) { d.applyLearnGlobals({{idOf(_name), absolute, false, _cc}}); run(200); };
			check(list.size() == static_cast<size_t>(mmDesk::g_mmLearnGlobals), "the table has the count the setup spec says");
			for(const char* name : {"M3 CC4 NUMBER", "M1 CHANNEL", "T6 KEY", "M6 TRANSPOSE", "T1 ARP RANGE", "T1 ARP OJMP", "T1 ARP PLAY", "T1 ARP TRIGS", "M1 ARP STEP 16",
				"T2 ASSIGN JOY U 2 DEST", "T2 ASSIGN KEY 1 PAGE", "T1 ASSIGN MIRROR", "T1 ASSIGN LPF", "M1 MIDI PCHG", "M6 MIDI CC4", "T6 ASSIGN VEL 2 ADD"})
				check(std::any_of(list.begin(), list.end(), [&](const deskCore::LearnGlobalSpec& _s) { return _s.name == name; }), (std::string("the page's name ") + name + " is a learn global").c_str());
			check(std::none_of(list.begin(), list.end(), [](const deskCore::LearnGlobalSpec& _s) { return _s.name == "M1 ARP TRIGS"; }), "a MIDI arpeggiator has no TRIGS");
			pick("PATTERN TRANSPOSE", 127);
			check(d.pattern(3)->patternTranspose == 63, "a learned CC moves the pattern transpose over -64..63");
			pick("T1 SCALE", 127);
			check(d.pattern(3)->transpose.scale[0] == 3, "a list (the scale) takes the CC range across its entries");
			pick("T2 ARP MODE", 127);
			pick("T2 ARP MODE", 0);
			pick("T2 ARP MODE", 64);
			check(d.pattern(3)->arp.mode[1] == 2, "the arpeggiator mode: the middle of the range is the third of four entries");
			pick("T1 ARP STEP 3", 127);
			check(d.pattern(3)->arp.steps[0][2] == ed::g_mmArpStepMuted, "the top of an arpeggiator step is muted");
			pick("T1 ARP STEP 3", 40);
			check(d.pattern(3)->arp.steps[0][2] == 40, "and below it the step's value");
			pick("M1 ARP SPEED", 127);
			check(d.pattern(3)->midiArp.speed[0] == 127, "a MIDI track's arpeggiator is its own block");
			pick("T1 ARP LENGTH", 0);
			check(d.pattern(3)->arp.length[0] == 1, "LENGTH starts at 1");
			// B-189: OJMP is bits 3-6 of the play byte, as the firmware reads it (one step is 0x08 above PLAY's bits)
			pick("T1 ARP PLAY", 127);
			pick("T1 ARP OJMP", 0);
			const auto playOnly = d.pattern(3)->arp.playOjmp[0];
			pick("T1 ARP OJMP", 127);
			check(d.pattern(3)->arp.playOjmp[0] == (playOnly | 0x78), "the top of OJMP (15) is bits 3-6 of the play byte, PLAY's bits stay");
			pick("T1 ARP OJMP", 0);
			check(d.pattern(3)->arp.playOjmp[0] == playOnly, "OJMP 0 clears them");
		}

		// Edit pattern 3: add a trig. It goes out on SYSEX RECV and is confirmed.
		auto p = *d.pattern(3);
		p.pitch[0] = p.amp[0] = p.filter[0] = p.lfo[0] = 1;
		p.notes[0][0] = 60;
		const auto doc = ed::json::write(ed::mmPatternToJson(p));
		msg(R"({"op":"set","id":7,"kind":"pattern","doc":)" + doc + "}");
		check(lastResult().find("ok")->asBool(), "set pattern accepted");
		run(1000);
		check(m.keysPressed >= 36 && d.recvParked(), "the desk drove the machine to SYSEX RECV");
		auto stored = p;
		stored.kit = m.kit;	// B-053: the dump of the pattern that plays links the kit that plays
		check(m.slots[{0x67, 3}] == ed::encodeMmPattern(stored), "the machine holds the edited pattern");
		run(300);
		check(d.lastRoundTripMs() > 0, "read back and confirmed");
		run(3500);
		check(m.screenWord == mmDesk::Screen::Main && !d.recvParked(), "left SYSEX RECV when idle");

		// Bug 4 (the user journeys): a panel key pressed while the machine is still taking a dump on SYSEX RECV is lost
		// (mmDeskFirmwareTest parked). Review 1 (B-092): RECORD then waits for the panel, as PLAY and STOP do (0.3.4),
		// and is pressed once the dump is in; RECORD again while it waits cancels it.
		{
			m.slow = true;
			m.recording = 0;
			p.notes[0][0] = 62;
			msg(R"({"op":"set","id":8,"kind":"pattern","doc":)" + ed::json::write(ed::mmPatternToJson(p)) + "}");
			for(int i = 0; i < 100 && m.inFlight.empty(); ++i)
				run(10);
			check(d.recvParked() && !m.inFlight.empty(), "parked, the dump on its way");
			const int keys0 = m.keysPressed;
			msg(R"({"op":"record","mode":"grid"})");
			check(lastResult().find("ok")->asBool() && lastResult().find("note")->asString() == "The machine is taking an edit (SYSEX RECV): it follows in a moment."
				&& m.keysPressed == keys0, "B-092: RECORD while the dump is taken: accepted, waits as PLAY does (no key yet)");
			msg(R"({"op":"record","mode":"off"})");
			check(lastResult().find("ok")->asBool() && lastResult().find("note")->asString() == "RECORD cancelled: it was waiting for the panel." && m.keysPressed == keys0,
				"B-092: RECORD again while it waits: cancelled");
			msg(R"({"op":"record","mode":"grid"})");
			check(lastResult().find("ok")->asBool() && m.keysPressed == keys0, "RECORD again: waits");
			// 0.3.4: PLAY then STOP now: accepted, they wait for the panel (the newest, STOP, goes once the dump is in)
			msg(R"({"op":"play"})");
			check(lastResult().find("ok")->asBool() && m.keysPressed == keys0, "PLAY while the dump is taken: accepted, waits (no key yet)");
			msg(R"({"op":"stop"})");
			check(lastResult().find("ok")->asBool() && m.keysPressed == keys0, "then STOP: accepted, waits in PLAY's place");
			m.slow = false;
			for(auto& b : std::exchange(m.inFlight, {}))
				m.take(b);
			run(20);
			check(m.keysPressed == keys0, "B-099: taken, the machine still settling: nothing pressed yet");
			run(100);
			check(m.keysPressed == keys0 + 2, ("taken and settled: the waiting STOP and the waiting RECORD are pressed, once each (PLAY is not): " + std::to_string(m.keysPressed - keys0)).c_str());
			run(200);
			check(m.keysPressed == keys0 + 2, "and nothing more");
			m.recording = -1;
			run(3500);
		}

		// a take is an undo step of its own (deskCore, Machine::takeOf)
		{
			const auto count = [&] { return d.coreState().history().size(); };
			m.recording = 0;
			run(5000);
			const auto start = *d.pattern(3);
			const auto before = count();
			m.recording = 2;
			run(1200);
			check(count() == before, "a take without a note yet: no undo step");
			auto hit = start;
			hit.swingAmount = static_cast<uint8_t>(start.swingAmount == 10 ? 11 : 10);
			m.slots[{0x67, 3}] = ed::encodeMmPattern(hit);
			run(1200);
			auto more = hit;
			more.swingAmount = 20;
			m.slots[{0x67, 3}] = ed::encodeMmPattern(more);
			m.recording = 0;
			run(500);
			check(count() == before + 1 && *d.pattern(3) == more, "what the machine recorded, the last of it read after REC is off: one step");
			msg(R"({"op":"undo"})");
			check(lastResult().find("ok")->asBool() && count() == before && *d.pattern(3) == start, "undo takes the take back, and only that");
			run(6000);
			check(*d.pattern(3) == start, "and the machine has it");
			m.recording = -1;
			run(3500);
		}

		// 0.6 wave 7: STEP RECORDING (STOP held + RECORD) with TRACK t in focus, its keys, and LIVE RECORDING's erase
		// (EXIT held), as the machine's keys from the mode it is in (mmEditorProbeFirmwareTest recording).
		{
			using K = mmDesk::Key;
			const auto keysOf = [&](const std::string& _json)
			{
				m.keyLog.clear();
				msg(_json);
				return m.keyLog;
			};
			const auto lastTelemetry = [&]
			{
				for(auto it = page.rbegin(); it != page.rend(); ++it)
					if(it->find("type")->asString() == "telemetry")
						return *it;
				return Value();
			};
			m.recording = 0;
			run(50);
			check(keysOf(R"({"op":"record","mode":"live","t":2,"vel":100,"pitch":12})") == std::vector<K>{K::LiveRecord} && lastResult().find("ok")->asBool(),
				"First hit starts: RECORD + PLAY");
			check(!notes.empty() && notes.back() == std::array<uint8_t, 3>{2, 60, 100}, "and right behind it the note that was played");
			msg(R"({"op":"noteOff","t":2,"pitch":12})");
			notes.clear();
			check(keysOf(R"({"op":"record","mode":"step","t":2})") == std::vector<K>{K::Track3, K::StepRecord} && lastResult().find("ok")->asBool(),
				"step from off: TRACK 3, then STOP held + RECORD");
			check(keysOf(R"({"op":"stepKey","key":"right"})").empty() && !lastResult().find("ok")->asBool(), "a step key refused until the machine is in it");
			m.recording = 3;
			m.stepCursor = 0;
			run(100);
			auto tel = lastTelemetry();
			check(tel.find("record")->asString() == "step" && tel.find("stepAt")->asNumber() == 0, "the telemetry says step, the cursor at 0");
			m.stepCursor = 1;
			run(100);
			check(lastTelemetry().find("stepAt")->asNumber() == 1, "a cursor move is published (the playhead stands)");
			check(keysOf(R"({"op":"stepKey","key":"right"})") == std::vector<K>{K::Right}, "RIGHT: a rest");
			check(keysOf(R"({"op":"stepKey","key":"left"})") == std::vector<K>{K::Left}, "LEFT: back");
			check(keysOf(R"({"op":"stepKey","key":"clear"})") == std::vector<K>{K::Enter}, "clear: ENTER");
			check(keysOf(R"({"op":"record","mode":"step","t":4})") == std::vector<K>{K::Track5}, "step again with another track: the focus only");
			check(keysOf(R"({"op":"liveErase","t":0,"on":true})").empty() && !lastResult().find("ok")->asBool(), "erase refused outside LIVE RECORDING");
			check(keysOf(R"({"op":"record","mode":"off"})") == std::vector<K>{K::Record}, "off from step: RECORD");
			m.recording = 0;
			m.stepCursor = 1;	// RAM keeps it
			run(100);
			check(lastTelemetry().find("stepAt")->isNull(), "out of step recording: no cursor");
			check(keysOf(R"({"op":"record","mode":"live"})") == std::vector<K>{K::LiveRecord}, "live from off");
			m.recording = 2;
			run(100);
			check(keysOf(R"({"op":"liveErase","t":1,"on":true})") == std::vector<K>{K::Track2, K::ExitDown}, "erase on: TRACK 2, EXIT down");
			check(keysOf(R"({"op":"liveErase","t":3,"on":true})") == std::vector<K>{K::Track4}, "another track: the focus moves, EXIT stays down");
			check(keysOf(R"({"op":"liveErase","t":3,"on":false})") == std::vector<K>{K::ExitUp}, "off: EXIT up");
			check(keysOf(R"({"op":"liveErase","t":3,"on":false})").empty(), "off again: nothing");
			// the page says every 250 ms that Delete is still held; a page that goes quiet (closed, reloaded) lets EXIT go
			keysOf(R"({"op":"liveErase","t":2,"on":true})");
			m.keyLog.clear();
			for(int i = 0; i < 6; ++i)
			{
				run(250);
				msg(R"({"op":"liveErase","t":2,"on":true})");
			}
			check(m.keyLog.empty(), "held with the page's word every 250 ms: nothing let go, nothing pressed again");
			run(1200);
			check(m.keyLog == std::vector<K>{K::ExitUp}, "no word for over a second: EXIT up");
			keysOf(R"({"op":"liveErase","t":2,"on":true})");
			m.keyLog.clear();
			msg(R"({"op":"ready"})");
			run(20);
			check(m.keyLog == std::vector<K>{K::ExitUp}, "the page (re)attached: EXIT up");
			keysOf(R"({"op":"liveErase","t":0,"on":true})");
			m.keyLog.clear();
			m.recording = 0;
			run(100);
			check(m.keyLog == std::vector<K>{K::ExitUp}, "recording over: EXIT let go");
			check(keysOf(R"({"op":"record","mode":"step"})") == std::vector<K>{K::StepRecord}, "step without t: the focus as it is");
			m.recording = 2;
			run(50);
			check(keysOf(R"({"op":"record","mode":"step","t":0})") == std::vector<K>{K::Track1, K::Record, K::Record, K::StepRecord}, "step from live: off first (RECORD twice)");
			m.recording = -1;
			m.stepCursor = -1;
			run(200);
		}

		// Invalid: 63 locked parameters.
		auto badDoc = ed::mmPatternToJson(p);
		Value locks = Value::array();
		for(int n = 0; n < 63; ++n)
		{
			Value l = Value::object();
			l.set("track", n / 64);
			l.set("page", (n / 8) % 8);
			l.set("param", n % 8);
			l.set("steps", Value::array());
			locks.push(std::move(l));
		}
		Value rebuilt = Value::object();
		for(const auto& [k, v] : badDoc.asObject())
			rebuilt.set(k, k == "locks" ? locks : v);
		const auto sentBefore = m.seen[0x67];
		msg(R"({"op":"set","id":8,"kind":"pattern","doc":)" + ed::json::write(rebuilt) + "}");
		run(100);
		check(m.seen[0x67] == sentBefore, "nothing sent for it");
		check(!lastResult().find("ok")->asBool(), "a document with more than 62 locks is refused, nothing sent");
		check(m.ignored.empty(), "no dump ever reached a normal screen");

		// Select while stopped.
		msg(R"({"op":"select","id":9,"p":10})");
		run(50);	// P6: the current pattern is what the machine reports, not what was asked for
		check(d.currentPattern() == 10, "select while stopped switches at once (status says so)");
		bool sawMachine = false;
		for(const auto& v : page)
			sawMachine |= v.find("type")->asString() == "machine";
		check(sawMachine, "machine documents are published");

		// The note intent (deskCore/deskNotes.h): a MIDI note on the track's own channel, 48 + pitch.
		const auto error = [&]() -> std::string
		{
			const auto r = lastResult();
			const auto* e = r.find("errors");
			return e && e->isArray() && !e->asArray().empty() ? e->asArray()[0].asString() : "";
		};
		msg(R"({"op":"noteOn","id":20,"t":2,"vel":90,"pitch":7})");
		check(lastResult().find("ok")->asBool() && notes.size() == 1 && notes[0] == std::array<uint8_t, 3>{2, 55, 90},
			("noteOn: T3 on base + 2, MIDI note 48 + 7 " + error()).c_str());
		msg(R"({"op":"noteOn","id":21,"t":2,"vel":80,"pitch":12})");
		check(notes.size() == 2 && notes[1] == std::array<uint8_t, 3>{2, 60, 80}, "noteOn: a second pitch on the track sounds with the first (POLY)");
		msg(R"({"op":"noteOn","id":22,"t":2,"vel":70,"pitch":7})");
		check(notes.size() == 4 && notes[2] == std::array<uint8_t, 3>{2, 55, 0} && notes[3] == std::array<uint8_t, 3>{2, 55, 70},
			"noteOn: the same pitch again ends its note first");
		msg(R"({"op":"noteOff","id":23,"t":2,"pitch":12})");
		check(lastResult().find("ok")->asBool() && notes.size() == 5 && notes[4] == std::array<uint8_t, 3>{2, 60, 0}, "noteOff: that pitch's note off");
		msg(R"({"op":"noteOff","id":24,"t":2})");
		check(notes.size() == 6 && notes[5] == std::array<uint8_t, 3>{2, 55, 0}, "noteOff without pitch: every note of the track");
		msg(R"({"op":"noteOff","id":25,"t":2,"pitch":7})");
		check(lastResult().find("ok")->asBool() && notes.size() == 6, "noteOff: nothing sounds, nothing sent");
		msg(R"({"op":"noteOn","id":26,"t":2,"vel":70,"pitch":-49})");
		check(!lastResult().find("ok")->asBool() && notes.size() == 6, "noteOn: a pitch out of range is refused by the table");
		{
			mmDesk::Desk none(noNotes);
			none.onPageMessage(*ed::json::parse(R"({"op":"ready"})"));
			none.setProbe(mmDesk::Desk::Probe::Running);
			none.onPageMessage(*ed::json::parse(R"({"op":"noteOn","id":27,"t":0,"vel":100,"pitch":0})"));
			check(!lastResult().find("ok")->asBool(), "noteOn: an engine without notes refuses");
		}

		// B-051: CHANNEL SPAN 0 in the active global (GLOBAL › MIDI on the page): no track has a MIDI channel of its own.
		// A sound value goes as a kit dump to the slot (then LOAD KIT), never as a CC another track might take; mutes and
		// notes are refused with the reason. Back to 6: CCs again.
		{
			msg(R"({"op":"globalMidi","id":40,"span":0})");
			check(lastResult().find("ok")->asBool(), ("globalMidi: CHANNEL SPAN 0 taken " + error()).c_str());
			run(4000);
			const auto* g = d.documents().globals.count(0) ? &d.documents().globals.at(0) : nullptr;
			check(g && g->channelSpan == 0 && m.slots[{0x50, 0}] == ed::encodeMmGlobal(*g), "the machine's global holds CHANNEL SPAN 0");
			params.clear();
			const auto kitDumps = m.seen[0x52];
			msg(R"({"op":"param","id":41,"k":5,"t":2,"page":1,"i":3,"v":99})");
			check(lastResult().find("ok")->asBool(), ("param on T3 taken " + error()).c_str());
			run(4000);
			check(params.empty(), "span 0: no CC for T3's value");
			check(m.seen[0x52] > kitDumps && ed::decodeMmKit(m.slots[{0x52, 5}])->tracks[2].pages[1][3] == 99, "span 0: T3's value reaches the kit slot as a dump");
			msg(R"({"op":"mute","id":42,"t":2,"on":true})");
			check(!lastResult().find("ok")->asBool() && error().find("no MIDI channel of its own") != std::string::npos, "span 0: T3's mute is refused with the reason");
			const auto n0 = notes.size();
			msg(R"({"op":"noteOn","id":43,"t":0,"vel":90,"pitch":7})");
			check(!lastResult().find("ok")->asBool() && notes.size() == n0, "span 0: no note for T1");
			msg(R"({"op":"globalMidi","id":44,"span":6})");
			run(4000);
			params.clear();
			msg(R"({"op":"param","id":45,"k":5,"t":2,"page":1,"i":3,"v":98})");
			run(500);
			check(params.size() == 1 && std::get<0>(params[0]) == 2 && std::get<3>(params[0]) == 98, "span 6: T3's value is its CC again");
			// B-169 part 2: ASSIGN and the MIDI page through their own commands (kit edits, so here where the kit is pushed to the slot)
			{
				const auto& list = mmDesk::Desk::learnGlobals();
				const auto pick = [&](const std::string& _name, const uint8_t _cc)
				{
					for(size_t i = 0; i < list.size(); ++i)
						if(list[i].name == _name)
							d.applyLearnGlobals({{static_cast<uint16_t>(i), static_cast<uint8_t>(deskCore::LearnMode::Absolute), false, _cc}});
				};
				pick("T1 ASSIGN VEL 1 PAGE", 127);
				pick("T1 ASSIGN VEL 2 ADD", 127);
				pick("T3 ASSIGN HPF", 0);
				pick("M2 MIDI VEL", 127);
				run(4000);
				const auto kit = ed::decodeMmKit(m.slots[{0x52, 5}]);
				check(kit && kit->assignPage[0][8] == 8 && kit->assignAdd[0][9] == 63 && !((kit->hpfMask >> 2) & 1) && d.workingKit() && d.workingKit()->tracks[1].midi[1] == 127,
					"ASSIGN rows and flags reach the kit slot, the MIDI page the working kit");
			}
		}

		// The 0.5.0 gate (mm-global-slot): another GLOBAL slot made active while a dump of the active one is on its way
		// on SYSEX RECV. Its read-back makes the slot active again once RECV is left; that must be the one chosen, not
		// the old one over it.
		{
			run(4000);
			check(d.currentGlobal() == 0 && !d.recvParked(), "GLOBAL 1 active, RECV left");
			m.slow = true;
			msg(R"({"op":"globalMidi","id":46,"span":5})");
			for(int i = 0; i < 200 && m.inFlight.empty(); ++i)
				run(10);
			check(d.recvParked() && !m.inFlight.empty(), "an edit of GLOBAL 1: its dump on its way on SYSEX RECV");
			m.activations.clear();
			msg(R"({"op":"globalSlot","id":47,"slot":1})");
			check(lastResult().find("ok")->asBool() && m.activations.empty(), ("GLOBAL 2 chosen: waits for RECV to be left " + error()).c_str());
			m.slow = false;
			for(auto& b : std::exchange(m.inFlight, {}))
				m.take(b);
			run(6000);
			std::string order;
			for(const auto a : m.activations) order += " " + std::to_string(a + 1);
			order += "; machine " + std::to_string(m.global + 1) + ", desk " + std::to_string(d.currentGlobal() + 1);
			check(m.global == 1 && d.currentGlobal() == 1, ("GLOBAL 2 stays active after GLOBAL 1's read-back (0x56:" + order + ")").c_str());
			msg(R"({"op":"globalSlot","id":48,"slot":0})");
			run(2000);
			check(m.global == 0 && d.currentGlobal() == 0, "back to GLOBAL 1");
		}

		// B-071: an imported dump of the active global waits for its re-activation (0x56) until it is in; a slot chosen
		// meanwhile, with RECV still idle, goes at once and that re-activation never goes over it.
		{
			run(4000);
			check(d.currentGlobal() == 0 && !d.recvParked(), "GLOBAL 1 active, RECV left");
			auto g = d.documents().globals.at(0);
			g.channelSpan = 4;
			m.activations.clear();
			check(d.machine().sendAsIs(ed::encodeMmGlobal(g), true).empty(), "an imported GLOBAL 1 dump is taken");
			msg(R"({"op":"globalSlot","id":49,"slot":1})");
			run(8000);
			std::string order;
			for(const auto a : m.activations) order += " " + std::to_string(a + 1);
			check(m.global == 1 && d.currentGlobal() == 1 && !m.activations.empty() && m.activations.back() == 1,
				("GLOBAL 2 chosen while the import waits stays active (0x56:" + order + ")").c_str());
			msg(R"({"op":"globalSlot","id":50,"slot":0})");
			run(2000);
			m.activations.clear();
			m.applied.clear();
			g.channelSpan = 6;
			check(d.machine().sendAsIs(ed::encodeMmGlobal(g), true).empty(), "an imported GLOBAL 1 dump again");
			run(8000);
			check(m.activations.size() == 1 && m.activations[0] == 0 && m.applied[0] == ed::encodeMmGlobal(g),
				"GLOBAL 1 is made active again once, after its dump is in (the new channels applied)");
		}
	}
}

// "playing" follows the step byte when the RAM running flag stays 0 (as in the plug-in).
void playingFromSteps()
{
	std::printf("playing from the step byte\n");
	double now = 0;
	std::vector<Value> page;
	mmDesk::Desk::Port port;
	port.device.sendSysex = [](const Bytes&) {};
	port.device.sendParam = [](uint8_t, uint8_t, uint8_t, uint8_t) {};
	port.device.sendNrpn = [](uint8_t, uint8_t, uint8_t) {};
	port.device.pressKeys = [](const std::vector<mmDesk::Key>&) { return true; };
	port.toPage = [&](const Value& _v) { page.push_back(_v); g_published.push_back(_v); };
	port.device.nowMs = [&] { return now; };
	mmDesk::Desk d(port);
	d.onPageMessage(*ed::json::parse(R"({"op":"ready"})"));
	d.setProbe(mmDesk::Desk::Probe::Running);
	const auto playing = [&]
	{
		for(auto it = page.rbegin(); it != page.rend(); ++it)
			if(it->find("type")->asString() == "telemetry")
				return it->find("playing")->asBool();
		return false;
	};
	const auto feed = [&](const int _step, const double _ms)
	{
		mmDesk::Telemetry t = screen(mmDesk::Screen::Main);
		t.step = _step;
		t.tempo = 120 * 24;	// a 16th = 125 ms
		for(double e = 0; e < _ms; e += 10)
		{
			now += 10;
			d.onTelemetry(t);
			d.tick();
		}
	};
	feed(5, 500);
	feed(0, 600);
	check(!playing(), "a stop that resets the step is not playing");
	feed(1, 130);
	check(!playing(), "one step forward is not playing yet");
	feed(2, 130);
	check(playing(), "steps advancing: playing, with the running flag 0");
	feed(3, 400);
	d.tick();
	for(double e = 0; e < 300; e += 10) { now += 10; d.tick(); }
	feed(3, 60);
	check(!playing(), "the step stands still for three step times: stopped");
}

// Review finding 9: the adapter's small state values and their pure steps (mmDeskWatch.h).
void watchSteps()
{
	std::printf("the adapter's state values (mmDeskWatch.h)\n");
	// RECORD: read while recording, every _everyMs; once when it stops; the mode change is said once
	auto r = mmDesk::watchRecord({}, 1, true, 0, 1000);
	check(r.read && r.changed, "recording starts: read now, the mode changed");
	r = mmDesk::watchRecord(r.next, 1, true, 500, 1000);
	check(!r.read && !r.changed, "within the interval: no read");
	r = mmDesk::watchRecord(r.next, 1, true, 1001, 1000);
	check(r.read, "the interval passed: read again");
	r = mmDesk::watchRecord(r.next, 0, true, 1100, 1000);
	check(r.read && r.changed, "stopped recording: one last read");
	r = mmDesk::watchRecord(r.next, 0, true, 5000, 1000);
	check(!r.read && !r.changed, "off: no reads");
	check(!mmDesk::watchRecord({}, 1, false, 0, 1000).read, "no current pattern: nothing to read");
	// the transport message: at most every 25 ms, at once when the recording mode changed
	auto due = mmDesk::telemetryDue({}, 0, false, false, 0, 25);
	check(due && due->step == 0, "the first playhead goes out");
	check(!mmDesk::telemetryDue(*due, 1, false, false, 10, 25), "a step within 25 ms waits");
	check(mmDesk::telemetryDue(*due, 1, false, false, 30, 25).has_value(), "after 25 ms it goes");
	check(mmDesk::telemetryDue(*due, 0, false, true, 1, 25).has_value(), "a recording mode change goes at once");
	check(!mmDesk::telemetryDue(*due, 0, false, false, 100, 25), "nothing changed: nothing goes");
	// the keyboard's notes: the note off goes where the note on went; a repeat ends the first
	auto n = mmDesk::pressNote({}, 0, 7, 3, 55, 100);
	check(n.sends.size() == 1 && n.sends[0].channel == 3 && n.sends[0].note == 55 && n.sends[0].velocity == 100, "note on");
	n = mmDesk::pressNote(n.next, 0, 7, 4, 55, 90);
	check(n.sends.size() == 2 && n.sends[0].channel == 3 && n.sends[0].velocity == 0 && n.sends[1].channel == 4, "the same pitch again ends the first");
	n = mmDesk::pressNote(n.next, 0, 9, 4, 57, 90);
	n = mmDesk::releaseNotes(n.next, deskCore::NoteOff{0, 7});
	check(n.sends.size() == 1 && n.sends[0].channel == 4 && n.sends[0].note == 55 && n.next.size() == 1, "note off: that pitch, where it went");
	n = mmDesk::releaseNotes(n.next, deskCore::NoteOff{0, std::nullopt});
	check(n.sends.size() == 1 && n.next.empty(), "note off without pitch: every note of the track");
	// playing from the step byte: two moves forward within three step times
	mmDesk::Telemetry t;
	t.valid = true;
	t.tempo = 120 * 24;
	t.step = 4;
	auto w = mmDesk::watchStep({}, t, 0);
	check(w.stepped && !w.playing, "a first step is not playing");
	t.step = 5;
	w = mmDesk::watchStep(w.next, t, 125);
	check(!w.playing, "one move forward is not playing yet");
	t.step = 6;
	w = mmDesk::watchStep(w.next, t, 250);
	check(w.playing, "two moves forward: playing");
	w = mmDesk::watchStep(w.next, t, 700);
	check(!w.playing && !w.stepped, "standing still for three step times: stopped");
	// B-104: a pause the editor pressed while the flag stays set (on SYSEX RECV): the step decides
	t.running = 1;
	t.step = 7;
	w = mmDesk::watchStep(w.next, t, 800);
	t.step = 8;
	w = mmDesk::watchStep(w.next, t, 925);
	check(w.playing, "the flag set and stepping: playing");
	w = mmDesk::watchStep(mmDesk::pausedByEditor(w.next), t, 950);
	check(!w.playing, "B-104: paused by the editor, the flag still set: not playing");
	t.step = 9;
	w = mmDesk::watchStep(w.next, t, 1000);
	check(!w.playing && w.next.paused, "B-104: one step more (the key on its way): still paused");
	w = mmDesk::watchStep(w.next, t, 3000);
	check(!w.playing && w.next.paused, "B-104: the step holds: still paused");
	t.step = 10;
	w = mmDesk::watchStep(w.next, t, 3100);
	t.step = 11;
	w = mmDesk::watchStep(w.next, t, 3225);
	check(w.playing && !w.next.paused, "B-104: it moves on (PLAY on the panel): playing, the flag counts again");
	t.running = 0;
	w = mmDesk::watchStep(mmDesk::pausedByEditor(w.next), t, 3300);
	t.running = 1;
	w = mmDesk::watchStep(w.next, t, 3400);
	check(w.playing && !w.next.paused, "B-104: the flag read 0 once: it is honest again");
	// a resume the editor pressed: the first step forward is playing, the flag still 0
	t.running = 0;
	w = mmDesk::watchStep(mmDesk::pausedByEditor(w.next), t, 3500);
	check(!w.playing, "paused (the flag 0)");
	auto resumed = mmDesk::resumedByEditor(w.next, 4000);
	w = mmDesk::watchStep(resumed, t, 4010);
	check(!w.playing, "resumed, the step not moved yet: not playing yet");
	t.step = 12;
	w = mmDesk::watchStep(w.next, t, 4100);
	check(w.playing, "resumed: the first step forward is playing (the flag lags)");
}

// B-027: the Monomachine loads the kit a pattern links when it takes a dump of the pattern that plays (measured,
// mmDeskFirmwareTest machine), so the unsaved edits of the kit that plays go again once the dump is in: here a machine
// change, its 0x5B a second time. A dump of another pattern reloads nothing.
void kitAfterPatternDump(const uint8_t _link3 = 5)
{
	std::printf("B-027: the kit's edits after a dump of the pattern that plays%s\n", _link3 != 5 ? " (B-053: it links another kit)" : "");
	FakeMachine m;
	for(uint8_t s = 0; s < 128; ++s)
	{
		auto p = emptyPattern(s);
		p.kit = s == 3 ? _link3 : 5;	// the kit that plays; B-053: pattern 3 may link another (an E-H pick loads none)
		m.slots[{0x67, s}] = ed::encodeMmPattern(p);
		ed::MmKit k;
		k.position = s;
		k.machines.fill(1);
		k.trigPos.fill(0xff);
		m.slots[{0x52, s}] = ed::encodeMmKit(k);
	}
	for(uint8_t s = 0; s < 24; ++s)
	{
		ed::MmSong so;
		so.position = s;
		so.rows[0].bytes[0] = 0xff;
		so.rows[0].bytes[ed::mmSongRow::g_tempo] = so.rows[0].bytes[ed::mmSongRow::g_tempo + 1] = 0xff;
		m.slots[{0x69, s}] = ed::encodeMmSong(so);
	}
	for(uint8_t s = 0; s < 8; ++s)
	{
		ed::MmGlobal g;
		g.position = s;
		m.slots[{0x50, s}] = ed::encodeMmGlobal(g);
	}
	double now = 0;
	std::vector<Bytes> machines;	// the 0x5B messages, in order
	mmDesk::Desk::Port port;
	port.device.sendSysex = [&](const Bytes& _b)
	{
		if(_b.size() > 6 && _b[6] == 0x5b)
			machines.push_back(_b);
		m.take(_b);
	};
	port.device.sendParam = [](uint8_t, uint8_t, uint8_t, uint8_t) {};
	port.device.sendNrpn = [](uint8_t, uint8_t, uint8_t) {};
	port.device.pressKeys = [&](const std::vector<mmDesk::Key>& _k)
	{
		if(mmDesk::RecvSession::isEnterMacro(_k))
			m.screenWord = mmDesk::Screen::GlobalEdit;
		else if(_k == mmDesk::RecvSession::exitKeys())
			m.screenWord = mmDesk::Screen::Main;
		return true;
	};
	port.toPage = [&](const Value& _v) { g_published.push_back(_v); };
	port.device.nowMs = [&] { return now; };
	mmDesk::Desk d(port);
	const auto run = [&](const double _ms)
	{
		for(double t = 0; t < _ms; t += 10)
		{
			now += 10;
			mmDesk::Telemetry tel = screen(m.screenWord);
			tel.recvCount = m.recvTaken;
			d.onTelemetry(tel);
			d.tick();
			auto replies = std::move(m.replies);
			m.replies.clear();
			for(const auto& r : replies)
				d.onDeviceSysex(r);
		}
	};
	const auto msg = [&](const std::string& _json) { d.onPageMessage(*ed::json::parse(_json)); };
	msg(R"({"op":"ready"})");
	d.setProbe(mmDesk::Desk::Probe::Running);
	run(600);
	check(d.currentPattern() == 3 && d.currentKit() == 5 && d.workingKit() && d.kit(5), "pattern 3 plays kit 5");
	msg(R"({"op":"machine","g":1,"k":5,"t":0,"model":3,"keepFx":true})");
	run(300);
	check(machines.size() == 1 && machines[0] == ed::mmAssignMachine(0, 3, 0), "the machine change: 0x5B");
	msg(R"({"op":"step","g":2,"p":3,"t":2,"s":7,"v":{"n":[60],"a":1,"f":1,"l":1}})");
	run(2000);
	check(ed::decodeMmPattern(m.slots[{0x67, 3}])->notes[2][7] == 60, "the step's dump taken on SYSEX RECV");
	check(ed::decodeMmPattern(m.slots[{0x67, 3}])->kit == 5, "the dump links the kit that plays (B-053: else the machine loads the linked kit)");
	if(_link3 != 5)
	{
		check(d.pattern(3) && d.pattern(3)->kit == 5, "the read-back shows the pattern linking the kit that plays");
		const auto relinkOk = d.pattern(3);
		auto changed = *relinkOk;
		changed.kit = 9;
		// a link the person changes is the person's: the dump keeps it (the machine loads that kit)
		// MM-095: over unsaved kit edits that asks first (the machine would load kit 10 at once); with force it goes
		const auto before = m.slots[{0x67, 3}];
		msg(R"({"op":"set","kind":"pattern","doc":)" + ed::json::write(ed::mmPatternToJson(changed)) + "}");
		run(500);
		check(m.slots[{0x67, 3}] == before, "a link changed over unsaved kit edits waits for the answer");
		msg(R"({"op":"set","force":true,"kind":"pattern","doc":)" + ed::json::write(ed::mmPatternToJson(changed)) + "}");
		run(2000);
		check(ed::decodeMmPattern(m.slots[{0x67, 3}])->kit == 9, "a link the edit changes is sent as it is");
		return;
	}
	check(machines.size() == 2 && machines[1] == machines[0],
		"then the machine change again, after the dump (the machine reloaded the kit)");
	for(int i = 0; i < 1000 && !d.pattern(4); ++i)
		run(10);	// the library's background read
	const auto sent = machines.size();
	msg(R"({"op":"step","g":3,"p":4,"t":2,"s":7,"v":{"n":[60],"a":1,"f":1,"l":1}})");
	run(2000);
	check(ed::decodeMmPattern(m.slots[{0x67, 4}])->notes[2][7] == 60 && machines.size() == sent,
		"a dump of another pattern: nothing again");
}

// The Monomachine of our own engine: sixteen tracks, T7-T16 as the numbers 12-21 (elektronData/mmLayers.h)
void sixteenTracks()
{
	std::puts("our own engine: the machine document says sixteen tracks and T7-T16's mutes");
	double now = 0;
	Value machine;
	mmDesk::Desk::Port port;
	port.device.nowMs = [&] { return now; };
	port.device.sendSysex = [](const Bytes&) {};
	port.toPage = [&](const Value& v)
	{
		g_published.push_back(v);
		if(const auto* const doc = v.find("doc"); doc && doc->find("capabilities"))
			machine = *doc;
	};
	auto profile = mmDesk::emulatorProfile();
	profile.tracks = 16;
	mmDesk::Desk d(port, profile);
	auto tel = screen(mmDesk::Screen::Main);
	tel.running = true;
	tel.mutes = 1 << 14;	// T9
	d.onTelemetry(tel);
	d.setProbe(mmDesk::Desk::Probe::Running);
	d.onPageMessage(*ed::json::parse(R"({"op":"ready"})"));
	for(; now < 2000; now += 10)
	{
		d.onTelemetry(tel);
		d.tick();
	}
	const auto* const mutes = machine.find("mutes");
	const auto* const more = mutes ? mutes->find("more") : nullptr;
	check(more && more->asNumber() == 4, "T9 muted on the machine: bit 2 of mutes.more");

	// EXTRA EFFECTS off: a Monomachine's six tracks, and what the pattern has more is said
	ed::MmPattern p;
	p.arp.length.fill(1);
	p.midiArp.length.fill(1);
	ed::mmAddLayers(p);
	p.more[0].amp[1] = 1;
	p.more[1].lfo[3] = 2;
	for(const auto param : {0x01, 0x02, 0x04})
		d.onDeviceSysex({0xf0, 0, 0x20, 0x3c, 3, 0, 0x72, static_cast<uint8_t>(param), 0, 0xf7});
	tel.pattern = 0;
	for(int i = 0; i < 200; ++i, now += 10)
	{
		if(i % 50 == 20)
			d.onDeviceSysex(ed::mmDocument(ed::encodeMmPatternAll(p)));
		d.onTelemetry(tel);
		d.tick();
	}
	const auto value = [&](const char* _what)
	{
		const auto* const v = machine.find("capabilities")->find("values")->find(_what);
		return v ? v->asString() : std::string("none");
	};
	check(value("extras") == "on" && value("tracks") == "16" && value("extrasUsed") == "none", "extra effects are on by themselves");
	d.setExtras(false);
	check(value("extras") == "off" && value("tracks") == "6" && value("extrasUsed") == "notes on T8, T16", "off: six tracks, and what is in use");
	d.setExtras(true);
	check(value("tracks") == "16" && value("extrasUsed") == "none", "on again");
}

// A pattern that the machine changed to by itself is asked for when the telemetry shows it, not at the next look (a second).
void patternOfTelemetry()
{
	std::puts("our own engine: the pattern in the telemetry is asked for at once");
	double now = 0;
	int asked = 0;
	mmDesk::Desk::Port port;
	port.device.nowMs = [&] { return now; };
	port.device.sendSysex = [&](const Bytes& _b) { asked += _b == ed::mmStatusRequest(ed::MmStatus::Pattern); };
	port.toPage = [&](const Value& v) { g_published.push_back(v); };
	mmDesk::Desk d(port, mmDesk::emulatorProfile());
	auto tel = screen(mmDesk::Screen::Main);
	tel.running = true;
	tel.pattern = 0;
	d.onTelemetry(tel);
	d.setProbe(mmDesk::Desk::Probe::Running);
	for(const auto param : {0x01, 0x02, 0x04})
		d.onDeviceSysex({0xf0, 0, 0x20, 0x3c, 3, 0, 0x72, static_cast<uint8_t>(param), 0, 0xf7});
	const auto run = [&](const double _ms)
	{
		for(const double end = now + _ms; now < end; now += 10)
		{
			d.onTelemetry(tel);
			d.tick();
		}
	};
	run(2000);
	const int before = asked;
	d.onTelemetry(tel);
	check(asked == before, "the same pattern: nothing asked");
	tel.pattern = 3;
	d.onTelemetry(tel);
	check(asked == before + 1, "another pattern: asked in the same look");
	d.onTelemetry(tel);
	check(asked == before + 1, "and once");
}

// B-027: a value budget or a preceding dump can keep a live edit in the stream longer than the
// memory expectation's timeout. Old memory must not discard that edit before it is delivered.
void workingKitWaitsForStream()
{
	std::puts("B-027: working-kit edits wait for stream delivery before their memory timeout");
	double now = 0;
	std::vector<std::array<uint8_t, 4>> values;
	mmDesk::Desk::Port port;
	port.device.nowMs = [&] { return now; };
	port.device.sendSysex = [](const Bytes&) {};
	port.device.sendParam = [&](uint8_t t, uint8_t pg, uint8_t i, uint8_t v) { values.push_back({t, pg, i, v}); };
	port.toPage = [&](const Value& v) { g_published.push_back(v); };
	auto profile = mmDesk::emulatorProfile();
	profile.stream.valueBytesPerSecond = 2;
	profile.stream.valueBurstBytes = 3;	// one immediate CC; the next waits 1.5 seconds
	mmDesk::Desk d(port, profile);
	auto tel = screen(mmDesk::Screen::Main);
	tel.running = true;
	d.onTelemetry(tel);
	d.setProbe(mmDesk::Desk::Probe::Running);
	for(const auto param : {0x01, 0x02, 0x04})
		d.onDeviceSysex({0xf0, 0, 0x20, 0x3c, 3, 0, 0x72, static_cast<uint8_t>(param), 0, 0xf7});
	ed::MmKit k;
	k.machines.fill(1);
	k.trigPos.fill(0xff);
	d.onDeviceSysex(ed::encodeMmKit(k));
	d.onDeviceSysex(ed::encodeMmPattern(emptyPattern(0)));
	d.onDeviceSysex(ed::encodeMmGlobal(ed::mmFactoryGlobal(0)));
	const auto memory = [&](const ed::MmKit& image)
	{
		Bytes region(5, 0);
		const auto raw = ed::mmKitRaw(image);
		region.insert(region.end(), raw.begin(), raw.end());
		d.onWorkingKit(region);
	};
	const auto run = [&](const double ms, const ed::MmKit& image)
	{
		for(double t = 0; t < ms; t += 10)
		{
			now += 10;
			d.onTelemetry(tel);
			memory(image);
			d.tick();
		}
	};
	const auto msg = [&](const char* json) { d.onPageMessage(*ed::json::parse(json)); };
	msg(R"({"op":"ready"})");
	run(10, k);
	msg(R"({"op":"param","k":0,"t":0,"page":2,"i":0,"v":55})");
	msg(R"({"op":"param","k":0,"t":0,"page":2,"i":1,"v":66})");
	check(values.size() == 1, "the first live value left; the second waits on the stream budget");
	k.tracks[0].pages[2][0] = 55;
	run(1200, k);
	check(values.size() == 1 && d.workingKit() && d.workingKit()->tracks[0].pages[2][1] == 66,
		"old memory after a second does not replace the unsent edit");
	run(400, k);
	check(values.size() == 2 && d.workingKit() && d.workingKit()->tracks[0].pages[2][1] == 66,
		"after delivery, old memory still gets the normal settling interval");
	k.tracks[0].pages[2][1] = 66;
	run(20, k);
	check(d.workingKit() && ed::mmKitRaw(*d.workingKit()) == ed::mmKitRaw(k), "matching memory settles both edits");
	k.tracks[0].pages[2][1] = 31;
	run(20, k);
	check(d.workingKit() && d.workingKit()->tracks[0].pages[2][1] == 31, "a later change on the machine is observed");
}

// B-027 (2026-10-21): the emulator's kit values go through the plug-in's parameter layer, which sends no CC while it
// reads the machine's kit and global again (after a kit change or a SET STATUS). An edit on Kit must stay over memory
// that cannot show it yet, and get the normal settling interval once the layer lets it go; a layer that never lets go
// does not keep it pending for good.
void workingKitWaitsForParameterLayer()
{
	std::puts("B-027: working-kit edits wait while the parameter layer holds them");
	double now = 0;
	bool held = true;
	std::vector<std::array<uint8_t, 4>> values;
	mmDesk::Desk::Port port;
	port.device.nowMs = [&] { return now; };
	port.device.sendSysex = [](const Bytes&) {};
	port.device.sendParam = [&](uint8_t t, uint8_t pg, uint8_t i, uint8_t v) { values.push_back({t, pg, i, v}); };
	port.device.paramsHeld = [&] { return held; };
	port.toPage = [&](const Value& v) { g_published.push_back(v); };
	mmDesk::Desk d(port, mmDesk::emulatorProfile());
	auto tel = screen(mmDesk::Screen::Main);
	tel.running = true;
	d.onTelemetry(tel);
	d.setProbe(mmDesk::Desk::Probe::Running);
	for(const auto param : {0x01, 0x02, 0x04})
		d.onDeviceSysex({0xf0, 0, 0x20, 0x3c, 3, 0, 0x72, static_cast<uint8_t>(param), 0, 0xf7});
	ed::MmKit k;
	k.machines.fill(1);
	k.trigPos.fill(0xff);
	d.onDeviceSysex(ed::encodeMmKit(k));
	d.onDeviceSysex(ed::encodeMmPattern(emptyPattern(0)));
	d.onDeviceSysex(ed::encodeMmGlobal(ed::mmFactoryGlobal(0)));
	const auto run = [&](const double ms, const ed::MmKit& image)
	{
		for(double t = 0; t < ms; t += 10)
		{
			now += 10;
			d.onTelemetry(tel);
			Bytes region(5, 0);
			const auto raw = ed::mmKitRaw(image);
			region.insert(region.end(), raw.begin(), raw.end());
			d.onWorkingKit(region);
			d.tick();
		}
	};
	const auto msg = [&](const char* json) { d.onPageMessage(*ed::json::parse(json)); };
	msg(R"({"op":"ready"})");
	run(10, k);
	msg(R"({"op":"param","k":0,"t":0,"page":1,"i":5,"v":64})");
	check(values.size() == 1, "the value went to the parameter layer");
	run(2500, k);
	check(d.workingKit() && d.workingKit()->tracks[0].pages[1][5] == 64,
		"memory without the value for 2.5 s while the layer holds it: the edit stays (was: back to the old value after 1 s)");
	held = false;
	run(800, k);
	check(d.workingKit() && d.workingKit()->tracks[0].pages[1][5] == 64, "once the layer lets it go, memory gets the usual time to show it");
	k.tracks[0].pages[1][5] = 64;
	run(20, k);
	check(d.workingKit() && ed::mmKitRaw(*d.workingKit()) == ed::mmKitRaw(k), "matching memory settles the edit");
	// a layer that never lets go: bounded
	held = true;
	msg(R"({"op":"param","k":0,"t":0,"page":1,"i":5,"v":20})");
	run(7000, k);
	check(d.workingKit() && d.workingKit()->tracks[0].pages[1][5] == 64, "a hold that never ends keeps the edit pending for a few seconds only, then memory wins");
}

// B-190: a kit renamed and the rename undone: the name goes back to the machine byte for byte (a stored name keeps bytes
// after its NUL), so the kit that plays is the stored kit again and not "edited".
void kitRenameUndoSendsStoredNameBytes()
{
	std::puts("B-190: the live name SysEx carries the kit's 11 name bytes as they are");
	ed::MmKit k;
	k.machines.fill(1);
	k.trigPos.fill(0xff);
	k.name = {'W', 'A', 'V', 'E', 0, 'x', 'y', 'z', 0, 0, 0};
	const auto m = ed::mmSetKitNameBytes(k.name);
	check(m.size() >= 18 && m[6] == 0x55 && std::equal(k.name.begin(), k.name.end(), m.begin() + 7), "all 11 bytes, the tail after the NUL too");
	auto renamed = k;
	renamed.name = {'J', 'O', 'U', 'R', 'N', 'E', 'Y', 0, 0, 0, 0};
	const auto r = ed::mmSetKitNameBytes(renamed.name);
	check(r != m && std::equal(renamed.name.begin(), renamed.name.end(), r.begin() + 7), "the rename carries its own bytes");
	check(ed::mmSetKitName("WAVE") != m, "the string form drops the tail (what the undo used to send)");
}

// B-053: the OS 1.32B loads a pattern's kit on a pick in banks A-D only (mmDeskFirmwareTest kitlink); a dump of the pattern
// that plays links the kit that plays unless the edit changed the link.
void kitPickRules()
{
	std::puts("B-053: the kit a pick or a dump makes the machine play");
	check(mmDesk::pickLoadsKit(0) && mmDesk::pickLoadsKit(63) && !mmDesk::pickLoadsKit(64) && !mmDesk::pickLoadsKit(127) && !mmDesk::pickLoadsKit(-1),
		"A01-D16 load their kit, E01-H16 none");
	check(mmDesk::dumpKeepsKit(true, 0, 63, 63) == std::optional<uint8_t>(0), "the pattern that plays, linking another kit: the kit that plays");
	check(!mmDesk::dumpKeepsKit(true, 0, 0, 0), "it links the kit that plays: as it is");
	check(!mmDesk::dumpKeepsKit(true, 0, 63, 5), "the edit changes the link: as it is");
	check(!mmDesk::dumpKeepsKit(false, 0, 63, 63), "another pattern: as it is");
	check(!mmDesk::dumpKeepsKit(true, -1, 63, 63), "the kit that plays not known: as it is");
}

// B-060: the OS 1.32B plays a dumped transpose from its next start; the TRANSPOSE knob, one step and back on each track
// number it moves, applies it at once (mmDeskFirmwareTest transpose).
void transposeRules()
{
	std::puts("B-060: the transposes a pattern edit moves, and the keys that apply them");
	using K = mmDesk::Key;
	ed::MmPattern a;
	auto b = a;
	check(mmDesk::transposesMoved(a, b) == 0, "nothing moved: no track");
	b.transpose.track[1] = 5;
	b.midiTranspose.key[3] = 2;
	check(mmDesk::transposesMoved(a, b) == 0x0a, "T2's TRACK and M4's KEY: track numbers 2 and 4");
	b = a;
	b.transpose.scale[5] = 2;
	check(mmDesk::transposesMoved(a, b) == 0x20, "T6's SCALE: track number 6");
	b = a;
	b.patternTranspose = -3;
	check(mmDesk::transposesMoved(a, b) == 0x3f, "PAT: all six");
	b = a;
	b.transpose.track[1] = 63;
	b.midiTranspose.track[3] = -64;
	const auto k = mmDesk::applyTransposeKeys(0x0a, b, 0);
	check(k == std::vector<K>{K::Transpose, K::Track2, K::KnobDown, K::KnobUp, K::Track4, K::KnobUp, K::KnobDown, K::Track1, K::Exit},
		"TRANSPOSE, each TRACK and the knob there and back from the inside (63: down first, -64: up first), the focus again, EXIT");
	check(mmDesk::applyTransposeKeys(0x01, a, -1) == std::vector<K>{K::Transpose, K::Track1, K::KnobUp, K::KnobDown, K::Exit}, "the focus not known: none pressed again");
	check(mmDesk::applyTransposeKeys(0, a, 2).empty(), "no track: no keys");
	check(mmDesk::isChord(K::Transpose) && mmDesk::keyStates(K::Transpose) == 4 && mmDesk::keyStates(K::KnobUp) == mmDesk::g_knobPulses
		&& mmDesk::keyStates(K::Track3) == 2, "TRANSPOSE is FUNCTION + BANK B; the knob is four pulses, a TRACK key down and up");
}

// B-060 on a scripted machine: a transpose edit of the pattern that plays, while it plays, is followed by the TRANSPOSE
// keys once its dump is taken; stopped, or an edit of another pattern, presses none.
void transposeWhilePlaying()
{
	std::puts("B-060: a transpose edit while the pattern plays");
	FakeMachine m;
	for(uint8_t s = 0; s < 128; ++s)
	{
		auto p = emptyPattern(s);
		p.kit = 5;
		m.slots[{0x67, s}] = ed::encodeMmPattern(p);
		ed::MmKit k;
		k.position = s;
		k.machines.fill(1);
		k.trigPos.fill(0xff);
		m.slots[{0x52, s}] = ed::encodeMmKit(k);
	}
	for(uint8_t s = 0; s < 24; ++s)
	{
		ed::MmSong so;
		so.position = s;
		so.rows[0].bytes[0] = 0xff;
		so.rows[0].bytes[ed::mmSongRow::g_tempo] = so.rows[0].bytes[ed::mmSongRow::g_tempo + 1] = 0xff;
		m.slots[{0x69, s}] = ed::encodeMmSong(so);
	}
	for(uint8_t s = 0; s < 8; ++s)
	{
		ed::MmGlobal g;
		g.position = s;
		m.slots[{0x50, s}] = ed::encodeMmGlobal(g);
	}
	double now = 0;
	bool playing = true;
	std::vector<std::vector<mmDesk::Key>> transposeKeys;	// each press that opened TRANSPOSE
	mmDesk::Desk::Port port;
	port.device.sendSysex = [&](const Bytes& _b) { m.take(_b); };
	port.device.sendParam = [](uint8_t, uint8_t, uint8_t, uint8_t) {};
	port.device.sendNrpn = [](uint8_t, uint8_t, uint8_t) {};
	port.device.pressKeys = [&](const std::vector<mmDesk::Key>& _k)
	{
		if(mmDesk::RecvSession::isEnterMacro(_k))
			m.screenWord = mmDesk::Screen::GlobalEdit;
		else if(_k == mmDesk::RecvSession::exitKeys() || (!_k.empty() && _k.back() == mmDesk::Key::Exit))
			m.screenWord = mmDesk::Screen::Main;
		if(!_k.empty() && _k[0] == mmDesk::Key::Transpose)
			transposeKeys.push_back(_k);
		return true;
	};
	port.toPage = [&](const Value& _v) { g_published.push_back(_v); };
	port.device.nowMs = [&] { return now; };
	mmDesk::Desk d(port);
	const auto run = [&](const double _ms)
	{
		for(double t = 0; t < _ms; t += 10)
		{
			now += 10;
			mmDesk::Telemetry tel = screen(m.screenWord);
			tel.recvCount = m.recvTaken;
			tel.running = playing;
			d.onTelemetry(tel);
			d.tick();
			auto replies = std::move(m.replies);
			m.replies.clear();
			for(const auto& r : replies)
				d.onDeviceSysex(r);
		}
	};
	const auto msg = [&](const std::string& _json) { d.onPageMessage(*ed::json::parse(_json)); };
	msg(R"({"op":"ready"})");
	d.setProbe(mmDesk::Desk::Probe::Running);
	run(600);
	for(int i = 0; i < 1000 && !d.pattern(4); ++i)
		run(10);	// the library's background read
	check(d.currentPattern() == 3, "pattern 3 plays");
	msg(R"({"op":"transpose","g":1,"p":3,"t":1,"v":5})");
	run(2000);
	check(ed::decodeMmPattern(m.slots[{0x67, 3}])->transpose.track[1] == 5, "the dump taken on SYSEX RECV");
	using K = mmDesk::Key;
	check(transposeKeys.size() == 1 && transposeKeys[0] == std::vector<K>{K::Transpose, K::Track2, K::KnobDown, K::KnobUp, K::Track1, K::Exit},
		"then TRANSPOSE, TRACK 2, the knob down and up, TRACK 1 (the focus the machine reports), EXIT");
	msg(R"({"op":"transpose","g":2,"p":3,"v":-2})");
	run(2000);
	check(transposeKeys.size() == 2 && std::count(transposeKeys[1].begin(), transposeKeys[1].end(), K::KnobUp) == 6, "PAT: all six track numbers");
	msg(R"({"op":"transpose","g":3,"p":4,"t":0,"v":3})");
	run(2000);
	check(ed::decodeMmPattern(m.slots[{0x67, 4}])->transpose.track[0] == 3 && transposeKeys.size() == 2, "another pattern's transpose: no keys");
	msg(R"({"op":"length","g":4,"p":3,"v":32})");
	run(2000);
	check(transposeKeys.size() == 2, "another edit of the pattern that plays: no keys");
	playing = false;
	run(500);
	msg(R"({"op":"transpose","g":5,"p":3,"t":1,"v":-7})");
	run(2000);
	check(ed::decodeMmPattern(m.slots[{0x67, 3}])->transpose.track[1] == -7 && transposeKeys.size() == 2, "stopped: no keys (PLAY takes the stored transposes)");
}

// A dump with the same document, run-length encoded otherwise than the editor encodes (each run of four or more split
// in two), as a firmware's encoder may (B-202)
Bytes otherwiseEncoded(const Bytes& _dump)
{
	const auto d = ed::unpackMmDump(_dump);
	if(!d)
		return _dump;
	std::vector<uint8_t> stream;
	const auto& raw = d->raw;
	for(size_t i = 0; i < raw.size();)
	{
		size_t j = i;
		while(j < raw.size() && raw[j] == raw[i] && j - i < 127)
			++j;
		const auto n = j - i;
		const auto run = [&](const size_t _n)
		{
			if(_n >= 2 || (raw[i] & 0x80))
			{
				stream.push_back(static_cast<uint8_t>(0x80 | _n));
				stream.push_back(raw[i]);
			}
			else
				stream.push_back(raw[i]);
		};
		if(n >= 4)
		{
			run(n / 2);
			run(n - n / 2);
		}
		else
			run(n);
		i = j;
	}
	Bytes m(_dump.begin(), _dump.begin() + 10);
	const auto packed = ed::encode7Bit(stream.data(), stream.size());
	m.insert(m.end(), packed.begin(), packed.end());
	if(stream.size() % 7 == 0)
		m.push_back(0);
	m.resize(m.size() + 5);
	ed::writeDumpTrailer(m);
	return m;
}

// Every slot written (empty patterns, kits of machine 1, empty songs, factory globals), song 1 a row of A03 then END:
// the machine the B-202 song tests edit.
void fillSongMachine(FakeMachine& _m)
{
	for(uint8_t s = 0; s < 128; ++s)
	{
		_m.slots[{0x67, s}] = ed::encodeMmPattern(emptyPattern(s));
		ed::MmKit k;
		k.position = s;
		k.machines.fill(1);
		k.trigPos.fill(0xff);
		_m.slots[{0x52, s}] = ed::encodeMmKit(k);
	}
	for(uint8_t s = 0; s < 24; ++s)
	{
		ed::MmSong so;
		so.position = s;
		so.rows[0].bytes[0] = 0xff;
		so.rows[0].bytes[ed::mmSongRow::g_tempo] = so.rows[0].bytes[ed::mmSongRow::g_tempo + 1] = 0xff;
		_m.slots[{0x69, s}] = ed::encodeMmSong(so);
	}
	for(uint8_t s = 0; s < 8; ++s)
	{
		ed::MmGlobal g;
		g.position = s;
		_m.slots[{0x50, s}] = ed::encodeMmGlobal(g);
	}
	// song 1: a row of A03, then END
	{
		ed::MmSong so;
		so.position = 0;
		so.rows[0].bytes[ed::mmSongRow::g_pattern] = 2;
		so.rows[0].bytes[ed::mmSongRow::g_length] = 16;	// a row plays 1-64 steps (mmValidate): length 0 refuses the edit
		so.rows[0].bytes[ed::mmSongRow::g_tempo] = so.rows[0].bytes[ed::mmSongRow::g_tempo + 1] = 0xff;
		so.rows[1].bytes[0] = 0xff;
		so.rows[1].bytes[ed::mmSongRow::g_tempo] = so.rows[1].bytes[ed::mmSongRow::g_tempo + 1] = 0xff;
		_m.slots[{0x69, 0}] = ed::encodeMmSong(so);
	}
}

// em's OS has 12 songs and keeps other data where OS 1.32B has the songs 13-24: the desk neither asks for those slots nor
// writes them, and says why.
void songsOfEm()
{
	std::puts("em's OS: 12 songs");
	FakeMachine m;
	fillSongMachine(m);
	double now = 0;
	std::vector<Value> page;
	std::set<int> asked;	// the song slots the machine heard of
	mmDesk::Desk::Port port;
	port.device.sendSysex = [&](const Bytes& _b)
	{
		if(_b.size() > 7 && (_b[6] == 0x6a || _b[6] == 0x6c || _b[6] == 0x6d))
			asked.insert(_b[7]);
		if(_b.size() > 9 && _b[6] == ed::g_mmSongDump)
			asked.insert(_b[9]);
		m.take(_b);
	};
	port.device.sendParam = [](uint8_t, uint8_t, uint8_t, uint8_t) {};
	port.device.sendNrpn = [](uint8_t, uint8_t, uint8_t) {};
	port.device.pressKeys = [&](const std::vector<mmDesk::Key>& _k)
	{
		m.screenWord = mmDesk::RecvSession::isEnterMacro(_k) ? mmDesk::Screen::GlobalEdit : mmDesk::Screen::Main;
		return true;
	};
	port.toPage = [&](const Value& _v) { page.push_back(_v); g_published.push_back(_v); };
	port.device.nowMs = [&] { return now; };
	mmDesk::Desk d(port);
	const auto run = [&](const double _ms)
	{
		for(double t = 0; t < _ms; t += 10)
		{
			now += 10;
			mmDesk::Telemetry tel = screen(m.screenWord);
			tel.recvCount = m.recvTaken;
			tel.songs = 12;
			d.onTelemetry(tel);
			d.tick();
			auto replies = std::move(m.replies);
			m.replies.clear();
			for(const auto& r : replies)
				d.onDeviceSysex(r);
		}
	};
	const auto refused = [&](const std::string& _json)
	{
		d.onPageMessage(*ed::json::parse(_json));
		for(auto it = page.rbegin(); it != page.rend(); ++it)
			if(it->find("type")->asString() == "result")
				return !it->find("ok")->asBool() && ed::json::write(*it).find("has 12 songs") != std::string::npos;
		return false;
	};
	d.onPageMessage(*ed::json::parse(R"({"op":"ready"})"));
	d.setProbe(mmDesk::Desk::Probe::Running);
	for(int i = 0; i < 6000 && d.documents().songs.size() < 12; ++i)
		run(20);
	run(4000);
	check(d.documents().songs.size() == 12 && d.song(11) && !d.song(12), "em's OS: the 12 songs are read");
	check(refused(R"({"op":"load","id":1,"kind":"song","slot":12})") && refused(R"({"op":"loadSong","id":2,"s":12})")
		&& refused(R"({"op":"saveSong","id":3,"s":23})"), "song 13 and up: refused, with the reason");
	if(d.song(0))
	{
		auto s = *d.song(0);
		s.position = 12;
		d.onPageMessage(*ed::json::parse(R"({"op":"set","id":4,"kind":"song","doc":)" + ed::json::write(ed::mmSongToJson(s)) + "}"));
	}
	run(2000);
	check(asked.size() == 12 && *asked.rbegin() == 11, "and nothing about them reaches the machine");
	const Value* machine = nullptr;
	for(const auto& v : page)
		if(v.find("type")->asString() == "machine")
			machine = &v;
	check(machine && machine->find("doc")->find("song")->find("slots")->asNumber() == 12, "the page is told how many songs there are");
}

// em's OS plays a length and a speed of each track, not the pattern's: a change of either reaches all twelve, the rest of
// the pattern's own data stays as it was, and an edit of something else touches none of it.
void tracksOfEm()
{
	std::puts("em's OS: a pattern's length and speed reach its tracks");
	// A01's three replies as measured on 26910
	ed::MmTracks tracks;
	tracks.data.fill(0x7f);
	std::fill_n(tracks.data.begin(), 12, uint8_t{0});
	const auto parts = [](const ed::MmTracks& _t)
	{
		std::vector<Bytes> out;
		for(uint8_t i = 0; i < 3; ++i)
		{
			const size_t at = i * 64u, count = std::min<size_t>(64, ed::MmTracks::g_size - at);
			Bytes m{0xf0, 0x00, 0x20, 0x3c, 0x03, 0x00, 0x6f, _t.position, 0x04, i, 0x03, static_cast<uint8_t>(at & 0x7f), static_cast<uint8_t>(at >> 7),
				static_cast<uint8_t>(count)};
			m.insert(m.end(), _t.data.begin() + static_cast<std::ptrdiff_t>(at), _t.data.begin() + static_cast<std::ptrdiff_t>(at + count));
			uint32_t sum = 0;
			for(size_t b = 7; b < m.size(); ++b)
				sum += m[b];
			const auto length = m.size() + 5 - 10;
			m.insert(m.end(), {static_cast<uint8_t>((sum >> 7) & 0x7f), static_cast<uint8_t>(sum & 0x7f), static_cast<uint8_t>(length >> 7),
				static_cast<uint8_t>(length & 0x7f), 0xf7});
			out.push_back(std::move(m));
		}
		return out;
	};
	{
		std::fill_n(tracks.data.begin() + 140, 12, uint8_t{0x40});
		std::fill_n(tracks.data.begin() + 152, 12, uint8_t{0});
		tracks.data[164] = 1;
		tracks.data[165] = tracks.data[166] = 0;
		const auto p = parts(tracks);
		check(Bytes(p[0].end() - 5, p[0].end()) == Bytes{0x34, 0x13, 0x00, 0x49, 0xf7} && Bytes(p[1].end() - 5, p[1].end()) == Bytes{0x40, 0x48, 0x00, 0x49, 0xf7}
			&& Bytes(p[2].end() - 5, p[2].end()) == Bytes{0x12, 0x26, 0x00, 0x30, 0xf7}, "the replies are the machine's own");
		ed::MmTracksReader r;
		check(!r.take(p[0]) && !r.take(p[1]) && r.take(p[2]) == tracks, "three replies make one");
		check(!r.take(p[0]) && !r.take(p[2]) && !r.take(p[1]), "a part missing: nothing");
		auto bad = p[2];
		bad[20] ^= 1;
		check(!r.take(p[0]) && !r.take(p[1]) && !r.take(bad), "a damaged part: nothing");
		const auto set = ed::encodeMmTracks(tracks);
		check(set.size() == 181 && set[8] == 0x04 && set[178] == 0x01 && set[179] == 0x2b, "the message that sets them: 181 bytes, length 171");
	}
	{
		auto one = ed::encodeMmTracks(tracks);
		check(ed::decodeMmTracks(one) == tracks, "and it is read back");
		one[30] ^= 1;
		check(!ed::decodeMmTracks(one), "a damaged one is not");
		auto plain = ed::MmTracks::plain(64, 0);
		check(plain == tracks, "a pattern nobody edited has 26910's own start values");
	}
	std::map<uint8_t, ed::MmTracks> mem;
	for(uint8_t i = 0; i < 128; ++i)
	{
		mem[i] = ed::MmTracks::plain(16, 0);
		mem[i].position = i;
	}
	auto& at3 = mem[3];

	FakeMachine m;
	fillSongMachine(m);
	for(const uint8_t s : {3, 5, 7, 9, 11, 12})
	{
		auto p = emptyPattern(s);
		p.length = 16;
		for(size_t t = 0; t < 6; ++t)
			p.amp[t] = p.filter[t] = p.lfo[t] = p.pitch[t] = uint64_t{1} << s;
		m.slots[{0x67, s}] = ed::encodeMmPattern(p);
	}
	double now = 0;
	std::vector<Value> page;
	int asked = 0, set = 0;
	bool refuses = false;
	mmDesk::Desk::Port port;
	port.device.sendSysex = [&](const Bytes& _b)
	{
		if(_b.size() > 8 && _b[6] == 0x6e)
		{
			++asked;
			for(auto& p : parts(mem[_b[8]]))
				m.replies.push_back(std::move(p));
		}
		else if(_b.size() == 181 && _b[6] == 0x6f)
		{
			++set;
			if(!refuses && m.screenWord == mmDesk::Screen::GlobalEdit)
			{
				auto t = *ed::decodeMmTracks(_b);
				// as 26910: a pattern without trigs is reset, a track without trigs has no condition of its own
				const auto p = *ed::decodeMmPattern(m.slots[{0x67, t.position}]);
				if(!mmDesk::patternHasTrigs(p))
				{
					t = ed::MmTracks::plain(0, 0);
					t.position = p.position;
				}
				for(size_t i = 0; i < 6; ++i)
					if(!p.pitch[i])
						t.data[i] = 0;
				mem[t.position] = t;
			}
			++m.recvTaken;
		}
		else
			m.take(_b);
	};
	port.device.sendParam = [](uint8_t, uint8_t, uint8_t, uint8_t) {};
	port.device.sendNrpn = [](uint8_t, uint8_t, uint8_t) {};
	port.device.pressKeys = [&](const std::vector<mmDesk::Key>& _k)
	{
		m.screenWord = mmDesk::RecvSession::isEnterMacro(_k) ? mmDesk::Screen::GlobalEdit : mmDesk::Screen::Main;
		return true;
	};
	port.toPage = [&](const Value& _v) { page.push_back(_v); g_published.push_back(_v); };
	port.device.nowMs = [&] { return now; };
	mmDesk::Desk d(port);
	bool own = true;
	const auto run = [&](const double _ms)
	{
		for(double t = 0; t < _ms; t += 10)
		{
			now += 10;
			mmDesk::Telemetry tel = screen(m.screenWord);
			tel.recvCount = m.recvTaken;
			tel.songs = 12;
			tel.ownTracks = own;
			d.onTelemetry(tel);
			d.tick();
			auto replies = std::move(m.replies);
			m.replies.clear();
			for(const auto& r : replies)
				d.onDeviceSysex(r);
		}
	};
	const auto msg = [&](const std::string& _json) { d.onPageMessage(*ed::json::parse(_json)); };
	const auto all = [&](const size_t _at, const uint8_t _v) { return std::all_of(at3.data.begin() + static_cast<std::ptrdiff_t>(_at),
		at3.data.begin() + static_cast<std::ptrdiff_t>(_at) + 12, [&](const uint8_t _b) { return _b == _v; }); };
	const auto told = [&]
	{
		size_t n = 0;
		for(const auto& v : page)
			n += v.find("type")->asString() == "error" && v.find("message")->asString().find("TRACK SETUP") != std::string::npos;
		return n;
	};
	msg(R"({"op":"ready"})");
	d.setProbe(mmDesk::Desk::Probe::Running);
	run(4000);
	check(d.pattern(3).has_value(), "the pattern is read");
	at3.data[0] = 0x05;		// a trig condition set on the machine
	at3.data[153] = 5;		// T2 at half speed, set there too
	msg(R"({"op":"length","id":1,"p":3,"v":32})");
	run(8000);
	check(d.pattern(3) && d.pattern(3)->length == 32 && all(140, 32), "LEN 32: every track plays 32 steps");
	check(at3.data[0] == 0x05 && at3.data[153] == 5 && set == 1, "the condition and the tracks' speeds stay, one message set it");
	msg(R"({"op":"speed","id":2,"p":3,"v":"3/2X"})");
	run(8000);
	check(all(152, 4) && all(140, 32), "3/2X: every track's speed, in this OS's numbers");
	asked = set = 0;
	msg(R"({"op":"swing","id":3,"p":3,"v":60})");
	run(8000);
	check(!set, "an edit of something else sets nothing");

	// what plays is what the page shows
	const auto playing = [&]() -> const Value&
	{
		for(auto it = page.rbegin(); it != page.rend(); ++it)
			if(it->find("type")->asString() == "machine")
				return *it->find("doc")->find("pattern")->find("tracks");
		static const Value none;
		return none;
	};
	const auto pick = [&](const uint8_t _p)
	{
		m.pattern = _p;
		run(7000);
	};
	auto& at5 = mem[5];
	at5.setLength(32);
	at5.setSpeed(1);
	check(d.pattern(5) && d.pattern(5)->length != 32, "a pattern that does not play shows its dump's length");
	pick(5);
	check(d.pattern(5)->length == 32 && d.pattern(5)->multiplier == 1, "it plays: the length and speed its tracks play");
	check(playing().isObject() && playing().find("lengths")->asArray()[11].asNumber() == 32 && playing().find("speeds")->asArray()[0].asString() == "2X", "and the page has them per track");
	at5.data[140] = 48;		// TRACK SETUP on the machine
	at5.data[153] = 6;
	run(12000);
	check(d.pattern(5)->length == 48 && playing().find("lengths")->asArray()[0].asNumber() == 48 && playing().find("lengths")->asArray()[1].asNumber() == 32
		&& playing().find("speeds")->asArray()[1].asString() == "1/4X", "tracks that differ: the grid as long as the longest, each track's own beside it");
	check(set == 0, "and showing them wrote nothing");
	const auto mixed = at5.data;
	msg(R"({"op":"length","id":10,"p":5,"v":16})");
	run(8000);
	check(at5.data[140] == 16 && at5.data[141] == 16 && at5.data[153] == 6, "LEN 16: every track, their speeds stay");
	msg(R"({"op":"undo","id":11})");
	run(8000);
	check(at5.data == mixed && d.pattern(5)->length == 48, "undo: each track's own length again");
	msg(R"({"op":"redo","id":12})");
	run(8000);
	check(at5.data[140] == 16 && at5.data[151] == 16, "redo: 16 again");
	msg(R"({"op":"undo","id":13})");
	run(8000);
	check(at5.data == mixed, "and undo");

	// the library: the copy, the clear and their undo
	at5.data[2] = 0x0d;
	at5.data[20] = 0x11;
	const auto source = at5.data;
	const auto old7 = mem[7].data;
	msg(R"({"op":"patCopyTo","id":20,"from":5,"to":7,"force":true})");
	msg(R"({"op":"length","id":21,"p":5,"v":8})");	// the source edited at once
	run(12000);
	check(mem[7].data == source && at5.data[140] == 8, "a copy has the source's lengths, speeds and conditions as they were");
	msg(R"({"op":"undo","id":22})");
	msg(R"({"op":"undo","id":23})");
	run(12000);
	check(mem[7].data == old7 && at5.data == source, "undo: both as before");
	msg(R"({"op":"redo","id":24})");
	run(8000);
	check(mem[7].data == source, "redo: the copy again");
	msg(R"({"op":"patCopy","id":25,"p":5})");
	run(500);
	msg(R"({"op":"patPaste","id":26,"p":9,"force":true})");
	run(8000);
	check(mem[9].data == source, "copy and paste too");
	msg(R"({"op":"patClear","id":27,"p":5,"force":true})");
	run(8000);
	check(at5.data == ed::MmTracks::plain(0, 0).data, "a cleared pattern: one length and speed, no conditions");
	msg(R"({"op":"patCopyTo","id":28,"from":7,"to":5,"force":true})");
	run(8000);
	check(at5.data == source, "a copy onto the same steps brings the conditions and lengths");
	msg(R"({"op":"step","id":29,"p":5,"t":0,"s":2,"v":{"n":[60],"a":true,"f":true,"l":true}})");
	run(8000);
	msg(R"({"op":"patClear","id":30,"p":5,"force":true})");
	run(8000);
	check(at5.data == ed::MmTracks::plain(0, 0).data, "a pattern with notes cleared");
	msg(R"({"op":"undo","id":31})");
	run(8000);
	check(at5.data == source, "undo: all of it back");
	check(!told(), "no error on the way");

	// a pattern without notes: this OS resets its tracks, the editor keeps what was set for the first note
	pick(20);
	msg(R"({"op":"speed","id":40,"p":20,"v":"2X"})");
	run(8000);
	msg(R"({"op":"length","id":41,"p":20,"v":32})");
	run(8000);
	check(d.pattern(20)->multiplier == 1 && d.pattern(20)->length == 32 && !told() && !playing().isObject(), "an empty pattern takes a length and speed, no error");
	msg(R"({"op":"step","id":42,"p":20,"t":0,"s":2,"v":{"n":[60],"a":true,"f":true,"l":true}})");
	run(8000);
	check(mem[20].data[140] == 32 && mem[20].data[151] == 32 && mem[20].data[152] == 2 && mem[20].data[163] == 2, "its first note: the tracks play them");
	mem[20].data[0] = 0x05;
	run(12000);
	const auto noted = mem[20].data;
	msg(R"({"op":"step","id":43,"p":20,"t":0,"s":2,"v":null})");
	run(8000);
	msg(R"({"op":"undo","id":44})");
	run(8000);
	check(mem[20].data == noted && !told(), "the last note removed and undone: its condition and speed too");
	msg(R"({"op":"patClear","id":45,"p":20,"force":true})");
	msg(R"({"op":"undo","id":46})");
	run(8000);
	check(mem[20].data == noted, "a clear undone at once: nothing lost");
	msg(R"({"op":"patClear","id":47,"p":20,"force":true})");
	msg(R"({"op":"length","id":48,"p":20,"v":24})");
	msg(R"({"op":"step","id":49,"p":20,"t":1,"s":2,"v":{"n":[60],"a":true,"f":true,"l":true}})");
	run(8000);
	check(std::count(mem[20].data.begin() + 140, mem[20].data.begin() + 152, 24) == 12 && mem[20].data[0] == 0
		&& std::count(mem[20].data.begin() + 152, mem[20].data.begin() + 164, 2) == 12, "a clear, a length and a note at once: that length, no old condition");
	msg(R"({"op":"step","id":50,"p":20,"t":1,"s":2,"v":null})");
	run(8000);
	msg(R"({"op":"length","id":51,"p":20,"v":40})");
	pick(5);
	msg(R"({"op":"step","id":52,"p":20,"t":1,"s":2,"v":{"n":[60],"a":true,"f":true,"l":true}})");
	run(8000);
	check(mem[20].data[140] == 40 && mem[20].data[152] == 2, "another pattern picked in between: the length waits for the note all the same");
	std::fill_n(mem[5].data.begin() + 140, 12, uint8_t{0});
	run(12000);
	check(d.pattern(5)->length == 16 && playing().find("lengths")->asArray()[0].asNumber() == 16, "tracks without a length play 16 steps, and the page says so");
	check(!told(), "and no error");
	refuses = true;
	set = 0;
	check(!told(), "nothing went wrong so far");
	msg(R"({"op":"length","id":4,"p":3,"v":16})");
	run(30000);
	check(told() == 1 && set <= 3, "a machine that does not take it: said once, tried at most three times");
	refuses = false;

	// an import: a pattern of OS 1.32B, and one with this OS's message before its dump
	auto file = *d.pattern(11);
	file.length = 24;
	file.multiplier = 2;
	mem[11].data[0] = 0x05;
	mem[12].data[0] = 0;
	auto with = ed::MmTracks::plain(40, 0);
	with.position = 12;
	with.data[0] = 0x09;
	auto other = file;
	other.position = 12;
	auto& adapter = d.machine();
	adapter.sendAsIs(ed::encodeMmPattern(file), true);
	adapter.sendAsIs(ed::encodeMmTracks(with), false);
	adapter.sendAsIs(ed::encodeMmPattern(other), true);
	run(15000);
	check(mem[11].data == ed::MmTracks::plain(24, 2).data, "an imported pattern of OS 1.32B plays its own length and speed, no old conditions");
	check(mem[12].data == with.data, "one with this OS's data plays that");

	pick(3);
	own = false;
	run(50);
	asked = 0;
	check(!playing().isObject(), "OS 1.32B: the page has no lengths per track");
	msg(R"({"op":"length","id":5,"p":3,"v":48})");
	run(8000);
	check(!asked && d.pattern(3)->length == 48, "OS 1.32B: the pattern's dump alone");
}

// B-202 (CI run 41336239454, mm-song-row-settings step 3): the read-back of a song row's transpose + was answered with
// the song as it was before the dump. The push waited for a read-back that was never asked again, timed out after 8 s
// with the machine holding the edit (the toast), the page went back to the older song, and the second + then sent 1
// instead of 2. A read-back answered with an older document is asked again (bounded): both edits land and the
// read-back confirms the last.
void songReadBackOlder()
{
	std::puts("B-202: a song read-back answered with the song before the dump is asked again");
	FakeMachine m;
	fillSongMachine(m);
	double now = 0;
	std::vector<Value> page;
	Bytes before;		// what song 1's slot held before the dump: the older reply
	int older = 0;		// requests of song 1 still answered with it once the dump is taken
	int asked = 0;		// requests of song 1
	bool otherEncoding = false;	// the machine answers with the song's bytes encoded otherwise (runs split in two)
	mmDesk::Desk::Port port;
	port.device.sendSysex = [&](const Bytes& _b)
	{
		if(_b.size() > 7 && _b[6] == 0x6a && _b[7] == 0)
		{
			++asked;
			if(older > 0 && m.slots[{0x69, 0}] != before)
			{
				--older;
				m.replies.push_back(before);
				return;
			}
			if(otherEncoding)
			{
				m.replies.push_back(otherwiseEncoded(m.slots[{0x69, 0}]));
				return;
			}
		}
		m.take(_b);
	};
	port.device.sendParam = [](uint8_t, uint8_t, uint8_t, uint8_t) {};
	port.device.sendNrpn = [](uint8_t, uint8_t, uint8_t) {};
	port.device.pressKeys = [&](const std::vector<mmDesk::Key>& _k)
	{
		if(mmDesk::RecvSession::isEnterMacro(_k))
			m.screenWord = mmDesk::Screen::GlobalEdit;
		else if(_k == mmDesk::RecvSession::exitKeys())
			m.screenWord = mmDesk::Screen::Main;
		return true;
	};
	port.toPage = [&](const Value& _v) { page.push_back(_v); g_published.push_back(_v); };
	port.device.nowMs = [&] { return now; };
	mmDesk::Desk d(port);
	const auto run = [&](const double _ms)
	{
		for(double t = 0; t < _ms; t += 10)
		{
			now += 10;
			mmDesk::Telemetry tel = screen(m.screenWord);
			tel.recvCount = m.recvTaken;
			d.onTelemetry(tel);
			d.tick();
			auto replies = std::move(m.replies);
			m.replies.clear();
			for(const auto& r : replies)
				d.onDeviceSysex(r);
		}
	};
	const auto msg = [&](const std::string& _json) { d.onPageMessage(*ed::json::parse(_json)); };
	const auto errors = [&]
	{
		size_t n = 0;
		for(const auto& v : page)
			n += v.find("type")->asString() == "error" && v.find("message")->asString().find("did not read back the song") != std::string::npos;
		return n;
	};
	const auto transposeOf = [](const ed::MmSong& _s) { return static_cast<int>(static_cast<int8_t>(_s.rows[0].bytes[ed::mmSongRow::g_transpose])); };
	const auto shown = [&] { const auto s = d.song(0); return s ? transposeOf(*s) : -99; };
	const auto held = [&] { const auto s = ed::decodeMmSong(m.slots[{0x69, 0}]); return s ? transposeOf(*s) : -99; };
	// Transpose + on the row: the page sends the song it shows, the row's transpose one higher.
	int id = 1;
	const auto plus = [&]
	{
		auto s = *d.song(0);
		s.rows[0].bytes[ed::mmSongRow::g_transpose] = static_cast<uint8_t>(shown() + 1);
		msg(R"({"op":"set","id":)" + std::to_string(id++) + R"(,"kind":"song","doc":)" + ed::json::write(ed::mmSongToJson(s)) + "}");
	};
	msg(R"({"op":"ready"})");
	d.setProbe(mmDesk::Desk::Probe::Running);
	run(600);
	for(int i = 0; i < 2000 && !d.song(0); ++i)
		run(10);
	check(d.song(0).has_value() && shown() == 0, "song 1 read, its row at transpose 0");
	if(!d.song(0))
		return;

	before = m.slots[{0x69, 0}];
	older = 1;
	plus();
	run(12000);
	check(held() == 1 && older == 0, "the first +: the dump taken, its read-back answered with the song before it");
	check(errors() == 0, "asked again: no \"did not read back\" (the push is confirmed, not timed out)");
	check(shown() == 1, "the page keeps the transpose sent (+1)");
	{
		const auto st = d.status();
		const auto* n = st.find("olderReplies");
		const auto* what = st.find("olderReply");
		check(n && n->asNumber() == 1 && what && what->asString().find("song 1: ") == 0 && what->asString().find("bytes differ at raw 0x") != std::string::npos,
			"the status line names the older reply (the log's evidence)");
	}
	plus();
	run(12000);
	check(held() == 2 && shown() == 2 && errors() == 0, "the second +: the machine holds 2 and the read-back confirms it");

	// A machine that only ever answers with the older song: asked again a bounded number of times, then the push
	// fails as before (the toast) and the song is read again.
	before = m.slots[{0x69, 0}];
	older = 100;
	asked = 0;
	plus();
	run(15000);
	check(errors() == 1, "always the older song: the push times out once, with the toast");
	check(asked >= 2 && asked <= 6, ("asked again a bounded number of times (" + std::to_string(asked) + " requests)").c_str());

	// CI run 41362123236: the firmware's run-length encoding of the same song can differ from the editor's (a reply of
	// 1771 bytes for a dump of 1772). The same document, encoded otherwise, confirms the push.
	older = 0;
	otherEncoding = true;
	plus();
	run(12000);
	check(held() == shown() && errors() == 1, "the same song encoded otherwise: confirmed, no second toast");
}

// Pattern edits straight into the emulated machine's memory (upstream #125): no SYSEX RECV, no dump; a read-back
// confirms at quiet; what the machine did not take, or no edit covers, goes on SYSEX RECV as before.
void directPatternEdits()
{
	std::puts("pattern edits straight into the machine's memory");
	using PE = ed::PatternEdit;
	FakeMachine m;
	fillSongMachine(m);
	auto start = emptyPattern(3);
	start.kit = m.kit;
	m.slots[{0x67, 3}] = ed::encodeMmPattern(start);
	double now = 0;
	int keys = 0, batches = 0;
	bool keeps = true;
	mmDesk::Desk::Port port;
	port.device.sendSysex = [&](const Bytes& _b) { m.take(_b); };
	port.device.sendParam = [](uint8_t, uint8_t, uint8_t, uint8_t) {};
	port.device.sendNrpn = [](uint8_t, uint8_t, uint8_t) {};
	port.device.pressKeys = [&](const std::vector<mmDesk::Key>& _k)
	{
		keys += static_cast<int>(_k.size());
		if(mmDesk::RecvSession::isEnterMacro(_k))
			m.screenWord = mmDesk::Screen::GlobalEdit;
		else if(_k == mmDesk::RecvSession::exitKeys())
			m.screenWord = mmDesk::Screen::Main;
		return true;
	};
	port.device.editPattern = [&](const uint8_t _p, const std::vector<PE>& _edits)
	{
		++batches;
		check(_p == 3 && !_edits.empty(), "the edits name their pattern");
		if(!keeps)
			return true;
		auto p = *ed::decodeMmPattern(m.slots[{0x67, _p}]);
		for(const auto& e : _edits)
		{
			check(e.kind == PE::Kind::Trig || e.kind == PE::Kind::MmNote, "a note is a trig with its note");
			const auto bit = ed::mmStepBit(e.step);
			if(e.kind == PE::Kind::Trig)
				for(auto* mask : {&p.amp, &p.filter, &p.lfo, &p.pitch})
					(*mask)[e.track] = e.on ? (*mask)[e.track] | bit : (*mask)[e.track] & ~bit;
			p.notes[e.track][e.step] = e.on ? e.value : ed::MmPattern::g_noNote;
		}
		p.lockRows.back().fill(0xff);	// an unused row as the firmware leaves it
		m.slots[{0x67, _p}] = ed::encodeMmPattern(p);
		return true;
	};
	port.toPage = [&](const Value& _v) { g_published.push_back(_v); };
	port.device.nowMs = [&] { return now; };
	mmDesk::Desk d(port);
	const auto run = [&](const double _ms)
	{
		for(double t = 0; t < _ms; t += 10)
		{
			now += 10;
			mmDesk::Telemetry tel = screen(m.screenWord);
			tel.recvCount = m.recvTaken;
			tel.patternEdits = true;
			d.onTelemetry(tel);
			d.tick();
			for(const auto& r : std::exchange(m.replies, {}))
				d.onDeviceSysex(r);
		}
	};
	const auto note = [&](const size_t _step, const uint8_t _note)
	{
		auto p = *d.pattern(3);
		const auto bit = ed::mmStepBit(_step);
		p.pitch[0] |= bit; p.amp[0] |= bit; p.filter[0] |= bit; p.lfo[0] |= bit;
		p.notes[0][_step] = _note;
		d.onPageMessage(*ed::json::parse(R"({"op":"set","kind":"pattern","doc":)" + ed::json::write(ed::mmPatternToJson(p)) + "}"));
	};
	const auto held = [&] { return *ed::decodeMmPattern(m.slots[{0x67, 3}]); };
	d.onPageMessage(*ed::json::parse(R"({"op":"ready"})"));
	d.setProbe(mmDesk::Desk::Probe::Running);
	run(20000);
	check(d.pattern(3).has_value(), "the pattern was read");
	keys = 0;
	const auto taken = m.recvTaken;
	for(uint8_t s = 0; s < 8; ++s)
	{
		note(s, static_cast<uint8_t>(60 + s));
		run(50);
		check(held().notes[0][s] == 60 + s, "each note is in the machine at once");
	}
	run(4000);
	check(keys == 0 && m.recvTaken == taken && batches == 8, ("no key pressed, no dump (" + std::to_string(keys) + " keys, " + std::to_string(batches) + " batches)").c_str());
	check(d.pattern(3)->notes[0][7] == 67, "the read-back confirms them");

	keeps = false;
	note(9, 72);
	run(8000);
	check(held().notes[0][9] == 72 && keys > 0 && m.recvTaken == taken + 1, "a note the memory did not keep goes on SYSEX RECV");
}

// While it plays, the Monomachine sends its MIDI tracks' controllers also into the middle of an answer, which ends it
// (measured with mdPatternEditsFirmwareTest). A dump cut short is no answer: asked again, never shown, never kept.
void answersCutShort()
{
	std::puts("answers cut short by the machine's own MIDI: asked again, never shown");
	FakeMachine m;
	fillSongMachine(m);
	auto start = emptyPattern(3);
	start.kit = m.kit;
	start.notes[1][4] = 50;
	start.amp[1] |= ed::mmStepBit(4);
	m.slots[{0x67, 3}] = ed::encodeMmPattern(start);
	double now = 0;
	int cut = 0, cuts = 0;
	size_t cutAt = 92;
	mmDesk::Desk::Port port;
	port.device.sendSysex = [&](const Bytes& _b) { m.take(_b); };
	port.device.sendParam = [](uint8_t, uint8_t, uint8_t, uint8_t) {};
	port.device.sendNrpn = [](uint8_t, uint8_t, uint8_t) {};
	port.device.pressKeys = [&](const std::vector<mmDesk::Key>& _k)
	{
		if(mmDesk::RecvSession::isEnterMacro(_k))
			m.screenWord = mmDesk::Screen::GlobalEdit;
		else if(_k == mmDesk::RecvSession::exitKeys())
			m.screenWord = mmDesk::Screen::Main;
		return true;
	};
	std::string errors;
	port.toPage = [&](const Value& _v)
	{
		g_published.push_back(_v);
		if(_v.find("type") && _v.find("type")->isString() && _v.find("type")->asString() == "error")
			errors += ed::json::write(_v);
	};
	port.device.nowMs = [&] { return now; };
	mmDesk::Desk d(port);
	const auto run = [&](const double _ms)
	{
		for(double t = 0; t < _ms; t += 10)
		{
			now += 10;
			mmDesk::Telemetry tel = screen(m.screenWord);
			tel.recvCount = m.recvTaken;
			d.onTelemetry(tel);
			d.tick();
			for(auto r : std::exchange(m.replies, {}))
			{
				if(cut > 0 && r[6] == 0x67 && r[9] == 3)
				{
					--cut;
					++cuts;
					r.resize(std::min(cutAt, r.size() - 40));
					r.back() = 0xf7;
				}
				d.onDeviceSysex(r);
				if(d.pattern(3))
					check(d.pattern(3)->notes[1][4] == 50, "never a part of the pattern");
			}
		}
	};
	cut = 2;
	d.onPageMessage(*ed::json::parse(R"({"op":"ready"})"));
	d.setProbe(mmDesk::Desk::Probe::Running);
	run(20000);
	check(cuts == 2 && d.pattern(3) && ed::samePattern(*d.pattern(3), start), "the first read, cut twice: the whole pattern is read");

	cutAt = 14;	// not even a header with a trailer
	cut = 1;
	auto p = *d.pattern(3);
	p.notes[1][4] = 50;
	p.notes[0][2] = 61;
	p.amp[0] |= ed::mmStepBit(2);
	d.onPageMessage(*ed::json::parse(R"({"op":"set","kind":"pattern","doc":)" + ed::json::write(ed::mmPatternToJson(p)) + "}"));
	run(9000);
	check(cuts == 3 && ed::decodeMmPattern(m.slots[{0x67, 3}])->notes[0][2] == 61 && d.pattern(3)->notes[0][2] == 61, "an edit whose read-back is cut: confirmed by the next answer");
	check(errors.empty(), ("no error shown " + errors).c_str());
}

// B-202 (CI run 41475648487, mm-song-row-settings step 3): two + on a row of the song that plays, stopped in SONG mode,
// the second one 600 ms after SYSEX RECV left (the journey's pace, a person's too). The first was read back on SYSEX RECV;
// the moment the session left, the desk sent LOAD SONG (pumpSongReload), and the second dump's read-back got no reply at
// all for its 8 s (no request of the song answered until about 10 s after the LOAD SONG): the push failed with the edit
// on the machine. The fake answers no song request for 10 s after a LOAD SONG. Both edits are sent and confirmed, no
// LOAD SONG comes between them, and the song is loaded once SYSEX RECV has been left alone.
void songEditsBackToBack()
{
	std::puts("B-202: two song edits back to back: the second is sent and confirmed, LOAD SONG waits");
	FakeMachine m;
	fillSongMachine(m);
	m.songMode = 1;
	double now = 0;
	double deafUntil = -1;	// no song request answered until then (after a LOAD SONG)
	bool playing = false;	// what the sequencer telemetry says
	int step = 0;
	int loads = 0;			// LOAD SONG taken
	std::string order;		// L: LOAD SONG taken, P: PLAY pressed
	int unanswered = 0;		// song requests not answered
	std::vector<Value> page;
	mmDesk::Desk::Port port;
	port.device.sendSysex = [&](const Bytes& _b)
	{
		if(_b.size() > 7 && _b[6] == 0x6c)
		{
			++loads;
			order += 'L';
			deafUntil = now + 10000;
		}
		if(_b.size() > 7 && _b[6] == 0x6a && now < deafUntil)
		{
			++unanswered;
			return;
		}
		m.take(_b);
	};
	port.device.sendParam = [](uint8_t, uint8_t, uint8_t, uint8_t) {};
	port.device.sendNrpn = [](uint8_t, uint8_t, uint8_t) {};
	port.device.pressKeys = [&](const std::vector<mmDesk::Key>& _k)
	{
		if(mmDesk::RecvSession::isEnterMacro(_k))
			m.screenWord = mmDesk::Screen::GlobalEdit;
		else if(_k == mmDesk::RecvSession::exitKeys())
			m.screenWord = mmDesk::Screen::Main;
		else if(_k == std::vector<mmDesk::Key>{mmDesk::Key::Play})
			order += 'P';
		return true;
	};
	port.toPage = [&](const Value& _v) { page.push_back(_v); g_published.push_back(_v); };
	port.device.nowMs = [&] { return now; };
	mmDesk::Desk d(port);
	const auto run = [&](const double _ms)
	{
		for(double t = 0; t < _ms; t += 10)
		{
			now += 10;
			mmDesk::Telemetry tel = screen(m.screenWord);
			tel.recvCount = m.recvTaken;
			tel.running = playing;
			tel.tempo = 120 * 24;	// a 16th = 125 ms
			if(playing)
				step = static_cast<int>(now / 125) % 16;
			tel.step = step;
			d.onTelemetry(tel);
			d.tick();
			auto replies = std::move(m.replies);
			m.replies.clear();
			for(const auto& r : replies)
				d.onDeviceSysex(r);
		}
	};
	const auto msg = [&](const std::string& _json) { d.onPageMessage(*ed::json::parse(_json)); };
	const auto errors = [&]
	{
		size_t n = 0;
		for(const auto& v : page)
			n += v.find("type")->asString() == "error" && v.find("message")->asString().find("did not read back the song") != std::string::npos;
		return n;
	};
	const auto transposeOf = [](const ed::MmSong& _s) { return static_cast<int>(static_cast<int8_t>(_s.rows[0].bytes[ed::mmSongRow::g_transpose])); };
	const auto shown = [&] { const auto s = d.song(0); return s ? transposeOf(*s) : -99; };
	const auto held = [&] { const auto s = ed::decodeMmSong(m.slots[{0x69, 0}]); return s ? transposeOf(*s) : -99; };
	const auto statusField = [&](const char* _name)
	{
		const auto st = d.status();
		const auto* f = st.find(_name);
		return f && f->isString() ? f->asString() : std::string();
	};
	// the journey's songSettled: SYSEX RECV idle again, then 600 ms
	const auto settled = [&]
	{
		run(200);
		for(int i = 0; i < 3000 && statusField("recv") != "idle"; ++i)
			run(10);
		run(600);
	};
	int id = 1;
	const auto plus = [&]
	{
		auto s = *d.song(0);
		s.rows[0].bytes[ed::mmSongRow::g_transpose] = static_cast<uint8_t>(shown() + 1);
		msg(R"({"op":"set","id":)" + std::to_string(id++) + R"(,"kind":"song","doc":)" + ed::json::write(ed::mmSongToJson(s)) + "}");
	};
	msg(R"({"op":"ready"})");
	d.setProbe(mmDesk::Desk::Probe::Running);
	run(600);
	for(int i = 0; i < 2000 && !d.song(0); ++i)
		run(10);
	check(d.song(0).has_value() && shown() == 0, "song 1 read, its row at transpose 0");
	if(!d.song(0))
		return;

	plus();
	settled();
	check(held() == 1 && shown() == 1, "the first +: on the machine and on the page");
	const int loadsBetween = loads;
	plus();
	settled();
	run(9000);
	check(loadsBetween == 0, "no LOAD SONG between the two edits (SYSEX RECV had just left)");
	check(held() == 2 && shown() == 2 && errors() == 0 && unanswered == 0,
		("the second +: sent, read back and confirmed (" + std::to_string(unanswered) + " requests unanswered, "
			+ std::to_string(errors()) + " toasts)").c_str());
	check(loads == 1, ("once SYSEX RECV was left alone the desk loads the song: " + std::to_string(loads) + " LOAD SONG").c_str());
	{
		const auto st = d.status();
		const auto* ago = st.find("songLoadMsAgo");
		check(ago && ago->asNumber() > 0, "the status line says when the desk sent LOAD SONG");
	}

	// Codex review 2026-12: paused by the editor is not stopped, the firmware ignores LOAD SONG then (B-210). The desk's own
	// load waits for STOP, and SAVE SONG meanwhile does not offer "Load the edits, then save": the load would be refused
	// and the save would store the song without the edits.
	run(11000);
	playing = true;
	run(500);
	msg(R"({"op":"pause","id":90})");
	playing = false;
	run(500);
	plus();
	settled();
	run(9000);
	check(loads == 1, ("paused: the desk sends no LOAD SONG (" + std::to_string(loads - 1) + " sent)").c_str());
	page.clear();
	msg(R"({"op":"saveSong","id":91})");
	{
		const Value* ask = nullptr;
		for(const auto& v : page)
			if(v.find("type")->asString() == "ask")
				ask = &v;
		check(ask && ask->find("ask")->asString() == "overwriteSlot", "paused, SAVE SONG over edits not loaded yet asks");
		check(ask && !ask->find("alternatives"), "and offers no load, which waits for STOP");
	}
	// started, the playhead stands (a machine that follows a standing DAW): LOAD SONG presses STOP first, so none is offered
	page.clear();
	msg(R"({"op":"play","id":96})");
	msg(R"({"op":"saveSong","id":97})");
	{
		const Value* ask = nullptr;
		for(const auto& v : page)
			if(v.find("type")->asString() == "ask")
				ask = &v;
		check(ask && !ask->find("alternatives"), "started but standing, SAVE SONG over edits offers no load either");
	}
	msg(R"({"op":"stop","id":92})");
	run(9000);
	check(loads == 2, "stopped: the desk loads the edited song");
	run(11000);

	// B-214: LOAD SONG by hand while an edit is still on its way loaded the song before the edit and cleared the mark, so
	// the old song stayed loaded. In PATTERN mode the desk loads nothing by itself, so only the hand's LOAD SONG counts here.
	{
		const auto reloadNeeded = [&]
		{
			for(auto it = g_published.rbegin(); it != g_published.rend(); ++it)
				if(it->find("type")->asString() == "machine")
					return it->find("doc")->find("song")->find("reloadNeeded")->asBool();
			return false;
		};
		const auto taken = [&](const int _id)
		{
			for(const auto& v : page)
				if(v.find("type")->asString() == "result" && v.find("id") && v.find("id")->asNumber() == _id)
					return v.find("ok")->asBool();
			return false;
		};
		m.songMode = 0;
		run(3000);
		const int before = held();
		plus();
		run(20);
		check(held() == before && shown() == before + 1, "an edit of the song is on its way");
		msg(R"({"op":"loadSong","id":93,"s":0})");
		run(50);
		check(!taken(93) && loads == 2 && reloadNeeded(), "LOAD SONG by hand meanwhile: not sent, it says so, and the song still needs loading");
		settled();
		run(9000);
		check(held() == before + 1 && loads == 2 && reloadNeeded(), "the edit has landed, not loaded yet (PATTERN mode)");
		msg(R"({"op":"loadSong","id":94,"s":0})");
		run(50);
		check(taken(94) && loads == 3 && !reloadNeeded(), "LOAD SONG by hand now: sent, the edited song is loaded");
		run(11000);
		// in SONG mode the desk loads it by itself after the refused one
		m.songMode = 1;
		run(3000);
		plus();
		run(20);
		msg(R"({"op":"loadSong","id":95,"s":0})");
		settled();
		run(9000);
		check(!taken(95) && loads == 4 && held() == before + 2 && !reloadNeeded(), "in SONG mode the desk loads the edited song itself");
		run(11000);
	}

	// PLAY 0.2 s after an edit of the song played the song before the edit, up to 7 s long. It waits for the edit, loads the
	// song and plays then, once, however often it is asked for; STOP takes it back.
	{
		order.clear();
		plus();
		run(200);
		msg(R"({"op":"play","id":101})");
		double ms = 0;
		for(; ms < 10000 && order.find('P') == std::string::npos; ms += 10)
		{
			run(10);
			if(static_cast<int>(ms) % 500 == 490)
				msg(R"({"op":"play","id":102})");
		}
		check(order == "LP" && held() == shown(), ("PLAY right after an edit: LOAD SONG, then PLAY: " + order).c_str());
		check(ms < 3500, ("without the wait of a song nobody plays: " + std::to_string(static_cast<int>(ms)) + " ms").c_str());
		playing = true;
		run(2000);
		check(order == "LP", ("nothing is pressed again: " + order).c_str());
		msg(R"({"op":"stop","id":103})");
		playing = false;
		run(12000);
		order.clear();
		plus();
		run(200);
		msg(R"({"op":"play","id":104})");
		run(300);
		msg(R"({"op":"stop","id":105})");
		run(12000);
		check(order == "L", ("STOP while PLAY waits: the song is loaded, nothing plays: " + order).c_str());
		run(11000);
	}

	// PLAY went out and the playhead stands (a machine that follows a standing DAW): the firmware keeps its song, as when
	// paused. The desk's own LOAD SONG waits; the song is loaded at the next stop, a stop by the DAW too.
	{
		const int before = loads;
		msg(R"({"op":"play","id":98})");
		run(500);
		plus();
		settled();
		run(9000);
		check(loads == before, ("started, the playhead stands: the desk sends no LOAD SONG (" + std::to_string(loads - before) + " sent)").c_str());
		playing = true;		// the DAW's clock comes
		run(2000);
		playing = false;	// and its MIDI Stop: no STOP from the editor
		run(9000);
		check(loads == before + 1, ("it played and the DAW stopped it: the desk loads the edited song (" + std::to_string(loads - before) + " sent)").c_str());
		run(11000);
	}

	// The read-back still waiting is on the status line with its requests and replies (the log's evidence): a third + while
	// the machine answers no song request (a LOAD SONG just taken)
	deafUntil = now + 60000;
	plus();
	run(3000);
	const auto waiting = statusField("readBack");
	check(waiting.find("song 1: ") == 0 && waiting.find(" 0 replies in ") != std::string::npos && waiting.find(" 0 requests") == std::string::npos,
		("the status line names the read-back waiting: " + waiting).c_str());
	// B-202 (full CI run 41593074249: readsQueued 1, nothing in flight, no request for 13 s): the status line says what holds
	// the reads while one waits
	const auto readsHeld = statusField("readsHeld");
	const bool justSent = readsHeld.empty() && !statusField("reading").empty();	// the last tick sent one: nothing held then
	check(justSent || ((readsHeld.find("in flight") == 0 || readsHeld.find("backoff") == 0) && readsHeld.find("loads pumped") != std::string::npos),
		("the status line says what holds the reads: " + readsHeld).c_str());
	// B-202 (full CI run 41613472074): a waveform request waits for the desk's own reads (the DigiPRO card's read of the 64
	// positions renewed B-195's gate and held a push's read-back past its timeout)
	check(d.machine().asIs().reads, "a read-back waiting: the desk's reads are on (a waveform request waits)");
}

// LOAD KIT of a never-written slot (name byte 0 is 0xff) plays it as NEW KIT (measured, mmDeskFirmwareTest p4).
void kitAsLoaded()
{
	std::printf("a kit as LOAD KIT plays it\n");
	ed::MmKit k;
	k.name = {0xff, 0x00, 'L', 'T', 'I', ' ', 'S', 'I', 'X', '4', 0};
	const auto l = ed::mmKitAsLoaded(k);
	check(std::string(l.name.begin(), l.name.begin() + 7) == "NEW KIT" && l.name[7] == 0 && l.name[8] == 'X' && l.name[9] == '4',
		"a slot marked unused loads as NEW KIT, the rest of its name bytes as stored");
	k.name = {'B', 'A', 'S', 'S', 0};
	check(ed::mmKitAsLoaded(k) == k, "a written kit loads as it is");
}

// revertTrack: a track of the kit that plays goes back to how the kit's slot stores it, in one change; what the kit
// shares between tracks and the other tracks stay.
void revertTrack()
{
	std::printf("revertTrack: a track back as its slot stores it\n");
	ed::MmKit stored;
	stored.position = 7;
	stored.name = {'S', 'T', 'O', 'R', 'E', 'D', 0};
	for(size_t t = 0; t < 6; ++t)
	{
		stored.machines[t] = 1;
		stored.levels[t] = static_cast<uint8_t>(100 + t);
		for(size_t pg = 0; pg < 7; ++pg)
			for(size_t i = 0; i < 8; ++i)
				stored.tracks[t].pages[pg][i] = static_cast<uint8_t>(t * 8 + pg + i);
		for(size_t i = 0; i < 8; ++i)
			stored.tracks[t].midi[i] = static_cast<uint8_t>(20 + t + i);
		stored.trigPos[t] = ed::MmKit::g_noTrigPos;
	}
	stored.mirrorMask = 0x3f;
	stored.lpfMask = 0x3f;
	mmDesk::Documents docs;
	docs.kits[7] = stored;
	mmDesk::EditContext plays;
	plays.currentKit = 7;
	const auto run = [&](const char* _json)
	{
		mmDesk::Clipboard clip;
		return mmDesk::apply(docs, *ed::json::parse(_json), clip, plays);
	};
	docs.working = mmDesk::WorkingKit{stored};
	check(run(R"({"op":"revertTrack","k":7,"t":2})").changes.empty() && run(R"({"op":"revertTrack","k":7,"t":2})").errors.empty(),
		"a track as stored: nothing to revert, no step");
	auto k = stored;
	k.machines[2] = 2;
	k.levels[2] = 9;
	k.tracks[2].pages[0][3] = 99;
	k.tracks[2].pages[6][7] = 98;
	k.tracks[2].multiEnv[1] = 77;
	k.tracks[2].midi[1] = 66;
	ed::mmSetKitOutputs(k, 2, 5);
	ed::mmSetKitInput(k, 2, 5);
	k.assignPage[2][3] = 4;
	k.assignAdd[2][1] = -9;
	k.trigPos[2] = 4;
	k.lpfMask = static_cast<uint8_t>(k.lpfMask & ~(1u << 2));
	k.legatoAmp = static_cast<uint8_t>(k.legatoAmp & ~(1u << 2));
	k.tracks[4].pages[1][1] = 55;
	k.mirrorMask = static_cast<uint8_t>(k.mirrorMask & ~(1u << 4));
	k.multiTrigMode = 2;
	docs.working = mmDesk::WorkingKit{k};
	auto r = run(R"({"op":"revertTrack","k":7,"t":2})");
	check(r.errors.empty() && r.changes.size() == 1 && !r.note.empty(), "one change of the working kit");
	const auto& after = std::get<mmDesk::WorkingKit>(r.changes[0].after).kit;
	check(after.machines[2] == stored.machines[2] && after.levels[2] == stored.levels[2] && after.tracks[2].pages == stored.tracks[2].pages
		&& after.routing[2] == stored.routing[2] && ed::mmKitInput(after, 2) == ed::mmKitInput(stored, 2) && after.assignPage[2] == stored.assignPage[2]
		&& after.assignAdd[2] == stored.assignAdd[2] && after.trigPos[2] == stored.trigPos[2] && after.lpfMask == stored.lpfMask
		&& after.legatoAmp == stored.legatoAmp, "a synth track's machine, pages, level, routing, assign rows, mask bits and forward are the slot's");
	check(after.tracks[2].multiEnv == k.tracks[2].multiEnv && after.tracks[2].midi == k.tracks[2].midi && after.multiTrigMode == k.multiTrigMode
		&& after.tracks[4] == k.tracks[4] && after.mirrorMask == k.mirrorMask, "the kit's shared parts and the other tracks stay");
	r = run(R"({"op":"revertTrack","k":7,"t":8})");
	const auto& midi = std::get<mmDesk::WorkingKit>(r.changes.at(0).after).kit;
	check(r.errors.empty() && midi.tracks[2].midi == stored.tracks[2].midi && midi.tracks[2].pages == k.tracks[2].pages, "a MIDI track: its MIDI page only");
	docs.kits.erase(7);
	check(!run(R"({"op":"revertTrack","k":7,"t":2})").errors.empty(), "a slot not read yet is refused");
}

// soundPut: a finished sound of the host's (deskSounds.h) onto a track, T7-T16 of our own engine too
void soundPut()
{
	std::printf("soundPut: a finished sound onto a track\n");
	using Sounds = deskCore::Sounds<ed::MmKit>;
	check(!mmDesk::MmModel::catalogue().find("sounds"), "no sounds without a host that gives them");
	check(!mmDesk::MmModel::catalogue().find("waves"), "nor DigiPRO waves");
	deskCore::Waves::provide([] { deskCore::Waves::List l; l.original = true; l.single.resize(33); l.digipro.resize(64); l.digipro[1][2] = -300; l.drums.resize(24); l.drums[23][255] = -7; l.sid.resize(1); return l; });
	{
		const auto c = mmDesk::MmModel::catalogue();
		const auto* waves = c.find("waves");
		check(waves && waves->find("original")->asBool() && waves->find("single")->asArray().size() == 33
			&& waves->find("digipro")->asArray()[1].asArray()[2].asNumber() == -300 && waves->find("drums")->asArray()[23].asArray()[255].asNumber() == -7
			&& waves->find("sid")->asArray().size() == 1, "the catalogue has the waves the host gives");
	}
	deskCore::Waves::provide({});
	ed::MmKit from;
	from.machines[3] = 8;
	for(size_t pg = 0; pg < 7; ++pg)
		for(size_t i = 0; i < 8; ++i)
			from.tracks[3].pages[pg][i] = static_cast<uint8_t>(40 + pg + i);
	Sounds::provide([from] { Sounds::List l; l.kits = {from}; l.sounds = {{"DEEP 4", "fm", "FM static", "FM+STAT", 0, 3, 99}}; return l; });
	const auto catalogue = mmDesk::MmModel::catalogue();
	const auto* list = catalogue.find("sounds");
	check(list && list->asArray().size() == 1 && list->asArray()[0].find("kind")->asString() == "fm", "the catalogue names them");
	const auto hex = list->asArray()[0].find("values")->asString();
	check(hex.size() == 112 && hex.substr(0, 4) == "2829" && hex.substr(26, 2) == "63" && hex.substr(110) == "35", "and their values, with the list's VOL");
	ed::MmKit k;
	k.position = 7;
	k.name = {'K', 0};
	for(size_t t = 0; t < 6; ++t)
	{
		k.machines[t] = 1;
		k.levels[t] = static_cast<uint8_t>(90 + t);
		k.trigPos[t] = ed::MmKit::g_noTrigPos;
	}
	ed::mmAddLayers(k);
	mmDesk::Documents docs;
	docs.working = mmDesk::WorkingKit{k};
	mmDesk::EditContext plays;
	plays.currentKit = 7;
	const auto run = [&](const char* _json)
	{
		mmDesk::Clipboard clip;
		return mmDesk::apply(docs, *ed::json::parse(_json), clip, plays);
	};
	auto pages = from.tracks[3].pages;
	pages[1][5] = 99;
	for(const auto t : {2, 13, 21})
	{
		const auto r = run((R"({"op":"soundPut","k":7,"t":)" + std::to_string(t) + R"(,"n":0})").c_str());
		check(r.errors.empty() && r.changes.size() == 1 && r.note.find("DEEP 4 (FM static)") != std::string::npos, "one change of the kit that plays");
		if(r.changes.empty())
			continue;
		const auto& after = std::get<mmDesk::WorkingKit>(r.changes[0].after).kit;
		const auto& part = t < 6 ? after : after.more[ed::mmLayerOf(t)];
		const auto& was = t < 6 ? k : k.more[ed::mmLayerOf(t)];
		const auto at = t < 6 ? static_cast<size_t>(t) : ed::mmLayerTrack(t);
		check(part.machines[at] == 8 && part.tracks[at].pages == pages, "its machine and seven pages, the VOL from the list");
		check(part.levels == was.levels && part.routing == was.routing && part.assignPage == was.assignPage, "the track keeps its LEVEL, outputs and assign rows");
		check((t < 6) == (after.more == k.more), "only that track's layer changes");
	}
	check(!run(R"({"op":"soundPut","k":7,"t":2,"n":1})").errors.empty(), "a sound that is not there is refused");

	// a track's sound B (24-39)
	mmDesk::Clipboard clip;
	std::string error;
	const auto edit = [&](const std::string& _json)
	{
		const auto r = mmDesk::apply(docs, *ed::json::parse(_json), clip, plays);
		error = r.errors.empty() ? "" : r.errors[0];
		if(r.clipboard)
			clip = *r.clipboard;
		if(!r.changes.empty())
			docs.working = std::get<mmDesk::WorkingKit>(r.changes[0].after);
		return r.errors.empty();
	};
	const auto& now = docs.working->kit;
	check(edit(R"({"op":"soundPut","k":7,"t":26,"n":0})") && now.more[2].machines[2] == 8 && now.more[2].tracks[2].pages == pages, "a sound onto T3's sound B");
	check(edit(R"({"op":"param","k":7,"t":26,"page":7,"i":0,"v":1})") && now.more[2].tracks[2].midi[0] == 1, "B on");
	check(edit(R"({"op":"params","k":7,"values":[[26,7,1,90],[26,2,1,50],[2,2,1,51]]})") && now.more[2].tracks[2].midi[1] == 90
		&& now.more[2].tracks[2].pages[2][1] == 50 && now.tracks[2].pages[2][1] == 51, "BLEND and both sounds' values in one edit");
	check(edit(R"({"op":"level","k":7,"t":26,"v":70})") && now.more[2].levels[2] == 70, "B's own level");
	check(!edit(R"({"op":"machine","k":7,"t":2,"model":40})") && error.find("T7 to T16") != std::string::npos
		&& edit(R"({"op":"machine","k":7,"t":26,"model":40})") && now.more[2].machines[2] == ed::g_mmRecPlay
		&& edit(R"({"op":"machine","k":7,"t":26,"model":8})"), "REC-PLAY on a sound B, not on T3");
	check(edit(R"({"op":"param","k":7,"t":26,"page":8,"i":1,"v":43})") && now.more[2].tracks[2].multiEnv[1] == 43, "the texture is B's page 8");
	const auto before = docs.working;
	check(edit(R"({"op":"multiEnv","k":7,"i":1,"v":99})") && now.tracks[5].multiEnv[1] == 99 && now.more[1].tracks[3].multiEnv[1] == 99
		&& now.more[2].tracks[2].multiEnv[1] == 43, "ALL TRACKS' envelope: every track, and no sound B's texture");
	check(now.more[1].tracks[4] == before->kit.more[1].tracks[4] && now.more[1].tracks[5] == before->kit.more[1].tracks[5], "and nothing on the two places after T16");
	docs.working = before;
	{
		// a saved sound: A's machine and pages, B's, B's MIDI page and texture
		const auto hex = [](const std::initializer_list<int> _v) { std::string s; for(const auto v : _v) { char b[3]; std::snprintf(b, sizeof(b), "%02x", v); s += b; } return s; };
		const auto page = [&](const int _v) { return hex({_v, _v, _v, _v, _v, _v, _v, _v}); };
		const auto sound = [&](const int _a, const int _b)
		{
			std::string s = hex({_a});
			for(int p = 0; p < 7; ++p)
				s += page(10 + p);
			s += hex({_b});
			for(int p = 0; p < 7; ++p)
				s += page(20 + p);
			return s + hex({1, 2, 3, 4, 5, 6, 7, 4}) + hex({31, 32, 33, 34, 35, 36});
		};
		const auto set = [&](const std::string& _data) { return edit(R"({"op":"soundSet","k":7,"t":3,"data":")" + _data + "\"}"); };
		check(set(sound(4, 40)) && now.machines[3] == 4 && now.tracks[3].pages[6][7] == 16 && now.more[2].machines[3] == 40
			&& now.more[2].tracks[3].pages[0][0] == 20 && now.more[2].tracks[3].midi[7] == 4 && now.more[2].tracks[3].multiEnv[5] == 36, "a saved sound, both its sounds");
		// how its filter follows the keys comes with a sound A, and stays when only B changes
		docs.working->kit.lpfMask = docs.working->kit.legatoAmp = 0;
		check(set(sound(4, 8)) && now.lpfMask == 0 && now.legatoAmp == 0, "another sound B alone leaves T4's KEY tracking");
		check(set(sound(5, 8)) && now.lpfMask == 1 << 3 && now.legatoAmp == 1 << 3, "another sound A brings its own, on T4 only");
		docs.working->kit.lpfMask = docs.working->kit.hpfMask = 0x3f;
		const auto put = edit(R"({"op":"soundPut","k":7,"t":3,"n":0})");
		check(put && ((now.lpfMask >> 3) & 1) == ((k.lpfMask >> deskCore::Sounds<ed::MmKit>::all().sounds[0].track) & 1) && (now.lpfMask | 1 << 3) == 0x3f, "a finished sound brings its kit's");
		check(set(sound(4, 40)), "back");
		check(!set(sound(4, 13)) && !set(sound(99, 4)) && !set(sound(4, 8).substr(2)) && !set("zz" + sound(4, 8).substr(2)), "one that is broken is refused");
		check(!set(sound(40, 4)), "and one with REC-PLAY as T4's sound A");
		check(!edit(R"({"op":"soundMake","k":7,"t":3,"group":"pads","seed":5})"), "no engine that makes sounds here");
		deskCore::Sounds<ed::MmKit>::provideMaker([&](const std::string&, const uint32_t _seed) { auto m = k; m.machines[0] = static_cast<uint8_t>(_seed); return m; });
		check(edit(R"({"op":"soundMake","k":7,"t":3,"group":"pads","seed":5})") && now.machines[3] == 5, "a new sound");
		deskCore::Sounds<ed::MmKit>::provideMaker({});
	}
	check(!edit(R"({"op":"machine","k":7,"t":26,"model":13})") && error.find("sound B") != std::string::npos, "no FX machine");
	check(!edit(R"({"op":"route","k":7,"t":26,"out":2})") && !edit(R"({"op":"param","k":7,"t":22,"page":0,"i":0,"v":1})"), "B has no outputs of its own; 22 and 23 are no track");
	check(edit(R"({"op":"copySound","k":7,"t":2})") && edit(R"({"op":"pasteSound","k":7,"t":21})") && now.more[4].tracks[3] == now.more[2].tracks[2]
		&& now.more[4].machines[3] == 8 && now.more[4].levels[3] == 70, "a copied sound brings its sound B");
	check(edit(R"({"op":"clearSound","k":7,"t":2})") && now.more[2] == ed::mmBlankLayer(now, 2), "a cleared one has none");
	docs.kits[7] = k;
	check(edit(R"({"op":"revertTrack","k":7,"t":21})") && now.more[4] == k.more[4] && now.more[1] == k.more[1], "Revert track takes B back too");
	docs.working = mmDesk::WorkingKit{ed::mmMachinePart(k)};
	check(!edit(R"({"op":"level","k":7,"t":26,"v":70})"), "the machine itself has no sound B");
	docs.working = mmDesk::WorkingKit{k};
	docs.kits.clear();
	check(!run(R"({"op":"soundPut","k":7,"t":8,"n":0})").errors.empty(), "a MIDI track is refused");
	const auto isTrial = [](const char* _op)
	{
		const auto* c = mmDesk::MmModel::commands().find(_op);
		return c && c->core == deskCore::CoreOp::Trial;
	};
	check(isTrial("trialBegin") && isTrial("trialEnd"), "the sounds tried are a trial of the core, as the Machinedrum's machines");
	Sounds::provide({});
}

// P6: the Control workspace's LFOs run in the plug-in on the machine's steps (deskCore's ModEngine,
// as the Machinedrum's): a link moves a kit value by CC, the page gets the source values, and
// nothing of it is an edit or an undo step.
void modulators()
{
	std::puts("app modulators in the plug-in");
	double now = 0;
	std::vector<Value> page;
	std::vector<std::tuple<uint8_t, uint8_t, uint8_t, uint8_t>> params;
	mmDesk::Desk::Port port;
	port.device.sendSysex = [](const Bytes&) {};
	port.device.sendParam = [&](uint8_t _t, uint8_t _p, uint8_t _i, uint8_t _v) { params.emplace_back(_t, _p, _i, _v); };
	port.device.sendNrpn = [](uint8_t, uint8_t, uint8_t) {};
	port.device.pressKeys = [](const std::vector<mmDesk::Key>&) { return true; };
	port.device.nowMs = [&] { return now; };
	port.toPage = [&](const Value& _v) { page.push_back(_v); g_published.push_back(_v); };
	Value saved;
	port.saveSetup = [&](const Value& _s) { saved = _s; };
	mmDesk::Desk d(port);
	const auto msg = [&](const std::string& _json) { d.onPageMessage(*ed::json::parse(_json)); };
	msg(R"({"op":"ready"})");
	d.setProbe(mmDesk::Desk::Probe::Running);
	d.onTelemetry(screen(mmDesk::Screen::Main));
	d.onDeviceSysex({0xf0, 0, 0x20, 0x3c, 3, 0, 0x72, 0x04, 1, 0xf7});	// pattern 1
	d.onDeviceSysex({0xf0, 0, 0x20, 0x3c, 3, 0, 0x72, 0x02, 2, 0xf7});	// kit 2
	ed::MmKit k;
	k.position = 2;
	k.machines.fill(1);
	k.trigPos.fill(0xff);
	d.onDeviceSysex(ed::encodeMmKit(k));
	check(d.workingKit() && d.workingKit()->position == 2, "the kit that plays starts as its slot");
	msg(R"({"op":"modSet","id":1,"doc":{"schema":"mm-desk/modulators","version":1,
		"sources":[{"id":"l1","kind":"lfo","shape":1,"rate":"1/16","depth":100}],
		"links":[{"source":"l1","track":0,"param":16,"min":0,"max":127}]}})");
	const auto last = [&](const char* _type) -> const Value*
	{
		for(auto it = page.rbegin(); it != page.rend(); ++it)
			if(it->find("type")->asString() == _type)
				return &*it;
		return nullptr;
	};
	check(last("result") && last("result")->find("ok")->asBool() && saved.isObject(), "modSet is taken and kept with the project");
	check(last("mod") && last("mod")->find("runs")->asString() == "plug-in", "the page gets the setup back (mod)");
	for(int step = 0; step < 8; ++step)
	{
		now += 125;
		auto t = screen(mmDesk::Screen::Main);
		t.step = step;
		t.running = true;
		d.onTelemetry(t);
	}
	bool moved = false;
	for(const auto& [t, pg, i, v] : params)
		moved |= t == 0 && pg == 2 && i == 0;
	check(moved, "the link moves FLT page value 1 of track 1 by CC on the machine's steps");
	check(!d.coreState().history().canUndo(), "modulation is not an undo step");
	check(last("mod") && last("mod")->find("values")->asArray().size() == 1, "the page gets the source's value");

	// B-123: the page's solo and the mutes the person had before it are kept with the project, beside the modulators
	const auto list = [](const Value* _m, const char* _key)
	{
		std::vector<int> out;
		if(_m)
			for(const auto& v : _m->find(_key)->asArray())
				out.push_back(static_cast<int>(v.asNumber()));
		return out;
	};
	const auto sources = [](const Value& _doc) { return _doc.find("sources")->asArray().size(); };
	check(saved.find("schema")->asString() == "mm-desk/modulators" && saved.find("version")->asNumber() == 1 && sources(saved) == 1 && !saved.find("knobCcs"),
		"the MM writes its setup in the 0.x shape (the bare modulators, solo beside them), so 0.7 reads it");
	check(saved.find("solo") == nullptr, "no solo yet: the setup holds none");
	msg(R"({"op":"soloSet","id":2,"tracks":[4,1],"mutes":[0,7]})");
	check(last("result")->find("ok")->asBool() && saved.find("solo") && list(saved.find("solo"), "tracks") == std::vector<int>{1, 4}
		&& list(saved.find("solo"), "mutes") == std::vector<int>{0, 7} && sources(saved) == 1, "soloSet: kept with the project, sorted, the modulators beside it");
	msg(R"({"op":"soloSet","id":3,"tracks":[4,12,21],"mutes":[13]})");
	check(last("result")->find("ok")->asBool() && list(saved.find("solo"), "tracks") == std::vector<int>{4, 12, 21}, "T7 to T16 are kept with the solo too");
	msg(R"({"op":"soloSet","id":3,"tracks":[4,1],"mutes":[0,7]})");
	msg(R"({"op":"soloSet","id":3,"tracks":[1,22]})");
	check(!last("result")->find("ok")->asBool() && list(saved.find("solo"), "tracks") == std::vector<int>{1, 4}, "a track out of range changes nothing");
	msg(R"({"op":"modSet","id":4,"doc":{"schema":"mm-desk/modulators","version":1,"sources":[],"links":[]}})");
	check(sources(saved) == 0 && list(saved.find("solo"), "tracks") == std::vector<int>{1, 4}, "a modulator change keeps the solo in the setup");
	const auto project = saved;
	page.clear();
	check(d.loadSetup(deskCore::modSetupToJson({}, mmDesk::g_mmModLimits)).empty() && list(last("solo"), "tracks").empty(), "a project without a solo: none, and the page is told");
	page.clear();
	check(d.loadSetup(project).empty() && list(last("solo"), "tracks") == std::vector<int>{1, 4} && list(last("solo"), "mutes") == std::vector<int>{0, 7},
		"a project's solo loads and is said to the page");
	// the bare modulators document with the solo beside it (0.x and 1.0 write it); and the mm-desk/setup wrapper
	page.clear();
	check(d.loadSetup(*ed::json::parse(R"({"schema":"mm-desk/modulators","version":1,"sources":[{"id":"l1","kind":"lfo","rate":"1/8"}],
		"links":[{"source":"l1","track":1,"param":9}],"solo":{"tracks":[2],"mutes":[5]}})")).empty()
		&& list(last("solo"), "tracks") == std::vector<int>{2} && last("mod") && last("mod")->find("doc")->find("sources")->asArray().size() == 1,
		"a 0.x project's setup (bare modulators, solo beside them) loads");
	check(d.loadSetup(*ed::json::parse(R"({"schema":"mm-desk/setup","version":1,"modulators":{"schema":"mm-desk/modulators","version":1,"sources":[]},
		"solo":{"tracks":[7]}})")).empty() && list(last("solo"), "tracks") == std::vector<int>{7}, "the wrapper (mm-desk/setup) is read too");
	// a newer editor's setup: what can be used loads, a bad item is left out alone; a newer major is the default
	page.clear();
	auto errors = d.loadSetup(*ed::json::parse(R"({"schema":"mm-desk/setup","version":1.1,"engine":"x",
		"modulators":{"schema":"mm-desk/modulators","version":1,"sources":[{"id":"l1","kind":"lfo"},{"id":"w1","kind":"wave"}],
			"links":[{"source":"l1","track":5,"param":63},{"source":"l1","track":22,"param":1},{"source":"w1","track":0,"param":0}]},
		"solo":{"tracks":[0,11]}})"));
	const auto* mod = last("mod");
	check(errors.size() == 3 && mod && mod->find("doc")->find("sources")->asArray().size() == 1 && mod->find("doc")->find("links")->asArray().size() == 1
		&& list(last("solo"), "tracks") == std::vector<int>{0, 11}, "a newer setup: the unknown kind and the links it cannot use are left out alone");
	page.clear();
	errors = d.loadSetup(*ed::json::parse(R"({"schema":"mm-desk/setup","version":2,"solo":{"tracks":[3]}})"));
	check(errors.size() == 1 && last("mod")->find("doc")->find("sources")->asArray().empty() && list(last("solo"), "tracks").empty(),
		"a newer major version: the default setup (not the previous project's), and said");
	check(d.loadSetup(project).empty(), "the project's setup again");
	page.clear();
	msg(R"({"op":"ready"})");
	check(list(last("solo"), "tracks") == std::vector<int>{1, 4}, "a page made again gets the solo");
	msg(R"({"op":"soloSet","id":5,"tracks":[],"mutes":[3]})");
	check(saved.find("solo") == nullptr, "no solo: the setup says none");

	// 0.8, MIDI Learn: the learned CCs are kept beside the modulators and the solo (the 0.x shape stays, so 0.7 reads it)
	{
		deskCore::LearnMapping m;
		m.ch = deskCore::g_learnAnyChannel; m.cc = 21; m.at = {2, 1, 3};
		deskCore::LearnMapping lvl;
		lvl.ch = 4; lvl.cc = 7; lvl.at = {5, 7, 0}; lvl.mode = deskCore::LearnMode::RelativeOffset;
		check(d.loadSetup(project).empty() && d.mappings().empty(), "a project without mappings: none");
		d.setMappings({m, lvl});
		check(d.mappings().size() == 2 && saved.find("mappings") && saved.find("mappings")->asArray().size() == 2
			&& saved.find("schema")->asString() == "mm-desk/modulators" && saved.find("solo"), "setMappings: kept beside the modulators and the solo, in the 0.x shape");
		check(saved.find("mappings")->asArray()[0].find("pg")->asNumber() == 1, "a mapping carries its DATA page");
		const auto withMappings = saved;
		const auto n = saved.find("mappings")->asArray().size();
		d.setMappings({m, lvl});
		check(saved.find("mappings")->asArray().size() == n, "the same list again changes nothing");
		d.loadSetup(project);
		check(d.mappings().empty(), "another project's setup replaces them");
		check(d.loadSetup(withMappings).empty() && d.mappings() == std::vector<deskCore::LearnMapping>{m, lvl}, "a project's mappings load");
		std::vector<std::string> bad;
		const auto parsed = deskCore::setupFromJson(*ed::json::parse(R"({"schema":"mm-desk/modulators","version":1,"sources":[],"mappings":[
			{"ch":0,"cc":5,"t":2,"pg":1,"i":7},{"ch":0,"cc":6,"t":6,"pg":1,"i":0},{"ch":0,"cc":7,"t":0,"pg":8,"i":0},{"ch":0,"cc":8,"t":0,"i":0}]})"),
			mmDesk::g_mmSetupSpec, bad);
		check(parsed.mappings.size() == 1 && bad.size() == 3, "a mapping outside the limits (track 6, page 8) or without its page is left out alone");
		check(mmDesk::g_mmSetupSpec.learn.tracks == 6 && mmDesk::g_mmSetupSpec.learn.pages == 8 && mmDesk::g_mmSetupSpec.learn.params == 8,
			"the Monomachine's learn limits: 6 tracks, 8 pages (7 DATA pages and the level), 8 values a page");
		d.loadSetup(project);
	}

	// I-003: FOLLOW PLAYED TRACK is kept beside the modulators (the 0.x shape: a bare member 0.7 ignores), off by default
	const auto follow = [&]() { const auto* m = last("follow"); return m && m->find("on")->asBool(); };
	check(saved.find("followPlayed") == nullptr, "follow: not written while off");
	msg(R"({"op":"followSet","id":6,"on":true})");
	check(last("result")->find("ok")->asBool() && saved.find("followPlayed") && saved.find("followPlayed")->asBool() && saved.find("schema")->asString() == "mm-desk/modulators",
		"followSet on: kept with the project, in the bare shape");
	const auto followProject = saved;
	page.clear();
	check(d.loadSetup(deskCore::modSetupToJson({}, mmDesk::g_mmModLimits)).empty() && !follow(), "a project without it: off, and the page is told");
	page.clear();
	check(d.loadSetup(followProject).empty() && follow(), "a project that has it: on, and the page is told");
	page.clear();
	msg(R"({"op":"ready"})");
	check(follow(), "a page made again gets it");
	check(d.loadSetup(*ed::json::parse(R"({"schema":"mm-desk/setup","version":1,"followPlayed":true})")).empty() && follow(), "the wrapper has it too");
	check(d.loadSetup(*ed::json::parse(R"({"schema":"mm-desk/modulators","version":1,"sources":[],"links":[],"followPlayed":3})")).size() == 1 && !follow(),
		"a value that is not a boolean is off, and said");
	msg(R"({"op":"followSet","id":7,"on":true})");
	msg(R"({"op":"followSet","id":8,"on":false})");
	check(saved.find("followPlayed") == nullptr, "followSet off: the setup says nothing");

	// I-070: AUTO RECEIVE is kept beside the modulators as FOLLOW PLAYED TRACK is, on by default (Radek, 2026-11-05: a dump
	// from the host lands as on the Machinedrum); off is what is written
	const auto autoRx = [&]() { const auto* m = last("autoReceive"); return m && m->find("on")->asBool(); };
	check(deskCore::g_autoReceiveDefault && d.autoReceive() && saved.find("autoReceive") == nullptr, "auto receive: on by default, not written");
	page.clear();
	msg(R"({"op":"autoReceiveSet","id":9,"on":false})");
	check(last("result")->find("ok")->asBool() && !d.autoReceive() && saved.find("autoReceive") && !saved.find("autoReceive")->asBool()
		&& saved.find("schema")->asString() == "mm-desk/modulators", "autoReceiveSet off: kept with the project as false, in the bare shape");
	check(last("autoReceive") == nullptr, "autoReceiveSet: no echo (the page sets it from the result)");
	const auto offProject = saved;
	page.clear();
	check(d.loadSetup(deskCore::modSetupToJson({}, mmDesk::g_mmModLimits)).empty() && d.autoReceive() && last("autoReceive") && autoRx(),
		"a project without it (as every 0.8.x project, the bare shape): on, and the page is told");
	page.clear();
	check(d.loadSetup(*ed::json::parse(R"({"schema":"mm-desk/modulators","version":1,"sources":[],"links":[],"solo":{"tracks":[1],"mutes":[]}})")).empty()
		&& d.autoReceive() && autoRx(), "a 0.8.x project with a solo and no autoReceive: on");
	page.clear();
	check(d.loadSetup(*ed::json::parse(R"({"schema":"mm-desk/modulators","version":1,"sources":[],"links":[],"autoReceive":true})")).empty()
		&& d.autoReceive() && autoRx(), "a 0.9.0 test build's project that turned it on: on");
	page.clear();
	check(d.loadSetup(offProject).empty() && !d.autoReceive() && last("autoReceive") && !autoRx(), "a project that turned it off: off, and the page is told");
	page.clear();
	msg(R"({"op":"ready"})");
	check(last("autoReceive") && !autoRx(), "a page made again gets it");
	check(d.loadSetup(*ed::json::parse(R"({"schema":"mm-desk/setup","version":1,"autoReceive":false})")).empty() && !d.autoReceive(), "the wrapper has it too");
	check(d.loadSetup(*ed::json::parse(R"({"schema":"mm-desk/modulators","version":1,"sources":[],"links":[],"autoReceive":"no"})")).size() == 1
		&& d.autoReceive(), "a value that is not a boolean is the default (on), and said");
	msg(R"({"op":"autoReceiveSet","id":10,"on":false})");
	check(!d.autoReceive() && saved.find("autoReceive") && !saved.find("autoReceive")->asBool(), "autoReceiveSet off: written as false");
	msg(R"({"op":"autoReceiveSet","id":11,"on":true})");
	check(d.autoReceive() && saved.find("autoReceive") == nullptr, "autoReceiveSet on: the setup says nothing (the default)");
}

// Codex review 2026-12: a slot not read yet may hold a kit, or a pattern that links another kit. SAVE KIT over it and a
// pick that may lose the kit's edits wait for the read, then ask as they do for a slot that was read.
void unreadSlotsAsk()
{
	std::puts("a slot not read yet: SAVE KIT and a pick wait for the read, then ask");
	double now = 0;
	std::vector<Value> page;
	std::vector<Bytes> wire;
	mmDesk::Desk::Port port;
	port.device.sendSysex = [&](const Bytes& _b) { wire.push_back(_b); };
	port.device.sendParam = [](uint8_t, uint8_t, uint8_t, uint8_t) {};
	port.device.sendNrpn = [](uint8_t, uint8_t, uint8_t) {};
	port.device.pressKeys = [](const std::vector<mmDesk::Key>&) { return true; };
	port.device.nowMs = [&] { return now; };
	port.toPage = [&](const Value& _v) { page.push_back(_v); g_published.push_back(_v); };
	const auto last = [&](const char* _type) -> const Value*
	{
		for(auto it = page.rbegin(); it != page.rend(); ++it)
			if(it->find("type")->asString() == _type)
				return &*it;
		return nullptr;
	};
	const auto status = [](const uint8_t _p, const uint8_t _v) { return Bytes{0xf0, 0, 0x20, 0x3c, 3, 0, 0x72, _p, _v, 0xf7}; };
	ed::MmKit stored;
	stored.position = 2;
	stored.machines.fill(1);
	stored.trigPos.fill(0xff);
	stored.name = {'S', 'T', 'O', 'R', 'E', 'D'};
	mmDesk::Desk d(port);
	const auto send = [&](const std::string& _json)
	{
		page.clear();
		wire.clear();
		d.onPageMessage(*ed::json::parse(_json));
		for(int i = 0; i < 40; ++i)
		{
			now += 50;
			d.onTelemetry(screen(mmDesk::Screen::Main));
			d.tick();
		}
	};
	const auto refused = [&]
	{
		const auto* r = last("result");
		return r && !r->find("ok")->asBool() && !last("ask")
			&& r->find("errors")->asArray()[0].asString().find("still being read") != std::string::npos;
	};
	const auto asked = [&](const char* _what) { const auto* a = last("ask"); return a && a->find("ask")->asString() == _what; };
	const auto sent = [&](const Bytes& _b) { return std::find(wire.begin(), wire.end(), _b) != wire.end(); };
	const auto requested = [&](const uint8_t _command, const uint8_t _slot)
	{
		return std::any_of(wire.begin(), wire.end(), [&](const Bytes& _b) { return _b.size() > 7 && _b[6] == _command && _b[7] == _slot; });
	};
	d.onPageMessage(*ed::json::parse(R"({"op":"ready"})"));
	d.setProbe(mmDesk::Desk::Probe::Running);
	d.onTelemetry(screen(mmDesk::Screen::Main));
	d.onDeviceSysex(status(0x04, 1));
	d.onDeviceSysex(status(0x02, 2));
	d.onDeviceSysex(ed::encodeMmKit(stored));

	send(R"({"op":"saveKit","k":9,"id":1})");
	check(refused() && !sent(ed::mmSaveKit(9)), "SAVE KIT 10 before its slot is read: refused, nothing saved");
	check(requested(0x53, 9), "and the slot is read now");
	auto other = stored;
	other.position = 9;
	d.onDeviceSysex(ed::encodeMmKit(other));
	send(R"({"op":"saveKit","k":9,"id":2})");
	check(asked("overwriteSlot") && !sent(ed::mmSaveKit(9)), "read, it holds a kit: the overwrite question");
	other.name.fill(0);
	d.onDeviceSysex(ed::encodeMmKit(other));
	send(R"({"op":"saveKit","k":9,"id":21})");
	check(asked("overwriteSlot") && !sent(ed::mmSaveKit(9)), "a kit without a name is a kit: the question too");
	auto cleared = mmDesk::emptyKit(other, 9);
	check(mmDesk::kitIsEmpty(cleared), "a cleared kit is empty");
	cleared.levels[2] = 90;
	check(!mmDesk::kitIsEmpty(cleared), "one with a level changed is not");

	auto edited = stored;
	edited.tracks[0].pages[2][0] = 99;
	send(R"({"op":"set","id":3,"kind":"workingKit","doc":)" + ed::json::write(ed::mmKitToJson(edited)) + "}");
	send(R"({"op":"select","p":5,"id":4})");
	check(refused() && !sent(ed::mmLoadPattern(5)), "a pattern of banks A-D not read yet with the kit edited: refused, the edits stay");
	check(requested(0x68, 5), "and the pattern is read now");
	auto links = emptyPattern(5);
	links.kit = 9;
	d.onDeviceSysex(ed::encodeMmPattern(links));
	send(R"({"op":"select","p":5,"id":5})");
	check(asked("discardKit") && !sent(ed::mmLoadPattern(5)), "read, it links another kit: the question about the edits");
	// a stored name keeps bytes behind its NUL: they are no part of what the question calls the kit
	other.name = {'A', 'E', '-', 'T', 'Q', '!', 0, 0, 0, 0, 1};
	d.onDeviceSysex(ed::encodeMmKit(other));
	send(R"({"op":"select","p":5,"id":51})");
	check(asked("discardKit") && last("ask")->find("message")->asString().find("<b>K010 AE-TQ!</b>") != std::string::npos,
		"the question names the kit up to its NUL");
	check(last("ask")->find("message")->asString().find("Changed since it was saved: the sound of track 1.") != std::string::npos,
		"and says what was changed");
	{
		const auto* alts = last("ask")->find("alternatives");
		const auto* first = alts && !alts->asArray().empty() ? alts->asArray()[0].find("first") : nullptr;
		check(first && first->asArray().size() == 1 && first->asArray()[0].find("op")->asString() == "saveKit", "and offers to save the kit first");
	}
	edited = stored;
	edited.machines[0] = stored.machines[0] == 3 ? 14 : 3;
	send(R"({"op":"set","id":52,"kind":"workingKit","doc":)" + ed::json::write(ed::mmKitToJson(edited)) + "}");
	send(R"({"op":"select","p":5,"id":53})");
	check(asked("discardKit") && last("ask")->find("message")->asString().find("track 1 was ") != std::string::npos
		&& last("ask")->find("message")->asString().find(edited.machines[0] == 3 ? "now SID-6581" : "now SW-ENS") != std::string::npos, "another machine is said with both names");
	send(R"({"op":"chain","patterns":[5,5],"id":54})");
	check(asked("discardKit") && last("ask")->find("command")->find("op")->asString() == "chain", "a chain with a pattern of another kit asks as well");
	// a song that starts brings the kits of its rows
	{
		auto one = emptyPattern(1);
		one.kit = 2;
		d.onDeviceSysex(ed::encodeMmPattern(one));
		ed::MmSong song;
		song.position = 3;
		for(auto& row : song.rows)
		{
			row.bytes[0] = ed::MmSong::g_end;
			row.bytes[22] = row.bytes[23] = 0xff;	// keeps the tempo
		}
		song.rows[0].bytes[0] = 1;
		song.rows[1].bytes[0] = 5;
		d.onDeviceSysex(status(0x08, 3));
		d.onDeviceSysex(status(0x10, 0));
		d.onDeviceSysex(ed::encodeMmSong(song));
		send(R"({"op":"play","id":55})");
		check(!asked("discardKit"), "PLAY in PATTERN mode asks nothing");
		send(R"({"op":"seqMode","song":true,"id":56})");
		check(!asked("discardKit"), "SONG mode while stopped asks nothing");
		d.onDeviceSysex(status(0x10, 1));
		send(R"({"op":"play","id":57})");
		check(asked("discardKit") && last("ask")->find("command")->find("op")->asString() == "play", "PLAY in SONG mode with a row of another kit asks");
		send(R"({"op":"playFrom","i":0,"id":58})");
		check(asked("discardKit"), "play from a row asks");
		song.rows[1].bytes[0] = 1;
		d.onDeviceSysex(ed::encodeMmSong(song));
		send(R"({"op":"play","id":59})");
		check(!asked("discardKit"), "a song of the same kit asks nothing");
		d.onDeviceSysex(status(0x10, 0));
	}
	send(R"({"op":"select","p":70,"id":6})");
	check(last("result")->find("ok")->asBool() && sent(ed::mmLoadPattern(70)), "banks E-H load no kit: a pattern not read yet is picked at once");
}

// P6: the questions, errors, the machine's own screen and a restart, as the page gets them.
void asksAndErrors()
{
	std::puts("asks, errors, the LCD and a restart");
	double now = 0;
	std::vector<Value> page;
	std::vector<Bytes> wire;
	mmDesk::Desk::Port port;
	port.device.sendSysex = [&](const Bytes& _b) { wire.push_back(_b); };
	port.device.sendParam = [](uint8_t, uint8_t, uint8_t, uint8_t) {};
	port.device.sendNrpn = [](uint8_t, uint8_t, uint8_t) {};
	port.device.pressKeys = [](const std::vector<mmDesk::Key>&) { return true; };
	port.device.nowMs = [&] { return now; };
	port.toPage = [&](const Value& _v) { page.push_back(_v); g_published.push_back(_v); };
	const auto last = [&](const char* _type) -> const Value*
	{
		for(auto it = page.rbegin(); it != page.rend(); ++it)
			if(it->find("type")->asString() == _type)
				return &*it;
		return nullptr;
	};
	const auto status = [](const uint8_t _p, const uint8_t _v) { return Bytes{0xf0, 0, 0x20, 0x3c, 3, 0, 0x72, _p, _v, 0xf7}; };
	ed::MmKit stored;
	stored.position = 2;
	stored.machines.fill(1);
	stored.trigPos.fill(0xff);
	stored.name = {'S', 'T', 'O', 'R', 'E', 'D'};
	ed::MmKit other = stored;
	other.position = 4;
	{
		mmDesk::Desk d(port);
		const auto msg = [&](const std::string& _json) { d.onPageMessage(*ed::json::parse(_json)); };
		msg(R"({"op":"ready"})");
		d.showLcd(Bytes(1024, 0x33));
		check(last("lcd") != nullptr, "while the machine starts, its own LCD goes to the page");
		d.setProbe(mmDesk::Desk::Probe::Running);
		d.onTelemetry(screen(mmDesk::Screen::Main));
		d.onDeviceSysex(status(0x04, 1));
		d.onDeviceSysex(status(0x02, 2));
		d.onDeviceSysex(ed::encodeMmKit(stored));
		d.onDeviceSysex(ed::encodeMmKit(other));
		auto edited = stored;
		edited.tracks[0].pages[2][0] = 99;
		msg(R"({"op":"set","id":1,"kind":"workingKit","doc":)" + ed::json::write(ed::mmKitToJson(edited)) + "}");
		msg(R"({"op":"loadKit","k":4,"id":2})");
		const auto* a = last("ask");
		check(a && a->find("ask")->asString() == "loadKit" && a->find("command")->find("k")->asNumber() == 4 && !a->find("message")->asString().empty(),
			"LOAD KIT over unsaved edits asks first, with the command to resend");
		{
			// its other way on: Save and load = SAVE KIT to the current slot first (MM-PORT-PLAN f)
			const auto* alts = a ? a->find("alternatives") : nullptr;
			const auto* alt = alts && alts->isArray() && alts->asArray().size() == 1 ? &alts->asArray()[0] : nullptr;
			const auto* first = alt ? alt->find("first") : nullptr;
			check(alt && alt->find("label")->asString() == "Save and load" && first && first->isArray() && first->asArray().size() == 1
				&& first->asArray()[0].find("op")->asString() == "saveKit" && !first->asArray()[0].find("k"),
				"LOAD KIT's question offers Save and load: SAVE KIT to the current slot, then the load with force");
			msg(R"({"op":"loadKit","k":2,"id":4})");
			const auto* re = last("ask");
			check(re && re->find("ask")->asString() == "reloadKit" && !re->find("alternatives"), "a reload asks without it (there is nothing to save first)");
		}
		msg(R"({"op":"saveKit","k":4,"id":3})");
		check(last("ask") && last("ask")->find("ask")->asString() == "overwriteSlot", "SAVE KIT over a slot that holds a kit asks first");
		// The library's slot ops ask before they lose something (DESIGN-UNIFY.md phase 7, as the Machinedrum's), the
		// page sends them again with force
		const auto result = [&](const int _id) -> const Value*
		{
			for(auto it = page.rbegin(); it != page.rend(); ++it)
				if(it->find("type")->asString() == "result" && it->find("id") && it->find("id")->asNumber() == _id)
					return &*it;
			return nullptr;
		};
		msg(R"({"op":"kitClear","k":4,"id":5,"g":50})");
		check(last("ask") && last("ask")->find("ask")->asString() == "clearSlot" && last("ask")->find("command")->find("op")->asString() == "kitClear"
			&& d.kit(4)->name == other.name, "kitClear asks first (clearSlot); nothing is cleared before the answer");
		msg(R"({"op":"kitClear","k":4,"id":6,"g":50,"force":true})");
		check(result(6) && result(6)->find("ok")->asBool() && d.kit(4)->name[0] == 0 && d.kit(4)->machines[3] == 1, "with force: K5 is six GND-SIN tracks, no name");
		msg(R"({"op":"kitRename","k":4,"id":7,"g":51,"name":"solo"})");
		check(result(7) && result(7)->find("ok")->asBool() && d.kit(4)->name[0] == 'S' && d.kit(4)->name[3] == 'O', "a stored kit renamed: no question");
		msg(R"({"op":"kitCopyTo","from":4,"to":2,"id":8,"g":52})");
		const auto* over = last("ask");
		check(over && over->find("ask")->asString() == "overwriteSlot" && over->find("message")->asString().find("kit that plays") != std::string::npos,
			"a kit copied over the kit that plays asks (it is loaded too)");
		msg(R"({"op":"patClear","p":1,"id":9,"g":53})");
		check(result(9) && result(9)->find("ok")->asBool() == false && last("ask")->find("command")->find("op")->asString() != "patClear",
			"a pattern not read yet: refused, no question");
		{
			// MM-095 review: a pattern with trigs and another kit copied over the pattern that plays (A02, kit 3) while
			// the kit is edited: one question naming both, the overwrite and the switch that loses the edits
			auto plays = emptyPattern(1);
			plays.kit = 2;
			plays.amp[0] = 1;
			auto from = emptyPattern(6);
			from.kit = 4;
			from.amp[1] = 1;
			d.onDeviceSysex(ed::encodeMmPattern(plays));
			d.onDeviceSysex(ed::encodeMmPattern(from));
			msg(R"({"op":"patCopyTo","from":6,"to":1,"id":30,"g":70})");
			const auto* both = last("ask");
			const auto* also = both ? both->find("also") : nullptr;
			const auto named = [&](const std::string& _w) { if(both->find("ask")->asString() == _w) return true;
				if(also && also->isArray()) for(const auto& x : also->asArray()) if(x.asString() == _w) return true; return false; };
			check(both && both->find("command")->find("op")->asString() == "patCopyTo" && named("overwriteSlot") && named("discardKit")
				&& d.pattern(1)->kit == 2, "a pattern copied over the one that plays, with another kit, over kit edits: one question, the overwrite and the lost edits");
		}
		{
			// 0.6 wave 1: the song slots. S04 holds a song, S05 and S06 are empty; the library's ops over them.
			ed::MmSong held;
			held.position = 3;
			held.name = {'H', 'E', 'L', 'D'};
			held.rows[0].bytes[ed::mmSongRow::g_pattern] = 1;
			held.rows[0].bytes[ed::mmSongRow::g_length] = 16;
			held.rows[0].bytes[ed::mmSongRow::g_tempo] = held.rows[0].bytes[ed::mmSongRow::g_tempo + 1] = 0xff;
			held.rows[1].bytes[ed::mmSongRow::g_pattern] = ed::MmSong::g_end;
			held.rows[1].bytes[ed::mmSongRow::g_tempo] = held.rows[1].bytes[ed::mmSongRow::g_tempo + 1] = 0xff;
			const auto none = mmDesk::emptySong(held, 4);
			check(mmDesk::songIsEmpty(none) && !mmDesk::songIsEmpty(held), "a song slot is empty with no name and no row but END");
			d.onDeviceSysex(ed::encodeMmSong(held));
			d.onDeviceSysex(ed::encodeMmSong(none));
			d.onDeviceSysex(ed::encodeMmSong(mmDesk::emptySong(held, 5)));
			msg(R"({"op":"songPaste","s":4,"id":20,"g":60})");
			check(result(20) && !result(20)->find("ok")->asBool(), "song paste: nothing copied");
			msg(R"({"op":"songCopy","s":3,"id":21,"g":61})");
			msg(R"({"op":"songPaste","s":4,"id":22,"g":61})");
			check(result(22) && result(22)->find("ok")->asBool() && d.song(4) && d.song(4)->rows[0].pattern() == 1 && d.song(4)->name[0] == 'H' && d.song(4)->position == 4,
				"song paste into an empty slot: no question, the song written there");
			msg(R"({"op":"songRename","s":4,"name":"renamed","id":25,"g":64})");
			check(result(25) && result(25)->find("ok")->asBool() && d.song(4)->name[0] == 'R', "a song renamed: no question");
			msg(R"({"op":"songCopyTo","from":3,"to":4,"id":23,"g":62})");
			const auto* over = last("ask");
			check(over && over->find("ask")->asString() == "overwriteSlot" && over->find("command")->find("op")->asString() == "songCopyTo",
				"a song written over one that holds something asks first (overwriteSlot)");
			msg(R"({"op":"songCopyTo","from":3,"to":5,"name":"saved here","id":24,"g":63})");
			check(result(24) && result(24)->find("ok")->asBool() && d.song(5) && d.song(5)->name[0] == 'S' && d.song(5)->name[6] == 'H' && d.song(5)->rows[0].pattern() == 1,
				"Save to...: a named copy into an empty slot");
			msg(R"({"op":"songClear","s":4,"id":26,"g":65})");
			check(last("ask") && last("ask")->find("ask")->asString() == "clearSlot" && d.song(4)->rows[0].pattern() == 1, "song clear asks first (clearSlot)");
			msg(R"({"op":"songClear","s":4,"id":27,"g":65,"force":true})");
			check(result(27) && result(27)->find("ok")->asBool() && mmDesk::songIsEmpty(*d.song(4)), "with force: the song is empty");
			msg(R"({"op":"songClear","s":5,"id":28,"g":66,"force":true})");
			msg(R"({"op":"songClear","s":5,"id":29,"g":67})");
			check(result(29) && result(29)->find("ok")->asBool(), "clearing an empty song asks nothing");
		}
		page.clear();
		d.setProbe(mmDesk::Desk::Probe::Loading);
		d.setProbe(mmDesk::Desk::Probe::Running);
		d.flush();
		check(last("reset") != nullptr && !d.workingKit(), "a restart: the page starts over");
	}
	{
		// Over a wire nothing drives SYSEX RECV (MM-P4): a dump waits for the person (recv.waiting, SEND n) until
		// the page says the machine is on it (hwSend); one the machine then never reads back is an error.
		mmDesk::Desk d(port, mmDesk::wireProfile());
		const auto msg = [&](const std::string& _json) { d.onPageMessage(*ed::json::parse(_json)); };
		msg(R"({"op":"ready"})");
		d.onDeviceSysex(status(0x04, 1));
		d.onDeviceSysex(status(0x02, 2));
		d.onDeviceSysex(ed::encodeMmPattern(emptyPattern(1)));
		auto p = emptyPattern(1);
		p.amp[0] = 1;
		msg(R"({"op":"set","id":4,"kind":"pattern","doc":)" + ed::json::write(ed::mmPatternToJson(p)) + "}");
		const auto sent = wire.size();
		for(int i = 0; i < 20; ++i)
		{
			now += 100;
			d.onDeviceSysex(status(0x04, 1));
			d.tick();
		}
		const auto* m = last("machine");
		const auto* recv = m ? m->find("doc")->find("recv") : nullptr;
		bool dumped = false;
		for(size_t i = sent; i < wire.size(); ++i)
			dumped = dumped || (wire[i].size() > 6 && wire[i][6] == ed::g_mmPatternDump);
		check(recv && recv->find("state")->asString() == "waitingUser" && recv->find("waiting")->asNumber() == 1 && !dumped,
			"over HW MIDI the pattern dump waits for the person's SYSEX RECV (SEND 1)");
		msg(R"({"op":"hwSend","id":5})");
		dumped = false;
		for(size_t i = sent; i < wire.size(); ++i)
			dumped = dumped || (wire[i].size() > 6 && wire[i][6] == ed::g_mmPatternDump);
		check(dumped, "hwSend sends it");
		for(int i = 0; i < 200; ++i)
		{
			now += 100;
			d.onDeviceSysex(status(0x04, 1));
			d.tick();
		}
		check(last("error") != nullptr, "a push the machine never reads back is reported");
	}
}

// Release review A1, A2, A3: a SYSEX RECV screen that never comes fails the push and leaves the panel alone; a
// load with no reply is retried, then reported, and asked again at the next status; over HW MIDI a kit dump
// replaced while it waits keeps one LOAD KIT.
void stuckDelivery()
{
	std::puts("a SYSEX RECV that never comes, loads with no reply, one LOAD KIT (A1, A2, A3)");
	double now = 0;
	std::vector<Value> page;
	std::vector<Bytes> wire;
	size_t keys = 0;
	mmDesk::Desk::Port port;
	port.device.sendSysex = [&](const Bytes& _b) { wire.push_back(_b); };
	port.device.sendParam = [](uint8_t, uint8_t, uint8_t, uint8_t) {};
	port.device.sendNrpn = [](uint8_t, uint8_t, uint8_t) {};
	port.device.pressKeys = [&](const std::vector<mmDesk::Key>& _k) { keys += _k.size(); return true; };	// the screen never changes
	port.device.nowMs = [&] { return now; };
	port.toPage = [&](const Value& _v) { page.push_back(_v); g_published.push_back(_v); };
	const auto status = [](const uint8_t _p, const uint8_t _v) { return Bytes{0xf0, 0, 0x20, 0x3c, 3, 0, 0x72, _p, _v, 0xf7}; };
	const auto errors = [&](const std::string& _part)
	{
		size_t n = 0;
		for(const auto& v : page)
			n += v.find("type")->asString() == "error" && v.find("message")->asString().find(_part) != std::string::npos;
		return n;
	};
	const auto pending = [&](const char* _kind, const int _slot)
	{
		for(auto it = page.rbegin(); it != page.rend(); ++it)
			if(it->find("type")->asString() == "doc" && it->find("kind")->asString() == _kind && it->find("slot")->asNumber() == _slot)
				return it->find("pending")->asBool();
		return false;
	};
	const auto lastMachine = [&]() -> const Value*
	{
		for(auto it = page.rbegin(); it != page.rend(); ++it)
			if(it->find("type")->asString() == "machine")
				return it->find("doc");
		return nullptr;
	};
	const auto requested = [](const Bytes& _m, const uint8_t _cmd, const uint8_t _slot) { return _m.size() > 7 && _m[6] == _cmd && _m[7] == _slot; };
	{
		// A1: the emulator's panel never reaches SYSEX RECV.
		mmDesk::Desk d(port);
		const auto msg = [&](const std::string& _json) { d.onPageMessage(*ed::json::parse(_json)); };
		msg(R"({"op":"ready"})");
		d.setProbe(mmDesk::Desk::Probe::Running);
		d.onTelemetry(screen(mmDesk::Screen::Main));
		d.onDeviceSysex(status(0x04, 1));
		d.onDeviceSysex(status(0x02, 2));
		d.onDeviceSysex(ed::encodeMmPattern(emptyPattern(1)));
		const auto run = [&](const double _ms)
		{
			for(double t = 0; t < _ms; t += 100)
			{
				now += 100;
				d.onTelemetry(screen(mmDesk::Screen::Main));
				d.tick();
			}
		};
		auto p = emptyPattern(1);
		p.amp[0] = 1;
		msg(R"({"op":"set","id":4,"kind":"pattern","doc":)" + ed::json::write(ed::mmPatternToJson(p)) + "}");
		run(1000);
		check(keys > 0 && pending("pattern", 1), "the push waits for SYSEX RECV; the panel is driven there");
		const auto wireBefore = wire.size();
		run(60000);
		check(errors("SYSEX RECV") == 1, "a SYSEX RECV that never comes fails the push, with the reason");
		check(!pending("pattern", 1), "the edit is no longer pending");
		bool reread = false;
		for(size_t i = wireBefore; i < wire.size(); ++i)
			reread = reread || requested(wire[i], 0x68, 1);
		check(reread, "the pattern is read again");
		const auto keysThen = keys;
		run(30000);
		check(keys == keysThen, "the panel is left alone (no more EXIT and macro)");
		check(d.recvState() == "idle" || d.recvState() == "failed", "the session does not hold the panel (PLAY, STOP, RECORD, chains)");
		check(d.pattern(1).has_value(), "the pattern keeps what the machine holds");
	}
	page.clear();
	wire.clear();
	{
		// A2: the current pattern's request is never answered, then the machine answers again.
		mmDesk::Desk d(port);
		const auto msg = [&](const std::string& _json) { d.onPageMessage(*ed::json::parse(_json)); };
		msg(R"({"op":"ready"})");
		d.setProbe(mmDesk::Desk::Probe::Running);
		bool answer = false;
		size_t seen = 0;
		int asked = 0;
		const auto run = [&](const double _ms)
		{
			for(double t = 0; t < _ms; t += 100)
			{
				now += 100;
				d.onTelemetry(screen(mmDesk::Screen::Main));
				d.onDeviceSysex(status(0x04, 1));
				d.onDeviceSysex(status(0x02, 2));
				d.tick();
				for(; seen < wire.size(); ++seen)
				{
					if(!requested(wire[seen], 0x68, 1))
						continue;
					++asked;
					if(answer)
						d.onDeviceSysex(ed::encodeMmPattern(emptyPattern(1)));
				}
			}
		};
		double waited = 0;
		for(; waited < 60000 && !errors("did not answer the request for pattern 2"); waited += 100)
			run(100);
		check(asked > 1 && asked <= 9 && waited < 15000, "a request with no reply is resent a bounded number of times");
		check(errors("did not answer the request for pattern 2") == 1, "then the current pattern is reported");
		const auto* m = lastMachine();
		const auto* l = m ? m->find("loading") : nullptr;
		check(l && l->find("failed") && l->find("failed")->asNumber() >= 1 && l->find("done")->asNumber() >= l->find("failed")->asNumber(),
			"loading counts it as failed and done, so the progress can end");
		check(errors("pattern 2: it cannot be edited until it is read") == 1, "the error says the pattern cannot be edited until it is read");
		const int before = asked;
		run(120000);
		check(asked > before && asked - before <= 50, "asked again at status replies, with a backoff (at most one round a minute in the end)");
		answer = true;
		run(70000);
		check(d.pattern(1).has_value(), "the next status asks again; once the machine answers it is read");
		check(errors("did not answer the request for pattern 2") == 1, "reported once, not every round");
	}
	page.clear();
	wire.clear();
	{
		// A slot given up in the background (no error then) is reported when the machine plays it and its read
		// is given up again.
		FakeMachine m;
		m.pattern = 1;
		m.kit = 2;
		for(uint8_t s = 0; s < 128; ++s)
		{
			if(s != 5)
				m.slots[{0x67, s}] = ed::encodeMmPattern(emptyPattern(s));
			ed::MmKit k;
			k.position = s;
			k.machines.fill(1);
			k.trigPos.fill(0xff);
			m.slots[{0x52, s}] = ed::encodeMmKit(k);
		}
		for(uint8_t s = 0; s < 24; ++s)
		{
			ed::MmSong so;
			so.position = s;
			so.rows[0].bytes[0] = 0xff;
			so.rows[0].bytes[ed::mmSongRow::g_tempo] = so.rows[0].bytes[ed::mmSongRow::g_tempo + 1] = 0xff;
			m.slots[{0x69, s}] = ed::encodeMmSong(so);
		}
		for(uint8_t s = 0; s < 8; ++s)
		{
			ed::MmGlobal g;
			g.position = s;
			m.slots[{0x50, s}] = ed::encodeMmGlobal(g);
		}
		auto fake = port;
		fake.device.sendSysex = [&](const Bytes& _b) { m.take(_b); };
		mmDesk::Desk d(fake);
		const auto msg = [&](const std::string& _json) { d.onPageMessage(*ed::json::parse(_json)); };
		msg(R"({"op":"ready"})");
		d.setProbe(mmDesk::Desk::Probe::Running);
		const auto run = [&](const double _ms)
		{
			for(double t = 0; t < _ms; t += 100)
			{
				now += 100;
				d.onTelemetry(screen(mmDesk::Screen::Main));
				d.tick();
				auto replies = std::move(m.replies);
				m.replies.clear();
				for(const auto& r : replies)
					d.onDeviceSysex(r);
			}
		};
		const auto failed = [&]
		{
			const auto* doc = lastMachine();
			const auto* l = doc ? doc->find("loading") : nullptr;
			const auto* f = l ? l->find("failed") : nullptr;
			return f ? static_cast<int>(f->asNumber()) : 0;
		};
		for(double t = 0; t < 300000 && failed() == 0; t += 1000)
			run(1000);
		check(failed() == 1 && errors("pattern 6") == 0, "a slot given up in the background: counted as failed, no error");
		m.pattern = 5;
		run(20000);
		check(errors("did not answer the request for pattern 6") == 1, "once it plays and its read is given up again: reported");
	}
	page.clear();
	wire.clear();
	{
		// A3: over HW MIDI a kit dump waiting for SYSEX RECV is replaced in place; its LOAD KIT is not repeated.
		mmDesk::Desk d(port, mmDesk::wireProfile());
		const auto msg = [&](const std::string& _json) { d.onPageMessage(*ed::json::parse(_json)); };
		msg(R"({"op":"ready"})");
		d.onDeviceSysex(status(0x04, 1));
		d.onDeviceSysex(status(0x02, 2));
		ed::MmKit k;
		k.position = 2;
		k.machines.fill(1);
		k.trigPos.fill(0xff);
		d.onDeviceSysex(ed::encodeMmKit(k));
		for(int i = 0; i < 5; ++i)
		{
			now += 100;
			d.onDeviceSysex(status(0x04, 1));
			d.tick();
		}
		for(uint8_t v = 0; v < 4; ++v)
		{
			auto e = k;
			e.trigPos[0] = v;	// no live path: a dump to the slot, then LOAD KIT
			msg(R"({"op":"set","id":)" + std::to_string(10 + v) + R"(,"kind":"workingKit","doc":)" + ed::json::write(ed::mmKitToJson(e)) + "}");
			now += 100;
			d.onDeviceSysex(status(0x04, 1));
			d.tick();
		}
		const auto* m = lastMachine();
		const auto* recv = m ? m->find("recv") : nullptr;
		check(recv && recv->find("waiting")->asNumber() == 2, "four edits with no live path wait as one kit dump and one LOAD KIT (SEND 2)");
	}
}

// MM-P8: pattern chaining as on the machine (hold BANK, press the TRIG keys): the keys a chain is, the
// latest wins while keys are on their way, CLEAR is a pick of the pattern that plays, a pick asks
// while a chain plays and ends it with its own keys, and HW MIDI refuses with the reason.
void chains()
{
	std::puts("pattern chaining");
	double now = 0;
	std::vector<Value> page;
	std::vector<Bytes> wire;
	std::vector<std::pair<uint8_t, std::vector<uint8_t>>> bankTrigs;
	std::vector<mmDesk::Key> keys;
	mmDesk::Desk::Port port;
	port.device.sendSysex = [&](const Bytes& _b) { wire.push_back(_b); };
	port.device.sendParam = [](uint8_t, uint8_t, uint8_t, uint8_t) {};
	port.device.sendNrpn = [](uint8_t, uint8_t, uint8_t) {};
	port.device.pressKeys = [&](const std::vector<mmDesk::Key>& _k) { keys.insert(keys.end(), _k.begin(), _k.end()); return true; };
	port.device.pressBankTrigs = [&](const uint8_t _b, const std::vector<uint8_t>& _t) { bankTrigs.emplace_back(_b, _t); return true; };
	port.device.nowMs = [&] { return now; };
	port.toPage = [&](const Value& _v) { page.push_back(_v); g_published.push_back(_v); };
	const auto last = [&](const char* _type) -> const Value*
	{
		for(auto it = page.rbegin(); it != page.rend(); ++it)
			if(it->find("type")->asString() == _type)
				return &*it;
		return nullptr;
	};
	const auto status = [](const uint8_t _p, const uint8_t _v) { return Bytes{0xf0, 0, 0x20, 0x3c, 3, 0, 0x72, _p, _v, 0xf7}; };
	mmDesk::Desk d(port);
	const auto msg = [&](const std::string& _json) { d.onPageMessage(*ed::json::parse(_json)); };
	auto tel = screen(mmDesk::Screen::Main);
	tel.bankGroup = 0;
	tel.chainKnown = true;
	const auto run = [&](const double _ms)
	{
		for(double e = 0; e < _ms; e += 10)
		{
			now += 10;
			d.onTelemetry(tel);
			d.tick();
		}
	};
	msg(R"({"op":"ready"})");
	d.setProbe(mmDesk::Desk::Probe::Running);
	d.onTelemetry(tel);
	d.onDeviceSysex(status(0x04, 4));	// A05
	d.onDeviceSysex(status(0x02, 2));
	d.onDeviceSysex(status(0x10, 0));	// pattern mode
	run(20);
	const auto* m = last("machine");
	const auto* can = m ? m->find("doc")->find("capabilities")->find("can") : nullptr;
	check(can && can->find("chains")->asBool(), "the emulator can chain (capabilities.chains)");
	const auto* desk = m ? m->find("doc")->find("desk") : nullptr;
	check(desk && desk->find("chain")->isObject() && desk->find("bankGroup")->asNumber() == 0, "the machine document has the chain and BANK GROUP (desk)");

	msg(R"({"op":"chain","id":1,"patterns":[2,4]})");
	check(bankTrigs.size() == 1 && bankTrigs[0].first == 0 && bankTrigs[0].second == std::vector<uint8_t>{2, 4} && keys.empty(),
		"a chain in A-D: BANK A held, TRIG 3 and 5 (no BANK GROUP)");
	msg(R"({"op":"chain","id":2,"patterns":[2,4,1]})");
	msg(R"({"op":"chain","id":3,"patterns":[2,4,1,7]})");
	check(bankTrigs.size() == 1 && last("result")->find("note")->asString().find("Chain next") == 0, "re-sent while its keys are on their way: it waits");
	run(300);
	check(bankTrigs.size() == 2 && bankTrigs[1].second == std::vector<uint8_t>{2, 4, 1, 7}, "then only the latest goes out (latest wins)");
	tel.chain = {true, 0, {2, 4, 1, 7}};
	run(20);
	desk = last("machine")->find("doc")->find("desk");
	check(desk->find("chain")->find("active")->asBool() && desk->find("chain")->find("patterns")->asArray().size() == 4, "the machine's chain shows (desk.chain)");

	// a SAVE KIT just before: the keys could pass it, and the chain's first kit would be saved over the changed one
	msg(R"({"op":"saveKit","id":31})");
	msg(R"({"op":"chain","id":32,"patterns":[2,4]})");
	check(bankTrigs.size() == 2 && last("result")->find("note")->asString().find("Chain next") == 0, "a chain right after SAVE KIT waits for the save");
	run(1200);
	check(bankTrigs.size() == 3 && bankTrigs.back().second == std::vector<uint8_t>{2, 4}, "then it goes out");
	bankTrigs.pop_back();

	// E-H: BANK GROUP first; then the group is E-H
	msg(R"({"op":"chain","id":4,"patterns":[66,64]})");
	run(300);
	check(keys.size() == 1 && keys[0] == mmDesk::Key::BankGroup && bankTrigs.size() == 3 && bankTrigs[2].first == 0
		&& bankTrigs[2].second == std::vector<uint8_t>{2, 0}, "a chain in E-H: BANK GROUP, then BANK A/E held, TRIG 3 and 1");
	tel.bankGroup = 1;
	run(20);

	// refusals: the machine's rules
	msg(R"({"op":"chain","id":5,"patterns":[3]})");
	check(!last("result")->find("ok")->asBool(), "one pattern is not a chain");
	msg(R"({"op":"chain","id":6,"patterns":[3,20]})");
	check(!last("result")->find("ok")->asBool(), "two banks are refused");
	msg(R"({"op":"chain","id":7,"patterns":[3,5,3]})");
	check(!last("result")->find("ok")->asBool(), "a pattern twice is refused");

	// a pick while chained: asks, then ends the chain with its own keys (BANK + its TRIG) and LOAD PATTERN
	tel.chain = {true, 1, {66, 64}};
	run(20);
	page.clear();
	msg(R"({"op":"select","id":8,"p":67})");
	check(last("ask") && last("ask")->find("ask")->asString() == "breakChain", "a pick while a chain plays asks first (breakChain)");
	const auto picks = bankTrigs.size();
	wire.clear();
	msg(R"({"op":"select","id":9,"p":67,"force":true})");
	bool load = false;
	for(const auto& b : wire)
		load = load || (b.size() > 7 && b[6] == 0x57 && b[7] == 67);
	check(bankTrigs.size() == picks + 1 && bankTrigs.back().first == 0 && bankTrigs.back().second == std::vector<uint8_t>{3} && load,
		"confirmed: BANK + TRIG 4 ends the chain (a SysEx LOAD PATTERN alone would not), and LOAD PATTERN E04");
	tel.chain.active = false;
	run(300);

	// CLEAR: a pick of the pattern that plays
	tel.chain = {true, 0, {66, 64}};
	d.onDeviceSysex(status(0x04, 66));
	run(20);
	msg(R"({"op":"chainClear","id":10})");
	check(bankTrigs.back().second == std::vector<uint8_t>{2} && last("result")->find("note")->asString().find("E03 plays on") != std::string::npos,
		"CLEAR: BANK + the TRIG key of the pattern that plays (E03 plays on)");
	// CLEAR right after a chain: after its keys
	msg(R"({"op":"chain","id":11,"patterns":[68,69]})");
	const auto before = bankTrigs.size();
	msg(R"({"op":"chainClear","id":12})");
	check(bankTrigs.size() == before, "CLEAR while the chain's keys are on their way waits");
	run(300);
	check(bankTrigs.size() == before + 1 && bankTrigs.back().second == std::vector<uint8_t>{2}, "then picks the pattern that plays");

	// song mode: a chain switches to pattern mode first (the machine plays no chain in song mode)
	d.onDeviceSysex(status(0x10, 1));
	run(20);
	wire.clear();
	msg(R"({"op":"chain","id":13,"patterns":[64,65]})");
	bool patternMode = false;
	for(const auto& b : wire)
		patternMode = patternMode || (b.size() > 8 && b[6] == 0x71 && b[7] == 0x10 && b[8] == 0);
	check(patternMode, "from song mode: SET STATUS pattern mode first");
	run(300);

	// a new chain drops a queued pick
	d.onDeviceSysex(status(0x10, 0));
	tel.chain.active = false;
	run(20);
	tel.running = true;
	run(20);
	msg(R"({"op":"select","id":14,"p":70})");
	check(last("machine")->find("doc")->find("pattern")->find("queued")->asNumber() == 70, "a pick while playing is queued");
	tel.chain = {true, 0, {71, 72}};
	run(20);
	check(last("machine")->find("doc")->find("pattern")->find("queued")->isNull(), "a chain the machine now holds drops the queued pick");
	tel.running = false;
	run(20);

	// HW MIDI: no keys reach the machine
	{
		mmDesk::Desk w(port, mmDesk::wireProfile());
		page.clear();
		w.onPageMessage(*ed::json::parse(R"({"op":"ready"})"));
		w.onDeviceSysex(status(0x04, 1));
		w.onPageMessage(*ed::json::parse(R"({"op":"chain","id":1,"patterns":[1,2]})"));
		const auto* r = last("result");
		check(r && !r->find("ok")->asBool() && r->find("errors")->asArray()[0].asString().find("Appendix C") != std::string::npos,
			"over HW MIDI a chain is refused with the reason");
		const auto* mw = last("machine");
		check(mw && !mw->find("doc")->find("capabilities")->find("can")->find("chains")->asBool() && mw->find("doc")->find("desk")->find("chain")->isNull(),
			"and capabilities.chains is false, desk.chain null");
	}
}

// The executable spec (deskCore::contract, shared with the Machinedrum's): every published message
// against the contract, the contract's machine document against what was published, $defs/command
// generated from the tables (mmDeskTest --write-schema), the adapter's functions against the table.
// Wave 2: pause, resume, play from a song row, panic, the tempo nudge (doc/modern-ux/PROBES-manual-gaps.md P1, P5 MM).
void transport()
{
	std::puts("the transport: pause, play from a row, panic, nudge");
	{
		ed::MmSong s;
		const auto set = [&](const size_t _i, const uint8_t _p, const uint8_t _len, const uint8_t _reps)
		{
			auto& b = s.rows[_i].bytes;
			b.fill(0);
			b[ed::mmSongRow::g_pattern] = _p;
			b[ed::mmSongRow::g_length] = _len;
			b[ed::mmSongRow::g_repeats] = _reps;
		};
		set(0, 0, 8, 0);
		set(1, 1, 4, 1);
		set(2, 2, 16, 0);
		set(3, ed::MmSong::g_loop, 0, 1);
		s.rows[3].bytes[ed::mmSongRow::g_target] = 1;
		set(4, 3, 16, 0);
		set(5, ed::MmSong::g_end, 0, 0);
		check(mmDesk::songPositionOf(s, 0).sixteenths == 0 && mmDesk::songPositionOf(s, 1).sixteenths == 8, "song position: rows 1 and 2");
		check(mmDesk::songPositionOf(s, 2).sixteenths == 16, "row 3: 8 + 4 played twice");
		check(!mmDesk::songPositionOf(s, 3).refused.empty() && mmDesk::songPositionOf(s, 4).refused.find("LOOP") != std::string::npos,
			"a LOOP row and a row after it: refused");
		check(!mmDesk::songPositionOf(s, 5).refused.empty(), "END: refused");
	}

	const auto build = [](FakeMachine& _m)
	{
		for(uint8_t s = 0; s < 128; ++s)
		{
			_m.slots[{0x67, s}] = ed::encodeMmPattern(emptyPattern(s));
			ed::MmKit k;
			k.position = s;
			k.machines.fill(1);
			k.trigPos.fill(0xff);
			_m.slots[{0x52, s}] = ed::encodeMmKit(k);
		}
		for(uint8_t s = 0; s < 24; ++s)
		{
			ed::MmSong so;
			so.position = s;
			for(size_t r = 0; r < so.rows.size(); ++r)
			{
				auto& b = so.rows[r].bytes;
				b[ed::mmSongRow::g_pattern] = r < 3 ? static_cast<uint8_t>(r) : ed::MmSong::g_end;
				b[ed::mmSongRow::g_length] = r == 1 ? 4 : 8;
				b[ed::mmSongRow::g_repeats] = r == 1 ? 1 : 0;
				b[ed::mmSongRow::g_tempo] = b[ed::mmSongRow::g_tempo + 1] = 0xff;
			}
			_m.slots[{0x69, s}] = ed::encodeMmSong(so);
		}
		for(uint8_t s = 0; s < 8; ++s)
		{
			ed::MmGlobal g = ed::mmFactoryGlobal(s);
			g.transportIn = 0;
			_m.slots[{0x50, s}] = ed::encodeMmGlobal(g);
		}
	};
	FakeMachine m;
	build(m);
	double now = 0;
	std::vector<Value> page;
	std::vector<Bytes> midi, sysex;
	std::vector<mmDesk::Key> keys;
	bool panelBusy = false;
	mmDesk::Desk::Port port;
	port.device.sendSysex = [&](const Bytes& _b) { sysex.push_back(_b); m.take(_b); };
	port.device.sendParam = [](uint8_t, uint8_t, uint8_t, uint8_t) {};
	port.device.sendNrpn = [](uint8_t, uint8_t, uint8_t) {};
	port.device.sendMidi = [&](const Bytes& _b) { midi.push_back(_b); };
	port.device.pressKeys = [&](const std::vector<mmDesk::Key>& _k)
	{
		if(panelBusy)
			return false;
		if(mmDesk::RecvSession::isEnterMacro(_k))
			m.screenWord = mmDesk::Screen::GlobalEdit;
		else if(_k == mmDesk::RecvSession::exitKeys())
			m.screenWord = mmDesk::Screen::Main;
		else
			keys.insert(keys.end(), _k.begin(), _k.end());
		return true;
	};
	port.toPage = [&](const Value& _v) { page.push_back(_v); g_published.push_back(_v); };
	port.device.nowMs = [&] { return now; };
	const auto last = [&](const char* _type) -> const Value*
	{
		for(auto it = page.rbegin(); it != page.rend(); ++it)
			if(it->find("type")->asString() == _type)
				return &*it;
		return nullptr;
	};
	const auto ok = [&] { const auto* r = last("result"); return r && r->find("ok")->asBool(); };
	const auto error = [&] { const auto* r = last("result"); const auto* e = r ? r->find("errors") : nullptr;
		return e && e->isArray() && !e->asArray().empty() ? e->asArray()[0].asString() : std::string(); };
	bool running = false;
	const auto runDesk = [&](mmDesk::Desk& _d, const double _ms, const bool _wire)
	{
		for(double t = 0; t < _ms; t += 10)
		{
			now += 10;
			if(!_wire)
			{
				mmDesk::Telemetry tel = screen(m.screenWord);
				tel.recvCount = m.recvTaken;
				tel.running = running;
				tel.step = running ? static_cast<int>(now / 125) % 16 : 0;
				tel.tempo = 120 * 24;
				_d.onTelemetry(tel);
			}
			_d.tick();
			auto replies = std::move(m.replies);
			m.replies.clear();
			for(const auto& r : replies)
				_d.onDeviceSysex(r);
		}
	};

	{
		mmDesk::Desk d(port);
		const auto msg = [&](const std::string& _json) { d.onPageMessage(*ed::json::parse(_json)); };
		msg(R"({"op":"ready"})");
		d.setProbe(mmDesk::Desk::Probe::Running);
		runDesk(d, 4000, false);
		check(d.documents().songs.count(0) && !d.documents().globals.empty(), "the emulator: the song and the globals read");
		const auto* can = last("machine")->find("doc")->find("capabilities")->find("can");
		check(can->find("panic")->asBool() && can->find("playFrom")->asBool(), "the emulator can panic and play from a row");
		running = true;
		runDesk(d, 300, false);
		keys.clear();
		msg(R"({"op":"pause","id":1})");
		check(ok() && keys == std::vector<mmDesk::Key>{mmDesk::Key::Play}, "pause while playing: the panel's PLAY, no question (the machine's own pause)");
		running = false;
		runDesk(d, 300, false);
		msg(R"({"op":"resume","id":2})");
		check(ok() && keys.size() == 2 && keys.back() == mmDesk::Key::Play, "resume: PLAY again");
		keys.clear();
		midi.clear();
		msg(R"({"op":"panic","id":3})");
		bool cc123 = midi.size() == 6;
		for(size_t c = 0; c < midi.size(); ++c)
			cc123 = cc123 && midi[c] == Bytes{static_cast<uint8_t>(0xb0 | c), 123, 0};
		check(ok() && cc123 && keys == std::vector<mmDesk::Key>{mmDesk::Key::Stop, mmDesk::Key::Stop},
			"panic: All Notes Off on the six track channels, then STOP twice");

		// B-135 (the 0.6 e2e run, mm-top-pause, mm-top-panic): while the panel takes an edit, pause, resume and the panic's
		// STOP wait for it as PLAY does (they were refused, or the STOPs lost)
		running = true;
		runDesk(d, 300, false);
		for(const auto& [op, want] : std::vector<std::pair<std::string, std::vector<mmDesk::Key>>>{
			{"pause", {mmDesk::Key::Play}}, {"resume", {mmDesk::Key::Play}}, {"panic", {mmDesk::Key::Stop, mmDesk::Key::Stop}}})
		{
			keys.clear();
			panelBusy = true;
			msg(R"({"op":")" + op + R"(","id":90})");
			check(ok() && keys.empty(), (op + " while the panel is busy: accepted, no keys yet").c_str());
			runDesk(d, 100, false);
			check(keys.empty(), (op + ": still waiting while the panel is busy").c_str());
			panelBusy = false;
			runDesk(d, 50, false);
			check(keys == want, (op + ": the panel free, its keys go").c_str());
			running = op == "pause" ? false : op == "resume";
			runDesk(d, 300, false);
		}
		running = false;
		runDesk(d, 300, false);

		// play from row 3: TRANSPORT IN is IGNORE, so it asks; confirmed, ACCEPT goes out as the active global
		page.clear();
		msg(R"({"op":"playFrom","i":2,"id":4})");
		check(last("ask") && last("ask")->find("ask")->asString() == "transportIgnore", "play from a row with TRANSPORT IGNORE: asks to set ACCEPT");
		msg(R"({"op":"playFrom","i":2,"id":5,"force":true})");
		check(ok(), "confirmed: accepted");
		runDesk(d, 6000, false);
		const auto g = ed::decodeMmGlobal(m.slots[{0x50, m.global}]);
		check(g && g->transportIn == 1, "the active global now says TRANSPORT ACCEPT");
		running = true;
		runDesk(d, 200, false);
		midi.clear();
		page.clear();
		msg(R"({"op":"playFrom","i":2,"id":6})");
		check(ok() && !last("ask") && midi == std::vector<Bytes>{{0xfc}}, "again with ACCEPT, while playing: MIDI Stop first");
		running = false;
		runDesk(d, 1000, false);	// stopped once the step stood still for three steps (watchStep)
		check(midi.size() == 3 && midi[1] == Bytes{0xf2, 16, 0} && midi[2] == Bytes{0xfb},
			"stopped, SONG mode asked for and answered: the song position of row 3 (16 steps) and Continue");
		check(std::any_of(sysex.begin(), sysex.end(), [](const Bytes& _b) { return _b == ed::mmSetStatus(ed::MmStatus::SongMode, 1); }),
			"SONG mode was set first");

		// the nudge: 10 % off while held, back at the release
		sysex.clear();
		msg(R"({"op":"nudge","pct":-10,"id":7})");
		runDesk(d, 100, false);
		msg(R"({"op":"nudge","pct":0,"id":8})");
		runDesk(d, 100, false);
		const auto slower = ed::mmSetTempo(108), back = ed::mmSetTempo(120);
		check(std::any_of(sysex.begin(), sysex.end(), [&](const Bytes& _b) { return _b == slower; }) && sysex.back() == back,
			"nudge -10 %: 108 BPM while held, 120 at the release");
	}

	{
		// A wire: pause is MIDI Stop, which asks for ACCEPT first
		FakeMachine w;
		build(w);
		m = w;
		mmDesk::Desk d(port, mmDesk::wireProfile());
		const auto msg = [&](const std::string& _json) { d.onPageMessage(*ed::json::parse(_json)); };
		msg(R"({"op":"ready"})");
		runDesk(d, 6000, true);
		page.clear();
		midi.clear();
		keys.clear();
		msg(R"({"op":"pause","id":10})");
		check(last("ask") && last("ask")->find("ask")->asString() == "transportIgnore" && midi.empty(), "HW, TRANSPORT IGNORE: pause asks first");
		auto g = *ed::decodeMmGlobal(m.slots[{0x50, m.global}]);
		g.transportIn = 1;
		d.onDeviceSysex(ed::encodeMmGlobal(g));
		runDesk(d, 100, true);
		msg(R"({"op":"pause","id":11})");
		msg(R"({"op":"resume","id":12})");
		check(ok() && keys.empty() && midi == std::vector<Bytes>{{0xfc}, {0xfb}}, "HW, ACCEPT: pause is MIDI Stop, resume MIDI Continue");
		midi.clear();
		msg(R"({"op":"panic","id":13})");
		check(ok() && midi.size() == 7 && midi.back() == Bytes{0xfc}, "HW panic: All Notes Off on each track channel, then MIDI Stop");
	}
	(void)error;
}

void checkContract(const bool _write)
{
	namespace contract = deskCore::contract;
	std::ifstream in(MMDESK_SCHEMA);
	const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
	auto root = ed::json::parse(text);
	check(root.has_value(), "the contract schema loads");
	if(!root)
		return;
	const auto generated = deskHost::contractCommands(mmDesk::commandTable().schema());
	std::vector<std::string> kinds;
	for(const auto* n : deskCore::kindNames<mmDesk::MmModel>())
		kinds.push_back(n);
	// The catalogue the page gets (MmModel::catalogue), kept as a file too: the page's own tests
	// check the mockup's tables against it (mmConvertTest.js).
	const auto catalogue = ed::json::write(mmDesk::MmModel::catalogue(), 2) + "\n";
	if(_write)
	{
		std::ofstream out(MMDESK_SCHEMA);
		auto written = contract::withAsks(contract::withDocKinds(contract::withGenerated(*root, generated), kinds), mmDesk::MmModel::asks());
		written = contract::withContractVersion(contract::withOpenDocuments(std::move(written)), mmDesk::MmModel::contractVersion);
		out << ed::json::write(written, 2) << "\n";
		std::ofstream cat(MMDESK_CATALOGUE);
		cat << catalogue;
		return;
	}
	{
		std::ifstream cin(MMDESK_CATALOGUE);
		const std::string committed{std::istreambuf_iterator<char>(cin), std::istreambuf_iterator<char>()};
		check(committed == catalogue, "doc/modern-ux/mm-catalogue.json is the catalogue the plug-in sends (--write-schema)");
	}
	check(contract::sameCommands(*root, generated), "the schema's $defs/command is generated from the command tables (--write-schema)");
	check(contract::sameLifecycle(*root), "the schema's lifecycle enum is the lifecycle rows (--write-schema)");
	check(contract::sameAsks(*root, mmDesk::MmModel::asks()), "the schema's ask enum is the model's questions (--write-schema)");
	check(contract::sameContractVersion(*root, mmDesk::MmModel::contractVersion), "the machine document's contract is the model's contractVersion (--write-schema)");
	for(const auto& closed : contract::closedDocuments(*root))
		check(false, ("what the plug-in writes is open for readers, " + closed + " is closed (--write-schema)").c_str());
	for(const auto& gap : contract::docKindGaps(*root, kinds))
		check(false, gap.c_str());
	// The plug-in's host sends these; this test has no host.
	const auto r = contract::checkMessages(*root, g_published, {"learn", "audio", "audioLevel", "openAudio", "files", "fileMenu",
		"romInstall", "romInfo", "notice", "syxPreview", "syxProgress", "syxExport", "syxExportInfo", "syxReset", "host", "link", "audioRun", "cpuLoad", "outputLevel", "machineMemory", "midiIn", "midiHeld", "midiStats", "mixLevels", "editorMenu",
		"zoom", "drop", "dragFiles", "waveList", "waveFile", "hostDump", "sounds"});
	for(const auto& p : r.off)
		std::printf("    %s\n", p.c_str());
	for(const auto& u : r.unseen)
		std::printf("    declared, never published: %s\n", u.c_str());
	std::printf("  %zu published messages of %zu types, %zu off the contract\n", r.messages, r.types, r.offCount);
	check(r.offCount == 0 && r.messages > 0, "every published message is on the contract");
	check(r.unseen.empty(), "every message type and machine member the contract declares is published");
	auto gaps = contract::handlerGaps(mmDesk::commandTable(), deskCore::Owner::Machine, mmDesk::MmMachine::commandsHandled());
	for(const auto& g : contract::handlerGaps(mmDesk::commandTable(), deskCore::Owner::Setup, mmDesk::Desk::setupOps()))
		gaps.push_back(g);
	for(const auto& g : contract::unknownOps(mmDesk::commandTable(), mmDesk::MmMachine::commandsAsking()))
		gaps.push_back(g);
	for(const auto& g : gaps)
		std::printf("    %s\n", g.c_str());
	check(gaps.empty(), "every machine command of the table has its adapter function, and no other; every ask is a command");
}

// DESIGN-UNIFY.md 4.2: the edit intents as data (doc/modern-ux/intent-cases.json), shared with the page's view test
// (mmViewTest.js). Each case's commands go through apply (mmDeskEdit.cpp) on the base documents, and the documents
// after are compared whole with the base plus the case's "after" values; a refused case names a part of the error.
namespace intentCases
{
	using namespace mmDesk::intentCases;

	void run(const bool _sixteen = false)
	{
		std::puts(_sixteen ? "edit intents on T7-T12 (doc/modern-ux/intent-cases.json, mm16)" : "edit intents (doc/modern-ux/intent-cases.json)");
		std::string problem;
		const auto cases = load(MMDESK_INTENT_CASES, problem, _sixteen);
		check(cases.has_value(), problem.empty() ? "the intent cases load" : problem.c_str());
		if(!cases)
			return;
		std::vector<std::string> errors;
		const auto docs = documents(cases->base, errors);
		check(docs.has_value(), errors.empty() ? "the base documents read" : ("the base documents read: " + errors.front()).c_str());
		if(!docs)
			return;
		size_t ran = 0;
		for(const auto& c : cases->cases)
		{
			const auto name = c.find("name")->asString();
			auto d = *docs;
			mmDesk::Clipboard clip;
			std::vector<std::string> refusedWith;
			std::string note;	// the last command's result note
			for(const auto& cmd : commandsOf(c))
			{
				const auto r = mmDesk::apply(d, cmd, clip, cases->context);
				note = r.note;
				if(r.clipboard)
					clip = *r.clipboard;
				if(!r.errors.empty())
				{
					refusedWith = r.errors;
					break;
				}
				for(const auto& ch : r.changes)
					d.set(ch.after);
			}
			++ran;
			if(const auto* want = c.find("refused"))
			{
				bool named = false;
				for(const auto& e : refusedWith)
					named = named || e.find(want->asString()) != std::string::npos;
				check(named, ("refused: " + name + (refusedWith.empty() ? " (taken)" : " (" + refusedWith.front() + ")")).c_str());
				continue;
			}
			if(!refusedWith.empty())
			{
				check(false, (name + ": refused, " + refusedWith.front()).c_str());
				continue;
			}
			// note: a part of what the result says (what a paste left out)
			if(const auto* wantNote = c.find("note"))
				check(note.find(wantNote->asString()) != std::string::npos, (name + ": the note says \"" + wantNote->asString() + "\" (" + note + ")").c_str());
			const auto want = expected(*cases, c, problem);
			if(!want)
			{
				check(false, (name + ": " + problem).c_str());
				continue;
			}
			const auto diff = differences(written(d), written(*want));
			check(diff.empty(), (name + diff).c_str());
		}
		check(ran >= 50, "every case ran");
		// the edits the table declares are the ones apply has
		for(const auto& gap : deskCore::contract::editGaps(mmDesk::commandTable(), mmDesk::editOps()))
			check(false, gap.c_str());
	}
}

// DESIGN-UNIFY.md 4.4: the mutes, the MIDI mutes, POLY and the tempo come from memory, but what the page set is
// what the machine document says from the moment the command is taken (published before its result), until
// memory shows it; memory that disagrees for longer than the profile's settleMs wins (a press on the panel).
// The clock is the session's, a fake one here.
void memoryFields()
{
	std::puts("mutes, POLY and tempo: expected until memory shows them");
	double now = 0;
	std::vector<Value> page;
	mmDesk::Desk::Port port;
	port.device.sendSysex = [](const Bytes&) {};
	port.device.sendParam = [](uint8_t, uint8_t, uint8_t, uint8_t) {};
	port.device.sendNrpn = [](uint8_t, uint8_t, uint8_t) {};
	int muteWindows = 0;
	std::vector<mmDesk::Key> lastKeys;
	bool panelFree = true;
	port.device.pressKeys = [&](const std::vector<mmDesk::Key>& _keys) { if(!panelFree) return false; muteWindows += !_keys.empty() && _keys[0] == mmDesk::Key::MuteWindow; lastKeys = _keys; return true; };
	port.device.nowMs = [&] { return now; };
	port.toPage = [&](const Value& _v) { page.push_back(_v); g_published.push_back(_v); };
	const auto status = [](const uint8_t _p, const uint8_t _v) { return Bytes{0xf0, 0, 0x20, 0x3c, 3, 0, 0x72, _p, _v, 0xf7}; };
	mmDesk::Desk d(port);
	const auto msg = [&](const std::string& _json) { d.onPageMessage(*ed::json::parse(_json)); };
	auto tel = screen(mmDesk::Screen::Main);
	tel.mutes = 0;
	tel.tempo = 120 * 24;
	const auto run = [&](const double _ms)
	{
		for(double e = 0; e < _ms; e += 10)
		{
			now += 10;
			d.onTelemetry(tel);
			d.tick();
		}
	};
	const auto machine = [&]() -> const Value*
	{
		for(auto it = page.rbegin(); it != page.rend(); ++it)
			if(it->find("type")->asString() == "machine")
				return it->find("doc");
		return nullptr;
	};
	const auto synth = [&] { return static_cast<int>(machine()->find("mutes")->find("synth")->asNumber()); };
	const auto midi = [&] { return static_cast<int>(machine()->find("mutes")->find("midi")->asNumber()); };
	const auto poly = [&] { const auto* p = machine()->find("poly"); return p->isNull() ? -1 : p->asBool() ? 1 : 0; };
	const auto tempo = [&] { return machine()->find("tempo")->asNumber(); };
	// the machine document that came before the last result (the page has it when the result comes)
	const auto beforeResult = [&]() -> const Value*
	{
		bool result = false;
		for(auto it = page.rbegin(); it != page.rend(); ++it)
		{
			const auto type = it->find("type")->asString();
			if(type == "result")
				result = true;
			else if(result && type == "machine")
				return it->find("doc");
		}
		return nullptr;
	};
	msg(R"({"op":"ready"})");
	d.setProbe(mmDesk::Desk::Probe::Running);
	d.onTelemetry(tel);
	d.onDeviceSysex(status(0x04, 1));
	d.onDeviceSysex(status(0x02, 2));
	d.onDeviceSysex(status(0x20, 0));
	run(20);
	check(synth() == 0 && midi() == 0 && poly() == 0 && tempo() == 120, "memory: no mutes, mono, 120 BPM");

	// a mute: said at once, before the result; memory catches up and settles it
	msg(R"({"op":"mute","id":1,"t":2,"on":true})");
	const auto* before = beforeResult();
	check(before && static_cast<int>(before->find("mutes")->find("synth")->asNumber()) == 4, "mute T3: the machine document says it before the result");
	run(1000);
	check(synth() == 4, "memory has not shown it yet (1 s): still expected");
	tel.mutes = 4;
	run(20);
	check(synth() == 4, "memory shows it: settled");
	tel.mutes = 0;
	run(20);
	check(synth() == 0, "settled, then a press on the panel unmutes T3: memory wins at once");

	// memory never shows it: given up after settleMs on the session's clock
	msg(R"({"op":"mute","id":2,"t":3,"on":true})");
	run(1400);
	check(synth() == 8, "mute T4, memory disagrees for 1.4 s: still expected");
	run(200);
	check(synth() == 0, "memory disagrees for longer than settleMs (1.5 s): memory wins");

	// a MIDI track's mute (the MUTE window's keys)
	msg(R"({"op":"muteMidi","id":3,"t":1,"on":true})");
	check(midi() == 2, "mute M2: said at once");
	tel.mutes = 2 << 6;
	run(20);
	tel.mutes = 0;
	run(20);
	check(midi() == 0, "settled by memory, then memory again");
	// taken back before memory shows the first: the keys go again (each press toggles), so it ends unmuted
	auto windows = muteWindows;
	msg(R"({"op":"muteMidi","id":30,"t":1,"on":true})");
	msg(R"({"op":"muteMidi","id":31,"t":1,"on":false})");
	check(muteWindows == windows + 2 && midi() == 0, "a MIDI mute taken back at once: the MUTE window's keys twice, unmuted");
	msg(R"({"op":"muteMidi","id":32,"t":1,"on":false})");
	check(muteWindows == windows + 2, "unmuting what is unmuted: no keys");
	run(1600);
	// MIDI Learn's mute keys (T1 MUTE is id 613): each press turns the mute round, two in one step both count
	const auto pads = [&](const std::vector<uint16_t>& _ids)
	{
		std::vector<deskCore::LearnGlobalEvent> events;
		for(const auto id : _ids)
			events.push_back({id, 0, false, 100, true});
		d.applyLearnGlobals(events);
		run(20);
	};
	pads({615, 616, 620});
	check(synth() == 12 && midi() == 2, "pads mute T3, T4 and M2 in one step");
	pads({615, 616, 620});
	check(synth() == 0 && midi() == 0, "and unmute them");
	run(1600);
	windows = muteWindows - 2;
	// B-129 (0.6 e2e, mm-perform-mutes): the panel busy (SYSEX RECV taking an edit): the MIDI mute waits, as PLAY does
	panelFree = false;
	msg(R"({"op":"muteMidi","id":33,"t":2,"on":true})");
	check(muteWindows == windows + 2, "a MIDI mute while the panel is busy: no keys yet");
	panelFree = true;
	run(20);
	check(muteWindows == windows + 3 && midi() == 4, "the panel free: the MUTE window's keys go, M3 muted");
	run(1600);

	// POLY: SET STATUS, read back by the status reply
	msg(R"({"op":"poly","id":4,"on":true})");
	check(poly() == 1, "POLY on: said at once");
	run(500);
	check(poly() == 1, "no status reply yet: still expected");
	d.onDeviceSysex(status(0x20, 1));
	run(20);
	d.onDeviceSysex(status(0x20, 0));
	run(20);
	check(poly() == 0, "settled by the status reply; then the machine's own change shows");
	msg(R"({"op":"poly","id":5,"on":true})");
	run(1600);
	check(poly() == 0, "no status reply for longer than settleMs: memory wins");
	// 0.6 wave 9 (B-064): POLY plays the track in focus; t presses its TRACK key first (again while on: it moves there)
	lastKeys.clear();
	msg(R"({"op":"poly","id":7,"on":true,"t":2})");
	check(lastKeys == std::vector<mmDesk::Key>{mmDesk::Key::Track3}, "POLY with t: TRACK 3 pressed");
	const auto focus = [&] { const auto* f = machine()->find("focus"); return !f || f->isNull() ? -1 : static_cast<int>(f->asNumber()); };
	check(focus() == 2, "POLY with t: the machine document says focus T3 at once");
	d.onDeviceSysex(status(0x22, 2));
	run(20);
	check(focus() == 2, "focus: settled by the status reply");
	// the panel busy: refused, nothing pressed, the focus stays the machine's
	panelFree = false;
	lastKeys.clear();
	msg(R"({"op":"poly","id":9,"on":true,"t":4})");
	check(lastKeys.empty() && focus() == 2, "POLY with t while the panel is busy: refused, the focus stays T3");
	panelFree = true;
	// TRACK pressed on the machine: memory wins
	d.onDeviceSysex(status(0x22, 1));
	run(20);
	check(focus() == 1, "TRACK 2 on the machine: focus T2");
	lastKeys.clear();
	msg(R"({"op":"poly","id":8,"on":false,"t":2})");
	check(lastKeys.empty(), "POLY off: no TRACK key");
	d.onDeviceSysex(status(0x20, 0));
	run(20);

	// the tempo (BPM x 24 in memory)
	msg(R"({"op":"tempo","id":6,"bpm":130})");
	check(tempo() == 130, "tempo 130: said at once");
	tel.tempo = 130 * 24;
	run(20);
	tel.tempo = 125 * 24;
	run(20);
	check(tempo() == 125, "settled; then the machine's own tempo");
	msg(R"({"op":"tempo","id":7,"bpm":140})");
	run(1600);
	check(tempo() == 125, "memory disagrees for longer than settleMs: memory's tempo");
}

// The count of lock rows comes from a dump and may say anything; the rows are those of the masks.
void wrongRowCounts()
{
	std::puts("a pattern whose count of lock rows is wrong");
	auto good = emptyPattern(3);
	good.pitch[0] = good.amp[0] = 1 | 1 << 5;
	good.pitch[1] = good.amp[1] = 1;
	good.lockMasks[0][1] = 0x03;
	good.lockMasks[1][2] = 0x80;
	good.lockRowCount = 3;
	for(size_t r = 0; r < 3; ++r)
		good.lockRows[r][0] = static_cast<uint8_t>(40 + r);
	const auto edited = [&](ed::MmPattern _p, const char* _json)
	{
		mmDesk::Documents docs;
		docs.patterns[3] = std::move(_p);
		mmDesk::Clipboard clip;
		const auto r = mmDesk::apply(docs, *ed::json::parse(_json), clip, {});
		check(r.errors.empty() && r.changes.size() == 1, (r.errors.empty() ? std::string("one change") : r.errors[0]).c_str());
		return r.changes.empty() ? ed::MmPattern{} : std::get<ed::MmPattern>(r.changes[0].after);
	};
	constexpr auto more = R"({"op":"lock","p":3,"t":0,"page":1,"i":4,"s":5,"v":77})", gone = R"({"op":"lock","p":3,"t":0,"page":1,"i":0,"s":0,"v":null})";
	const auto withMore = edited(good, more), without = edited(good, gone);
	check(withMore.lockRowCount == 4 && withMore.lockRows[2][5] == 77 && withMore.lockRows[3][0] == 42, "a lock more, in its place");
	check(without.lockRowCount == 2 && without.lockRows[0][0] == 41 && without.lockRows[1][0] == 42, "and one gone");
	for(const int count : {0, 1, 62, 63, 255})
	{
		auto bad = good;
		bad.lockRowCount = static_cast<uint8_t>(count);
		check(edited(bad, more) == withMore && edited(bad, gone) == without, ("the same with a count of " + std::to_string(count)).c_str());
		const auto empty = mmDesk::emptyPattern(bad);
		check(!empty.lockRowCount && ed::mmLockParams(empty).empty() && empty == mmDesk::emptyPattern(good), "cleared, it has no locks");
	}
	// more masks than rows
	auto full = good;
	for(auto& track : full.lockMasks)
		track.fill(0xff);
	full.lockRowCount = 255;
	check(ed::mmLockParams(mmDesk::emptyPattern(full)).empty(), "cleared with every mask set: no locks left");
}

int main(const int _argc, char** _argv)
{
	if(_argc > 2 && std::string(_argv[1]) == "--factory-global")	// B-051: the factory global of a slot as the contract writes it
	{
		std::puts(ed::json::write(ed::mmGlobalToJson(ed::mmFactoryGlobal(static_cast<uint8_t>(std::atoi(_argv[2]) & 7)))).c_str());
		return 0;
	}
	if(_argc > 1 && std::string(_argv[1]) == "--write-schema")
	{
		checkContract(true);
		std::puts("mmDeskTest: wrote $defs/command");
		return 0;
	}
	recvSession();
	recvTaking();
	waveRecv();
	waveDesk();
	desk();
	playingFromSteps();
	watchSteps();
	kitAsLoaded();
	revertTrack();
	soundPut();
	wrongRowCounts();
	kitAfterPatternDump();
	kitAfterPatternDump(9);
	workingKitWaitsForStream();
	sixteenTracks();
	patternOfTelemetry();
	workingKitWaitsForParameterLayer();
	kitRenameUndoSendsStoredNameBytes();
	kitPickRules();
	transposeRules();
	transposeWhilePlaying();
	songsOfEm();
	tracksOfEm();
	songReadBackOlder();
	songEditsBackToBack();
	directPatternEdits();
	answersCutShort();
	modulators();
	asksAndErrors();
	unreadSlotsAsk();
	stuckDelivery();
	chains();
	transport();
	memoryFields();
	intentCases::run();
	intentCases::run(true);
	checkContract(false);
	std::printf("%s (%d failures)\n", g_failures ? "FAIL" : "PASS", g_failures);
	return g_failures ? 1 : 0;
}
