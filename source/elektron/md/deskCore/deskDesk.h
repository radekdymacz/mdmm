#pragma once

#include "deskCore.h"
#include "deskLcd.h"
#include "deskLearn.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <utility>

namespace deskCore
{
	// One editor behind its page (P6): the core, one machine adapter (an engine of the model's
	// engine map) and the one router that reads the model's command table. The same for the
	// Machinedrum and the Monomachine; a model adds only what is its own (the MD's setup).
	//
	// Adapter is the model's adapter interface: Machine<Model> plus the model's device facts
	// (telemetry, memory, host parameters). Which class implements it is the engine's choice: the
	// desk holds whatever adapter it is given (setEngine), so an engine with its own protocol is
	// its own adapter class, not a new desk. Model provides: commands() (the table), catalogue()
	// (the document the page gets on ready), lifecycleText(lifecycle) (what the state means for the
	// user; also why a gated command waits).
	// Single threaded.
	template<typename Model, typename Adapter>
	class Desk
	{
	public:
		using Documents = typename Model::Documents;

		// _ready: called after every ready of a page (the plug-in publishes its own documents then).
		Desk(std::unique_ptr<Adapter> _adapter, std::function<void(const Value&)> _toPage, std::function<double()> _nowMs,
			std::function<void()> _ready = {})
			: m_nowMs(std::move(_nowMs))
			, m_ready(std::move(_ready))
			, m_core(std::move(_toPage))
		{
			m_core.setOnStartOver([this] { onStartOver(); });
			setEngine(std::move(_adapter));
		}
		virtual ~Desk() = default;

		Desk(const Desk&) = delete;
		Desk& operator=(const Desk&) = delete;

		// A page message, routed by the model's command table. False for an op the model does not
		// know (the plug-in's own table has it, or nobody does): the caller answers it.
		bool onPageMessage(const Value& _message)
		{
			if(m_filter && m_filter(_message))
			{
				flush();
				return true;
			}
			const auto* spec = Model::commands().find(opOf(_message));
			if(!spec)
				return false;
			const auto lc = m_machine->lifecycle();
			const bool open = spec->gate == Gate::None || (spec->gate == Gate::Midi ? takesMidi(lc) : takesInput(lc));
			if(!open)
				m_core.result(_message, {Model::lifecycleText(lc)}, {});
			else if(const auto errors = Model::Table::check(*spec, _message); !errors.empty())
				m_core.result(_message, errors, {});
			else
			{
				switch(spec->owner)
				{
				case Owner::Core:
					switch(spec->core)
					{
					case CoreOp::Ready: onReady(_message); break;
					case CoreOp::Undo: m_core.undo(_message); break;
					case CoreOp::Redo: m_core.redo(_message); break;
					case CoreOp::Edit: m_core.edit(_message); break;
					case CoreOp::Set: m_core.set(_message); break;
					case CoreOp::Trial: m_core.trial(_message); break;
					}
					break;
				case Owner::Machine: m_core.onMachineCommand(_message); break;
				case Owner::Setup: onSetup(_message); break;
				default: m_core.result(_message, {"not a desk command"}, {}); break;
				}
			}
			flush();
			return true;
		}

		// The machine's memory is another one (a +Drive snapshot loaded): the machine's side forgets what it read, or it
		// would not read it again; the page drops every document. Also with the page closed: it opens on the new memory.
		void memoryReplaced()
		{
			m_machine->memoryReplaced();
			flush();
			if(!m_core.pageReadyNow())
				return;
			onReady({});
			flush();
		}

		// An engine of the model's engine map: its adapter; the documents start over. The desk owns
		// the adapter from here; the old one is gone when this returns.
		void setEngine(std::unique_ptr<Adapter> _adapter)
		{
			if(m_machine)
				_adapter->setExtras(m_machine->extras());
			m_core.setMachine(_adapter.get());
			m_machine = std::move(_adapter);
			if(!m_core.pageReadyNow())
				return;
			m_core.startOver();
			onReady({});
			flush();
		}

