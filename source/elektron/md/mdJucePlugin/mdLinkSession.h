#pragma once

#include "mdLinkClock.h"

#include "deskCore/deskCommands.h"
#include "elektronData/json.h"

#include "juce_core/juce_core.h"
#include "juce_data_structures/juce_data_structures.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <string>

namespace mdJucePlugin
{
	// Ableton Link in the standalone editor's session (doc/modern-ux/DESIGN-P7-sync.md, section 3): LINK on or off, the
	// machine set to follow (the way a DAW's plug-in sets it: followHost) and set back when LINK goes off, and the page's
	// play, stop and tempo made the Link session's. Message thread only; mdLinkClock.h has the clock itself.
	//
	// Kept in the editor's settings: LINK on, start and stop shared, the last tempo, and what each GLOBAL slot said about
	// its clock before LINK set it (linkBefore, one digit a slot: +1 tempo external, +2 transport taken, - not touched),
	// so a slot goes back to it also after a crash, or when it becomes the active one later.
	class LinkSession
	{
	public:
		using Value = elektronData::json::Value;

		static constexpr int g_follows = 3;			// tempo external, transport taken
		static constexpr double g_repeatMs = 2000;	// the machine is asked again (as a DAW's plug-in does)
		static constexpr double g_writeMs = 10000;	// at most this long from asking the machine to follow until its global says so
		static constexpr double g_settleMs = 300;	// from the global made active (0x56) to a Start the machine takes
		static constexpr double g_startMs = 1500;	// a Start the machine has not played on after this long was lost
		static constexpr int g_starts = 3;			// and is given again at the next bar, so many times

		struct Port
		{
			std::function<void(const Value&)> toDesk;		// a command to the desk
			std::function<void(const Value&)> toPage;
			std::function<void(const std::string&)> log;	// unset: none
			std::function<void(bool)> memoryFollows;		// the global's clock bytes are LINK's, not the person's
		};

		// What the desk says now
		struct Facts
		{
			bool ready = false;			// the machine takes commands
			bool wire = false;			// the engine is a real machine over MIDI: no clock of ours reaches it
			bool plays = false;
			bool ownClock = false;		// the person set the machine's own clock in GLOBAL
			int slot = -1;				// the active global's slot, -1 not known
			int sync = -1;				// its digit (above), -1 not known
			bool applied = true;		// the machine runs on that global, not only holds it (the Monomachine: once SYSEX RECV is left)
		};

		LinkSession(LinkClock& _clock, juce::PropertySet& _settings, Port _port)
			: m_clock(_clock), m_settings(_settings), m_port(std::move(_port))
		{
			m_clock.setStartStopSync(m_settings.getBoolValue("linkStartStop", true));
			if(m_settings.getBoolValue("linkOn", false))
				turnOn(m_settings.getDoubleValue("linkBpm", 120.0));
			else if(m_settings.getValue("linkBefore").containsAnyOf("0123"))
				m_memory = true;		// a slot still to be set back
		}

		bool on() const { return m_clock.enabled(); }
		void pageOpened() { m_said = {}; }

		// Every command to the desk, LINK on or off, before it goes. The desk says "plays" for a while after a STOP (the
		// machine's telemetry): the machine counts as stopped from the command on, until the desk has said so itself.
		void passed(const Value& _m)
		{
			const auto o = deskCore::opOf(_m);
			if(o == "stop" || o == "panic" || o == "pause")
				m_stopped = true;
			else if(o == "play" || o == "resume" || o == "playFrom")
				m_stopped = false;
		}

