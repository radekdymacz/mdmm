// An editor on the HW MIDI engine and a machine at the far end of a MIDI cable, without a ROM: the desk of each editor with
// the plug-in's wire port (deskWire, DIN speed both ways) and our own Machinedrum or Monomachine, which answers the machine's
// MIDI. The cable can lose, cut, damage, double and hold messages back, and can be pulled out. Whatever it did, once it is good
// again the editor has to show what the machine holds. What no editor can notice: one lost message that the machine never
// answers (a knob's CC, a kit's name); the test allows that many differing values, never more.
//   nativeCableTest [part [seeds [first seed]]]
#include "nativeMachinedrum.h"
#include "nativeMonomachine.h"

#include "mdDesk/mdDesk.h"
#include "mdDesk/mdDeskWirePort.h"
#include "mmDesk/mmDesk.h"
#include "mmDesk/mmDeskWirePort.h"

#include "elektronData/json.h"
#include "elektronData/mdJson.h"
#include "elektronData/mdPattern.h"
#include "elektronData/mmJson.h"
#include "elektronData/mmPattern.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <functional>
#include <map>
#include <random>
#include <string>

namespace ed = elektronData;
using Bytes = std::vector<uint8_t>;
using ed::json::Value;

namespace
{
	int g_failures = 0;
	bool check(const bool _ok, const std::string& _what)
	{
		std::printf("  %s %s\n", _ok ? "ok  " : "FAIL", _what.c_str());
		g_failures += !_ok;
		return _ok;
	}

	struct Faults
	{
		double lost = 0, cut = 0, damaged = 0, shorter = 0, doubled = 0, late = 0;	// of each message, 0-1
	};

	// One way of a cable: a message is there when its last byte is, and what the faults make of it on the way.
	class Cable
	{
	public:
		Faults faults;
		bool pulled = false;
		std::map<std::string, int> did;
		// Of these, messages the machine never answers (a knob's CC, a mute, the kit's name): nobody can tell that one is gone
		int unanswered = 0;

		explicit Cable(const uint32_t _seed) : m_random(_seed) {}

		void send(const double _now, Bytes _b)
		{
			const bool quiet = (_b[0] & 0xf0) == 0xb0 || (_b.size() > 7 && _b[0] == 0xf0 && _b[6] == 0x55);
			const int before = total();
			if(pulled || hit(faults.lost, "lost"))
			{
				unanswered += quiet;
				return;
			}
			const bool sysex = _b[0] == 0xf0 && _b.size() > 8;
			if(sysex && hit(faults.cut, "cut"))		// the rest never came; what reads the port closes it
			{
				_b.resize(1 + m_random() % (_b.size() - 2));
				_b.push_back(0xf7);
			}
			if(sysex && _b.size() > 3 && hit(faults.shorter, "a byte lost"))
				_b.erase(_b.begin() + 1 + m_random() % (_b.size() - 2));
			// a changed bit only where a checksum can show it: "kit 3" for "kit 2" in a status reply looks right to anyone
			if(_b.size() > 64 && hit(faults.damaged, "damaged"))
				_b[1 + m_random() % (_b.size() - 2)] ^= static_cast<uint8_t>(1 << (m_random() % 7));
			unanswered += quiet && total() != before;
			if(hit(faults.late, "late"))
				m_freeAt = std::max(m_freeAt, _now) + m_random() % 1500;
			const int times = hit(faults.doubled, "doubled") ? 2 : 1;
			for(int i = 0; i < times; ++i)
			{
				m_freeAt = std::max(m_freeAt, _now) + deskCore::DinPacer::wireMs(_b.size());
				m_flight.emplace_back(m_freeAt, _b);
			}
		}
		std::vector<Bytes> arrived(const double _now)
		{
			std::vector<Bytes> r;
			while(!m_flight.empty() && m_flight.front().first <= _now)
			{
				if(!pulled)
					r.push_back(std::move(m_flight.front().second));
				m_flight.pop_front();
			}
			return r;
		}