		// EXTRA EFFECTS (Machine::setExtras): the page gets what follows from it with the machine document.
		void setExtras(const bool _on)
		{
			if(m_machine->extras() == _on)
				return;
			m_machine->setExtras(_on);
			flush();
		}

		// The engine map's entries (published as machine.engines).
		void setEngines(std::vector<EngineChoice> _engines) { m_core.setEngines(std::move(_engines)); }

		void onDeviceSysex(const Bytes& _message)
		{
			m_machine->onSysex(_message);
			flush();
			if(m_sysexTap)
				m_sysexTap(_message);
		}

		// B-019: every SysEx the machine sends, after the adapter had it (a .syx import's read-back). Unset: none.
		void setSysexTap(std::function<void(const Bytes&)> _tap) { m_sysexTap = std::move(_tap); }

		// Before the model's commands: a command the plug-in answers itself (true), the page's or a learned pad's (the
		// transport and tempo with Ableton Link on, mdLinkSession.h). Unset: none.
		void setFilter(std::function<bool(const Value&)> _filter) { m_filter = std::move(_filter); }
		bool isPlaying() const { return learnPlaying(); }

		void tick()
		{
			m_machine->tick(m_nowMs(), m_core.view());
			flush();
		}

		// The machine's own screen while it starts (a device fact): the page's LCD until it takes input.
		void showLcd(const std::vector<uint8_t>& _bits, const bool _always = false)
		{
			if(_always || !isInputReady())
				m_core.publish(lcdMessage(_bits));
			flush();
		}

		// The page went away (the editor window closed): nothing is published until the next ready.
		void detachPage() { m_core.detach(); }

		void flush()
		{
			m_core.pump();
			m_core.flush();
		}

		Adapter& machine() { return *m_machine; }
		const Adapter& machine() const { return *m_machine; }
		const Core<Model>& coreState() const { return m_core; }
		const Documents& documents() const { return m_core.view(); }
		// B-130: the SysEx work copies the documents an import overwrites and records them as one undo step.
		Core<Model>& core() { return m_core; }
		Lifecycle lifecycle() const { return m_machine->lifecycle(); }
		bool isInputReady() const { return takesInput(lifecycle()); }
		// What the adapter is doing, for the diagnostics line.
		Value status() const { return m_machine->status(); }
		// A page has been up: the machine is polled and read from then on.
		bool pageSeen() const { return m_core.pageSeen(); }

		// MIDI Learn's global targets (B-169): CCs for values of the page that belong to no track. They are applied the way
		// the page applies an edit: as the model's command through onPageMessage, so the machine, the page and undo agree.
		// A model lists its targets (learnGlobalSpecs, the id is the index), says where each stands now and which command
		// moves it; this folds a run of events into one command per target. Nothing while the machine takes no input.
		// A target that is an action (LearnAction: play, a mute, a pattern) runs once a press, after the values.
		void applyLearnGlobals(const std::vector<LearnGlobalEvent>& _events)
		{
			const auto& specs = learnGlobalSpecs();
			if(_events.empty() || specs.empty() || !isInputReady())
				return;
			const Value state = m_machine->state(m_core.view());
			const auto changes = foldGlobalEvents(_events, specs, [&](const int _id) { return learnGlobalValue(_id, state); });
			for(const auto& [id, value] : changes)
			{
				Value message = learnGlobalMessage(id, value, state);
				if(!message.isObject())
					continue;
				message.set("g", static_cast<double>(m_learnGestures.at(m_nowMs())));
				onPageMessage(message);
			}
			for(const auto& e : _events)
				if(e.id < specs.size() && specs[e.id].action != LearnAction::None && m_learnPresses.press(e))
					runLearnAction(specs[e.id]);
		}

