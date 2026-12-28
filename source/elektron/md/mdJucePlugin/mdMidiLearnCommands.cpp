#include "mdMidiLearnCommands.h"

#include "mdControlKnobs.h"

#include "deskCore/deskCommands.h"

#include "jucePluginLib/controller.h"
#include "jucePluginLib/parameter.h"

namespace mdJucePlugin
{
	namespace json = elektronData::json;

	namespace
	{
		int intOf(const json::Value& _m, const char* _key, const int _default = -1)
		{
			const auto* v = _m.find(_key);
			return v && v->isNumber() ? static_cast<int>(v->asNumber()) : _default;
		}

		// the words the pages show (the pluginLib mapping's, which the pages were written against)
		const char* modeWord(const deskCore::LearnMode _mode)
		{
			switch(_mode)
			{
			case deskCore::LearnMode::RelativeSigned: return "RelativeSigned";
			case deskCore::LearnMode::RelativeOffset: return "RelativeOffset";
			default: return "Absolute";
			}
		}
	}

	MidiLearnCommands::MidiLearnCommands(LearnRouter& _router, Model _model, Host _host, std::function<void(const Value&)> _publish)
		: m_router(_router), m_model(std::move(_model)), m_host(std::move(_host)), m_publish(std::move(_publish))
	{
	}

	MidiLearnCommands::~MidiLearnCommands()
	{
		// the parameters outlive this (the controller goes after the session): the host's gestures are closed
		closeGestures();
		if(learning())
			m_router.setLearning(false);
	}

	MidiLearnCommands::Model MidiLearnCommands::onlyRealtime(Model _model, const RealtimeCheck& _realtime)
	{
		std::vector<Param> kept;
		for(const auto& p : _model.params)
		{
			bool all = true;
			for(int t = 0; t < _model.tracks && all; ++t)
				all = _realtime && _realtime(p.name, t);
			if(all)
				kept.push_back(p);
		}
		_model.params = std::move(kept);
		return _model;
	}

	MidiLearnCommands::Model MidiLearnCommands::onlyRealtime(Model _model, const pluginLib::Controller& _controller)
	{
		return onlyRealtime(std::move(_model), [&_controller](const std::string& _name, const int _track)
		{
			const auto* p = _controller.getParameter(_name, static_cast<uint8_t>(_track));
			return p && p->takesRealtimeHostValues();
		});
	}

	MidiLearnCommands::Ref MidiLearnCommands::targetOf(const Value& _message) const
	{
		if(const auto g = intOf(_message, "g"); g >= 0)
			return Ref::global(g);
		return {intOf(_message, "t"), m_model.pages ? intOf(_message, "pg") : -1, intOf(_message, "i", m_model.pages ? 0 : -1)};
	}

	std::string MidiLearnCommands::parameterOf(const Ref& _t) const
	{
		if(_t.isGlobal())
			return _t.i >= 0 && static_cast<size_t>(_t.i) < m_model.globals.size() ? m_model.globals[static_cast<size_t>(_t.i)].name : std::string();
		if(_t.t < 0 || _t.t >= m_model.tracks)
			return {};
		for(const auto& p : m_model.params)
			if(p.at.pg == _t.pg && p.at.i == _t.i)
				return p.name;
		return {};
	}

	MidiLearnCommands::Value MidiLearnCommands::limits() const
	{
		json::Value params = json::Value::array();
		for(const auto& p : m_model.params)
		{
			json::Value v = json::Value::object();
			if(m_model.pages)
				v.set("pg", p.at.pg);
			v.set("i", p.at.i);
			v.set("name", p.name);
			params.push(std::move(v));
		}
		json::Value globals = json::Value::array();
		for(size_t g = 0; g < m_model.globals.size(); ++g)
		{
			json::Value v = json::Value::object();
			v.set("g", static_cast<int>(g));
			v.set("name", m_model.globals[g].name);
			v.set("group", m_model.globals[g].group);
			v.set("min", m_model.globals[g].min);
			v.set("max", m_model.globals[g].max);
			if(m_model.globals[g].action != deskCore::LearnAction::None)
				v.set("action", true);
			globals.push(std::move(v));
		}
		json::Value l = json::Value::object();
		l.set("tracks", m_model.tracks);
		l.set("params", std::move(params));
		l.set("globals", std::move(globals));
		l.set("max", static_cast<int>(deskCore::g_learnMaxMappings));
		return l;
	}

	MidiLearnCommands::Value MidiLearnCommands::targetJson(const Ref& _at) const
	{
		json::Value v = json::Value::object();
		if(_at.isGlobal())
		{
			v.set("g", _at.i);
			return v;
		}
		v.set("t", _at.t);
		if(m_model.pages)
			v.set("pg", _at.pg);
		v.set("i", _at.i);
		return v;
	}