	private:
		int total() const
		{
			int n = 0;
			for(const auto& [what, count] : did)
				n += count;
			return n;
		}
		bool hit(const double _share, const char* _what)
		{
			if(_share <= 0 || m_random() % 100000 >= _share * 100000)
				return false;
			++did[_what];
			return true;
		}

		std::mt19937 m_random;
		double m_freeAt = 0;
		std::deque<std::pair<double, Bytes>> m_flight;
	};

	// What is the same for both machines: the time, the cable, the page.
	template<typename Machine, typename Desk>
	class Rig
	{
	public:
		Machine machine;
		Cable toMachine, toDesk;
		std::vector<Value> said;		// every message to the page but documents
		std::map<std::string, Value> docs;
		size_t out = 0, in = 0;
		bool talk = std::getenv("CABLE_LOG") != nullptr;	// every message but the polls, as it arrives

		void log(const char* _way, const Bytes& _b) const
		{
			if(!talk || (!std::getenv("CABLE_POLLS") && _b[0] == 0xf0 && _b.size() < 11 && _b[6] >= 0x70))
				return;
			std::printf("    %8.0f %s %4zu:", ms(), _way, _b.size());
			for(size_t i = 0; i < std::min<size_t>(_b.size(), 28); ++i)
				std::printf(" %02x", _b[i]);
			std::printf("\n");
		}

		explicit Rig(const uint32_t _seed) : toMachine(_seed * 2 + 1), toDesk(_seed * 2 + 2)
		{
			typename Desk::Port port;
			if constexpr(std::is_same_v<Desk, mdDesk::Desk>)
			{
				port.device = mdDesk::wirePort(m_wire, m_channel, [this] { return ms(); });
				hearPage(port);
				m_desk = std::make_unique<Desk>(port, mdDesk::wireProfile());
			}
			else
			{
				port.device = mmDesk::wirePort(m_wire, m_channel, [this] { return ms(); });
				hearPage(port);
				m_desk = std::make_unique<Desk>(port, mmDesk::wireProfile());
			}
			page(R"({"op":"ready"})");
		}

		Desk& desk() { return *m_desk; }
		// A knob turned on the machine: it has the value, and its CC goes out
		void knob(const Bytes& _cc)
		{
			machine.receive(_cc.data(), _cc.size(), 0);
			toDesk.send(ms(), _cc);
		}
		double ms() const { return static_cast<double>(m_frames) * 1000.0 / Machine::g_sampleRate; }

		void page(const std::string& _json)
		{
			if(talk)
				std::printf("    %8.0f page %s\n", ms(), _json.substr(0, 120).c_str());
			m_desk->onPageMessage(*ed::json::parse(_json));
		}
		// What the command answered: empty when it was taken, else why not. A question is answered with yes.
		std::string say(const std::string& _json)
		{
			auto from = said.size();
			page(_json);
			for(size_t i = from; i < said.size(); ++i)
				if(said[i].find("type")->asString() == "ask")
				{
					Value c = *said[i].find("command");
					c.put("force", true);
					from = said.size();
					page(ed::json::write(c));
					break;
				}
			for(size_t i = said.size(); i-- > from;)
				if(said[i].find("type")->asString() == "result")
				{
					if(said[i].find("ok")->asBool())
						return {};
					const auto* e = said[i].find("errors");
					return e && e->isArray() && !e->asArray().empty() ? e->asArray()[0].asString() : "refused";
				}
			return "no answer";
		}

