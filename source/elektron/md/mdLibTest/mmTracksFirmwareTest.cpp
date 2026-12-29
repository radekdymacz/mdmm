// em's Monomachine firmware 26910 (elektronData/mmTracks.h) under the desk: the length and speed that each track plays, and
// their way with edits, copies, clears and undo. The same Desk code as the plug-in's; the port here drives an emulated machine.
//
//   mmTracksFirmwareTest [ROM]   the installed image (Monomachine-OS-em-26910.bin), or GEARMULATOR_MM_EM_FIRMWARE_BIN
//
// Exits 77 (skip) without an image, and with one of another OS.

#include "contractCheck.h"
#include "mdFirmwareSession.h"

#include "deskWire/mmWire.h"

#include "elektronData/mmJson.h"
#include "elektronData/mmPattern.h"
#include "elektronData/mmTracks.h"

#include "mdLib/mdfirmware.h"
#include "mdLib/mmtelemetry.h"

#include "mmDesk/mmDesk.h"

#include <cstdlib>
#include <deque>
#include <map>
#include <memory>
#include <optional>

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
		std::deque<Bytes> out;									// MIDI to send, in order
		std::deque<std::pair<uint64_t, md::PanelPacket>> panel;	// row states at machine frames
		std::vector<Value> page;
		std::vector<Bytes> replies;
		std::unique_ptr<mmDesk::Desk> desk;
		md::MmTelemetry tel;
		ed::MmTracksReader reader;
		std::map<int, ed::MmTracks> heard;						// every pattern's data the machine sent, the newest
		std::vector<double> stepMs;								// when the step moved, since the last play()
		int lastStep = -1, topStep = -1, stops = 0;
		int id = 0;

		explicit Rig(const Bytes& _rom) : m(_rom, "mm", {}, true, g_mm)
		{
			tel.songs = static_cast<int>(md::g_mmEmSongs);
			tel.ownTracks = true;
			mmDesk::Desk::Port port;
			port.device.sendSysex = [this](const Bytes& _b) { out.push_back(_b); };
			port.device.sendParam = [this](const uint8_t _t, const uint8_t _p, const uint8_t _i, const uint8_t _v)
			{
				if(const auto cc = deskWire::mm::param(0, _t, _p, _i, _v))
					out.push_back(*cc);
			};
			port.device.sendNrpn = [this](const uint8_t _t, const uint8_t _p, const uint8_t _v)
			{
				for(auto& b : deskWire::mm::nrpn(0, _t, _p, _v))
					out.push_back(std::move(b));
			};
			port.device.pressKeys = [this](const std::vector<mmDesk::Key>& _keys) { return userKeys(_keys); };
			port.device.nowMs = [this] { return ms(); };
			port.toPage = [this](const Value& _v) { g_contract(_v); page.push_back(_v); };
			desk = std::make_unique<mmDesk::Desk>(port);
			m.onSysex = [this](const Bytes& _b)
			{
				if(const auto t = reader.take(_b))
					heard[t->position] = *t;
				replies.push_back(_b);
			};
			m.onBlock = [this]
			{
				while(!panel.empty() && panel.front().first <= m.now())
				{
					m.hardware().trySendPanelEvent(panel.front().second.row, panel.front().second.mask);
					panel.pop_front();
				}
				if(const int s = m.read8(0x257e57); s != lastStep)
				{
					lastStep = s;
					topStep = std::max(topStep, s);
					stepMs.push_back(ms());
				}
			};
		}

		bool userKeys(const std::vector<mmDesk::Key>& _keys)
		{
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

		double ms() const { return m.now() * 1000.0 / g_rate; }

		void run(const double _ms)
		{
			const auto end = m.now() + static_cast<uint64_t>(_ms * g_rate / 1000);
			while(m.now() < end)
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
				t.songs = tel.songs.load();
				t.ownTracks = tel.ownTracks.load();
				desk->onTelemetry(t);
				Bytes region;
				uint32_t seq = 0;
				if(tel.readWorkingKit(region, seq) && seq != lastSeq)
				{
					lastSeq = seq;
					desk->onWorkingKit(region);
				}
				desk->tick();
				stops += wantsPlay && !desk->machine().playing();	// the running flag alone can stay 0 (mmDeskWatch.h)
				while(!out.empty())
				{
					synthLib::SMidiEvent e(synthLib::MidiEventSource::Host);
					const auto& b = out.front();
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
				m.run(10);
				const auto r = std::exchange(replies, {});
				for(const auto& x : r)
					desk->onDeviceSysex(x);
			}
		}

		// A command as the page sends it, already confirmed; false: refused
		bool msg(const std::string& _op, const std::string& _args = "")
		{
			const auto text = R"({"op":")" + _op + R"(","id":)" + std::to_string(++id) + (_args.empty() ? "" : "," + _args) + "}";
			desk->onPageMessage(*ed::json::parse(text));
			const auto r = result();
			return r && r->find("ok")->asBool();
		}
		// the stored documents that are read (desk->loaded() also counts the working kit, which is no slot)
		size_t loaded() const
		{
			const auto& d = desk->documents();
			return d.patterns.size() + d.kits.size() + d.globals.size() + d.songs.size();
		}
		const Value* result() const
		{
			for(auto it = page.rbegin(); it != page.rend(); ++it)
				if(it->find("type")->asString() == "result" && static_cast<int>(it->find("id")->asNumber()) == id)
					return &*it;
			return nullptr;
		}
		// The last machine document's lengths and speeds
		std::string shown() const
		{
			for(auto it = page.rbegin(); it != page.rend(); ++it)
				if(it->find("type")->asString() == "machine")
					return ed::json::write(*it->find("doc")->find("pattern")->find("tracks"));
			return {};
		}
		size_t errors() const
		{
			size_t n = 0;
			for(const auto& v : page)
				if(v.find("type")->asString() == "error")
				{
					++n;
					std::printf("  error: %s\n", v.find("message")->asString().c_str());
				}
			return n;
		}

		// The machine's own word, asked here and not through the desk
		ed::MmTracks tracks(const uint8_t _p)
		{
			heard.erase(_p);
			for(int i = 0; i < 5 && !heard.count(_p); ++i)
			{
				out.push_back(ed::mmTracksRequest(_p));
				run(400);
			}
			require(heard.count(_p) > 0, "the machine did not send the tracks of " + ed::mmPatternName(_p));
			return heard[_p];
		}

		void play()
		{
			msg("play");
			run(1500);
			mark();
		}
		void mark() { stepMs.clear(); topStep = -1; stops = 0; wantsPlay = true; }
		void stop()
		{
			wantsPlay = false;
			msg("stop");
			run(1500);
		}
		// the average and the longest time between two steps since mark()
		double stepAverage() const { return stepMs.size() < 2 ? 0 : (stepMs.back() - stepMs.front()) / static_cast<double>(stepMs.size() - 1); }
		double stepLongest() const
		{
			double d = 0;
			for(size_t i = 1; i < stepMs.size(); ++i)
				d = std::max(d, stepMs[i] - stepMs[i - 1]);
			return d;
		}

		bool wantsPlay = false;
		uint32_t lastSeq = 0;
	};

	bool all(const ed::MmTracks& _t, const size_t _at, const uint8_t _v)
	{
		return std::all_of(_t.data.begin() + static_cast<std::ptrdiff_t>(_at), _t.data.begin() + static_cast<std::ptrdiff_t>(_at + ed::MmTracks::g_tracks),
			[&](const uint8_t _b) { return _b == _v; });
	}

	std::string pArg(const int _p, const std::string& _more = "") { return R"("p":)" + std::to_string(_p) + _more; }

	void pattern(Rig& _r)
	{
		std::puts("what plays is what the editor shows (D14: 2X in its dump, 1X on em's OS)");
		constexpr uint8_t p = 61;
		check(_r.msg("select", pArg(p)), "D14 picked");
		_r.run(3000);
		const auto before = _r.tracks(p);
		check(_r.desk->currentPattern() == p, "it is the machine's pattern");
		std::printf("  shown: %s\n", _r.shown().c_str());
		check(all(before, ed::MmTracks::g_speed, 0) && _r.desk->pattern(p)->multiplier == 0, "its speed is 1X in the editor");
		check(_r.desk->pattern(p)->length == before.data[ed::MmTracks::g_length], "and its length the tracks'");
		_r.play();
		_r.run(8000);
		const auto step1 = _r.stepAverage();
		std::printf("  a step: %.1f ms on average, %.1f ms the longest, with the editor reading the pattern meanwhile\n", step1, _r.stepLongest());
		check(step1 > 0 && _r.stepLongest() < step1 * 1.2, "the steps stay even");

		std::puts("while it plays");
		check(_r.msg("length", pArg(p, R"(,"v":32)")), "LEN 32");
		_r.run(6000);
		check(all(_r.tracks(p), ed::MmTracks::g_length, 32) && _r.desk->pattern(p)->length == 32, "every track has 32 steps");
		const auto stopsForLength = _r.stops;
		const auto longestForLength = _r.stepLongest();
		_r.mark();
		_r.run(32 * step1 * 2);
		check(_r.topStep == 31, "and 32 play (the last step seen: " + std::to_string(_r.topStep + 1) + ")");
		check(_r.msg("speed", pArg(p, R"(,"v":"2X")")), "SPD 2X");
		const auto* note = _r.result()->find("note");
		check(note && note->isString() && note->asString().find("next PLAY") != std::string::npos, "the editor says when it is heard");
		_r.run(6000);
		check(all(_r.tracks(p), ed::MmTracks::g_speed, 2), "the machine has it");
		std::printf("  the longest step: %.1f ms at LEN, %.1f ms at SPD\n", longestForLength, _r.stepLongest());
		check(!_r.stops && !stopsForLength && std::max(longestForLength, _r.stepLongest()) < step1 * 1.2, "the music never stopped for either");
		_r.stop();
		_r.play();
		_r.run(4000);
		std::printf("  a step after STOP and PLAY: %.1f ms\n", _r.stepAverage());
		// at 2X the step byte goes up by 2, as often as before
		check(_r.topStep >= 30, "it plays on");
		_r.stop();
	}

	void library(Rig& _r)
	{
		std::puts("a copy, a clear and their undo");
		constexpr uint8_t from = 61, to = 62;
		check(_r.msg("step", pArg(from, R"(,"t":0,"s":2,"v":{"n":[61],"a":true,"f":true,"l":true})")), "a note of its own in D14");
		_r.run(6000);
		auto mixed = _r.tracks(from);
		mixed.data[0] = 0x01;								// T1: a condition of its own
		mixed.data[ed::MmTracks::g_length] = 20;
		mixed.data[ed::MmTracks::g_speed + 1] = 5;
		_r.desk->machine().sendAsIs(ed::encodeMmTracks(mixed), false);	// as an imported file's
		_r.run(8000);
		check(_r.tracks(from) == mixed, "tracks that differ: taken from a file, unchanged");
		std::printf("  shown: %s\n", _r.shown().c_str());
		check(_r.shown().find("1/2X") != std::string::npos && _r.desk->pattern(from)->length == 32, "and shown; the grid is as long as the longest");
		const auto old = _r.tracks(to);
		check(_r.msg("patCopyTo", R"("from":61,"to":62,"force":true)"), "D14 copied to D15");
		_r.run(9000);
		check(_r.tracks(to).data == mixed.data, "with its lengths, speeds and condition");
		check(_r.msg("undo"), "undo");
		_r.run(9000);
		check(_r.tracks(to) == old, "D15 has its own again");
		check(_r.msg("patClear", R"("p":61,"force":true)"), "D14 cleared");
		_r.run(9000);
		check(_r.tracks(from).data == ed::MmTracks::plain(_r.desk->pattern(from)->length, _r.desk->pattern(from)->multiplier).data, "one length and speed, no conditions");
		check(_r.msg("undo"), "undo");
		_r.run(9000);
		check(_r.tracks(from) == mixed, "D14 as it was");
		check(_r.msg("length", pArg(from, R"(,"v":16)")), "LEN 16");
		_r.run(9000);
		check(all(_r.tracks(from), ed::MmTracks::g_length, 16), "every track");
		check(_r.msg("undo"), "undo");
		_r.run(9000);
		check(_r.tracks(from) == mixed, "each track's own length again");
		check(_r.errors() == 0, "no error on the way");
	}

	void empty(Rig& _r)
	{
		std::puts("a pattern without notes: its length and speed reach the tracks with the first one");
		constexpr uint8_t p = 60;
		const auto errors = _r.errors();
		check(_r.msg("select", pArg(p)), "D13 picked");
		_r.run(3000);
		_r.msg("patClear", pArg(p, R"(,"force":true)"));
		_r.run(6000);
		check(_r.msg("length", pArg(p, R"(,"v":24)")) && _r.msg("speed", pArg(p, R"(,"v":"3/2X")")), "LEN 24, SPD 3/2X");
		_r.run(6000);
		check(_r.desk->pattern(p)->length == 24 && _r.desk->pattern(p)->multiplier == 3, "the editor shows them");
		const std::string note = R"(,"t":0,"s":2,"v":{"n":[60],"a":true,"f":true,"l":true})";
		check(_r.msg("step", pArg(p, note)), "a note");
		_r.run(9000);
		const auto t = _r.tracks(p);
		check(all(t, ed::MmTracks::g_length, 24) && all(t, ed::MmTracks::g_speed, 4), "every track plays 24 steps at 3/2X");
		check(_r.msg("patClear", pArg(p, R"(,"force":true)")) && _r.msg("undo"), "a clear undone at once");
		_r.run(9000);
		check(_r.tracks(p) == t, "nothing lost");
		check(_r.msg("patClear", pArg(p, R"(,"force":true)")), "cleared");
		_r.run(9000);
		check(_r.msg("undo"), "and undone later");
		_r.run(9000);
		check(_r.tracks(p) == t, "nothing lost either");
		check(_r.errors() == errors, "no error on the way");
	}
}