	bool MidiLearnCommands::isAction(const Ref& _at) const
	{
		return _at.isGlobal() && _at.i >= 0 && static_cast<size_t>(_at.i) < m_model.globals.size()
			&& m_model.globals[static_cast<size_t>(_at.i)].action != deskCore::LearnAction::None;
	}

	void MidiLearnCommands::reply(const Value& _message, const bool _ok, const std::string& _note) const
	{
		m_publish(deskCore::resultMessage(_message, _ok ? std::vector<std::string>{} : std::vector<std::string>{_note}, _note));
	}

	void MidiLearnCommands::closeGestures()
	{
		for(size_t n = 0; n < m_touch.size(); ++n)
		{
			if(!m_touch[n].open)
				continue;
			m_touch[n].open = false;
			if(n < m_params.size() && m_params[n])
				m_params[n]->popChangeGesture();
		}
		for(size_t k = 0; k < m_knobTouch.size(); ++k)
		{
			if(!m_knobTouch[k].open)
				continue;
			m_knobTouch[k].open = false;
			if(auto* knob = m_host.knob ? m_host.knob(k) : nullptr)
				knob->endChangeGesture();
		}
	}

	void MidiLearnCommands::knobMoved(const size_t _knob, const uint8_t _value, const double _nowMs)
	{
		if(_knob >= m_knobTouch.size())
			return;
		auto* knob = m_host.knob ? m_host.knob(_knob) : nullptr;
		if(!knob)
			return;
		auto& t = m_knobTouch[_knob];
		if(!t.open)
		{
			knob->beginChangeGesture();
			t.open = true;
		}
		knob->showLaneValue(_value);
		t.lastMs = _nowMs;
	}

	void MidiLearnCommands::knobTurned(const size_t _knob, const uint8_t _value)
	{
		if(!m_model.enabled)
			return;
		knobMoved(_knob, _value, m_host.nowMs ? m_host.nowMs() : 0);
	}

	std::array<uint8_t, LearnTable::Knobs> MidiLearnCommands::knobCcsNow() const
	{
		return m_host.knobCcs ? m_host.knobCcs() : LearnTable{}.knobCc;
	}

	void MidiLearnCommands::rebuild()
	{
		closeGestures();
		m_built = m_host.mappings ? m_host.mappings() : std::vector<deskCore::LearnMapping>{};
		m_builtValid = true;
		m_builtKnobCcs = knobCcsNow();
		// the audio thread's view; every parameter in it belongs to the controller, which outlives the session
		auto table = buildLearnTable(m_built, m_host.parameter, ++m_generation, &m_params,
			m_host.applyGlobals ? static_cast<int>(m_model.globals.size()) : 0);
		table.knobCc = m_builtKnobCcs;	// B-205: the knob rows, for the host parameters Knob 1-8
		const bool settled = m_router.publishAndSettle(table);
		// the bits the old table set name its mappings, not these: none is carried over
		(void)m_router.takeTouched();
		// settle timed out: a block that began before the new table may still be running and set one more old bit when it
		// ends; the steps discard the bits until a block began after this (that one reads the new table, and the old block
		// is over, its bits are in)
		m_discardTouched = !settled;
		m_blocksAtRebuild = m_router.blocks();
	}

	void MidiLearnCommands::edit(std::vector<deskCore::LearnMapping> _list)
	{
		m_host.setMappings(std::move(_list));
		rebuild();
	}

	std::string MidiLearnCommands::pausedNow() const
	{
		return m_host.pausedReason ? m_host.pausedReason() : std::string();
	}

	void MidiLearnCommands::cancelLearning()
	{
		if(learning())
			stopLearning();
	}

	void MidiLearnCommands::stopLearning()
	{
		m_capture = deskCore::LearnCapture{};
		m_router.setLearning(false);
	}