		// {"op":"link", on?, ext?, startStop?, bpm?}; the reason when it does not
		std::string command(const Value& _m, const Facts& _f)
		{
			if(const auto* s = _m.find("startStop"))
			{
				m_clock.setStartStopSync(s->asBool());
				m_settings.setValue("linkStartStop", s->asBool());
			}
			if(const auto* o = _m.find("on"))
			{
				if(o->asBool() && _f.wire)
					return g_noWire;
				if(o->asBool() && !on())
				{
					const auto* bpm = _m.find("bpm");
					turnOn(bpm ? bpm->asNumber() : m_settings.getDoubleValue("linkBpm", 120.0));
					if(_f.plays && !m_stopped)	// on its own clock: it stops and starts with the session
					{
						m_port.toDesk(op("stop"));
						m_play = true;
					}
				}
				else if(!o->asBool() && on())
					turnOff();
			}
			if(const auto* e = _m.find("ext"); e && !on() && _f.slot >= 0)
			{
				if(const int was = before(_f.slot); was >= 0)
					setBefore(_f.slot, (was & 2) | (e->asBool() ? 1 : 0));
			}
			publish(_f);
			return {};
		}

		// The page's (or a learned pad's) transport and tempo while LINK is on. Nothing: the machine's own command goes on.
		struct Answer
		{
			bool ok = true;
			std::string note;
		};
		std::optional<Answer> take(const Value& _m, const Facts& _f)
		{
			if(!on())
				return {};
			const auto o = deskCore::opOf(_m);
			if(o == "play")
			{
				if(!m_clock.playing())
				{
					// right after a STOP: alone the clock is stopped and started again between two steps, and the Start
					// before this one would count for it (one the machine lost was not given again)
					forgetStart();
					m_clock.play();
					if(!m_follows)
						return Answer{true, "Starts at a bar of the Link session, once the machine has its new clock setting."};
					return Answer{true, m_clock.peers() ? "Starts at the next bar of the Link session." : ""};
				}
				if(m_clock.waiting() || !m_follows)
					m_clock.stop();			// a second press before the bar: not after all
				else if(!_f.plays)
					m_clock.restart();		// the session plays, the machine was stopped (its own STOP, a song loaded)
				return Answer{};
			}
			if(o == "stop")
			{
				m_play = false;
				if(!m_clock.playing())
					return {};				// stopped already: the machine's STOP (every voice off)
				m_clock.stop();
				return Answer{};
			}
			if(o == "panic")
			{
				m_play = false;
				if(m_clock.playing())
					m_clock.stop();
				return {};
			}
			if(o == "record")
			{
				const auto* mode = _m.find("mode");
				if(!m_clock.playing() && !_f.plays && (!mode || (mode->isString() && mode->asString() == "live")))
					m_play = true;			// the machine is armed first, then the session starts (step)
				return {};
			}
			if(o == "tempo")
			{
				const auto* bpm = _m.find("bpm");
				if(!bpm || !bpm->isNumber())
					return {};
				m_clock.setTempo(bpm->asNumber());
				publish(_f);				// before the answer: the page's own value goes with it
				return Answer{};
			}
			if(o == "nudge")
			{
				const auto* pct = _m.find("pct");
				return pct && pct->isNumber() && pct->asNumber() == 0 ? Answer{} : Answer{false, "Link shares the tempo with the others: no nudge while it is on."};
			}
			if(o == "pause")
				return Answer{false, "Link has no pause. STOP, then PLAY: the machine starts at the session's next bar."};
			if(o == "resume")
				return Answer{false, "Link has no pause. PLAY starts at the session's next bar."};
			if(o == "playFrom")
				return Answer{false, "With Link on the machine starts from the top at the session's bar. Turn LINK off in the TEMPO window to play from a row."};
			return {};
		}

		void step(const Facts& _f, const double _nowMs)
		{
			m_stopped &= _f.plays;
			sayMemory();	// not when it is made: the session is made before the machine memory
			if(_f.slot == m_slot && _f.sync == g_follows)
				m_askedMs = -1;		// what was asked has arrived
			if(on())
				stepOn(_f, _nowMs);
			else
				stepOff(_f, _nowMs);
			sayMemory();
			publish(_f);
		}

	private:
		static constexpr const char* g_noWire = "LINK runs the editor's own machine. A real Machinedrum or Monomachine over MIDI does not get its clock.";