		void step()
		{
			constexpr size_t block = 128;
			std::array<std::array<float, block>, Machine::g_outputs> buffers{};
			std::array<float*, Machine::g_outputs> o{};
			for(size_t i = 0; i < o.size(); ++i)
				o[i] = buffers[i].data();
			for(const auto& b : toMachine.arrived(ms()))
			{
				out += b.size();
				log("->", b);
				machine.receive(b.data(), b.size(), 0);
			}
			machine.render(nullptr, o.data(), block);
			m_frames += block;
			for(auto& m : machine.takeOutput())
				toDesk.send(ms(), std::move(m.data));
			// the session's step, some 30 to 60 times a second
			if(ms() - m_steppedMs < 20)
				return;
			m_steppedMs = ms();
			pumpWire();
			m_desk->tick();
		}
		void run(const double _ms)
		{
			for(const auto end = ms() + _ms; ms() < end;)
				step();
		}
		bool runUntil(const std::function<bool()>& _done, const double _ms)
		{
			for(const auto end = ms() + _ms; ms() < end;)
			{
				if(_done())
					return true;
				step();
			}
			return _done();
		}
		std::string lifecycle() const
		{
			const auto it = docs.find("machine");
			const auto* l = it == docs.end() ? nullptr : it->second.find("lifecycle");
			return l && l->isString() ? l->asString() : std::string();
		}
		void bad(const Faults& _f) { toMachine.faults = toDesk.faults = _f; }
		void pull(const bool _pulled) { toMachine.pulled = toDesk.pulled = _pulled; }
		std::string faultsDone() const
		{
			std::map<std::string, int> all = toMachine.did;
			for(const auto& [k, n] : toDesk.did)
				all[k] += n;
			std::string s;
			for(const auto& [k, n] : all)
				s += (s.empty() ? "" : ", ") + std::to_string(n) + " " + k;
			return s;
		}

	private:
		void pumpWire()
		{
			m_wire.pump(ms(), [this](const Bytes& _m) { m_desk->onWire(m_channel, _m); });
		}
		void hearPage(typename Desk::Port& _port)
		{
			_port.toPage = [this](const Value& _m)
			{
				const auto* t = _m.find("type");
				if(!t || !t->isString())
					return;
				if(t->asString() == "machine")
					docs["machine"] = *_m.find("doc");
				else if(const auto type = t->asString(); type == "result" || type == "ask" || type == "error" || type == "toast" || type == "notice")
					said.push_back(_m);
				else
					++m_kinds[type];
			};
		}

		uint64_t m_frames = 0;
		double m_steppedMs = 0;
		uint8_t m_channel = 0;
		deskWire::MidiWire m_wire{[this](const Bytes& _b) { toMachine.send(ms(), _b); }, [this]
		{
			auto r = toDesk.arrived(ms());
			for(const auto& b : r)
			{
				in += b.size();
				log("<-", b);
			}
			std::vector<Bytes> kept;	// what the plug-in keeps for the editor (pluginLib::ExternalMidi::takeIn)
			for(auto& b : r)
				if(b[0] == 0xf0 || (b[0] & 0xf0) == 0xb0)
					kept.push_back(std::move(b));
			return kept;
		}};
		std::unique_ptr<Desk> m_desk;

	public:
		std::map<std::string, int> m_kinds;
	};

	using MdRig = Rig<mdNative::Machinedrum, mdDesk::Desk>;
	using MmRig = Rig<mdNative::Monomachine, mmDesk::Desk>;

	std::string num(const int _v) { return std::to_string(_v); }

	// A document without the format bytes, which a machine writes as it likes
	std::string plain(Value _doc)
	{
		_doc.put("firmware", false);
		return ed::json::write(_doc);
	}

