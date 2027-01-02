// MM-P2 smoke test: the Monomachine Editor's desk (mmDesk::Desk) against the
// real MM OS 1.32B firmware, headless. The same Desk code as the plug-in; the
// Port here drives an emulated machine. Manual: needs a user-supplied ROM.
//
//   mmDeskFirmwareTest <MM-ROM> [only]   only one part, e.g. machine (B-027: a machine change stays), pianoroll
//                                        (B-050), ampenv (B-049: the amp envelope the editor draws is the firmware's),
//                                        notelength (I-010: the piano roll's note lengths, stored and played),
//                                        kitlink (B-053: the kit a pick of an A-D or E-H pattern plays), reclock
//                                        (live recording: the step a value sent locks), transpose (B-060: a transpose
//                                        edited while playing is heard at once), trnprobe (B-060's measurements: what
//                                        applies a dumped transpose while the pattern plays), intentcases (the intent
//                                        cases of doc/modern-ux/intent-cases.json through the desk, read back from the machine),
//                                        steprec (0.6 wave 7: LIVE RECORDING's erase and STEP RECORDING), perform (0.6
//                                        wave 9, B-064: POLY, key tracking and the MULTI ENV, judged by the output), hoststop
//                                        (B-121: the host's Stop lets go of a held note), reselect (B-122: picking the
//                                        current pattern again keeps it), emptyreset (B-175: stored K01 and the working
//                                        kit after Empty Reset; B-176: native machine-init AMP defaults), newkit (B-175, B-176: the
//                                        firmware's start values of every machine against the editor's tables), ojmp (B-189:
//                                        where OJMP lives in the arpeggiator's play byte: the knob against the editor),
//                                        digipro (0.9 wave 2: the DigiPRO manager: send, read back, rename, copy, erase,
//                                        undo; the name's bytes from a rename on the panel), factoryreset (0.9.1, MM-318:
//                                        the factory data from a second machine, the Factory reset, B-175, undo)
//
// Exits 77 (skip) without arguments.

#include "contractCheck.h"
#include "mdFirmwareSession.h"

#include "elektronData/factoryGlobals.h"
#include "elektronData/mmCommands.h"
#include "elektronData/mmDump.h"
#include "elektronData/mmGlobal.h"
#include "elektronData/mmJson.h"
#include "elektronData/mmKit.h"
#include "elektronData/mmMachines.h"
#include "elektronData/mmPattern.h"
#include "elektronData/mmValidate.h"
#include "elektronData/syxImport.h"

#include "mdLib/mdautomation.h"
#include "mdLib/mmtelemetry.h"

#include "synthLib/midiClock.h"

#include <functional>

#include "mmDesk/mmDesk.h"
#include "mmDesk/mmDeskModel.h"
#include "mmDesk/mmDeskWirePort.h"
#include "mmDesk/mmIntentCases.h"
#include "mmDesk/mmRecv.h"

#include "deskWire/mmWire.h"

#include "../mdJucePlugin/mdSyxSession.h"	// the session's .syx import, header only (B-019)
#include "../mdJucePlugin/mdSyxWork.h"	// the production Empty Reset coordinator (B-175)
#include "../mdJucePlugin/mdFactorySource.h"	// the factory data from a second machine (MM-318)

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <tuple>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

using namespace mdFirmwareSession;
namespace ed = elektronData;
using ed::json::Value;

namespace
{
	int g_failures = 0;
	contractCheck::Checker g_contract(MMDESK_SCHEMA);
	constexpr auto g_mm = md::MachineModel::Monomachine;

	void check(const bool _ok, const std::string& _what)
	{
		std::printf("  %s %s\n", _ok ? "ok  " : "FAIL", _what.c_str());
		if(!_ok)
			++g_failures;
	}

	std::optional<md::PanelControl> control(const mmDesk::Key _k)
	{
		using K = mmDesk::Key;
		using C = md::PanelControl;
		switch(_k)
		{
		case K::Exit: return C::Exit;
		case K::Enter: return C::Enter;
		case K::Up: return C::Up;
		case K::Down: return C::Down;
		case K::Left: return C::Left;
		case K::Right: return C::Right;
		case K::Play: return C::Play;
		case K::Stop: return C::Stop;
		case K::Global: return C::Kit;	// with FUNCTION
		case K::Record: return C::Record;
		case K::LiveRecord: return C::Play;	// with RECORD held
		case K::MuteWindow: return C::BankGroup;	// with FUNCTION
		case K::BankGroup: return C::BankGroup;
		case K::Trig9: case K::Trig10: case K::Trig11: case K::Trig12: case K::Trig13: case K::Trig14:
			return static_cast<C>(static_cast<int>(C::Trigger1) + 8 + (static_cast<int>(_k) - static_cast<int>(K::Trig9)));
		case K::Transpose: return C::BankB;	// with FUNCTION
		case K::Track1: case K::Track2: case K::Track3: case K::Track4: case K::Track5: case K::Track6:
			return static_cast<C>(static_cast<int>(C::Track1) + (static_cast<int>(_k) - static_cast<int>(K::Track1)));
		case K::KnobUp: case K::KnobDown: return std::nullopt;	// an encoder, not a key (pressKeys)
		case K::StepRecord: return C::Record;	// with STOP held
		case K::ExitDown: case K::ExitUp: return C::Exit;
		case K::Kit: return C::Kit;
		}
		return std::nullopt;
	}

	struct Rig
	{
		Machine m;
		std::deque<Bytes> out;							// MIDI to send, in order
		std::deque<std::pair<uint64_t, md::PanelPacket>> panel;	// row states at machine frames
		std::vector<Value> page;
		std::unique_ptr<mmDesk::Desk> desk;
		md::MmTelemetry tel;
		uint8_t channel = 0;	// the machine's base channel (the adapter's fact)

		// _hw (MM-P4): the desk drives the emulated machine as a real Monomachine over MIDI: the plug-in's
		// wire port (deskWire, DIN speed both ways), no panel keys, no telemetry, no memory. The panel
		// queue stays, for the person at the machine (userKeys).
		explicit Rig(const Bytes& _rom, const bool _hw = false) : m(_rom, "mm", {}, true, g_mm), hw(_hw)
		{
			// the song slots of the OS that runs, and whether its tracks have their own length, as the plug-in's device tells the desk (mddeskdevice.cpp)
			const bool em = m.hardware().firmware() == md::Firmware::MmEm26910;
			tel.songs = em ? static_cast<int>(md::g_mmEmSongs) : 24;
			tel.ownTracks = em;
			mmDesk::Desk::Port port;
			port.device.sendSysex = [this](const Bytes& _b) { out.push_back(_b); };
			// Parameters and NRPN as the plug-in's wire encodes them (deskWire), on the base channel.
			port.device.sendParam = [this](const uint8_t _t, const uint8_t _p, const uint8_t _i, const uint8_t _v)
			{
				if(const auto cc = deskWire::mm::param(channel, _t, _p, _i, _v))
					out.push_back(*cc);
			};
			port.device.sendNrpn = [this](const uint8_t _t, const uint8_t _p, const uint8_t _v)
			{
				for(auto& b : deskWire::mm::nrpn(channel, _t, _p, _v))
					out.push_back(std::move(b));
			};
			port.device.baseChannel = [this](const uint8_t _ch) { channel = _ch; };
			// The keyboard's notes (noteOn) as the plug-in's wire encodes them.
			port.device.sendNote = [this](const uint8_t _ch, const uint8_t _n, const uint8_t _v)
			{
				if(const auto b = deskWire::note(_ch, _n, _v))
					out.push_back(*b);
			};
			// wave 2: MIDI Stop, Continue, the song position and All Notes Off, in order with the rest
			port.device.sendMidi = [this](const Bytes& _b) { out.push_back(_b); if(midiTap) midiTap(_b); };
			port.device.pressKeys = [this](const std::vector<mmDesk::Key>& _keys) { return userKeys(_keys); };
			port.device.pressBankTrigs = [this](const uint8_t _b, const std::vector<uint8_t>& _t) { return userBankTrigs(_b, _t); };
			port.device.nowMs = [this] { return ms(); };
			if(hw)
				port.device = mmDesk::wirePort(wire, channel, [this] { return ms(); });
			port.toPage = [this](const Value& _v) { g_contract(_v); page.push_back(_v); };
			desk = hw ? std::make_unique<mmDesk::Desk>(port, mmDesk::wireProfile()) : std::make_unique<mmDesk::Desk>(port);
			m.onSysex = [this](const Bytes& _b)
			{
				// the pattern the machine reports (to the desk's status polls), whatever the desk makes of it (B-031)
				if(const auto s = ed::parseMmStatusResponse(_b); s && s->param == ed::MmStatus::Pattern)
					machinePattern = s->value;
				else if(s && s->param == ed::MmStatus::Kit)
					machineKit = s->value;
				else if(s && s->param == ed::MmStatus::Global)
					machineGlobal = s->value;
				if(tap)
					tap(_b);
				if(!hw)
					replies.push_back(_b);
				else if(!unplugged)
					toDesk.send(ms(), _b);	// the machine's MIDI out is DIN too
			};
			if(hw)
				m.onMidi = [this](const synthLib::SMidiEvent& _e)	// of the rest the plug-in keeps the CCs for the editor
				{
					if(!unplugged && (_e.a & 0xf0) == 0xb0)
						toDesk.send(ms(), {_e.a, _e.b, _e.c});
				};
			m.onBlock = [this]
			{
				while(!panel.empty() && panel.front().first <= m.now())
				{
					m.hardware().trySendPanelEvent(panel.front().second.row, panel.front().second.mask);
					panel.pop_front();
				}
			};
		}

		// Keys on the machine's panel: the desk's (the emulator engine) or the person's (HW MIDI tests).
		std::vector<mmDesk::Key> keysPressed;	// every key the desk (or a test) pressed, in order (B-060)

		bool userKeys(const std::vector<mmDesk::Key>& _keys)
		{
			keysPressed.insert(keysPressed.end(), _keys.begin(), _keys.end());
			uint64_t at = std::max(m.now(), panel.empty() ? 0 : panel.back().first) + 64;
			const auto hold = static_cast<uint64_t>(g_rate / 100);	// 10 ms
			const auto fn = *md::panelPacket(g_mm, md::PanelControl::Function);
			const auto rec = *md::panelPacket(g_mm, md::PanelControl::Record);
			for(const auto k : _keys)
			{
				if(mmDesk::isKnob(k))
				{
					const auto knobA = *md::panelEncoderCommand(g_mm, md::PanelEncoder::DataEntryA);
					for(int i = 0; i < mmDesk::g_knobPulses; ++i)
					{
						panel.emplace_back(at, md::PanelPacket{knobA, static_cast<uint8_t>(k == mmDesk::Key::KnobUp ? 0x01 : 0xff)});
						at += hold;
					}
					continue;
				}
				const auto c = control(k);
				const auto pk = *md::panelPacket(g_mm, *c);
				if(mmDesk::isHalf(k))
				{
					panel.emplace_back(at, mmDesk::isRelease(k) ? md::PanelPacket{pk.row, 0} : pk);
					at += hold;
					continue;
				}
				if(mmDesk::isChord(k))
				{
					const auto held = mmDesk::heldIsRecord(k) ? rec : mmDesk::heldIsStop(k) ? *md::panelPacket(g_mm, md::PanelControl::Stop) : fn;
					md::PanelRowState rows;
					for(const auto st : {rows.press(held), rows.press(pk), rows.release(pk), rows.release(held)})
					{
						panel.emplace_back(at, st);
						at += hold;
					}
					continue;
				}
				panel.emplace_back(at, pk);
				at += hold;
				panel.emplace_back(at, md::PanelPacket{pk.row, 0});
				at += hold;
			}
			return true;
		}

		// MM-P8: BANK held, the TRIG keys in order, held (the plug-in's md::panelKeySequence "chain:").
		bool userBankTrigs(const uint8_t _bank, const std::vector<uint8_t>& _trigs)
		{
			std::string spec = "chain:" + std::to_string(_bank & 3) + ":";
			for(size_t i = 0; i < _trigs.size(); ++i)
				spec += (i ? "," : "") + std::to_string(_trigs[i]);
			const auto states = md::panelKeySequence(g_mm, spec);
			if(states.empty())
				return false;
			uint64_t at = std::max(m.now(), panel.empty() ? 0 : panel.back().first) + 64;
			const auto hold = static_cast<uint64_t>(g_rate / 100);	// 10 ms
			for(const auto& st : states)
			{
				panel.emplace_back(at, st);
				at += hold;
			}
			return true;
		}

		// HW MIDI: a message reaches the other side when its last byte has (the cable at DIN speed).
		struct Cable
		{
			double freeAt = 0;
			std::deque<std::pair<double, Bytes>> flight;
			void send(const double _now, Bytes _b)
			{
				freeAt = std::max(freeAt, _now) + deskCore::DinPacer::wireMs(_b.size());
				flight.emplace_back(freeAt, std::move(_b));
			}
			std::vector<Bytes> arrived(const double _now)
			{
				std::vector<Bytes> r;
				while(!flight.empty() && flight.front().first <= _now)
				{
					r.push_back(std::move(flight.front().second));
					flight.pop_front();
				}
				return r;
			}
		};
		bool hw = false;
		bool unplugged = false;
		Cable toMachine, toDesk;
		size_t hwBytesOut = 0, hwBytesIn = 0;
		deskWire::MidiWire wire{[this](const Bytes& _b) { toMachine.send(ms(), _b); }, [this]
		{
			auto r = toDesk.arrived(ms());
			for(const auto& b : r) hwBytesIn += b.size();
			return r;
		}};

		std::vector<Bytes> replies;
		std::function<void(const Bytes&)> midiTap;	// every short MIDI message the desk sends (Stop, position, Continue)
		std::function<void(const Bytes&)> tap;	// every SysEx the machine sends, for a test's own read (patternInMemory)
		int machinePattern = -1;	// the last status reply's pattern
		int machineKit = -1;		// the last status reply's kit (B-053)
		int machineGlobal = -1;		// the last status reply's active global (B-067)
		size_t bytesSent = 0, dumpsSent = 0, ccsSent = 0;	// B-014: what the desk sent the machine
		double ms() const { return m.now() * 1000.0 / g_rate; }

		mmDesk::Telemetry readTelemetry()
		{
			tel.publish([this](const uint32_t _a) { return m.read8(_a); });
			mmDesk::Telemetry t;
			t.valid = true;
			t.step = tel.step.load();
			t.running = tel.running.load() == 1;
			t.screen = md::MmTelemetry::screenOf(tel.screen.load());
			t.recvCount = tel.recvCount.load();
			t.recvErrors = tel.recvErrors.load();
			t.recvActive = tel.recvActive.load() == 1;
			t.tempo = tel.tempo.load();
			t.mutes = tel.mutes.load();
			t.recording = tel.recording.load();
			t.stepCursor = tel.stepCursor.load();
			t.bankGroup = tel.bankGroup.load();
			t.songRow = tel.songRow.load();
			t.songSteps = tel.songSteps.load();
			t.songs = tel.songs.load();
			t.ownTracks = tel.ownTracks.load();
			t.chainKnown = tel.readChain(t.chain.active, t.chain.next, t.chain.patterns);
			return t;
		}

		// 128 patterns, 128 kits, 8 globals and the OS's songs; the last song's slot
		double tickMs = 0;		// how often the desk looks at the machine (0: every 10 ms; the plug-in's timer: B-213)
		uint64_t m_nextTick = 0;
		// The machine goes on, the desk does not look (a busy message thread)
		void lookAway(const double _ms)
		{
			m_nextTick = m.now() + static_cast<uint64_t>(_ms * g_rate / 1000);
			run(_ms);
		}
		int stepMs = 10;		// the machine's time between two looks (songpos: 1)
		std::function<void()> onStep;
		size_t documents() const { return 264 + static_cast<size_t>(tel.songs.load()); }
		// how many of them are read (desk->loaded() also counts the working kit, which is no slot)
		size_t loaded() const
		{
			const auto& d = desk->documents();
			return d.patterns.size() + d.kits.size() + d.globals.size() + d.songs.size();
		}
		uint8_t lastSong() const { return static_cast<uint8_t>(tel.songs.load() - 1); }

		// Runs until every document is read; too late: the test ends and says how many were
		void loadAll()
		{
			const auto t0 = ms();
			while(loaded() < documents() && ms() - t0 < (hw ? 900000 : 60000))
				run(100);
			require(loaded() == documents(), "every document is read in time (" + std::to_string(loaded()) + " of " + std::to_string(documents()) + ")");
		}

		// 10 ms of desk ticks and machine time.
		void run(const double _ms)
		{
			const auto end = m.now() + static_cast<uint64_t>(_ms * g_rate / 1000);
			while(m.now() < end)
			{
				if(hw)
				{
					// the wire engine's step: out at DIN speed, what arrived in whole; no telemetry, no memory
					readTelemetry();	// for the test's own checks
					wire.pump(ms(), [this](const Bytes& _b) { desk->onWire(channel, _b); });
					for(auto& b : toMachine.arrived(ms()))
					{
						hwBytesOut += b.size();
						if(!unplugged)
							out.push_back(std::move(b));
					}
					desk->tick();
				}
				else if(m.now() < m_nextTick)
					;	// tickMs: the plug-in's timer has not come yet
				else
				{
					m_nextTick = m.now() + static_cast<uint64_t>(std::max(0.0, tickMs - 5) * g_rate / 1000);
					desk->onTelemetry(readTelemetry());
					Bytes region;
					uint32_t seq = 0;
					if(tel.readWorkingKit(region, seq) && seq != m_lastSeq)
					{
						m_lastSeq = seq;
						desk->onWorkingKit(region);
					}
					desk->tick();
				}
				while(!out.empty())
				{
					synthLib::SMidiEvent e(synthLib::MidiEventSource::Host);
					const auto& b = out.front();
					bytesSent += b.size();
					dumpsSent += b[0] == 0xf0 && b.size() >= 256;
					ccsSent += (b[0] & 0xf0) == 0xb0;
					if(b[0] == 0xf0)
						e.sysex.assign(b.begin(), b.end());
					else
					{
						e.a = b[0];
						e.b = b.size() > 1 ? b[1] : 0;
						e.c = b.size() > 2 ? b[2] : 0;
					}
					m.hardware().sendMidi(e);
					out.pop_front();
				}
				m.run(stepMs);
				if(onStep)
					onStep();
				auto r = std::move(replies);
				replies.clear();
				for(const auto& x : r)
					desk->onDeviceSysex(x);
			}
		}

		void msg(const std::string& _json) { g_contract.command(*ed::json::parse(_json)); desk->onPageMessage(*ed::json::parse(_json)); }

		// A command the user confirms, as the page does: an ask it raises is answered by sending the
		// ask's command again with force.
		void msgConfirmed(const std::string& _json)
		{
			const auto from = page.size();
			msg(_json);
			for(size_t i = from; i < page.size(); ++i)
				if(page[i].find("type")->asString() == "ask")
				{
					std::printf("  ask %s: %s (confirmed)\n", page[i].find("ask")->asString().c_str(), page[i].find("message")->asString().c_str());
					Value c = *page[i].find("command");
					c.put("force", true);
					msg(ed::json::write(c));
					return;
				}
		}

		Value lastResult() const
		{
			for(auto it = page.rbegin(); it != page.rend(); ++it)
				if(it->find("type")->asString() == "result")
					return *it;
			return {};
		}

		double rms(const double _ms) const
		{
			const auto n = static_cast<size_t>(_ms * g_rate / 1000);
			const auto& l = m.left();
			const auto from = l.size() > n ? l.size() - n : 0;
			double e = 0;
			for(size_t i = from; i < l.size(); ++i)
				e += double(l[i]) * l[i];
			return std::sqrt(e / double(std::max<size_t>(1, l.size() - from)));
		}

		uint32_t m_lastSeq = 0;
	};

	void smoke(const Bytes& _rom)
	{
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		check(r.desk->currentPattern() == 0 && r.desk->currentKit() >= 0, "status: current pattern and kit");
		check(r.desk->pattern(0).has_value(), "the current pattern is loaded");
		check(r.desk->workingKit().has_value(), "the working kit comes from memory");
		const auto t0 = r.ms();
		while(r.loaded() < r.documents() && r.ms() - t0 < 30000)
			r.run(100);
		std::printf("  %zu of %zu documents loaded after %.0f ms\n", r.loaded(), r.documents(), r.ms() - t0);
		check(r.loaded() == r.documents(), "every pattern, kit, song and global loads");

		// The library's names (MM-PORT-PLAN f): a fresh machine's kit slots. Written ones hold their name
		// as text up to a NUL; a never-written one is marked by a first name byte of 0xff (what the page's
		// kitEmpty reads). Anything else (other bytes outside 0x20..0x7e before the NUL) would be junk the
		// page shows as a name, as the Machinedrum's never-written K17-K64 are (its kitNameText).
		{
			int text = 0, unused = 0, junk = 0;
			std::string which, sample;
			for(uint8_t s = 0; s < 128; ++s)
			{
				const auto k = r.desk->kit(s);
				if(!k)
					continue;
				const auto& n = k->name;
				if(n[0] == 0xff)
				{
					++unused;
					if(sample.empty())
					{
						char b[64];
						std::snprintf(b, sizeof(b), "K%02d %02x %02x %02x %02x machines %d %d", s + 1, n[0], n[1], n[2], n[3], k->machines[0], k->machines[1]);
						sample = b;
					}
					continue;
				}
				bool ok = true;
				for(const auto c : n)
				{
					if(c == 0)
						break;
					if(c < 0x20 || c >= 0x7f)
						ok = false;
				}
				if(ok)
					++text;
				else
				{
					++junk;
					if(which.size() < 60)
						which += " K" + std::to_string(s + 1);
				}
			}
			std::printf("  kit names: %d text, %d unused (first byte 0xff%s%s), %d other bytes%s\n", text, unused, sample.empty() ? "" : ", e.g. ", sample.c_str(), junk, which.c_str());
			check(junk == 0, "every kit slot's name is text, or the slot is marked unused (no junk name bytes)");
		}

		// The keyboard (the note intent): a key plays synth track 1 on its own channel while stopped.
		{
			r.run(300);
			const double silent = r.rms(200);
			r.msg(R"({"op":"noteOn","id":90,"t":0,"vel":127,"pitch":12})");
			check(r.lastResult().find("ok")->asBool(), "noteOn accepted");
			r.run(300);
			const double sounding = r.rms(250);
			r.msg(R"({"op":"noteOff","id":91,"t":0,"pitch":12})");
			r.run(300);
			std::printf("  keyboard: stopped rms %.4f, a key held %.4f\n", silent, sounding);
			check(sounding > 0.002 && sounding > silent * 4, "noteOn: a key plays T1 (rms " + std::to_string(sounding) + ")");
		}

		// Play pattern 1 (a factory demo), then edit it through the desk.
		r.msgConfirmed(R"({"op":"select","p":1})");
		r.run(300);
		r.msg(R"({"op":"play"})");
		r.run(1500);
		const double playing = r.rms(800);
		check(playing > 0.01, "pattern 1 plays (rms " + std::to_string(playing) + ")");
		auto p = *r.desk->pattern(1);
		for(size_t t = 0; t < 6; ++t)
			p.amp[t] = p.filter[t] = p.lfo[t] = p.pitch[t] = p.chord[t] = 0;
		for(auto& t : p.notes) t.fill(0xff);
		for(auto& m : p.lockMasks) m.fill(0);		// locks need trigs to sit on
		p.lockRowCount = 0;
		p.chordNoteCount = 0;
		std::printf("  before the edit: screen %08x recv %s\n", r.tel.screen.load(), r.desk->recvState().c_str());
		const auto tEdit = r.ms();
		r.msg(R"({"op":"set","id":1,"kind":"pattern","doc":)" + ed::json::write(ed::mmPatternToJson(p)) + "}");
		check(r.lastResult().find("ok")->asBool(), "the edit is accepted");
		if(!r.lastResult().find("ok")->asBool())
			std::printf("    %s\n", ed::json::write(r.lastResult()).c_str());
		double confirmed = -1;
		bool parkedThen = false;
		while(r.ms() - tEdit < 3000)
		{
			r.run(10);
			if(r.desk->lastRoundTripMs() > 0 && confirmed < 0)
			{
				confirmed = r.ms() - tEdit;
				parkedThen = r.desk->recvParked();
			}
			if(std::getenv("MMDESK_TRACE") && (r.ms() - tEdit < 120 || static_cast<int>(r.ms() - tEdit) % 100 < 10))
				std::printf("    +%.0f recv %s screen %08x count %u\n", r.ms() - tEdit, r.desk->recvState().c_str(), r.tel.screen.load(), r.tel.recvCount.load());
		}
		std::printf("  edit -> SYSEX RECV -> stored -> read back: %.0f ms (desk round trip %.0f ms)\n", confirmed, r.desk->lastRoundTripMs());
		check(confirmed > 0, "confirmed by read-back");
		check(parkedThen, "parked on SYSEX RECV when confirmed");
		const double cleared = r.rms(500);
		check(cleared < playing * 0.3, "the cleared pattern is heard while it plays (rms " + std::to_string(cleared) + ")");
		check(r.tel.running.load() == 1, "still playing");

		// Kit: a live CC edit and a structure edit (TRIG POS: dump + LOAD KIT).
		auto k = *r.desk->workingKit();
		const auto kitSlot = k.position;
		k.tracks[0].pages[2][0] = static_cast<uint8_t>(k.tracks[0].pages[2][0] ^ 0x20);	// FLT BASE
		r.msg(R"({"op":"set","id":2,"kind":"workingKit","doc":)" + ed::json::write(ed::mmKitToJson(k)) + "}");
		r.run(400);
		check(r.desk->workingKit() && r.desk->workingKit()->tracks[0].pages[2][0] == k.tracks[0].pages[2][0],
			"a kit value reaches the working kit by CC");
		k.trigPos[2] = 1;
		r.msg(R"({"op":"set","id":3,"kind":"workingKit","doc":)" + ed::json::write(ed::mmKitToJson(k)) + "}");
		const auto note = r.lastResult().find("note")->asString();
		r.run(1500);
		check(r.desk->workingKit() && r.desk->workingKit()->trigPos[2] == 1, "TRIG POS reaches the working kit (" + note + ")");
		check(r.desk->kit(kitSlot) && r.desk->kit(kitSlot)->trigPos[2] == 1, "and the stored slot");
		k.machines[3] = 3;	// SID
		r.msg(R"({"op":"set","id":4,"kind":"workingKit","doc":)" + ed::json::write(ed::mmKitToJson(k)) + "}");
		r.run(500);
		check(r.desk->workingKit() && r.desk->workingKit()->machines[3] == 3, "a machine change by 0x5B");

		// Song 2: a row edit.
		auto s = *r.desk->song(2);
		s.rows[0].bytes = {};
		s.rows[0].bytes[0] = 7;
		s.rows[0].bytes[ed::mmSongRow::g_length] = 16;
		s.rows[0].bytes[22] = s.rows[0].bytes[23] = 0xff;
		s.rows[1].bytes = {};
		s.rows[1].bytes[0] = 0xff;
		s.rows[1].bytes[22] = s.rows[1].bytes[23] = 0xff;	// END keeps the tempo, as the firmware writes it
		r.msg(R"({"op":"set","id":5,"kind":"song","doc":)" + ed::json::write(ed::mmSongToJson(s)) + "}");
		r.run(800);
		check(r.desk->song(2) && r.desk->song(2)->rows[0].bytes[0] == 7, "a song dump through SYSEX RECV");

		// Idle: back to the main screen, still playing. 0.3.4: the idle time starts once the stream has delivered the
		// dumps (cable speed while playing), so the session never leaves SYSEX RECV before a dump arrives.
		r.run(2500);
		for(int i = 0; i < 100 && md::MmTelemetry::screenOf(r.tel.screen.load()) != md::MmScreen::Main; ++i)
			r.run(100);
		check(md::MmTelemetry::screenOf(r.tel.screen.load()) == md::MmScreen::Main, "left SYSEX RECV after the idle time");
		check(r.tel.running.load() == 1, "still playing after leaving");

		// Queue a pattern while playing.
		r.msgConfirmed(R"({"op":"select","p":2})");
		r.run(200);
		bool sawQueued = false;
		for(auto it = r.page.rbegin(); it != r.page.rend(); ++it)
			if(it->find("type")->asString() == "machine")
			{
				sawQueued = it->find("doc")->find("pattern")->find("queued")->isNumber();
				break;
			}
		check(sawQueued, "the queued pattern is shown");
		const auto tq = r.ms();
		while(r.desk->currentPattern() != 2 && r.ms() - tq < 12000)
			r.run(50);
		std::printf("  queued switch after %.0f ms (at the end of the 64-step pattern)\n", r.ms() - tq);
		check(r.desk->currentPattern() == 2, "the queue switches at the pattern end");
		r.msg(R"({"op":"stop"})");
		r.run(600);
		check(r.tel.running.load() == 0, "STOP");
	}

	// The last machine document the desk published.
	Value lastMachine(const Rig& _r)
	{
		for(auto it = _r.page.rbegin(); it != _r.page.rend(); ++it)
			if(it->find("type")->asString() == "machine")
				return *it->find("doc");
		return {};
	}

	std::string kitWorking(const Rig& _r)
	{
		const auto m = lastMachine(_r);
		return m.isObject() ? m.find("kit")->find("working")->asString() : "";
	}

	// The kit library's click (MM-PORT-PLAN f): LOAD KIT over unsaved edits asks, and its "Save and load"
	// (SAVE KIT to the current slot, then LOAD KIT with force, as the page sends them) keeps the edit in the
	// slot and loads the other kit, clean.
	void library(const Bytes& _rom)
	{
		std::puts("library");
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		r.run(1500);
		const auto from = r.desk->currentKit();
		const int to = from == 3 ? 4 : 3;
		auto k = *r.desk->workingKit();
		const auto v = static_cast<uint8_t>(k.tracks[0].pages[2][0] == 97 ? 98 : 97);	// FLT BASE of track 1
		k.tracks[0].pages[2][0] = v;
		r.msg(R"({"op":"set","id":1,"kind":"workingKit","doc":)" + ed::json::write(ed::mmKitToJson(k)) + "}");
		r.run(800);
		check(kitWorking(r) == "edited", "an edit makes the kit that plays edited");
		const auto at = r.page.size();
		r.msg(R"({"op":"loadKit","id":2,"k":)" + std::to_string(to) + "}");
		const Value* q = nullptr;
		for(size_t i = at; i < r.page.size(); ++i)
			if(r.page[i].find("type")->asString() == "ask")
				q = &r.page[i];
		const auto* alts = q ? q->find("alternatives") : nullptr;
		check(q && q->find("ask")->asString() == "loadKit" && alts && alts->isArray() && alts->asArray().size() == 1
			&& alts->asArray()[0].find("label")->asString() == "Save and load", "LOAD KIT over the edit asks, with Save and load");
		check(r.desk->currentKit() == from, "nothing is done before the answer");
		if(q && alts)
		{
			const Value alt = alts->asArray()[0];
			Value c = *q->find("command");
			for(const auto& f : alt.find("first")->asArray())
				r.msg(ed::json::write(f));
			c.put("force", true);
			r.msg(ed::json::write(c));
		}
		const auto t0 = r.ms();
		while((r.desk->currentKit() != to || kitWorking(r) != "clean") && r.ms() - t0 < 8000)
			r.run(100);
		r.run(1500);
		const auto saved = r.desk->kit(static_cast<uint8_t>(from));
		check(r.desk->currentKit() == to && kitWorking(r) == "clean", "Save and load: K" + std::to_string(to + 1) + " plays, clean");
		check(saved && saved->tracks[0].pages[2][0] == v, "and the edit is in K" + std::to_string(from + 1) + " (read back from the slot)");
		// MM-102: an edit of K<to>, LOAD KIT of another slot (the machine keeps the edit as its UNDO KIT), then loadUndoKit
		// (the panel's keys): K<to> plays again with the edit, unsaved (gapProbesFirmwareTest w12undo)
		{
			auto e = *r.desk->workingKit();
			const auto w = static_cast<uint8_t>(e.tracks[0].pages[2][0] == 33 ? 34 : 33);
			e.tracks[0].pages[2][0] = w;
			r.msg(R"({"op":"set","id":10,"kind":"workingKit","doc":)" + ed::json::write(ed::mmKitToJson(e)) + "}");
			r.run(800);
			r.msg(R"({"op":"loadKit","id":11,"force":true,"k":)" + std::to_string(from) + "}");
			const auto t1 = r.ms();
			while(r.desk->currentKit() != from && r.ms() - t1 < 8000)
				r.run(100);
			r.run(800);
			r.msg(R"({"op":"loadUndoKit","id":12,"force":true})");
			const auto t2 = r.ms();
			const auto back = [&] { const auto wk = r.desk->workingKit(); return r.desk->currentKit() == to && wk && wk->tracks[0].pages[2][0] == w; };
			while(!back() && r.ms() - t2 < 8000)
				r.run(100);
			r.run(1000);
			std::printf("  UNDO KIT: kit %d, %s\n", r.desk->currentKit(), kitWorking(r).c_str());
			check(back() && kitWorking(r) == "edited", "UNDO KIT: K" + std::to_string(to + 1) + " plays again with its unsaved edit, and the editor follows");
		}
		// MM-102 at the top of the list: from K128 the route is 2 + 128 + 1 keys (about 262 panel states, more than the
		// old queue of 128 held): an edit of K127, LOAD KIT K128, UNDO KIT brings K127 back with its edit
		{
			const auto loadTo = [&](const int _k)
			{
				r.msg(R"({"op":"loadKit","force":true,"k":)" + std::to_string(_k) + "}");
				const auto t = r.ms();
				while(r.desk->currentKit() != _k && r.ms() - t < 8000)
					r.run(100);
				r.run(800);
			};
			loadTo(126);
			auto e = *r.desk->workingKit();
			const auto w = static_cast<uint8_t>(e.tracks[0].pages[2][0] == 35 ? 36 : 35);
			e.tracks[0].pages[2][0] = w;
			r.msg(R"({"op":"set","id":13,"kind":"workingKit","doc":)" + ed::json::write(ed::mmKitToJson(e)) + "}");
			r.run(800);
			loadTo(127);
			check(r.desk->currentKit() == 127, "LOAD KIT K128 over the edited K127");
			r.msg(R"({"op":"loadUndoKit","id":14,"force":true})");
			const bool taken = r.lastResult().isObject() && r.lastResult().find("ok")->asBool();
			const auto t3 = r.ms();
			const auto high = [&] { const auto wk = r.desk->workingKit(); return r.desk->currentKit() == 126 && wk && wk->tracks[0].pages[2][0] == w; };
			while(!high() && r.ms() - t3 < 12000)
				r.run(100);
			r.run(1000);
			std::printf("  UNDO KIT from K128: kit %d, %s\n", r.desk->currentKit(), kitWorking(r).c_str());
			check(taken && high() && kitWorking(r) == "edited", "UNDO KIT from K128 (129 UP keys): K127 plays again with its unsaved edit");
			loadTo(to);
		}
	}

	// P7: loading a pattern (which loads its kit) leaves the kit that plays clean, and no question
	// comes on the next switch; the current pattern's LEN changes and plays at the new length.
	void patterns(const Bytes& _rom)
	{
		std::puts("patterns");
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		r.run(1500);
		std::printf("  after boot: kit %d %s\n", r.desk->currentKit(), kitWorking(r).c_str());
		int asks = 0, edited = 0, loads = 0;
		for(const int p : {1, 2, 3, 16, 17, 0})
		{
			const auto from = r.page.size();
			r.msg(R"({"op":"select","p":)" + std::to_string(p) + "}");
			for(size_t i = from; i < r.page.size(); ++i)
				if(r.page[i].find("type")->asString() == "ask")
				{
					++asks;
					std::printf("  select %d asks: %s\n", p, r.page[i].find("message")->asString().c_str());
					Value c = *r.page[i].find("command");
					c.put("force", true);
					r.msg(ed::json::write(c));
					break;
				}
			r.run(2500);
			++loads;
			const auto state = kitWorking(r);
			const auto k = r.desk->currentKit();
			std::printf("  select %d: pattern %d kit %d %s\n", p, r.desk->currentPattern(), k, state.c_str());
			if(state == "edited")
			{
				++edited;
				const auto w = r.desk->workingKit();
				const auto s = r.desk->kit(static_cast<uint8_t>(k));
				if(w && s)
				{
					const auto a = ed::mmKitRaw(*w), b = ed::mmKitRaw(*s);
					for(size_t i = 0; i < a.size() && i < b.size(); ++i)
						if(a[i] != b[i])
							std::printf("    raw 0x%03zx: working %02x stored %02x\n", i, a[i], b[i]);
				}
			}
		}
		check(edited == 0, "a loaded pattern's kit is clean (" + std::to_string(edited) + " of " + std::to_string(loads) + " edited)");
		check(asks == 0, "no question when nothing was edited (" + std::to_string(asks) + " asked)");

		// LEN of the pattern that plays: 64 -> 32 -> 17, each read back and played at that length.
		for(const int len : {32, 17})
		{
			const int cp = r.desk->currentPattern();
			auto p = *r.desk->pattern(static_cast<uint8_t>(cp));
			p.length = static_cast<uint8_t>(len);
			r.msg(R"({"op":"set","kind":"pattern","doc":)" + ed::json::write(ed::mmPatternToJson(p)) + "}");
			const auto ok = r.lastResult().find("ok")->asBool();
			if(!ok)
				std::printf("    %s\n", ed::json::write(r.lastResult()).c_str());
			r.run(3000);
			const auto back = r.desk->pattern(static_cast<uint8_t>(cp));
			std::printf("  LEN %d on %d: accepted %d, read back %d, kit %s\n", len, cp, ok, back ? back->length : -1, kitWorking(r).c_str());
			check(ok && back && back->length == len, "LEN " + std::to_string(len) + " of the pattern that plays is stored");
			r.msg(R"({"op":"play"})");
			int maxStep = -1;
			const auto t0 = r.ms();
			while(r.ms() - t0 < 64 * 125 + 1000)
			{
				r.run(10);
				maxStep = std::max(maxStep, static_cast<int>(r.tel.step.load()));
			}
			r.msg(R"({"op":"stop"})");
			r.run(600);
			std::printf("  played: steps up to %d\n", maxStep + 1);
			check(maxStep + 1 == len, "and it plays " + std::to_string(len) + " steps");
		}
	}

	// P7: a DAW's transport and tempo (MIDI Start, 24 clocks a quarter, Stop from synthLib::MidiClock): does the
	// machine follow a 100 BPM clock, as booted? Steps counted over 4 s.
	int clockedSteps(Rig& _r, const double _bpm, const double _seconds)
	{
		const auto midi = [&](const uint8_t _b) { synthLib::SMidiEvent e(synthLib::MidiEventSource::Host); e.a = _b; _r.m.hardware().sendMidi(e); };
		midi(0xfa);
		int steps = 0, last = _r.tel.step.load();
		const double every = 60000.0 / _bpm / 24;
		for(double t = 0; t < _seconds * 1000; t += every)
		{
			midi(0xf8);
			_r.run(every);
			const int st = _r.tel.step.load();
			if(st != last) { ++steps; last = st; }
		}
		midi(0xfc);
		_r.run(300);
		return steps;
	}

	// 0.3.5, the Song page's playhead: the song row the page is told (telemetry songRow, RAM 0x2bdba1) is the row the
	// machine plays. The last song: A02, A03 x2, A04 (8 steps each), a LOOP (forever), END; SONG mode, PLAY: at the middle of
	// each pass the row's pattern is the pattern the machine reports, a row played twice shows twice, the loop goes
	// back.
	// Wave 2 (doc/modern-ux/PROBES-manual-gaps.md P1, P5 MM): the transport's commands through the desk on the firmware.
	// Pause and resume (the panel's PLAY), play from a song row (TRANSPORT ACCEPT asked for and set, then the song position
	// and Continue), panic (All Notes Off and STOP), the tempo nudge.
	// 0.6 wave 7 through the desk (manual 1-49, 1-50; mmEditorProbeFirmwareTest recording): LIVE RECORDING's erase
	// (EXIT held: the focus track's notes go as they pass, the other tracks stay) and STEP RECORDING (STOP + RECORD: a
	// note writes the cursor's step and moves on, RIGHT and LEFT move, ENTER clears), the page's commands read back.
	void stepRecording(const Bytes& _rom)
	{
		std::puts("steprec: live erase and step recording");
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		constexpr uint8_t slot = 66;
		auto p = *r.desk->pattern(slot);
		p.length = 16;
		for(auto* m : {&p.amp, &p.filter, &p.lfo, &p.noteOff, &p.midiTrig, &p.midiNoteOff, &p.pitch, &p.chord, &p.midiNote, &p.slide, &p.midiSlide})
			m->fill(0);
		for(auto& n : p.notes)
			n.fill(ed::MmPattern::g_noNote);
		for(auto& m : p.lockMasks)
			m.fill(0);
		for(auto& row : p.lockRows)
			row.fill(ed::MmPattern::g_noLock);
		p.lockRowCount = 0;
		p.chordNotes.fill(0xffff);
		p.chordNoteCount = 0;
		p.midiNotes.fill(0xffff);
		p.midiNoteCount = 0;
		for(uint8_t t = 0; t < 2; ++t)
			for(uint8_t st = 0; st < 16; ++st)
			{
				for(auto* m : {&p.pitch, &p.amp, &p.filter, &p.lfo})
					(*m)[t] |= ed::mmStepBit(st);
				p.notes[t][st] = 48;
			}
		r.msg(R"({"op":"set","kind":"pattern","doc":)" + ed::json::write(ed::mmPatternToJson(p)) + "}");
		r.run(2000);
		r.msgConfirmed(R"({"op":"select","p":66})");
		r.run(500);
		const auto ok = [&] { const auto v = r.lastResult(); return v.isObject() && v.find("ok")->asBool(); };
		const auto trigs = [&](const uint8_t _t) { const auto q = *r.desk->pattern(slot); int n = 0; for(size_t st = 0; st < 16; ++st) n += ed::mmStepSet(q.pitch[_t], st); return n; };
		const auto telemetry = [&]
		{
			for(auto it = r.page.rbegin(); it != r.page.rend(); ++it)
				if(it->find("type")->asString() == "telemetry")
					return *it;
			return Value();
		};
		const auto stepAt = [&] { const auto t = telemetry(); const auto* v = t.find("stepAt"); return v && v->isNumber() ? static_cast<int>(v->asNumber()) : -1; };

		// LIVE RECORDING, then Delete held on T1 for about four steps
		r.msg(R"({"op":"play"})");
		r.run(1000);
		r.msg(R"({"op":"record","mode":"live"})");
		r.run(600);
		check(r.tel.recording.load() == 2, "LIVE RECORDING on");
		r.msg(R"({"op":"loadUndoKit","force":true})");
		check(!ok() && r.tel.recording.load() == 2, "UNDO KIT is refused while recording (its keys would leave the kit list open)");
		r.msg(R"({"op":"liveErase","t":0,"on":true})");
		check(ok(), "liveErase on taken");
		r.run(500);
		r.msg(R"({"op":"liveErase","t":0,"on":false})");
		r.run(2500);
		const int t1 = trigs(0), t2 = trigs(1);
		std::printf("  after the erase: T1 %d of 16 notes, T2 %d of 16\n", t1, t2);
		check(t1 < 16 && t1 >= 8, "T1 lost the notes that played while Delete was held (read back while recording)");
		check(t2 == 16, "T2 kept all its notes");
		r.msg(R"({"op":"record","mode":"off"})");
		r.run(800);
		r.msg(R"({"op":"stop"})");
		r.run(600);
		check(r.tel.recording.load() == 0, "recording off");

		// STEP RECORDING on T2
		r.msg(R"({"op":"record","mode":"step","t":1})");
		r.run(800);
		check(r.tel.recording.load() == 3 && telemetry().find("record")->asString() == std::string("step"), "STEP RECORDING on (RAM 0x2bff05), the telemetry says step");
		check(stepAt() == 0, "the cursor on step 1 (" + std::to_string(stepAt()) + ")");
		r.msg(R"({"op":"noteOn","t":1,"vel":100,"pitch":12})");
		r.run(120);
		r.msg(R"({"op":"noteOff","t":1,"pitch":12})");
		r.run(400);
		check(stepAt() == 1, "a note moves the cursor on (" + std::to_string(stepAt()) + ")");
		r.msg(R"({"op":"stepKey","key":"right"})");
		r.run(300);
		check(stepAt() == 2, "RIGHT: on, a rest (" + std::to_string(stepAt()) + ")");
		r.msg(R"({"op":"stepKey","key":"left"})");
		r.run(300);
		check(stepAt() == 1, "LEFT: back (" + std::to_string(stepAt()) + ")");
		r.msg(R"({"op":"stepKey","key":"clear"})");
		r.run(300);
		check(stepAt() == 2, "clear: on (" + std::to_string(stepAt()) + ")");
		r.run(1500);
		{
			const auto q = *r.desk->pattern(slot);
			check(ed::mmStepSet(q.pitch[1], 0) && q.notes[1][0] == 60, "the played note is on T2 step 1 (read back: " + std::to_string(q.notes[1][0]) + ")");
			check(!ed::mmStepSet(q.pitch[1], 1), "the cleared step 2 is empty");
			check(ed::mmStepSet(q.pitch[1], 2) && q.notes[1][2] == 48, "the rest left step 3 as it was");
			check(trigs(0) == t1, "T1 untouched");
		}
		r.msg(R"({"op":"record","mode":"off"})");
		r.run(800);
		check(r.tel.recording.load() == 0 && stepAt() == -1, "off: RECORD leaves STEP RECORDING, no cursor");
	}

	void transport(const Bytes& _rom)
	{
		std::puts("transport: pause, play from a row, panic, nudge");
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		const auto pageRow = [&]
		{
			for(auto it = r.page.rbegin(); it != r.page.rend(); ++it)
				if(it->find("type")->asString() == "telemetry")
				{
					const auto* sr = it->find("songRow");
					return sr && sr->isNumber() ? static_cast<int>(sr->asNumber()) : -1;
				}
			return -1;
		};
		const auto ok = [&] { const auto v = r.lastResult(); return v.isObject() && v.find("ok")->asBool(); };
		// what the page is told (the RAM flag, or the step moving: watchStep)
		const auto playing = [&]
		{
			for(auto it = r.page.rbegin(); it != r.page.rend(); ++it)
				if(it->find("type")->asString() == "telemetry")
					return it->find("playing")->asBool();
			return false;
		};

		// pause in PATTERN mode: the step holds, PLAY again goes on from it
		r.msg(R"({"op":"seqMode","song":false})");
		r.run(800);
		r.msg(R"({"op":"play"})");
		r.run(1200);
		check(r.tel.running.load() == 1, "PLAY: it plays");
		r.msg(R"({"op":"pause"})");
		r.run(300);
		const int held = r.tel.step.load();
		r.run(600);
		std::printf("  paused at step %d, 600 ms later %d (running %d)\n", held + 1, r.tel.step.load() + 1, r.tel.running.load());
		check(ok() && r.tel.running.load() == 0 && r.tel.step.load() == held, "pause: it stops and the step holds");
		r.msg(R"({"op":"resume"})");
		std::vector<int> trace;
		for(int i = 0; i < 10; ++i)
		{
			r.run(40);
			trace.push_back(r.tel.step.load());
		}
		std::string tr;
		for(const int x : trace)
			tr += " " + std::to_string(x + 1);
		std::printf("  resumed, the step every 40 ms:%s\n", tr.c_str());
		check(ok() && playing() && (trace.front() == held || trace.front() == held + 1) && trace.back() != held,
			"resume: it plays on from the held step");
		r.msg(R"({"op":"stop"})");
		r.run(400);
		r.msg(R"({"op":"stop"})");
		r.run(400);

		// play from row 3 of the last song (rows of 8 steps: row 1 once, row 2 twice, row 3)
		auto s = *r.desk->song(r.lastSong());
		const auto row = [&](const size_t _i, const uint8_t _pattern, const uint8_t _repeats)
		{
			auto& b = s.rows[_i].bytes;
			b = {};
			b[ed::mmSongRow::g_pattern] = _pattern;
			b[ed::mmSongRow::g_repeats] = _repeats;
			b[ed::mmSongRow::g_length] = _pattern < 0xfe ? 8 : 0;
			b[ed::mmSongRow::g_tempo] = b[ed::mmSongRow::g_tempo + 1] = 0xff;
		};
		row(0, 1, 0); row(1, 2, 1); row(2, 3, 0); row(3, 4, 0); row(4, ed::MmSong::g_end, 0);
		r.msg(R"({"op":"set","kind":"song","doc":)" + ed::json::write(ed::mmSongToJson(s)) + "}");
		r.run(1500);
		r.msg(R"({"op":"loadSong","s":)" + std::to_string(r.lastSong()) + "}");
		r.run(1500);
		// TRANSPORT IN is IGNORE as booted: the question sets ACCEPT, and the command goes by itself once the machine has
		// applied it (made active after SYSEX RECV)
		r.msgConfirmed(R"({"op":"playFrom","i":2})");
		check(ok(), "play from row 3, confirmed: accepted");
		const auto active = [&] { return r.desk->global(static_cast<uint8_t>(std::max(0, r.machineGlobal) & 7)); };
		for(int i = 0; i < 1500 && !playing(); ++i)
			r.run(10);
		check(active() && active()->transportIn == 1, "the confirmed question set TRANSPORT ACCEPT in the active global");
		r.run(400);
		const int seen = pageRow();
		const auto machineDoc = lastMachine(r);
		const auto* song = machineDoc.isObject() ? machineDoc.find("song") : nullptr;
		std::printf("  playing from row %d (page), step %d\n", seen + 1, r.tel.step.load() + 1);
		check(seen == 2 && playing() && song && song->find("songMode")->asBool(), "it plays the last song from row 3 in SONG mode, by itself after the question");
		// 0.6 e2e (mm-song-play-from): from another row while it plays (MIDI Stop, then the song position and Continue)
		r.msg(R"({"op":"playFrom","i":1})");
		check(ok(), "play from row 2 while playing: accepted");
		int fromTwo = -1;
		for(int i = 0; i < 300 && fromTwo != 1; ++i)
		{
			r.run(10);
			if(playing())
				fromTwo = pageRow();
		}
		std::printf("  from row 2 while playing: row %d, playing %d\n", fromTwo + 1, playing());
		check(fromTwo == 1 && playing(), "play from row 2 while playing: it plays from row 2");

		// panic while it plays: STOP (twice) with All Notes Off on the track channels
		r.msg(R"({"op":"panic"})");
		r.run(600);
		check(ok() && !playing(), "panic: it stops");

		// the nudge
		const int base = r.tel.tempo.load();
		r.msg(R"({"op":"nudge","pct":10})");
		r.run(400);
		const int up = r.tel.tempo.load();
		r.msg(R"({"op":"nudge","pct":0})");
		r.run(400);
		std::printf("  tempo %.2f, nudged %.2f, back %.2f BPM\n", base / 24.0, up / 24.0, r.tel.tempo.load() / 24.0);
		check(std::abs(up - static_cast<int>(std::lround(base * 1.1))) <= 1 && r.tel.tempo.load() == base, "nudge +10 %: faster while held, back at the release");
	}

	// B-213 (the journey mm-song-play-from): "play from row 2" while row 3 plays, many times, asked at every point of a
	// step. Two rows are read: the one the machine plays (its RAM byte and the pattern's notes follow it) and the one the
	// page is told. SONGPOS_RUNS (15), SONGPOS_TRACE=1: each run's times.
	void songPosition(const Bytes& _rom)
	{
		std::puts("songpos: play from another row while a row plays");
		const char* runsEnv = std::getenv("SONGPOS_RUNS");
		const int runs = runsEnv ? std::atoi(runsEnv) : 15;
		const bool trace = std::getenv("SONGPOS_TRACE") != nullptr;
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		const auto told = [&](const char* _key) -> int
		{
			for(auto it = r.page.rbegin(); it != r.page.rend(); ++it)
				if(it->find("type")->asString() == "telemetry")
				{
					const auto* v = it->find(_key);
					return !v ? -1 : v->isNumber() ? static_cast<int>(v->asNumber()) : v->isBool() ? v->asBool() : -1;
				}
			return -1;
		};
		auto s = *r.desk->song(r.lastSong());
		const auto row = [&](const size_t _i, const uint8_t _pattern, const uint8_t _repeats)
		{
			auto& b = s.rows[_i].bytes;
			b = {};
			b[ed::mmSongRow::g_pattern] = _pattern;
			b[ed::mmSongRow::g_repeats] = _repeats;
			b[ed::mmSongRow::g_length] = _pattern < 0xfe ? 32 : 0;
			b[ed::mmSongRow::g_tempo] = b[ed::mmSongRow::g_tempo + 1] = 0xff;
		};
		row(0, 1, 0); row(1, 2, 3); row(2, 3, 3); row(3, 4, 0); row(4, ed::MmSong::g_end, 0);
		const auto writeSong = [&] { r.msg(R"({"op":"set","kind":"song","doc":)" + ed::json::write(ed::mmSongToJson(s)) + "}"); };
		writeSong();
		r.run(1500);
		r.msg(R"({"op":"loadSong","s":)" + std::to_string(r.lastSong()) + "}");
		r.run(1500);
		r.msgConfirmed(R"({"op":"playFrom","i":2})");
		for(int i = 0; i < 1500 && told("playing") != 1; ++i)
			r.run(10);
		check(told("playing") == 1, "it plays from row 3 after the question");

		if(const char* fine = std::getenv("SONGPOS_FINE"))
			r.stepMs = std::atoi(fine);
		std::string last;
		double t0 = 0, continued = -1;
		std::string log;
		if(trace)
			r.onStep = [&]
			{
				char c[64];
				std::snprintf(c, sizeof c, "run%d row%d step%d", r.tel.running.load(), r.tel.songRow.load() + 1, r.tel.step.load() + 1);
				if(last != c && r.ms() - t0 < 500)
					log += " [" + std::to_string(static_cast<int>(r.ms() - t0)) + ": " + c + "]";
				last = c;
			};
		if(const char* tick = std::getenv("SONGPOS_TICK"))
			r.tickMs = std::atof(tick);
		r.midiTap = [&](const Bytes& _b)
		{
			char c[48];
			std::snprintf(c, sizeof c, " %s@%.0f", _b[0] == 0xfc ? "stop" : _b[0] == 0xf2 ? "position" : _b[0] == 0xfb ? "continue" : "other", r.ms() - t0);
			if(_b[0] == 0xfc || _b[0] == 0xf2 || _b[0] == 0xfb)
				log += c;
			if(_b[0] == 0xfb)
				continued = r.ms();
		};
		const char* names[] = {"while it plays", "from PATTERN mode", "after an edit of the song", "right after the TRANSPORT question", "in the first steps after a start", "after a moment without a look"};
		const char* only = std::getenv("SONGPOS_KIND");
		for(int kind = 0; kind < 6; ++kind)
		{
			if(only && std::atoi(only) != kind)
				continue;
			int machineWrong = 0, pageWrong = 0;
			for(int n = 0; n < runs; ++n)
			{
				// row 3 plays, for a time that walks through the step (125 ms at 120 BPM) and through the first steps
				if(kind == 1)
				{
					r.msg(R"({"op":"stop"})"); r.run(300);
					r.msg(R"({"op":"stop"})"); r.run(300);
					r.msg(R"({"op":"seqMode","song":false})"); r.run(500);
					r.msg(R"({"op":"play"})"); r.run(300);
				}
				else if(kind == 3)
				{
					// as the journey: TRANSPORT IGNORE, the question confirmed, row 3 plays by itself, then at once row 2
					r.msg(R"({"op":"stop"})"); r.run(300);
					r.msg(R"({"op":"stop"})"); r.run(300);
					r.msg(R"({"op":"seqMode","song":false})"); r.run(500);
					r.msg(R"({"op":"globalMidi","transportIn":false,"force":true})");
					const auto active = [&] { return r.desk->global(static_cast<uint8_t>(std::max(0, r.machineGlobal) & 7)); };
					for(int i = 0; i < 1000 && !(active() && active()->transportIn == 0); ++i)
						r.run(10);
					r.run(4000);
					r.msg(R"({"op":"seqMode","song":true})"); r.run(200);
					r.msgConfirmed(R"({"op":"playFrom","i":2})");
					for(int i = 0; i < 1500 && !(told("playing") == 1 && told("songRow") == 2); ++i)
						r.run(10);
				}
				else if(kind >= 4)
				{
					// stopped for a while, row 3 starts, and row 2 is asked for before two steps have passed
					r.msg(R"({"op":"stop"})"); r.run(300);
					r.msg(R"({"op":"stop"})"); r.run(900);
					log.clear();
					r.msg(R"({"op":"playFrom","i":2})");
					// Continue from a stop: the steps move and the running flag stays 0 (measured), so the step says it plays
					const int from = r.tel.step.load();
					for(int i = 0; i < 300 && !(r.tel.songRow.load() == 2 && r.tel.step.load() != from); ++i)
						r.run(10);
					if(kind == 5)
					{
						r.run(800);
						r.lookAway(300);	// the page was busy: the desk missed a step
					}
				}
				else
				{
					r.msg(R"({"op":"playFrom","i":2})");
					for(int i = 0; i < 300 && !(told("playing") == 1 && told("songRow") == 2); ++i)
						r.run(10);
				}
				r.run(kind >= 4 ? 1 + (n * 7) % 260 : 20 + (n * 37) % 600);
				if(kind == 2)
				{
					s.rows[0].bytes[ed::mmSongRow::g_length] = static_cast<uint8_t>(n & 1 ? 32 : 16);
					writeSong();
					r.run(1200);
				}
				const int stepBefore = r.tel.step.load();
				t0 = r.ms();
				log.clear();
				continued = -1;
				r.msg(R"({"op":"playFrom","i":1})");
				double stopped = -1, again = -1;
				int machineRow = -1, pageRow = -1;
				for(int i = 0; i < 2000 && (continued < 0 || r.ms() - continued < 1500); ++i)
				{
					r.run(10);
					const bool runs2 = r.tel.running.load() == 1;	// 0 after a start by Continue
					if(stopped < 0 && !runs2)
						stopped = r.ms() - t0;
					if(stopped >= 0 && again < 0 && runs2)
						again = r.ms() - t0;
				}
				const int stepLate = r.tel.step.load();
				r.run(200);	// it plays: the step moves
				machineRow = r.tel.songRow.load();
				pageRow = told("songRow");
				// a step is 125 ms at 120 BPM: a later step than the time since Continue allows is a start in the middle of the row
				const int latest = continued < 0 ? -1 : static_cast<int>((r.ms() - continued) / 125) + 1;
				const bool mw = machineRow != 1 || r.tel.step.load() == stepLate || r.tel.step.load() > latest, pw = pageRow != 1 || told("playing") != 1;
				machineWrong += mw;
				pageWrong += pw;
				if(trace || mw || pw)
					std::printf("    %s run %d: asked at step %d;%s; stopped@%.0f, plays@%.0f; then the machine plays row %d step %d, the page is told row %d\n",
						names[kind], n, stepBefore + 1, log.c_str(), stopped, again, machineRow + 1, r.tel.step.load() + 1, pageRow + 1);
			}
			std::printf("  %s: %d runs, the machine wrong %d, the page wrong %d\n", names[kind], runs, machineWrong, pageWrong);
			check(machineWrong == 0, std::string("play from row 2, ") + names[kind] + ": the machine plays row 2 every time");
			check(pageWrong == 0, std::string("play from row 2, ") + names[kind] + ": the page is told row 2 every time");
		}
		r.midiTap = nullptr;
	}

	void songRowPlayhead(const Bytes& _rom)
	{
		std::puts("song row: the Song page's playhead");
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		auto s = *r.desk->song(r.lastSong());
		const auto row = [&](const size_t _i, const uint8_t _pattern, const uint8_t _repeats, const uint8_t _target = 0)
		{
			auto& b = s.rows[_i].bytes;
			b = {};
			b[ed::mmSongRow::g_pattern] = _pattern;
			b[ed::mmSongRow::g_repeats] = _repeats;
			b[ed::mmSongRow::g_target] = _target;
			b[ed::mmSongRow::g_length] = _pattern < 0xfe ? 8 : 0;
			b[ed::mmSongRow::g_tempo] = b[ed::mmSongRow::g_tempo + 1] = 0xff;
		};
		row(0, 1, 0); row(1, 2, 1); row(2, 3, 0); row(3, ed::MmSong::g_loop, 0, 1); row(4, ed::MmSong::g_end, 0);
		r.msg(R"({"op":"set","kind":"song","doc":)" + ed::json::write(ed::mmSongToJson(s)) + "}");
		r.run(1500);
		check(r.desk->song(r.lastSong()) && r.desk->song(r.lastSong())->rows[1].bytes[0] == 2, "the last song written and read back");
		if(const auto back = r.desk->song(r.lastSong()))
			for(size_t i = 0; i < 5; ++i)
				std::printf("  row %zu read back: %02x %02x %02x %02x .. length %d\n", i + 1, back->rows[i].bytes[0], back->rows[i].bytes[1], back->rows[i].bytes[2],
					back->rows[i].bytes[3], back->rows[i].bytes[ed::mmSongRow::g_length]);
		r.msg(R"({"op":"loadSong","s":)" + std::to_string(r.lastSong()) + "}");
		r.run(1500);
		r.msg(R"({"op":"seqMode","song":true})");
		r.run(1500);
		r.msg(R"({"op":"play"})");
		std::vector<int> rows, patterns, lateRows, steps;
		int last = -1;
		// MM-271: the song's played steps the page is told (the EDIT SONG header's bars and beats)
		const auto pageSteps = [&]
		{
			for(auto it = r.page.rbegin(); it != r.page.rend(); ++it)
				if(it->find("type")->asString() == "telemetry")
				{
					const auto* ss = it->find("songSteps");
					return ss && ss->isNumber() ? static_cast<int>(ss->asNumber()) : -1;
				}
			return -1;
		};
		const auto pageRow = [&]
		{
			for(auto it = r.page.rbegin(); it != r.page.rend(); ++it)
				if(it->find("type")->asString() == "telemetry")
				{
					const auto* sr = it->find("songRow");
					return sr && sr->isNumber() ? static_cast<int>(sr->asNumber()) : -1;
				}
			return -1;
		};
		for(int i = 0; i < 6000 && rows.size() < 10; ++i)
		{
			r.run(5);
			const int st = r.tel.step.load();
			if(st == 7 && last != 7 && !rows.empty())
				lateRows.push_back(pageRow());
			if(st == 3 && last != 3)
			{
				rows.push_back(pageRow());
				steps.push_back(pageSteps());
				const auto reply = ed::parseMmStatusResponse(r.m.request(ed::mmStatusRequest(ed::MmStatus::Pattern), 0x72));
				patterns.push_back(reply ? reply->value : -1);
			}
			last = st;
		}
		std::string seen;
		bool match = rows.size() == 10, twice = false, back = false;
		for(size_t k = 0; k < rows.size(); ++k)
		{
			seen += " " + std::to_string(rows[k] + 1) + "(" + std::to_string(patterns[k]) + ")";
			match = match && rows[k] >= 0 && rows[k] < 3 && s.rows[static_cast<size_t>(rows[k])].bytes[0] == patterns[k];
			twice = twice || (k && rows[k] == rows[k - 1]);
			back = back || (k && rows[k] < rows[k - 1]);
		}
		std::printf("  rows (one-based) at each pass, with the pattern the machine reports (0-based):%s\n", seen.c_str());
		check(match, "the row the page is told is the row whose pattern plays, at every pass");
		check(twice && back, "a row with a repeat shows twice, and the loop goes back");
		bool late = !lateRows.empty();
		for(size_t k = 0; k < lateRows.size() && k < rows.size(); ++k)
			late = late && lateRows[k] == rows[k];
		check(late, "at the last step of each pass the page is still told that pass's row");
		// every pass is 8 steps, sampled at its fourth: the played steps grow by 8 a pass, through the repeat and the loop
		std::string counts;
		bool counting = steps.size() >= 2 && steps[0] >= 0;
		for(size_t k = 0; k < steps.size(); ++k)
		{
			counts += " " + std::to_string(steps[k]);
			counting = counting && (k == 0 || steps[k] - steps[k - 1] == 8);
		}
		std::printf("  the song's played steps at each pass:%s\n", counts.c_str());
		check(counting, "the page is told the song's played steps: 8 more every pass of 8 steps (MM-271)");
		r.msg(R"({"op":"stop"})");
		r.run(600);
		// 0.3.5: an edit of the machine's song is heard without LOAD SONG by hand. Stopped in SONG mode: row 1 becomes
		// A06; once the dump has landed (SYSEX RECV) the desk loads the song again (MmMachine::pumpSongReload).
		{
			r.msg(R"({"op":"stop"})");	// STOP twice: the song from its first row
			r.run(600);
			const auto reloadNeeded = [&] { const auto d = lastMachine(r); const auto* s = d.isObject() ? d.find("song") : nullptr; const auto* n = s ? s->find("reloadNeeded") : nullptr; return n && n->isBool() && n->asBool(); };
			row(0, 5, 0);
			r.msg(R"({"op":"set","kind":"song","doc":)" + ed::json::write(ed::mmSongToJson(s)) + "}");
			bool needed = false;
			for(int i = 0; i < 100 && !needed; ++i) { r.run(20); needed = reloadNeeded(); }
			bool reloaded = false;
			// B-202: the desk loads it once SYSEX RECV has left the panel alone for 3 s (pumpSongReload)
			for(int i = 0; i < 800 && !reloaded; ++i) { r.run(25); reloaded = !reloadNeeded(); }
			check(needed && reloaded, "stopped in SONG mode: the edited song is loaded again by the desk (LOAD SONG)");
			r.msg(R"({"op":"play"})");
			// the Monomachine goes on from the row where it stopped (STOP and LOAD SONG keep its place, measured): the
			// edited first row is heard when the song comes round to it
			int first = -1, last = -1;
			std::string seen;
			for(int i = 0; i < 8000 && first < 0; ++i)
			{
				r.run(5);
				const int st = r.tel.step.load();
				if(st == 3 && last != 3 && seen.size() < 200)
					seen += " " + std::to_string(r.tel.running.load()) + ":" + std::to_string(pageRow());
				if(st == 3 && last != 3 && pageRow() == 0)
				{
					const auto reply = ed::parseMmStatusResponse(r.m.request(ed::mmStatusRequest(ed::MmStatus::Pattern), 0x72));
					first = reply ? reply->value : -2;
				}
				last = st;
			}
			std::printf("  after the edit, the song's first row plays pattern %d (0-based); running:row at each pass%s\n", first, seen.c_str());
			check(first == 5, "and the edited row (A06) is heard, without LOAD SONG by hand");
			r.msg(R"({"op":"stop"})");
			r.run(600);
		}
		r.msg(R"({"op":"seqMode","song":false})");
		r.run(1000);
	}

	// B-038: a LOOP row goes back to the row it names. A song of four one-pass rows (patterns 1 to 4, 8 steps each) and a
	// LOOP row at the end, target 2, 1 and 0 in turn (0-based; infinite count): the patterns the machine reports at each
	// pass are the rows from the target on, round and round.
	void songLoopTarget(const Bytes& _rom)
	{
		std::puts("song loop: a LOOP row returns to the row it names (B-038)");
		for(const uint8_t target : {2, 1, 0})
		{
			Rig r(_rom);
			r.msg(R"({"op":"ready"})");
			r.desk->setProbe(mmDesk::Desk::Probe::Running);
			r.run(600);
			r.loadAll();
			auto s = *r.desk->song(r.lastSong());
			const auto row = [&](const size_t _i, const uint8_t _pattern, const uint8_t _target = 0)
			{
				auto& b = s.rows[_i].bytes;
				b = {};
				b[ed::mmSongRow::g_pattern] = _pattern;
				b[ed::mmSongRow::g_target] = _target;
				b[ed::mmSongRow::g_length] = _pattern < 0xfe ? 8 : 0;
				b[ed::mmSongRow::g_tempo] = b[ed::mmSongRow::g_tempo + 1] = 0xff;
			};
			row(0, 1); row(1, 2); row(2, 3); row(3, 4); row(4, ed::MmSong::g_loop, target); row(5, ed::MmSong::g_end);
			r.msg(R"({"op":"set","kind":"song","doc":)" + ed::json::write(ed::mmSongToJson(s)) + "}");
			r.run(1500);
			const auto back = r.desk->song(r.lastSong());
			check(back && back->rows[4].bytes[ed::mmSongRow::g_target] == target, "the loop's target reads back from the machine");
			r.msg(R"({"op":"loadSong","s":)" + std::to_string(r.lastSong()) + "}");
			r.run(1500);
			r.msg(R"({"op":"seqMode","song":true})");
			r.run(1500);
			r.msg(R"({"op":"play"})");
			std::vector<int> patterns;
			int last = -1;
			for(int i = 0; i < 8000 && patterns.size() < 9; ++i)
			{
				r.run(5);
				const int st = r.tel.step.load();
				if(st == 3 && last != 3)
				{
					const auto reply = ed::parseMmStatusResponse(r.m.request(ed::mmStatusRequest(ed::MmStatus::Pattern), 0x72));
					patterns.push_back(reply ? reply->value : -1);
				}
				last = st;
			}
			// the rows play 1 2 3 4, then the body from the target round again
			std::vector<int> want{1, 2, 3, 4};
			while(want.size() < 9)
				for(int k = target; k < 4 && want.size() < 9; ++k)
					want.push_back(k + 1);
			std::string seen;
			for(const int p : patterns)
				seen += " " + std::to_string(p);
			std::printf("  target %d: patterns (0-based) at each pass:%s\n", target, seen.c_str());
			check(patterns == want, "the machine plays the rows from the loop's target on, round and round (target " + std::to_string(target) + ")");
			r.msg(R"({"op":"stop"})");
			r.run(600);
			r.msg(R"({"op":"seqMode","song":false})");
			r.run(1000);
		}
	}

	// B-122 (Discord 2026-10-12): "the reset pattern often loads another one". Picking a pattern again (the current one, stopped
	// and playing, and back to the current one after another was queued) on the firmware: which pattern plays after.
	void reselect(const Bytes& _rom)
	{
		std::puts("reselect: picking the current pattern again keeps it");
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		r.run(1000);
		const auto pick = [&](const int _p, const bool _now = false)
		{
			r.msgConfirmed(R"({"op":"select","p":)" + std::to_string(_p) + (_now ? R"(,"now":true})" : "}"));
		};
		const auto status = [&] { return "plays " + std::to_string(r.desk->currentPattern()); };
		for(const int p : {1, 3, 70})
		{
			pick(p);
			r.run(1500);
			check(r.desk->currentPattern() == p, "stopped: pick " + std::to_string(p) + ": " + status());
			pick(p);
			r.run(1500);
			check(r.desk->currentPattern() == p, "stopped: pick " + std::to_string(p) + " again: " + status());
			r.msg(R"({"op":"play"})");
			r.run(1000);
			pick(p);
			r.run(5000);
			check(r.desk->currentPattern() == p, "playing: pick " + std::to_string(p) + " again: " + status());
			pick(p + 1);
			r.run(200);
			pick(p);
			r.run(6000);
			check(r.desk->currentPattern() == p, "playing: pick " + std::to_string(p + 1) + ", then " + std::to_string(p) + " before the end: " + status());
			pick(p, true);
			r.run(3000);
			check(r.desk->currentPattern() == p, "playing: switch now to " + std::to_string(p) + ": " + status());
			r.msg(R"({"op":"stop"})");
			r.run(1500);
			check(r.desk->currentPattern() == p, "stopped: " + status());
		}
	}

	// B-121 (Discord 2026-10-13, Ableton): a track kept playing after the host's transport stopped until a note was
	// played on it. In a DAW the machine follows the host (followHost); a note the host played into a track, whose note
	// off does not come (the host sends none at its stop, or it is lost), keeps sounding after the host's Stop. The
	// plug-in's Stop is synthLib::hostStopEvents: MIDI Stop alone (as before) leaves the note playing; with All Notes Off
	// on every channel (the Monomachine plug-in since B-121) the note ends and the sequencer stays stopped.
	void hostStop(const Bytes& _rom)
	{
		std::puts("hoststop: the host's Stop lets go of a held note (B-121)");
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		r.run(1000);
		r.msg(R"({"op":"followHost"})");
		r.run(6000);
		const auto gl = r.desk->global(static_cast<uint8_t>(r.desk->currentGlobal()));
		require(gl.has_value() && gl->tempoSync == 1 && gl->transportIn == 1, "followHost: CLOCK IN and TRANSPORT IN");
		const auto ch = ed::mmTrackChannel(*gl, 0);
		require(ch.has_value(), "T1 has a MIDI channel");
		// T1 a plain voice held to its NOTE OFF (as the perform section's): GND-SIN, AMP HOLD 0 DEC 127, VOL 60, level 48
		const auto k = std::to_string(r.desk->currentKit());
		r.msg("{\"op\":\"clearSound\",\"g\":30001,\"k\":" + k + ",\"t\":0}");
		r.run(400);
		r.msg("{\"op\":\"params\",\"g\":30002,\"k\":" + k + ",\"values\":[[0,1,1,0],[0,1,2,127],[0,1,3,8],[0,1,5,60]]}");
		r.msg("{\"op\":\"level\",\"g\":30003,\"k\":" + k + ",\"t\":0,\"v\":48}");
		r.run(4000);
		const auto host = [&](const uint8_t _a, const uint8_t _b = 0, const uint8_t _c = 0)
		{
			synthLib::SMidiEvent e(synthLib::MidiEventSource::Host, _a, _b, _c);
			r.m.hardware().sendMidi(e);
		};
		// the host plays: Start and its clock at 120 BPM, a note into T1 held; then its Stop (_notesOff: B-121's)
		const auto playThenStop = [&](const bool _notesOff, const char* _what)
		{
			host(0xfa);
			const double every = 60000.0 / 120 / 24;
			double t = 0;
			for(; t < 600; t += every) { host(0xf8); r.run(every); }
			host(static_cast<uint8_t>(0x90 | *ch), 60, 100);
			for(; t < 1600; t += every) { host(0xf8); r.run(every); }
			const double playing = r.rms(300);
			const int step = r.tel.step.load();
			synthLib::hostStopEvents(_notesOff, [&](const uint8_t _a, const uint8_t _b, const uint8_t _c) { host(_a, _b, _c); });
			r.run(1500);
			const double after = r.rms(300);
			const int step2 = r.tel.step.load();
			r.run(500);
			std::printf("    %s: playing rms %.4f, 1.5 s after the Stop %.4f; step %d, %d, %d\n", _what, playing, after, step, step2, r.tel.step.load());
			// the note's own off, so the next case starts quiet
			host(static_cast<uint8_t>(0x80 | *ch), 60, 0);
			r.run(1500);
			return std::pair<double, double>{playing, after};
		};
		const auto [p0, a0] = playThenStop(false, "MIDI Stop alone (before B-121)");
		check(p0 > 1e-3, "the rig: the held note sounds while the host plays");
		check(a0 > 0.25 * p0, "before B-121: MIDI Stop alone leaves the held note sounding (the report)");
		const auto [p1, a1] = playThenStop(true, "hostStopEvents with All Notes Off (B-121)");
		check(p1 > 1e-3, "the held note sounds again while the host plays");
		check(a1 < 0.05 * p1, "the host's Stop lets go of the held note (rms " + std::to_string(a1) + " of " + std::to_string(p1) + ")");
		const int s0 = r.tel.step.load();
		r.run(1000);
		check(r.tel.step.load() == s0, "and the sequencer stays stopped");
	}

	// B-210 (Discord 2026-11-09, Ableton Live 12, the machine following the host, SONG mode): after the host's Play and Stop
	// a LOAD SONG was not taken (the page said it was), and the host's Play went on with the old song from its row; LOAD
	// SONG (0x6C) sent from the DAW the same; the editor's STOP key once made it work again. The host's Stop is MIDI Stop
	// (synthLib::hostStopEvents), on the Monomachine a pause (PROBES-manual-gaps.md P1, P1b). The plug-in's MM session now
	// calls Desk::onHostStop after the host's Stop (or a MIDI Stop from the host's MIDI in): the panel's STOP. This drives
	// the desk on the firmware as the session does: the cause first (MIDI Stop alone, twice), then the fix, the host's Play
	// after it (Start: the new song's row 1; the song position and Continue: the row that holds it), 0x6C from the host,
	// a MIDI Stop from the host while it plays, and LOAD SONG refused while the editor paused it.
	void hostStopSong(const Bytes& _rom)
	{
		std::puts("hoststopsong: LOAD SONG after the host's Stop (B-210)");
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		r.run(1000);
		r.msg(R"({"op":"followHost"})");
		r.run(6000);
		const auto gl = r.desk->global(static_cast<uint8_t>(r.desk->currentGlobal()));
		require(gl.has_value() && gl->tempoSync == 1 && gl->transportIn == 1, "followHost: CLOCK IN and TRANSPORT IN");
		// songs A and B, the OS's last two (23 and 24 on OS 1.32B): four rows of 16 steps each (patterns 1-4 and 9-12), then END
		const int songA = r.lastSong() - 1, songB = r.lastSong();
		const auto writeSong = [&](const uint8_t _slot, const uint8_t _firstPattern)
		{
			auto s = *r.desk->song(_slot);
			for(size_t i = 0; i < 5; ++i)
			{
				auto& b = s.rows[i].bytes;
				b = {};
				b[ed::mmSongRow::g_pattern] = i < 4 ? static_cast<uint8_t>(_firstPattern + i) : ed::MmSong::g_end;
				b[ed::mmSongRow::g_length] = i < 4 ? 16 : 0;
				b[ed::mmSongRow::g_tempo] = b[ed::mmSongRow::g_tempo + 1] = 0xff;
			}
			r.msg(R"({"op":"set","kind":"song","doc":)" + ed::json::write(ed::mmSongToJson(s)) + "}");
			r.run(1500);
			check(r.desk->song(_slot) && r.desk->song(_slot)->rows[3].bytes[0] == _firstPattern + 3, "song " + std::to_string(_slot + 1) + " written and read back");
		};
		writeSong(static_cast<uint8_t>(songA), 0);
		writeSong(static_cast<uint8_t>(songB), 8);
		const auto loadSong = [&](const int _s)
		{
			r.msg("{\"op\":\"loadSong\",\"s\":" + std::to_string(_s) + "}");
			r.run(1500);
		};
		loadSong(songA);
		check(r.desk->currentSong() == songA, "LOAD SONG A while stopped (the rig)");
		r.msg(R"({"op":"seqMode","song":true})");
		r.run(1500);

		const auto host = [&](const uint8_t _a, const uint8_t _b = 0, const uint8_t _c = 0)
		{
			synthLib::SMidiEvent e(synthLib::MidiEventSource::Host, _a, _b, _c);
			r.m.hardware().sendMidi(e);
		};
		const double every = 60000.0 / 120 / 24;	// the host's clock at 120 BPM: a step (a sixteenth) is 125 ms
		const auto clocks = [&](const double _ms) { for(double t = 0; t < _ms; t += every) { host(0xf8); r.run(every); } };
		// the host's Play as synthLib::MidiClock sends it: Start at the song's start, else the song position and Continue
		const auto hostPlay = [&](const int _sixteenths, const double _ms)
		{
			if(_sixteenths == 0)
				host(0xfa);
			else
			{
				host(0xf2, static_cast<uint8_t>(_sixteenths & 127), static_cast<uint8_t>(_sixteenths >> 7));
				host(0xfb);
			}
			clocks(_ms);
		};
		const auto hostStop = [&]
		{
			synthLib::hostStopEvents(true, [&](const uint8_t _a, const uint8_t _b, const uint8_t _c) { host(_a, _b, _c); });
		};
		const auto moving = [&]
		{
			const int a = r.tel.step.load();
			clocks(400);
			return r.tel.step.load() != a;
		};
		const auto row = [&] { return static_cast<int>(r.tel.songRow.load()); };
		const auto ok = [&] { const auto v = r.lastResult(); return v.isObject() && v.find("ok")->asBool(); };

		// 1. The report: the host plays song A and stops (MIDI Stop alone, the plug-in before B-210). LOAD SONG B is not
		// taken, also after a second MIDI Stop (the "Stop twice" a DAW user might try)
		hostPlay(0, 1000);
		std::printf("  host plays song A: row %d, step %d\n", row() + 1, r.tel.step.load() + 1);
		check(r.tel.step.load() > 4 && row() == 0, "the host's Start plays song A, row 1");
		hostStop();
		r.run(800);
		const int held = r.tel.step.load();
		host(0xfc);
		r.run(300);
		loadSong(songB);
		const int kept = r.desk->currentSong();
		std::printf("  after the host's Stop (MIDI Stop, twice): step %d held (now %d), LOAD SONG B -> the machine's song %d\n", held + 1,
			r.tel.step.load() + 1, kept + 1);
		check(r.tel.step.load() == held, "MIDI Stop holds the step (a pause, not a stop)");
		// measured on CI (run 42628062025): this rig's paused machine DID take LOAD SONG (song B) and the Continue played it from
		// the song position's row, so the report's cause is not reproduced here: a measurement, not a check
		std::printf("  MEASURE paused by MIDI Stop, LOAD SONG B taken: %s\n", kept == songB ? "yes" : "no");
		// and the host's Play as the plug-in sent it before B-210 (the song position and Continue): the old song goes on
		hostPlay(16, 600);
		std::printf("  the host's Play (SPP 16 + Continue) after it: song %d row %d step %d\n", r.desk->currentSong() + 1, row() + 1, r.tel.step.load() + 1);
		std::printf("  MEASURE the host's Play after the pause plays song %d (the old one: %s)\n", r.desk->currentSong() + 1,
			r.desk->currentSong() == songA ? "yes" : "no");
		hostStop();
		r.run(800);
		// the user's way out: the editor's STOP key (the panel's STOP)
		r.msg(R"({"op":"stop"})");
		r.run(800);
		std::printf("  after the editor's STOP: the machine's song %d\n", r.desk->currentSong() + 1);
		loadSong(songA);
		check(r.desk->currentSong() == songA, "after the panel's STOP LOAD SONG is taken again (the user's way out)");

		// 2. The fix: the host plays into row 2 and stops, then what the plug-in's session does (Desk::onHostStop: the panel's
		// STOP); the page's LOAD SONG
		hostPlay(0, 2600);
		const int stoppedRow = row();
		std::printf("  host plays song A to row %d step %d, then stops\n", stoppedRow + 1, r.tel.step.load() + 1);
		check(r.desk->machine().playing() && stoppedRow == 1, "the host plays song A into row 2");
		hostStop();
		const auto keysBefore = r.keysPressed.size();
		r.desk->onHostStop();
		r.run(800);
		check(std::count(r.keysPressed.begin() + static_cast<std::ptrdiff_t>(keysBefore), r.keysPressed.end(), mmDesk::Key::Stop) == 1,
			"onHostStop presses the panel's STOP");
		loadSong(songB);
		check(ok() && r.desk->currentSong() == songB, "after the host's Stop LOAD SONG B is taken (the machine's song " + std::to_string(r.desk->currentSong() + 1) + ")");
		// the host's Play after its Stop, wherever the host stands: Start (synthLib::Plugin::hostPlayStartsAfterStop, on for
		// the Monomachine), the NEW song from row 1, not the old song's row 2
		hostPlay(0, 1000);
		std::printf("  host plays again: song %d row %d step %d (pattern %d)\n", r.desk->currentSong() + 1, row() + 1, r.tel.step.load() + 1,
			r.machinePattern + 1);
		check(r.desk->currentSong() == songB && row() == 0 && moving(), "the host's Play after it plays the new song B from row 1 (stopped in row "
			+ std::to_string(stoppedRow + 1) + " of song A)");

		// 3. LOAD SONG (0x6C) from the DAW after the host's Stop, through the host's MIDI in: song A
		hostStop();
		r.desk->onHostStop();
		r.run(800);
		{
			synthLib::SMidiEvent e(synthLib::MidiEventSource::Host);
			const auto load = ed::mmLoadSong(static_cast<uint8_t>(songA));
			e.sysex.assign(load.begin(), load.end());
			r.m.hardware().sendMidi(e);
		}
		for(int i = 0; i < 40 && r.desk->currentSong() != songA; ++i)
			r.run(100);
		check(r.desk->currentSong() == songA, "LOAD SONG (0x6C) from the host after its Stop: song A (status " + std::to_string(r.desk->currentSong() + 1) + ")");
		hostPlay(0, 1000);
		check(row() == 0 && moving(), "and the host's Play plays song A from row 1");

		// 4. A MIDI Stop alone from the DAW (its MIDI in) while the host's clock runs (the plug-in counts it, the session calls
		// onHostStop): the machine is stopped, not paused: LOAD SONG is taken, the clock alone does not start it
		host(0xfc);
		r.desk->onHostStop();
		clocks(800);
		check(!r.desk->machine().playing(), "a MIDI Stop from the DAW, then the panel's STOP: it stops while the clock goes on");
		loadSong(songB);
		check(r.desk->currentSong() == songB, "LOAD SONG B after the DAW's MIDI Stop alone (truly stopped)");

		// 5. Paused by the editor (pause: the panel's PLAY) is not stopped: LOAD SONG is refused with what to do
		hostStop();
		r.desk->onHostStop();
		r.run(800);
		hostPlay(0, 1000);
		r.msg(R"({"op":"pause"})");
		clocks(600);
		const int pausedAt = r.tel.step.load();
		clocks(400);
		std::printf("  paused at step %d, 400 ms later %d (the host's clock running)\n", pausedAt + 1, r.tel.step.load() + 1);
		r.msg(R"({"op":"loadSong","s":)" + std::to_string(songA) + "}");
		std::printf("  loadSong while paused: %s\n", ed::json::write(r.lastResult()).c_str());
		check(!ok(), "LOAD SONG while paused is refused (press STOP)");
		r.msg(R"({"op":"stop"})");
		clocks(800);
		loadSong(songA);
		check(ok() && r.desk->currentSong() == songA, "after STOP it is taken");
		hostStop();
		r.desk->onHostStop();
		r.run(800);

		// 6. TRANSPORT IN = IGNORE: the machine took no MIDI Stop and runs on: the host's Stop presses nothing
		auto ignore = *r.desk->global(static_cast<uint8_t>(r.desk->currentGlobal()));
		ignore.transportIn = 0;
		const auto before = r.keysPressed.size();
		{
			// the desk's own view of the active global, without sending it: onHostStop reads the documents
			r.msg(R"({"op":"set","kind":"global","doc":)" + ed::json::write(ed::mmGlobalToJson(ignore)) + "}");
			r.run(4000);
		}
		const auto gi = r.desk->global(static_cast<uint8_t>(r.desk->currentGlobal()));
		if(gi && gi->transportIn == 0)
		{
			const auto stops = [&] { return std::count(r.keysPressed.begin(), r.keysPressed.end(), mmDesk::Key::Stop); };
			const auto k0 = stops();
			r.desk->onHostStop();
			r.run(300);
			check(stops() == k0, "TRANSPORT IN IGNORE: the host's Stop presses no STOP");
		}
		else
			std::printf("  TRANSPORT IN IGNORE was not read back (%zu keys meanwhile): case skipped\n", r.keysPressed.size() - before);
	}

	void hostClock(const Bytes& _rom)
	{
		std::puts("host clock");
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		r.run(1000);
		const auto g = r.desk->global(static_cast<uint8_t>(r.desk->currentGlobal()));
		std::printf("  global %d: tempo %.1f\n", r.desk->currentGlobal(), r.readTelemetry().tempo / 24.0);
		const int steps = clockedSteps(r, 100, 4);
		std::printf("  as booted: %.2f steps/s with a 100 BPM clock (the clock: %.2f)\n", steps / 4.0, 100.0 / 60 * 4);
		check(steps == 0, "as booted the machine ignores the host's Start and clock");
		// in a DAW the session sends followHost: CLOCK IN on the active global, without an undo step
		r.msg(R"({"op":"followHost"})");
		std::printf("  followHost: %s\n", r.lastResult().find("note")->asString().c_str());
		r.run(6000);
		const auto g2 = r.desk->global(static_cast<uint8_t>(r.desk->currentGlobal()));
		check(g2 && g2->tempoSync == 1 && g2->transportIn == 1, "followHost sets GLOBAL › MIDI SYNC CLOCK IN and TRANSPORT IN, read back");
		check(r.desk->coreState().history().size() == 0, "without an undo step");
		// following the clock, the step rate scales with it (the pattern's own speed, 1X..3/2X, on top)
		const double at100 = clockedSteps(r, 100, 4) / 4.0, at150 = clockedSteps(r, 150, 4) / 4.0;
		std::printf("  after followHost: %.2f steps/s at a 100 BPM clock, %.2f at 150 (ratio %.2f)\n", at100, at150, at100 > 0 ? at150 / at100 : 0);
		check(at100 > 1 && std::abs(at150 / at100 - 1.5) < 0.1, "the machine follows the host's Start and its clock (100 and 150 BPM)");
		const int t0 = r.tel.step.load();
		r.run(1000);
		check(r.tel.step.load() == t0, "and stops on the host's Stop");
		r.msg(R"({"op":"followHost"})");
		check(r.lastResult().find("note")->asString().empty(), "a second followHost changes nothing");
		// review 1 (I-026): GLOBAL › Tempo in INT (MIDI SYNC CLOCK IN off) is the switch to the machine's own clock
		{
			const auto hostClockOn = [&] { const auto st = r.desk->status(); const auto* v = st.find("hostClock"); return v && v->isBool() && v->asBool(); };
			check(hostClockOn(), "following: the desk's status says hostClock");
			const auto gs = std::to_string(r.desk->currentGlobal());
			r.msg(R"({"op":"globalMidi","g":)" + gs + R"(,"clockIn":false})");
			for(int i = 0; i < 100 && r.desk->global(static_cast<uint8_t>(r.desk->currentGlobal()))->tempoSync; ++i)
				r.run(100);
			for(int i = 0; i < 3; ++i)
			{
				r.msg(R"({"op":"followHost"})");
				r.run(2500);
			}
			check(r.desk->global(static_cast<uint8_t>(r.desk->currentGlobal()))->tempoSync == 0, "Tempo in INT stays through three followHosts (read back)");
			check(!hostClockOn(), "the desk's status says the host clock is off");
			r.msg(R"({"op":"globalMidi","g":)" + gs + R"(,"clockIn":true})");
			for(int i = 0; i < 100 && !r.desk->global(static_cast<uint8_t>(r.desk->currentGlobal()))->tempoSync; ++i)
				r.run(100);
			for(int i = 0; i < 8 && !hostClockOn(); ++i)
			{
				r.msg(R"({"op":"followHost"})");
				r.run(1000);
			}
			const auto g4 = *r.desk->global(static_cast<uint8_t>(r.desk->currentGlobal()));
			check(hostClockOn(), "Tempo in EXT again: the host clock is on (clock in " + std::to_string(g4.tempoSync) + ", transport in " + std::to_string(g4.transportIn) + ")");
		}
		// Clock and transport OUT (the leader of two apps over a MIDI bus): which bytes make the machine send them
		if(std::getenv("MM_SYNC_OUT"))
		{
			int f8 = 0, fa = 0, fc = 0;
			r.m.onMidi = [&](const synthLib::SMidiEvent& _e) { if(_e.a == 0xf8) ++f8; else if(_e.a == 0xfa) ++fa; else if(_e.a == 0xfc) ++fc; };
			auto g3 = *r.desk->global(static_cast<uint8_t>(r.desk->currentGlobal()));
			g3.tempoSync = g3.transportIn = 0;	// its own clock again (not following)
			for(const size_t i : {size_t{0x07}, size_t{0x08}, size_t{0x09}, size_t{0x0a}})
			{
				auto raw = ed::mmGlobalRaw(g3);
				const auto was = raw[i];
				raw[i] = raw[i] ? 0 : 1;
				r.msg(R"({"op":"set","kind":"global","doc":)" + ed::json::write(ed::mmGlobalToJson(*ed::mmGlobalFromRaw(raw, g3.position))) + "}");
				r.run(5000);
				f8 = fa = fc = 0;
				r.msg(R"({"op":"play"})"); r.run(1000); r.msg(R"({"op":"stop"})"); r.run(600);
				std::printf("  byte %02zx %02x -> %02x: out clocks %d, start %d, stop %d (internal play 1 s)\n", i, was, raw[i], f8, fa, fc);
				r.msg(R"({"op":"set","kind":"global","doc":)" + ed::json::write(ed::mmGlobalToJson(g3)) + "}");
				r.run(5000);
			}
			r.m.onMidi = nullptr;
		}
		if(!std::getenv("MM_SYNC_SEARCH"))
			return;
		// which undecoded global byte is the MIDI SYNC setting: flip each and look again
		const auto raw0 = ed::mmGlobalRaw(*g);
		std::printf("  raw x05..x11:"); for(size_t i = 0x05; i < 0x12; ++i) std::printf(" %02x", raw0[i]);
		std::printf("  x30..x35:"); for(size_t i = 0x30; i < 0x36; ++i) std::printf(" %02x", raw0[i]);
		std::printf("  xfd..x105:"); for(size_t i = 0xfd; i < 0x106; ++i) std::printf(" %02x", raw0[i]);
		std::printf("\n");
		std::vector<size_t> cand;
		for(size_t i = 0x05; i < 0x12; ++i) cand.push_back(i);
		for(size_t i = 0x30; i < 0x36; ++i) cand.push_back(i);
		for(size_t i = 0xfd; i < 0x106; ++i) cand.push_back(i);
		if(const char* only = std::getenv("MM_SYNC_BYTES")) { cand.clear(); for(const char* p = only; *p;) { cand.push_back(std::strtoul(p, const_cast<char**>(&p), 16)); if(*p == ',') ++p; } }
		for(const auto i : cand)
		{
			auto raw = raw0;
			raw[i] = raw0[i] ? 0 : 1;
			if(const char* v = std::getenv("MM_SYNC_VAL")) raw[i] = static_cast<uint8_t>(std::strtoul(v, nullptr, 16));
			if(const char* both = std::getenv("MM_SYNC_ALSO")) raw[std::strtoul(both, nullptr, 16)] = 1;
			const auto gg = ed::mmGlobalFromRaw(raw, g->position);
			r.msg(R"({"op":"set","kind":"global","doc":)" + ed::json::write(ed::mmGlobalToJson(*gg)) + "}");
			r.run(4000);
			r.out.push_back(ed::mmSetActiveGlobal(g->position));
			r.run(800);
			const int n = clockedSteps(r, 100, 2), n150 = clockedSteps(r, 150, 2);
			std::printf("  byte %03zx %02x -> %02x: %.2f steps/s at 100 BPM, %.2f at 150\n", i, raw0[i], raw[i], n / 2.0, n150 / 2.0);
			r.msg(R"({"op":"set","kind":"global","doc":)" + ed::json::write(ed::mmGlobalToJson(*g)) + "}");
			r.run(3000);
		}
	}

	// The session's import traits for the rig (mdSessionMm.cpp's, without the plug-in).
	struct MmSyxTraits
	{
		using Docs = ed::MmDocuments;
		static constexpr ed::SyxModel model = ed::SyxModel::Mm;
		static constexpr const char* name = "Monomachine";
		static const Docs& docs(const ed::SyxFile& _f) { return _f.mm; }
	};

	// An import's tap on the machine's SysEx (the session's B-019 read-back), for as long as its job lives. The desk
	// outlives the job: a tap left on it after the job went handed the next machine reply to freed memory (B-147,
	// syxpick's SIGSEGV on the first pick after the import).
	class ImportTap
	{
	public:
		template<typename Traits>
		ImportTap(mmDesk::Desk& _desk, mdJucePlugin::SyxJob<Traits>& _job) : m_desk(_desk)
		{
			m_desk.setSysexTap([&_job](const Bytes& _m) { _job.onMachineSysex(_m); });
		}
		~ImportTap()
		{
			m_desk.setSysexTap({});
		}
		ImportTap(const ImportTap&) = delete;
		ImportTap& operator=(const ImportTap&) = delete;

	private:
		mmDesk::Desk& m_desk;
	};

	ed::MmDocuments machineDocs(const mmDesk::Desk& _desk)
	{
		const auto& v = _desk.documents();
		ed::MmDocuments o;
		o.patterns = v.patterns;
		o.kits = v.kits;
		o.songs = v.songs;
		o.globals = v.globals;
		return o;
	}

	std::optional<ed::MmKit> workingKitInMemory(const Rig& _r);

	// B-175: use the same coordinator as the menu, not a hand-made clear. Check the first stored
	// slot separately from the working kit, including when reset starts with a different kit active.
	void emptyReset(const Bytes& _rom)
	{
		std::puts("Empty Reset: K01 and the active working kit (B-175)");
		Rig r(_rom);
		// B-176 evidence: the native assign/init command, before the desk starts sending anything.
		// This measures a machine assignment, not the hardware's separate NEW KIT operation.
		r.m.send(ed::mmAssignMachine(0, 1, 1));
		r.m.run(200);
		r.readTelemetry();
		const auto native = workingKitInMemory(r);
		check(native && native->machines[0] == 1, "native init assigned GND-SIN before reading its AMP defaults");
		if(native)
		{
			const auto& a = native->tracks[0].pages[1];
			std::printf("  B-176 native GND-SIN init=1: AMP ATK %u HLD %u DEC %u REL %u DIST %u VOL %u PAN %u PORT %u\n",
				a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7]);
		}
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		const auto boot = r.ms();
		while(r.loaded() < r.documents() && r.ms() - boot < 60000)
			r.run(100);
		check(r.loaded() == r.documents(), "read every slot before resetting (" + std::to_string(r.loaded()) + ")");
		if(r.loaded() < r.documents())
			return;
		const auto soundMatches = [](const ed::MmKit& a, const ed::MmKit& b)
		{
			bool same = a.machines == b.machines && a.levels == b.levels && a.routing == b.routing;
			for(size_t t = 0; t < 6; ++t)
				same = same && a.tracks[t].pages == b.tracks[t].pages;
			return same;
		};
		for(const int active : {0, 5})
		{
			// The second pass starts with non-empty kits too; a previously cleared machine must not
			// let it pass merely because K01 and the other active kit were already empty.
			for(const uint8_t slot : {uint8_t{0}, uint8_t{5}})
			{
				auto k = *r.desk->kit(slot);
				k.name.fill(0);
				std::copy_n("RESET TEST", 10, k.name.begin());
				k.machines.fill(3);
				for(auto& t : k.tracks)
					t.pages[1][5] = 77;
				r.msgConfirmed(R"({"op":"set","kind":"kit","doc":)" + ed::json::write(ed::mmKitToJson(k)) + "}");
				r.run(3000);
			}
			r.msgConfirmed(R"({"op":"select","p":0})");
			r.run(2000);
			r.msgConfirmed(R"({"op":"loadKit","k":)" + std::to_string(active) + "}");
			r.run(2000);
			check(r.desk->currentKit() == active, "reset starts on K" + std::to_string(active + 1));
			const auto expected = mmDesk::emptyKit(*r.desk->kit(0), 0);
			mdJucePlugin::SyxWork<mmDesk::Desk> work;
			const ImportTap tap(*r.desk, work.job());
			bool accepted = false;
			work.handle(*r.desk, *ed::json::parse(R"({"op":"machineReset","how":"empty"})"),
				[&](const Value&, const bool ok, const std::string&) { accepted = ok; }, [](const Value&) {});
			check(accepted, "the menu's Empty Reset starts");
			const auto started = r.ms();
			while(work.running() && r.ms() - started < 300000)
			{
				work.step(*r.desk, r.ms(), false, [](const Value&) {});
				r.run(100);
			}
			check(!work.running(), "Empty Reset finishes within five minutes of machine time");
			if(work.running())
				return;
			r.run(2000);
			const auto slot = r.desk->kit(0), working = r.desk->workingKit(), memory = workingKitInMemory(r);
			check(slot && slot->name == expected.name && soundMatches(*slot, expected),
				"K01's stored name, machines and sound values are empty after reset");
			check(working && memory && soundMatches(*working, expected) && soundMatches(*memory, expected),
				"the page and firmware working kit use the reset sound");
			for(const int kit : {1, 0})
			{
				r.msgConfirmed(R"({"op":"loadKit","k":)" + std::to_string(kit) + "}");
				r.run(2000);
			}
			const auto reloaded = workingKitInMemory(r);
			check(reloaded && soundMatches(*reloaded, expected), "K01 stays empty after switching away and back");
		}
	}

	// 0.9.1 (doc/release/0.9.1/mm-factory-reset.md, MM-318): the factory data from a second Monomachine started from the
	// ROM with no patch RAM (mdFactorySource.h), read twice (the same each time), and the production Factory reset
	// (SyxWork::reset with those dumps, as mdFactoryReset.h runs it) over a renamed K01 that plays: every kit, pattern and
	// song reads back as the factory one and the working kit is the factory K01. Then B-175 on the true factory kit: an
	// Empty reset with the factory K01 playing empties stored K01 and the working kit. Undo brings the factory K01 back,
	// a second Undo the renamed one.
	void factoryReset(const Bytes& _rom)
	{
		std::puts("Factory reset: the factory data from a second machine, sent, read back, undone (MM-318, B-175)");
		const auto kitText = [](const ed::MmKit& _k)
		{
			std::string n;
			for(const auto c : _k.name)
			{
				if(c == 0)
					break;
				n += c >= 0x20 && c < 0x7f ? static_cast<char>(c) : '?';
			}
			return n;
		};
		const auto first = mdJucePlugin::MdFactorySource::read(_rom, "mm", g_mm);
		check(first.error.empty(), "the second machine gives its dumps" + (first.error.empty() ? std::string() : ": " + first.error));
		const auto total = static_cast<size_t>(mdJucePlugin::MdFactorySource::total(g_mm));
		check(total == 280 && first.dumps.size() == total, "128 kits, 128 patterns, 24 songs (" + std::to_string(first.dumps.size()) + ")");
		if(first.dumps.size() != total)
			return;
		const auto again = mdJucePlugin::MdFactorySource::read(_rom, "mm", g_mm);
		check(again.dumps == first.dumps, "a second fresh machine gives the same dumps byte for byte");

		std::map<uint8_t, ed::MmKit> kits;
		std::map<uint8_t, ed::MmPattern> patterns;
		std::map<uint8_t, ed::MmSong> songs;
		for(size_t i = 0; i < total; ++i)
		{
			const auto& d = first.dumps[i];
			if(i < 128)
			{
				if(const auto k = ed::decodeMmKit(d))
					kits[static_cast<uint8_t>(i)] = *k;
			}
			else if(i < 256)
			{
				if(const auto p = ed::decodeMmPattern(d))
					patterns[static_cast<uint8_t>(i - 128)] = *p;
			}
			else if(const auto sg = ed::decodeMmSong(d))
				songs[static_cast<uint8_t>(i - 256)] = *sg;
		}
		check(kits.size() == 128 && patterns.size() == 128 && songs.size() == 24, "every factory dump decodes");
		if(kits.size() != 128)
			return;
		int named = 0;
		for(const auto& [slot, k] : kits)
			named += k.name[0] != 0xff && !kitText(k).empty();
		std::printf("  factory kits 1-4: \"%s\", \"%s\", \"%s\", \"%s\"; %d of 128 named\n", kitText(kits[0]).c_str(), kitText(kits[1]).c_str(),
			kitText(kits[2]).c_str(), kitText(kits[3]).c_str(), named);
		const auto empty = mmDesk::emptyKit(kits[0], 0);
		check(!kitText(kits[0]).empty() && !(kits[0].machines == empty.machines && kits[0].tracks[0].pages == empty.tracks[0].pages),
			"the factory K01 is a named kit, not the empty one");

		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		const auto boot = r.ms();
		while(r.loaded() < r.documents() && r.ms() - boot < 60000)
			r.run(100);
		check(r.loaded() == r.documents(), "read every slot first (" + std::to_string(r.loaded()) + ")");
		if(r.loaded() < r.documents())
			return;
		const auto compare = [&](const char* _when)
		{
			std::vector<std::string> off;
			for(uint8_t s = 0; s < 128; ++s)
			{
				const auto k = r.desk->kit(s);
				if(!k || !(*k == kits[s]))
					off.push_back("K" + std::to_string(s + 1));
				const auto p = r.desk->pattern(s);
				if(!p || !(*p == patterns[s]))
					off.push_back("P" + std::to_string(s + 1));
			}
			for(uint8_t s = 0; s < 24; ++s)
			{
				const auto sg = r.desk->song(s);
				if(!sg || !(*sg == songs[s]))
					off.push_back("S" + std::to_string(s + 1));
			}
			std::string list;
			for(size_t i = 0; i < off.size() && i < 8; ++i)
				list += " " + off[i];
			check(off.empty(), std::string(_when) + ": every kit, pattern and song is the factory one (" + std::to_string(off.size()) + " differ" + list + ")");
		};
		compare("a machine started with no patch RAM");

		const auto soundMatches = [](const ed::MmKit& a, const ed::MmKit& b)
		{
			bool same = a.machines == b.machines && a.levels == b.levels && a.routing == b.routing;
			for(size_t t = 0; t < 6; ++t)
				same = same && a.tracks[t].pages == b.tracks[t].pages;
			return same;
		};
		// K01 renamed and changed, and it plays
		auto renamed = *r.desk->kit(0);
		renamed.name.fill(0);
		std::copy_n("RESET TEST", 10, renamed.name.begin());
		renamed.machines.fill(3);
		for(auto& t : renamed.tracks)
			t.pages[1][5] = 77;
		r.msgConfirmed(R"({"op":"set","kind":"kit","doc":)" + ed::json::write(ed::mmKitToJson(renamed)) + "}");
		r.run(3000);
		r.msgConfirmed(R"({"op":"loadKit","k":0})");
		r.run(2000);
		check(r.desk->kit(0) && r.desk->kit(0)->name == renamed.name && r.desk->currentKit() == 0, "K01 is RESET TEST and plays");

		mdJucePlugin::SyxWork<mmDesk::Desk> work;
		const auto runJob = [&](const char* _what)
		{
			const auto started = r.ms();
			while(work.running() && r.ms() - started < 400000)
			{
				work.step(*r.desk, r.ms(), false, [](const Value&) {});
				r.run(100);
			}
			check(!work.running(), std::string(_what) + " finishes within 400 s of machine time");
			for(int i = 0; i < 20; ++i)
			{
				work.step(*r.desk, r.ms(), false, [](const Value&) {});
				r.run(100);
			}
		};
		{
			const ImportTap tap(*r.desk, work.job());
			const auto why = work.reset(*r.desk, first.dumps, "Factory reset", "restored", [](const Value&) {});
			check(why.empty(), "the Factory reset starts" + (why.empty() ? std::string() : ": " + why));
			runJob("the Factory reset");
		}
		r.run(2000);
		compare("after the Factory reset");
		{
			const auto working = r.desk->workingKit(), memory = workingKitInMemory(r);
			check(working && memory && soundMatches(*working, kits[0]) && soundMatches(*memory, kits[0]),
				"the page's and the firmware's working kit are the factory K01");
		}

		// B-175 on the true factory kit: Empty reset with the factory K01 playing
		{
			const ImportTap tap(*r.desk, work.job());
			bool accepted = false;
			work.handle(*r.desk, *ed::json::parse(R"({"op":"machineReset","how":"empty"})"),
				[&](const Value&, const bool ok, const std::string&) { accepted = ok; }, [](const Value&) {});
			check(accepted, "the Empty reset starts with the factory K01 playing");
			runJob("the Empty reset");
		}
		r.run(2000);
		{
			const auto slot = r.desk->kit(0), working = r.desk->workingKit(), memory = workingKitInMemory(r);
			check(slot && slot->name == empty.name && soundMatches(*slot, empty), "B-175: stored K01 is empty after the Empty reset");
			check(working && memory && soundMatches(*working, empty) && soundMatches(*memory, empty),
				"B-175: the page's and the firmware's working kit are empty, not the factory K01");
		}

		// Undo, twice: the empty reset, then the factory reset (B-130), read back from the machine
		const auto undoTo = [&](const ed::MmKit& _want, const std::string& _what)
		{
			r.msg(R"({"op":"undo"})");
			// the working kit is written last (the first of the step): once the firmware plays it, the step is through
			const auto started = r.ms();
			while(r.ms() - started < 400000)
			{
				r.run(1000);
				if(const auto m = workingKitInMemory(r); m && soundMatches(*m, _want))
					break;
			}
			r.run(5000);
			r.desk->machine().reread({mmDesk::Kind::Kit, 0});
			r.run(10000);
			const auto slot = r.desk->kit(0), memory = workingKitInMemory(r);
			check(slot && slot->name == _want.name && soundMatches(*slot, _want), _what + ": stored K01 (read back) is \"" + (slot ? kitText(*slot) : "?") + "\"");
			check(memory && soundMatches(*memory, _want), _what + ": the firmware's working kit too");
		};
		undoTo(kits[0], "Undo of the Empty reset: the factory K01 again");
		undoTo(renamed, "Undo of the Factory reset: K01 as before it");
	}

	// I-070 (AUTO RECEIVE, doc/release/0.9/mm-auto-receive.md): a kit dump the host's MIDI in sends. Raw (the switch off:
	// the processor hands it to the firmware as it is) the machine on its main screen drops it, as the hardware does;
	// through the session's SysEx work (the switch on: SyxWork::fromHost, the IMPORT SYSEX way, SYSEX RECV) it lands, the
	// page hears one hostDump and no import panel, and the panel is back on the main screen after.
	void autoReceive(const Bytes& _rom)
	{
		std::puts("AUTO RECEIVE: a kit dump from MIDI in, raw and through SYSEX RECV (I-070)");
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		const auto boot = r.ms();
		while(r.loaded() < r.documents() && r.ms() - boot < 60000)
			r.run(100);
		check(r.loaded() == r.documents(), "read every slot first (" + std::to_string(r.loaded()) + ")");
		if(r.loaded() < r.documents())
			return;
		constexpr uint8_t slot = 120;
		const auto stored = r.desk->kit(slot);
		check(stored.has_value(), "K121 is known");
		if(!stored)
			return;
		auto k = *stored;
		k.position = slot;
		k.name.fill(0);
		std::copy_n("AUTORX", 6, k.name.begin());
		check(stored->name != k.name, "K121 is not named AUTORX yet");
		const auto dump = ed::encodeMmKit(k);
		const auto named = [&] { const auto now = r.desk->kit(slot); return now && now->name == k.name; };

		// off: raw to the firmware on the main screen (the reads are done and SYSEX RECV is left first)
		r.run(5000);
		check(!r.desk->recvParked(), "the panel is not on SYSEX RECV (" + r.desk->recvState() + ")");
		r.m.send(dump);
		r.run(2000);
		r.desk->machine().reread({mmDesk::Kind::Kit, slot});
		r.run(4000);
		check(!named(), "off: the machine on its main screen drops the dump (read back: K121 keeps its name)");

		// on: the session's SysEx work, as the processor's capture hands it over
		mdJucePlugin::SyxWork<mmDesk::Desk> work;
		std::vector<Value> toPage;
		work.fromHost(dump);
		check(work.due() && !work.running(), "a dump from the host waits for the next step");
		const auto started = r.ms();
		while(work.due() && r.ms() - started < 120000)
		{
			work.step(*r.desk, r.ms(), false, [&](const Value& _m) { g_contract(_m); toPage.push_back(_m); });
			r.run(100);
		}
		check(!work.due(), "the host's job is over within two minutes of machine time");
		const auto readStart = r.ms();
		while(!named() && r.ms() - readStart < 20000)
			r.run(200);
		check(named(), "on: the dump landed (K121 is AUTORX, read again from the machine)");
		const auto count = [&](const char* _type) { return std::count_if(toPage.begin(), toPage.end(), [&](const Value& _m) { return _m.find("type")->asString() == _type; }); };
		const Value* done = nullptr;
		for(const auto& m : toPage)
			if(m.find("type")->asString() == "hostDump")
				done = &m;
		check(count("hostDump") == 1 && done && done->find("ok")->asBool(), "the page hears one hostDump, ok: " + (done ? done->find("text")->asString() : std::string("none")));
		check(count("syxPreview") == 0 && count("syxProgress") == 0, "and no import panel (no preview, no progress)");
		r.run(6000);
		check(!r.desk->recvParked(), "the panel left SYSEX RECV after its idle time (" + r.desk->recvState() + ")");
	}

	// B-175, B-176: what the firmware itself gives a track for each machine: ASSIGN MACHINE with its init flag (0x5B, the
	// command the machine's own machine change and NEW KIT run), read from the working kit in memory before and after.
	// One log line per machine and page ("NEWKIT"): fw = the firmware's bytes, ed = the editor's table (mmDesk::
	// machineStartPages), was = the page before the assignment; "=" marks a byte the firmware left alone (it says nothing
	// about the default), "!" a byte the firmware wrote that the editor's table does not have. Raw bytes (a signed value
	// shows 64 for 0). Only the bytes the firmware wrote are asserted.
	void newKitDefaults(const Bytes& _rom)
	{
		std::puts("NEW KIT: the firmware's start values of every machine against the editor's tables (B-175, B-176)");
		Rig r(_rom);
		r.run(500);
		const std::array<const char*, 7> pageNames{"SYN", "AMP", "FLT", "EFX", "LF1", "LF2", "LF3"};
		const auto list = [](const std::array<uint8_t, 8>& _a)
		{
			std::string s;
			for(size_t i = 0; i < _a.size(); ++i)
				s += (i ? "," : "") + std::to_string(_a[i]);
			return s;
		};
		const uint8_t t = 0;
		int wrote = 0, kept = 0;
		for(const auto& info : ed::mmMachines())
		{
			if(info.own)	// no machine of the ROM's
				continue;
			r.readTelemetry();
			const auto before = workingKitInMemory(r);
			r.m.send(ed::mmAssignMachine(t, info.id, 1));
			r.run(300);
			r.readTelemetry();
			const auto after = workingKitInMemory(r);
			if(!before || !after || after->machines[t] != info.id)
			{
				std::printf("  NEWKIT %-10s (id %2d) not assigned: the machine holds %d\n", info.name, info.id, after ? after->machines[t] : -1);
				check(info.mk2, std::string(info.name) + ": the firmware takes the machine");
				continue;
			}
			const auto want = mmDesk::machineStartPages(info.id);
			std::string diffs;
			for(size_t pg = 0; pg < 7; ++pg)
			{
				const auto& fw = after->tracks[t].pages[pg];
				const auto& was = before->tracks[t].pages[pg];
				std::string mark;
				const std::array<size_t, 5> lfoEnums{ed::mmLfoPages().size(), 8, ed::mmLfoTrigs().size(), ed::mmLfoWaves().size(), ed::mmLfoMults().size()};
				for(size_t i = 0; i < 8; ++i)
				{
					// an enumeration is the band its byte falls in (the firmware may store 1 for the first of the multipliers);
					// a SYN slot the machine does not use keeps whatever it had
					size_t bands = pg == 0 ? ed::mmSynthEnum(info.id, static_cast<uint8_t>(i)).size() : pg >= 4 && i < 5 ? lfoEnums[i] : 0;
					const bool used = pg != 0 || (info.synth[i] && *info.synth[i]);
					const bool same = !used || (bands ? ed::mmEnumIndex(fw[i], static_cast<int>(bands)) == ed::mmEnumIndex(want[pg][i], static_cast<int>(bands))
						: fw[i] == want[pg][i]);
					if(fw[i] == was[i])
						++kept;
					else
						++wrote;
					mark += !used ? '-' : same ? (fw[i] == was[i] ? '=' : '.') : '!';
					if(!same)
						diffs += " " + std::string(pageNames[pg]) + "." + ed::mmParamName(info.id, static_cast<uint8_t>(pg), static_cast<uint8_t>(i))
							+ " fw " + std::to_string(fw[i]) + " ed " + std::to_string(want[pg][i]) + ";";
				}
				std::printf("  NEWKIT %-10s (id %2d) %s fw=%s ed=%s was=%s marks=%s\n", info.name, info.id, pageNames[pg], list(fw).c_str(),
					list(want[pg]).c_str(), list(was).c_str(), mark.c_str());
			}
			std::printf("  NEWKIT %-10s (id %2d) level %d (was %d), routing byte %d\n", info.name, info.id, after->levels[t],
				before->levels[t], after->routing[t]);
			check(diffs.empty(), std::string(info.name) + ": the editor's start values equal the firmware's:" + diffs);
		}
		std::printf("  NEWKIT summary: the firmware wrote %d bytes, left %d alone\n", wrote, kept);
	}

	// P7: Export SysEx as the session does (writeSyx of every document the desk holds) from a fresh machine, to
	// SYX_EXPORT_TO: a file of the owner's own, for syximport.
	// 0.9 wave 2 (doc/release/0.9/mm-digipro.md 7, 8): the DigiPRO manager on the real ROM, through the desk's adapter
	// (DIGIPRO MGR by its panel keys, mmWaveRecv.h) and the session's manager (mdSyxWaves.h): a waveform made from audio
	// sent and read back byte for byte, a rename, a copy and its undo (an erase by the panel), erase one and its undo,
	// erase all. And two of the spec's assumptions measured: how long a 0x5E answer takes, and which dump bytes a rename
	// on the machine's own panel changes (the name in bytes 10 to 13).
	void digipro(const Bytes& _rom)
	{
		std::puts("DigiPRO manager");
		Rig r(_rom);
		mdJucePlugin::SyxWaves waves;
		std::vector<std::pair<double, int>> answers;	// machine time, position: every waveform dump the machine sent
		r.tap = [&](const Bytes& _b)
		{
			waves.onMachineSysex(_b);
			if(const auto p = ed::mmWaveDumpSlot(_b); p >= 0)
				answers.emplace_back(r.ms(), p);
		};
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		r.run(1000);
		std::string note;
		bool lastOk = false;
		const auto toPage = [&](const Value& _v) { g_contract(_v); r.page.push_back(_v); };
		const auto cmd = [&](const std::string& _json)
		{
			const auto m = *ed::json::parse(_json);
			g_contract.command(m);
			const bool handled = waves.handle(r.desk->machine(), m, [&](const Value&, const bool _ok, const std::string& _n) { lastOk = _ok; note = _n; }, toPage, "");
			if(!handled)
				lastOk = false;
			return lastOk;
		};
		// B-195: the LCD as text art, when a job stalls
		const auto printLcd = [&](const char* _title)
		{
			const auto p = r.m.hardware().getFrontPanelSnapshot();
			std::printf("  ---- LCD %s\n", _title);
			for(uint32_t y = 0; y < 64; y += 2)
			{
				std::string line;
				for(uint32_t x = 0; x < 128; ++x)
				{
					const bool a = p.getLcdPixel(x, y), b = p.getLcdPixel(x, y + 1);
					line += a && b ? "\xe2\x96\x88" : a ? "\xe2\x96\x80" : b ? "\xe2\x96\x84" : " ";
				}
				while(!line.empty() && line.back() == ' ')
					line.pop_back();
				std::printf("  |%s\n", line.c_str());
			}
		};
		// B-195: the CPU's flash accesses (user flash reads, every flash write) with the machine time, while traceOn
		using Access = md::Microcontroller::FlashAccess;
		std::vector<Access> traceRaw;
		std::vector<std::pair<double, Access>> trace;
		bool traceOn = false;
		const auto drain = [&]
		{
			for(const auto& a : traceRaw)
				if(traceOn)
					trace.emplace_back(r.ms(), a);
			traceRaw.clear();
		};
		r.m.hardware().getUC().setFlashAccessTrace(&traceRaw);
		// B-195: the CPU every 10 ms of the job (the last 300 samples), with the MIDI bytes the firmware sent so far
		std::deque<std::string> cpuSamples;
		const auto settle = [&](const double _maxMs)
		{
			const auto t0 = r.ms();
			std::string state = r.desk->machine().waveWork().state;
			// B-195: when the firmware wrote its flash in this job (machine time from t0)
			auto flash = r.m.hardware().flashWrites();
			double flashFirst = -1, flashLast = -1;
			cpuSamples.clear();
			do
			{
				r.run(10);
				drain();
				{
					char t[64];
					std::snprintf(t, sizeof(t), "%8.0f ms tx %llu ", r.ms() - t0,
						static_cast<unsigned long long>(r.m.hardware().getUC().midiTxBytes()));
					cpuSamples.push_back(t + r.m.hardware().cpuState().substr(0, 160));
					if(cpuSamples.size() > 300)
						cpuSamples.pop_front();
				}
				if(const auto f = r.m.hardware().flashWrites(); f != flash)
				{
					flash = f;
					if(flashFirst < 0)
						flashFirst = r.ms() - t0;
					flashLast = r.ms() - t0;
				}
				waves.step(r.desk->machine(), r.ms(), false, toPage);
				// B-195: every state the DIGIPRO MGR session goes through, with the machine's screen and the time
				const auto w = r.desk->machine().waveWork();
				if(w.state != state)
				{
					state = w.state;
					std::printf("    %8.0f ms  waves %-8s screen %d queued %zu finished %u gaveUp %u\n", r.ms() - t0, state.c_str(),
						static_cast<int>(r.desk->machine().telemetry().screen), w.queued, w.finished, w.gaveUp);
				}
			}
			while(waves.running() && r.ms() - t0 < _maxMs);
			std::printf("    flash written from %.0f to %.0f ms\n", flashFirst, flashLast);
			if(waves.running())
			{
				const auto w = r.desk->machine().waveWork();
				std::printf("  STALL after %.0f ms: waves %s, queued %zu, busy %d, screen %d, status %s\n", r.ms() - t0, w.state.c_str(), w.queued,
					w.busy ? 1 : 0, static_cast<int>(r.desk->machine().telemetry().screen), ed::json::write(r.desk->status()).c_str());
				printLcd("at the stall");
			}
			return r.ms() - t0;
		};
		const auto users = [&]
		{
			int n = 0;
			for(int w = 0; w < 64; ++w)
				n += waves.dumpOf(w) != nullptr;
			return n;
		};

		// B-195: the user flash per 64 KiB sector: bytes not erased (0xff), and the first and last of them
		const auto flashMap = [&](const char* _title)
		{
			const auto f = r.m.hardware().copyUserFlash();
			std::printf("  user flash %s (%zu bytes):", _title, f.size());
			for(size_t sec = 0; sec * 0x10000 < f.size(); ++sec)
			{
				size_t used = 0, first = 0, last = 0;
				for(size_t i = sec * 0x10000; i < std::min(f.size(), (sec + 1) * 0x10000); ++i)
					if(f[i] != 0xff)
					{
						if(!used)
							first = i;
						last = i;
						++used;
					}
				if(used)
					std::printf(" [s%zu %zu bytes %06zx-%06zx]", sec, used, first, last);
			}
			std::printf("\n");
		};
		flashMap("at the start");
		check(cmd(R"({"op":"waveList","id":1})"), "waveList is taken");
		const double listMs = settle(180000);
		const int before = users();
		std::printf("  the 64 positions read in %.0f ms of machine time: %d user waveforms\n", listMs, before);
		check(!waves.running(), "the list is read");

		// a waveform from one cycle of audio (a saw), into W61
		std::vector<float> saw(600);
		for(size_t i = 0; i < saw.size(); ++i)
			saw[i] = static_cast<float>(2.0 * static_cast<double>(i) / 600.0 - 1.0) * 0.8f;
		std::string why;
		const auto made = ed::mmWaveFromCycle(saw, 60, "TEST", why);
		require(made.has_value(), "a waveform from a saw cycle");
		const auto file = waves.openAudio(saw, "Test saw.wav", 60);
		g_contract(file);
		check(file.find("ok")->asBool(), "the file's preview: " + file.find("text")->asString());
		answers.clear();
		const double asked = r.ms();
		check(cmd(R"({"op":"waveLoad","id":2})"), "waveLoad is taken: " + note);
		std::printf("  load, write and read back in %.0f ms\n", settle(120000));
		const auto* back = waves.dumpOf(60);
		auto sent = *made;
		ed::setMmWaveName(sent, "TEST");	// the name the file's preview gives it, from "Test saw.wav"
		check(back && *back == ed::encodeMmWave(sent), "round trip: W61 comes back byte for byte as sent (DIGIPRO MGR > RECEIVE > ORG)");
		for(const auto& [at, p] : answers)
			if(p == 60)
			{
				std::printf("  the read-back of W61 answered %.0f ms after the load was asked\n", at - asked);
				break;
			}

		check(cmd(R"({"op":"waveRename","wave":60,"name":"ab-1","id":3})"), "waveRename is taken: " + note);
		settle(120000);
		const auto renamed = waves.dumpOf(60) ? ed::decodeMmWave(*waves.dumpOf(60)) : std::nullopt;
		check(renamed && ed::mmWaveName(*renamed) == "AB-1" && renamed->data == made->data, "rename: W61 is named AB-1, its data as it was");

		check(cmd(R"({"op":"waveCopy","from":60,"to":61,"id":4})"), "waveCopy is taken: " + note);
		settle(120000);
		check(waves.dumpOf(61) && *waves.dumpOf(61) == ed::mmWavePlaced(*waves.dumpOf(60), 61), "copy: W62 holds W61's waveform");
		check(cmd(R"({"op":"waveUndo","id":5})"), "waveUndo is taken: " + note);
		settle(120000);
		check(!waves.dumpOf(61), "undo of the copy: W62 holds its factory waveform again (the panel's ERASE)");

		check(cmd(R"({"op":"waveErase","wave":60,"id":6})"), "waveErase is taken: " + note);
		settle(120000);
		check(!waves.dumpOf(60) && users() == before, "erase: W61 answers no request (factory), the others as before");
		check(cmd(R"({"op":"waveUndo","id":7})"), "waveUndo is taken: " + note);
		settle(120000);
		const auto restored = waves.dumpOf(60) ? ed::decodeMmWave(*waves.dumpOf(60)) : std::nullopt;
		check(restored && ed::mmWaveName(*restored) == "AB-1", "undo of the erase: W61 is AB-1 again");

		// the name's bytes: a rename on the machine's own panel (RENAME, W64, [ENTER], [UP] on the first character,
		// [ENTER]), then the dump the machine sends of it
		{
			const auto w64 = ed::mmWaveFromCycle(saw, 63, "TEST", why);
			const auto f64 = waves.openAudio(saw, "Test.wav", 63);
			check(f64.find("ok")->asBool() && cmd(R"({"op":"waveLoad","id":8})"), "W64 loaded for the panel's rename");
			settle(120000);
			const auto* b64 = waves.dumpOf(63);
			if(b64 && w64)
			{
				const Bytes was = *b64;
				auto keys = mmDesk::RecvSession::enterMacro(static_cast<uint8_t>(std::max(0, r.desk->currentGlobal()) & 7));
				keys.resize(keys.size() - 4);
				using K = mmDesk::Key;
				keys.insert(keys.end(), {K::Down, K::Down, K::Enter, K::Left, K::Up, K::Up, K::Up, K::Up, K::Down, K::Down, K::Down, K::Right});
				keys.insert(keys.end(), 66, K::Up);
				keys.insert(keys.end(), 70, K::Down);
				keys.insert(keys.end(), {K::Enter, K::Up, K::Enter});
				r.userKeys(keys);
				r.run(20.0 * static_cast<double>(keys.size()) + 3000);
				r.userKeys(mmDesk::RecvSession::exitKeys());
				r.run(4000);
				check(cmd(R"({"op":"waveList","again":true,"id":9})"), "waveList again");
				settle(180000);
				const auto* now64 = waves.dumpOf(63);
				std::string changed;
				for(size_t i = 7; now64 && i + 5 < now64->size() && i + 5 < was.size(); ++i)
					if((*now64)[i] != was[i] && changed.size() < 120)
						changed += (changed.empty() ? "" : " ") + std::to_string(i);
				std::printf("  the panel's rename of W64 changed dump bytes [%s]%s\n", changed.c_str(), now64 ? "" : " (W64 answered nothing)");
				check(now64 && !changed.empty() && changed.find(' ') == std::string::npos && std::atoi(changed.c_str()) >= 10
					&& std::atoi(changed.c_str()) <= 13, "the name is in bytes 10 to 13 (one byte changed by the panel's rename)");
			}
		}

		check(cmd(R"({"op":"waveErase","all":true,"id":10})"), "erase all is taken: " + note);
		settle(180000);
		check(users() == 0, "erase all: no position answers a request (" + std::to_string(users()) + " still do)");
		check(cmd(R"({"op":"waveUndo","id":11})"), "undo of erase all is taken: " + note);
		settle(240000);
		check(waves.dumpOf(60) && waves.dumpOf(63), "undo of erase all: W61 and W64 are back");

		// B-195 diagnostics. The user flash as runs of bytes that are not erased (0xff), each with its first bytes; only
		// the runs that are new or changed since the last call
		std::map<size_t, std::pair<size_t, uint64_t>> lastRuns;	// start: length, hash
		const auto hex = [](const uint8_t* _p, const size_t _n)
		{
			std::string h;
			char b[4];
			for(size_t i = 0; i < _n; ++i)
			{
				std::snprintf(b, sizeof(b), "%02x", _p[i]);
				h += b;
			}
			return h;
		};
		const auto hex8 = [](const uint32_t _v)
		{
			char b[12];
			std::snprintf(b, sizeof(b), "%08x", _v);
			return std::string(b);
		};
		const auto records = [&](const char* _title)
		{
			const auto f = r.m.hardware().copyUserFlash();
			std::map<size_t, std::pair<size_t, uint64_t>> runs;
			for(size_t i = 0; i < f.size();)
			{
				if(f[i] == 0xff)
				{
					++i;
					continue;
				}
				size_t end = i, gap = 0;
				for(size_t j = i; j < f.size() && gap < 32; ++j)
				{
					if(f[j] != 0xff) { end = j + 1; gap = 0; }
					else ++gap;
				}
				uint64_t h = 1469598103934665603ull;
				for(size_t j = i; j < end; ++j)
					h = (h ^ f[j]) * 1099511628211ull;
				runs[i] = {end - i, h};
				i = end;
			}
			std::printf("  B-195 records %s: %zu runs\n", _title, runs.size());
			std::string small;
			for(const auto& [at, lh] : runs)
			{
				const auto it = lastRuns.find(at);
				if(it != lastRuns.end() && it->second == lh)
					continue;
				if(lh.first < 32)
				{
					small += " " + std::to_string(at) + ":" + hex(&f[at], lh.first);
					continue;
				}
				std::printf("    run %06zx len %5zu%s: %s .. %s\n", at, lh.first, it == lastRuns.end() ? " new" : " changed",
					hex(&f[at], 40).c_str(), hex(&f[at + lh.first - 16], 16).c_str());
			}
			for(const auto& [at, lh] : lastRuns)
				if(!runs.count(at))
					std::printf("    run %06zx len %5zu gone\n", at, lh.first);
			if(!small.empty())
				std::printf("    small runs (offset:bytes):%s\n", small.c_str());
			lastRuns = std::move(runs);
		};
		// pointers into the user flash (0x10200000..0x103fffff, big endian, at even addresses) in the RAMs; only the
		// ones that are new or changed since the last call
		std::map<uint32_t, uint32_t> lastPtrs;
		Bytes lastPatch;
		const auto pointers = [&](const char* _title)
		{
			std::map<uint32_t, uint32_t> ptrs;
			const auto scan = [&](const uint32_t _from, const uint32_t _to)
			{
				for(uint32_t a = _from; a + 3 < _to; a += 2)
				{
					const uint32_t v = (uint32_t{r.m.read8(a)} << 24) | (uint32_t{r.m.read8(a + 1)} << 16)
						| (uint32_t{r.m.read8(a + 2)} << 8) | r.m.read8(a + 3);
					if(v >= 0x10200000u && v < 0x10400000u)
						ptrs[a] = v;
				}
			};
			scan(0x00200000, 0x00300000);	// main RAM
			scan(0x00310000, 0x00400000);	// loader RAM
			scan(0x01000000, 0x01002000);	// internal SRAM
			const auto patch = r.m.hardware().copyPatchRam();
			for(uint32_t o = 0; o + 3 < patch.size(); o += 2)
			{
				const uint32_t v = (uint32_t{patch[o]} << 24) | (uint32_t{patch[o + 1]} << 16) | (uint32_t{patch[o + 2]} << 8) | patch[o + 3];
				if(v >= 0x10200000u && v < 0x10400000u)
					ptrs[0x00100000u + o] = v;
			}
			std::printf("  B-195 pointers into the user flash %s: %zu\n", _title, ptrs.size());
			int lines = 0;
			for(const auto& [a, v] : ptrs)
			{
				const auto it = lastPtrs.find(a);
				if(it != lastPtrs.end() && it->second == v)
					continue;
				if(++lines <= 80)
					std::printf("    ptr @%08x = %08x%s\n", a, v, it == lastPtrs.end() ? " new" : (" was " + hex8(it->second)).c_str());
			}
			for(const auto& [a, v] : lastPtrs)
				if(!ptrs.count(a) && ++lines <= 80)
					std::printf("    ptr @%08x gone (was %08x)\n", a, v);
			lastPtrs = std::move(ptrs);
			// the patch RAM's bytes that changed since the last call (offsets; the OS sees them at 0x700000 + offset)
			if(lastPatch.size() == patch.size())
			{
				std::string ch;
				int ranges = 0;
				for(size_t o = 0; o < patch.size(); ++o)
				{
					if(patch[o] == lastPatch[o])
						continue;
					size_t last = o;
					for(size_t k = o + 1; k < patch.size() && k <= last + 8; ++k)
						if(patch[k] != lastPatch[k])
							last = k;
					const size_t e = last + 1;
					if(++ranges <= 40)
						ch += " " + hex8(static_cast<uint32_t>(o)) + "[" + std::to_string(e - o) + "]:" + hex(&lastPatch[o], std::min<size_t>(e - o, 24))
							+ ">" + hex(&patch[o], std::min<size_t>(e - o, 24));
					o = e;
				}
				std::printf("    patch RAM changed in %d ranges:%s\n", ranges, ch.c_str());
			}
			lastPatch = patch;
		};
		// the trace since the last call, as bursts (gaps over 30 ms): user-flash reads as address ranges and the PCs
		// that read them; flash writes: commands, programmed words as ranges, every byte write
		const auto accesses = [&](const char* _title)
		{
			std::printf("  B-195 flash accesses %s: %zu\n", _title, trace.size());
			size_t i = 0;
			while(i < trace.size())
			{
				size_t j = i + 1;
				while(j < trace.size() && trace[j].first - trace[j - 1].first <= 30.0)
					++j;
				std::map<uint32_t, size_t> pcs;
				std::vector<std::pair<uint32_t, uint32_t>> reads, writes;
				size_t nRead = 0, nWrite = 0, nCmd = 0;
				std::string bytes;
				const auto add = [](std::vector<std::pair<uint32_t, uint32_t>>& _v, const uint32_t _a, const uint32_t _n)
				{
					if(!_v.empty() && _a >= _v.back().first && _a <= _v.back().second + 64)
						_v.back().second = std::max(_v.back().second, _a + _n);
					else
						_v.emplace_back(_a, _a + _n);
				};
				for(size_t k = i; k < j; ++k)
				{
					const auto& a = trace[k].second;
					if(a.kind < 2)
					{
						++nRead;
						++pcs[a.pc];
						add(reads, a.addr, a.kind ? 2 : 1);
						continue;
					}
					if(a.kind == 2)
					{
						if(bytes.size() < 400)
							bytes += " " + hex8(a.addr) + "=" + std::to_string(a.value) + "@pc" + hex8(a.pc);
						continue;
					}
					if(a.kind == 4)
					{
						++nCmd;
						if(md::memorymap::g_mmUserFlash.contains(a.addr) && bytes.size() < 400)
							bytes += " not-programmed " + hex8(a.addr) + "=" + std::to_string(a.value) + "@pc" + hex8(a.pc);
						continue;
					}
					++nWrite;
					++pcs[a.pc | 0x80000000u];
					add(writes, a.addr, 2);
				}
				std::printf("   burst %.0f..%.0f ms: %zu reads, %zu programmed words, %zu command writes\n", trace[i].first, trace[j - 1].first, nRead,
					nWrite, nCmd);
				std::string rs;
				for(size_t k = 0; k < reads.size() && k < 24; ++k)
					rs += " " + hex8(reads[k].first) + "-" + hex8(reads[k].second);
				if(reads.size() > 24)
					rs += " ... (" + std::to_string(reads.size()) + " ranges, last " + hex8(reads.back().first) + "-" + hex8(reads.back().second) + ")";
				if(!rs.empty())
					std::printf("     reads:%s\n", rs.c_str());
				std::string ws;
				for(size_t k = 0; k < writes.size() && k < 24; ++k)
					ws += " " + hex8(writes[k].first) + "-" + hex8(writes[k].second);
				if(!ws.empty())
					std::printf("     programmed:%s\n", ws.c_str());
				if(!bytes.empty())
					std::printf("     BYTE WRITES to the flash (dropped) or user-flash writes not programmed:%s\n", bytes.c_str());
				std::string ps;
				int n = 0;
				for(const auto& [pc, c] : pcs)
					if(++n <= 16)
						ps += " " + std::string(pc & 0x80000000u ? "w" : "r") + hex8(pc & 0x7fffffffu) + "x" + std::to_string(c);
				std::printf("     pcs:%s\n", ps.c_str());
				i = j;
			}
			trace.clear();
		};
		records("before the long session");
		pointers("before the long session");
		trace.clear();
		traceOn = true;

		// B-195: the editor stalled the eighth job of a session (run 41107833994). Many more jobs in this one session:
		// renames of W61 and copies of it to W63, each must end with what it asked, none given up.
		const auto gaveUpBefore = r.desk->machine().waveWork().gaveUp;
		int jobsOk = 0;
		constexpr int jobs = 24;
		for(int j = 0; j < jobs; ++j)
		{
			const bool rename = (j % 4) != 3;
			const std::string name = "J" + std::to_string(j + 1);
			std::printf("  job %d of %d: %s\n", j + 1, jobs, rename ? ("rename W61 to " + name).c_str() : "copy W61 to W63");
			answers.clear();
			const double jobAt = r.ms();
			trace.clear();
			const bool taken = rename ? cmd(R"({"op":"waveRename","wave":60,"name":")" + name + R"(","id":)" + std::to_string(100 + j) + "}")
				: cmd(R"({"op":"waveCopy","from":60,"to":62,"id":)" + std::to_string(100 + j) + "}");
			check(taken, "job " + std::to_string(j + 1) + " is taken: " + note);
			if(!taken)
				break;
			const double took = settle(90000);
			bool done = !waves.running();
			if(rename)
			{
				const auto d = waves.dumpOf(60) ? ed::decodeMmWave(*waves.dumpOf(60)) : std::nullopt;
				done = done && d && ed::mmWaveName(*d) == name;
			}
			else
				done = done && waves.dumpOf(62) && waves.dumpOf(60) && *waves.dumpOf(62) == ed::mmWavePlaced(*waves.dumpOf(60), 62);
			// B-195: when the read-back's answer came (the machine answers later the more records its flash holds)
			double answeredAt = -1;
			for(const auto& [at, pos] : answers)
				if(pos == (rename ? 60 : 62))
					answeredAt = at - jobAt;
			std::printf("  job %d took %.0f ms of machine time: %s (the read-back answered at %.0f ms)\n", j + 1, took, done ? "done" : "NOT DONE",
				answeredAt);
			if(!done)
			{
				// B-195: what the lost job did (all of it below only when a job is lost)
				std::printf("  B-195 MIDI after job %d: %s; desk status %s\n", j + 1, r.m.hardware().midiIngressState().c_str(),
					ed::json::write(r.desk->status()).c_str());
				std::printf("  B-195 cpu after job %d: %s\n", j + 1, r.m.hardware().cpuState().c_str());
				accesses(("job " + std::to_string(j + 1)).c_str());
				records(("after job " + std::to_string(j + 1) + ", since the long session began").c_str());
				pointers(("after job " + std::to_string(j + 1) + ", since the long session began").c_str());
				const auto d = waves.dumpOf(60) ? ed::decodeMmWave(*waves.dumpOf(60)) : std::nullopt;
				std::printf("  W61 reads back as %s\n", d ? ("\"" + ed::mmWaveName(*d) + "\"").c_str() : "nothing (factory)");
				flashMap("after the job");
				printLcd("after the job");
				// B-195: what the machine does with requests now: the lost position, one that answers (W64), the lost one
				// again after 30 s
				const auto ask = [&](const int _p, const double _ms)
				{
					answers.clear();
					const double at = r.ms();
					std::printf("  B-195 request W%d: before: %s\n", _p + 1, r.m.hardware().midiIngressState().c_str());
					r.out.push_back(ed::mmWaveRequest(static_cast<uint8_t>(_p)));
					std::map<uint32_t, int> pcs;
					int steps = 0;
					while(r.ms() - at < _ms)
					{
						r.run(10);
						drain();
						++pcs[r.m.hardware().getUC().getPC()];
						if(++steps == 1 || steps == 10 || steps == 100)
						{
							std::printf("  B-195 request W%d: at %.0f ms: %s\n", _p + 1, r.ms() - at, r.m.hardware().midiIngressState().c_str());
							std::printf("  B-195 request W%d: cpu %s\n", _p + 1, r.m.hardware().cpuState().c_str());
						}
					}
					std::printf("  B-195 request W%d: after: %s\n", _p + 1, r.m.hardware().midiIngressState().c_str());
					std::vector<std::pair<int, uint32_t>> top;
					for(const auto& [pc, n] : pcs)
						top.emplace_back(n, pc);
					std::sort(top.rbegin(), top.rend());
					std::string ts;
					for(size_t k = 0; k < top.size() && k < 12; ++k)
						ts += " " + hex8(top[k].second) + "x" + std::to_string(top[k].first);
					std::printf("  B-195 request W%d: the PC every 10 ms (%zu places):%s\n", _p + 1, top.size(), ts.c_str());
					double ans = -1;
					for(const auto& [t, pos] : answers)
						if(pos == _p)
							ans = t - at;
					std::printf("  B-195 request W%d: answered at %.0f ms\n", _p + 1, ans);
					accesses(("request W" + std::to_string(_p + 1)).c_str());
				};
				// the CPU around the moment the firmware's MIDI out stopped
				{
					size_t lastMove = 0;
					for(size_t k = 1; k < cpuSamples.size(); ++k)
						if(cpuSamples[k].substr(15, cpuSamples[k].find(" pc") - 15) != cpuSamples[k - 1].substr(15, cpuSamples[k - 1].find(" pc") - 15))
							lastMove = k;
					std::printf("  B-195 the CPU every 10 ms around the last MIDI byte out (sample %zu of %zu):\n", lastMove, cpuSamples.size());
					for(size_t k = lastMove > 30 ? lastMove - 30 : 0; k < cpuSamples.size() && k < lastMove + 15; ++k)
						std::printf("    %s\n", cpuSamples[k].c_str());
				}
				// the stack the loop runs on (an exception frame: format/vector word, then the PC)
				{
					const uint32_t sp = r.m.hardware().getUC().getAReg(7);
					std::string st;
					for(uint32_t k = 0; k < 48; ++k)
					{
						const uint32_t a = sp + 4 * k;
						const uint32_t v = (uint32_t{r.m.read8(a)} << 24) | (uint32_t{r.m.read8(a + 1)} << 16) | (uint32_t{r.m.read8(a + 2)} << 8) | r.m.read8(a + 3);
						st += (k % 8 ? " " : "\n    ") + hex8(v);
					}
					std::printf("  B-195 the stack at %08x:%s\n", sp, st.c_str());
				}
				// every memory access of the CPU for a moment, the fast lane off (what the loop it sits in reads)
				{
					auto& uc = r.m.hardware().getUC();
					const bool lane = uc.memoryFastLane();
					uc.setMemoryFastLane(false);
					uc.setTraceAllAccesses(true);
					traceRaw.clear();
					r.m.run(1);
					uc.setTraceAllAccesses(false);
					uc.setMemoryFastLane(lane);
					std::map<std::tuple<uint32_t, uint32_t, uint8_t>, std::pair<int, uint16_t>> seen;	// pc, addr, kind: count, last value
					for(const auto& a : traceRaw)
					{
						auto& e = seen[{a.pc, a.addr, a.kind}];
						++e.first;
						e.second = a.value;
					}
					std::printf("  B-195 the CPU's accesses for 1 ms at the stall: %zu, %zu kinds\n", traceRaw.size(), seen.size());
					int n = 0;
					for(const auto& [k, e] : seen)
						if(++n <= 40)
							std::printf("    pc %08x %s %08x x%d (last value %04x)\n", std::get<0>(k), std::get<2>(k) == 5 ? "read8 " : std::get<2>(k) == 6 ? "read16"
								: std::get<2>(k) == 7 ? "write8" : std::get<2>(k) == 8 ? "write16" : "flash", std::get<1>(k), e.first, e.second);
					traceRaw.clear();
				}
				const int lost = rename ? 60 : 62;
				const int other = rename ? 62 : 60;
				ask(lost, 3000);
				ask(63, 3000);
				ask(other, 3000);
				r.run(30000);
				drain();
				trace.clear();
				ask(lost, 3000);
				pointers("after the requests");
				// does the machine come back when the MIDI UART sends at once (pacing off, B-010)?
				r.m.hardware().getUC().setMidiTransmitRate(0);
				std::printf("  B-195 MIDI pacing off\n");
				ask(lost, 3000);
				ask(63, 3000);
				// the same flash and patch RAM in a machine booted again (a project loaded again); then with a patch RAM
				// that is empty (the firmware builds its index from the flash alone)
				traceOn = false;
				r.m.hardware().getUC().setFlashAccessTrace(nullptr);
				for(const bool keepPatch : {true, false})
				{
					Machine m2(_rom, "mm", keepPatch ? r.m.hardware().copyPatchRam() : Bytes{}, true, g_mm, {}, {}, r.m.hardware().copyUserFlash());
					m2.run(2000);
					for(const int p : {lost, 63, other})
					{
						const auto a = m2.request(ed::mmWaveRequest(static_cast<uint8_t>(p)), ed::g_mmWaveDump);
						const auto d = a.empty() ? std::nullopt : ed::decodeMmWave(a);
						std::printf("  B-195 rebooted (%s patch RAM): W%d %s\n", keepPatch ? "its" : "an empty", p + 1,
							a.empty() ? "answers nothing" : ("answers, name \"" + (d ? ed::mmWaveName(*d) : std::string("?")) + "\"").c_str());
					}
				}
			}
			check(done, "job " + std::to_string(j + 1) + " of " + std::to_string(jobs) + " in one session ends with what it asked (B-195)");
			if(!done)
				break;
			++jobsOk;
		}
		check(r.desk->machine().waveWork().gaveUp == gaveUpBefore, "no DIGIPRO MGR job given up in the long session (B-195)");
		std::printf("  B-195: %d of %d more jobs in the same session\n", jobsOk, jobs);
	}

	void syxExport(const Bytes& _rom)
	{
		std::puts("syx export");
		const std::string to = std::getenv("SYX_EXPORT_TO") ? std::getenv("SYX_EXPORT_TO") : "mm-export.syx";
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		auto docs = machineDocs(*r.desk);
		// B-026: SYX_BASE_CHANNEL=n (0-15, or 127 = OFF) writes the export's globals with another MIDI base channel
		if(const char* ch = std::getenv("SYX_BASE_CHANNEL"))
			for(auto& [slot, g] : docs.globals)
				g.baseChannel = static_cast<uint8_t>(std::atoi(ch));
		const auto bytes = ed::writeSyx(docs);
		std::ofstream out(to, std::ios::binary);
		out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		check(out.good() && !bytes.empty(), "wrote " + std::to_string(bytes.size()) + " bytes to " + to);
	}

	// P7, B-019: a .syx imported as the session does (mdSyxSession.h): the file's messages to the firmware as they
	// are (the dumps on SYSEX RECV, as the editor's own), then every document read back and compared. The user's own
	// file, read in place (MM_SYX); skipped without it. SYX_KINDS=kit,pattern imports only those; SYX_HW=1 over the
	// HW MIDI engine (the person opens SYSEX RECV and presses SEND: the rig does both). SYX_EXPECT=all: every
	// document must be taken (as it is or in the machine's own form).
	void syxImport(const Bytes& _rom)
	{
		std::puts("syx import (as is)");
		const char* path = std::getenv("MM_SYX");
		const std::string file = path ? path : "";
		std::ifstream in(file, std::ios::binary);
		if(file.empty() || !in) { std::printf("  skip: no file (MM_SYX)\n"); return; }
		const Bytes bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
		const bool hw = std::getenv("SYX_HW") && std::string(std::getenv("SYX_HW")) == "1";
		Rig r(_rom, hw);
		r.msg(R"({"op":"ready"})");
		if(!hw)
			r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		r.run(1000);
		std::printf("  %zu documents loaded\n", r.loaded());

		mdJucePlugin::SyxJob<MmSyxTraits> job;
		const auto preview = job.open(bytes, file, machineDocs(*r.desk), {r.desk->currentPattern(), r.desk->currentKit(), r.desk->currentSong(), r.desk->currentGlobal()});
		g_contract(preview);
		check(preview.find("ok")->asBool(), "the preview opens the file");
		std::printf("  preview: %d messages, %d left out;", static_cast<int>(preview.find("messages")->asNumber()), static_cast<int>(preview.find("skippedCount")->asNumber()));
		for(const auto& [k, list] : preview.find("items")->asObject())
		{
			std::map<std::string, int> formats;
			for(const auto& i : list.asArray())
				++formats[i.find("format")->asString()];
			std::printf(" %s %zu", k.c_str(), list.asArray().size());
			for(const auto& [f, n] : formats)
				std::printf(" [%s x%d]", f.c_str(), n);
		}
		std::printf("\n");
		std::vector<std::string> kinds;
		{
			const std::string k = std::getenv("SYX_KINDS") ? std::getenv("SYX_KINDS") : "global,kit,pattern,song";
			for(const char* kind : {"global", "kit", "pattern", "song", "other"})
				if(k.find(kind) != std::string::npos)
					kinds.emplace_back(kind);
		}
		const ImportTap tap(*r.desk, job);
		// SYX_READBACK=0 (I-038): the tick "Read back and compare" off
		const bool readBack = !(std::getenv("SYX_READBACK") && std::string(std::getenv("SYX_READBACK")) == "0");
		const auto why = job.start(kinds, {}, machineDocs(*r.desk), false, readBack);
		check(why.empty(), "the import starts" + (why.empty() ? std::string() : ": " + why));
		using Phase = mdJucePlugin::SyxJob<MmSyxTraits>::Phase;
		const auto t0 = r.ms();
		double sendAt = -1, readAt = -1;
		std::optional<Value> last;
		bool hwSent = false;
		while(job.running() && r.ms() - t0 < 3600000)
		{
			if(r.desk->isInputReady())
				if(auto p = job.step(r.desk->machine(), r.ms(), hw))
				{
					g_contract(*p);
					last = *p;
					// HW MIDI: the person puts the machine on SYSEX RECV and presses SEND once the import waits for it
					if(hw && !hwSent && !p->find("text")->asString().empty() && p->find("text")->asString().find("SYSEX RECV") != std::string::npos)
					{
						hwSent = true;
						std::puts("  the person opens SYSEX RECV and presses SEND");
						r.userKeys(mmDesk::RecvSession::enterMacro());
						r.run(3000);
						r.msg(R"({"op":"hwSend","id":881})");
					}
				}
			if(sendAt < 0 && job.phase() == Phase::Sending)
				sendAt = r.ms();
			if(readAt < 0 && job.phase() == Phase::Reading)
				readAt = r.ms();
			r.run(10);
		}
		if(readAt < 0)	// I-038: no read-back phase
			std::printf("  import: read before %.1f s, sent in %.1f s, not read back (emulated time)\n", (sendAt - t0) / 1000, (r.ms() - sendAt) / 1000);
		else
			std::printf("  import: read before %.1f s, sent in %.1f s, read back in %.1f s (emulated time)\n", (sendAt - t0) / 1000,
				(readAt - sendAt) / 1000, (r.ms() - readAt) / 1000);
		check(last && last->find("phase")->asString() == "done", "the import ends with a report");
		if(!last)
			return;
		std::printf("  report: %s\n", last->find("text")->asString().c_str());
		if(!readBack)
		{
			// I-038: Send, then done: nothing read back, nothing called imported; Verify only then finds the file on the machine
			const auto text = last->find("text")->asString();
			const auto& rep = *last->find("report");
			check(!last->find("readBack")->asBool() && !rep.find("readBack")->asBool() && rep.find("sent")->asNumber() > 0
				&& text.find("not read back") != std::string::npos && text.find("imported") == std::string::npos, "read-back off: the report says sent, not read back");
			check(job.outcomes().empty() && readAt < 0, "read-back off: no Reading phase, no outcome");
			r.run(2000);
			mdJucePlugin::SyxJob<MmSyxTraits> verify;
			verify.open(bytes, file, machineDocs(*r.desk), {r.desk->currentPattern(), r.desk->currentKit(), r.desk->currentSong(), r.desk->currentGlobal()});
			const ImportTap vtap(*r.desk, verify);
			check(verify.start(kinds, {}, machineDocs(*r.desk), true).empty(), "Verify only starts");
			const auto tv = r.ms();
			while(verify.running() && r.ms() - tv < 3600000)
			{
				if(r.desk->isInputReady())
					verify.step(r.desk->machine(), r.ms(), hw);
				r.run(10);
			}
			std::map<std::string, int> held;
			for(const auto& [item, o] : verify.outcomes())
				++held[ed::syxOutcomeName(o)];
			check(held["taken"] > 0 && held["no reply"] == 0, "the machine holds the file after an import that was not read back (" + std::to_string(held["taken"]) + " of "
				+ std::to_string(verify.outcomes().size()) + " the same)");
			return;
		}
		int n = 0;
		for(const auto& i : last->find("report")->find("items")->asArray())
			if(n++ < 24)
				std::printf("    %s\n", i.find("text")->asString().c_str());
		std::map<std::string, int> outcomes;
		std::map<std::string, std::map<std::string, int>> perKind;
		for(const auto& [item, o] : job.outcomes())
		{
			++outcomes[ed::syxOutcomeName(o)];
			++perKind[ed::syxKindName(item.kind)][ed::syxOutcomeName(o)];
		}
		for(const auto& [k, m] : perKind)
		{
			std::printf("  %s:", k.c_str());
			for(const auto& [o, c] : m)
				std::printf(" %s %d", o.c_str(), c);
			std::printf("\n");
		}
		// SYX_DIFF=1: what differs between the file's document and the machine's, per JSON field (the first few)
		if(std::getenv("SYX_DIFF"))
		{
			const auto f = ed::parseSyx(bytes);
			int shown = 0;
			for(const auto& [item, o] : job.outcomes())
			{
				if(o == ed::SyxOutcome::Taken || shown >= 6)
					continue;
				Value a, b;
				if(item.kind == ed::SyxKind::Pattern && f.mm.patterns.count(item.slot) && r.desk->pattern(item.slot)) { a = ed::mmPatternToJson(f.mm.patterns.at(item.slot)); b = ed::mmPatternToJson(*r.desk->pattern(item.slot)); }
				else if(item.kind == ed::SyxKind::Kit && f.mm.kits.count(item.slot) && r.desk->kit(item.slot)) { a = ed::mmKitToJson(f.mm.kits.at(item.slot)); b = ed::mmKitToJson(*r.desk->kit(item.slot)); }
				else if(item.kind == ed::SyxKind::Global && f.mm.globals.count(item.slot) && machineDocs(*r.desk).globals.count(item.slot)) { a = ed::mmGlobalToJson(f.mm.globals.at(item.slot)); b = ed::mmGlobalToJson(machineDocs(*r.desk).globals.at(item.slot)); }
				else continue;
				++shown;
				std::string d;
				for(const auto& [key, v] : a.asObject())
					if(const auto* w = b.find(key); !w || *w != v)
						d += " " + key + (d.size() < 300 && v.isNumber() && w && w->isNumber() ? "=" + std::to_string(static_cast<int>(v.asNumber())) + "->" + std::to_string(static_cast<int>(w->asNumber())) : "");
				std::printf("    diff %s %d (%s):%s\n", ed::syxKindName(item.kind), item.slot + 1, ed::syxOutcomeName(o), d.c_str());
			}
		}
		check(outcomes["no reply"] == 0, "every document of the file is read back (" + std::to_string(outcomes["no reply"]) + " without a reply)");
		check(outcomes["taken"] > 0, "documents are imported (" + std::to_string(outcomes["taken"]) + ")");
		if(std::getenv("SYX_EXPECT") && std::string(std::getenv("SYX_EXPECT")) == "all")
			check(outcomes["ignored"] == 0 && outcomes["differs"] == 0 && outcomes["unknown"] == 0, "the machine took every document of the file");
		// the desk's documents are what the machine took
		r.run(2000);
		size_t same = 0, total = 0;
		std::string off;
		const auto f = ed::parseSyx(bytes);
		for(const auto& [item, o] : job.outcomes())
		{
			if(o != ed::SyxOutcome::Taken)
				continue;
			++total;
			if(ed::syxCanonical(machineDocs(*r.desk), item.kind, item.slot) == ed::syxCanonical(f.mm, item.kind, item.slot))
				++same;
			else if(off.size() < 80)
				off += std::string(" ") + ed::syxKindName(item.kind) + std::to_string(item.slot + 1);
		}
		check(same == total, "the desk's documents are what the machine took (" + std::to_string(same) + " of " + std::to_string(total) + ")" + off);
		check(r.desk->coreState().history().size() == 0, "an import is no undo step (the machine took a dump, nothing was edited)");
		// B-026: the editor still plays the machine after the import (a synth track's mute is CC 3 on its channel)
		if(!hw)
		{
			r.run(1000);
			const auto& gs = r.desk->documents().globals;
			const auto doc = lastMachine(r);
			const auto* g = doc.find("global");
			const auto* active = g ? g->find("current") : nullptr;
			int base = -1, span = 16;
			if(active && active->isNumber() && gs.count(static_cast<uint8_t>(active->asNumber())))
			{
				base = gs.at(static_cast<uint8_t>(active->asNumber())).baseChannel;
				span = gs.at(static_cast<uint8_t>(active->asNumber())).channelSpan;
			}
			r.msg(R"({"op":"mute","t":2,"on":true})");
			const bool taken = r.lastResult().find("ok")->asBool();
			r.run(600);
			const bool landed = ((r.tel.mutes.load() >> 2) & 1) == 1;
			std::printf("  after the import: base channel %d, span %d, mute %s, machine mutes %04x\n", base, span, taken ? "taken" : "refused", unsigned(r.tel.mutes.load()));
			if(base > 15 || span <= 2)
				check(!taken && r.tel.mutes.load() == 0, "no channel for T3 (base OFF or CHANNEL SPAN): the page's mute is refused with the reason, nothing muted");
			else
			{
				check(taken && landed, "after the import a page mute lands in the machine's mute set");
				r.msg(R"({"op":"play"})");
				r.run(1500);
				check(((r.tel.mutes.load() >> 2) & 1) == 1, "and stays muted while the machine plays");
				r.msg(R"({"op":"stop"})");
				r.run(400);
				r.msg(R"({"op":"mute","t":2,"on":false})");
				r.run(600);
			}
		}
	}

	// B-031: a pick as the page makes it ("select"; a question answered as the person would). The question's name.
	std::string pickPattern(Rig& _r, const int _slot)
	{
		const auto from = _r.page.size();
		_r.msg(R"({"op":"select","p":)" + std::to_string(_slot) + "}");
		for(size_t i = from; i < _r.page.size(); ++i)
		{
			if(_r.page[i].find("type")->asString() != "ask")
				continue;
			Value c = *_r.page[i].find("command");
			c.put("force", true);
			_r.msg(ed::json::write(c));
			return _r.page[i].find("ask")->asString();
		}
		return {};
	}

	// What is wrong after a pick of _slot, or nothing: the machine reports it within _waitMs (its status reply), the
	// desk says so with no pattern left queued, and the page's pattern is the file's.
	std::string pickedWrong(Rig& _r, const ed::MmDocuments& _file, const int _slot, const double _waitMs)
	{
		const auto slot = static_cast<uint8_t>(_slot);
		const auto name = ed::mmPatternName(slot);
		const auto t0 = _r.ms();
		while(_r.machinePattern != _slot && _r.ms() - t0 < _waitMs)
			_r.run(10);
		if(_r.machinePattern != _slot)
			return name + ": the machine stays on " + (_r.machinePattern >= 0
				? ed::mmPatternName(static_cast<uint8_t>(_r.machinePattern)) : "?");
		const auto queued = [&]
		{
			const auto doc = lastMachine(_r);
			const auto* p = doc.isObject() ? doc.find("pattern") : nullptr;
			const auto* q = p ? p->find("queued") : nullptr;
			return q && !q->isNull();
		};
		const auto same = [&]
		{
			return ed::syxCanonical(machineDocs(*_r.desk), ed::SyxKind::Pattern, slot) == ed::syxCanonical(_file,
				ed::SyxKind::Pattern, slot);
		};
		const auto t1 = _r.ms();
		while(!(_r.desk->currentPattern() == _slot && !queued() && same()) && _r.ms() - t1 < 3000)
			_r.run(10);
		if(_r.desk->currentPattern() != _slot)
			return name + ": the machine plays it, the desk says " + std::to_string(_r.desk->currentPattern());
		if(queued())
			return name + ": a pattern stays queued on the page";
		if(!same())
			return name + ": the page's pattern is not the file's";
		return {};
	}

	// B-031 on the Monomachine (mdDeskFirmwareTest syxpick has the story): the user's own backup (MM_SYX, read in
	// place) on a fresh machine. 1. 0.3.4's import as it reached the desk (every kit, pattern and song a "set" of one
	// gesture, four every 10 ms) and a pick 2 s later: it reaches the machine once the dumps have passed. 2. The
	// editor's import as the session runs it (kits, patterns, songs) with a pick every few seconds while it runs; then
	// A01..B16 and some of every bank stopped, three while playing, and a second import: each pick reaches the
	// machine and the desk.
	void syxPick(const Bytes& _rom, const Bytes& _bytes, const std::string& _fileName)
	{
		std::puts("syx import, then patterns picked (B-031)");
		const auto file = ed::parseSyx(_bytes);
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		r.run(1000);
		std::vector<std::string> asks;
		const auto pickAll = [&](const std::vector<int>& _slots, const double _waitMs)
		{
			std::vector<std::string> wrong;
			for(const int p : _slots)
			{
				if(const auto ask = pickPattern(r, p); !ask.empty())
					asks.push_back(ed::mmPatternName(static_cast<uint8_t>(p)) + " " + ask);
				if(const auto why = pickedWrong(r, file.mm, p, _waitMs); !why.empty())
					wrong.push_back(why);
			}
			return wrong;
		};
		const auto list = [](const std::vector<std::string>& _items)
		{
			std::string t;
			for(size_t i = 0; i < _items.size() && i < 6; ++i)
				t += (i ? "; " : ": ") + _items[i];
			return t;
		};

		// 1. 0.3.4's import as it reached the desk; a pattern picked 2 s later
		size_t sets = 0, refused = 0;
		std::set<int> patternsSet;
		const auto set = [&](const char* _kind, const Value& _doc, const int _pattern)
		{
			r.msg(std::string(R"({"op":"set","g":4777,"kind":")") + _kind + R"(","doc":)" + ed::json::write(_doc)
				+ "}");
			// what the editor's checks refuse stays out, as 0.3.4 left it out
			if(!r.lastResult().find("ok")->asBool())
				++refused;
			else if(_pattern >= 0)
				patternsSet.insert(_pattern);
			if(++sets % 4 == 0)
				r.run(10);
		};
		for(const auto& [slot, k] : file.mm.kits) set("kit", ed::mmKitToJson(k), -1);
		for(const auto& [slot, p] : file.mm.patterns) set("pattern", ed::mmPatternToJson(p), slot);
		for(const auto& [slot, g] : file.mm.songs) set("song", ed::mmSongToJson(g), -1);
		r.run(2000);
		const auto before = r.machinePattern;
		const auto tp = r.ms();
		const auto target = patternsSet.lower_bound(9);
		const int pick = target == patternsSet.end() ? 9 : *target;
		pickPattern(r, pick);
		const auto why = pickedWrong(r, file.mm, pick, 300000);
		std::printf("  %zu documents set at once (%zu refused); %s picked 2 s later (the machine on %d): %s after %.1f "
			"s\n", sets, refused,
			ed::mmPatternName(static_cast<uint8_t>(pick)).c_str(), before, why.empty() ? "switched" : why.c_str(),
			(r.ms() - tp) / 1000);
		check(why.empty(),
			"a pick while the editor's stream holds a whole backup reaches the machine once the dumps have passed"
			+ (why.empty() ? std::string() : ": " + why));
		for(int i = 0; i < 600 && r.desk->machine().busy(); ++i)
			r.run(100);

		// 2. the editor's import (0.3.5), then picks
		const auto import = [&](const std::vector<std::string>& _kinds, const bool _pickWhile)
		{
			mdJucePlugin::SyxJob<MmSyxTraits> job;
			job.open(_bytes, _fileName, machineDocs(*r.desk), {r.desk->currentPattern(), r.desk->currentKit(),
				r.desk->currentSong(), r.desk->currentGlobal()});
			const ImportTap tap(*r.desk, job);
			check(job.start(_kinds, {}, machineDocs(*r.desk)).empty(), "the import starts");
			const auto t0 = r.ms();
			const auto step = [&] { if(r.desk->isInputReady()) job.step(r.desk->machine(), r.ms(), false); r.run(10); };
			std::vector<std::string> wrong;
			int picks = 0;
			// a pick every 4 s while the import sends and reads back; each must reach the machine within 5 s
			while(job.running() && r.ms() - t0 < 3600000)
			{
				step();
				if(!_pickWhile || r.ms() - t0 < 2000.0 + 4000.0 * picks)
					continue;
				const int p = (picks++ * 5 + 9) % 64;
				pickPattern(r, p);
				const auto tq = r.ms();
				while(r.machinePattern != p && r.ms() - tq < 5000)
					step();
				if(r.machinePattern != p)
					wrong.push_back(ed::mmPatternName(static_cast<uint8_t>(p)) + " picked "
						+ std::to_string(static_cast<int>((tq - t0) / 1000))
						+ " s into the import: the machine stays on " + std::to_string(r.machinePattern));
			}
			const auto report = job.progress();
			std::map<std::string, int> outcomes;
			for(const auto& [item, o] : job.outcomes())
				++outcomes[ed::syxOutcomeName(o)];
			std::printf("  import %s in %.1f s (emulated), %d picks while it ran: %s\n", _kinds.size() > 1
				? "of kits, patterns and songs" : "of patterns",
				(r.ms() - t0) / 1000, picks, report.find("text")->asString().c_str());
			check(report.find("phase")->asString() == "done" && outcomes["no reply"] == 0,
				"the import ends and every document is read back");
			if(_pickWhile)
				check(wrong.empty(), "every pick while the import runs reaches the machine ("
					+ std::to_string(picks - static_cast<int>(wrong.size())) + " of "
					+ std::to_string(picks) + ")" + list(wrong));
			for(int i = 0; i < 100 && r.desk->machine().busy(); ++i)
				r.run(100);
			r.run(1000);
		};
		asks.clear();
		import({"kit", "pattern", "song"}, true);
		std::vector<int> slots;
		for(int p = 0; p < 32; ++p)
			slots.push_back(p);
		for(const int p : {32, 63, 64, 100, 127, 0})
			slots.push_back(p);
		auto wrong = pickAll(slots, 4000);
		check(wrong.empty(),
			"after the import, A01..B16 and some of every bank picked stopped: each reaches the machine and the desk ("
			+ std::to_string(slots.size() - wrong.size()) + " of " + std::to_string(slots.size()) + ")" + list(wrong));
		r.msg(R"({"op":"play"})");
		r.run(1500);
		wrong = pickAll({1, 17, 5}, 30000);
		check(wrong.empty(), "and three picked while it plays, each at the pattern's end" + list(wrong));
		r.msg(R"({"op":"stop"})");
		r.run(1000);
		import({"pattern"}, false);
		wrong = pickAll({3, 20, 0}, 4000);
		check(wrong.empty(), "after a second import too" + list(wrong));
		check(asks.empty(), "no pick after an import asks a question (" + std::to_string(asks.size()) + ")"
			+ list(asks));
	}

	// Zero crossings per second / 2 over a window of the left channel.
	double frequency(const std::vector<float>& _l, const size_t _from, const size_t _n)
	{
		int crossings = 0;
		for(size_t i = _from + 1; i < _from + _n && i < _l.size(); ++i)
			crossings += (_l[i - 1] < 0) != (_l[i] < 0);
		return crossings * 0.5 * g_rate / static_cast<double>(_n);
	}

	double rmsAt(const std::vector<float>& _l, const size_t _from, const size_t _n)
	{
		double e = 0;
		for(size_t i = _from; i < _from + _n && i < _l.size(); ++i)
			e += double(_l[i]) * _l[i];
		return std::sqrt(e / static_cast<double>(_n));
	}

	// Trigless and pitchless trigs as the firmware plays them (a sine on track 1).
	void trigKinds(const Bytes& _rom)
	{
		std::puts("trig kinds");
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		// Kit: T1 GND-SIN, a short amp envelope; the other tracks silent.
		auto k = *r.desk->workingKit();
		k.machines[0] = 1;
		k.tracks[0].pages[0] = {0, 0, 0, 0, 0, 0, 0, 64};		// GND-SIN: TUNE centre
		k.tracks[0].pages[1] = {0, 0, 24, 0, 0, 110, 64, 0};	// ATK HOLD DEC REL DIST VOL PAN PORT
		k.tracks[0].pages[2] = {0, 127, 0, 0, 0, 0, 64, 64};	// open filter
		k.tracks[0].pages[3] = {64, 64, 0, 0, 64, 0, 0, 0};		// no delay
		for(size_t pg = 4; pg < 7; ++pg)
			k.tracks[0].pages[pg][7] = 0;						// LFO depth 0
		for(size_t t = 1; t < 6; ++t)
			k.levels[t] = 0;
		k.levels[0] = 120;
		r.msg(R"({"op":"set","kind":"workingKit","doc":)" + ed::json::write(ed::mmKitToJson(k)) + "}");
		r.run(800);
		{
			const auto& w = *r.desk->workingKit();
			std::printf("  working kit: T1 machine %d levels %d %d %d %d %d %d, AMP %d %d %d\n", w.machines[0], w.levels[0], w.levels[1],
				w.levels[2], w.levels[3], w.levels[4], w.levels[5], w.tracks[0].pages[1][0], w.tracks[0].pages[1][2], w.tracks[0].pages[1][5]);
		}
		// Pattern E01 (empty): 16 steps.
		auto p = *r.desk->pattern(64);
		p.length = 16;
		const auto full = [&](const size_t _s, const uint8_t _note)
		{
			p.pitch[0] |= ed::mmStepBit(_s);
			p.amp[0] |= ed::mmStepBit(_s);
			p.filter[0] |= ed::mmStepBit(_s);
			p.lfo[0] |= ed::mmStepBit(_s);
			p.notes[0][_s] = _note;
		};
		full(0, 48);							// C-3, a full trig
		p.pitch[0] |= ed::mmStepBit(4);			// step 5: trigless, pitch 72
		p.notes[0][4] = 72;
		p.pitch[0] |= ed::mmStepBit(8);			// step 9: pitchless (envelopes, no note)
		p.amp[0] |= ed::mmStepBit(8);
		p.filter[0] |= ed::mmStepBit(8);
		p.lfo[0] |= ed::mmStepBit(8);
		full(12, 60);							// step 13: C-4
		check(ed::validate(p).empty(), "the trig-kind pattern validates");
		r.msg(R"({"op":"set","kind":"pattern","doc":)" + ed::json::write(ed::mmPatternToJson(p)) + "}");
		r.run(1500);
		check(r.desk->pattern(64) && ed::encodeMmPattern(*r.desk->pattern(64)) == ed::encodeMmPattern(p), "stored as sent");
		r.msgConfirmed(R"({"op":"select","p":64})");
		r.run(300);
		r.msg(R"({"op":"tempo","bpm":133})");
		r.run(100);
		r.desk->onTelemetry(r.readTelemetry());
		check(r.readTelemetry().tempo == 133 * 24, "tempo 133 read back from RAM (0x2bc2a6)");
		r.msg(R"({"op":"tempo","bpm":120})");
		r.run(100);
		check(r.readTelemetry().tempo == 120 * 24, "tempo 120 read back from RAM");
		// Play; skip the first pass, then note where each step of the second pass starts.
		r.msg(R"({"op":"play"})");
		int last = -1, passes = 0;
		uint64_t stepStart[16]{};
		while(passes < 3)
		{
			r.run(2);
			const int st = r.tel.step.load();
			if(st == last || st < 0 || st > 15)
				continue;
			if(st == 0)
				++passes;
			if(passes == 2)
				stepStart[st] = r.m.now();
			last = st;
		}
		const auto& l = r.m.left();
		if(std::getenv("MMDESK_TRACE"))
			for(uint64_t f = stepStart[0]; f < stepStart[15] + g_rate / 8; f += g_rate / 80)
			{
				int st = 0;
				for(int k = 0; k < 16; ++k) if(stepStart[k] && stepStart[k] <= f) st = k;
				std::printf("    t %6.1f ms step %2d rms %.4f f %.0f\n", (f - stepStart[0]) * 1000.0 / g_rate, st,
					rmsAt(l, static_cast<size_t>(f), g_rate / 80), frequency(l, static_cast<size_t>(f), g_rate / 80));
			}
		// Measured (MM-P2-RESULT §3): an envelope's attack is heard about a step and 50 ms after
		// the playhead byte reaches its step; a pitch change on a trigless step is heard at once.
		const size_t slice = g_rate / 80;	// 12.5 ms
		const auto maxRms = [&](const uint64_t _a, const uint64_t _b)
		{
			double m = 0;
			for(auto f = _a; f + slice <= _b; f += slice)
				m = std::max(m, rmsAt(l, static_cast<size_t>(f), slice));
			return m;
		};
		const auto freq = [&](const uint64_t _a, const uint64_t _b)
		{
			return frequency(l, static_cast<size_t>(_a), static_cast<size_t>(_b - _a));
		};
		const auto step = g_rate / 8;	// 125 ms at 120 BPM
		const double before4 = rmsAt(l, static_cast<size_t>(stepStart[4] - slice), slice);
		const double trigless = maxRms(stepStart[5], stepStart[8]);	// after the pitch change
		const double fTrigless = freq(stepStart[5], stepStart[8]);
		const double before8 = rmsAt(l, static_cast<size_t>(stepStart[9] - slice), slice);
		const double pitchless = maxRms(stepStart[9], stepStart[11]);
		const double fPitchless = freq(stepStart[10], stepStart[12]);
		const double fFull = freq(stepStart[14], stepStart[15] + step);
		const double fullRms = maxRms(stepStart[13], stepStart[15]);
		std::printf("  trigless step 5: rms %.4f before, max %.4f after, %.0f Hz | pitchless step 9: %.4f -> %.4f, %.0f Hz | full step 13: max %.4f, %.0f Hz\n",
			before4, trigless, fTrigless, before8, pitchless, fPitchless, fullRms, fFull);
		check(trigless < before4 * 1.2, "a trigless trig fires no envelope: the note keeps decaying");
		check(std::abs(fTrigless - 520) < 60, "a trigless trig still changes the pitch (to C-5)");
		check(pitchless > before8 * 2.5, "a pitchless trig fires the envelopes");
		check(std::abs(fPitchless - fTrigless) < 60, "a pitchless trig keeps the pitch before it");
		check(fullRms > before8 * 2.5 && std::abs(fFull - fTrigless) > 150, "a full trig plays its own note");
	}

	// The last message of a type the page got (a null Value when none).
	Value lastOf(const Rig& _r, const char* _type)
	{
		for(auto it = _r.page.rbegin(); it != _r.page.rend(); ++it)
			if(it->find("type")->asString() == _type)
				return *it;
		return {};
	}

	// MM-P4 (ported onto the P6 desk in P8): POLY, MIDI track mutes, RECORD, MULTI TRIG and PORTAMENTO in
	// the kit, the MULTI MAP, another song.
	void intents(Rig& r);

	void p4(const Bytes& _rom)
	{
		std::puts("p4");
		Rig r(_rom);
		std::map<int, int> noteOns;	// channel -> note ons from the machine's MIDI out
		r.m.onMidi = [&](const synthLib::SMidiEvent& _e) { if((_e.a & 0xf0) == 0x90 && _e.c) ++noteOns[_e.a & 0x0f]; };
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();

		// POLY: SET STATUS 0x20, read back by status.
		r.msg(R"({"op":"poly","on":true})");
		r.run(1500);
		const auto poly = lastMachine(r).find("poly");
		check(poly && poly->isBool() && poly->asBool(), "POLY on (SET STATUS 0x20, status reads 1)");
		r.msg(R"({"op":"poly","on":false})");
		r.run(1500);
		check(lastMachine(r).find("poly")->isBool() && !lastMachine(r).find("poly")->asBool(), "POLY off again");
		// 0.3.5: the Song page's PATTERN | SONG switch: SET STATUS 0x10, the status read back
		const auto songMode = [&] { const auto d = lastMachine(r); const auto* s = d.find("song"); const auto* m = s ? s->find("songMode") : nullptr; return m && m->isBool() ? (m->asBool() ? 1 : 0) : -1; };
		r.msg(R"({"op":"seqMode","song":true})");
		r.run(1500);
		const int inSong = songMode();
		r.msg(R"({"op":"seqMode","song":false})");
		r.run(1500);
		std::printf("  sequencer mode: SONG -> %d, PATTERN -> %d\n", inSong, songMode());
		check(inSong == 1 && songMode() == 0, "seqMode: SONG mode and back to PATTERN mode, read back by status");

		// A pattern with MIDI track 1 notes every 4 steps (E01).
		auto p = *r.desk->pattern(64);
		p.length = 16;
		for(size_t t = 0; t < 6; ++t)
			p.amp[t] = p.filter[t] = p.lfo[t] = p.pitch[t] = p.chord[t] = p.midiTrig[t] = p.midiNote[t] = 0;
		for(auto& m : p.lockMasks) m.fill(0);
		p.lockRowCount = 0;
		p.chordNoteCount = 0;
		p.midiNoteCount = 0;
		for(uint8_t st = 0; st < 16; st += 4)
		{
			p.midiTrig[0] |= ed::mmStepBit(st);
			p.midiNote[0] |= ed::mmStepBit(st);
			p.midiNotes[p.midiNoteCount++] = ed::mmNoteEntryWord({0, st, 60});
		}
		const auto problems = ed::validate(p);
		check(problems.empty(), "the MIDI pattern validates" + (problems.empty() ? std::string() : ": " + problems.front()));
		r.msg(R"({"op":"set","kind":"pattern","doc":)" + ed::json::write(ed::mmPatternToJson(p)) + "}");
		r.run(1500);
		r.msgConfirmed(R"({"op":"select","p":64})");
		r.run(300);
		const auto g = *r.desk->global(static_cast<uint8_t>(std::max(0, r.desk->currentGlobal())));
		const int ch = g.midiSeqChannels[0] & 15;
		r.msg(R"({"op":"play"})");
		r.run(2000);
		noteOns.clear();
		r.run(2000);
		const int before = noteOns[ch];
		check(before >= 3, "MIDI track 1 plays on channel " + std::to_string(ch + 1) + " (" + std::to_string(before) + " notes in 2 s)");
		r.msg(R"({"op":"muteMidi","t":0,"on":true})");
		r.run(800);
		check(((r.tel.mutes.load() >> 6) & 1) == 1, "MIDI track 1 muted through the MUTE window (RAM 0x2bfedd)");
		check(lastMachine(r).find("mutes")->find("midi")->asNumber() == 1, "and the machine document shows it");
		noteOns.clear();
		r.run(2000);
		check(noteOns[ch] == 0, "muted: no notes on its channel (" + std::to_string(noteOns[ch]) + ")");
		r.msg(R"({"op":"muteMidi","t":0,"on":false})");
		r.run(800);
		noteOns.clear();
		r.run(2000);
		check(((r.tel.mutes.load() >> 6) & 1) == 0 && noteOns[ch] >= 3, "unmuted: its notes again (" + std::to_string(noteOns[ch]) + ")");
		// Taken back at once (the page's self-test does this): the second press follows the first's keys, so the
		// track ends unmuted (it stayed muted while the desk compared with memory alone).
		r.msg(R"({"op":"muteMidi","t":0,"on":true})");
		r.msg(R"({"op":"muteMidi","t":0,"on":false})");
		r.run(1200);
		check(((r.tel.mutes.load() >> 6) & 1) == 0 && lastMachine(r).find("mutes")->find("midi")->asNumber() == 0,
			"a mute taken back at once: unmuted in RAM and in the machine document");
		// Synth track mute: CC 3 through the mute parameter; the RAM shows it.
		r.msg(R"({"op":"mute","t":2,"on":true})");
		r.run(300);
		check(((r.tel.mutes.load() >> 2) & 1) == 1 && lastMachine(r).find("mutes")->find("synth")->asNumber() == 4,
			"synth track 3 muted (CC 3, RAM 0x2bfeb5), shown in the machine document");
		r.msg(R"({"op":"mute","t":2,"on":false})");
		r.run(300);

		// RECORD while playing: a note on track 1's channel is recorded into the pattern.
		const auto trigsBefore = r.desk->pattern(64)->pitch[0];
		r.msg(R"({"op":"record","mode":"live"})");
		r.run(500);
		check(r.tel.recording.load() == 2, "LIVE RECORDING on (RECORD + PLAY; RAM 0x2bff01)");
		check(lastOf(r, "telemetry").find("record")->asString() == "live", "the telemetry says live");
		const uint8_t base = g.baseChannel & 15;
		r.out.push_back({static_cast<uint8_t>(0x90 | base), 67, 100});
		r.run(120);
		r.out.push_back({static_cast<uint8_t>(0x80 | base), 67, 0});
		r.run(1500);
		r.msg(R"({"op":"record","mode":"off"})");
		r.run(2500);
		check(r.tel.recording.load() == 0, "recording off (RECORD twice)");
		const auto trigsAfter = r.desk->pattern(64)->pitch[0];
		check(trigsAfter != trigsBefore, "the live-recorded note is in the pattern read back (T1 trigs " + std::to_string(trigsBefore) + " -> " + std::to_string(trigsAfter) + ")");
		r.msg(R"({"op":"stop"})");
		r.run(500);
		// GRID RECORDING (stopped): the machine's TRIG keys write steps; the desk reads them back.
		r.msg(R"({"op":"record","mode":"grid"})");
		r.run(500);
		check(r.tel.recording.load() == 1, "GRID RECORDING on (RECORD; RAM 0x26bbb3)");
		const auto gridBefore = r.desk->pattern(64)->pitch[0];
		{
			const auto pk = *md::panelPacket(g_mm, md::PanelControl::Trigger12);
			r.panel.emplace_back(r.m.now() + 64, pk);
			r.panel.emplace_back(r.m.now() + 64 + 441, md::PanelPacket{pk.row, 0});
		}
		r.run(2500);
		check(r.desk->pattern(64)->pitch[0] == (gridBefore ^ ed::mmStepBit(11)), "a TRIG key in GRID RECORDING is read back while recording");
		r.msg(R"({"op":"record","mode":"off"})");
		r.run(600);
		check(r.tel.recording.load() == 0, "GRID RECORDING off");

		// MULTI TRIG and PORTAMENTO: kit fields without a live message (dump + LOAD KIT).
		auto k = *r.desk->workingKit();
		k.multiTrigMode = 1;
		k.multiTrigTiming = 3;
		k.splitKey = 48;
		k.splitTrack = 2;
		k.portamentoMask = static_cast<uint8_t>(k.portamentoMask & ~1);
		r.msg(R"({"op":"set","kind":"workingKit","doc":)" + ed::json::write(ed::mmKitToJson(k)) + "}");
		r.run(3000);
		const auto& w = *r.desk->workingKit();
		check(w.multiTrigMode == 1 && w.multiTrigTiming == 3 && w.splitKey == 48 && w.splitTrack == 2, "MULTI TRIG mode, timing and zones in the working kit");
		check((w.portamentoMask & 1) == 0, "PORTAMENTO ONLY LEGATO on track 1 in the working kit");

		// MULTI MAP: range 1 offset 2, length 8, transpose -3, timing 4/16, pattern A03.
		auto gl = g;
		gl.multiMap[1][0] = 2;
		gl.multiMap[2][0] = 2;
		gl.multiMap[3][0] = 8;
		gl.multiMap[4][0] = static_cast<uint8_t>(-3);
		gl.multiMap[5][0] = 3;
		r.msg(R"({"op":"set","kind":"global","doc":)" + ed::json::write(ed::mmGlobalToJson(gl)) + "}");
		r.run(3000);
		check(r.desk->global(gl.position) && *r.desk->global(gl.position) == gl, "MULTI MAP fields stored and read back");

		// Another song than the machine's: its slot is edited, LOAD SONG makes it the machine's.
		auto s = *r.desk->song(r.lastSong());
		s.rows[0].bytes = {};
		s.rows[0].bytes[0] = 5;
		s.rows[0].bytes[ed::mmSongRow::g_length] = 16;
		s.rows[0].bytes[22] = s.rows[0].bytes[23] = 0xff;
		s.rows[1].bytes = {};
		s.rows[1].bytes[0] = 0xff;
		s.rows[1].bytes[22] = s.rows[1].bytes[23] = 0xff;
		r.msg(R"({"op":"set","kind":"song","doc":)" + ed::json::write(ed::mmSongToJson(s)) + "}");
		r.run(1500);
		check(r.desk->song(r.lastSong()) && r.desk->song(r.lastSong())->rows[0].bytes[0] == 5, "the last song (not the machine's) edited and read back");
		r.msg(R"({"op":"loadSong","s":)" + std::to_string(r.lastSong()) + "}");
		r.run(1500);
		check(r.desk->currentSong() == r.lastSong(), "LOAD SONG: the last song is the machine's");

		// Undo reaches a library slot write (P6: the core's one history).
		const auto k99 = *r.desk->kit(99);
		auto k99b = k99;
		k99b.name = {'U', 'N', 'D', 'O', 'M', 'E'};
		r.msg(R"({"op":"set","g":900,"kind":"kit","doc":)" + ed::json::write(ed::mmKitToJson(k99b)) + "}");
		r.run(2500);
		check(r.desk->kit(99)->name == k99b.name, "a kit written into K100 (a library slot)");
		r.msg(R"({"op":"undo"})");
		r.run(2500);
		check(r.desk->kit(99)->name == k99.name, "undo writes K100 back");

		intents(r);
	}

	// DESIGN-UNIFY.md phases 4-7 on the firmware: the Sound, Perform, global, Song and library gestures as intents
	// (mmDeskEdit.cpp), each read back from the machine (memory for the kit that plays, dumps for the slots).
	void intents(Rig& r)
	{
		std::puts("intents: Sound, Perform, the global, Song and the library");
		const auto kitId = r.desk->currentKit();
		const auto k = std::to_string(kitId);
		// MACHINE: a machine on track 5 with its start values (assign machine 0x5B, then its SYN page)
		r.msg(R"({"op":"machine","g":910,"k":)" + k + R"(,"t":4,"model":3,"keepFx":true})");
		r.run(3000);
		{
			const auto& w = *r.desk->workingKit();
			check(w.machines[4] == 3 && w.tracks[4].pages[0][7] == 64, "machine: SID-6581 on track 5 in the working kit (memory), TUNE at its start");
		}
		// ASSIGN, MULTI TRIG, PORTAMENTO: no live message (a dump to the kit's slot, LOAD KIT), one gesture each
		r.msg(R"({"op":"assign","g":911,"k":)" + k + R"(,"t":0,"src":2,"row":0,"page":3,"dest":1,"add":20})");
		r.run(4000);
		{
			const auto& w = *r.desk->workingKit();
			check(w.assignPage[0][4] == 3 && w.assignDest[0][4] == 1 && w.assignAdd[0][4] == 20, "assign: JOY U row 1 of track 1 in the working kit (memory)");
		}
		r.msg(R"({"op":"multiTrig","g":912,"k":)" + k + R"(,"mode":1,"splitKey":50,"splitTrack":3,"timing":3})");
		r.run(4000);
		{
			const auto& w = *r.desk->workingKit();
			check(w.multiTrigMode == 1 && w.splitKey == 50 && w.splitTrack == 3 && w.multiTrigTiming == 3,
				"multiTrig in the working kit (memory): mode " + std::to_string(w.multiTrigMode) + " key " + std::to_string(w.splitKey)
				+ " track " + std::to_string(w.splitTrack) + " timing " + std::to_string(w.multiTrigTiming));
		}
		const auto port0 = r.desk->workingKit()->portamentoMask;
		r.msg(R"({"op":"portamento","g":913,"k":)" + k + R"(,"t":1,"v":"legato"})");
		r.run(4000);
		check(r.desk->workingKit()->portamentoMask == (port0 & ~2), "portamento: track 2 ONLY LEGATO in the working kit (memory): "
			+ std::to_string(port0) + " -> " + std::to_string(r.desk->workingKit()->portamentoMask));
		// two kit edits without a live message one after the other (two gestures, the second before the first's dump is
		// back): both are in the working kit
		r.msg(R"({"op":"multiTrig","g":9121,"k":)" + k + R"(,"mode":2})");
		r.run(50);
		r.msg(R"({"op":"multiTrig","g":9122,"k":)" + k + R"(,"timing":5})");
		r.run(5000);
		check(r.desk->workingKit()->multiTrigMode == 2 && r.desk->workingKit()->multiTrigTiming == 5, "two kit edits in quick succession: both in the working kit (memory): mode "
			+ std::to_string(r.desk->workingKit()->multiTrigMode) + " timing " + std::to_string(r.desk->workingKit()->multiTrigTiming));
		// MULTI ENV: NRPN, every track's copy
		r.msg(R"({"op":"multiEnv","g":9130,"k":)" + k + R"(,"i":0,"v":30})");
		r.run(2000);
		{
			const auto& w = *r.desk->workingKit();
			bool all = true;
			for(const auto& tr : w.tracks)
				all = all && tr.multiEnv[0] == 30;
			check(all, "multiEnv: ATK 30 on every track (NRPN, memory)");
		}
		// MUTATE: many values at once
		r.msg(R"({"op":"params","g":914,"k":)" + k + R"(,"values":[[0,1,5,77],[2,2,0,33]]})");
		r.run(2000);
		check(r.desk->workingKit()->tracks[0].pages[1][5] == 77 && r.desk->workingKit()->tracks[2].pages[2][0] == 33, "params: two values at once (CC, memory)");
		// CLEAR MACHINE, then undo it in one step
		const auto before = *r.desk->workingKit();
		r.msg(R"({"op":"clearSound","g":915,"k":)" + k + R"(,"t":1})");
		r.run(2500);
		check(r.desk->workingKit()->machines[1] == 1, "clearSound: track 2 is GND-SIN (memory)");
		r.msg(R"({"op":"undo"})");
		r.run(3000);
		check(r.desk->workingKit()->machines[1] == before.machines[1] && r.desk->workingKit()->tracks[1].pages == before.tracks[1].pages,
			"undo: track 2's machine and pages again");

		// the MULTI MAP of the active global
		const auto gi = static_cast<uint8_t>(std::max(0, r.desk->currentGlobal()));
		r.msg(R"({"op":"multiMap","g":916,"i":0,"len":4,"tim":2})");
		r.run(3000);
		check(r.desk->global(gi)->multiMap[3][0] == 4 && r.desk->global(gi)->multiMap[5][0] == 2, "multiMap: range 1's length and timing read back");
		const auto ranges = [&] { const auto& h = r.desk->global(gi)->multiMap[0]; size_t n = 1; while(n < 32 && h[n] > h[n - 1]) ++n; return n; };
		const auto n0 = ranges();
		r.msg(R"({"op":"multiMapSplit","g":917,"i":0})");
		r.run(3000);
		check(ranges() == n0 + 1, "multiMapSplit: one range more (" + std::to_string(n0) + " -> " + std::to_string(ranges()) + "), read back");

		// Song rows on the last song (not the machine's)
		Value row = Value::object();
		for(const auto& [key, v] : std::vector<std::pair<std::string, Value>>{{"kind", "pattern"}, {"pattern", 6}, {"target", 0}, {"repeats", 1},
			{"mutes", 0}, {"midiMutes", 0}, {"offset", 0}, {"length", 16}, {"transpose", 0}, {"tempo", Value()}, {"x3", 0}, {"x21", 0}})
			row.set(key, v);
		Value zeros = Value::array();
		for(int i = 0; i < 6; ++i) zeros.push(0);
		row.set("trackTranspose", zeros);
		row.set("midiTranspose", zeros);
		const auto rows = [&] { return ed::mmSongUsedRows(*r.desk->song(r.lastSong())); };
		const auto r0 = rows();
		r.msg(R"({"op":"rowInsert","g":918,"s":)" + std::to_string(r.lastSong()) + R"(,"i":0,"row":)" + ed::json::write(row) + "}");
		r.run(2500);
		check(rows() == r0 + 1 && r.desk->song(r.lastSong())->rows[0].bytes[0] == 6, "rowInsert: the last song has the row, read back");
		r.msg(R"({"op":"rowDelete","g":919,"s":)" + std::to_string(r.lastSong()) + R"(,"i":0})");
		r.run(2500);
		check(rows() == r0, "rowDelete: the row goes, read back");

		// the library: a stored kit copied over another (it asks), renamed, undone; a pattern copied
		const auto k98 = *r.desk->kit(98), k99 = *r.desk->kit(99);
		r.msgConfirmed(R"({"op":"kitCopyTo","g":920,"from":98,"to":99})");
		r.run(2500);
		check(r.desk->kit(99)->name == k98.name && r.desk->kit(99)->machines == k98.machines, "kitCopyTo: K99 into K100, read back");
		r.msg(R"({"op":"kitRename","g":921,"k":99,"name":"intent"})");
		r.run(2500);
		{
			const auto named = *r.desk->kit(99);
			check(std::string(named.name.begin(), named.name.begin() + 6) == "INTENT", "kitRename: K100 is INTENT, read back (no question)");
		}
		r.msg(R"({"op":"undo"})");
		r.run(2500);
		r.msg(R"({"op":"undo"})");
		r.run(2500);
		check(r.desk->kit(99)->name == k99.name, "undo twice: K100 as it was");
		r.msgConfirmed(R"({"op":"patCopyTo","g":922,"from":64,"to":66})");
		r.run(3000);
		check(r.desk->pattern(66)->midiTrig[0] == r.desk->pattern(64)->midiTrig[0] && r.desk->pattern(66)->midiNoteCount == r.desk->pattern(64)->midiNoteCount,
			"patCopyTo: E01 into E03, read back");
		// into the kit that plays: it is loaded too (the slot's dump, LOAD KIT)
		r.msgConfirmed(R"({"op":"kitCopyTo","g":923,"from":98,"to":)" + k + "}");
		r.run(4000);
		{
			const auto w = *r.desk->workingKit();
			const auto slot = *r.desk->kit(static_cast<uint8_t>(kitId));
			check(slot.name == k98.name && slot.machines == k98.machines, "kitCopyTo into the kit that plays: its slot holds K99 (read back)");
			const auto text = [](const ed::MmKit& _k) { std::string n; for(const auto c : _k.name) if(c >= 0x20 && c < 0x7f) n += static_cast<char>(c); return n; };
			bool same = w.machines == k98.machines && w.levels == k98.levels;
			for(size_t t = 0; t < 6; ++t)
				same = same && w.tracks[t].pages == k98.tracks[t].pages;
			check(r.desk->currentKit() == kitId && same, "and it plays K99's sound (LOAD KIT; memory): \"" + text(w) + "\" vs \"" + text(k98)
				+ "\", level 1 " + std::to_string(w.levels[0]) + " vs " + std::to_string(k98.levels[0]));
			// K99 is a never-written slot (name byte 0 is 0xff): LOAD KIT plays it as NEW KIT (measured: the memory
			// image's name bytes 0-7 are "NEW KIT", the rest as stored). Loaded and untouched, the kit is clean.
			check(w.name == ed::mmKitAsLoaded(k98).name && (k98.name[0] != 0xff || text(w).rfind("NEW KIT", 0) == 0),
				"the kit that plays has the name LOAD KIT gives it (\"" + text(w) + "\")");
			check(kitWorking(r) == "clean", "loaded and untouched, the kit that plays is clean (not edited)");
		}
	}

	// MM-P8: pattern chaining through the desk on the firmware (hold BANK, press the TRIG keys; manual
	// 1-46): from stopped and while playing, sent again quickly (the latest wins), CLEAR, the other bank
	// group, a pick that ends a chain, and from song mode.
	struct Plays
	{
		std::vector<int> patterns;
		std::string text() const
		{
			std::string t;
			for(const auto p : patterns)
				t += (t.empty() ? "" : " ") + (p < 0 ? std::string("?") : ed::mmPatternName(static_cast<uint8_t>(p)));
			return t;
		}
	};

	// The pattern the machine plays after each of the next _wraps pattern ends (status asked at the wrap).
	Plays wraps(Rig& _r, const int _wraps)
	{
		Plays out;
		int last = _r.tel.step.load();
		for(double t = 0; static_cast<int>(out.patterns.size()) < _wraps && t < 40000; t += 10)
		{
			_r.run(10);
			const int s = _r.tel.step.load();
			if(s < last)
			{
				_r.run(60);
				_r.out.push_back(ed::mmStatusRequest(ed::MmStatus::Pattern));
				_r.run(60);
				out.patterns.push_back(_r.desk->currentPattern());
			}
			last = s;
		}
		return out;
	}

	std::vector<int> chainOf(const Rig& _r, bool& _active)
	{
		_active = false;
		const auto m = lastMachine(_r);
		const auto* c = m.find("desk") ? m.find("desk")->find("chain") : nullptr;
		std::vector<int> v;
		if(!c || !c->isObject())
			return v;
		_active = c->find("active")->asBool();
		for(const auto& p : c->find("patterns")->asArray())
			v.push_back(static_cast<int>(p.asNumber()));
		return v;
	}

	void chains(const Bytes& _rom)
	{
		std::puts("chain");
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		check(lastMachine(r).find("capabilities")->find("can")->find("chains")->asBool(), "the emulator can chain");
		bool active = false;
		check(chainOf(r, active).empty() && !active && lastMachine(r).find("desk")->find("bankGroup")->asNumber() == 0,
			"no chain at boot, BANK GROUP A-D (RAM)");

		// from stopped: the first pattern is picked, PLAY plays the chain
		r.msg(R"({"op":"chain","patterns":[2,4]})");
		r.run(600);
		auto c = chainOf(r, active);
		check(active && c == std::vector<int>{2, 4}, "stopped: chain A03 A05 is the machine's (RAM 0x2bc2c4)");
		check(r.desk->currentPattern() == 2, "and A03 is the current pattern");
		r.msg(R"({"op":"play"})");
		r.run(300);
		auto w = wraps(r, 3);
		check(w.patterns == std::vector<int>{4, 2, 4}, "PLAY: A03, then A05, A03, A05 (" + w.text() + ")");

		// sent again quickly, as the page does at every pad: the latest wins
		r.msg(R"({"op":"chain","patterns":[5,6]})");
		r.msg(R"({"op":"chain","patterns":[5,6,7]})");
		r.msg(R"({"op":"chain","patterns":[7,5]})");
		r.run(800);
		c = chainOf(r, active);
		check(active && c == std::vector<int>{7, 5}, "three chains in a row: the machine holds the last, A08 A06");
		w = wraps(r, 3);
		check(w.patterns == std::vector<int>{7, 5, 7}, "and plays it from the pattern end (" + w.text() + ")");

		// CLEAR: the pattern that plays goes on
		r.msg(R"({"op":"chainClear"})");
		r.run(600);
		chainOf(r, active);
		const int on = r.desk->currentPattern();
		check(!active, "CLEAR ends the chain (BANK + the TRIG key of the pattern that plays)");
		w = wraps(r, 2);
		check(w.patterns == std::vector<int>{on, on}, "and " + ed::mmPatternName(static_cast<uint8_t>(on)) + " plays on (" + w.text() + ")");

		// a chain, then CLEAR at once (it waits for the chain's keys)
		r.msg(R"({"op":"chain","patterns":[9,10]})");
		r.msg(R"({"op":"chainClear"})");
		r.run(800);
		chainOf(r, active);
		check(!active, "CLEAR right after a chain: no chain once its keys are through");

		// E-H: BANK GROUP first
		r.msg(R"({"op":"chain","patterns":[66,64,65]})");
		r.run(800);
		c = chainOf(r, active);
		check(active && c == std::vector<int>{66, 64, 65} && lastMachine(r).find("desk")->find("bankGroup")->asNumber() == 1,
			"chain E03 E01 E02: BANK GROUP pressed to E-H first");
		w = wraps(r, 3);
		check(w.patterns == std::vector<int>{66, 64, 65} || w.patterns == std::vector<int>{64, 65, 66}, "it plays (" + w.text() + ")");

		// a pick while chained asks, and ends the chain
		const auto from = r.page.size();
		r.msg(R"({"op":"select","p":3})");
		bool asked = false;
		for(size_t i = from; i < r.page.size(); ++i)
			asked = asked || (r.page[i].find("type")->asString() == "ask" && r.page[i].find("ask")->asString() == "breakChain");
		check(asked, "a pick while chained asks first (breakChain)");
		r.msgConfirmed(R"({"op":"select","p":3,"force":true})");
		r.run(800);
		chainOf(r, active);
		check(!active && lastMachine(r).find("desk")->find("bankGroup")->asNumber() == 0, "confirmed: the chain ends (BANK GROUP back to A-D)");
		w = wraps(r, 2);
		check(w.patterns == std::vector<int>{3, 3}, "and A04 plays, the chain is gone (" + w.text() + ")");

		// from song mode: pattern mode first, then the chain plays
		r.msg(R"({"op":"stop"})");
		r.run(400);
		r.out.push_back(ed::mmSetStatus(ed::MmStatus::SongMode, 1));
		r.run(1500);
		check(lastMachine(r).find("song")->find("songMode")->asBool(), "song mode (SET STATUS)");
		r.msg(R"({"op":"play"})");
		r.run(500);
		r.msg(R"({"op":"chain","patterns":[12,13]})");
		r.run(1500);
		c = chainOf(r, active);
		check(active && c == std::vector<int>{12, 13} && !lastMachine(r).find("song")->find("songMode")->asBool(),
			"a chain from song mode: pattern mode, chain A13 A14");
		w = wraps(r, 3);
		check(w.patterns.size() == 3 && w.patterns[1] != w.patterns[2] && (w.patterns[2] == 12 || w.patterns[2] == 13), "the chain plays, not the song (" + w.text() + ")");
		r.msg(R"({"op":"stop"})");
		r.run(300);
		r.msg(R"({"op":"stop"})");
		r.run(500);
		chainOf(r, active);
		check(!active, "STOP twice ends it, as on the machine");
	}

	// MM-P4 (ported in P8): HW MIDI. The desk drives the emulated machine through the plug-in's wire port as if
	// it were a real one on MIDI: DIN speed, no panel keys, no telemetry, no memory. The test plays the person
	// at the machine.
	void hwLink(const Bytes& _rom)
	{
		std::puts("hw");
		Rig r(_rom, true);
		const auto lifecycle = [&] { const auto m = lastMachine(r); return m.isObject() ? m.find("lifecycle")->asString() : std::string(); };
		r.msg(R"({"op":"ready"})");
		const auto t0 = r.ms();
		while(r.ms() - t0 < 8000 && !(r.desk->currentPattern() >= 0 && r.desk->pattern(static_cast<uint8_t>(r.desk->currentPattern()))
			&& r.desk->workingKit()))
			r.run(50);
		check(lifecycle() == "ready", "connected: the machine answers status requests");
		check(r.desk->workingKit().has_value(), "the current pattern and its kit arrive over DIN (" + std::to_string(int(r.ms() - t0)) + " ms)");
		const auto tk = r.ms();
		while(r.ms() - tk < 180000)
		{
			bool all = true;
			for(uint8_t i = 0; i < 128 && all; ++i)
				all = r.desk->kit(i).has_value();
			if(all)
				break;
			r.run(200);
		}
		std::printf("  all 128 kits after %.1f s at DIN speed\n", (r.ms() - tk) / 1000);

		// A kit value goes out as a CC; the machine plays it (its working kit in RAM).
		auto k = *r.desk->workingKit();
		k.tracks[0].pages[1][5] = static_cast<uint8_t>(k.tracks[0].pages[1][5] == 90 ? 91 : 90);
		r.msg(R"({"op":"set","kind":"workingKit","doc":)" + ed::json::write(ed::mmKitToJson(k)) + "}");
		r.run(300);
		Bytes region;
		uint32_t seq = 0;
		r.tel.readWorkingKit(region, seq);
		check(region.size() > 5 && region[5 + 0x11 + 8 + 5] == k.tracks[0].pages[1][5], "a kit value as a CC reaches the machine's working kit");

		// 1.0: knobs turned on the machine itself: their CCs come to the editor.
		{
			const auto held = [&] { r.tel.readWorkingKit(region, seq); return ed::mmKitFromRaw(Bytes(region.begin() + 5, region.begin() + 5 + ed::MmKit::g_rawSize), 0); };
			const auto before = held();
			for(const int knob : {0, 1, 2})
			{
				const auto cmd = *md::panelEncoderCommand(g_mm, static_cast<md::PanelEncoder>(static_cast<int>(md::PanelEncoder::DataEntryA) + knob));
				auto at = std::max(r.m.now(), r.panel.empty() ? uint64_t{0} : r.panel.back().first) + 64;
				for(int i = 0; i < mmDesk::g_knobPulses * 6; ++i, at += g_rate / 100)
					r.panel.emplace_back(at, md::PanelPacket{cmd, static_cast<uint8_t>(knob == 1 ? 0xff : 0x01)});
				r.run(600);
			}
			r.run(1000);
			const auto after = held();
			const auto shown = r.desk->workingKit();
			int turned = 0, off = 0;
			for(size_t t = 0; before && after && shown && t < 6; ++t)
				for(size_t pg = 0; pg < 7; ++pg)
					for(size_t i = 0; i < 8; ++i)
					{
						turned += after->tracks[t].pages[pg][i] != before->tracks[t].pages[pg][i];
						off += after->tracks[t].pages[pg][i] != shown->tracks[t].pages[pg][i];
					}
			check(turned > 0 && off == 0, "knobs turned on the machine show in the editor (" + std::to_string(turned) + " values turned, " + std::to_string(off) + " shown wrong)");
		}

		// A pattern edit waits for SYSEX RECV, which only the person can open.
		const auto slot = static_cast<uint8_t>(r.desk->currentPattern());
		auto p = *r.desk->pattern(slot);
		p.amp[0] ^= ed::mmStepBit(15);
		p.pitch[0] |= p.amp[0] & ed::mmStepBit(15);
		if(!(p.amp[0] & ed::mmStepBit(15)))
			p.pitch[0] &= ~ed::mmStepBit(15);
		p.filter[0] &= ~ed::mmStepBit(15);
		p.lfo[0] &= ~ed::mmStepBit(15);
		r.msg(R"({"op":"set","kind":"pattern","doc":)" + ed::json::write(ed::mmPatternToJson(p)) + "}");
		r.run(500);
		const auto recv = [&] { return *lastMachine(r).find("recv"); };
		check(recv().find("state")->asString() == "waitingUser" && recv().find("waiting")->asNumber() == 1, "the dump waits for SYSEX RECV (SEND 1)");
		r.userKeys(mmDesk::RecvSession::enterMacro());
		r.run(1500);
		check(r.tel.recvActive.load() == 1, "the person opened GLOBAL > FILE > SYSEX RECV");
		const auto ts = r.ms();
		r.msg(R"({"op":"hwSend"})");
		std::printf("  hwSend: %s\n", r.lastResult().find("note")->asString().c_str());
		while(r.ms() - ts < 10000 && r.desk->lastRoundTripMs() < 0)
			r.run(50);
		check(r.desk->lastRoundTripMs() > 0 && r.desk->pattern(slot)->amp[0] == p.amp[0], "sent and confirmed by read-back (" + std::to_string(int(r.ms() - ts)) + " ms)");
		check(recv().find("waiting")->asNumber() == 0, "nothing waits any more");
		r.userKeys(mmDesk::RecvSession::exitKeys());
		r.run(500);

		// POLY over MIDI: SET STATUS.
		r.msg(R"({"op":"poly","on":true})");
		r.run(2500);
		check(lastMachine(r).find("poly")->isBool() && lastMachine(r).find("poly")->asBool(), "POLY over MIDI (SET STATUS)");
		r.msg(R"({"op":"poly","on":false})");
		r.run(2500);
		// What has no MIDI message says so, from the capabilities.
		const auto caps = *lastMachine(r).find("capabilities");
		check(!caps.find("can")->find("midiMutes")->asBool() && !caps.find("can")->find("gridRecord")->asBool()
			&& caps.find("reasons")->find("midiMutes") && caps.find("reasons")->find("gridRecord"), "MIDI track mutes and RECORD disabled over MIDI, with the reasons");
		r.msg(R"({"op":"muteMidi","t":0,"on":true})");
		check(!r.lastResult().find("ok")->asBool(), "MIDI track mutes refused over MIDI");
		r.msg(R"({"op":"record","mode":"grid"})");
		check(!r.lastResult().find("ok")->asBool(), "RECORD refused over MIDI");
		// MIDI Start is ignored while CONTROL IN TRANSPORT is IGNORE (the factory setting)...
		r.wire.send(Bytes{0xfa});
		r.run(1500);
		check(r.tel.running.load() == 0, "MIDI Start is ignored with TRANSPORT IGNORE (global 0x06 = 0)");
		r.wire.send(Bytes{0xfc});
		r.run(300);
		// ... so PLAY asks to set it
		const auto asked = r.page.size();
		r.msg(R"({"op":"play"})");
		bool ask = false;
		for(size_t i = asked; i < r.page.size(); ++i)
			ask = ask || (r.page[i].find("type")->asString() == "ask" && r.page[i].find("ask")->asString() == "transportIgnore");
		check(ask, "PLAY over MIDI with TRANSPORT IGNORE offers TRANSPORT ACCEPT");
		r.msgConfirmed(R"({"op":"play"})");
		r.run(300);
		check(recv().find("waiting")->asNumber() == 1, "confirmed: the global waits for SYSEX RECV");
		r.userKeys(mmDesk::RecvSession::enterMacro());
		r.run(1500);
		r.msg(R"({"op":"hwSend"})");
		r.run(3000);
		r.userKeys(mmDesk::RecvSession::exitKeys());
		r.run(800);
		check(r.desk->global(static_cast<uint8_t>(r.desk->currentGlobal()))->transportIn == 1, "TRANSPORT ACCEPT stored (read back)");
		r.msg(R"({"op":"play"})");
		r.run(1500);
		check(r.tel.running.load() == 1, "PLAY as MIDI Start plays the machine");
		r.msg(R"({"op":"stop"})");
		r.run(800);
		check(r.tel.running.load() == 0, "STOP as MIDI Stop");

		// Unplugged, then back.
		r.unplugged = true;
		r.run(5000);
		check(lifecycle() == "hwLost", "unplugged: HW NO MIDI");
		r.unplugged = false;
		r.run(2500);
		check(lifecycle() == "ready", "back: HW MIDI");
		std::printf("  %zu bytes out, %zu bytes in, at DIN speed both ways\n", r.hwBytesOut, r.hwBytesIn);
	}

	// The result the page got for a command id (a null Value when none came yet).
	Value resultFor(const Rig& _r, const int _id)
	{
		for(auto it = _r.page.rbegin(); it != _r.page.rend(); ++it)
			if(it->find("type")->asString() == "result" && it->find("id") && static_cast<int>(it->find("id")->asNumber()) == _id)
				return *it;
		return {};
	}
	bool resultOk(const Rig& _r, const int _id)
	{
		const auto v = resultFor(_r, _id);
		if(v.isObject() && !v.find("ok")->asBool())
			std::printf("    result %d: %s\n", _id, v.find("errors")->asArray().empty() ? "" : v.find("errors")->asArray()[0].asString().c_str());
		return v.isObject() && v.find("ok")->asBool();
	}

	// DESIGN-UNIFY.md 1 and phase 3, the lost update: the machine writes a step itself (LIVE RECORDING from the
	// keyboard, GRID RECORDING from its TRIG keys); the page then edits other steps as intents (step, lock). The core
	// applies them to its own pattern, which holds the recorded step (read back while the machine records), so the
	// pattern it pushes keeps it. Before the intents the page sent its whole copy of the pattern, which did not.
	// Bug 4 (the user journeys, 2026-10-05): the panel keys while the desk is parked on SYSEX RECV. The keys go to the
	// panel directly here (as the RECV session's own do), so the desk's rule does not decide what is seen.
	// Measured: a key pressed while the machine is still taking the dump is lost; once the dump is taken (the RECV
	// count moved) RECORD, PLAY, STOP, the MUTE window and BANK GROUP all work on SYSEX RECV. Then the desk: RECORD
	// while the dump is on its way is refused as busy (it was answered ok and lost), and taken once the dump is in.
	void parkedKeys(const Bytes& _rom)
	{
		std::puts("parked");
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		int flip = 0;
		uint32_t count0 = 0;
		// An edit of the current pattern (one SLIDE step): its dump parks the machine on SYSEX RECV.
		const auto park = [&]
		{
			const auto cur = static_cast<uint8_t>(lastMachine(r).find("pattern")->find("current")->asNumber());
			auto p = *r.desk->pattern(cur);
			p.slide[0] ^= ed::mmStepBit(static_cast<size_t>(1 + (flip++ & 7)));
			count0 = r.tel.recvCount.load();
			r.msg(R"({"op":"set","kind":"pattern","doc":)" + ed::json::write(ed::mmPatternToJson(p)) + "}");
			for(int i = 0; i < 300 && !r.desk->recvParked(); ++i)
				r.run(10);
			return r.desk->recvParked();
		};
		const auto taken = [&]
		{
			const auto t0 = r.ms();
			for(int i = 0; i < 300 && r.tel.recvCount.load() == count0; ++i)
				r.run(10);
			return r.ms() - t0;
		};
		const auto onRecv = [&] { return r.tel.recvActive.load() == 1 && md::MmTelemetry::screenOf(r.tel.screen.load()) == elektronData::MmScreen::GlobalEdit; };
		const auto leave = [&] { r.run(4000); };	// the session leaves (idle)

		// a key while the dump is still being taken
		check(park(), "parked on SYSEX RECV");
		r.userKeys({mmDesk::Key::Record});
		const double tookMs = taken();
		r.run(800);
		std::printf("  RECORD pressed while the dump is taken (%.0f ms more): recording %d (on SYSEX RECV: %s)\n", tookMs, r.tel.recording.load(), onRecv() ? "yes" : "no");
		check(r.tel.recording.load() == 0, "a key pressed while the machine takes a dump is lost");
		leave();

		// keys once the dump is taken
		const auto afterTaken = [&](const char* _what, const std::vector<mmDesk::Key>& _keys, const std::function<int()>& _read, const int _want)
		{
			check(park(), std::string("parked on SYSEX RECV before ") + _what);
			taken();
			r.run(300);
			const int before = _read();
			r.userKeys(_keys);
			r.run(800);
			const int after = _read();
			std::printf("  dump taken, %s: %d -> %d (on SYSEX RECV: %s)\n", _what, before, after, onRecv() ? "yes" : "no");
			check(after == _want, std::string(_what) + " works on SYSEX RECV once the dump is taken");
			leave();
		};
		afterTaken("RECORD", {mmDesk::Key::Record}, [&] { return r.tel.recording.load(); }, 1);
		afterTaken("RECORD again (off)", {mmDesk::Key::Record}, [&] { return r.tel.recording.load(); }, 0);
		afterTaken("PLAY (the step moves)", {mmDesk::Key::Play}, [&] { return r.tel.step.load() > 0 ? 1 : 0; }, 1);
		afterTaken("STOP", {mmDesk::Key::Stop}, [&] { const int s = r.tel.step.load(); r.run(300); return r.tel.step.load() != s ? 1 : 0; }, 0);
		const int bg = r.tel.bankGroup.load();
		afterTaken("BANK GROUP", {mmDesk::Key::BankGroup}, [&] { return r.tel.bankGroup.load(); }, bg ^ 1);
		afterTaken("BANK GROUP back", {mmDesk::Key::BankGroup}, [&] { return r.tel.bankGroup.load(); }, bg);
		afterTaken("MUTE window + TRIG 9 + EXIT", {mmDesk::Key::MuteWindow, mmDesk::Key::Trig9, mmDesk::Key::Exit}, [&] { return (r.tel.mutes.load() >> 6) & 1; }, 1);
		afterTaken("MUTE window + TRIG 9 + EXIT (back)", {mmDesk::Key::MuteWindow, mmDesk::Key::Trig9, mmDesk::Key::Exit}, [&] { return (r.tel.mutes.load() >> 6) & 1; }, 0);

		// the desk: RECORD while the dump is on its way, then once it is taken
		check(park(), "parked again");
		r.run(10);	// the session sends the dump on its next step; the machine takes it over about 40 ms
		check(r.tel.recvCount.load() == count0, "the dump not taken yet");
		r.msg(R"({"op":"record","mode":"grid"})");
		const auto first = r.lastResult();
		std::printf("  RECORD while the dump is taken: %s\n", ed::json::write(first).c_str());
		check(first.find("ok")->asBool() && r.tel.recording.load() == 0, "review 1 (B-092): the desk takes it and waits, as PLAY does (nothing pressed yet)");
		taken();
		for(int i = 0; i < 30 && r.tel.recording.load() != 1; ++i)
			r.run(100);
		std::printf("  RECORD once the dump is taken: recording %d, recv %s\n", r.tel.recording.load(), r.desk->recvState().c_str());
		check(r.tel.recording.load() == 1, "once the dump is taken the waiting RECORD is pressed: GRID RECORDING");
		r.msg(R"({"op":"record","mode":"off"})");
		r.run(800);
		check(r.tel.recording.load() == 0, "GRID RECORDING off");
		leave();

		// B-104 (the 0.6 e2e run): the pause while the desk is parked on SYSEX RECV after an edit, the machine playing.
		// Measured: the machine holds its step, but the RAM running flag stays 1 (on SYSEX RECV and after the panel left
		// it) until it plays on or stops; STOP there sets it to 0. The page is told it is paused all the same.
		const auto pagePlaying = [&]
		{
			for(auto it = r.page.rbegin(); it != r.page.rend(); ++it)
				if(it->find("type")->asString() == "telemetry")
					return it->find("playing")->asBool();
			return false;
		};
		const auto trace = [&](const int _n)
		{
			std::string tr;
			for(int i = 0; i < _n; ++i)
			{
				r.run(100);
				tr += " " + std::to_string(r.tel.step.load() + 1) + "/" + std::to_string(r.tel.running.load()) + (pagePlaying() ? "p" : "");
			}
			return tr;
		};
		r.msg(R"({"op":"play"})");
		for(int i = 0; i < 30 && r.tel.running.load() != 1; ++i)
			r.run(100);
		check(r.tel.running.load() == 1, "B-104: it plays");
		check(park(), "B-104: parked on SYSEX RECV while it plays");
		taken();
		std::printf("  parked, playing: step/flag(p: the page is told playing) every 100 ms:%s\n", trace(4).c_str());
		r.msg(R"({"op":"pause"})");
		const auto paused = r.lastResult();
		r.run(600);
		const int held = r.tel.step.load();
		std::printf("  pause while parked: %s; then%s\n", ed::json::write(paused).c_str(), trace(6).c_str());
		check(paused.find("ok")->asBool() && r.tel.step.load() == held, "B-104: the pause while parked holds the step");
		check(!pagePlaying(), "B-104: the page is told it does not play (the RAM flag still says it does)");
		leave();
		std::printf("  the session left SYSEX RECV (%s): step %d, flag %d\n", r.desk->recvState().c_str(), r.tel.step.load() + 1, r.tel.running.load());
		check(r.tel.step.load() == held && !pagePlaying(), "B-104: still paused, and told so, once the session left SYSEX RECV");
		r.msg(R"({"op":"resume"})");
		const auto resumed = trace(6);
		std::printf("  resume:%s\n", resumed.c_str());
		check(r.tel.step.load() != held && pagePlaying(), "B-104: resume plays on, and the page is told so");
		r.msg(R"({"op":"stop"})");
		r.run(400);
		r.msg(R"({"op":"stop"})");
		r.run(800);
		check(!pagePlaying(), "B-104: stopped");
	}

	// B-099 (the 0.6 e2e run, mm-real-sequence-plays): four notes, PLAY and STOP, the pattern cleared, PLAY and STOP, one
	// undo, PLAY at once: the machine must play the notes the page shows, at once (the PLAY waits for the dump).
	// Measured: the machine clears its RECV count as it opens SYSEX RECV, after the screen shows; a park on the old count
	// saw the dump as taken, and a key 10 ms after the count moved is still lost (20 ms is taken): the PLAY that waited
	// was pressed into the dump and lost, and the machine stood still until PLAY again.
	void undoPlay(const Bytes& _rom)
	{
		std::puts("undoplay");
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		constexpr uint8_t slot = 65;
		auto empty = *r.desk->pattern(slot);
		empty.length = 16;
		for(auto* m : {&empty.amp, &empty.filter, &empty.lfo, &empty.noteOff, &empty.midiTrig, &empty.midiNoteOff, &empty.pitch, &empty.chord, &empty.midiNote, &empty.slide, &empty.midiSlide})
			m->fill(0);
		for(auto& n : empty.notes)
			n.fill(ed::MmPattern::g_noNote);
		for(auto& m : empty.lockMasks)
			m.fill(0);
		for(auto& row : empty.lockRows)
			row.fill(ed::MmPattern::g_noLock);
		empty.lockRowCount = 0;
		empty.chordNotes.fill(0xffff);
		empty.chordNoteCount = 0;
		empty.midiNotes.fill(0xffff);
		empty.midiNoteCount = 0;
		const auto set = [&](const ed::MmPattern& _p) { r.msg(R"({"op":"set","kind":"pattern","doc":)" + ed::json::write(ed::mmPatternToJson(_p)) + "}"); };
		set(empty);
		r.run(2000);
		r.msgConfirmed(R"({"op":"select","p":65})");
		r.run(500);
		for(int i = 0; i < 200 && r.desk->recvState() != "idle"; ++i)
			r.run(100);
		const auto trigs = [&] { const auto q = *r.desk->pattern(slot); int n = 0; for(size_t st = 0; st < 16; ++st) n += ed::mmStepSet(q.pitch[0], st); return n; };
		// PLAY, how long until the step moves twice (the RAM flag can stay 0 here), STOP
		const auto playNow = [&](const char* _what)
		{
			const double t0 = r.ms();
			r.msg(R"({"op":"play"})");
			const auto res = r.lastResult();
			int moves = 0, last = r.tel.step.load();
			for(int i = 0; i < 400 && moves < 2; ++i)
			{
				r.run(20);
				if(r.tel.step.load() != last)
				{
					last = r.tel.step.load();
					++moves;
				}
			}
			const double took = r.ms() - t0;
			r.run(2000);
			const double level = r.rms(2000);
			std::printf("  %s: PLAY %s, the step moving after %.0f ms (recv %s), rms %.4f\n", _what, ed::json::write(res).c_str(), took, r.desk->recvState().c_str(), level);
			r.msg(R"({"op":"stop"})");
			r.run(600);
			return std::make_pair(took, level);
		};
		// as the page does it: four clicks in the roll (step intents, 250 ms apart), Alt+Delete (clearPattern), Cmd+Z (undo)
		for(const int st : {12, 8, 4, 0})
		{
			r.msg(R"({"op":"step","p":65,"t":0,"s":)" + std::to_string(st) + R"(,"v":{"n":[48],"a":1,"f":1,"l":1}})");
			r.run(250);
		}
		r.run(300);
		const auto on = playNow("four notes, PLAY while their dump goes");
		check(on.first < 2000 && on.second > 0.002, "B-099: PLAY right after an edit plays the notes once the dump is in");
		r.msg(R"({"op":"clearPattern","p":65})");
		r.run(2000);
		check(trigs() == 0, "cleared");
		const auto off = playNow("cleared");
		check(off.second < on.second / 4, "cleared: it plays silence");
		r.msg(R"({"op":"undo"})");
		r.run(50);
		check(trigs() == 4, "undo: the four notes are back in the core's pattern");
		const auto back = playNow("undo, PLAY at once");
		check(back.first < 2000 && back.second > on.second / 2, "B-099: PLAY right after the undo plays the notes at once (" + std::to_string(static_cast<int>(back.first)) + " ms, rms "
			+ std::to_string(back.second) + ")");
		r.run(3000);
		const auto later = playNow("undo, PLAY 3 s later");
		check(later.second > on.second / 2, "and later too");
		check(r.desk->pattern(slot) && trigs() == 4, "the machine holds the four notes (read back)");
	}

	// The Machinedrum's B-098 checked on the Monomachine (2026-10-13): after a start, factory memory, SONG mode, PLAY
	// before any Load plays the song it reports, as after a LOAD SONG of that slot (measured: the same rows, steps and
	// level). The Monomachine does not have the Machinedrum's empty working song; this keeps it so.
	void factorySong(const Bytes& _rom)
	{
		std::puts("factorysong");
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		const auto playFor = [&](const char* _what)
		{
			r.msg(R"({"op":"play"})");
			std::string tr;
			std::set<int> steps;
			for(int i = 0; i < 30; ++i)
			{
				r.run(100);
				steps.insert(r.tel.step.load());
				if(i % 5 == 0)
					tr += " " + std::to_string(r.tel.songRow.load()) + "/" + std::to_string(r.tel.step.load() + 1);
			}
			const double level = r.rms(2000);
			std::printf("  %s: song %d, row/step every 500 ms:%s, %zu steps seen, rms %.4f\n", _what, r.desk->currentSong(), tr.c_str(), steps.size(), level);
			r.msg(R"({"op":"stop"})");
			r.run(400);
			r.msg(R"({"op":"stop"})");
			r.run(600);
			return std::make_pair(steps.size(), level);
		};
		r.msg(R"({"op":"seqMode","song":true})");
		r.run(1000);
		const auto first = playFor("fresh start, SONG mode, PLAY");
		r.msg(R"({"op":"loadSong","s":)" + std::to_string(std::max(0, r.desk->currentSong())) + "}");
		r.run(1500);
		const auto loaded = playFor("after LOAD SONG of that slot, PLAY");
		check(loaded.first >= 8 && loaded.second > 0.002, "after LOAD SONG the song plays");
		check(first.first >= 8 && first.second > loaded.second / 4, "(MD B-098) the first PLAY in SONG mode after a start plays the song");
	}

	void recording(const Bytes& _rom)
	{
		std::puts("recording");
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();

		// E02: T1 trigs on steps 0 and 8 (C-3), nothing else
		constexpr uint8_t slot = 65;
		auto p = *r.desk->pattern(slot);
		p.length = 16;
		for(auto* m : {&p.amp, &p.filter, &p.lfo, &p.noteOff, &p.midiTrig, &p.midiNoteOff, &p.pitch, &p.chord, &p.midiNote, &p.slide, &p.midiSlide})
			m->fill(0);
		for(auto& n : p.notes)
			n.fill(ed::MmPattern::g_noNote);
		for(auto& m : p.lockMasks)
			m.fill(0);
		for(auto& row : p.lockRows)
			row.fill(ed::MmPattern::g_noLock);
		p.lockRowCount = 0;
		p.chordNotes.fill(0xffff);
		p.chordNoteCount = 0;
		p.midiNotes.fill(0xffff);
		p.midiNoteCount = 0;
		for(const uint8_t st : {0, 8})
		{
			for(auto* m : {&p.pitch, &p.amp, &p.filter, &p.lfo})
				(*m)[0] |= ed::mmStepBit(st);
			p.notes[0][st] = 48;
		}
		const auto problems = ed::validate(p);
		check(problems.empty(), "the pattern validates" + (problems.empty() ? std::string() : ": " + problems.front()));
		r.msg(R"({"op":"set","kind":"pattern","doc":)" + ed::json::write(ed::mmPatternToJson(p)) + "}");
		r.run(2000);
		r.msgConfirmed(R"({"op":"select","p":65})");
		r.run(500);
		const auto g = *r.desk->global(static_cast<uint8_t>(std::max(0, r.desk->currentGlobal())));
		const uint8_t base = g.baseChannel & 15;

		// LIVE RECORDING: a note from the keyboard on T1's channel lands on a step
		// the panel is free once the machine has left SYSEX RECV (RECORD is refused as busy while it is still on it)
		for(int i = 0; i < 200 && r.desk->recvState() != "idle"; ++i)
			r.run(100);
		r.msg(R"({"op":"play"})");
		r.run(1500);
		r.msg(R"({"op":"record","mode":"live"})");
		r.run(500);
		check(r.tel.recording.load() == 2, "LIVE RECORDING on");
		// what T1 holds now, step by step: its trig and its note (a recorded note may land on a step that had a trig)
		const auto t1 = [&r] { const auto q = *r.desk->pattern(slot); std::map<size_t, int> m; for(size_t s = 0; s < 64; ++s) if(ed::mmStepSet(q.pitch[0], s)) m[s] = q.notes[0][s]; return m; };
		const auto before = t1();
		r.out.push_back({static_cast<uint8_t>(0x90 | base), 67, 100});
		r.run(120);
		r.out.push_back({static_cast<uint8_t>(0x80 | base), 67, 0});
		r.run(2500);
		std::map<size_t, int> recorded;
		for(const auto& [st, n] : t1())
			if(!before.count(st) || before.at(st) != n)
				recorded[st] = n;
		std::string where;
		for(const auto& [st, n] : recorded)
			where += " step " + std::to_string(st + 1) + " note " + std::to_string(n);
		check(!recorded.empty(), "the machine recorded the note on T1 and the core read it back:" + (where.empty() ? std::string(" nothing") : where));
		const auto survived = [&recorded](const ed::MmPattern& _q)
		{
			for(const auto& [st, n] : recorded)
				if(!ed::mmStepSet(_q.pitch[0], st) || _q.notes[0][st] != n)
					return false;
			return true;
		};
		// the page, which may not have seen that step yet, edits other steps: T2 step 5 a note, a FILTER lock on T1 step 0
		r.msg(R"({"op":"step","id":9001,"g":901,"p":65,"t":1,"s":5,"v":{"n":[60],"a":1,"f":1,"l":1}})");
		r.msg(R"({"op":"lock","id":9002,"g":901,"p":65,"t":0,"page":2,"i":1,"s":0,"v":99})");
		r.run(300);
		check(resultOk(r, 9001) && resultOk(r, 9002), "the page's step and lock intents are taken while the machine records");
		r.run(3000);
		r.msg(R"({"op":"record","mode":"off"})");
		r.run(1500);
		r.msg(R"({"op":"stop"})");
		r.run(4000);
		// the machine's own pattern, read again
		r.msg(R"({"op":"load","kind":"pattern","slot":65})");
		r.run(3000);
		auto after = *r.desk->pattern(slot);
		check(!recorded.empty() && survived(after), "LIVE: the recorded note survived the page's edits of other steps (no lost update)");
		check(ed::mmStepSet(after.pitch[1], 5) && after.notes[1][5] == 60, "LIVE: the page's step is on the machine (T2 step 6, C-4)");
		const auto row = ed::mmLockRow(after, {0, 2, 1});
		check(row >= 0 && after.lockRows[static_cast<size_t>(row)][0] == 99, "LIVE: the page's lock is on the machine (T1 step 1, FILTER)");
		check(r.desk->pattern(slot)->pitch[0] == after.pitch[0], "the core's pattern is the machine's");

		// GRID RECORDING (stopped): a TRIG key writes a step; the page then edits another track's step
		r.msg(R"({"op":"record","mode":"grid"})");
		r.run(600);
		check(r.tel.recording.load() == 1, "GRID RECORDING on");
		const auto gridBefore = r.desk->pattern(slot)->pitch[0];
		{
			const auto pk = *md::panelPacket(g_mm, md::PanelControl::Trigger12);
			r.panel.emplace_back(r.m.now() + 64, pk);
			r.panel.emplace_back(r.m.now() + 64 + 441, md::PanelPacket{pk.row, 0});
		}
		r.run(2500);
		const auto gridRecorded = r.desk->pattern(slot)->pitch[0] ^ gridBefore;
		check(gridRecorded == ed::mmStepBit(11), "a TRIG key in GRID RECORDING wrote T1 step 12; the core read it back");
		r.msg(R"({"op":"step","id":9003,"g":902,"p":65,"t":2,"s":3,"v":{"n":[55],"a":1,"f":1,"l":1}})");
		r.run(300);
		check(resultOk(r, 9003), "the page's step intent is taken while the machine grid-records");
		r.run(3000);
		r.msg(R"({"op":"record","mode":"off"})");
		r.run(4000);
		r.msg(R"({"op":"load","kind":"pattern","slot":65})");
		r.run(3000);
		after = *r.desk->pattern(slot);
		check((after.pitch[0] & gridRecorded) == gridRecorded && survived(after),
			"GRID: the recorded steps survived the page's edit of another track's step");
		check(ed::mmStepSet(after.pitch[2], 3) && after.notes[2][3] == 55, "GRID: the page's step is on the machine (T3 step 4)");
		// one undo step per gesture: undoing the GRID gesture takes T3's step away, the recorded steps stay
		r.msg(R"({"op":"undo","id":9004})");
		r.run(4000);
		after = *r.desk->pattern(slot);
		check(resultOk(r, 9004) && !ed::mmStepSet(after.pitch[2], 3) && (after.pitch[0] & gridRecorded) == gridRecorded,
			"undo: the page's last gesture goes, the recorded steps stay");
		// for contrast, the path the intents replace: the page's whole copy of the pattern from before the recording
		// (a set, as the page sent every Sequence gesture) overwrites what the machine recorded
		r.msg(R"({"op":"set","id":9005,"g":903,"kind":"pattern","doc":)" + ed::json::write(ed::mmPatternToJson(p)) + "}");
		r.run(4000);
		r.msg(R"({"op":"load","kind":"pattern","slot":65})");
		r.run(3000);
		check(resultOk(r, 9005) && !survived(*r.desk->pattern(slot)), "the old whole-document set from the page's stale copy loses the recorded note (the bug the intents fix)");
	}
}

namespace
{
	// B-014: what every kind of editing costs the audio thread on the Monomachine (mdDeskFirmwareTest actions is the
	// Machinedrum's): the pattern plays; each phase repeats one user action at a person's rate (the page's commands);
	// per action the traffic, the 128/256-frame buffers a second over 50 / 100 M instructions, the hot time a second
	// (a 5-block mean over 1.3x idle) and the worst 256-frame buffer. ACTIONS / ACTIONS_BUDGET as on the MD.
	void actions(const Bytes& _rom)
	{
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		auto& m = r.m;
		const int p = std::max(0, r.desk->currentPattern());
		const auto ps = std::to_string(p);
		const auto k = std::to_string(std::max(0, r.desk->currentKit()));
		r.msg(R"({"op":"tempo","bpm":120})");
		r.msg(R"({"op":"play"})");
		r.run(2000);
		for(int i = 0; i < 20; ++i)
		{
			const auto b = r.bytesSent;
			r.run(500);
			if(r.bytesSent - b < 64)
				break;
		}
		const char* only = std::getenv("ACTIONS");
		const double budget = std::getenv("ACTIONS_BUDGET") ? std::atof(std::getenv("ACTIONS_BUDGET")) : -1;
		uint32_t rng = 777;
		const auto rnd = [&](const int _n) { rng = rng * 1664525u + 1013904223u; return static_cast<int>((rng >> 8) % static_cast<uint32_t>(_n)); };
		int gesture = 4000;
		double idleMean = 0;
		std::printf("== B-014 MM actions (stream %s): action | edits | dumps CCs bytes/s | heavy 128 / 256 a second | hot ms/s | worst 256 (M instr)\n",
			mmDesk::emulatorProfile().stream.valueBytesPerSecond > 0 ? "on" : "off");
		const auto action = [&](const char* _name, const double _ms, const double _everyMs, const std::function<void(int)>& _edit)
		{
			if(only && std::string(_name) != "idle" && ("," + std::string(only) + ",").find("," + std::string(_name) + ",") == std::string::npos)
				return;
			const auto b0 = r.bytesSent, d0 = r.dumpsSent, c0 = r.ccsSent;
			m.resetAudioTime();
			const auto start = m.now();
			int n = 0;
			while(double(m.now() - start) * 1000.0 / g_rate < _ms)
			{
				const double t = double(m.now() - start) * 1000.0 / g_rate;
				if(_edit && t >= n * _everyMs)
					_edit(n++);
				r.run(10);
			}
			if(_edit)
				r.run(3000);	// what the edits leave: the last dump, its read-back
			const double secs = double(m.now() - start) / g_rate;
			const auto& v = m.blockMInstr;
			double mean = 0;
			for(const auto x : v)
				mean += x;
			mean /= double(std::max<size_t>(1, v.size()));
			if(!_edit)
				idleMean = mean;
			const double base = idleMean > 0 ? idleMean : mean;
			size_t h2 = 0, h4 = 0, hot = 0;
			float worst4 = 0;
			for(size_t i = 0; i + 2 <= v.size(); i += 2)
				h2 += v[i] + v[i + 1] > 50;
			for(size_t i = 0; i + 4 <= v.size(); i += 4)
			{
				const float w = v[i] + v[i + 1] + v[i + 2] + v[i + 3];
				h4 += w > 100;
				worst4 = std::max(worst4, w);
			}
			for(size_t i = 0; i + 5 <= v.size(); ++i)
				hot += (v[i] + v[i + 1] + v[i + 2] + v[i + 3] + v[i + 4]) / 5 > 1.3 * base;
			const double hotMs = double(hot) * g_block * 1000.0 / g_rate / secs;
			std::printf("  %-12s %4d | %4zu %5zu %6.0f | %5.1f %5.1f | %5.0f | %5.1f\n", _name, n, r.dumpsSent - d0, r.ccsSent - c0, double(r.bytesSent - b0) / secs,
				double(h2) / secs, double(h4) / secs, hotMs, worst4);
			if(budget >= 0 && _edit)
				check(hotMs <= budget, std::string(_name) + ": hot time within the budget (" + std::to_string(int(hotMs)) + " ms/s, budget " + std::to_string(int(budget)) + ")");
		};
		const auto noteRow = [&](const int _t)
		{
			std::string st;
			for(int s = 0; s < 16; ++s)
				if(rnd(3) == 0)
					st += std::string(st.empty() ? "" : ",") + "[" + std::to_string(s) + ",{\"n\":[" + std::to_string(48 + rnd(24)) + "],\"a\":1,\"f\":1,\"l\":1}]";
			return "{\"t\":" + std::to_string(_t) + ",\"steps\":[" + st + "]}";
		};
		const auto params = [&](const int _tracks, const int _g)
		{
			std::string vals;
			for(int t = 0; t < _tracks; ++t)
				for(int pg = 0; pg < 6; ++pg)
					for(int i = 0; i < 8; ++i)
						if(rnd(3))
							vals += std::string(vals.empty() ? "" : ",") + "[" + std::to_string(t) + "," + std::to_string(pg) + "," + std::to_string(i) + "," + std::to_string(rnd(128)) + "]";
			return "{\"op\":\"params\",\"k\":" + k + ",\"values\":[" + vals + "],\"g\":" + std::to_string(_g) + "}";
		};
		action("idle", 6000, 0, {});
		{ const int g = ++gesture; action("lockDrag", 6000, 16, [&](const int _n) { r.msg("{\"op\":\"lock\",\"g\":" + std::to_string(g) + ",\"p\":" + ps + ",\"t\":0,\"page\":2,\"i\":1,\"s\":" + std::to_string((_n % 4) * 4) + ",\"v\":" + std::to_string((_n * 7) % 128) + "}"); }); }
		action("genR", 6000, 400, [&](const int _n) { r.msg("{\"op\":\"steps\",\"g\":" + std::to_string(++gesture) + ",\"p\":" + ps + ",\"from\":0,\"to\":16,\"rows\":[" + noteRow(_n % 6) + "]}"); });
		action("genAllR", 6000, 800, [&](const int) { std::string rows; for(int t = 0; t < 6; ++t) rows += (t ? "," : "") + noteRow(t); r.msg("{\"op\":\"steps\",\"g\":" + std::to_string(++gesture) + ",\"p\":" + ps + ",\"from\":0,\"to\":16,\"rows\":[" + rows + "]}"); });
		{ const int g = ++gesture; action("pianoPaint", 6000, 50, [&](const int _n) { r.msg("{\"op\":\"step\",\"g\":" + std::to_string(g) + ",\"p\":" + ps + ",\"t\":1,\"s\":" + std::to_string(_n % 16) + ",\"v\":{\"n\":[" + std::to_string(48 + _n % 24) + "],\"a\":1,\"f\":1,\"l\":1}}"); }); }
		{ const int g = ++gesture; action("mutR", 6000, 400, [&](const int) { r.msg(params(1, g)); }); }
		{ const int g = ++gesture; action("mutAllR", 6000, 800, [&](const int) { r.msg(params(6, g)); }); }
		{ const int g = ++gesture; action("paramDrag", 6000, 16, [&](const int _n) { r.msg("{\"op\":\"param\",\"g\":" + std::to_string(g) + ",\"k\":" + k + ",\"t\":2,\"page\":1,\"i\":3,\"v\":" + std::to_string(_n % 128) + "}"); }); }
		{ const int g = ++gesture; action("levelDrag", 6000, 16, [&](const int _n) { r.msg("{\"op\":\"level\",\"g\":" + std::to_string(g) + ",\"k\":" + k + ",\"t\":3,\"v\":" + std::to_string(_n % 128) + "}"); }); }
		action("machine", 6000, 500, [&](const int _n) { r.msg("{\"op\":\"machine\",\"g\":" + std::to_string(++gesture) + ",\"k\":" + k + ",\"t\":4,\"model\":" + std::to_string(1 + _n % 4) + ",\"keepFx\":true}"); });
		action("muteBurst", 6000, 30, [&](const int _n) { r.msg("{\"op\":\"mute\",\"t\":" + std::to_string(_n % 6) + ",\"on\":" + ((_n / 6) % 2 ? "false" : "true") + "}"); });
		action("copyPaste", 6000, 500, [&](const int _n) { r.msg("{\"op\":\"copySteps\",\"p\":" + ps + ",\"t\":" + std::to_string(_n % 3) + ",\"from\":0,\"to\":16}"); r.msg("{\"op\":\"pasteSteps\",\"g\":" + std::to_string(++gesture) + ",\"p\":" + ps + ",\"t\":" + std::to_string(3 + _n % 3) + ",\"from\":0}"); });
		action("clearUndo", 6000, 700, [&](const int _n) { if(_n % 2 == 0) r.msgConfirmed("{\"op\":\"clearPattern\",\"g\":" + std::to_string(++gesture) + ",\"p\":" + ps + "}"); else r.msg(R"({"op":"undo"})"); });
		{ const int g = ++gesture; action("lengthDrag", 6000, 50, [&](const int _n) { r.msg("{\"op\":\"length\",\"g\":" + std::to_string(g) + ",\"p\":" + ps + ",\"v\":" + std::to_string(16 + _n % 48) + "}"); }); }
		r.msg("{\"op\":\"length\",\"p\":" + ps + ",\"v\":16}");
		{ const int g = ++gesture; action("transpose", 6000, 50, [&](const int _n) { r.msg("{\"op\":\"transpose\",\"g\":" + std::to_string(g) + ",\"p\":" + ps + ",\"v\":" + std::to_string(_n % 24 - 12) + "}"); }); }
		{ const int g = ++gesture; action("tempoDrag", 6000, 33, [&](const int _n) { r.msg("{\"op\":\"tempo\",\"g\":" + std::to_string(g) + ",\"bpm\":" + std::to_string(100 + _n % 60) + "}"); }); }
		r.msg(R"({"op":"tempo","bpm":120})");
		action("keyboard", 6000, 125, [&](const int _n) { if(_n % 2 == 0) r.msg("{\"op\":\"noteOn\",\"t\":" + std::to_string(_n % 6) + ",\"vel\":100,\"pitch\":0}"); else r.msg("{\"op\":\"noteOff\",\"t\":" + std::to_string((_n - 1) % 6) + ",\"pitch\":0}"); });
		action("undoRedo", 6000, 500, [&](const int _n) { r.msg(_n % 2 ? R"({"op":"redo"})" : R"({"op":"undo"})"); });
		action("select", 8000, 1000, [&](const int _n) { r.msgConfirmed("{\"op\":\"select\",\"p\":" + std::to_string(_n % 2 ? p : (p + 1) % 128) + ",\"now\":true}"); });
		r.msgConfirmed("{\"op\":\"select\",\"p\":" + ps + ",\"now\":true}");
		action("loadKit", 8000, 1000, [&](const int _n) { r.msgConfirmed("{\"op\":\"loadKit\",\"k\":" + std::to_string(_n % 2 ? std::stoi(k) : (std::stoi(k) + 1) % 64) + ",\"force\":true}"); });
		action("after", 4000, 0, {});
		r.msg(R"({"op":"stop"})");
		r.run(300);
	}
}

namespace
{
	// The kit that plays as the machine holds it (its memory, the test's own oracle).
	std::optional<ed::MmKit> workingKitInMemory(const Rig& _r)
	{
		Bytes region;
		uint32_t seq = 0;
		if(!_r.tel.readWorkingKit(region, seq) || region.size() < 5 + ed::MmKit::g_rawSize)
			return std::nullopt;
		return ed::mmKitFromRaw(Bytes(region.begin() + 5, region.begin() + 5 + ed::MmKit::g_rawSize),
			static_cast<uint8_t>(region[0] & 127));
	}

	std::string machineName(const int _id)
	{
		const auto* m = ed::mmMachine(static_cast<uint8_t>(_id));
		return m ? std::string(m->name) : std::to_string(_id);
	}

	int anotherMachine(const int _model) { return _model == 3 ? 5 : 3; }	// SID-6581 or SWAVE-PULS

	// B-166: what the firmware's own machine change leaves in the AMP page of a track, for each machine: a machine change
	// by 0x5B alone (no page values from the editor), read from the machine's memory
	void fxDefaults(const Bytes& _rom)
	{
		std::puts("machine change, AMP page by machine (B-166)");
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		r.run(1500);
		int gid = 8000;
		for(const int id : {3, 13, 14, 15, 16, 3, 17, 18, 19, 0, 13, 12})
		{
			const auto* info = ed::mmMachine(static_cast<uint8_t>(id));
			if(!info)
				continue;
			auto k = *r.desk->workingKit();
			k.machines[4] = static_cast<uint8_t>(id);
			r.msg(R"({"op":"set","id":)" + std::to_string(++gid) + R"(,"kind":"workingKit","doc":)" + ed::json::write(ed::mmKitToJson(k)) + "}");
			r.run(800);
			const auto mem = workingKitInMemory(r);
			if(!mem)
				continue;
			const auto& a = mem->tracks[4].pages[1];
			std::printf("  %-12s fx %d  memory machine %d  AMP ATK %d HLD %d DEC %d REL %d DIST %d VOL %d PAN %d PORT %d\n", info->name, info->fx ? 1 : 0,
				mem->machines[4], a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7]);
		}
	}

	// B-027: a track's machine changed on the Sound page stays, with the kit's other unsaved edits, after what the
	// tester did next: back on the Sequence page a step of the pattern that plays (its dump, taken on SYSEX RECV, makes
	// the OS 1.32B load the kit the pattern links from its slot), stopped and while playing; PLAY and STOP; another
	// pattern with the same kit and back. The factory kit, then a kit the user saved. The machine (memory) and the page
	// (the working kit) must both hold the edited kit, all of it.
	void machineStays(const Bytes& _rom)
	{
		std::puts("machine stays (B-027)");
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		r.run(1500);
		int gesture = 7000;
		const auto machine = [&](const int _t, const int _model)
		{
			r.msg("{\"op\":\"machine\",\"g\":" + std::to_string(++gesture) + ",\"k\":"
				+ std::to_string(r.desk->currentKit()) + ",\"t\":" + std::to_string(_t)
				+ ",\"model\":" + std::to_string(_model) + ",\"keepFx\":true}");
		};
		// as the Sequence page sends a click on a step: on, then off again (two dumps of the pattern that plays)
		const auto stepOnOff = [&](const int _t)
		{
			for(const bool on : {true, false})
			{
				r.msg("{\"op\":\"step\",\"g\":" + std::to_string(++gesture) + ",\"p\":"
					+ std::to_string(r.desk->currentPattern()) + ",\"t\":"
					+ std::to_string(_t) + ",\"s\":7,\"v\":" + (on ? std::string(R"({"n":[60],"a":1,"f":1,"l":1})")
						: std::string("null")) + "}");
				r.run(6000);
			}
		};
		const auto stays = [&](const std::string& _when, const int _t, const int _model)
		{
			const auto mem = workingKitInMemory(r);
			const auto w = r.desk->workingKit();
			const int m = mem ? mem->machines[static_cast<size_t>(_t)] : -1, d = w
				? w->machines[static_cast<size_t>(_t)] : -1;
			check(m == _model && d == _model, _when + ": T" + std::to_string(_t + 1) + " plays " + machineName(_model)
				+ " (memory " + machineName(m) + ", page "
				+ machineName(d) + ")");
			check(mem && w && ed::mmKitRaw(*mem) == ed::mmKitRaw(*w) && kitWorking(r) == "edited",
				_when + ": the machine holds the page's kit, " + kitWorking(r));
		};
		const auto round = [&](const std::string& _kit, const int _t)
		{
			const int p = r.desk->currentPattern();
			const int model = anotherMachine(r.desk->workingKit()->machines[static_cast<size_t>(_t)]);
			std::printf("== %s: T%d becomes %s (pattern %d, kit %d)\n", _kit.c_str(), _t + 1,
				machineName(model).c_str(), p + 1, r.desk->currentKit() + 1);
			// the Sound page: the machine picker, then a value of the new machine (FLT BASE)
			machine(_t, model);
			r.run(1500);
			const auto base = r.desk->workingKit()->tracks[static_cast<size_t>(_t)].pages[2][0] ^ 0x10;
			r.msg("{\"op\":\"param\",\"g\":" + std::to_string(++gesture) + ",\"k\":"
				+ std::to_string(r.desk->currentKit()) + ",\"t\":" + std::to_string(_t)
				+ ",\"page\":2,\"i\":0,\"v\":" + std::to_string(base) + "}");
			r.run(1500);
			stays("on Sound", _t, model);
			stepOnOff((_t + 2) % 6);
			stays("a step on Sequence, stopped", _t, model);
			// playing: another track's machine, then a step
			const int t2 = (_t + 1) % 6,
				model2 = anotherMachine(r.desk->workingKit()->machines[static_cast<size_t>(t2)]);
			r.msg(R"({"op":"play"})");
			r.run(2000);
			machine(t2, model2);
			r.run(1500);
			stepOnOff((_t + 2) % 6);
			stays("a step on Sequence, playing", _t, model);
			stays("a step on Sequence, playing", t2, model2);
			r.msg(R"({"op":"stop"})");
			r.run(1500);
			stays("stopped", _t, model);
			// another pattern with the same kit, and back
			int same = -1;
			for(int q = 0; q < 128 && same < 0; ++q)
				if(q != p && r.desk->pattern(static_cast<uint8_t>(q))
					&& r.desk->pattern(static_cast<uint8_t>(q))->kit == r.desk->currentKit())
					same = q;
			check(same >= 0, "another pattern links kit " + std::to_string(r.desk->currentKit() + 1));
			if(same < 0)
				return;
			r.msgConfirmed("{\"op\":\"select\",\"p\":" + std::to_string(same) + "}");
			r.run(2500);
			stays("pattern " + std::to_string(same + 1) + ", the same kit", _t, model);
			r.msgConfirmed("{\"op\":\"select\",\"p\":" + std::to_string(p) + "}");
			r.run(2500);
			stays("pattern " + std::to_string(p + 1) + " again", _t, model);
		};
		round("the factory kit", 0);
		// a kit the user saved: SAVE KIT, then the same on another track
		r.msg(R"({"op":"saveKit"})");
		r.run(3000);
		check(kitWorking(r) == "clean", "SAVE KIT: the kit that plays is its slot");
		round("a saved kit", 3);
	}

	// B-027 over HW MIDI (MM-P4): the step's dump waits for the person's SYSEX RECV (hwSend), and the machine reloads
	// the kit when it takes it. The page has no memory to read there: without the restore it would go on showing the
	// machine change the Monomachine no longer plays.
	void machineStaysHw(const Bytes& _rom)
	{
		std::puts("machine stays over HW MIDI (B-027)");
		Rig r(_rom, true);
		r.msg(R"({"op":"ready"})");
		const auto t0 = r.ms();
		while(r.ms() - t0 < 20000 && !(r.desk->currentPattern() >= 0
			&& r.desk->pattern(static_cast<uint8_t>(r.desk->currentPattern())) && r.desk->workingKit()
			&& r.desk->kit(static_cast<uint8_t>(std::max(0, r.desk->currentKit())))))
			r.run(50);
		check(r.desk->workingKit() && r.desk->kit(static_cast<uint8_t>(std::max(0, r.desk->currentKit()))),
			"the current pattern and its kit arrive over DIN");
		if(!r.desk->workingKit())
			return;
		const int model = anotherMachine(r.desk->workingKit()->machines[0]);
		r.msg("{\"op\":\"machine\",\"g\":1,\"k\":" + std::to_string(r.desk->currentKit()) + ",\"t\":0,\"model\":"
			+ std::to_string(model) + ",\"keepFx\":true}");
		r.run(1500);
		r.msg("{\"op\":\"step\",\"g\":2,\"p\":" + std::to_string(r.desk->currentPattern())
			+ R"(,"t":2,"s":7,"v":{"n":[60],"a":1,"f":1,"l":1}})");
		r.run(500);
		r.userKeys(mmDesk::RecvSession::enterMacro());
		r.run(1500);
		r.msg(R"({"op":"hwSend"})");
		r.run(2000);
		r.userKeys(mmDesk::RecvSession::exitKeys());
		r.run(2000);
		const auto mem = workingKitInMemory(r);
		const auto w = r.desk->workingKit();
		const int m = mem ? mem->machines[0] : -1, d = w ? w->machines[0] : -1;
		check(m == model && d == model, "a step sent on the person's SYSEX RECV: T1 plays " + machineName(model)
			+ " (memory " + machineName(m) + ", page "
			+ machineName(d) + ")");
		check(mem && w && ed::mmKitRaw(*mem) == ed::mmKitRaw(*w), "the machine holds the page's kit");
	}
}

namespace
{
	// B-051: an imported global with no channel for a track (CHANNEL SPAN 0, or the base channel OFF, as in a 2008
	// backup) leaves the editor's sound values on T2-T6 unheard: they went as CCs on the track's channel. A sound edit
	// must reach the machine (its memory) whatever the global's MIDI channels, and must not land on another track.
	// The globals go in as an import does (SyxJob: the dump, then 0x56 for the active one); MM_SYX adds the user's own
	// backup's globals, read in place (never copied).
	void importGlobals(Rig& _r, const Bytes& _file, const std::string& _name)
	{
		mdJucePlugin::SyxJob<MmSyxTraits> job;
		job.open(_file, _name, machineDocs(*_r.desk), {_r.desk->currentPattern(), _r.desk->currentKit(), _r.desk->currentSong(), _r.desk->currentGlobal()});
		const ImportTap tap(*_r.desk, job);
		const auto why = job.start({"global"}, {}, machineDocs(*_r.desk));
		check(why.empty(), "the import of the globals starts" + (why.empty() ? std::string() : ": " + why));
		const auto t0 = _r.ms();
		while(job.running() && _r.ms() - t0 < 120000)
		{
			if(_r.desk->isInputReady())
				if(auto p = job.step(_r.desk->machine(), _r.ms(), false))
					g_contract(*p);
			_r.run(10);
		}
		_r.desk->setSysexTap({});
		_r.run(2000);
		// the machine is on SYSEX RECV until the desk leaves it (idle 3 s, then the exit keys; B-062's macro is longer): the
		// edits that follow are for the main screen
		for(int i = 0; i < 300 && _r.desk->recvState() != "idle"; ++i)
			_r.run(100);
	}

	// B-051, F3: the global the machine ships with (every slot of a fresh machine is elektronData::mmFactoryGlobal; FACTORY_PRINT=1
	// prints it raw), GLOBAL › Clear (span 0, base 4 and TEMPO SYNC changed, then globalReset: the factory global
	// reads back, a mute reaches T1-T6), and the slot keys (globalSlot: the machine says the slot is active).
	void factoryGlobal(const Bytes& _rom)
	{
		std::puts("factory global, Clear, the slot keys (B-051, F3)");
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		r.run(1000);
		for(uint8_t s = 0; s < ed::MmGlobal::g_slots; ++s)
		{
			const auto g = r.desk->global(s);
			if(g && std::getenv("FACTORY_PRINT"))
			{
				const auto raw = ed::mmGlobalRaw(*g);
				std::printf("  MM factory global %d raw:", s + 1);
				for(size_t i = 0; i < raw.size(); ++i) std::printf("%s0x%02x,", i % 16 ? " " : "\n    ", raw[i]);
				std::printf("\n");
			}
			std::string diff;
			if(g)
			{
				const auto a = ed::mmGlobalRaw(*g), b = ed::mmGlobalRaw(ed::mmFactoryGlobal(s));
				for(size_t i = 0; i < a.size() && diff.size() < 120; ++i)
					if(a[i] != b[i]) { char x[24]; std::snprintf(x, sizeof x, " %03zx:%02x/%02x", i, a[i], b[i]); diff += x; }
				if(g->version != 3 || g->revision != 1) diff += " format " + std::to_string(g->version) + "." + std::to_string(g->revision);
			}
			check(g && *g == ed::mmFactoryGlobal(s), "global " + std::to_string(s + 1) + " of a fresh machine is elektronData::mmFactoryGlobal" + diff);
		}
		const auto cur = static_cast<uint8_t>(r.desk->currentGlobal());
		r.msg(R"({"op":"globalMidi","g":7301,"span":0,"base":3,"clockIn":true})");
		r.run(6000);
		const auto g = r.desk->global(cur);
		check(g && g->channelSpan == 0 && g->baseChannel == 3 && g->tempoSync == 1, "span 0, base 4, TEMPO SYNC EXT read back");
		r.msg(R"({"op":"globalReset","g":7302})");
		check(r.lastResult().find("ok")->asBool(), "globalReset taken");
		r.run(6000);
		const auto back = r.desk->global(cur);
		check(back && *back == ed::mmFactoryGlobal(cur), "the active global reads back as the factory global (GLOBAL " + std::to_string(cur + 1) + ")");
		r.run(7000);	// the channels settle (ChannelReach)
		int landed = 0;
		for(int t = 0; t < 6; ++t)
		{
			r.msg("{\"op\":\"mute\",\"t\":" + std::to_string(t) + ",\"on\":true}");
			r.run(600);
			landed += ((r.tel.mutes.load() >> t) & 1) == 1;
			r.msg("{\"op\":\"mute\",\"t\":" + std::to_string(t) + ",\"on\":false}");
			r.run(600);
		}
		check(landed == 6, "after the reset a mute reaches each of T1-T6 (" + std::to_string(landed) + " of 6)");
		// the slot keys: GLOBAL 3 active, then back
		const int to = cur == 2 ? 3 : 2;
		r.msg("{\"op\":\"globalSlot\",\"slot\":" + std::to_string(to) + "}");
		r.run(3000);
		check(r.desk->currentGlobal() == to && r.desk->global(static_cast<uint8_t>(to)).has_value(), "globalSlot: GLOBAL " + std::to_string(to + 1) + " is active, read");
		// B-067: a dump on SYSEX RECV with GLOBAL 3 active: the RECV macro opens that global's EDIT menu (it pressed
		// ENTER on whichever slot the SLOT screen's cursor was on, which made GLOBAL 6 active)
		{
			const auto p = static_cast<uint8_t>((std::max(0, r.desk->currentPattern()) + 9) % 128);
			const auto len = r.desk->pattern(p) && r.desk->pattern(p)->length == 32 ? 48 : 32;
			r.msg("{\"op\":\"length\",\"g\":7303,\"p\":" + std::to_string(p) + ",\"v\":" + std::to_string(len) + "}");
			r.run(9000);
			check(r.desk->pattern(p) && r.desk->pattern(p)->length == len, "a pattern edit on SYSEX RECV with GLOBAL " + std::to_string(to + 1) + " active reads back");
			check(r.machineGlobal == to && r.desk->currentGlobal() == to, "and GLOBAL " + std::to_string(to + 1) + " stays active (the machine says GLOBAL "
				+ std::to_string(r.machineGlobal + 1) + ", the desk " + std::to_string(r.desk->currentGlobal() + 1) + ")");
		}
		r.msg("{\"op\":\"globalSlot\",\"slot\":" + std::to_string(cur) + "}");
		r.run(3000);
		check(r.desk->currentGlobal() == cur, "and back to GLOBAL " + std::to_string(cur + 1));
	}

	// B-051, F3, measuring: what the global's undecoded bytes do (x07-x11, x30-x35, the 6 "control" bytes x36-x3b). Each byte
	// set to 1 (0 when it is not 0; GPROBE_VAL another value), the global made active, then: the machine's MIDI out while it
	// plays 1 s (clock F8, Start FA, Stop FC), a pattern picked (program change out), and a program change sent in on
	// each channel (does the pattern follow).
	void globalProbe(const Bytes& _rom)
	{
		std::puts("global probe (undecoded bytes)");
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		r.run(1000);
		const auto cur = static_cast<uint8_t>(r.desk->currentGlobal());
		const auto g0 = *r.desk->global(cur);
		const auto raw0 = ed::mmGlobalRaw(g0);
		std::printf("  factory raw:");
		for(size_t i = 0; i < raw0.size(); ++i) std::printf("%s%02x", i % 32 ? " " : "\n   ", raw0[i]);
		std::printf("\n");
		int f8 = 0, fa = 0, fc = 0, pcs = 0, pcCh = -1, pcV = -1;
		r.m.onMidi = [&](const synthLib::SMidiEvent& _e)
		{
			if(_e.a == 0xf8) ++f8; else if(_e.a == 0xfa) ++fa; else if(_e.a == 0xfc) ++fc;
			else if((_e.a & 0xf0) == 0xc0) { ++pcs; pcCh = _e.a & 15; pcV = _e.b; }
		};
		const auto measure = [&](const char* _what)
		{
			f8 = fa = fc = pcs = 0; pcCh = pcV = -1;
			r.msg(R"({"op":"play"})"); r.run(1000); r.msg(R"({"op":"stop"})"); r.run(600);
			const int p0 = r.desk->currentPattern();
			r.msg("{\"op\":\"select\",\"p\":" + std::to_string(p0 == 3 ? 4 : 3) + "}"); r.run(800);
			const int pcOut = pcs, outCh = pcCh;
			// program change in: on each channel in turn, a pattern the machine is not on
			int inCh = -1;
			for(int ch = 0; ch < 16 && inCh < 0; ++ch)
			{
				const int want = 10 + ch, before = r.desk->currentPattern();
				r.out.push_back({static_cast<uint8_t>(0xc0 | ch), static_cast<uint8_t>(want)});
				r.run(400);
				if(r.desk->currentPattern() == want && before != want) inCh = ch;
			}
			std::printf("  %-22s clock out %3d, start %d, stop %d; PC out %d (ch %d); PC in: %s\n", _what, f8, fa, fc, pcOut, outCh + 1,
				inCh < 0 ? "no" : ("ch " + std::to_string(inCh + 1)).c_str());
			r.msg(R"({"op":"select","p":0})"); r.run(800);
		};
		measure("as booted");
		std::vector<size_t> cand;
		for(size_t i = 0x07; i < 0x12; ++i) cand.push_back(i);
		for(size_t i = 0x30; i < 0x3c; ++i) cand.push_back(i);
		if(const char* only = std::getenv("GPROBE_BYTES")) { cand.clear(); for(const char* q = only; *q;) { cand.push_back(std::strtoul(q, const_cast<char**>(&q), 16)); if(*q == ',') ++q; } }
		for(const auto i : cand)
		{
			auto raw = raw0;
			raw[i] = raw0[i] ? 0 : 1;
			if(const char* v = std::getenv("GPROBE_VAL")) raw[i] = static_cast<uint8_t>(std::strtoul(v, nullptr, 16));
			if(const char* also = std::getenv("GPROBE_ALSO"))	// "0c=1": another byte set with it
				raw[std::strtoul(also, nullptr, 16)] = static_cast<uint8_t>(std::strtoul(std::strchr(also, '=') + 1, nullptr, 16));
			r.msg(R"({"op":"set","kind":"global","doc":)" + ed::json::write(ed::mmGlobalToJson(*ed::mmGlobalFromRaw(raw, cur))) + "}");
			r.run(5000);
			char what[40];
			std::snprintf(what, sizeof what, "byte %02zx %02x -> %02x:", i, raw0[i], raw[i]);
			measure(what);
			r.msg(R"({"op":"set","kind":"global","doc":)" + ed::json::write(ed::mmGlobalToJson(g0)) + "}");
			r.run(5000);
		}
		r.m.onMidi = nullptr;
	}

	// B-051, measuring: which track a CC on each MIDI channel reaches, under a global with these channels (SPAN_PROBE=
	// "base,span" 0-based, e.g. "12,6" or "0,0"). Prints a line per channel: the track whose AMP value moved.
	void channelProbe(const Bytes& _rom)
	{
		const std::string spec = std::getenv("SPAN_PROBE") ? std::getenv("SPAN_PROBE") : "0,6";
		const int base = std::atoi(spec.c_str()), span = std::atoi(spec.substr(spec.find(',') + 1).c_str());
		std::printf("channel probe: base %d span %d\n", base, span);
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		const auto cur = static_cast<uint8_t>(r.desk->currentGlobal());
		ed::MmDocuments docs;
		auto g = r.desk->documents().globals.at(cur);
		g.baseChannel = static_cast<uint8_t>(base);
		g.channelSpan = static_cast<uint8_t>(span);
		docs.globals[cur] = g;
		importGlobals(r, ed::writeSyx(docs), "probe");
		r.run(5000);
		for(uint8_t ch = 0; ch < 16; ++ch)
		{
			const auto before = workingKitInMemory(r);
			uint8_t v = static_cast<uint8_t>(50 + ch);
			while(std::any_of(before->tracks.begin(), before->tracks.end(), [&](const auto& _t) { return _t.pages[1][3] == v; }))
				v = static_cast<uint8_t>((v + 1) & 127);
			r.out.push_back({static_cast<uint8_t>(0xb0 | ch), 59, v});	// AMP page index 3
			r.run(300);
			const auto after = workingKitInMemory(r);
			std::string hit;
			for(size_t t = 0; t < 6; ++t)
				if(after->tracks[t].pages[1][3] != before->tracks[t].pages[1][3])
					hit += " T" + std::to_string(t + 1);
			std::printf("    channel %2d (0-based %2d):%s\n", ch + 1, ch, hit.empty() ? " -" : hit.c_str());
		}
	}

	void channelSpan(const Bytes& _rom)
	{
		std::puts("sound edits whatever the MIDI channels (B-051)");
		struct Variant { std::string name; std::function<void(ed::MmGlobal&)> change; Bytes file; };
		std::vector<Variant> variants{
			{"CHANNEL SPAN 0", [](ed::MmGlobal& _g) { _g.channelSpan = 0; }, {}},
			{"base channel OFF", [](ed::MmGlobal& _g) { _g.baseChannel = 127; }, {}},
			{"base channel 13, span 6", [](ed::MmGlobal& _g) { _g.baseChannel = 12; _g.channelSpan = 6; }, {}},
		};
		if(const char* path = std::getenv("MM_SYX"); path && *path)
		{
			std::ifstream in(path, std::ios::binary);
			if(in)
				variants.push_back({"the backup's globals (MM_SYX)", {}, Bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>())});
		}
		const std::string only = std::getenv("SPAN_ONLY") ? std::getenv("SPAN_ONLY") : "";	// a part of a variant's name
		for(const auto& v : variants)
		{
			if(!only.empty() && v.name.find(only) == std::string::npos)
				continue;
			std::printf("  %s\n", v.name.c_str());
			Rig r(_rom);
			r.msg(R"({"op":"ready"})");
			r.desk->setProbe(mmDesk::Desk::Probe::Running);
			r.run(600);
			r.loadAll();
			r.run(1000);
			if(v.change)
			{
				const auto cur = static_cast<uint8_t>(r.desk->currentGlobal());
				ed::MmDocuments docs;
				auto g = r.desk->documents().globals.at(cur);
				v.change(g);
				docs.globals[cur] = g;
				importGlobals(r, ed::writeSyx(docs), v.name);
			}
			else
				importGlobals(r, v.file, v.name);
			const auto& gs = r.desk->documents().globals;
			const auto gi = gs.find(static_cast<uint8_t>(r.desk->currentGlobal()));
			check(gi != gs.end(), "the active global is read back");
			if(gi == gs.end())
				continue;
			std::printf("    active global %d: base channel %d, span %d, auto %d, multi trig %d, multi map %d\n", gi->first + 1, gi->second.baseChannel,
				gi->second.channelSpan, gi->second.autoChannel, gi->second.multiTrigChannel, gi->second.multiMapChannel);
			const auto k = std::to_string(r.desk->currentKit());
			int gesture = 5100;
			for(int t = 0; t < 6; ++t)
			{
				const auto before = workingKitInMemory(r);
				if(!before)
				{
					check(false, "the kit that plays is in memory");
					break;
				}
				const int want = (before->tracks[static_cast<size_t>(t)].pages[1][3] + 41) % 128;
				const int level = (before->levels[static_cast<size_t>(t)] + 23) % 128;
				r.msg("{\"op\":\"param\",\"g\":" + std::to_string(++gesture) + ",\"k\":" + k + ",\"t\":" + std::to_string(t)
					+ ",\"page\":1,\"i\":3,\"v\":" + std::to_string(want) + "}");
				r.msg("{\"op\":\"level\",\"g\":" + std::to_string(++gesture) + ",\"k\":" + k + ",\"t\":" + std::to_string(t)
					+ ",\"v\":" + std::to_string(level) + "}");
				r.run(4000);
				const auto after = workingKitInMemory(r);
				const int got = after ? after->tracks[static_cast<size_t>(t)].pages[1][3] : -1;
				const int gotLevel = after ? after->levels[static_cast<size_t>(t)] : -1;
				std::string others;
				for(size_t o = 0; after && o < 6; ++o)
					if(static_cast<int>(o) != t && (after->tracks[o].pages[1][3] != before->tracks[o].pages[1][3] || after->levels[o] != before->levels[o]))
						others += " T" + std::to_string(o + 1);
				check(got == want && gotLevel == level, v.name + ": T" + std::to_string(t + 1) + "'s AMP value and level reach the machine (memory "
					+ std::to_string(got) + "/" + std::to_string(gotLevel) + ", sent " + std::to_string(want) + "/" + std::to_string(level) + ")");
				check(others.empty(), v.name + ": T" + std::to_string(t + 1) + "'s edit changes no other track" + (others.empty() ? "" : " (changed:" + others + ")"));
				const auto w = r.desk->workingKit();
				check(w && after && ed::mmKitRaw(*w) == ed::mmKitRaw(*after), v.name + ": the page's kit is the machine's");
			}
			// MULTI ENV: NRPN on the base channel (the track in the MSB), every track's
			if(const auto before = workingKitInMemory(r))
			{
				const int want = (before->tracks[0].multiEnv[1] + 29) % 128;
				r.msg("{\"op\":\"multiEnv\",\"g\":" + std::to_string(++gesture) + ",\"k\":" + k + ",\"i\":1,\"v\":" + std::to_string(want) + "}");
				r.run(4000);
				const auto after = workingKitInMemory(r);
				const bool all = after && std::all_of(after->tracks.begin(), after->tracks.end(), [&](const auto& _t) { return _t.multiEnv[1] == want; });
				check(all, v.name + ": a MULTI ENV value reaches every track (memory T1 " + std::to_string(after ? after->tracks[0].multiEnv[1] : -1)
					+ ", sent " + std::to_string(want) + ")");
			}
			// the mute: CC 3 on the track's channel, refused with the reason where there is none (B-026)
			for(int t = 0; t < 6; ++t)
			{
				const bool channel = ed::mmTrackChannel(gi->second, static_cast<uint8_t>(t)).has_value();
				r.msg("{\"op\":\"mute\",\"t\":" + std::to_string(t) + ",\"on\":true}");
				const bool taken = r.lastResult().find("ok")->asBool();
				r.run(600);
				const bool landed = ((r.tel.mutes.load() >> t) & 1) == 1;
				check(taken == channel && landed == channel && (r.tel.mutes.load() & ~(1 << t) & 0x3f) == 0, v.name + ": T" + std::to_string(t + 1) + "'s mute "
					+ (channel ? "lands" : "is refused, nothing muted") + " (" + (taken ? "taken" : "refused") + ", machine mutes "
					+ std::to_string(r.tel.mutes.load()) + ")");
				r.msg("{\"op\":\"mute\",\"t\":" + std::to_string(t) + ",\"on\":false}");
				r.run(600);
			}
		}
	}
}

namespace
{
	// B-049: the AMPLIFICATION envelope the editor draws (the catalogue's ampEnvelope, from ed::mmAmpAttackMs,
	// mmAmpHoldSixteenths, mmAmpFallMs) is the one the firmware plays. GND-SIN on track 1, the filter open, one note;
	// the output's level (RMS over 10 ms) against the level of a note with ATK 0 DEC 127 (the reference).
	void ampEnvelope(const Bytes& _rom)
	{
		std::puts("amp envelope (B-049)");
		Machine m(_rom, "mm", {}, true, g_mm);
		m.send(ed::mmAssignMachine(0, 1, 1));
		m.run(200);
		m.send(ed::mmSetRouting(0, 1, 0));
		m.run(200);
		// level, AMP DIST VOL PAN PORT, FILTER fully open
		for(const auto& [cc, v] : std::vector<std::pair<uint8_t, uint8_t>>{{7, 127}, {60, 0}, {61, 100}, {62, 64}, {63, 0}, {72, 0}, {73, 127},
			{74, 0}, {75, 0}, {76, 0}, {77, 0}, {78, 0}, {79, 0}})
			m.send({0xb0, cc, v});
		struct Note
		{
			std::vector<double> level;	// one value per ms from the NOTE ON
			size_t off = 0;				// the NOTE OFF, ms
		};
		const auto play = [&](const std::array<uint8_t, 4>& _ahdr, const double _gateMs, const double _tailMs)
		{
			for(uint8_t i = 0; i < 4; ++i)
				m.send({0xb0, static_cast<uint8_t>(56 + i), _ahdr[i]});
			m.run(150);
			const size_t start = m.left().size();
			m.send({0x90, 60, 100});
			m.run(_gateMs);
			const size_t off = m.left().size();
			m.send({0x80, 60, 0});
			m.run(_tailMs);
			const auto& l = m.left();
			const auto& r = m.right();
			const size_t w = g_rate / 1000;
			Note n;
			n.off = (off - start) / w;
			for(size_t i = start; i + w <= l.size(); i += w)
			{
				const size_t a = i >= start + 5 * w ? i - 5 * w : start, b = std::min(l.size(), i + 5 * w);
				double e = 0;
				for(size_t j = a; j < b; ++j)
					e += static_cast<double>(l[j]) * l[j] + static_cast<double>(r[j]) * r[j];
				n.level.push_back(std::sqrt(e / static_cast<double>(2 * (b - a))));
			}
			return n;
		};
		const auto first = [](const Note& _n, const size_t _from, const std::function<bool(double)>& _pred) -> double
		{
			for(size_t i = _from; i < _n.level.size(); ++i)
				if(_pred(_n.level[i]))
					return static_cast<double>(i);
			return -1;
		};
		const auto refNote = play({0, 0, 127, 0}, 1000, 300);
		double ref = 0;
		for(size_t i = 200; i < 900 && i < refNote.level.size(); ++i)
			ref = std::max(ref, refNote.level[i]);
		check(ref > 1e-6, "the reference note sounds");
		if(ref <= 1e-6)
			return;
		// near: the firmware's tick and the 10 ms window add some 20 ms to any time measured here
		const auto near = [](const double _measured, const double _expected) { return _measured >= 0 && std::fabs(_measured - _expected) <= _expected * 0.25 + 25; };
		const auto ms = [](const double _v) { return std::to_string(static_cast<int>(std::lround(_v))) + " ms"; };
		for(const uint8_t atk : {48, 64, 80, 96})
		{
			const auto n = play({atk, 0, 127, 0}, ed::mmAmpAttackMs(atk) + 600, 300);
			const double t = first(n, 0, [&](double v) { return v >= 0.9 * ref; });
			check(near(t, ed::mmAmpAttackMs(atk)), "ATK " + std::to_string(atk) + ": 90 % after " + ms(t) + ", the editor says " + ms(ed::mmAmpAttackMs(atk)));
		}
		for(const auto& [hold, bpm] : std::vector<std::pair<uint8_t, double>>{{16, 120}, {64, 120}, {64, 90}})
		{
			m.send(ed::mmSetTempo(bpm));
			m.run(100);
			const auto n = play({0, hold, 0, 0}, 15000.0 / bpm * hold / 8 + 800, 200);
			const double t = first(n, 30, [&](double v) { return v < 0.1 * ref; });
			const double want = ed::mmAmpHoldSixteenths(hold) * 15000.0 / bpm + ed::mmAmpFallMs(0);
			check(near(t, want), "HOLD " + std::to_string(hold) + " at " + std::to_string(static_cast<int>(bpm)) + " BPM: down 20 dB after " + ms(t)
				+ ", the editor says " + ms(want));
		}
		m.send(ed::mmSetTempo(120));
		m.run(100);
		for(const uint8_t dec : {32, 64, 80, 96})
		{
			const auto n = play({0, 0, dec, 0}, ed::mmAmpFallMs(dec) * 1.5 + 300, 200);
			const double t = first(n, 30, [&](double v) { return v < 0.1 * ref; });
			check(near(t, ed::mmAmpFallMs(dec)), "DEC " + std::to_string(dec) + ": down 20 dB after " + ms(t) + ", the editor says " + ms(ed::mmAmpFallMs(dec)));
		}
		{
			const auto n = play({0, 0, 127, 0}, 4000, 200);
			check(n.level.size() > 3900 && n.level[3900] > 0.5 * ref, "DEC 127 holds the level until the NOTE OFF (4 s)");
		}
		for(const uint8_t rel : {32, 64, 96})
		{
			const auto n = play({0, 0, 127, rel}, 300, ed::mmAmpFallMs(rel) * 1.5 + 300);
			const double t = first(n, n.off, [&](double v) { return v < 0.1 * ref; }) - static_cast<double>(n.off);
			check(near(t, ed::mmAmpFallMs(rel)), "REL " + std::to_string(rel) + ": down 20 dB " + ms(t) + " after the NOTE OFF, the editor says " + ms(ed::mmAmpFallMs(rel)));
		}
		{
			const auto n = play({0, 0, 127, 127}, 300, 5000);
			check(n.level.size() > n.off + 4800 && n.level[n.off + 4800] > 0.5 * ref, "REL 127 does not fade (5 s after the NOTE OFF)");
			// let it go: REL 0 and a new note's NOTE OFF
			play({0, 0, 0, 0}, 50, 200);
		}
	}

	// B-050 (a tester on Discord, 0.3.5): a note added in the piano roll of one track while another track's sound has
	// unsaved edits (values only, no machine change): the other track keeps them. The roll sends the note as the
	// Sequence page's step (op step with a pitch), a dump of the pattern that plays: the B-027 path. Stopped and playing,
	// on the factory kit.
	void pianoRollKeepsSound(const Bytes& _rom)
	{
		std::puts("piano roll keeps another track's sound (B-050)");
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		r.run(1500);
		int gesture = 9000;
		const auto param = [&](const int _t, const int _page, const int _i, const int _v)
		{
			r.msg("{\"op\":\"param\",\"g\":" + std::to_string(++gesture) + ",\"k\":" + std::to_string(r.desk->currentKit()) + ",\"t\":" + std::to_string(_t)
				+ ",\"page\":" + std::to_string(_page) + ",\"i\":" + std::to_string(_i) + ",\"v\":" + std::to_string(_v) + "}");
			r.run(400);
		};
		const auto rollNote = [&](const int _t, const int _s, const int _note)
		{
			r.msg("{\"op\":\"step\",\"g\":" + std::to_string(++gesture) + ",\"p\":" + std::to_string(r.desk->currentPattern()) + ",\"t\":" + std::to_string(_t)
				+ ",\"s\":" + std::to_string(_s) + ",\"v\":{\"n\":[" + std::to_string(_note) + "],\"a\":1,\"f\":1,\"l\":1}}");
			r.run(6000);
		};
		const auto keeps = [&](const std::string& _when, const int _t, const ed::MmKitTrack& _want)
		{
			const auto mem = workingKitInMemory(r);
			const auto w = r.desk->workingKit();
			const bool memOk = mem && mem->tracks[static_cast<size_t>(_t)].pages == _want.pages;
			const bool pageOk = w && w->tracks[static_cast<size_t>(_t)].pages == _want.pages;
			check(memOk && pageOk, _when + ": T" + std::to_string(_t + 1) + " keeps its sound edits (memory " + (memOk ? "yes" : "no") + ", page "
				+ (pageOk ? "yes" : "no") + ")");
			check(mem && w && ed::mmKitRaw(*mem) == ed::mmKitRaw(*w) && kitWorking(r) == "edited", _when + ": the machine holds the page's kit, " + kitWorking(r));
		};
		const int b = 1;	// T2: the sound edited
		// SYN slot 8, AMP ATK HOLD DEC REL, FILTER BASE: unsaved, on the Sound page
		const auto& before = r.desk->workingKit()->tracks[static_cast<size_t>(b)];
		param(b, 0, 7, before.pages[0][7] ^ 0x08);
		param(b, 1, 0, 70);
		param(b, 1, 1, 24);
		param(b, 1, 2, 100);
		param(b, 1, 3, 90);
		param(b, 2, 0, before.pages[2][0] ^ 0x10);
		r.run(1500);
		const auto want = r.desk->workingKit()->tracks[static_cast<size_t>(b)];
		check(want.pages[1][0] == 70 && want.pages[1][2] == 100, "the Sound page's edits are in the page's kit");
		keeps("on Sound", b, want);
		rollNote(0, 4, 64);
		keeps("a note in T1's piano roll, stopped", b, want);
		r.msg(R"({"op":"play"})");
		r.run(2000);
		rollNote(0, 10, 67);
		keeps("a note in T1's piano roll, playing", b, want);
		r.msg(R"({"op":"stop"})");
		r.run(1500);
		keeps("stopped", b, want);
	}
}

namespace
{
	// The pattern slot as the machine stores it: its own dump (request 0x68), not the desk's copy.
	std::optional<ed::MmPattern> patternInMemory(Rig& _r, const int _slot)
	{
		std::optional<ed::MmPattern> got;
		_r.tap = [&](const Bytes& _b)
		{
			if(!got && _b.size() > 7 && _b[6] == 0x67)
				got = ed::decodeMmPattern(_b);
		};
		_r.out.push_back(ed::mmPatternRequest(static_cast<uint8_t>(_slot)));
		for(int i = 0; i < 150 && !got; ++i)
			_r.run(20);
		_r.tap = nullptr;
		return got;
	}

	std::string stepList(const uint64_t _mask, const size_t _len)
	{
		std::string s;
		for(size_t i = 0; i < _len; ++i)
			if(ed::mmStepSet(_mask, i))
				s += (s.empty() ? "" : " ") + std::to_string(i + 1);
		return s.empty() ? "-" : s;
	}

	// I-010 (0.5, the piano roll's note length): what the roll writes for a note of a length is what the machine
	// stores and plays. A synth track has no LEN: the roll ends a note with a NOTE OFF trig where it ends (on the
	// step after its last; past the pattern's end on the step it reaches when the pattern goes round), so a note of
	// L steps is its trig and a NOTE OFF L steps later. The pattern is sent as the roll sends a drawn note (op steps),
	// read back from the machine (its own dump) and played: each gate (GND-SIN, ATK 0, DEC 127 = holds until the NOTE
	// OFF, REL 0) is measured from the output's level. A MIDI track has LEN (the MIDI page, lockable per step): each
	// LEN measured on the machine's MIDI out, NOTE ON to NOTE OFF; LEN 127 plays until a NOTE OFF trig.
	void noteLength(const Bytes& _rom)
	{
		std::puts("note length (I-010)");
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		r.run(1500);
		// the pattern that plays (its own kit: a pattern dump reloads it, B-027), emptied, 32 steps
		const int slot = r.desk->currentPattern(), len = 32;
		r.msg("{\"op\":\"clearPattern\",\"g\":9390,\"p\":" + std::to_string(slot) + "}");
		r.run(3000);
		r.msg("{\"op\":\"length\",\"g\":9391,\"p\":" + std::to_string(slot) + ",\"v\":" + std::to_string(len) + "}");
		r.run(3000);
		r.msg(R"({"op":"tempo","bpm":120})");
		r.run(100);
		// T1's sound as the Sound page sets it: GND-SIN, ATK 0 HOLD 0
		// DEC 127 (holds until the NOTE OFF) REL 0, the filter open, no delay, no LFO
		int g = 9400;
		r.msg("{\"op\":\"machine\",\"g\":" + std::to_string(++g) + ",\"k\":" + std::to_string(r.desk->currentKit()) + ",\"t\":0,\"model\":1,\"keepFx\":false}");
		r.run(1500);
		auto k = *r.desk->workingKit();
		k.tracks[0].pages[0][7] = 64;
		k.tracks[0].pages[1] = {0, 0, 127, 0, 0, 110, 64, 0};
		k.tracks[0].pages[2] = {0, 127, 0, 0, 0, 0, 64, 64};
		k.tracks[0].pages[3] = {64, 64, 0, 0, 64, 0, 0, 0};
		for(size_t pg = 4; pg < 7; ++pg)
			k.tracks[0].pages[pg][7] = 0;
		for(int pg = 0; pg < 7; ++pg)
			for(int i = 0; i < 8; ++i)
			{
				r.msg("{\"op\":\"param\",\"g\":" + std::to_string(++g) + ",\"k\":" + std::to_string(r.desk->currentKit()) + ",\"t\":0,\"page\":" + std::to_string(pg)
					+ ",\"i\":" + std::to_string(i) + ",\"v\":" + std::to_string(k.tracks[0].pages[static_cast<size_t>(pg)][static_cast<size_t>(i)]) + "}");
				r.run(30);
			}
		r.run(1500);
		{
			const auto mem = workingKitInMemory(r);
			check(mem && mem->machines[0] == 1 && mem->tracks[0].pages[1] == k.tracks[0].pages[1], "the machine plays the test sound: T1 GND-SIN, ATK 0 HOLD 0 DEC 127 REL 0");
		}

		// the roll's notes: {step, steps long}; the last one runs past the end, its NOTE OFF on step 3
		struct Drawn { int s, len, note; };
		const std::vector<Drawn> synth{{4, 1, 48}, {7, 2, 50}, {11, 4, 52}, {17, 8, 53}, {28, 6, 55}};
		std::string steps;
		for(const auto& d : synth)
		{
			steps += std::string(steps.empty() ? "" : ",") + "[" + std::to_string(d.s) + R"(,{"n":[)" + std::to_string(d.note) + R"(],"a":1,"f":1,"l":1}])";
			steps += ",[" + std::to_string((d.s + d.len) % len) + R"(,{"off":true}])";
		}
		// M1: LEN locked per note (the MIDI page's LEN, page 7 parameter 0), and a LEN 127 note ended by a NOTE OFF trig
		struct Midi { int s, lenValue, note; };
		const std::vector<Midi> midi{{0, 8, 60}, {2, 16, 62}, {6, 4, 64}, {8, 1, 65}, {10, 32, 67}, {16, 126, 69}, {24, 127, 71}};
		const std::vector<int> midiOffs{13, 30};	// LEN 32 on step 11 cut by a NOTE OFF on 14; LEN 127 on step 25 ended on 31
		std::string mSteps, mLocks;
		for(const auto& d : midi)
		{
			mSteps += std::string(mSteps.empty() ? "" : ",") + "[" + std::to_string(d.s) + R"(,{"n":[)" + std::to_string(d.note) + R"(],"a":1,"f":1,"l":1}])";
			mLocks += std::string(mLocks.empty() ? "" : ",") + "[7,0," + std::to_string(d.s) + "," + std::to_string(d.lenValue) + "]";
		}
		for(const int o : midiOffs)
			mSteps += ",[" + std::to_string(o) + R"(,{"off":true}])";
		r.msg("{\"op\":\"steps\",\"g\":9501,\"p\":" + std::to_string(slot) + R"(,"from":0,"to":32,"rows":[{"t":0,"steps":[)" + steps + R"(],"slide":[]},{"t":6,"steps":[)" + mSteps
			+ R"(],"slide":[],"locks":[)" + mLocks + "]}]}");
		r.run(6000);
		const auto res = r.lastResult();
		check(res.find("ok") && res.find("ok")->asBool(), "the roll's steps are taken: " + ed::json::write(res));

		{
			const auto kitNow = workingKitInMemory(r);
			check(kitNow && kitNow->machines[0] == 1 && kitNow->tracks[0].pages[1] == k.tracks[0].pages[1], "after the roll's edit the machine still plays the test sound (B-027; T1 AMP "
				+ (kitNow ? std::to_string(kitNow->tracks[0].pages[1][0]) + " " + std::to_string(kitNow->tracks[0].pages[1][1]) + " " + std::to_string(kitNow->tracks[0].pages[1][2]) + " "
					+ std::to_string(kitNow->tracks[0].pages[1][3]) : std::string("?")) + ", machine " + (kitNow ? std::to_string(kitNow->machines[0]) : std::string("?")) + ")");
		}
		// stored: the machine's own dump of the slot
		const auto mem = patternInMemory(r, slot);
		check(!!mem, "the machine sends the pattern back");
		if(!mem)
			return;
		uint64_t wantTrig = 0, wantOff = 0;
		for(const auto& d : synth)
		{
			wantTrig |= ed::mmStepBit(static_cast<size_t>(d.s));
			wantOff |= ed::mmStepBit(static_cast<size_t>((d.s + d.len) % len));
		}
		check(mem->pitch[0] == wantTrig && mem->amp[0] == wantTrig && mem->noteOff[0] == wantOff, "T1 stored: trigs on steps " + stepList(mem->pitch[0], len)
			+ ", NOTE OFF on " + stepList(mem->noteOff[0], len) + " (want " + stepList(wantTrig, len) + " / " + stepList(wantOff, len) + ")");
		bool notesOk = true;
		for(const auto& d : synth)
			notesOk = notesOk && mem->notes[0][static_cast<size_t>(d.s)] == d.note;
		check(notesOk, "T1 stored: each note's pitch");
		uint64_t wantMidi = 0;
		for(const auto& d : midi)
			wantMidi |= ed::mmStepBit(static_cast<size_t>(d.s));
		check(mem->midiTrig[0] == wantMidi && mem->midiNoteOff[0] == (ed::mmStepBit(13) | ed::mmStepBit(30)), "M1 stored: trigs on " + stepList(mem->midiTrig[0], len)
			+ ", NOTE OFF on " + stepList(mem->midiNoteOff[0], len));
		{
			const auto row = ed::mmLockRow(*mem, ed::MmLockParam{0, 7, 0});
			bool ok = row >= 0;
			for(const auto& d : midi)
				ok = ok && mem->lockRows[static_cast<size_t>(row)][static_cast<size_t>(d.s)] == d.lenValue;
			check(ok, "M1 stored: each note's LEN lock");
		}

		// played: the level, one value a ms; the MIDI out, NOTE ON and NOTE OFF frames per note
		std::map<int, std::pair<uint64_t, uint64_t>> midiOut;	// note -> on, off (the last pass)
		bool counting = false;
		r.m.onMidi = [&](const synthLib::SMidiEvent& _e)
		{
			if(!counting)
				return;
			const auto st = _e.a & 0xf0;
			if(st == 0x90 && _e.c > 0)
				midiOut[_e.b] = {r.m.now(), 0};
			else if((st == 0x80 || (st == 0x90 && _e.c == 0)) && midiOut.count(_e.b) && !midiOut[_e.b].second)
				midiOut[_e.b].second = r.m.now();
		};
		r.msg(R"({"op":"play"})");
		int last = -1, passes = 0;
		uint64_t pass2 = 0, pass3 = 0;
		while(passes < 3 || last < 6)
		{
			r.run(2);
			const int st = r.tel.step.load();
			if(st == last || st < 0 || st >= len)
				continue;
			if(st == 0 && last != 0)
			{
				++passes;
				if(passes == 2)
				{
					pass2 = r.m.now();
					counting = true;
				}
				if(passes == 3)
					pass3 = r.m.now();
			}
			last = st;
		}
		r.msg(R"({"op":"stop"})");
		r.run(500);
		r.m.onMidi = nullptr;
		const double stepMs = 125.0;	// 120 BPM, 1X
		const double passMs = (pass3 - pass2) * 1000.0 / g_rate;
		check(std::fabs(passMs - len * stepMs) < 25, "a pass is " + std::to_string(static_cast<int>(passMs)) + " ms (32 steps of 125 ms)");
		const auto& l = r.m.left();
		const size_t w = g_rate / 1000;
		std::vector<double> lvl;
		// 20 ms windows (C-3 is 7.6 ms a period), one a ms, centred: an edge is where the level crosses half
		for(size_t i = static_cast<size_t>(pass2); i + 10 * w < l.size(); i += w)
			lvl.push_back(rmsAt(l, i >= 10 * w ? i - 10 * w : 0, 20 * w));
		double ref = 0;
		for(const double v : lvl)
			ref = std::max(ref, v);
		check(ref > 1e-6, "T1 sounds");
		if(std::getenv("MMDESK_TRACE"))
			for(size_t i = 0; i < lvl.size() && i < 4200; i += 10)
				std::printf("    %5zu ms %.4f %s\n", i, lvl[i] / ref, std::string(static_cast<size_t>(lvl[i] / ref * 40), '#').c_str());
		// the gates of the second pass, in order: rising and falling through half the level
		std::vector<std::pair<double, double>> gates;
		bool on = !lvl.empty() && lvl[0] >= 0.5 * ref;
		double from = 0;
		for(size_t i = 1; i < lvl.size(); ++i)
		{
			const bool now = lvl[i] >= 0.5 * ref;
			if(now && !on)
				from = static_cast<double>(i);
			else if(!now && on && from > 0)
				gates.emplace_back(from, static_cast<double>(i));
			on = now;
		}
		std::string got;
		for(const auto& g : gates)
			got += (got.empty() ? "" : ", ") + std::to_string(static_cast<int>(g.second - g.first)) + " ms";
		std::printf("  T1 gates of the second pass: %s; %.0f Hz in the note of step 18\n", got.c_str(),
			frequency(l, static_cast<size_t>(pass2 + static_cast<uint64_t>(17 * stepMs + 300) * g_rate / 1000), g_rate / 5));
		check(gates.size() >= synth.size(), "T1: " + std::to_string(synth.size()) + " gates in the pass (" + std::to_string(gates.size()) + ")");
		for(size_t i = 0; i < synth.size() && i < gates.size(); ++i)
		{
			const double ms = gates[i].second - gates[i].first, want = synth[i].len * stepMs;
			// 20 ms: the level's window (20 ms, centred) and REL 0's fall (about 12 ms to -20 dB) lengthen a gate by some 13 ms
			check(std::fabs(ms - want) <= 20, "T1 note on step " + std::to_string(synth[i].s + 1) + ", drawn " + std::to_string(synth[i].len) + " step"
				+ (synth[i].len > 1 ? "s" : "") + ": sounds " + std::to_string(static_cast<int>(ms)) + " ms (" + std::to_string(static_cast<int>(want)) + ")");
			if(i + 1 < synth.size() && i + 1 < gates.size())
			{
				// the trig to trig distance, to show the gate starts where the roll draws it
				const double gap = gates[i + 1].first - gates[i].first, wantGap = (synth[i + 1].s - synth[i].s) * stepMs;
				check(std::fabs(gap - wantGap) <= 20, "  and the next note starts " + std::to_string(static_cast<int>(gap)) + " ms later (" + std::to_string(static_cast<int>(wantGap)) + ")");
			}
		}
		// M1: LEN ticks (6 a step), or less when the track's next trig or a NOTE OFF trig comes first; LEN 127 until one
		for(size_t i = 0; i < midi.size(); ++i)
		{
			const auto& d = midi[i];
			int next = len + midi[0].s;
			for(size_t j = i + 1; j < midi.size(); ++j)
				next = std::min(next, midi[j].s);
			for(const int o : midiOffs)
				if(o > d.s)
					next = std::min(next, o);
			const double want = d.lenValue >= 127 ? (next - d.s) * stepMs : std::min(d.lenValue * stepMs / 6, (next - d.s) * stepMs);
			const auto it = midiOut.find(d.note);
			const bool seen = it != midiOut.end() && it->second.second > it->second.first;
			const double ms = seen ? (it->second.second - it->second.first) * 1000.0 / g_rate : -1;
			check(seen && std::fabs(ms - want) <= 6, "M1 LEN " + std::to_string(d.lenValue) + " on step " + std::to_string(d.s + 1) + ": NOTE ON to NOTE OFF "
				+ std::to_string(static_cast<int>(std::lround(ms))) + " ms on the MIDI out (" + std::to_string(static_cast<int>(std::lround(want))) + ": "
				+ (d.lenValue >= 127 ? "to the NOTE OFF" : want < d.lenValue * stepMs / 6 ? "cut where the next trig or NOTE OFF is" : std::to_string(d.lenValue) + " ticks") + ")");
		}
	}
}

namespace
{
	// I-010 probe: MIDI LEN values against the length the machine plays (NOTE ON to NOTE OFF on its MIDI out), in ticks
	// of 24 a quarter note (6 a step at 1X). A MIDI track's next trig ends the note before it, so the notes are spaced:
	// one every `spacing` steps of a 64-step pattern, each with its own note number and LEN lock.
	// MM_LENPROBE="bpm spacing v1 v2 ..." picks what is probed (default: 120 BPM, 12 steps apart, 1-126).
	void midiLenProbe(const Bytes& _rom)
	{
		std::puts("MIDI LEN probe (I-010)");
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		auto p = *r.desk->pattern(64);
		p.length = 64;
		r.msg(R"({"op":"set","kind":"pattern","doc":)" + ed::json::write(ed::mmPatternToJson(p)) + "}");
		r.run(1500);
		r.msgConfirmed(R"({"op":"select","p":64})");
		r.run(300);
		int bpm = 120, spacing = 12;
		std::vector<int> values;
		if(const char* e = std::getenv("MM_LENPROBE"))
		{
			std::istringstream in(e);
			in >> bpm >> spacing;
			for(int v; in >> v;)
				values.push_back(v);
		}
		if(values.empty())
			for(int v = 1; v <= 126; ++v)
				values.push_back(v);
		r.msg("{\"op\":\"tempo\",\"bpm\":" + std::to_string(bpm) + "}");
		r.run(100);
		const double tickMs = 60000.0 / bpm / 24;
		const int per = (64 + spacing - 1) / spacing;
		int g = 9600;
		std::string line;
		for(size_t at = 0; at < values.size(); at += static_cast<size_t>(per))
		{
			std::string st, lk;
			std::map<int, int> noteOf;	// note -> value
			for(int k = 0; k < per && at + static_cast<size_t>(k) < values.size(); ++k)
			{
				const int s = k * spacing, v = values[at + static_cast<size_t>(k)], n = 30 + k;
				noteOf[n] = v;
				st += std::string(st.empty() ? "" : ",") + "[" + std::to_string(s) + R"(,{"n":[)" + std::to_string(n) + R"(],"a":1,"f":1,"l":1}])";
				lk += std::string(lk.empty() ? "" : ",") + "[7,0," + std::to_string(s) + "," + std::to_string(v) + "]";
			}
			r.msg("{\"op\":\"steps\",\"g\":" + std::to_string(++g) + R"(,"p":64,"from":0,"to":64,"rows":[{"t":6,"steps":[)" + st + R"(],"slide":[],"locks":[)" + lk + "]}]}");
			r.run(5000);
			std::map<int, std::pair<uint64_t, uint64_t>> out;
			bool counting = false;
			r.m.onMidi = [&](const synthLib::SMidiEvent& _e)
			{
				const auto t = _e.a & 0xf0;
				if(t == 0x90 && _e.c > 0 && counting && !out.count(_e.b))
					out[_e.b] = {r.m.now(), 0};
				else if((t == 0x80 || (t == 0x90 && _e.c == 0)) && out.count(_e.b) && !out[_e.b].second)
					out[_e.b].second = r.m.now();
			};
			r.msg(R"({"op":"play"})");
			int last = -1, passes = 0;
			while(passes < 3)
			{
				r.run(2);
				const int s = r.tel.step.load();
				if(s == last || s < 0)
					continue;
				if(s == 0 && last != 0)
					counting = ++passes == 2;
				last = s;
			}
			r.msg(R"({"op":"stop"})");
			r.run(600);
			r.m.onMidi = nullptr;
			for(const auto& [n, v] : noteOf)
			{
				const auto it = out.find(n);
				const double ticks = it != out.end() && it->second.second > it->second.first ? (it->second.second - it->second.first) * 1000.0 / g_rate / tickMs : -1;
				char b[32];
				std::snprintf(b, sizeof(b), " %d:%.1f", v, ticks);
				line += b;
			}
			std::printf("  %d BPM, LEN:ticks%s\n", bpm, line.c_str());
			line.clear();
		}
	}
}

namespace
{
	// B-053: the kit the machine plays after a pattern pick, and after a roll edit of the pattern picked. Measured on the
	// OS 1.32B: a pick in banks A-D (LOAD PATTERN 0x57 or the panel) loads the kit the pattern links, a pick in banks E-H
	// loads none (the kit that played goes on). The editor asks before an A-D pick that loses the kit's unsaved edits,
	// not before an E-H pick; a roll edit of the E-H pattern (its dump; the firmware loads the kit a dump of the
	// pattern that plays links, B-027) keeps the kit that plays and its edits.
	void kitLink(const Bytes& _rom)
	{
		std::puts("kit link (B-053)");
		Rig r(_rom);
		const int& statusKit = r.machineKit;
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		r.run(1500);
		const auto linkOf = [&](const int _p) { const auto p = r.desk->pattern(static_cast<uint8_t>(_p)); return p ? static_cast<int>(p->kit) : -1; };
		const auto memKit = [&] { const auto k = workingKitInMemory(r); return k ? static_cast<int>(k->position) : -1; };
		const auto asks = [&](const size_t _from)
		{
			std::string a;
			for(size_t i = _from; i < r.page.size(); ++i)
				if(r.page[i].find("type")->asString() == "ask")
					a += (a.empty() ? "" : ", ") + r.page[i].find("ask")->asString();
			return a;
		};
		require(r.desk->currentPattern() == 0 && r.desk->currentKit() == 0 && memKit() == 0, "A01 plays K001");
		require(linkOf(1) == 1 && linkOf(64) != 0, "A02 links K002, E01 another kit than K001 (the emulator's own memory)");
		std::printf("  E01 links K%03d\n", linkOf(64) + 1);

		// K001 edited: T1's first AMP value
		const auto mem0 = workingKitInMemory(r);
		const int value = mem0->tracks[0].pages[1][0] == 40 ? 41 : 40;
		r.msg("{\"op\":\"param\",\"g\":9601,\"k\":0,\"t\":0,\"page\":1,\"i\":0,\"v\":" + std::to_string(value) + "}");
		r.run(1500);
		const auto edited = [&] { const auto k = workingKitInMemory(r); return k && k->position == 0 && k->tracks[0].pages[1][0] == value; };
		require(edited(), "the edit is in the kit that plays");

		// an E-H pick: the machine keeps K001, nothing to ask
		auto from = r.page.size();
		r.msgConfirmed(R"({"op":"select","p":64})");	// confirmed if asked: the test goes on as a person would
		r.run(1500);
		check(asks(from).empty(), "picking E01 asks nothing (the machine loads no kit for E-H): " + asks(from));
		check(r.machinePattern == 64 && statusKit == 0 && memKit() == 0 && r.desk->currentKit() == 0 && edited(),
			"E01 picked: the machine plays K001 with its edit, and the editor says so (status kit " + std::to_string(statusKit) + ", memory "
				+ std::to_string(memKit()) + ", desk " + std::to_string(r.desk->currentKit()) + ")");

		// a roll edit of E01: its dump; the machine still plays K001 with its edit
		r.msg(R"({"op":"steps","g":9602,"p":64,"from":0,"to":16,"rows":[{"t":0,"steps":[[4,{"n":[48],"a":1,"f":1,"l":1}]],"slide":[]}]})");
		r.run(6000);
		check(memKit() == 0 && r.desk->currentKit() == 0 && statusKit == 0, "after the roll edit of E01 the machine still plays K001 (memory "
			+ std::to_string(memKit()) + ", status " + std::to_string(statusKit) + ")");
		check(edited(), "and K001's unsaved edit is still there (B-027's restore)");
		const auto e01 = patternInMemory(r, 64);
		check(e01 && e01->notes[0][4] == 48 && e01->kit == 0, "E01 holds the note and now links K001, the kit that plays");
		check(linkOf(64) == 0, "the editor shows E01 linking K001");

		// an A-D pick that links another kit: asked (the edit is lost), then the machine plays K002
		from = r.page.size();
		r.msgConfirmed(R"({"op":"select","p":1})");
		check(asks(from) == "discardKit", "picking A02 (K002) with K001 edited asks first: " + asks(from));
		r.run(1500);
		check(statusKit == 1 && memKit() == 1 && r.desk->currentKit() == 1, "A02 picked: the machine and the editor play K002");
	}
}

namespace
{
	// recLock (MM parity, manual 1-49 / 1-57): while LIVE RECORDING, a kit value the editor sends (a CC on the track's
	// channel) becomes a parameter lock on the step that plays when it arrives, a step without a trig too (measured:
	// steps 1-6 of a pattern with trigs on 1, 5, 9, 13). The desk names that step (machine.desk.recLock) and the
	// machine's pattern then holds the lock there. MM_RECLOCK="step page index" moves it (default "2 2 1": FILTER's
	// second value on step 3).
	// The active global's 264 bytes as the machine sends them now (its own 0x50 to a 0x51), not the desk's read-back.
	std::optional<Bytes> globalRawInMachine(Rig& _r, const uint8_t _slot)
	{
		std::optional<Bytes> got;
		_r.tap = [&](const Bytes& _b)
		{
			if(!got && _b.size() > 9 && _b[6] == ed::g_mmGlobalDump && (_b[9] & 7) == _slot)
				if(const auto g = ed::decodeMmGlobal(_b))
					got = ed::mmGlobalRaw(*g);
		};
		_r.out.push_back(ed::mmGlobalRequest(_slot));
		for(int i = 0; i < 150 && !got; ++i)
			_r.run(20);
		_r.tap = nullptr;
		return got;
	}

	void recLock(const Bytes& _rom, const std::function<void(Rig&)>& _before = {}, const char* _name = "recLock (live recording)")
	{
		std::puts(_name);
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		if(_before)
			_before(r);
		const uint8_t slot = static_cast<uint8_t>(r.desk->currentPattern());
		auto p = *r.desk->pattern(slot);
		p.length = 16;
		for(auto* m : {&p.amp, &p.filter, &p.lfo, &p.noteOff, &p.midiTrig, &p.midiNoteOff, &p.pitch, &p.chord, &p.midiNote, &p.slide, &p.midiSlide})
			m->fill(0);
		for(auto& n : p.notes)
			n.fill(ed::MmPattern::g_noNote);
		for(auto& m : p.lockMasks)
			m.fill(0);
		for(auto& row : p.lockRows)
			row.fill(ed::MmPattern::g_noLock);
		p.lockRowCount = 0;
		p.chordNotes.fill(0xffff);
		p.chordNoteCount = 0;
		p.midiNotes.fill(0xffff);
		p.midiNoteCount = 0;
		for(const uint8_t st : {0, 4, 8, 12})
		{
			for(auto* m : {&p.pitch, &p.amp, &p.filter, &p.lfo})
				(*m)[0] |= ed::mmStepBit(st);
			p.notes[0][st] = 48;
		}
		r.msg(R"({"op":"set","kind":"pattern","doc":)" + ed::json::write(ed::mmPatternToJson(p)) + "}");
		r.run(3000);
		int atStep = 2, page = 2, index = 1;
		if(const char* e = std::getenv("MM_RECLOCK"))
		{
			std::istringstream in(e);
			in >> atStep >> page >> index;
		}
		r.msg(R"({"op":"tempo","bpm":60})");
		for(int i = 0; i < 200 && r.desk->recvState() != "idle"; ++i)	// the panel is free once SYSEX RECV is left
			r.run(100);
		r.msg(R"({"op":"play"})");
		r.run(1000);
		r.msg(R"({"op":"record","mode":"live"})");
		r.run(300);
		std::printf("  recording %d\n", r.tel.recording.load());
		int guard = 0;
		while(r.tel.step.load() != 15 && guard++ < 2000)
			r.run(5);
		while(r.tel.step.load() != atStep && guard++ < 4000)
			r.run(2);
		const auto k = *r.desk->workingKit();
		const int was = k.tracks[0].pages[static_cast<size_t>(page)][static_cast<size_t>(index)], v = was > 60 ? was - 30 : was + 30;
		std::printf("  at step %d (index %d): T1 page %d value %d: %d -> %d\n", r.tel.step.load() + 1, r.tel.step.load(), page, index, was, v);
		const int sentAt = r.tel.step.load();
		r.msg("{\"op\":\"param\",\"g\":9701,\"k\":" + std::to_string(r.desk->currentKit()) + ",\"t\":0,\"page\":" + std::to_string(page) + ",\"i\":" + std::to_string(index)
			+ ",\"v\":" + std::to_string(v) + "}");
		r.run(50);
		const auto named = [&]() -> std::optional<std::pair<int, int>>
		{
			const Value* doc = nullptr;
			for(auto it = r.page.rbegin(); it != r.page.rend() && !doc; ++it)
				if(it->find("type")->asString() == "machine")
					doc = it->find("doc");
			const auto* d = doc ? doc->find("desk") : nullptr;
			const auto* l = d ? d->find("recLock") : nullptr;
			if(!l || !l->isObject())
				return std::nullopt;
			return std::make_pair(static_cast<int>(l->find("param")->asNumber()), static_cast<int>(l->find("step")->asNumber()));
		};
		const auto said = named();
		check(said && said->first == page * 8 + index && said->second == sentAt, "the desk names the step that plays: step " + std::to_string(sentAt + 1)
			+ (said ? " (said " + std::to_string(said->second + 1) + ")" : " (nothing said)"));
		r.run(3500);
		check(!named(), "and stops naming it after about 3 s");
		r.msg(R"({"op":"record","mode":"off"})");
		r.run(800);
		r.msg(R"({"op":"stop"})");
		r.run(1000);
		const auto q = patternInMemory(r, slot);
		if(!q)
		{
			std::puts("  no pattern read");
			return;
		}
		std::printf("  T1 masks pitch %s amp %s filter %s lfo %s\n", stepList(q->pitch[0], 16).c_str(), stepList(q->amp[0], 16).c_str(), stepList(q->filter[0], 16).c_str(),
			stepList(q->lfo[0], 16).c_str());
		std::printf("  lock rows %d:", q->lockRowCount);
		for(int i = 0; i < q->lockRowCount; ++i)
		{
			std::printf(" [row %d mask t%d:", i, 0);
			for(size_t st = 0; st < 16; ++st)
				if(q->lockRows[static_cast<size_t>(i)][st] != ed::MmPattern::g_noLock)
					std::printf(" s%zu=%d", st + 1, q->lockRows[static_cast<size_t>(i)][st]);
			std::printf("]");
		}
		std::puts("");
		for(uint8_t pg = 0; pg < 7; ++pg)
			for(uint8_t i = 0; i < 8; ++i)
			{
				const auto row = ed::mmLockRow(*q, {0, pg, i});
				if(row >= 0)
					std::printf("  T1 page %d value %d locked (row %d)\n", pg, i, row);
			}
		const auto row = ed::mmLockRow(*q, {0, static_cast<uint8_t>(page), static_cast<uint8_t>(index)});
		int landed = -1;
		for(size_t st = 0; row >= 0 && st < 16 && landed < 0; ++st)
			if(q->lockRows[static_cast<size_t>(row)][st] == v)
				landed = static_cast<int>(st);
		check(said && landed == said->second, "the machine locked the step the desk named (step " + std::to_string(landed + 1) + ")");
	}

	// B-196: the full firmware E2E's mm-seq-record-locks records no lock after mm-wire-cc, and of mm-wire-cc only its GLOBAL
	// step is needed for that (CI probes 41298514603, 41299313408): the base channel +1, OFF, then back (the page's GLOBAL
	// popup, op globalMidi, each through SYSEX RECV and made active with 0x56). Here the same round trip through the
	// desk, then recLock's live recording of a CC on T1 (the CCs go on the wire as the plug-in's wire engine encodes them,
	// no parameter layer). The machine's own active global (its 0x50) is printed before and after, with the bytes that
	// differ. MM_RECGLOBAL="1,off,0" (the default): the base channels in order, 0-based, off for OFF.
	void recLockAfterGlobal(const Bytes& _rom)
	{
		const std::string spec = std::getenv("MM_RECGLOBAL") ? std::getenv("MM_RECGLOBAL") : "1,off,0";
		recLock(_rom, [&](Rig& _r)
		{
			const auto cur = static_cast<uint8_t>(_r.desk->currentGlobal() & 7);
			const auto raw0 = globalRawInMachine(_r, cur);
			check(raw0.has_value(), "recglobal: the machine sends its active global before");
			int gesture = 9600;
			std::istringstream in(spec);
			for(std::string b; std::getline(in, b, ',');)
			{
				const bool off = b == "off";
				_r.msg("{\"op\":\"globalMidi\",\"g\":" + std::to_string(++gesture) + ",\"base\":" + (off ? std::string("null") : b) + "}");
				const auto t0 = _r.ms();
				_r.run(500);
				// written, read back, SYSEX RECV left and the slot made active again (0x56), as the page waits
				while(_r.desk->recvState() != "idle" && _r.ms() - t0 < 30000)
					_r.run(100);
				_r.run(3000);
				const auto& gs = _r.desk->documents().globals;
				const auto gi = gs.find(cur);
				std::printf("  base %s: desk's global %d base %d, recv %s, %.0f ms\n", b.c_str(), cur + 1, gi != gs.end() ? gi->second.baseChannel : -1,
					_r.desk->recvState().c_str(), _r.ms() - t0);
			}
			const auto raw1 = globalRawInMachine(_r, cur);
			check(raw1.has_value(), "recglobal: the machine sends its active global after");
			if(raw0 && raw1)
			{
				std::string diff;
				for(size_t i = 0; i < std::min(raw0->size(), raw1->size()); ++i)
					if((*raw0)[i] != (*raw1)[i])
					{
						char t[32];
						std::snprintf(t, sizeof(t), " %03zx:%02x>%02x", i, (*raw0)[i], (*raw1)[i]);
						diff += t;
					}
				std::printf("  the machine's global before and after: %s\n", diff.empty() ? "the same bytes" : diff.c_str());
				std::string head;
				for(size_t i = 0; i < std::min<size_t>(raw1->size(), 64); ++i)
				{
					char t[4];
					std::snprintf(t, sizeof(t), "%02x", (*raw1)[i]);
					head += t;
				}
				std::printf("  after, bytes 0-63: %s\n", head.c_str());
				check(*raw0 == *raw1, "recglobal: the round trip leaves the machine's global as it was");
			}
		}, "recLock after the base channel round trip (B-196)");
	}

	// DEV-CYCLE (doc/release/DEV-CYCLE.md): the intent cases (doc/modern-ux/intent-cases.json) on the firmware, table
	// driven. The machine first holds the cases' base documents (the page's "set", each read back); then each case's
	// commands go through the desk as the page sends them, and the documents the machine gives back must be the case's
	// after (what the core's apply makes of the same commands: mmDeskTest). Between two cases only what the last one
	// changed is put back. MMDESK_INTENT_ONLY=<text>: only the cases whose name has it.
	void intentCasesOnFirmware(const Bytes& _rom)
	{
		namespace ic = mmDesk::intentCases;
		std::puts("intentcases: the intent cases (doc/modern-ux/intent-cases.json) on the firmware");
		std::string problem;
		const auto cases = ic::load(MMDESK_INTENT_CASES, problem);
		check(cases.has_value(), problem.empty() ? "the intent cases load" : problem);
		if(!cases)
			return;
		std::vector<std::string> errors;
		const auto base = ic::documents(cases->base, errors);
		check(base.has_value(), errors.empty() ? "the base documents read" : "the base documents read: " + errors.front());
		if(!base)
			return;
		auto baseText = ic::written(*base);
		auto machine = *cases;	// the base as the machine holds it, once it took it (below)
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		const auto tLoad = r.ms();
		while(r.loaded() < r.documents() && r.ms() - tLoad < 60000)
			r.run(100);
		check(r.loaded() == r.documents(), "every document loads (" + std::to_string(r.loaded()) + ")");
		// done when nothing waits for the machine: no edit pending, the SYSEX RECV session idle or parked
		const auto settle = [&](const double _maxMs)
		{
			const auto t0 = r.ms();
			r.run(200);
			const auto busy = [&] { const auto s = r.desk->recvState(); return r.desk->coreState().anyPending() || (s != "idle" && s != "parked" && s != "failed"); };
			while(busy() && r.ms() - t0 < _maxMs)
				r.run(100);
			r.run(200);
			return !busy();
		};
		// the base documents onto the machine (only those not as the base already): the stored kit before the working kit
		const auto restore = [&]
		{
			const auto now = ic::written(r.desk->documents());
			std::vector<std::string> names;
			for(const auto& [name, doc] : machine.base)
				if(name != "workingKit")
					names.push_back(name);
			names.push_back("workingKit");
			size_t sent = 0;
			for(const auto& name : names)
			{
				if(!machine.base.count(name))
					continue;
				const auto& doc = machine.base.at(name);
				const auto kind = ic::kindOf(name, doc);
				const auto key = kind == "workingKit" ? kind : kind + " " + std::to_string(static_cast<int>(doc.find("slot")->asNumber()));
				if(now.count(key) && baseText.count(key) && now.at(key) == baseText.at(key))
					continue;
				Value m = Value::object();
				m.set("op", "set");
				m.set("kind", kind);
				m.set("doc", doc);
				r.msgConfirmed(ed::json::write(m));
				++sent;
			}
			return sent;
		};
		// what plays: the cases' kit and global, the pattern A01 (it links the kit)
		r.msg(R"({"op":"globalSlot","slot":)" + std::to_string(cases->context.currentGlobal) + "}");
		settle(10000);
		r.msgConfirmed(R"({"op":"select","p":0})");
		settle(10000);
		restore();
		settle(60000);
		r.msgConfirmed(R"({"op":"loadKit","k":)" + std::to_string(cases->context.currentKit) + "}");
		settle(10000);
		restore();
		check(settle(60000), "the base documents are on the machine");
		// the base global's MIDI channels are the machine's now: the desk sends no channel message for a while after they
		// change (B-051, ChannelReach), and the first live cases would go as kit dumps
		r.run(7000);
		// what the machine kept of the base: the cases are compared against it (a field it keeps otherwise is a finding,
		// said here, not a failure of every case)
		{
			const auto diff = ic::differences(ic::written(r.desk->documents()), baseText);
			std::printf("  %s%s\n", diff.empty() ? "the machine holds the base documents as sent" : "NOTE the machine keeps the base otherwise:", diff.c_str());
			machine.base = ic::named(r.desk->documents(), cases->base);
			std::vector<std::string> e;
			if(const auto d = ic::documents(machine.base, e))
				baseText = ic::written(*d);
		}
		const char* only = std::getenv("MMDESK_INTENT_ONLY");
		size_t ran = 0, same = 0;
		const auto t0 = r.ms();
		for(const auto& c : cases->cases)
		{
			const auto name = c.find("name")->asString();
			if(only && *only && name.find(only) == std::string::npos)
				continue;
			// a refusal is the core's alone (its tests prove it, with a fresh clipboard each; the desk's clipboard here
			// carries over from the cases before)
			if(c.find("refused"))
				continue;
			if(restore())
				settle(30000);
			auto before = machine;
			before.base = ic::named(r.desk->documents(), cases->base);
			const auto from = r.page.size();
			// as the page sends them: a question the desk asks (overwriteSlot) is answered with its confirm
			for(const auto& cmd : ic::commandsOf(c))
			{
				r.msgConfirmed(ed::json::write(cmd));
				r.run(50);
			}
			const bool settled = settle(30000);
			++ran;
			std::vector<std::string> refusedWith;
			for(size_t i = from; i < r.page.size(); ++i)
				if(r.page[i].find("type")->asString() == "result" && r.page[i].find("ok") && !r.page[i].find("ok")->asBool())
					for(const auto& e : r.page[i].find("errors")->asArray())
						refusedWith.push_back(e.asString());
			if(const auto* want = c.find("refused"))
			{
				bool named = false;
				for(const auto& e : refusedWith)
					named = named || e.find(want->asString()) != std::string::npos;
				check(named, "refused: " + name + (refusedWith.empty() ? " (taken)" : " (" + refusedWith.front() + ")"));
				same += named;
				continue;
			}
			if(!refusedWith.empty())
			{
				check(false, name + ": refused, " + refusedWith.front());
				continue;
			}
			// against what the machine held just before this case (a field an earlier case left otherwise, and the restore
			// could not put back, is that case's finding, not this one's)
			auto want = ic::expected(before, c, problem);
			if(!want)
			{
				check(false, name + ": " + problem);
				continue;
			}
			ic::onMachine(*want, c);
			const auto diff = ic::differences(ic::written(r.desk->documents()), ic::written(*want));
			check(diff.empty() && settled, name + (settled ? "" : " (still waiting for the machine)") + diff);
			same += diff.empty() && settled;
		}
		std::printf("  %zu of %zu cases as the core says, %.0f s of machine time\n", same, ran, (r.ms() - t0) / 1000.0);
		check(ran > 0, "a case ran");
	}

}

namespace
{
	// B-060 rig: the pattern that plays emptied (16 steps, 120 BPM), T1 a held sine (GND-SIN, DEC 127) with a C-4 on
	// every 4th step, M1 a C-4 on the same steps (its notes on the MIDI out). Returns the slot.
	int transposeRig(Rig& r, int& g, const int _st = 0)
	{
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		r.run(1500);
		const int slot = r.desk->currentPattern();
		r.msg("{\"op\":\"clearPattern\",\"g\":" + std::to_string(++g) + ",\"p\":" + std::to_string(slot) + "}");
		r.run(3000);
		r.msg("{\"op\":\"length\",\"g\":" + std::to_string(++g) + ",\"p\":" + std::to_string(slot) + ",\"v\":16}");
		r.run(3000);
		r.msg(R"({"op":"tempo","bpm":120})");
		r.run(100);
		r.msg("{\"op\":\"machine\",\"g\":" + std::to_string(++g) + ",\"k\":" + std::to_string(r.desk->currentKit()) + ",\"t\":" + std::to_string(_st) + ",\"model\":1,\"keepFx\":false}");
		r.run(1500);
		auto k = *r.desk->workingKit();
		k.tracks[static_cast<size_t>(_st)].pages[0][7] = 64;
		k.tracks[static_cast<size_t>(_st)].pages[1] = {0, 0, 127, 0, 0, 110, 64, 0};
		k.tracks[static_cast<size_t>(_st)].pages[2] = {0, 127, 0, 0, 0, 0, 64, 64};
		k.tracks[static_cast<size_t>(_st)].pages[3] = {64, 64, 0, 0, 64, 0, 0, 0};
		for(size_t pg = 4; pg < 7; ++pg)
			k.tracks[static_cast<size_t>(_st)].pages[pg][7] = 0;
		for(int pg = 0; pg < 7; ++pg)
			for(int i = 0; i < 8; ++i)
			{
				r.msg("{\"op\":\"param\",\"g\":" + std::to_string(++g) + ",\"k\":" + std::to_string(r.desk->currentKit()) + ",\"t\":" + std::to_string(_st) + ",\"page\":" + std::to_string(pg)
					+ ",\"i\":" + std::to_string(i) + ",\"v\":" + std::to_string(k.tracks[static_cast<size_t>(_st)].pages[static_cast<size_t>(pg)][static_cast<size_t>(i)]) + "}");
				r.run(30);
			}
		r.run(1500);
		std::string steps, steps2;
		for(const int s : {0, 4, 8, 12})
		{
			steps += std::string(steps.empty() ? "" : ",") + "[" + std::to_string(s) + R"(,{"n":[60],"a":1,"f":1,"l":1}])";
			steps2 += std::string(steps2.empty() ? "" : ",") + "[" + std::to_string(s + 2) + R"(,{"n":[64],"a":1,"f":1,"l":1}])";
		}
		r.msg("{\"op\":\"steps\",\"g\":" + std::to_string(++g) + ",\"p\":" + std::to_string(slot) + ",\"from\":0,\"to\":16,\"rows\":[{\"t\":" + std::to_string(_st) + R"(,"steps":[)" + steps
			+ R"(],"slide":[]},{"t":6,"steps":[)" + steps + R"(],"slide":[]},{"t":7,"steps":[)" + steps2 + R"(],"slide":[]}]})");
		r.run(6000);
		return slot;
	}

	// The pitch T1 plays now (the last 60 ms of the output) and the last note M1 sent on the MIDI out.
	struct Heard { double hz = 0; int m1 = -1; };

	// B-060: a transpose edited while the pattern plays is heard at once, as on the machine's panel. The OS 1.32B takes a
	// dump's transposes at the next PLAY only (transposeProbe); the desk then turns the TRANSPOSE knob one step and
	// back (mmDesk::applyTransposeKeys). T1 a held sine (its pitch from the output), M1 and M2 notes on the MIDI out.
	void transposeLive(const Bytes& _rom)
	{
		std::puts("transpose while playing (B-060)");
		Rig r(_rom);
		int g = 9700;
		const int slot = transposeRig(r, g, 0);
		std::map<int, int> notes;	// MIDI channel -> the last note on
		r.m.onMidi = [&](const synthLib::SMidiEvent& _e)
		{
			if((_e.a & 0xf0) == 0x90 && _e.c > 0)
				notes[_e.a & 0x0f] = _e.b;
		};
		const auto hz = [&]
		{
			const auto& l = r.m.left();
			const size_t n = g_rate / 10;
			return l.size() > n ? frequency(l, l.size() - n, n) : 0.0;
		};
		const auto focus = [&]
		{
			int f = -1;
			r.tap = [&](const Bytes& _b) { if(const auto x = ed::parseMmStatusResponse(_b); x && x->param == ed::MmStatus::AudioTrack) f = x->value; };
			r.out.push_back(ed::mmStatusRequest(ed::MmStatus::AudioTrack));
			for(int i = 0; i < 50 && f < 0; ++i)
				r.run(20);
			r.tap = nullptr;
			return f;
		};
		const auto trn = [&](const std::string& _args) { r.msg("{\"op\":\"transpose\",\"g\":" + std::to_string(++g) + ",\"p\":" + std::to_string(slot) + "," + _args + "}"); };
		// what plays 2.5 s after an edit (a trig every 500 ms; the dump, the knob and a pass of 16 steps fit in it)
		const auto after = [&] { r.run(2500); };
		const auto semis = [](const double _hz, const double _ref) { return _ref > 0 && _hz > 0 ? 12.0 * std::log2(_hz / _ref) : -99.0; };
		// the channels M1 and M2 send on (the MIDI page's), from the notes before any transpose
		r.msg(R"({"op":"play"})");
		r.run(2500);
		const double base = hz();
		int m1 = -1, m2 = -1;
		for(const auto& [ch, n] : notes)
		{
			if(n == 60)
				m1 = ch;
			else if(n == 64)
				m2 = ch;
		}
		check(base > 200 && base < 320 && m1 >= 0 && m2 >= 0, "playing: T1 " + std::to_string(static_cast<int>(base)) + " Hz, M1 on channel " + std::to_string(m1 + 1)
			+ ", M2 on " + std::to_string(m2 + 1));
		if(m1 < 0 || m2 < 0)
			return;
		const auto heard = [&](const double _semis, const int _m1, const int _m2, const std::string& _what)
		{
			const double s = semis(hz(), base);
			check(std::fabs(s - _semis) < 0.6 && notes[m1] == _m1 && notes[m2] == _m2, _what + ": heard without a stop (T1 " + (s > -98 ? std::to_string(std::lround(s)) : std::string("?"))
				+ " semitones, M1 " + std::to_string(notes[m1]) + ", M2 " + std::to_string(notes[m2]) + "; want " + std::to_string(static_cast<int>(_semis)) + ", "
				+ std::to_string(_m1) + ", " + std::to_string(_m2) + ")");
		};
		const auto stillPlaying = [&]
		{
			const int a = r.tel.step.load();
			r.run(300);
			check(r.tel.step.load() != a, "  and the pattern plays on");
		};

		trn("\"t\":0,\"v\":7");
		after();
		heard(7, 60, 64, "T1 transpose +7");
		trn("\"t\":6,\"v\":-5");
		after();
		heard(7, 55, 64, "M1 transpose -5");
		trn("\"v\":3");
		after();
		heard(10, 58, 67, "PAT +3 (every track)");
		stillPlaying();
		// the track in focus stays: T3 in focus, T1 edited
		r.userKeys({mmDesk::Key::Track3});
		r.run(300);
		check(focus() == 2, "T3 in focus");
		trn("\"t\":0,\"v\":-2");
		after();
		heard(1, 58, 67, "T1 transpose -2 with T3 in focus");
		check(focus() == 2, "  and T3 is still in focus");
		r.userKeys({mmDesk::Key::Track1});
		r.run(300);
		// the panel on the MIDI sequencer (FUNCTION + TRIG SELECT; SET STATUS 0x21): TRACK n then picks MIDI track n
		r.out.push_back(ed::mmSetStatus(ed::MmStatus::MidiSeq, 1));
		r.run(300);
		trn("\"t\":0,\"v\":-3");
		trn("\"t\":6,\"v\":-6");
		after();
		heard(0, 57, 67, "T1 -3 and M1 -6 with the MIDI sequencer on the panel");
		trn("\"t\":0,\"v\":-2");
		trn("\"t\":6,\"v\":-5");
		after();
		r.out.push_back(ed::mmSetStatus(ed::MmStatus::MidiSeq, 0));
		r.run(300);
		// a scale: MAJ in D (C-4 one semitone up is not in D major: what plays is the firmware's rounding, so it is
		// compared with what a start plays, the same transposes stored)
		trn("\"t\":0,\"scale\":2,\"key\":2");
		after();
		const double scaled = semis(hz(), base);
		// the ends of the range: the knob goes one step and back from the inside, so nothing is clamped
		trn("\"t\":7,\"v\":63");
		after();
		trn("\"t\":1,\"v\":-64");
		after();
		stillPlaying();
		r.msg(R"({"op":"stop"})");
		r.run(600);
		const auto pressed = r.keysPressed.size();
		trn("\"t\":0,\"v\":5");
		r.run(2500);
		check(std::count(r.keysPressed.begin() + static_cast<std::ptrdiff_t>(pressed), r.keysPressed.end(), mmDesk::Key::Transpose) == 0,
			"stopped: no TRANSPOSE keys (PLAY takes the stored transposes)");
		trn("\"t\":0,\"v\":-2");
		r.run(2500);
		r.msg(R"({"op":"play"})");
		r.run(2500);
		check(std::fabs(semis(hz(), base) - scaled) < 0.6, "the scale (MAJ, key D) as a start plays it: " + std::to_string(std::lround(scaled)) + " semitones while playing, "
			+ std::to_string(std::lround(semis(hz(), base))) + " after a start");
		r.msg(R"({"op":"stop"})");
		r.run(500);
		const auto mem = patternInMemory(r, slot);
		check(mem && mem->transpose.track[0] == -2 && mem->transpose.scale[0] == 2 && mem->transpose.key[0] == 2 && mem->midiTranspose.track[0] == -5
			&& mem->midiTranspose.track[1] == 63 && mem->transpose.track[1] == -64 && mem->patternTranspose == 3,
			"stored as edited, the knob's step and back left nothing (T1 " + (mem ? std::to_string(mem->transpose.track[0]) + " MAJ " + std::to_string(mem->transpose.key[0])
				+ ", M1 " + std::to_string(mem->midiTranspose.track[0]) + ", M2 " + std::to_string(mem->midiTranspose.track[1]) + ", T2 " + std::to_string(mem->transpose.track[1])
				+ ", PAT " + std::to_string(mem->patternTranspose) : std::string("not read")) + ")");
		r.m.onMidi = nullptr;
	}

	// B-189: where OJMP lives in the arpeggiator's play byte. The editor writes OJMP n to bits 4-7 (play | ojmp << 4);
	// the knob of FUNCTION + BANK A's arpeggiator window was measured setting bits 3-6 (mm-manual-mapping.md note 6).
	// 1. The window's knobs one after the other, two steps up, until one changes the play byte above PLAY's bits.
	// 2. That knob from 0, pulse by pulse: the byte after each (the step it adds says which bit is its lowest), up to its end.
	// 3. The editor's OJMP n (the desk's arp command, the machine's own dump of the pattern): the value the firmware's
	//    layout reads from that byte must be n. Then one knob pulse from the editor's value: the step must be one OJMP.
	// Prints one line per value; fails where the editor and the firmware disagree.
	void ojmpLayout(const Bytes& _rom)
	{
		std::puts("OJMP bit layout (B-189)");
		Rig r(_rom);
		int g = 9700;
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		r.run(1500);
		const int slot = r.desk->currentPattern();
		const auto at = [&] { return std::max(r.m.now(), r.panel.empty() ? 0 : r.panel.back().first) + 64; };
		const auto chord = [&](const md::PanelControl _held, const md::PanelControl _key)
		{
			md::PanelRowState rows;
			const auto h = *md::panelPacket(g_mm, _held), k = *md::panelPacket(g_mm, _key);
			uint64_t t = at();
			for(const auto x : {rows.press(h), rows.press(k), rows.release(k), rows.release(h)})
			{
				r.panel.emplace_back(t, x);
				t += g_rate / 100;
			}
			r.run(300);
		};
		const auto key = [&](const md::PanelControl _key)
		{
			const auto k = *md::panelPacket(g_mm, _key);
			const uint64_t t = at();
			r.panel.emplace_back(t, k);
			r.panel.emplace_back(t + g_rate / 100, md::PanelPacket{k.row, 0});
			r.run(300);
		};
		// one knob step is mmDesk::g_knobPulses encoder pulses, 10 ms apart (as the desk and the transpose probes turn it);
		// a single pulse is a quarter of a step and changes nothing (CI run 41300417248: two pulses, no knob moved)
		const auto knob = [&](const int _knob, const int _steps)
		{
			const auto cmd = *md::panelEncoderCommand(g_mm, static_cast<md::PanelEncoder>(_knob));
			uint64_t t = at();
			for(int i = 0; i < mmDesk::g_knobPulses * std::abs(_steps); ++i)
			{
				r.panel.emplace_back(t, md::PanelPacket{cmd, static_cast<uint8_t>(_steps > 0 ? 0x01 : 0xff)});
				t += g_rate / 100;
			}
			r.run(150 + 45 * std::abs(_steps));
		};
		const auto lcdPixels = [&]
		{
			const auto p = r.m.hardware().getFrontPanelSnapshot();
			std::string px;
			for(uint32_t y = 0; y < 64; ++y)
				for(uint32_t x = 0; x < 128; ++x)
					px += p.getLcdPixel(x, y) ? '#' : '.';
			return px;
		};
		const auto printLcd = [&](const char* _title)
		{
			const auto px = lcdPixels();
			std::printf("  ---- LCD %s\n", _title);
			for(size_t y = 0; y < 64; y += 2)
			{
				std::string line;
				for(size_t x = 0; x < 128; ++x)
				{
					const bool a = px[y * 128 + x] == '#', b = px[(y + 1) * 128 + x] == '#';
					line += a && b ? "\xe2\x96\x88" : a ? "\xe2\x96\x80" : b ? "\xe2\x96\x84" : " ";
				}
				while(!line.empty() && line.back() == ' ')
					line.pop_back();
				std::printf("  |%s\n", line.c_str());
			}
		};
		// FUNCTION + BANK A opens the arpeggiator window of the track in focus (T1); the LCD must change and be shown
		const auto openWindow = [&](const char* _title)
		{
			key(md::PanelControl::Track1);
			const auto before = lcdPixels();
			chord(md::PanelControl::Function, md::PanelControl::BankA);
			r.run(300);
			printLcd(_title);
			return lcdPixels() != before;
		};
		const auto stored = [&]() -> std::optional<ed::MmPattern> { return patternInMemory(r, slot); };
		const auto byteOf = [&]() -> int { const auto p = stored(); return p ? p->arp.playOjmp[0] : -1; };
		const auto editorOjmp = [&](const int _n)
		{
			r.msg("{\"op\":\"arp\",\"g\":" + std::to_string(++g) + ",\"p\":" + std::to_string(slot) + ",\"t\":0,\"field\":\"ojmp\",\"v\":" + std::to_string(_n) + "}");
			r.run(2500);
		};

		// 1. which knob is OJMP
		editorOjmp(0);
		const bool shown = openWindow("after FUNCTION + BANK A on T1 (the arpeggiator window)");
		check(shown, "FUNCTION + BANK A changes the LCD (the arpeggiator window opens)");
		if(!shown)
			return;
		int ojmpKnob = -1;
		for(int k = 0; k < 8 && ojmpKnob < 0; ++k)
		{
			const auto before = stored();
			knob(k, 2);
			const auto after = stored();
			if(!before || !after)
				continue;
			const auto& b = before->arp;
			const auto& a = after->arp;
			std::printf("  OJMP knob %d, two steps up: play byte 0x%02x -> 0x%02x, mode %d -> %d, range %d -> %d, speed %d -> %d, length %d -> %d\n", k,
				b.playOjmp[0], a.playOjmp[0], b.mode[0], a.mode[0], b.range[0], a.range[0], b.speed[0], a.speed[0], b.length[0], a.length[0]);
			if((b.playOjmp[0] ^ a.playOjmp[0]) & 0xf8)
				ojmpKnob = k;
		}
		check(ojmpKnob >= 0, "one of the arpeggiator window's knobs changes the play byte above PLAY's bits (OJMP)");
		if(ojmpKnob < 0)
		{
			key(md::PanelControl::Exit);
			return;
		}

		// 2. the knob from its start to its end
		knob(ojmpKnob, -40);
		std::vector<int> bytes;
		bytes.push_back(byteOf());
		for(int p = 1; p <= 17; ++p)
		{
			knob(ojmpKnob, 1);
			bytes.push_back(byteOf());
		}
		int shift = 0;
		for(int p = 0; p < static_cast<int>(bytes.size()); ++p)
			std::printf("  FIRMWARE knob %2d steps: play byte 0x%02x  (bits 3-6: %2d, bits 4-7: %2d)\n", p, bytes[static_cast<size_t>(p)],
				(bytes[static_cast<size_t>(p)] >> 3) & 15, (bytes[static_cast<size_t>(p)] >> 4) & 15);
		if(bytes[0] >= 0 && bytes[1] > bytes[0])
			shift = (bytes[1] - bytes[0]) == 8 ? 3 : (bytes[1] - bytes[0]) == 16 ? 4 : 0;
		std::printf("  FIRMWARE OJMP: first step adds 0x%02x (lowest bit %d), end of the knob 0x%02x\n", bytes[1] - bytes[0], shift, bytes.back());
		check(shift != 0, "the OJMP knob's first step adds one bit of the play byte");
		key(md::PanelControl::Exit);
		if(!shift)
			return;

		// 3. the editor's OJMP n against what the firmware reads from that byte
		for(int n = 0; n <= 15; ++n)
		{
			editorOjmp(n);
			const int b = byteOf();
			const int fw = b < 0 ? -1 : (b >> shift) & 15;
			std::printf("  EDITOR OJMP %2d -> play byte 0x%02x -> the firmware reads %2d%s\n", n, b, fw, fw == n ? "" : "  <- DISAGREES");
			check(fw == n, "the editor's OJMP " + std::to_string(n) + " is OJMP " + std::to_string(fw) + " to the firmware (byte " + std::to_string(b) + ")");
		}
		for(const int n : {1, 3})
		{
			editorOjmp(n);
			const int before = byteOf();
			if(!openWindow("arpeggiator window again"))
				check(false, "the arpeggiator window opens again");
			knob(ojmpKnob, 1);
			key(md::PanelControl::Exit);
			const int after = byteOf();
			std::printf("  EDITOR OJMP %d, then one knob pulse: 0x%02x -> 0x%02x (adds 0x%02x; the knob's step is 0x%02x)\n", n, before, after, after - before, bytes[1] - bytes[0]);
			check(after - before == bytes[1] - bytes[0], "one knob pulse from the editor's OJMP " + std::to_string(n) + " adds one OJMP step");
		}
	}

	// B-060 probe (prints, checks nothing): what makes the machine play a transpose a dump stored while the pattern plays.
	// T<MM_TRN_T + 1> a held sine (default T2; its pitch from the output), M1 and M2 notes on the MIDI out, after each
	// step the track in focus (status 0x22). E1-E6: the TRANSPOSE knob one step and back on the track in focus, with a
	// TRACK key, for PAT, for another track's MIDI transpose, at +40 / -30, with a scale. Measured 2026-10-11: a dump
	// alone, SET STATUS pattern, LOAD PATTERN of the slot, the TRANSPOSE or ARP screen opened alone and a TRACK key apply
	// nothing until the next PLAY; the knob applies Tn and Mn (with PAT, scale, key) of the track number in focus.
	void transposeProbe(const Bytes& _rom)
	{
		std::puts("transpose probe (B-060)");
		Rig r(_rom);
		int g = 9600;
		const int st = std::getenv("MM_TRN_T") ? std::atoi(std::getenv("MM_TRN_T")) : 1;
		const int slot = transposeRig(r, g, st);
		std::map<int, int> notes;	// MIDI channel -> the last note on
		r.m.onMidi = [&](const synthLib::SMidiEvent& _e)
		{
			if((_e.a & 0xf0) == 0x90 && _e.c > 0)
				notes[_e.a & 0x0f] = _e.b;
		};
		const auto hz = [&]
		{
			const auto& l = r.m.left();
			const size_t n = g_rate / 10;
			return l.size() > n ? frequency(l, l.size() - n, n) : 0.0;
		};
		const auto heard = [&]
		{
			std::string m;
			for(const auto& [ch, n] : notes)
				m += " ch" + std::to_string(ch + 1) + ":" + std::to_string(n);
			char b[64];
			std::snprintf(b, sizeof(b), "T%d %6.1f Hz ", st + 1, hz());
			return std::string(b) + m;
		};
		const auto focus = [&]
		{
			int f = -1;
			r.tap = [&](const Bytes& _b) { if(const auto x = ed::parseMmStatusResponse(_b); x && x->param == ed::MmStatus::AudioTrack) f = x->value; };
			r.out.push_back(ed::mmStatusRequest(ed::MmStatus::AudioTrack));
			for(int i = 0; i < 50 && f < 0; ++i)
				r.run(20);
			r.tap = nullptr;
			return f;
		};
		const auto settle = [&](const char* _what)
		{
			r.run(2200);	// one pass and a bit: every step's note again
			std::printf("    %-60s %s  (focus T%d, recv %s)\n", _what, heard().c_str(), focus() + 1, r.desk->recvState().c_str());
		};
		const auto at = [&] { return std::max(r.m.now(), r.panel.empty() ? 0 : r.panel.back().first) + 64; };
		const auto chord = [&](const md::PanelControl _held, const md::PanelControl _key)
		{
			md::PanelRowState rows;
			const auto h = *md::panelPacket(g_mm, _held), k = *md::panelPacket(g_mm, _key);
			uint64_t t = at();
			for(const auto x : {rows.press(h), rows.press(k), rows.release(k), rows.release(h)})
			{
				r.panel.emplace_back(t, x);
				t += g_rate / 100;
			}
		};
		const auto key = [&](const md::PanelControl _key)
		{
			const auto k = *md::panelPacket(g_mm, _key);
			const uint64_t t = at();
			r.panel.emplace_back(t, k);
			r.panel.emplace_back(t + g_rate / 100, md::PanelPacket{k.row, 0});
		};
		const auto knob = [&](const int _knob, const int _steps)
		{
			const auto cmd = *md::panelEncoderCommand(g_mm, static_cast<md::PanelEncoder>(_knob));
			uint64_t t = at();
			for(int i = 0; i < 4 * std::abs(_steps); ++i)
			{
				r.panel.emplace_back(t, md::PanelPacket{cmd, static_cast<uint8_t>(_steps > 0 ? 0x01 : 0xff)});
				t += g_rate / 100;
			}
		};
		// the TRANSPOSE screen, TRACK n for each track named (none: the one in focus), knob A one step and back, EXIT
		const auto nudge = [&](const std::vector<int>& _tracks)
		{
			chord(md::PanelControl::Function, md::PanelControl::BankB);
			if(_tracks.empty())
			{
				knob(0, 1);
				knob(0, -1);
			}
			for(const int t : _tracks)
			{
				key(static_cast<md::PanelControl>(static_cast<int>(md::PanelControl::Track1) + t));
				knob(0, 1);
				knob(0, -1);
			}
			key(md::PanelControl::Exit);
			r.run(300);
		};
		const auto trn = [&](const int _t, const int _v)
		{
			if(_t < 0)
				r.msg("{\"op\":\"transpose\",\"g\":" + std::to_string(++g) + ",\"p\":" + std::to_string(slot) + ",\"v\":" + std::to_string(_v) + "}");
			else
				r.msg("{\"op\":\"transpose\",\"g\":" + std::to_string(++g) + ",\"p\":" + std::to_string(slot) + ",\"t\":" + std::to_string(_t) + ",\"v\":" + std::to_string(_v) + "}");
		};
		r.msg(R"({"op":"play"})");
		settle("playing");
		std::printf("  E1: T%d and M%d +7 by dump, nudge on the track in focus\n", st + 1, st + 1);
		trn(st, 7);
		trn(st + 6, 7);
		settle("dump taken");
		nudge({});
		settle("nudged (focus)");
		std::printf("  E2: T%d and M%d -5 by dump, nudge with TRACK %d\n", st + 1, st + 1, st + 1);
		trn(st, -5);
		trn(st + 6, -5);
		settle("dump taken");
		nudge({st});
		settle("nudged (TRACK key)");
		key(md::PanelControl::Track1);
		r.run(200);
		std::printf("  E3: PAT +3 by dump, nudge on T1\n");
		trn(-1, 3);
		settle("dump taken");
		nudge({0});
		settle("nudged on T1");
		std::printf("  E4: M2 +7 (and M1 -2) by dump, nudge on T1\n");
		trn(7, 7);
		trn(6, -2);
		settle("dump taken");
		nudge({0});
		settle("nudged on T1");
		nudge({1});
		settle("nudged on T2");
		std::printf("  E5: T%d +40 and M%d -30 by dump, nudge on it\n", st + 1, st + 1);
		trn(st, 40);
		trn(st + 6, -30);
		settle("dump taken");
		nudge({st});
		settle("nudged");
		std::printf("  E6: T%d +2, scale MAJ key D by dump, nudge on it\n", st + 1);
		trn(st, 2);
		r.msg("{\"op\":\"transpose\",\"g\":" + std::to_string(++g) + ",\"p\":" + std::to_string(slot) + ",\"t\":" + std::to_string(st) + ",\"scale\":2,\"key\":2}");
		settle("dump taken");
		nudge({st});
		settle("nudged");
		r.msg(R"({"op":"stop"})");
		r.run(600);
		r.msg(R"({"op":"play"})");
		settle("stopped and played again");
		r.msg(R"({"op":"stop"})");
		r.run(500);
		if(const auto mem = patternInMemory(r, slot))
			std::printf("  stored: T%d %d scale %d key %d, M1 %d M2 %d M%d %d PAT %d\n", st + 1, mem->transpose.track[st], mem->transpose.scale[st], mem->transpose.key[st],
				mem->midiTranspose.track[0], mem->midiTranspose.track[1], st + 1, mem->midiTranspose.track[st], mem->patternTranspose);
		r.m.onMidi = nullptr;
	}
}

namespace
{
	// 0.6 wave 9 (B-064): POLY, the filter's key tracking and the MULTI ENV, through the commands the Perform and Sound
	// pages send, judged by what the machine plays (the facts: doc/modern-ux/PROBES-manual-gaps.md P10).
	struct Out
	{
		const Rig& r;
		size_t from, to;

		double amp(const double _f) const
		{
			const auto& l = r.m.left();
			const auto& rr = r.m.right();
			const double w = 2.0 * M_PI * _f / g_rate, c = 2.0 * std::cos(w);
			double s1 = 0, s2 = 0;
			for(size_t i = from; i < to; ++i)
			{
				const double s = 0.5 * (double(l[i]) + double(rr[i])) + c * s1 - s2;
				s2 = s1;
				s1 = s;
			}
			return 2.0 * std::sqrt(std::max(0.0, s1 * s1 + s2 * s2 - c * s1 * s2)) / double(std::max<size_t>(1, to - from));
		}
		// the strongest amplitude within 3 % of _f: a pitch, whatever its fine tune
		double pitch(const double _f) const
		{
			double best = 0;
			for(double f = _f * 0.97; f <= _f * 1.03; f += 0.25)
				best = std::max(best, amp(f));
			return best;
		}
		double rms() const
		{
			const auto& l = r.m.left();
			const auto& rr = r.m.right();
			double e = 0;
			for(size_t i = from; i < to; ++i)
			{
				const double x = 0.5 * (double(l[i]) + double(rr[i]));
				e += x * x;
			}
			return std::sqrt(e / double(std::max<size_t>(1, to - from)));
		}
	};

	// Review 1 (2026-10-12, B-093): "tracks[4] step 24 has chord notes but no trig" on Sequence. A pattern whose chord
	// steps lose their trig (the machine's LIVE RECORDING erase; a chord made trigless in the step menu) must stay
	// editable: the core keeps no chord without its trig, and the machine's own data with one is taken and cleaned.
	void chordErase(const Bytes& _rom)
	{
		std::puts("chorderase: chord steps that lose their trig");
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		constexpr uint8_t slot = 67;
		auto p = *r.desk->pattern(slot);
		p.length = 16;
		for(auto* m : {&p.amp, &p.filter, &p.lfo, &p.noteOff, &p.midiTrig, &p.midiNoteOff, &p.pitch, &p.chord, &p.midiNote, &p.slide, &p.midiSlide})
			m->fill(0);
		for(auto& n : p.notes)
			n.fill(ed::MmPattern::g_noNote);
		for(auto& m : p.lockMasks)
			m.fill(0);
		for(auto& row : p.lockRows)
			row.fill(ed::MmPattern::g_noLock);
		p.lockRowCount = 0;
		p.chordNotes.fill(0xffff);
		p.chordNoteCount = 0;
		p.midiNotes.fill(0xffff);
		p.midiNoteCount = 0;
		// T1: a chord (C E G) on every step
		for(uint8_t st = 0; st < 16; ++st)
		{
			for(auto* m : {&p.pitch, &p.amp, &p.filter, &p.lfo, &p.chord})
				(*m)[0] |= ed::mmStepBit(st);
			p.notes[0][st] = 48;
			for(const uint8_t n : {52, 55})
				p.chordNotes[p.chordNoteCount++] = ed::mmNoteEntryWord({0, st, n});
		}
		// and a lock on every step (FLT page, its first parameter): does the erase leave locks without a trig too?
		p.lockMasks[0][2] = 1;
		p.lockRowCount = 1;
		for(uint8_t st = 0; st < 16; ++st)
			p.lockRows[0][st] = static_cast<uint8_t>(40 + st);
		r.msg(R"({"op":"set","kind":"pattern","doc":)" + ed::json::write(ed::mmPatternToJson(p)) + "}");
		r.run(2000);
		r.msgConfirmed(R"({"op":"select","p":67})");
		r.run(500);
		const auto ok = [&] { const auto v = r.lastResult(); return v.isObject() && v.find("ok")->asBool(); };
		const auto said = [&] { return ed::json::write(r.lastResult()); };
		const auto orphans = [&](const ed::MmPattern& _q) { int n = 0; for(size_t st = 0; st < 16; ++st) n += ed::mmStepSet(_q.chord[0], st) && !ed::mmStepSet(_q.pitch[0], st); return n; };
		// LIVE RECORDING, Delete held on T1 for a few steps (the machine erases as they pass); first the SYSEX RECV
		// session of the dump ends (the erase is refused while the panel takes one)
		for(int i = 0; i < 300 && r.desk->recvState() != "idle"; ++i)
			r.run(100);
		r.msg(R"({"op":"play"})");
		r.run(1000);
		r.msg(R"({"op":"record","mode":"live"})");
		r.run(600);
		check(r.tel.recording.load() == 2, "LIVE RECORDING on");
		r.msg(R"({"op":"liveErase","t":0,"on":true})");
		check(ok(), "liveErase on taken: " + said());
		r.run(500);
		r.msg(R"({"op":"liveErase","t":0,"on":false})");
		r.run(2500);
		r.msg(R"({"op":"record","mode":"off"})");
		r.run(800);
		r.msg(R"({"op":"stop"})");
		r.run(800);
		{
			const auto q = *r.desk->pattern(slot);
			int trigs = 0;
			for(size_t st = 0; st < 16; ++st)
				trigs += ed::mmStepSet(q.pitch[0], st);
			std::printf("  after the erase: T1 %d of 16 trigs, %d chord steps without a trig (the core's document); pitch %04llx amp %04llx chord %04llx notes %d\n", trigs, orphans(q),
				static_cast<unsigned long long>(q.pitch[0] & 0xffff), static_cast<unsigned long long>(q.amp[0] & 0xffff), static_cast<unsigned long long>(q.chord[0] & 0xffff), q.chordNoteCount);
			check(trigs < 16, "the erase took T1's trigs that played");
			int locks = 0;
			for(size_t st = 0; st < 16; ++st)
				locks += q.lockRowCount > 0 && q.lockRows[0][st] != ed::MmPattern::g_noLock;
			std::printf("  the erase left %d chord steps without a trig (the machine's data, kept) and %d of 16 locks\n", orphans(q), locks);
			check(orphans(q) > 0, "the firmware's erase leaves chord bits on the erased steps (the case Radek saw)");
			check(ed::validate(q).empty(), "the pattern read back is valid: " + (ed::validate(q).empty() ? std::string("yes") : ed::validate(q).front()));
		}
		// an edit of that pattern afterwards (Radek's case: a lock on Sequence)
		r.msg(R"({"op":"step","id":71,"p":67,"t":1,"s":3,"v":{"n":[60],"a":true,"f":true,"l":true}})");
		r.run(300);
		check(ok(), "an edit after the erase is taken: " + said());
		// another edit on T1 itself (a step the erase left alone)
		r.msg(R"({"op":"step","id":72,"p":67,"t":0,"s":15,"v":{"n":[48,52,55],"a":true,"f":true,"l":true,"notrig":true}})");
		r.run(300);
		check(ok(), "another edit on T1 is taken: " + said());
		r.run(2500);
		{
			const auto q = *r.desk->pattern(slot);
			check(ed::validate(q).empty(), "after the edits: valid");
			check(ed::mmStepSet(q.pitch[1], 3) && q.notes[1][3] == 60, "the edit reached the machine (T2 step 4, read back)");
		}
	}

	// Review 1 (2026-10-12, item 1): the swing track as the machine keeps it. Swing marks under the roll showed on every
	// step, empty ones too: is that the firmware's data? Every pattern of a fresh machine read back, its swing masks
	// against its trigs; then a step set and cleared through the desk, read back from memory.
	void swingProbe(const Bytes& _rom)
	{
		std::puts("swingprobe: the swing track in the machine's patterns");
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		std::map<uint64_t, int> masks;
		int onEmpty = 0, onTrig = 0, patterns = 0;
		for(int i = 0; i < 128; ++i)
		{
			const auto p = r.desk->pattern(static_cast<uint8_t>(i));
			if(!p)
				continue;
			++patterns;
			for(size_t t = 0; t < 6; ++t)
			{
				++masks[p->swing[t]];
				for(size_t s = 0; s < p->length; ++s)
				{
					if(!ed::mmStepSet(p->swing[t], s))
						continue;
					(ed::mmStepSet(p->amp[t] | p->filter[t] | p->lfo[t], s) ? onTrig : onEmpty)++;
				}
			}
		}
		std::printf("  %d patterns read; swing masks (track count):\n", patterns);
		for(const auto& [m, n] : masks)
			std::printf("    %016llx x %d\n", static_cast<unsigned long long>(m), n);
		std::printf("  swing bits on a step with a trig: %d, on an empty step: %d\n", onTrig, onEmpty);
		check(patterns == 128, "every pattern read back");
		check(masks.size() >= 1, "swing masks seen");
	}

	void performSound(const Bytes& _rom)
	{
		std::puts("perform: POLY, key tracking and the MULTI ENV, judged by the output (0.6 wave 9, B-064)");
		Rig r(_rom);
		r.msg(R"({"op":"ready"})");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		r.run(600);
		r.loadAll();
		r.run(1500);
		const auto k = std::to_string(r.desk->currentKit()), p = std::to_string(r.desk->currentPattern());
		const auto gl = r.desk->global(static_cast<uint8_t>(r.desk->currentGlobal()));
		require(gl.has_value(), "the active global is loaded");
		const uint8_t mt = gl->multiTrigChannel;
		int g = 20000;
		const auto G = [&] { return std::to_string(++g); };
		const auto settle = [&](const double _ms = 4000) { r.run(_ms); };
		const auto values = [&](const std::vector<std::array<int, 4>>& _v)
		{
			std::string s;
			for(const auto& x : _v)
				s += (s.empty() ? "[" : ",[") + std::to_string(x[0]) + "," + std::to_string(x[1]) + "," + std::to_string(x[2]) + "," + std::to_string(x[3]) + "]";
			r.msg("{\"op\":\"params\",\"g\":" + G() + ",\"k\":" + k + ",\"values\":[" + s + "]}");
		};
		const auto noteOn = [&](const int _t, const int _pitch) { r.msg("{\"op\":\"noteOn\",\"t\":" + std::to_string(_t) + ",\"vel\":100,\"pitch\":" + std::to_string(_pitch) + "}"); };
		const auto noteOff = [&](const int _t) { r.msg("{\"op\":\"noteOff\",\"t\":" + std::to_string(_t) + "}"); };
		const auto mtNote = [&](const bool _on) { r.out.push_back({static_cast<uint8_t>((_on ? 0x90 : 0x80) | mt), 60, static_cast<uint8_t>(_on ? 100 : 0)}); };
		// every note let go (not on the MULTI TRIG channel: a note off there moves the MULTI ENV on)
		const auto quiet = [&]
		{
			for(int t = 0; t < 6; ++t)
				noteOff(t);
			r.run(800);
		};
		// play, wait, then measure _ms
		const auto measure = [&](const std::function<void()>& _play, const double _ms = 300)
		{
			_play();
			r.run(300);
			const size_t a = r.m.left().size();
			r.run(_ms);
			return Out{r, a, r.m.left().size()};
		};
		// every track GND-SIN with every page at its start, then a plain voice: AMP HOLD 0 DEC 127 (held to the
		// NOTE OFF), VOL 60, level 48 (six together stay under full scale)
		for(int t = 0; t < 6; ++t)
		{
			r.msg("{\"op\":\"clearSound\",\"g\":" + G() + ",\"k\":" + k + ",\"t\":" + std::to_string(t) + "}");
			r.run(400);	// one at a time, as a person clicks: six in one tick did not all land (2026-10-12, not looked into)
		}
		for(int t = 0; t < 6; ++t)
		{
			values({{t, 1, 1, 0}, {t, 1, 2, 127}, {t, 1, 3, 8}, {t, 1, 5, 60}});
			r.msg("{\"op\":\"level\",\"g\":" + G() + ",\"k\":" + k + ",\"t\":" + std::to_string(t) + ",\"v\":48}");
		}
		settle();
		const auto kitIsPages = [&](const char* _when)
		{
			const auto mem = workingKitInMemory(r);
			const auto w = r.desk->workingKit();
			check(mem && w && ed::mmKitRaw(*mem) == ed::mmKitRaw(*w), std::string(_when) + ": the machine holds the page's kit");
		};
		kitIsPages("the plain voices");
		{
			const auto mem = workingKitInMemory(r);
			check(mem && std::all_of(mem->machines.begin(), mem->machines.end(), [](const uint8_t _m) { return _m == 1; }), "the plain voices: every track GND-SIN");
		}
		// ---- POLY: six notes on T3's channel; how many of their pitches sound ----
		const auto c4 = measure([&] { noteOn(2, 12); });
		double f0 = 0, best = -1;
		for(double f = 150; f < 600; f *= std::pow(2.0, 1.0 / 192.0))
			if(const double a = c4.amp(f); a > best)
			{
				best = a;
				f0 = f;
			}
		quiet();
		check(best > 1e-3, "the rig: T3's sine sounds (" + std::to_string(f0) + " Hz)");
		const std::vector<int> six{12, 16, 19, 24, 28, 31};	// C E G of C-4 and C-5
		const auto voices = [&](const int _t)
		{
			const auto o = measure([&] {
				for(const int n : six)
				{
					noteOn(_t, n);
					r.run(30);
				}
			});
			std::vector<double> a;
			for(const int n : six)
				a.push_back(o.pitch(f0 * std::pow(2.0, (n - 12) / 12.0)));
			const double top = *std::max_element(a.begin(), a.end());
			int count = 0;
			std::string each;
			for(const double x : a)
			{
				count += top > 1e-3 && x > 0.25 * top;
				char b[16];
				std::snprintf(b, sizeof b, " %.4f", x);
				each += b;
			}
			quiet();
			std::printf("    pitches:%s, rms %.4f\n", each.c_str(), o.rms());
			return std::pair<int, double>{count, o.rms()};
		};
		// what the machine says: POLY and the track in focus (status 0x20, 0x22)
		const auto say = [&](const char* _when)
		{
			int focus = -1, polyOn = -1;
			r.tap = [&](const Bytes& _b) {
				if(const auto st = ed::parseMmStatusResponse(_b); st && st->param == ed::MmStatus::AudioTrack)
					focus = st->value;
				else if(st && st->param == ed::MmStatus::Poly)
					polyOn = st->value;
			};
			r.out.push_back(ed::mmStatusRequest(ed::MmStatus::Poly));
			r.out.push_back(ed::mmStatusRequest(ed::MmStatus::AudioTrack));
			r.run(500);
			r.tap = nullptr;
			std::printf("    %s: the machine's POLY %d, track in focus %d (0-based)\n", _when, polyOn, focus);
			return std::pair<int, int>{polyOn, focus};
		};
		const auto mono = voices(2);
		check(mono.first == 1, "mono: six notes on T3's channel, one pitch sounds (" + std::to_string(mono.first) + ")");
		r.msg("{\"op\":\"poly\",\"id\":1,\"on\":true,\"t\":2}");
		settle(1500);
		check(say("poly on, t 2") == std::pair<int, int>{1, 2}, "POLY with t 2: the machine's POLY is on, its focus T3 (TRACK 3 pressed)");
		const auto poly = voices(2);
		check(poly.first >= 5, "POLY on T3 (TRACK 3 pressed): the six notes on T3's channel sound as a chord (" + std::to_string(poly.first) + " pitches)");
		const auto other = voices(0);
		check(other.second < 1e-3, "POLY on T3: notes on T1's channel are silent (rms " + std::to_string(other.second) + ")");
		r.msg("{\"op\":\"poly\",\"id\":2,\"on\":true,\"t\":0}");
		settle(1500);
		check(say("poly on, t 0") == std::pair<int, int>{1, 0}, "POLY moved to T1 (poly again with t 0): the machine's focus is T1, POLY on");
		// the first chord on the new track can come out as one note (the firmware's, measured), the next ones are chords
		const auto first = voices(0), moved = voices(0);
		check(moved.first >= 5, "POLY moved to T1: its chords sound (" + std::to_string(moved.first) + " pitches; the first chord " + std::to_string(first.first) + ")");
		r.msg(R"({"op":"poly","id":3,"on":false})");
		settle(1500);

		// ---- KEY TRACKING: T1 alone, a C-1 and a C-5 through a low LPF, then a high HPF, its switch on and off ----
		for(int t = 1; t < 6; ++t)
			values({{t, 1, 5, 0}});
		const auto level = [&](const int _pitch)
		{
			const double v = measure([&] { noteOn(0, _pitch); }).rms();
			quiet();
			return v;
		};
		const auto keyTrack = [&](const char* _which, const bool _on)
		{
			r.msg("{\"op\":\"assign\",\"g\":" + G() + ",\"k\":" + k + ",\"t\":0,\"" + _which + "\":" + (_on ? "true" : "false") + "}");
			settle(6000);
		};
		values({{0, 2, 0, 0}, {0, 2, 1, 24}});	// LPF low: BASE 0, WDTH 24
		settle();
		const double lpfOnLo = level(-12), lpfOnHi = level(36);
		keyTrack("lpf", false);
		const double lpfOffLo = level(-12), lpfOffHi = level(36);
		std::printf("    LPF low, tracking on: C-1 %.4f C-5 %.4f; off: %.4f %.4f\n", lpfOnLo, lpfOnHi, lpfOffLo, lpfOffHi);
		check(lpfOnHi > 0.5 * lpfOnLo && lpfOffHi < 0.5 * lpfOffLo && lpfOffHi < 0.2 * lpfOnHi,
			"LPF key tracking off (assign lpf false): the filter stays low, a high note is cut (on " + std::to_string(lpfOnHi) + ", off " + std::to_string(lpfOffHi) + ")");
		keyTrack("lpf", true);
		values({{0, 2, 0, 80}, {0, 2, 1, 47}});	// HPF high: BASE 80, WDTH 47
		settle();
		const double hpfOnLo = level(-12), hpfOnHi = level(36);
		keyTrack("hpf", false);
		const double hpfOffLo = level(-12), hpfOffHi = level(36);
		std::printf("    HPF high, tracking on: C-1 %.4f C-5 %.4f; off: %.4f %.4f\n", hpfOnLo, hpfOnHi, hpfOffLo, hpfOffHi);
		check(hpfOffHi > 3 * hpfOnHi && hpfOffHi > hpfOffLo,
			"HPF key tracking off (assign hpf false): the high-pass stays put, a high note gets through (on " + std::to_string(hpfOnHi) + ", off " + std::to_string(hpfOffHi) + ")");
		keyTrack("hpf", true);
		values({{0, 2, 0, 0}, {0, 2, 1, 127}});
		for(int t = 1; t < 6; ++t)
			values({{t, 1, 5, 60}});
		settle();

		// ---- MULTI ENV ----
		const auto env = [&](const std::array<int, 4>& _v)
		{
			for(int i = 0; i < 4; ++i)
				r.msg("{\"op\":\"multiEnv\",\"g\":" + G() + ",\"k\":" + k + ",\"i\":" + std::to_string(i) + ",\"v\":" + std::to_string(_v[static_cast<size_t>(i)]) + "}");
			settle();
		};
		const auto mode = [&](const int _m)
		{
			r.msg("{\"op\":\"multiTrig\",\"g\":" + G() + ",\"k\":" + k + ",\"mode\":" + std::to_string(_m) + ",\"splitKey\":0,\"splitTrack\":0,\"timing\":0}");
			settle(6000);
		};
		const auto mtLevel = [&]
		{
			const double v = measure([&] { mtNote(true); }).rms();
			mtNote(false);
			r.run(800);
			return v;
		};
		const auto panic = [&] { r.msg(R"({"op":"panic"})"); r.run(1500); };
		// ALL TRK, the envelope closed (DEC 0 SUS 0 REL 0): a track's own note before any MULTI TRIG note, the note, a
		// track's own note after it, Panic (STOP), a track's own note again
		mode(0);
		env({0, 0, 0, 0});
		panic();
		kitIsPages("ALL TRK, closed");
		const double ownBefore = level(12), allClosed = mtLevel(), ownAfter = level(12);
		panic();
		const double ownPanic = level(12);
		env({0, 127, 127, 127});
		const double allOpen = mtLevel();
		std::printf("    ALL TRK: a MULTI TRIG note %.4f (env open), %.4f (DEC 0 SUS 0); T1's own note before it %.4f, after it %.4f, after Panic %.4f\n", allOpen, allClosed,
			ownBefore, ownAfter, ownPanic);
		check(allOpen > 1e-2 && allClosed < 0.05 * allOpen, "ALL TRK: the MULTI ENV shapes a MULTI TRIG note (closed: silent)");
		check(ownBefore > 1e-3 && ownAfter < 0.05 * ownBefore, "ALL TRK: a track's own note is not shaped before a MULTI TRIG note; after one the closed envelope keeps every track silent");
		check(ownPanic > 0.5 * ownBefore, "ALL TRK: Panic (STOP) opens the envelope again");
		mode(1);
		env({0, 0, 0, 0});
		panic();
		const double splitClosed = mtLevel();
		std::printf("    SPLIT KEY: a MULTI TRIG note under the closed env %.4f\n", splitClosed);
		check(splitClosed > 0.3 * allOpen, "SPLIT KEY: the MULTI ENV has no effect");
		panic();
		// SEQ START: T1 trigs on every second step; a MULTI TRIG note starts the pattern; REL 0: silent after its note off
		r.msg("{\"op\":\"clearPattern\",\"g\":" + G() + ",\"p\":" + p + "}");
		for(int s = 0; s < 16; s += 2)
			r.msg("{\"op\":\"step\",\"g\":" + G() + ",\"p\":" + p + ",\"t\":0,\"s\":" + std::to_string(s) + ",\"v\":{\"n\":[60],\"a\":1,\"f\":1,\"l\":1}}");
		settle(10000);
		mode(2);
		env({0, 127, 127, 0});
		kitIsPages("SEQ START, REL 0");
		const double started = measure([&] { mtNote(true); }, 500).rms();
		mtNote(false);
		r.run(400);
		const double afterOff = measure([] {}, 400).rms();
		const double ownAfter2 = level(12);
		r.msg(R"({"op":"stop"})");
		r.run(600);
		const double ownStop = level(12);
		std::printf("    SEQ START, REL 0: the pattern a MULTI TRIG note starts %.4f; after its note off %.4f; T1's own note then %.4f\n", started, afterOff, ownAfter2);
		check(started > 1e-3 && afterOff < 0.05 * started, "SEQ START: a MULTI TRIG note starts the pattern; with REL 0 it is silent after the note off");
		check(ownAfter2 < 1e-3, "SEQ START: after that note off the machine is silent, own notes too");
		check(ownStop > 1e-3, "SEQ START: STOP opens it again (" + std::to_string(ownStop) + ")");
		panic();
		// SEQ TRNSP: the same, the pattern started (and transposed) by a MULTI TRIG note
		mode(3);
		kitIsPages("SEQ TRNSP, REL 0");
		const double trnStarted = measure([&] { mtNote(true); }, 500).rms();
		mtNote(false);
		r.run(400);
		const double trnAfter = measure([] {}, 400).rms();
		const double trnOwn = level(12);
		r.msg(R"({"op":"stop"})");
		r.run(600);
		std::printf("    SEQ TRNSP, REL 0: the pattern a MULTI TRIG note starts %.4f; after its note off %.4f; T1's own note then %.4f\n", trnStarted, trnAfter, trnOwn);
		check(trnStarted > 1e-3 && trnAfter < 0.05 * trnStarted && trnOwn < 1e-3,
			"SEQ TRNSP: a MULTI TRIG note starts the pattern; with REL 0 the pattern and the tracks' own notes are silent after its note off");
		panic();
		r.msg("{\"op\":\"clearPattern\",\"g\":" + G() + ",\"p\":" + p + "}");
		mode(0);
		env({0, 127, 127, 127});
	}
}

int main(const int _argc, char** _argv)
{
	std::setvbuf(stdout, nullptr, _IONBF, 0);
	if(_argc < 2)
	{
		std::puts("usage: mmDeskFirmwareTest <MM-ROM> [section]");
		std::puts("       mmDeskFirmwareTest --env syxpick   (ctest: the ROM from GEARMULATOR_MM_FIRMWARE_BIN, the "
			"backup from MM_SYX)");
		return 77;
	}
	// ctest's form: the ROM from the environment, as the other firmware tests take it; skipped without it
	std::string romPath = _argv[1];
	if(romPath == "--env")
	{
		const char* bin = std::getenv("GEARMULATOR_MM_FIRMWARE_BIN");
		if(!bin || !*bin)
		{
			std::puts("mmDeskFirmwareTest: SKIP (GEARMULATOR_MM_FIRMWARE_BIN not set)");
			return 77;
		}
		romPath = bin;
	}
	try
	{
		const auto rom = load(romPath);
		require(rom.size() == md::g_romSize, "ROM must be the 8 MiB MM 1.32B image");
		const std::string only = _argc > 2 ? _argv[2] : "";
		if(only == "syxpick")
		{
			// B-031: the user's own backup, read in place (MM_SYX); skipped without it
			const char* path = std::getenv("MM_SYX");
			std::ifstream in(path ? path : "", std::ios::binary);
			if(!path || !*path || !in)
			{
				std::printf("mmDeskFirmwareTest syxpick: SKIP (no backup: MM_SYX)\n");
				return 77;
			}
			const Bytes bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
			syxPick(rom, bytes, path);
			check(g_contract.loaded() && g_contract.bad() == 0, g_contract.summary());
			std::printf("%s (%d failures)\n", g_failures ? "FAIL" : "PASS", g_failures);
			return g_failures ? 1 : 0;
		}
		if(only == "actions")
		{
			actions(rom);
			std::printf("%s (%d failures)\n", g_failures ? "FAIL" : "PASS", g_failures);
			return g_failures ? 1 : 0;
		}
		if(only.empty() || only == "smoke")
			smoke(rom);
		if(only.empty() || only == "trigkinds")
			trigKinds(rom);
		if(only == "syximport")
			syxImport(rom);
		if(only == "emptyreset")
			emptyReset(rom);
		if(only == "factoryreset")
			factoryReset(rom);
		if(only == "autoreceive")
			autoReceive(rom);
		if(only == "newkit")
		{
			newKitDefaults(rom);
			std::printf("%s (%d failures)\n", g_failures ? "FAIL" : "PASS", g_failures);
			return g_failures ? 1 : 0;
		}
		if(only == "ojmp")
		{
			ojmpLayout(rom);
			std::printf("%s (%d failures)\n", g_failures ? "FAIL" : "PASS", g_failures);
			return g_failures ? 1 : 0;
		}
		if(only == "syxexport")
			syxExport(rom);
		if(only == "digipro")
			digipro(rom);
		if(only.empty() || only == "hostclock")
			hostClock(rom);
		if(only == "hoststop")
			hostStop(rom);
		if(only == "hoststopsong")
			hostStopSong(rom);
		if(only == "reselect")
			reselect(rom);
		if(only.empty() || only == "songrow")
			songRowPlayhead(rom);
		if(only.empty() || only == "songloop")
			songLoopTarget(rom);
		if(only.empty() || only == "transport")
			transport(rom);
		if(only == "songpos")
			songPosition(rom);
		if(only.empty() || only == "steprec")
			stepRecording(rom);
		if(only.empty() || only == "patterns")
			patterns(rom);
		if(only.empty() || only == "library")
			library(rom);
		if(only.empty() || only == "p4")
			p4(rom);
		if(only.empty() || only == "hw")
			hwLink(rom);
		if(only.empty() || only == "chain")
			chains(rom);
		if(only.empty() || only == "record")
			recording(rom);
		if(only.empty() || only == "parked")
			parkedKeys(rom);
		if(only.empty() || only == "span")
			channelSpan(rom);
		if(only == "spanprobe")
			channelProbe(rom);
		if(only == "globalprobe")
			globalProbe(rom);
		if(only.empty() || only == "factoryglobal")
			factoryGlobal(rom);
		if(only == "machine")
		{
			machineStays(rom);
			machineStaysHw(rom);
		}
		if(only == "fxdefaults")
			fxDefaults(rom);
		if(only == "machine" || only == "pianoroll")
			pianoRollKeepsSound(rom);
		if(only == "ampenv")
			ampEnvelope(rom);
		if(only == "notelength")
			noteLength(rom);
		if(only.empty() || only == "kitlink")
			kitLink(rom);
		if(only.empty() || only == "reclock")
			recLock(rom);
		if(only == "recglobal")
			recLockAfterGlobal(rom);
		if(only == "lenprobe")
			midiLenProbe(rom);
		if(only == "trnprobe")
			transposeProbe(rom);
		if(only == "transpose")
			transposeLive(rom);
		if(only == "intentcases")
			intentCasesOnFirmware(rom);
		if(only == "perform")
			performSound(rom);
		if(only == "swingprobe")
			swingProbe(rom);
		if(only == "chorderase")
			chordErase(rom);
		if(only.empty() || only == "undoplay")
			undoPlay(rom);
		if(only.empty() || only == "factorysong")
			factorySong(rom);
		check(g_contract.loaded() && g_contract.bad() == 0, g_contract.summary());
		std::printf("%s (%d failures)\n", g_failures ? "FAIL" : "PASS", g_failures);
		return g_failures ? 1 : 0;
	}
	catch(const std::exception& _e)
	{
		std::fprintf(stderr, "mmDeskFirmwareTest FAIL: %s\n", _e.what());
		return 1;
	}
}