		void log(const std::string& _what) const { if(m_port.log) m_port.log("link: " + _what); }

		static Value op(const char* _name)
		{
			Value v = Value::object();
			v.set("op", _name);
			return v;
		}

		void sayMemory()
		{
			if(m_memorySaid != m_memory)
				m_port.memoryFollows(m_memorySaid = m_memory);
		}

		void turnOn(const double _bpm)
		{
			m_memory = true;
			m_clock.setMachineReady(false);
			m_clock.enable(true, _bpm);
			m_settings.setValue("linkOn", true);
			m_set = m_follows = m_play = false;
			m_unappliedMs = -g_repeatMs;
			m_tries = 0;
		}

		void turnOff()
		{
			m_bpm = m_clock.tempo();
			m_clock.enable(false);
			m_clock.setMachineReady(false);
			m_settings.setValue("linkOn", false);
			m_set = m_follows = m_play = false;
			m_sentMs = -g_repeatMs;
		}

		void stepOn(const Facts& _f, const double _nowMs)
		{
			if(_f.wire)
			{
				turnOff();
				return;
			}
			if(!_f.ready || _f.slot < 0 || _f.sync < 0)
			{
				m_clock.setMachineReady(m_follows = false);
				m_set &= _f.ready;
				return;
			}
			if(_f.slot != m_slot)
				m_set = false;		// another GLOBAL: that one follows too
			if(!m_set || _nowMs - m_sentMs >= g_repeatMs)
			{
				if(m_set && _f.ownClock)
				{
					// the person set TEMPO IN to INT in GLOBAL: that is LINK off, and nothing to set back
					setBefore(_f.slot, -1);
					turnOff();
					m_bpm = 0;
					return;
				}
				if(before(_f.slot) < 0)
					setBefore(_f.slot, _f.sync);
				Value m = op("followHost");
				if(!m_set)
					m.set("start", true);
				m_slot = _f.slot;
				m_set = true;
				m_sentMs = _nowMs;
				if(_f.sync != g_follows)
					m_askedMs = _nowMs;
				m_port.toDesk(m);
			}
			// A global just written is only stored at first, and a Start before the machine runs on it is lost: the start
			// waits, and comes at the next bar after. A machine that plays already is not stopped for it.
			if(!_f.applied)
				m_unappliedMs = _nowMs;
			const bool applied = _nowMs - m_unappliedMs >= g_settleMs || (m_follows && m_clock.running());
			const bool followed = m_follows;
			m_clock.setMachineReady(m_follows = _f.sync == g_follows && applied);
			if(m_follows != followed)
				log(m_follows ? "the machine takes a Start" : "the machine takes no Start now");
			startAgain(_f, _nowMs);
			if(m_play && m_follows)
			{
				m_play = false;
				if(!m_clock.playing())
					m_clock.play();
			}
			if(const double bpm = m_clock.tempo(); std::abs(bpm - m_keptBpm) > 0.005)
				m_settings.setValue("linkBpm", m_keptBpm = bpm);
		}

		void forgetStart()
		{
			if(m_startedMs >= 0)
				log("Stop to the machine");
			m_startedMs = -1;
			m_played = false;
		}

		// The machine got its Start and stands (its panel was busy, say): Start again at the next bar. Not once it has
		// played: then something stopped it.
		void startAgain(const Facts& _f, const double _nowMs)
		{
			if(!m_clock.playing())
				m_tries = 0;
			if(!m_clock.running())
			{
				forgetStart();
				return;
			}
			if(m_startedMs < 0)
			{
				m_startedMs = _nowMs;
				log(_f.plays ? "Start to the machine, which plays" : "Start to the machine");
			}
			// not at once: what the desk says may still be from before a Stop
			if(_f.plays && _nowMs - m_startedMs >= g_startMs / 3)
			{
				m_played = true;
				m_tries = 0;
			}
			if(m_played || _f.plays || m_tries >= g_starts || _nowMs - m_startedMs < g_startMs)
				return;
			++m_tries;
			m_startedMs = _nowMs;
			log("the machine does not play: Start again at the next bar (" + std::to_string(m_tries) + ")");
			m_clock.restart();
		}