	// One function per action (deskHost's table); the table checked the arguments' types and ranges, the model says
	// which tracks and parameters can be learned.
	void MidiLearnCommands::handle(const deskHost::Action _action, const Value& _message)
	{
		using A = deskHost::Action;
		if(!m_model.enabled)
		{
			reply(_message, false, "MIDI mapping is not available in this version");
			return;
		}
		const auto target = targetOf(_message);
		const auto name = parameterOf(target);
		if(_action == A::LearnStart && pausedNow() != "")
		{
			reply(_message, false, pausedNow());
			return;
		}
		const auto learnable = [&]
		{
			if(name.empty())
				return false;
			if(target.isGlobal())
				return static_cast<bool>(m_host.applyGlobals);
			return m_host.parameter && m_host.parameter(target) != nullptr;
		};
		switch(_action)
		{
		case A::LearnStart:
		{
			if(!learnable())
			{
				reply(_message, false, m_model.refusal);
				return;
			}
			// a second learnStart while learning moves the target
			m_capture = deskCore::LearnCapture{};
			m_capture.target = target;
			m_capture.action = isAction(target);
			m_router.setLearning(true, m_capture.action);
			reply(_message, true, {});
			break;
		}
		case A::LearnAdd:
		{
			// A mapping made without LEARN: a controller row x a track's parameter.
			if(!learnable())
			{
				reply(_message, false, "learnAdd: a learnable parameter of a track or a global one (learn.doc.limits)");
				return;
			}
			deskCore::LearnMapping mapping;
			mapping.cc = static_cast<uint8_t>(intOf(_message, "cc"));
			// The table checked ch is 0-15; without it, all channels.
			mapping.ch = static_cast<uint8_t>(intOf(_message, "ch", deskCore::g_learnAnyChannel));
			mapping.at = target;
			const auto* note = _message.find("note");
			mapping.note = note && note->isBool() && note->asBool();
			if(mapping.note && !isAction(target))
			{
				reply(_message, false, "A note can only press a button of the editor (play, a mute, a pattern).");
				return;
			}
			const auto r = deskCore::addMapping(m_host.mappings(), mapping);
			if(!r.ok())
			{
				reply(_message, false, r.refusal);
				return;
			}
			edit(r.list);
			reply(_message, true, (mapping.note ? "Note " : "CC ") + std::to_string(mapping.cc) + (target.isGlobal() ? " -> " + name : " -> track " + std::to_string(target.t + 1)));
			break;
		}
		case A::LearnCancel:
			stopLearning();
			reply(_message, true, {});
			break;
		case A::LearnRemove:
		case A::LearnInvert:
		{
			const auto index = intOf(_message, "index");
			const auto& list = m_host.mappings();
			if(index < 0 || static_cast<size_t>(index) >= list.size())
			{
				reply(_message, false, "learn: no such mapping");
				return;
			}
			if(_action == A::LearnInvert && list[static_cast<size_t>(index)].note)
			{
				reply(_message, false, "A note has no inversion: its press is the press.");
				return;
			}
			edit(_action == A::LearnRemove ? deskCore::removeMapping(list, static_cast<size_t>(index))
				: deskCore::invertMapping(list, static_cast<size_t>(index)));
			reply(_message, true, {});
			break;
		}
		default:
			reply(_message, false, "not a MIDI learn command");
			return;
		}
		publish();
	}

	// Learning is pulled: the CCs the audio thread captured, oldest first, through the pure learn step.
	void MidiLearnCommands::takeCaptured()
	{
		if(!learning())
			return;
		const auto before = m_capture.values.size();
		std::optional<deskCore::LearnMapping> learned;
		m_router.drainCaptured([&](const uint8_t _status, const uint8_t _cc, const uint8_t _value)
		{
			if(learned || !learning())
				return;
			auto s = deskCore::learnStep(m_capture, _status, _cc, _value);
			m_capture = std::move(s.next);
			learned = s.learned;
		});
		if(learned)
		{
			stopLearning();
			const auto r = deskCore::addMapping(m_host.mappings(), *learned);
			if(r.ok())
				edit(r.list);
			else
			{
				json::Value m = json::Value::object();
				m.set("type", "error");
				m.set("message", "MIDI learn: " + r.refusal);
				m_publish(m);
			}
			publish();
		}
		else if(m_capture.values.size() != before)
			publish();
	}

	// The CCs the audio thread handed over for global targets: applied in one go, through the page's own edit path
	void MidiLearnCommands::takeGlobals()
	{
		std::vector<deskCore::LearnGlobalEvent> events;
		m_router.drainGlobals([&](const deskCore::LearnGlobalEvent& _e) { events.push_back(_e); });
		if(!events.empty() && m_host.applyGlobals)
			m_host.applyGlobals(events);
	}