int main(const int _argc, char** _argv)
{
	const char* env = std::getenv("GEARMULATOR_MM_EM_FIRMWARE_BIN");
	const std::string path = _argc > 1 ? _argv[1] : env ? env : "";
	if(path.empty())
	{
		std::puts("mmTracksFirmwareTest: SKIP (no image given, GEARMULATOR_MM_EM_FIRMWARE_BIN not set)");
		return 77;
	}
	try
	{
		Rig r(load(path));
		if(r.m.hardware().firmware() != md::Firmware::MmEm26910)
		{
			std::puts("mmTracksFirmwareTest: SKIP (not em's firmware 26910)");
			return 77;
		}
		r.msg("ready");
		r.desk->setProbe(mmDesk::Desk::Probe::Running);
		constexpr size_t documents = 128 + 128 + 8 + md::g_mmEmSongs;
		for(int i = 0; i < 600 && r.loaded() < documents; ++i)
			r.run(100);
		check(r.loaded() == documents, "every pattern, kit, song and global loads");
		pattern(r);
		library(r);
		empty(r);
	}
	catch(const std::exception& e)
	{
		std::printf("  FAIL %s\n", e.what());
		++g_failures;
	}
	std::printf("%s (%d failures)\n", g_failures ? "FAIL" : "PASS", g_failures);
	return g_failures ? 1 : 0;
}