	protected:
		virtual const std::vector<LearnGlobalSpec>& learnGlobalSpecs() const
		{
			static const std::vector<LearnGlobalSpec> none;
			return none;
		}
		// Where target _id stands now (the model's documents and _state, the machine's state); nullopt: not known yet
		virtual std::optional<int> learnGlobalValue(int /*_id*/, const Value& /*_state*/) const { return std::nullopt; }
		// The command that sets target _id to _value, as the page would send it (without its gesture)
		virtual Value learnGlobalMessage(int /*_id*/, int /*_value*/, const Value& /*_state*/) const { return Value(); }
		// What the actions of the learn targets need of a model: whether the sequencer plays, the command RECORD is now, and
		// the command that turns a track's mute round.
		virtual bool learnPlaying() const { return false; }
		virtual Value learnRecordMessage() const { return Value(); }
		virtual Value learnMuteMessage(int /*_track*/, const Value& /*_state*/) const { return Value(); }
		// The number _state[_a][_b] (e.g. pattern.current), -1 when it is not there
		static int stateInt(const Value& _state, const char* _a, const char* _b)
		{
			const auto* a = _state.find(_a);
			const auto* b = a && a->isObject() ? a->find(_b) : nullptr;
			return b && b->isNumber() ? static_cast<int>(b->asNumber()) : -1;
		}
		virtual void onSetup(const Value& _message) { m_core.result(_message, {"no setup here"}, {}); }
		// The page (re)attached: after the core's own publishing, what the model adds.
		virtual void onReadyExtra() {}
		// The machine started over (a reset: the page drops every document): what the model holds beside the
		// core's documents is not known any more either.
		virtual void onStartOver() {}
		void publish(const Value& _message) { m_core.publish(_message); }
		void result(const Value& _message, const std::vector<std::string>& _errors, const std::string& _note)
		{
			m_core.result(_message, _errors, _note);
		}
		double now() const { return m_nowMs(); }

	private:
		// One press: the command the page's own key sends (a question it raises is the page's to show). The state is read
		// for each press, so two mutes in one step both count.
		void runLearnAction(const LearnGlobalSpec& _spec)
		{
			const Value state = m_machine->state(m_core.view());
			Value m = Value::object();
			switch(_spec.action)
			{
			case LearnAction::None: return;
			case LearnAction::Play: m.set("op", "play"); break;
			case LearnAction::Stop: m.set("op", "stop"); break;
			case LearnAction::PlayStop: m.set("op", learnPlaying() ? "stop" : "play"); break;
			case LearnAction::Record: m = learnRecordMessage(); break;
			case LearnAction::Mute: m = learnMuteMessage(_spec.arg, state); break;
			case LearnAction::Select:
				m.set("type", "selectTrack");
				m.set("t", _spec.arg);
				publish(m);
				m_core.flush();
				return;
			case LearnAction::PatternPrevious:
			case LearnAction::PatternNext:
			case LearnAction::Pattern:
			{
				// the next one counts from the pattern that waits for the end of the one that plays
				const int current = stateInt(state, "pattern", "current");
				const int waiting = std::max(stateInt(state, "pattern", "queued"), stateInt(state, "desk", "queued"));
				if(current < 0)
					return;
				const int at = waiting >= 0 ? waiting : current;
				const int p = _spec.action == LearnAction::Pattern ? at / 16 * 16 + _spec.arg : at + (_spec.action == LearnAction::PatternNext ? 1 : -1);
				if(p < 0 || p > 127)
					return;
				m.set("op", "select");
				m.set("p", p);
				break;
			}
			}
			if(m.isObject())
				onPageMessage(m);
		}

		void onReady(const Value& _message)
		{
			m_core.pageReady();
			Value cat = Value::object();
			cat.set("type", "catalogue");
			cat.set("doc", Model::catalogue());
			m_core.publish(cat);
			onReadyExtra();
			if(m_ready)
				m_ready();
			if(_message.isObject())
				m_core.result(_message, {}, {});
		}

		std::function<double()> m_nowMs;
		std::function<void()> m_ready;
		std::function<void(const Bytes&)> m_sysexTap;
		std::function<bool(const Value&)> m_filter;
		Core<Model> m_core;
		std::unique_ptr<Adapter> m_machine;
		LearnGestures m_learnGestures;
		LearnPresses m_learnPresses;
	};
}