		void stepOff(const Facts& _f, const double _nowMs)
		{
			if(!_f.ready || _f.wire || _f.slot < 0 || _f.sync < 0)
				return;
			const int want = before(_f.slot);
			if(want < 0)
				return;
			if(_f.sync != want)
			{
				if(_nowMs - m_sentMs < g_repeatMs)
					return;
				m_sentMs = _nowMs;
				Value m = op("followHost");
				m.set("sync", want);
				m_port.toDesk(m);
				return;
			}
			// LINK on and off at once: the global LINK asked for is still on its way, and the one the desk knows says what it
			// said before. Taken for set back, the machine kept LINK's (GitHub run 52866089199: it stayed on the outside clock).
			if(!_f.applied || (_f.slot == m_slot && m_askedMs >= 0 && _nowMs - m_askedMs < g_writeMs))
				return;
			m_askedMs = -1;
			setBefore(_f.slot, -1);
			m_memory = m_settings.getValue("linkBefore").containsAnyOf("0123");	// another slot still says LINK's
			if(m_bpm > 0 && !(want & 1))	// its own clock again: at the tempo the session had
			{
				Value m = op("tempo");
				m.set("bpm", std::clamp(std::round(m_bpm * 10) / 10, LinkClock::g_minBpm, LinkClock::g_maxBpm));
				m_port.toDesk(m);
			}
			m_bpm = 0;
		}

		int before(const int _slot) const
		{
			const auto s = m_settings.getValue("linkBefore");
			const auto c = _slot < s.length() ? s[_slot] : juce::juce_wchar('-');
			return c >= '0' && c <= '3' ? static_cast<int>(c - '0') : -1;
		}
		void setBefore(const int _slot, const int _sync)
		{
			auto s = m_settings.getValue("linkBefore").paddedRight('-', 8);
			s = s.replaceSection(_slot, 1, _sync < 0 ? juce::String("-") : juce::String(_sync));
			m_settings.setValue("linkBefore", s);
		}

		// {"type":"link", available, reason, on, bpm, peers, startStop, waiting}: when it changed, and for a new page
		void publish(const Facts& _f)
		{
			Value m = Value::object();
			m.set("type", "link");
			m.set("available", !_f.wire);
			m.set("reason", _f.wire ? g_noWire : "");
			m.set("on", on());
			m.set("bpm", on() ? std::round(m_clock.tempo() * 100) / 100 : 0.0);
			m.set("peers", on() ? static_cast<int>(m_clock.peers()) : 0);
			m.set("startStop", m_clock.startStopSync());
			m.set("waiting", on() && (m_clock.waiting() || (m_clock.playing() && !m_follows)));
			if(m_said && *m_said == m)
				return;
			m_said = m;
			m_port.toPage(m);
		}

		LinkClock& m_clock;
		juce::PropertySet& m_settings;
		Port m_port;
		bool m_set = false;			// followHost went out for this machine and slot
		bool m_follows = false;		// the active global says so and the machine runs on it
		double m_unappliedMs = -g_repeatMs;	// when the machine last did not run on it yet
		double m_startedMs = -1;	// when the machine was given its Start, -1: it was not
		bool m_played = false;		// and it has played since
		int m_tries = 0;			// Starts given again
		bool m_stopped = false;		// a STOP went out, the desk still says it plays
		bool m_play = false;		// start the session once the machine follows
		bool m_memory = false;		// the global's clock bytes are LINK's, not the person's
		bool m_memorySaid = false;
		int m_slot = -1;
		double m_sentMs = -g_repeatMs;
		double m_askedMs = -1;		// when the machine was asked to follow and its global does not say so yet, -1: it does
		double m_bpm = 0;			// the session's tempo when LINK went off, for the machine's own clock
		double m_keptBpm = 0;
		std::optional<Value> m_said;
	};
}