	// Each machine's way to say the same things
	struct Md
	{
		using R = MdRig;
		static constexpr const char* name = "Machinedrum";
		static int pattern(const R& _r) { return _r.machine.status().pattern; }
		static int shown(R& _r) { const auto& st = _r.desk().linkState(); return st.pattern ? *st.pattern : -1; }
		static bool ready(R& _r)
		{
			const auto& st = _r.desk().linkState();
			const auto& d = _r.desk().documents();
			return _r.lifecycle() == "ready" && st.pattern && st.kit && d.patterns.count(*st.pattern) && d.kits.count(*st.kit) && d.working;
		}
		// (_step counts up) the next knob, level or mute a person turns on the machine
		static void turn(R& _r, const int _step, std::mt19937& _random)
		{
			const auto t = static_cast<uint8_t>(_random() % 16);
			const auto v = static_cast<uint8_t>(_random() % 128);
			_r.knob(_step % 8 == 7 ? *deskWire::md::mute(0, t, v > 63) : *deskWire::md::kitParam(0, t, static_cast<uint8_t>(_random() % 25), v));
		}
		// An edit that sends the whole kit, which would put back whatever the editor did not hear of
		static std::string wholeKit(R& _r)
		{
			const auto k = num(*_r.desk().linkState().kit);
			return _r.say(R"({"op":"machine","k":)" + k + R"(,"t":3,"model":18})");
		}
		static std::string edit(R& _r, std::mt19937& _random)
		{
			const int t = static_cast<int>(_random() % 16);
			switch(_random() % 5)
			{
			case 0:
			case 1: return _r.say(R"({"op":"trig","p":)" + num(shown(_r)) + R"(,"t":)" + num(t) + R"(,"s":)" + num(static_cast<int>(_random() % 16)) + "}");
			case 2: return _r.say(R"({"op":"param","k":)" + num(*_r.desk().linkState().kit) + R"(,"t":)" + num(t) + R"(,"i":)" + num(static_cast<int>(_random() % 24)) + R"(,"v":)" + num(static_cast<int>(_random() % 128)) + "}");
			case 3: return _r.say(R"({"op":"mute","t":)" + num(t) + R"(,"on":)" + (_random() % 2 ? "true}" : "false}"));
			default: return _r.say(R"({"op":"kitName","k":)" + num(*_r.desk().linkState().kit) + R"(,"name":"N)" + num(static_cast<int>(_random() % 1000)) + "\"}");
			}
		}
		// What the editor shows that the machine does not hold; empty: the same.
		static std::string differs(R& _r, const int _mayMiss = 0)
		{
			const auto& d = _r.desk().documents();
			std::string s;
			for(const auto& [slot, p] : d.patterns)
			{
				ed::MdPattern m = _r.machine.pattern(slot);
				if(plain(ed::patternToJson(p)) != plain(ed::patternToJson(m)))
					s += " pattern " + ed::mdPatternName(slot);
			}
			if(shown(_r) != pattern(_r))
				s += " plays " + num(pattern(_r)) + ", shown " + num(shown(_r));
			if(d.working)
			{
				const auto& a = d.working->kit;
				const auto& b = _r.machine.workingKit();
				int off = 0;
				for(size_t t = 0; t < 16; ++t)
				{
					off += a.levels[t] != b.levels[t];
					for(size_t i = 0; i < a.params[t].size(); ++i)
						off += a.params[t][i] != b.params[t][i];
				}
				const bool name = a.name != b.name;
				if(off + name > _mayMiss)
					s += " " + num(off) + " kit values" + (name ? " kit name" : "");
			}
			return s;
		}
	};

	struct Mm
	{
		using R = MmRig;
		static constexpr const char* name = "Monomachine";
		static int pattern(const R& _r) { return _r.machine.status().pattern; }
		static int shown(R& _r) { return _r.desk().currentPattern(); }
		static bool ready(R& _r) { return _r.lifecycle() == "ready" && shown(_r) >= 0 && _r.desk().pattern(static_cast<uint8_t>(shown(_r))) && _r.desk().workingKit(); }
		static void turn(R& _r, const int _step, std::mt19937& _random)
		{
			const auto t = static_cast<uint8_t>(_random() % 6);
			const auto pg = static_cast<uint8_t>(_step % 8);	// 7: the level
			_r.knob(*deskWire::mm::param(0, t, pg, static_cast<uint8_t>(pg == 7 ? 0 : _random() % 8), static_cast<uint8_t>(_random() % 128)));
		}
		static std::string wholeKit(R& _r)
		{
			auto k = *_r.desk().workingKit();
			k.name[0] = 'Z';	// a name has no message of its own
			const auto why = _r.say(R"({"op":"set","kind":"workingKit","doc":)" + ed::json::write(ed::mmKitToJson(k)) + "}");
			_r.page(R"({"op":"hwSend"})");
			return why;
		}
		static std::string edit(R& _r, std::mt19937& _random)
		{
			const int t = static_cast<int>(_random() % 6);
			std::string why;
			switch(_random() % 4)
			{
			case 0:
			{
				auto p = *_r.desk().pattern(static_cast<uint8_t>(shown(_r)));
				p.slide[t] ^= ed::mmStepBit(_random() % 16);
				why = _r.say(R"({"op":"set","kind":"pattern","doc":)" + ed::json::write(ed::mmPatternToJson(p)) + "}");
				break;
			}
			case 1:
			case 2:
			{
				auto k = *_r.desk().workingKit();
				k.tracks[t].pages[_random() % 7][_random() % 8] = static_cast<uint8_t>(_random() % 128);
				why = _r.say(R"({"op":"set","kind":"workingKit","doc":)" + ed::json::write(ed::mmKitToJson(k)) + "}");
				break;
			}
			default: why = _r.say(R"({"op":"mute","t":)" + num(t) + R"(,"on":)" + (_random() % 2 ? "true}" : "false}"));
			}
			if(_random() % 3 == 0)
				_r.page(R"({"op":"hwSend"})");
			return why;
		}
		static std::string differs(R& _r, const int _mayMiss = 0)
		{
			std::string s;
			for(int i = 0; i < 128; ++i)
				if(auto p = _r.desk().pattern(static_cast<uint8_t>(i)))
				{
					auto m = _r.machine.pattern(static_cast<uint8_t>(i));
					p->more.clear();	// T7-T16, our own engine's: a cable has no message for them
					m.more.clear();
					if(plain(ed::mmPatternToJson(*p)) != plain(ed::mmPatternToJson(m)))
						s += " pattern " + num(i + 1);
				}
			if(shown(_r) != pattern(_r))
				s += " plays " + num(pattern(_r)) + ", shown " + num(shown(_r));
			if(const auto a = _r.desk().workingKit())
			{
				const auto& b = _r.machine.workingKit();
				int off = 0;
				for(size_t t = 0; t < 6; ++t)
				{
					off += a->levels[t] != b.levels[t];
					for(size_t p = 0; p < 7; ++p)
						for(size_t i = 0; i < 8; ++i)
							off += a->tracks[t].pages[p][i] != b.tracks[t].pages[p][i];
				}
				if(off > _mayMiss)
					s += " " + num(off) + " kit values";
			}
			return s;
		}
	};

	void answer(const std::string& _what, const std::string& _differs)
	{
		check(_differs.empty(), _what + (_differs.empty() ? "" : ":" + _differs));
	}

	size_t errorsSaid(const std::vector<Value>& _said)
	{
		size_t n = 0;
		for(const auto& m : _said)
			n += m.find("type")->asString() == "error";
		return n;
	}

	// The cable is good: everything arrives.
	template<typename M>
	void good()
	{
		std::printf("%s, a good cable\n", M::name);
		typename M::R r(1);
		if(!check(r.runUntil([&] { return M::ready(r); }, 20000), "connects and reads the pattern and kit that play"))
			return;
		r.run(3000);
		std::mt19937 random(7);
		std::string why;
		for(int i = 0; i < 30 && why.empty(); ++i)
		{
			why = M::edit(r, random);
			r.run(random() % 2000);
		}
		check(why.empty(), "30 edits are taken" + (why.empty() ? "" : ": " + why));
		r.page(R"({"op":"hwSend"})");
		r.run(15000);
		answer("the editor shows what the machine holds", M::differs(r));
		check(errorsSaid(r.said) == 0, "and nothing failed");
	}

	// Knobs, levels and mutes turned on the machine itself: the editor shows them, and its next whole kit keeps them.
	template<typename M>
	void knobs()
	{
		std::printf("%s, knobs turned on the machine\n", M::name);
		typename M::R r(3);
		r.runUntil([&] { return M::ready(r); }, 20000);
		r.run(2000);
		std::mt19937 random(11);
		for(int i = 0; i < 60; ++i)
		{
			M::turn(r, i, random);
			r.run(50);
		}
		r.run(500);
		answer("the editor shows what was turned", M::differs(r));
		const auto why = M::wholeKit(r);
		r.run(12000);
		answer("an edit that sends the whole kit keeps it (" + (why.empty() ? std::string("taken") : why) + ")", M::differs(r));
		for(int i = 0; i < 20; ++i)
		{
			M::turn(r, i, random);
			if(i % 5 == 0)
				M::wholeKit(r);
			r.run(300);
		}
		r.page(R"({"op":"hwSend"})");
		r.run(12000);
		answer("turned while the kit is on its way", M::differs(r));
	}

	// The cable is pulled out while an edit is on its way, and put back.
	template<typename M>
	void pulled()
	{
		std::printf("%s, the cable pulled out and put back\n", M::name);
		typename M::R r(5);
		r.runUntil([&] { return M::ready(r); }, 20000);
		r.run(2000);
		std::mt19937 random(5);
		M::edit(r, random);
		r.run(200);
		r.pull(true);
		check(r.runUntil([&] { return r.lifecycle() == "hwLost"; }, 6000), "the editor says the machine does not answer");
		r.run(20000);
		r.pull(false);
		check(r.runUntil([&] { return r.lifecycle() == "ready"; }, 6000), "and goes on once it does");
		r.run(8000);
		r.page(R"({"op":"hwSend"})");
		r.run(30000);
		answer("the editor shows what the machine holds", M::differs(r));
		std::string why;
		for(int i = 0; i < 8 && why.empty(); ++i)
		{
			why = M::edit(r, random);
			r.run(1000);
		}
		r.page(R"({"op":"hwSend"})");
		r.run(15000);
		answer("edits work again" + (why.empty() ? std::string() : " (" + why + ")"), M::differs(r));
	}

	// The cable is bad while the person works, then good again.
	template<typename M>
	void bad(const uint32_t _seed, const Faults& _faults, const std::string& _what)
	{
		typename M::R r(_seed);
		r.runUntil([&] { return M::ready(r); }, 20000);
		std::mt19937 random(_seed);
		r.bad(_faults);
		int taken = 0, refused = 0;
		for(int i = 0; i < 25; ++i)
		{
			if(M::ready(r))
				++(M::edit(r, random).empty() ? taken : refused);
			r.run(random() % 2500);
		}
		r.bad({});
		r.run(5000);
		r.page(R"({"op":"hwSend"})");
		r.run(75000);
		const auto errors = errorsSaid(r.said);
		const auto off = M::differs(r, r.toMachine.unanswered);
		check(r.lifecycle() == "ready" && off.empty(), std::string(M::name) + " seed " + num(static_cast<int>(_seed)) + ", " + _what + " (" + r.faultsDone() + "), "
			+ num(taken) + " edits, " + num(refused) + " refused, " + num(static_cast<int>(errors)) + " failures said: " + (off.empty() ? r.lifecycle() : "differs:" + off));
	}

	template<typename M>
	void all(const uint32_t _seeds, const uint32_t _first)
	{
		good<M>();
		knobs<M>();
		pulled<M>();
		for(uint32_t seed = _first; seed < _first + _seeds; ++seed)
		{
			bad<M>(seed, {0.08}, "lost");
			bad<M>(seed, {0, 0.15, 0.15, 0.1}, "damaged");
			bad<M>(seed, {0, 0, 0, 0, 0.2}, "doubled");
			bad<M>(seed, {0, 0, 0, 0, 0, 0.1}, "late");
			bad<M>(seed, {0.04, 0.05, 0.05, 0.05, 0.05, 0.05}, "everything");
		}
	}
}

int main(const int _argc, char** _argv)
{
	const std::string part = _argc > 1 ? _argv[1] : "";
	const auto seeds = static_cast<uint32_t>(_argc > 2 ? std::atoi(_argv[2]) : 2);
	const auto first = static_cast<uint32_t>(_argc > 3 ? std::atoi(_argv[3]) : 1);
	if(part.empty() || part == "md")
		all<Md>(seeds, first);
	if(part.empty() || part == "mm")
		all<Mm>(seeds, first);
	std::printf("nativeCableTest: %s\n", g_failures ? "FAIL" : "PASS");
	return g_failures ? 1 : 0;
}