	// What the audio thread moved: the host hears the value, in a change gesture that ends g_gestureMs after the last move.
	void MidiLearnCommands::notifyHost()
	{
		const double now = m_host.nowMs ? m_host.nowMs() : 0;
		const auto blocks = m_router.blocks();	// before the bits: a bit the old block set is set before the next block begins
		auto touched = m_router.takeTouched();
		if(m_discardTouched)
		{
			if(blocks != m_blocksAtRebuild)
				m_discardTouched = false;
			touched = {0, 0};
		}
		for(size_t n = 0; n < m_params.size() && n < m_touch.size(); ++n)
		{
			auto* p = m_params[n];
			if(!p)
				continue;
			auto& t = m_touch[n];
			if(touched[n >> 6] >> (n & 63) & 1)
			{
				if(!t.open)
				{
					p->pushChangeGesture();
					t.open = true;
				}
				p->notifyHostOfValue();
				t.lastMs = now;
			}
			else if(t.open && now - t.lastMs >= g_gestureMs)
			{
				t.open = false;
				p->popChangeGesture();
			}
		}
		// B-205: the knob rows a CC moved: the host parameters Knob 1-8 follow, in a gesture that ends as the targets' do
		m_router.takeKnobs([&](const size_t _knob, const uint8_t _value) { knobMoved(_knob, _value, now); });
		for(size_t k = 0; k < m_knobTouch.size(); ++k)
		{
			auto& t = m_knobTouch[k];
			if(!t.open || now - t.lastMs < g_gestureMs)
				continue;
			t.open = false;
			if(auto* knob = m_host.knob ? m_host.knob(k) : nullptr)
				knob->endChangeGesture();
		}
	}

	void MidiLearnCommands::step()
	{
		if(!m_model.enabled)
			return;
		// the list changed outside the commands (a project load, a knob row's CC): the table follows
		if(!m_builtValid || m_host.mappings() != m_built || knobCcsNow() != m_builtKnobCcs)
		{
			rebuild();
			publish();
		}
		// Learn off (the HW MIDI engine): a learn in progress ends; the document says so and is made again on any change
		const auto paused = pausedNow();
		if(!paused.empty() && learning())
		{
			stopLearning();
			publish();
		}
		const int base = m_host.baseChannel ? m_host.baseChannel() : 0;
		if(base != m_publishedBase || paused != m_publishedPaused)
			publish();	// the overrides depend on the base channel, the rest on the engine
		takeCaptured();
		takeGlobals();
		notifyHost();
	}

	void MidiLearnCommands::setLeft(std::vector<std::string> _left)
	{
		m_left = std::move(_left);
		if(m_model.enabled)
			publish();
	}

	void MidiLearnCommands::publish()
	{
		m_publishedBase = m_host.baseChannel ? m_host.baseChannel() : 0;
		m_publishedPaused = pausedNow();
		json::Value doc = json::Value::object();
		doc.set("enabled", m_model.enabled);
		json::Value mappings = json::Value::array();
		if(m_model.enabled && m_host.mappings)
		{
			const auto& list = m_host.mappings();
			const deskCore::FirmwareChannels channels{m_host.baseChannel ? m_host.baseChannel() : 0, m_model.span};
			for(size_t n = 0; n < list.size(); ++n)
			{
				const auto& m = list[n];
				json::Value v = json::Value::object();
				v.set("index", static_cast<int>(n));
				if(m.at.isGlobal())
					v.set("g", m.at.i);
				else
				{
					v.set("t", m.at.t);
					if(m_model.pages)
						v.set("pg", m.at.pg);
					v.set("i", m.at.i);
				}
				v.set("name", parameterOf(m.at));
				v.set("cc", static_cast<int>(m.cc));
				v.set("ch", static_cast<int>(m.ch));
				v.set("mode", modeWord(m.mode));
				v.set("invert", m.invert);
				if(m.note)
					v.set("note", true);
				// the machine's own targets of this (channel, CC) that the mapping hides
				json::Value overrides = json::Value::array();
				for(const auto& o : deskCore::overridesOf(m, channels, m_host.firmwareCcMap))
				{
					json::Value ov = targetJson(o.at);
					ov.set("ch", static_cast<int>(o.ch));
					overrides.push(std::move(ov));
				}
				v.set("overrides", std::move(overrides));
				mappings.push(std::move(v));
			}
		}
		doc.set("mappings", std::move(mappings));
		if(m_model.enabled && learning())
		{
			json::Value l = targetJson(m_capture.target);
			l.set("name", parameterOf(m_capture.target));
			l.set("got", static_cast<int>(m_capture.values.size()));
			l.set("need", m_capture.action ? 1 : static_cast<int>(deskCore::LearnCapture::need));
			doc.set("learning", std::move(l));
		}
		else
			doc.set("learning", json::Value());
		if(m_model.enabled)
		{
			doc.set("limits", limits());
			if(!m_publishedPaused.empty())
				doc.set("paused", m_publishedPaused);
			if(!m_left.empty())
			{
				json::Value left = json::Value::array();
				for(const auto& s : m_left)
					left.push(json::Value(s));
				doc.set("left", std::move(left));
			}
		}
		json::Value m = json::Value::object();
		m.set("type", "learn");
		m.set("doc", std::move(doc));
		m_publish(m);
	}
}
