#pragma once

#include <algorithm>
#include "deskCapabilities.h"
#include "deskCommands.h"
#include "deskHistory.h"
#include "deskLifecycle.h"

#include "elektronData/json.h"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace deskCore
{
	using Value = elektronData::json::Value;
	using Bytes = std::vector<uint8_t>;

	// Where a document's observed value came from.
	enum class Source : uint8_t
	{
		None,
		Dump,		// a dump read back from the machine
		Memory,		// the machine's memory (the working kit that plays)
		Tracked		// what the adapter sent and saw (no read-back exists for it)
	};

	inline const char* sourceName(const Source _s)
	{
		switch(_s)
		{
		case Source::Dump: return "dump";
		case Source::Memory: return "memory";
		case Source::Tracked: return "tracked";
		default: return "none";
		}
	}

	// One document's state (P6): what the machine was last seen to hold, and what was
	// submitted and not yet seen. The page is shown pending ? pending : observed.
	template<typename Doc>
	struct DocState
	{
		std::optional<Doc> observed;
		std::optional<Doc> pending;
		Source source = Source::None;

		const Doc* view() const { return pending ? &*pending : observed ? &*observed : nullptr; }
	};

	// A question for the user before something is lost (P6: one protocol). The core publishes it as
	// {"type":"ask","ask":what,"also":[...],"message","confirm","command": the command to resend,
	// ...details}; the page's answer is that command with force. Force answers every question the
	// command raises, so a command that loses two things asks one question naming both (withAsk).
	// An alternative is another way to go on: its commands first, then the command with force
	// ("Save and load": saveKit, then kitLoad with force). Published as
	// "alternatives":[{"label","first":[commands]}].
	struct AskAlternative
	{
		std::string label;
		std::vector<Value> first;
	};
	struct Ask
	{
		std::string what;		// its name ("discardKit", "overwriteSlot", ...)
		std::string message;	// the question, may carry <b>..</b>
		std::string confirm;	// the words on the button that goes on
		Value details = Value::object();
		std::vector<std::string> also;	// the other questions this one answers too
		std::vector<AskAlternative> alternatives;
	};

	// What an adapter answers a command or a delivery with.
	struct Outcome
	{
		std::vector<std::string> errors;	// non-empty: refused
		std::string note;					// one line for the user
		std::optional<Ask> ask;				// a question for the user: nothing was done
	};

	// What a command means to the machine beyond its changes (the model's Intent, e.g. the MD's Control
	// All gesture): review() reads it from the command, the core hands it to submit() with each change
	// of that command. A model without one has none (std::monostate); undo and redo carry none.
	template<typename Model, typename = void>
	struct IntentOf
	{
		using type = std::monostate;
	};
	template<typename Model>
	struct IntentOf<Model, std::void_t<typename Model::Intent>>
	{
		using type = typename Model::Intent;
	};

	// review()'s answer: the outcome (refuse, ask, or go on) and the intent the changes are delivered with.
	template<typename Intent>
	struct Reviewed
	{
		Outcome outcome;
		Intent intent{};

		Reviewed(Outcome _outcome = {}, Intent _intent = {}) : outcome(std::move(_outcome)), intent(std::move(_intent)) {}
	};

	// _o with _next's question joined to its own (the first names the ask and its button; the
	// messages are both shown). Errors and notes of _next are kept too.
	inline Outcome withAsk(Outcome _o, const Outcome& _next)
	{
		_o.errors.insert(_o.errors.end(), _next.errors.begin(), _next.errors.end());
		if(!_next.note.empty())
			_o.note += (_o.note.empty() ? "" : ". ") + _next.note;
		if(!_next.ask)
			return _o;
		if(!_o.ask)
		{
			_o.ask = _next.ask;
			return _o;
		}
		auto& a = *_o.ask;
		const auto& b = *_next.ask;
		if(a.what != b.what && std::find(a.also.begin(), a.also.end(), b.what) == a.also.end())
			a.also.push_back(b.what);
		if(a.message.find(b.message) == std::string::npos)
			a.message += "<br>" + b.message;
		if(b.details.isObject())
			for(const auto& [k, v] : b.details.asObject())
				if(!a.details.find(k))
					a.details.set(k, v);
		for(const auto& alt : b.alternatives)
			if(std::none_of(a.alternatives.begin(), a.alternatives.end(), [&](const AskAlternative& _x) { return _x.label == alt.label; }))
				a.alternatives.push_back(alt);
		return _o;
	}

	inline Value askMessage(const Ask& _ask, const Value& _command)
	{
		Value m = Value::object();
		m.set("type", "ask");
		m.set("ask", _ask.what);
		if(!_ask.also.empty())
		{
			Value also = Value::array();
			for(const auto& w : _ask.also)
				also.push(w);
			m.set("also", std::move(also));
		}
		m.set("message", _ask.message);
		m.set("confirm", _ask.confirm);
		if(!_ask.alternatives.empty())
		{
			Value alts = Value::array();
			for(const auto& alt : _ask.alternatives)
			{
				Value a = Value::object();
				a.set("label", alt.label);
				Value first = Value::array();
				for(const auto& c : alt.first)
					first.push(c);
				a.set("first", std::move(first));
				alts.push(std::move(a));
			}
			m.set("alternatives", std::move(alts));
		}
		Value command = Value::object();
		for(const auto& [k, v] : _command.asObject())
			if(k != "id" && k != "force")
				command.set(k, v);
		m.set("command", std::move(command));
		if(_ask.details.isObject())
			for(const auto& [k, v] : _ask.details.asObject())
				m.put(k, v);
		return m;
	}

	// What an adapter tells the core, drained after every call into it (no callbacks
	// cross the seam).
	template<typename Doc, typename Ref>
	struct Event
	{
		enum class Kind : uint8_t
		{
			Observed,	// the machine holds `doc`
			Forget,		// nothing is known about `ref` any more (it will be read again)
			Settled,	// a submitted change of `ref` is no longer in flight: ok with the value the machine now
						// holds (doc, when it is known), or failed with `message`
			Telemetry,	// the machine's playhead for the page ({"type":"telemetry", ...body})
			TakeIn,		// what was recorded last is read back (Machine::readTake)
			Reset		// the machine started over (a reboot, a restored project): nothing it held before is
						// known any more, and undo steps no longer apply to it
		};

		Kind kind = Kind::Telemetry;
		std::optional<Doc> doc;
		Source source = Source::None;
		Ref ref{};
		bool ok = true;
		std::string message;
		Value notice;

		static Event observed(Doc _doc, const Source _source)
		{
			Event e;
			e.kind = Kind::Observed;
			e.doc = std::move(_doc);
			e.source = _source;
			return e;
		}
		static Event forget(const Ref& _ref)
		{
			Event e;
			e.kind = Kind::Forget;
			e.ref = _ref;
			return e;
		}
		// The change reached the machine and it holds _doc now (a read-back, or what a live edit
		// sent when nothing reads it back: _source says which).
		static Event settledWith(Doc _doc, const Source _source, const Ref& _ref)
		{
			Event e;
			e.kind = Kind::Settled;
			e.ref = _ref;
			e.doc = std::move(_doc);
			e.source = _source;
			return e;
		}
		// The change did not reach the machine (refused, no read-back, the machine holds something
		// else): the view falls back to what was last observed.
		static Event failed(const Ref& _ref, std::string _message)
		{
			Event e;
			e.kind = Kind::Settled;
			e.ref = _ref;
			e.ok = false;
			e.message = std::move(_message);
			return e;
		}
		static Event telemetry(Value _body)
		{
			Event e;
			e.kind = Kind::Telemetry;
			e.notice = std::move(_body);
			return e;
		}
		static Event takeIn()
		{
			Event e;
			e.kind = Kind::TakeIn;
			return e;
		}
		static Event reset()
		{
			Event e;
			e.kind = Kind::Reset;
			return e;
		}
	};

	// The Machine adapter protocol (P6): the one seam between the engine-neutral core and
	// an engine (the emulated firmware, a machine over HW MIDI, our own engine later).
	// Everything that crosses it is a value: changes, commands and documents in, events,
	// the machine's state, its lifecycle and capabilities out. Model-specific facts
	// (telemetry, memory, host parameters) go to the model's own adapter base class.
	template<typename Model>
	class Machine
	{
	public:
		using Doc = typename Model::Document;
		using Ref = typename Model::Ref;
		using Change = typename Model::Change;
		using Documents = typename Model::Documents;
		using Context = typename Model::Context;
		using Ev = Event<Doc, Ref>;
		using Intent = typename IntentOf<Model>::type;
		using Review = Reviewed<Intent>;

		virtual ~Machine() = default;

		// Before a command's changes are delivered: refuse them (errors) or ask first (ask); and the
		// command's intent, which the core hands to submit() with each of its changes.
		virtual Review review(const Value& _command, const std::vector<Change>& _changes, const Documents& _view) = 0;
		// Deliver one change, with the intent review() gave its command (none for undo and redo). Errors
		// refuse it; nothing was sent then.
		virtual Outcome submit(const Change& _change, const Intent& _intent, const Documents& _view) = 0;
		// A machine-owned command (the command table's Owner::Machine).
		virtual Outcome command(const Value& _command, const Documents& _view) = 0;
		// Before a machine command runs: a question for the user (ask), or nothing. The core asks
		// unless the command carries force (the user's answer); the adapter never reads force.
		// The machine keeps a solo beside its mutes (our own engine): solo() hands it over, and a song row's mutes stay under it.
		// Else a solo is the page's, which mutes the other tracks.
		virtual bool solos() const { return false; }
		// _on: a solo holds; without _tracks it is on the other machine, and this one is silent. _mutes: the person's.
		virtual void solo(bool _on, const std::vector<int>& _tracks, const std::vector<int>& _mutes) { (void)_on; (void)_tracks; (void)_mutes; }
		virtual Outcome askFor(const Value& _command, const Documents& _view) { (void)_command; (void)_view; return {}; }
		// A command put something on the core's clipboard: an adapter whose machine keeps more of it than the document says
		// remembers that part here.
		virtual void copied(const Value& _command) { (void)_command; }
		// An edit that changed no document: that part may still differ.
		virtual void unchanged(const Value& _command, const Documents& _view) { (void)_command; (void)_view; }
		virtual void onSysex(const Bytes& _message) = 0;
		virtual void tick(double _nowMs, const Documents& _view) = 0;
		// The page (re)attached: ask the machine what it holds now.
		virtual void pageReady() {}
		// The machine that runs has another memory now (a +Drive snapshot): nothing known of it holds any more, all is read
		// again (the adapter's Reset event tells the core).
		virtual void memoryReplaced() {}

		virtual std::vector<Ev> drain() = 0;
		// A small object of what the adapter is doing, for the diagnostics line (not the page's).
		virtual Value status() const { return Value::object(); }
		// The machine document (the model's schema) without the core's parts.
		virtual Value state(const Documents& _view) const = 0;
		virtual Capabilities capabilities() const = 0;
		virtual Lifecycle lifecycle() const = 0;
		virtual Context context() const = 0;
		// Something is on the wire (the page's TX LED).
		virtual bool busy() const = 0;

		// B-019: a message of a file the person imports, to the machine as it is, after what was sent before it: the
		// firmware decides what it takes (a MIDI cable into the machine). _dump: a user-data dump, which goes the
		// adapter's way for dumps (the Monomachine's SYSEX RECV); anything else (a read-back's request) goes into
		// the stream. No document is pushed or settled: what the machine holds is read back by the caller.
		// "" = on its way; else why not.
		virtual std::string sendAsIs(const Bytes& _message, const bool _dump)
		{
			(void)_message; (void)_dump;
			return "This engine cannot send SysEx to the machine.";
		}
		// What the messages sent as they are wait for.
		struct AsIs
		{
			size_t queued = 0;		// messages not on the wire yet (the stream's queue, SYSEX RECV's)
			bool busy = false;		// something is still on its way, or the machine still reads or applies it
			std::string waitsFor;	// the person must act first (HW MIDI: open SYSEX RECV, press SEND); "" = nothing
			bool reads = false;		// the desk's own reads are queued or in flight: a waveform request waits for them (B-202)
		};
		virtual AsIs asIs() const { return {}; }
		// B-174: a document the person's import sent as it is and did not read back: what the editor holds of it may not
		// be the machine's any more. Read it again in the background, as a slot not known yet is read.
		virtual void reread(const Ref& _ref) { (void)_ref; }
		// The machine writes _ref by itself while it records: the take's number (never 0, a new one for each recording, not
		// one of the page's gestures), else 0. What it writes is read back, not submitted: the core makes one undo step of it.
		virtual uint64_t takeOf(const Ref& _ref) const { (void)_ref; return 0; }
		static constexpr uint64_t g_takes = deskCore::g_takes;	// where the takes' numbers begin
		// What the machine recorded into _ref since it was read last, as the steps it makes: each take's number and the
		// document after it, the oldest first.
		virtual std::vector<std::pair<uint64_t, Doc>> takes(const Ref& _ref, const Doc& _before, const Doc& _after)
		{
			(void)_before;
			return {{takeOf(_ref), _after}};
		}
		// A live recording runs that Undo can go into (our own engine): its number, else 0. Until it ends Undo and Redo keep
		// to what was made in it.
		virtual uint64_t recording() const { return 0; }
		// While recording() runs: the take these changes belong to when they are values turned, else 0.
		virtual uint64_t turnedTake(const std::vector<Change>& _changes, const Documents& _view) { (void)_changes; (void)_view; return 0; }
		// Before an Undo of what is being recorded: the last hits are read back. True: Event TakeIn says when they are in.
		virtual bool readTake() { return false; }
		// The changes submitted from now on until off are an Undo or a Redo: the machine records none of them.
		virtual void takingBack(const bool _on) { (void)_on; }
		// Where an Undo's changes are, when that is not what plays: " in F13".
		virtual std::string elsewhere(const std::vector<Change>& _changes) const { (void)_changes; return {}; }
		// B-045: a SysEx import is at work, or its slots are not read again yet: what the editor holds of a slot may not
		// be what the machine holds, so the adapter asks no question about edits it cannot tell from that.
		virtual void importing(const bool _on) { (void)_on; }

		// EXTRA EFFECTS, the person's setting: off, the editor shows and the machine plays what the original has. Nothing
		// that is hidden then leaves a document.
		void setExtras(const bool _on) { m_extras = _on; }
		bool extras() const { return m_extras; }
		// What the kit and the pattern that play hold of it, in words ("" nothing): the page says it while the setting is off.
		virtual std::string extrasUsed(const Documents& _view) const { (void)_view; return {}; }

	private:
		bool m_extras = true;
	};

	// The engine-neutral core (P6): documents as observed + pending, pure edits (the
	// model's apply), undo, the clipboard, and publishing the merged view. It knows
	// nothing about SysEx, keys, RAM or the wire.
	//
	// Model provides: Kind, Ref, Document (variant), Documents (the typed view apply
	// reads), Change {before, after, ref()}, Clipboard, Context, EditResult {changes,
	// errors, note, optional<Clipboard> clipboard}, and the static functions refOf, get,
	// set, erase, apply, setDocument, docMessage, lifecycleText, unsupported, clipboardDocument.
	template<typename Model>
	class Core
	{
	public:
		using Doc = typename Model::Document;
		using Ref = typename Model::Ref;
		using Change = typename Model::Change;
		using Documents = typename Model::Documents;
		using Clipboard = typename Model::Clipboard;
		using Adapter = Machine<Model>;
		using Ev = typename Adapter::Ev;

		explicit Core(std::function<void(const Value&)> _toPage) : m_toPage(std::move(_toPage)) {}

		void setMachine(Adapter* _machine)
		{
			m_machine = _machine;
			forgetAll();
		}

		void undo(const Value& _message) { m_trial = 0; undoRedo(false, _message); }
		void redo(const Value& _message) { m_trial = 0; undoRedo(true, _message); }

		// A trial (wave 8, the MD machine picker's audition): edits the page tries under one gesture g, kept or taken
		// back as a whole. trialBegin {g} opens it; trialEnd {g, keep} closes it: keep leaves the edits as one undo step,
		// otherwise that step is taken back, only while it is still the newest step and of the trial's gesture (a
		// refused edit recorded nothing, so nothing of the user's earlier work is undone). Any other step, an undo or
		// a redo ends the trial (kept). A trialEnd of another gesture changes nothing. A page that loads again (ready: a
		// reload, or a new editor window attaching after the old one closed mid-trial) takes an open trial back; detach
		// (only when the processor goes) does too.
		void trial(const Value& _message)
		{
			const auto* g = _message.find("g");
			const uint64_t gesture = g && g->isNumber() && g->asNumber() > 0 ? static_cast<uint64_t>(g->asNumber()) : 0;
			if(!gesture)
			{
				result(_message, {"g: a trial needs its gesture"}, {});
				return;
			}
			if(opOf(_message) == "trialBegin")
			{
				m_trial = gesture;
				result(_message, {}, {});
				return;
			}
			if(m_trial != gesture)
			{
				result(_message, {}, {});	// a stale end (another trial, or one already over): nothing
				return;
			}
			const bool undone = !flag(_message, "keep") && takeBackTrial();
			m_trial = 0;
			result(_message, {}, undone ? "Back as it was" : "");
		}
		uint64_t openTrial() const { return m_trial; }

		// B-130: a SysEx import or an empty reset overwrites documents without an edit. snapshot() copies the documents
		// of _refs the view holds now (before it starts: only the slots it touches), recordBulk() makes them one undo
		// step once it has written. Undo delivers them like any edit (each from what the page shows then), redo
		// delivers what undo replaced. A ref the view does not hold has no document to put back and is left out.
		using Snapshot = std::vector<Doc>;
		Snapshot snapshot(const std::vector<Ref>& _refs) const
		{
			Snapshot s;
			for(const auto& r : _refs)
				if(auto d = Model::get(m_view, r))
					s.push_back(std::move(*d));
			return s;
		}
		void recordBulk(const Snapshot& _before)
		{
			std::vector<Change> changes;
			for(const auto& d : _before)
				changes.push_back(Change{d, d});
			if(changes.empty())
				return;
			m_history.record(changes, 0);
			m_history.limitChanges(g_historyChanges);
			m_trial = 0;
		}
		// The most changes the undo list keeps in all (an empty reset is about 300).
		static constexpr size_t g_historyChanges = 1000;

		// A pure edit (the table's CoreOp::Edit).
		void edit(const Value& _message) { run(_message, Model::apply(m_view, _message, m_clipboard, context())); }
		// A whole document as the intent (CoreOp::Set): the pure transform "replace it with this
		// validated value".
		void set(const Value& _message) { run(_message, Model::setDocument(m_view, _message, context())); }

	private:
		typename Model::Context context() const { return m_machine ? m_machine->context() : typename Model::Context{}; }

		void run(const Value& _message, const typename Model::EditResult& r)
		{
			if(r.clipboard)
				m_clipboard = *r.clipboard;
			if(r.clipboard && r.errors.empty() && m_machine)
				m_machine->copied(_message);
			else if(r.changes.empty() && r.errors.empty() && m_machine)
				m_machine->unchanged(_message, m_view);
			if(!r.errors.empty() || r.changes.empty() || !m_machine)
			{
				result(_message, r.errors, r.note);
				return;
			}
			const auto review = m_machine->review(_message, r.changes, m_view);
			if(!review.outcome.errors.empty())
			{
				result(_message, review.outcome.errors, {});
				return;
			}
			if(review.outcome.ask && !forced(_message))
			{
				publish(askMessage(*review.outcome.ask, _message));
				result(_message, {}, {});
				return;
			}
			std::vector<std::string> errors;
			std::string note = r.note;
			const auto delivered = deliver(r.changes, review.intent, errors, note);
			const auto* g = _message.find("g");
			const uint64_t gesture = g && g->isNumber() && g->asNumber() > 0 ? static_cast<uint64_t>(g->asNumber()) : 0;
			const auto session = m_machine->recording();
			const auto turned = session && !(gesture && gesture == m_trial) ? m_machine->turnedTake(delivered, m_view) : 0;
			m_history.record(delivered, turned ? turned : gesture, session);
			if(!delivered.empty() && gesture != m_trial)
				m_trial = 0;
			result(_message, errors, note);
		}

	public:

		// A machine-owned command: the adapter's outcome becomes the page's result (and ask).
		void onMachineCommand(const Value& _message)
		{
			if(!m_machine)
				return;
			if(!forced(_message))
			{
				const auto a = m_machine->askFor(_message, m_view);
				if(a.ask || !a.errors.empty())
				{
					if(a.ask)
						publish(askMessage(*a.ask, _message));
					result(_message, a.errors, a.note);
					return;
				}
			}
			const auto o = m_machine->command(_message, m_view);
			pump();
			if(o.ask)
				publish(askMessage(*o.ask, _message));
			result(_message, o.errors, o.note);
		}

		// Everything the adapter reported since the last call.
		void pump()
		{
			if(!m_machine)
				return;
			bool takeIn = false;
			for(auto& e : m_machine->drain())
			{
				switch(e.kind)
				{
				case Ev::Kind::Observed:
				{
					const auto ref = Model::refOf(*e.doc);
					const Taken taken(*this, ref);
					auto& s = m_docs[ref];
					if(s.pending && *s.pending == *e.doc)
						s.pending.reset();
					s.observed = std::move(e.doc);
					s.source = e.source;
					changed(ref);
					break;
				}
				case Ev::Kind::Forget:
					m_docs.erase(e.ref);
					changed(e.ref);
					break;
				case Ev::Kind::Settled:
					if(e.doc)
					{
						const Taken taken(*this, e.ref);
						auto& s = m_docs[e.ref];
						s.observed = std::move(e.doc);
						s.source = e.source;
						s.pending.reset();
						changed(e.ref);
					}
					else if(const auto it = m_docs.find(e.ref); it != m_docs.end() && it->second.pending)
					{
						it->second.pending.reset();
						changed(e.ref);
					}
					if(!e.ok && !e.message.empty())
					{
						Value m = Value::object();
						m.set("type", "error");
						m.set("message", e.message);
						publish(m);
					}
					break;
				case Ev::Kind::TakeIn:
					takeIn = true;
					break;
				case Ev::Kind::Telemetry:
				{
					Value t = Value::object();
					t.set("type", "telemetry");
					if(e.notice.isObject())
						for(const auto& [k, v] : e.notice.asObject())
							t.set(k, v);
					publish(t);
					break;
				}
				case Ev::Kind::Reset:
				{
					startOver();
					break;
				}
				}
			}
			if(takeIn)
				for(const auto& [redo, message] : std::exchange(m_heldBack, {}))
					takeBack(redo, message);
		}

		// The page (re)attached: everything once more.
		void pageReady()
		{
			if(m_trial)
				takeBackTrial();
			m_trial = 0;
			m_pageReady = true;
			m_pageSeen = true;
			for(const auto& [ref, s] : m_docs)
				m_dirty.insert(ref);
			m_lastMachine.reset();
			if(m_machine)
				m_machine->pageReady();
		}

		void detach()
		{
			if(m_trial)
				takeBackTrial();
			m_trial = 0;
			m_pageReady = false;
		}

		// One ordered outbox (P6): the documents that changed and the machine document when its value
		// changed, then every other message since the last flush in the order it happened (results,
		// asks, telemetry, errors). A page that gets a result already has the documents it refers to.
		void flush()
		{
			auto out = std::move(m_out);
			m_out.clear();
			if(!m_pageReady)
				return;
			publishDocuments();
			for(const auto& m : out)
				send(m);
		}

		// Something waits for the next flush: a message or a changed document. The machine document is not among
		// them: only flush() finds out whether it changed, by making it.
		bool waiting() const { return !m_out.empty() || !m_dirty.empty(); }

	private:
		void publishDocuments()
		{
			if(!m_pageReady || !m_machine)
				return;
			for(const auto& ref : m_dirty)
			{
				const auto it = m_docs.find(ref);
				if(it == m_docs.end() || !it->second.view())
					continue;
				send(Model::docMessage(ref, *it->second.view(), it->second.pending.has_value(), it->second.source));
			}
			m_dirty.clear();
			auto doc = machineDocument();
			if(m_lastMachine && *m_lastMachine == doc)
				return;
			m_lastMachine = doc;
			Value m = Value::object();
			m.set("type", "machine");
			m.set("doc", std::move(doc));
			send(m);
		}

	public:

		// The machine document: the adapter's state plus the core's parts.
		Value machineDocument() const
		{
			auto doc = m_machine->state(m_view);
			// The page protocol's version (DESIGN-REVIEW-2026-10-02 finding 15): what a page reads first.
			doc.set("contract", Model::contractVersion);
			Value history = Value::object();
			history.set("undo", m_history.canUndo());
			history.set("redo", m_history.canRedo());
			history.set("undoCount", static_cast<int>(m_history.size()));
			history.set("redoCount", static_cast<int>(m_history.redoSize()));
			if(const auto session = m_machine->recording())
				history.set("take", static_cast<int>(m_history.inSession(session)));
			doc.set("history", std::move(history));
			const auto lc = m_machine->lifecycle();
			doc.set("lifecycle", lifecycleName(lc));
			doc.set("input", takesInput(lc));
			doc.set("midi", takesMidi(lc));
			doc.set("lifecycleText", Model::lifecycleText(lc));
			// What the engine can do, and what the editor does not do yet on any engine (the model's).
			auto caps = m_machine->capabilities();
			for(const auto& u : Model::unsupported())
				caps.set(u.name, false, u.reason);
			caps.values.emplace_back("extras", m_machine->extras() ? "on" : "off");
			if(!m_machine->extras())
				if(const auto used = m_machine->extrasUsed(m_view); !used.empty())
					caps.values.emplace_back("extrasUsed", used);
			doc.set("capabilities", caps.toJson());
			Value engines = Value::array();
			for(const auto& e : m_engines)
				engines.push(e.toJson());
			doc.set("engines", std::move(engines));
			if(const auto clip = Model::clipboardDocument(m_clipboard))
				doc.set("clipboard", *clip);
			return doc;
		}

		// A command's result: published by the next flush, after the documents it changed.
		void result(const Value& _message, const std::vector<std::string>& _errors, const std::string& _note)
		{
			publish(resultMessage(_message, _errors, _note));
		}

		// A message for the page, in order, at the next flush.
		void publish(Value _message)
		{
			if(m_pageReady)
				m_out.push_back(std::move(_message));
		}
		// A message that goes before everything queued (a reset: the page starts over).

		// The machine started over (or another engine took its place): the page is told at once, and
		// what was queued from before goes, except what answers the page's commands: results and
		// the questions they came with (they follow the reset, in order). Nothing known is kept.
		void startOver()
		{
			Value reset = Value::object();
			reset.set("type", "reset");
			send(reset);
			std::vector<Value> kept;
			for(auto& m : m_out)
				if(const auto* t = m.find("type"); t && t->isString() && (t->asString() == "result" || t->asString() == "ask"))
					kept.push_back(std::move(m));
			m_out = std::move(kept);
			forgetAll();
			if(m_onStartOver)
				m_onStartOver();
		}
		// What the model holds beside the core's documents (and the page drops on a reset too) is forgotten
		// here, so it reaches the page again (mdDesk: the samples).
		void setOnStartOver(std::function<void()> _onStartOver) { m_onStartOver = std::move(_onStartOver); }

		// The engine map's entries, for the page's engine menu (machine.engines).
		void setEngines(std::vector<EngineChoice> _engines) { m_engines = std::move(_engines); }

		const Documents& view() const { return m_view; }
		const std::map<Ref, DocState<Doc>>& docs() const { return m_docs; }
		const DocState<Doc>* state(const Ref& _ref) const
		{
			const auto it = m_docs.find(_ref);
			return it == m_docs.end() ? nullptr : &it->second;
		}
		const History<Change>& history() const { return m_history; }
		const Clipboard& clipboard() const { return m_clipboard; }
		// The one page fact: a page is attached and has said ready (documents go out), and a page
		// has been up at least once (the machine is polled and read from then on).
		bool pageReadyNow() const { return m_pageReady; }
		bool pageSeen() const { return m_pageSeen; }
		bool anyPending() const
		{
			for(const auto& [ref, s] : m_docs)
				if(s.pending)
					return true;
			return false;
		}

	private:
		// What the machine recorded into _ref (Machine::takeOf): the difference between what the page showed before a
		// read-back and after it, recorded when the read-back is in.
		class Taken
		{
		public:
			Taken(Core& _core, const Ref& _ref) : m_core(_core), m_ref(_ref), m_take(_core.m_machine->takeOf(_ref))
			{
				if(m_take)
					m_before = Model::get(_core.m_view, _ref);
			}
			~Taken()
			{
				if(!m_before)
					return;
				auto after = Model::get(m_core.m_view, m_ref);
				if(!after || *after == *m_before)
					return;
				m_core.m_trial = 0;
				for(auto& [take, doc] : m_core.m_machine->takes(m_ref, *m_before, *after))
				{
					if(doc == *m_before)
						continue;
					m_core.m_history.recordTake(Change{std::move(*m_before), doc}, take, m_core.m_machine->recording());
					m_before = std::move(doc);
				}
			}
			Taken(const Taken&) = delete;
			Taken& operator=(const Taken&) = delete;

		private:
			Core& m_core;
			Ref m_ref;
			uint64_t m_take;
			std::optional<Doc> m_before;
		};

		std::vector<Change> deliver(const std::vector<Change>& _changes, const typename Adapter::Intent& _intent,
			std::vector<std::string>& _errors, std::string& _note)
		{
			std::vector<Change> delivered;
			for(const auto& c : _changes)
			{
				if(c.before == c.after)
					continue;	// the page shows it already (an undo of something the machine already undid)
				const auto o = m_machine->submit(c, _intent, m_view);
				if(!o.errors.empty())
				{
					_errors.insert(_errors.end(), o.errors.begin(), o.errors.end());
					pump();
					continue;
				}
				if(!o.note.empty())
					_note += (_note.empty() ? "" : ". ") + o.note;
				const auto ref = c.ref();
				m_docs[ref].pending = c.after;
				changed(ref);
				delivered.push_back(c);
				pump();
			}
			return delivered;
		}

		// The open trial's step back (Core::trial), when it is the newest step; true when it was taken back. It leaves
		// nothing to redo.
		bool takeBackTrial()
		{
			if(!m_trial || m_history.lastGesture() != m_trial || !m_machine)
				return false;
			auto changes = m_history.next(History<Change>::Direction::Undo);
			if(!changes)
				return false;
			for(auto& c : *changes)
				if(auto now = Model::get(m_view, c.ref()))
					c.before = *now;
			std::vector<std::string> errors;
			std::string note;
			m_history.done(History<Change>::Direction::Undo, deliver(*changes, typename Adapter::Intent{}, errors, note));
			m_history.dropRedo();
			return true;
		}

		// Undo and redo deliver like any edit: from what the page shows now (each change's `before`
		// is the current view), and only what was delivered is recorded.
		// While a live recording runs that they can go into, they wait for its last hits, and stay inside it.
		void undoRedo(const bool _redo, const Value& _message)
		{
			if(!m_heldBack.empty() || (m_machine && m_machine->readTake()))
			{
				m_heldBack.push_back({_redo, _message});
				return;
			}
			takeBack(_redo, _message);
		}

		void takeBack(const bool _redo, const Value& _message)
		{
			const auto d = _redo ? History<Change>::Direction::Redo : History<Change>::Direction::Undo;
			auto changes = m_history.next(d);
			const auto session = m_machine ? m_machine->recording() : 0;
			if(session && m_history.session(d) != session)
			{
				result(_message, {}, _redo ? "Nothing to redo in this take" : "Nothing more in this take");
				return;
			}
			if(!changes)
			{
				result(_message, {_redo ? "Nothing to redo" : "Nothing to undo"}, {});
				return;
			}
			for(auto& c : *changes)
				if(auto now = Model::get(m_view, c.ref()))
					c.before = *now;
			std::vector<std::string> errors;
			std::string note = _redo ? "Redo" : "Undo";
			const auto in = m_machine->elsewhere(*changes);
			note += in;
			if(session && m_history.ofTake(d))
				note = (_redo ? "Done again" : "Undone") + in + ": recording";
			// refused while the machine still records it: the step stays for when it has stopped
			const bool recording = std::any_of(changes->begin(), changes->end(), [&](const Change& _c) { return m_machine->takeOf(_c.ref()) != 0; });
			m_machine->takingBack(true);
			const auto delivered = deliver(*changes, typename Adapter::Intent{}, errors, note);
			m_machine->takingBack(false);
			if(recording && !session && delivered.empty() && !errors.empty())
			{
				errors.clear();
				note = _redo ? "Stop recording, then Redo" : "Stop recording, then Undo";
			}
			else if(!recording || !delivered.empty() || errors.empty())
				m_history.done(d, delivered);
			// a part of the step that can't go back any more (a live edit of a kit that plays no longer) is no failure when
			// the rest went: the note says it
			if(!delivered.empty())
			{
				for(const auto& e : errors)
					note += ". " + e;
				errors.clear();
			}
			result(_message, errors, note);
		}

		void send(const Value& _message)
		{
			if(m_pageReady && m_toPage)
				m_toPage(_message);
		}

		// a flag argument as true or as a nonzero number
		static bool flag(const Value& _message, const char* _name)
		{
			const auto* f = _message.find(_name);
			return f && ((f->isBool() && f->asBool()) || (f->isNumber() && f->asNumber() != 0));
		}
		static bool forced(const Value& _message) { return flag(_message, "force"); }

		void changed(const Ref& _ref)
		{
			const auto it = m_docs.find(_ref);
			const auto* v = it == m_docs.end() ? nullptr : it->second.view();
			if(v)
				Model::set(m_view, *v);
			else
				Model::erase(m_view, _ref);
			m_dirty.insert(_ref);
		}

		void forgetAll()
		{
			m_docs.clear();
			m_view = {};
			m_dirty.clear();
			m_history.clear();
			for(const auto& [redo, message] : std::exchange(m_heldBack, {}))
				result(message, {redo ? "Nothing to redo" : "Nothing to undo"}, {});
			m_trial = 0;
			m_lastMachine.reset();
		}

		std::function<void(const Value&)> m_toPage;
		Adapter* m_machine = nullptr;
		std::map<Ref, DocState<Doc>> m_docs;
		Documents m_view;
		History<Change> m_history;
		std::vector<std::pair<bool, Value>> m_heldBack;		// Undo (false) and Redo that wait for the last hits (Machine::readTake)
		uint64_t m_trial = 0;		// the open trial's gesture (Core::trial), 0: none
		Clipboard m_clipboard;
		std::set<Ref> m_dirty;
		std::optional<Value> m_lastMachine;		// the machine document last published
		bool m_pageReady = false;
		bool m_pageSeen = false;
		std::vector<EngineChoice> m_engines;
		std::vector<Value> m_out;		// messages waiting for the flush, in order
		std::function<void()> m_onStartOver;
	};
}
