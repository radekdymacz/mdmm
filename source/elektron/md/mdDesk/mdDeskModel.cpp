#include "mdDeskModel.h"

#include "deskCore/deskKinds.h"
#include "deskCore/deskSounds.h"
#include "deskCore/deskStarters.h"

#include "elektronData/mdJson.h"
#include "elektronData/mdMachines.h"
#include "elektronData/mdNames.h"
#include "elektronData/mdSamples.h"
#include "elektronData/mdValidate.h"

namespace mdDesk
{
	namespace ed = elektronData;
	using ed::json::Value;

	namespace
	{
		template<typename T>
		std::optional<Document> parsed(std::optional<T> _v, std::vector<std::string>& _errors)
		{
			if(!_v)
				return {};
			auto problems = ed::validate(*_v);
			if(!problems.empty())
			{
				_errors.insert(_errors.end(), problems.begin(), problems.end());
				return {};
			}
			return Document(*_v);
		}

		int ownSlot(const Document&, const int _refSlot) { return _refSlot; }
	}

	// The Machinedrum's document kinds, once (P6): names, counts, dump sizes (DIN timeouts), JSON.
	const std::vector<deskCore::KindSpec<MdModel>>& MdModel::kinds()
	{
		static const std::vector<deskCore::KindSpec<MdModel>> k{
			{DocKind::Pattern, "pattern", 128, 5410, true,
				[](const Document& _d) { return ed::patternToJson(std::get<ed::MdPattern>(_d)); },
				[](const Value& _v, std::vector<std::string>& _e, const Context&) { return parsed(ed::patternFromJson(_v, _e), _e); },
				ownSlot},
			{DocKind::Kit, "kit", 64, 1233, true,
				[](const Document& _d) { return ed::kitToJson(std::get<ed::MdKit>(_d)); },
				[](const Value& _v, std::vector<std::string>& _e, const Context&) { return parsed(ed::kitFromJson(_v, _e), _e); },
				ownSlot},
			{DocKind::Song, "song", 32, 3100, true,
				[](const Document& _d) { return ed::songToJson(std::get<ed::MdSong>(_d)); },
				[](const Value& _v, std::vector<std::string>& _e, const Context&) { return parsed(ed::songFromJson(_v, _e), _e); },
				ownSlot},
			{DocKind::Global, "global", 8, 197, true,
				[](const Document& _d) { return ed::globalToJson(std::get<ed::MdGlobal>(_d)); },
				[](const Value& _v, std::vector<std::string>& _e, const Context&) { return parsed(ed::globalFromJson(_v, _e), _e); },
				ownSlot},
			// The kit that plays: one identity; its doc message names the kit it was loaded from. It
			// comes from memory (or its slot's dump), never by a request of its own.
			{DocKind::WorkingKit, "workingKit", 1, 0, false,
				[](const Document& _d) { return ed::kitToJson(std::get<WorkingKit>(_d).kit); },
				[](const Value& _v, std::vector<std::string>& _e, const Context& _c) -> std::optional<Document>
				{
					auto k = parsed(ed::kitFromJson(_v, _e), _e);
					if(!k)
						return {};
					const auto& kit = std::get<ed::MdKit>(*k);
					if(!_c.currentKit || kit.position != *_c.currentKit)
					{
						_e.emplace_back("set: the working kit is the kit that plays");
						return {};
					}
					return Document(WorkingKit{kit});
				},
				[](const Document& _d, int) { return static_cast<int>(std::get<WorkingKit>(_d).kit.position); }},
		};
		return k;
	}

	const char* kindName(const DocKind _k)
	{
		const auto* s = deskCore::kindSpec<MdModel>(_k);
		return s ? s->name : "";
	}

	std::optional<DocKind> kindFromName(const std::string& _name)
	{
		const auto* s = deskCore::kindSpec<MdModel>(_name);
		return s ? std::optional<DocKind>(s->kind) : std::nullopt;
	}

	Value documentToJson(const Document& _doc)
	{
		const auto* s = deskCore::kindSpec<MdModel>(refOf(_doc).kind);
		return s ? s->toJson(_doc) : Value();
	}

	void MdModel::erase(Documents& _docs, const Ref& _ref)
	{
		switch(_ref.kind)
		{
		case DocKind::Pattern: _docs.patterns.erase(_ref.slot); break;
		case DocKind::Kit: _docs.kits.erase(_ref.slot); break;
		case DocKind::Song: _docs.songs.erase(_ref.slot); break;
		case DocKind::Global:
			if(_docs.global && _docs.global->position == _ref.slot)
				_docs.global.reset();
			break;
		case DocKind::WorkingKit: _docs.working.reset(); break;
		}
	}

	MdModel::EditResult MdModel::apply(const Documents& _docs, const Value& _command, const Clipboard& _clip, const Context& _context)
	{
		return mdDesk::apply(_docs, _command, _clip, _context);
	}

	MdModel::EditResult MdModel::setDocument(const Documents& _docs, const Value& _command, const Context& _context)
	{
		return deskCore::setDocument<MdModel>(_docs, _command, _context);
	}

	Value MdModel::docMessage(const Ref& _ref, const Document& _doc, const bool _pending, const deskCore::Source _source)
	{
		return deskCore::docMessage<MdModel>(_ref, _doc, _pending, _source);
	}

	std::optional<Value> MdModel::clipboardDocument(const Clipboard& _clip)
	{
		Value c = Value::object();
		c.set("steps", _clip.steps.has_value());
		Value size = Value::object();
		if(_clip.steps)
		{
			size.set("tracks", static_cast<int>(_clip.steps->rows.size()));
			size.set("length", static_cast<int>(_clip.steps->length));
		}
		c.set("stepsSize", _clip.steps ? size : Value());
		c.set("sound", _clip.sound.has_value());
		c.set("songRow", _clip.songRow.has_value());
		c.set("kit", _clip.kit ? Value(static_cast<int>(_clip.kit->position)) : Value());
		c.set("pattern", _clip.pattern ? Value(static_cast<int>(_clip.pattern->position)) : Value());
		c.set("song", _clip.song ? Value(static_cast<int>(_clip.song->position)) : Value());
		// COPY what: the track and the parts it copied, with what they hold (the paste dialog's numbers)
		Value track;
		if(_clip.track)
		{
			const auto& v = _clip.track->values;
			const auto bits = [](uint64_t _b) { int n = 0; for(; _b; _b &= _b - 1) ++n; return n; };
			int locks = 0;
			for(const auto& [param, steps] : v.locks)
				locks += static_cast<int>(steps.size());
			track = Value::object();
			track.set("t", _clip.track->t);
			track.set("what", deskCore::trackParts::names(_clip.track->what, trackParts()));
			Value counts = Value::object();
			counts.set("trigs", bits(v.trigs));
			counts.set("accent", bits(v.accent));
			counts.set("swing", bits(v.swing));
			counts.set("slide", bits(v.slide));
			counts.set("locks", locks);
			track.set("counts", std::move(counts));
		}
		c.set("track", std::move(track));
		c.set("global", _clip.global ? Value(static_cast<int>(_clip.global->position)) : Value());
		return c;
	}

	Value MdModel::catalogue()
	{
		Value machines = Value::array();
		const auto add = [&](const uint32_t _model, const std::string& _name, const ed::MdOs _os, const char* _only)
		{
			Value m = Value::object();
			m.set("model", static_cast<int>(_model));
			m.set("machine", _name);
			m.set("family", ed::mdMachineFamily(_model, _os));
			Value params = Value::array();
			for(const auto* p : ed::mdMachineParamNames(_model, _os))
				params.push(p && *p ? Value(p) : Value());
			m.set("params", std::move(params));
			// MD-033: the LCD's clips, i: parameters i and i + 1 depend on each other
			Value clips = Value::array();
			const auto bits = ed::mdMachineClips(_model, _os);
			for(int i = 0; i < 23; ++i)
				if(bits & (1u << i))
					clips.push(i);
			m.set("clips", std::move(clips));
			if(_only)
				m.set("os", _only);
			if(ed::mdMachineHasTonal(_model))
				m.set("tonal", true);
			machines.push(std::move(m));
		};
		for(uint32_t model = 0; model < 256; ++model)
		{
			const auto name = ed::mdMachineName(model);
			const auto nameX14 = ed::mdMachineName(model, ed::MdOs::X14);
			if(!name.empty())
				add(model, name, ed::MdOs::Os163, name == nameX14 ? nullptr : "1.63");
			if(nameX14 != name)
				add(model, nameX14, ed::MdOs::X14, "X.14");
		}
		const auto names = [](const auto& _list)
		{
			Value a = Value::array();
			for(const auto* n : _list)
				a.push(n);
			return a;
		};
		// The named values the page shows (elektronData/mdNames.h, one source).
		Value enums = Value::object();
		enums.set("tempoMultipliers", names(ed::g_mdTempoMultipliers));
		enums.set("masterFx", names(ed::g_mdMasterFx));
		enums.set("outputs", names(ed::g_mdOutputs));
		enums.set("lfoFields", names(ed::g_mdLfoFields));
		enums.set("lfoUpdates", names(ed::g_mdLfoUpdates));
		Value lfoParams = Value::object();
		for(const auto& p : ed::g_mdLfoParams)
			lfoParams.set(p.name, p.index);
		enums.set("lfoParams", std::move(lfoParams));
		Value doc = Value::object();
		doc.set("schema", "md-desk/machines");
		doc.set("version", 1);
		doc.set("machines", std::move(machines));
		doc.set("enums", std::move(enums));
		doc.set("slots", deskCore::slotCounts<MdModel>());
		doc.set("tracks", static_cast<int>(ed::MdKit::g_tracks));
		const auto soundValues = [](const deskCore::Sounds<ed::MdKit>::Sound& _s, const ed::MdKit& _k)
		{
			std::vector<uint8_t> v(_k.params[_s.track].begin(), _k.params[_s.track].end());
			v[17] = _s.volume;
			return v;
		};
		if(auto sounds = deskCore::Sounds<ed::MdKit>::list(soundValues); !sounds.asArray().empty())
			doc.set("sounds", std::move(sounds));
		if(auto starters = deskCore::Starters<ed::MdKit>::list(); !starters.asArray().empty())
			doc.set("starters", std::move(starters));
		return doc;
	}

	std::string MdModel::lifecycleText(const deskCore::Lifecycle _l)
	{
		using deskCore::Lifecycle;
		switch(_l)
		{
		case Lifecycle::Missing: return "No Machinedrum OS 1.63 firmware is running.";
		case Lifecycle::Unsupported: return "This firmware is not the Machinedrum OS 1.63 the editor knows.";
		case Lifecycle::Loading: return "The machine is being prepared. Editing starts when it is ready.";
		case Lifecycle::Booting: return "The machine is starting. Editing starts when it answers.";
		case Lifecycle::Animating: return "The machine is still starting: its start-up animation ignores keys. The editor takes input when it is over.";
		case Lifecycle::Ready: return "The machine takes input.";
		case Lifecycle::HwConnecting: return "Waiting for the Machinedrum to answer on the MIDI in and out.";
		case Lifecycle::HwLost: return "The Machinedrum has not answered for a while. Check the MIDI cables and that its SYSEX is on.";
		}
		return {};
	}

	// ---- the command table (MdModel::commands): every op the model knows, its owner, gate,
	// arguments; vocabulary only (which adapter function runs a machine command is the adapter's
	// own map; the plug-in's commands are deskHost's table) ----

	const CommandTable& MdModel::commands()
	{
		using deskCore::Arg;
		using deskCore::ArgType;
		using deskCore::Gate;
		using deskCore::CoreOp;
		using deskCore::Owner;
		constexpr auto P = static_cast<int>(DocKind::Pattern);
		constexpr auto K = static_cast<int>(DocKind::Kit);
		constexpr auto W = static_cast<int>(DocKind::WorkingKit);
		const auto list = [](const auto& _names) { return std::vector<const char*>(_names.begin(), _names.end()); };
		constexpr auto S = static_cast<int>(DocKind::Song);
		constexpr auto G = static_cast<int>(DocKind::Global);
		const auto slot = [](const char* _name, const DocKind _kind) { return deskCore::slotArg<MdModel>(_name, _kind); };
		const Arg p = slot("p", DocKind::Pattern);
		const Arg k = slot("k", DocKind::Kit);
		const Arg s = slot("s", DocKind::Song);
		const Arg t{"t", ArgType::Integer, 0, 15};
		const Arg rows{"n", ArgType::Integer, 1, 16, true};	// a block's tracks from t (a selection, steps x tracks)
		const Arg step{"s", ArgType::Integer, 0, 63};
		const Arg i24{"i", ArgType::Integer, 0, 23};
		const Arg v127{"v", ArgType::Integer, 0, 127};
		const Arg on{"on", ArgType::Bool, 0, 0, true};
		const Arg row{"i", ArgType::Integer, 0, 255};
		const Arg any{"v", ArgType::Any, 0, 0, true};
		const Arg what{"what", ArgType::Array};	// a track's parts by name (mdDesk::trackParts)
		const auto opt = [](Arg _a) { _a.optional = true; return _a; };
		static const CommandTable table({
			// ---- the core: documents ----
			{"ready", Owner::Core, Gate::None, -1, {}, "the page is up: everything is published once more", CoreOp::Ready},
			{"undo", Owner::Core, Gate::Input, -1, {}, "undo the last step (a drag is one step)", CoreOp::Undo},
			{"redo", Owner::Core, Gate::Input, -1, {}, "", CoreOp::Redo},
			{"trialBegin", Owner::Core, Gate::None, -1, {{"g", ArgType::Integer, 1, 9007199254740991.0}}, "a trial of edits under the gesture g (the machine picker's audition)", CoreOp::Trial},
			{"trialEnd", Owner::Core, Gate::None, -1, {{"g", ArgType::Integer, 1, 9007199254740991.0}, {"keep", ArgType::Bool, 0, 0, true}},
				"the trial g ends: kept, or its step taken back while it is the newest one", CoreOp::Trial},
			{"set", Owner::Core, Gate::Input, -1, {{"kind", ArgType::Text, 0, 0, false, deskCore::kindNames<MdModel>()}, {"doc", ArgType::Object}}, "a whole document as the intent", CoreOp::Set},
			{"trig", Owner::Core, Gate::Input, P, {p, t, step, on}, "a trig on or off (toggles without on)"},
			{"accent", Owner::Core, Gate::Input, P, {p, t, step, on}, "on: set or clear (a paint), else it toggles; the pattern-wide row while EDIT ALL is on"},
			{"slide", Owner::Core, Gate::Input, P, {p, t, step, on}, ""},
			{"swingStep", Owner::Core, Gate::Input, P, {p, t, step, on}, "a step on the swing row (its trig swings by the pattern's amount); on: set or clear, else it toggles"},
			{"markMode", Owner::Core, Gate::Input, P, {p, {"mark", ArgType::Text, 0, 0, false, {"accent", "slide", "swing"}}, {"all", ArgType::Bool}},
				"the pattern's EDIT ALL for accent, slide or swing: all = one row for every track, else each track's own (both rows are kept)"},
			{"lock", Owner::Core, Gate::Input, P, {p, t, i24, step, {"v", ArgType::IntegerOrNull, 0, 127}}, "a parameter lock; v null clears it"},
			{"clearLane", Owner::Core, Gate::Input, P, {p, t, i24}, ""},
			{"clearLocks", Owner::Core, Gate::Input, P, {p, t}, "every lock of a track (Alt + the lock lane's clear key)"},
			{"clearPattern", Owner::Core, Gate::Input, P, {p}, "every track's trigs, accents, slides and locks (Alt + CLR)"},
			{"steps", Owner::Core, Gate::Input, P, {p, {"rows", ArgType::Array}, {"from", ArgType::Integer, 0, 63, true}, {"to", ArgType::Integer, 1, 64, true}},
				"tracks' trigs in [from, to) become exactly these steps: rows [{t, on: [step...], acc?: [step...]}], 1-16 rows (the generators); a step turned off loses its locks"},
			{"rotate", Owner::Core, Gate::Input, P, {p, t, {"by", ArgType::Integer, -63, 63}}, "a track's trigs, marks and locks move by steps, wrapping at the length (Alt + arrows)"},
			{"doublePattern", Owner::Core, Gate::Input, P, {p}, "length x2, the new half a copy of the steps and locks (EXTENDED above 32)"},
			{"length", Owner::Core, Gate::Input, P, {p, {"v", ArgType::Integer, 1, 64}}, ""},
			{"totalLength", Owner::Core, Gate::Input, P, {p, {"v", ArgType::Integer, 16, 64}}, ""},
			{"speed", Owner::Core, Gate::Input, P, {p, {"v", ArgType::Text, 0, 0, false, list(ed::g_mdTempoMultipliers)}}, "the tempo multiplier"},
			{"swing", Owner::Core, Gate::Input, P, {p, {"v", ArgType::Integer, 50, 80}}, "percent"},
			{"accentAmount", Owner::Core, Gate::Input, P, {p, {"v", ArgType::Integer, 0, 15}}, ""},
			{"patternKit", Owner::Core, Gate::Input, P, {p, slot("v", DocKind::Kit)}, ""},
			{"clearSteps", Owner::Core, Gate::Input, P, {p, t, rows, {"from", ArgType::Integer, 0, 63}, {"to", ArgType::Integer, 1, 64}},
				"the steps [from, to) of tracks t to t + n - 1 (n 1 without it): trigs, marks and locks"},
			{"copySteps", Owner::Core, Gate::Input, P, {p, t, rows, {"from", ArgType::Integer, 0, 63}, {"to", ArgType::Integer, 1, 64}},
				"a block of steps (tracks t to t + n - 1, steps [from, to)) into the clipboard: trigs, accents, slides, swings, locks"},
			{"pasteSteps", Owner::Core, Gate::Input, P, {p, t, {"from", ArgType::Integer, 0, 63}},
				"the clipboard's block with its first step at from on track t; it stops at the pattern's length and track 16"},
			{"copyStepsTo", Owner::Core, Gate::Input, P, {p, t, rows, {"from", ArgType::Integer, 0, 63}, {"to", ArgType::Integer, 1, 64},
				{"at", ArgType::Integer, 0, 63}, {"dt", ArgType::Integer, 0, 15, true}},
				"a block of steps copied within the pattern to step at of track dt (its own track without dt), the clipboard untouched: duplicate, Alt-drag"},
			{"trackCopy", Owner::Core, Gate::Input, P, {opt(p), opt(k), t, what},
				"COPY what (the machine's SUPER COPY): the named parts of track t into the clipboard, over the whole track: trigs, accent, swing, slide,"
				" locks (pattern p) and sound, lfo (the kit that plays, k)", CoreOp::Edit, g_track},
			{"trackPaste", Owner::Core, Gate::Input, P, {opt(p), opt(k), {"to", ArgType::Array}, what},
				"PASTE what: the clipboard's named parts onto every track of to (tracks 0-15), one undo step", CoreOp::Edit, g_track},
			{"trackClear", Owner::Core, Gate::Input, P, {opt(p), opt(k), t, what},
				"CLEAR what (the machine's SUPER CLEAR): the named parts of track t: trigs (and their locks), accent, swing, slide, locks;"
				" sound to neutral values, the LFO to its start", CoreOp::Edit, g_track},
			{"patCopy", Owner::Core, Gate::Input, P, {p}, "the pattern chooser", CoreOp::Edit, g_library},
			{"patPaste", Owner::Core, Gate::Input, P, {p}, "", CoreOp::Edit, g_library},
			{"patCopyTo", Owner::Core, Gate::Input, P, {slot("from", DocKind::Pattern), slot("to", DocKind::Pattern)}, "drag-copy", CoreOp::Edit, g_library},
			{"patClear", Owner::Core, Gate::Input, P, {p}, "", CoreOp::Edit, g_library},
			{"param", Owner::Core, Gate::Input, W, {k, t, i24, v127}, "a kit parameter 0-23"},
			{"params", Owner::Core, Gate::Input, W, {k, {"values", ArgType::Array}}, "many kit parameters at once: values [[t, i 0-23, v 0-127]...] (sound mutation)"},
			{"level", Owner::Core, Gate::Input, W, {k, t, v127}, ""},
			{"machine", Owner::Core, Gate::Input, W, {k, t, {"model", ArgType::Integer, 0, 255}, {"keepFx", ArgType::Bool, 0, 0, true}}, ""},
			{"tonal", Owner::Core, Gate::Input, W, {k, t, {"on", ArgType::Bool}}, "X.14: the track's PTCH in quarter tones (EDIT KIT's TONAL)"},
			{"lfo", Owner::Core, Gate::Input, W, {k, t, {"field", ArgType::Text, 0, 0, false, list(ed::g_mdLfoFields)}, {"v", ArgType::Integer, 0, 23}}, "an LFO setting (shapes 6 to 10: X.14)"},
			{"group", Owner::Core, Gate::Input, W, {k, t, {"kind", ArgType::Text, 0, 0, false, {"mute", "trig"}}, {"target", ArgType::IntegerOrNull, 0, 15, true}}, "a mute or trig group"},
			{"masterFx", Owner::Core, Gate::Input, W, {k, {"fx", ArgType::Text, 0, 0, false, list(ed::g_mdMasterFx)}, {"i", ArgType::Integer, 0, 7}, v127}, ""},
			{"kitName", Owner::Core, Gate::Input, W, {k, {"name", ArgType::Text}}, "the kit that plays, live (0x55)"},
			{"copySound", Owner::Core, Gate::Input, W, {k, t}, ""},
			{"pasteSound", Owner::Core, Gate::Input, W, {k, t}, ""},
			{"soundPut", Owner::Core, Gate::Input, W, {k, t, {"n", ArgType::Integer, 0, 1023}},
				"a finished sound (catalogue.sounds, n: its place there) onto a track: machine and values in one edit; the track keeps its LEVEL"},
			{"clearSound", Owner::Core, Gate::Input, W, {k, t}, ""},
			{"revertTrack", Owner::Core, Gate::Input, W, {k, t}, "the Sound page's Revert track: the track's machine, values, level, LFO and relations as the kit's slot stores them"},
			{"tweak", Owner::Core, Gate::Input, W, {k, {"group", ArgType::Text, 0, 0, false, {"syn", "fx", "rt"}}, {"knob", ArgType::Integer, 0, 7},
				{"d", ArgType::Integer, -127, 127}, opt(t)}, "Control All (FUNCTION + a DATA ENTRY knob): that knob on every track, moved by d; t: the gesture's track"},
			{"kitCopy", Owner::Core, Gate::Input, K, {k}, "the kit library", CoreOp::Edit, g_library},
			{"kitPaste", Owner::Core, Gate::Input, K, {k}, "", CoreOp::Edit, g_library},
			{"kitCopyTo", Owner::Core, Gate::Input, K, {slot("from", DocKind::Kit), slot("to", DocKind::Kit), opt({"name", ArgType::Text})}, "with a name: the copy's own", CoreOp::Edit, g_library},
			{"kitClear", Owner::Core, Gate::Input, K, {k, opt({"name", ArgType::Text})}, "name: the emptied slot's own", CoreOp::Edit, g_library},
			{"kitRename", Owner::Core, Gate::Input, K, {k, {"name", ArgType::Text}}, "", CoreOp::Edit, g_library},
			{"kitStarter", Owner::Core, Gate::Input, K, {k, {"set", ArgType::Integer, 0, 63}, opt({"name", ArgType::Text})},
				"a sound set's kit (catalogue.starters) into a slot; name: the slot's name, else the set's", CoreOp::Edit, g_library},
			{"songCopy", Owner::Core, Gate::Input, S, {s}, "the song slots", CoreOp::Edit, g_library},
			{"songPaste", Owner::Core, Gate::Input, S, {s}, "", CoreOp::Edit, g_library},
			{"songCopyTo", Owner::Core, Gate::Input, S, {slot("from", DocKind::Song), slot("to", DocKind::Song), opt({"name", ArgType::Text})},
				"drag-copy; with a name: Save to... (the song, named, into another slot)", CoreOp::Edit, g_library},
			{"songClear", Owner::Core, Gate::Input, S, {s}, "", CoreOp::Edit, g_library},
			{"songRename", Owner::Core, Gate::Input, S, {s, {"name", ArgType::Text}}, "a song's name (16 characters)", CoreOp::Edit, g_library},
			{"rowSet", Owner::Core, Gate::Input, S, {s, row, {"row", ArgType::Object}}, "song rows"},
			{"rowInsert", Owner::Core, Gate::Input, S, {s, row, {"row", ArgType::Object, 0, 0, true}}, ""},
			{"rowDelete", Owner::Core, Gate::Input, S, {s, row}, ""},
			{"rowMove", Owner::Core, Gate::Input, S, {s, {"from", ArgType::Integer, 0, 255}, {"to", ArgType::Integer, 0, 255}}, ""},
			{"copyRow", Owner::Core, Gate::Input, S, {s, row}, ""},
			{"pasteRow", Owner::Core, Gate::Input, S, {s, row}, ""},
			{"route", Owner::Core, Gate::Input, G, {t, {"out", ArgType::Text, 0, 0, false, list(ed::g_mdOutputs)}}, "a track's output"},
			{"tempo", Owner::Core, Gate::Input, G, {{"bpm", ArgType::Number, 30, 300}}, ""},
			{"extended", Owner::Core, Gate::Input, G, {{"on", ArgType::Bool}}, "EXTENDED or CLASSIC"},
			{"globalSet", Owner::Core, Gate::Input, G, {{"field", ArgType::Text, 0, 0, false, list(ed::g_mdGlobalFields)}, opt(on), any, {"note", ArgType::Integer, 0, 127, true},
				{"target", ArgType::IntegerOrNull, 0, ed::MdGlobal::g_keymapStop, true}, {"input", ArgType::Integer, 0, 1, true},
				{"param", ArgType::Text, 0, 0, true, list(ed::g_mdTrigInParams)}},
				"a GLOBAL setting by name (keymap: note, target; trigIn: input 0 A 1 B, param, v; resetMap: Elektron's note map)"},
			{"globalReset", Owner::Core, Gate::Input, G, {}, "GLOBAL › Clear: the active global becomes the one the machine ships with (measured, mdDeskFirmwareTest factoryglobal)"},
			{"globalCopy", Owner::Core, Gate::Input, G, {slot("slot", DocKind::Global)}, "GLOBAL › Copy: the global into the clipboard", CoreOp::Edit, g_library},
			{"globalPaste", Owner::Core, Gate::Input, G, {slot("slot", DocKind::Global)}, "GLOBAL › Paste: the clipboard's global into this slot (its position kept)", CoreOp::Edit, g_library},
			// ---- the machine ----
			{"load", Owner::Machine, Gate::Midi, -1, {{"kind", ArgType::Text, 0, 0, false, deskCore::kindNames<MdModel>(true)}, {"slot", ArgType::Integer, 0, static_cast<double>(deskCore::maxLoadableSlots<MdModel>() - 1)}}, "read a document now"},
			{"select", Owner::Machine, Gate::Input, -1, {p, {"now", ArgType::Bool, 0, 0, true}},
				"LOAD PATTERN (queued while playing; now: STOP, LOAD, PLAY)"},
			{"saveKit", Owner::Machine, Gate::Input, -1, {}, "SAVE KIT to the current slot"},
			{"reloadKit", Owner::Machine, Gate::Input, -1, {}, "LOAD KIT of the current slot"},
			{"kitLoad", Owner::Machine, Gate::Input, -1, {k}, "LOAD KIT"},
			{"loadUndoKit", Owner::Machine, Gate::Input, -1, {}, "KIT > LOAD KIT > UNDO KIT with the panel's keys: the kit last lost to a LOAD KIT"
				" or an overwrite plays again, its own slot current, unsaved (MD-043, measured: gapProbesFirmwareTest w12undo)"},
			{"kitSaveAs", Owner::Machine, Gate::Input, -1, {k}, "SAVE KIT n"},
			{"record", Owner::Machine, Gate::Input, -1, {{"t", ArgType::Integer, 0, 15, true}, {"vel", ArgType::Integer, 1, 127, true}, {"pitch", ArgType::Integer, -48, 48, true}},
				"REC as on the machine; with t (and vel, pitch): from STOP, track t's TRIG key right behind it, the recording's first hit"},
			{"recTrig", Owner::Machine, Gate::Input, -1, {t}, "a TRIG key while recording"},
			{"liveErase", Owner::Machine, Gate::Input, -1, {t, {"on", ArgType::Bool}, opt({"i", ArgType::Integer, 0, 23})},
				"live recording: EXIT/NO and track t's TRIG key held (on) or let go; its trigs go as they play (manual p.40). With i: "
				"EXIT/NO and the DATA ENTRY knob of kit parameter i pressed instead; track t's locks of that parameter go as they play (manual p.48)"},
			{"noteOn", Owner::Machine, Gate::Input, -1, {t, {"vel", ArgType::Integer, 1, 127}, {"pitch", ArgType::Integer, -48, 48}},
				"the page's keyboard: play track t (its MAP EDITOR note), pitch semitones from its sound (ROM, RAM-P: a PTCH held while the key is down, not an edit)"},
			{"noteOff", Owner::Machine, Gate::Input, -1, {t, opt({"pitch", ArgType::Integer, -48, 48})}, "the key let go: track t's note (of that pitch), and what it held"},
			{"chain", Owner::Machine, Gate::Input, -1, {{"patterns", ArgType::Array}}, "BANK held + TRIG keys"},
			{"chainClear", Owner::Machine, Gate::Input, -1, {}, ""},
			{"globalSlot", Owner::Machine, Gate::Input, -1, {slot("slot", DocKind::Global)}, "the active GLOBAL slot"},
			{"selectSong", Owner::Machine, Gate::Input, -1, {s}, "LOAD SONG (stopped)"},
			{"saveSong", Owner::Machine, Gate::Input, -1, {opt(s)}, "SAVE SONG: the machine's song into its slot (the current one without s)"},
			{"reloadSong", Owner::Machine, Gate::Input, -1, {}, "stop, load, play"},
			{"sampleCancel", Owner::Machine, Gate::None, -1, {}, "stop the sample on its way to a ROM slot (SDS CANCEL); the file is chosen with chooseSample"},
			{"play", Owner::Machine, Gate::Input, -1, {}, ""},
			{"stop", Owner::Machine, Gate::Input, -1, {}, ""},
			{"seqMode", Owner::Machine, Gate::Input, -1, {{"song", ArgType::Bool}}, "PATTERN or SONG mode (SET STATUS 0x10), read back from the machine's status"},
			// wave 2 (doc/modern-ux/PROBES-manual-gaps.md P1, P5)
			{"pause", Owner::Machine, Gate::Input, -1, {}, "MIDI Stop: the machine holds its step (CTRL IN on)"},
			{"resume", Owner::Machine, Gate::Input, -1, {}, "MIDI Continue: it plays on from the step a pause held"},
			{"playFrom", Owner::Machine, Gate::Input, -1, {row}, "play the current song from row i: SONG mode, a Song Position Pointer (the steps of the rows before it), Continue"},
			{"panic", Owner::Machine, Gate::Input, -1, {}, "every voice off: the panel's STOP twice (no MIDI message silences the Machinedrum)"},
			{"nudge", Owner::Machine, Gate::Input, -1, {{"pct", ArgType::Integer, -10, 10}}, "the tempo pct % off while held, 0 = back (TEMPO, LEFT / RIGHT held); not stored, no undo step"},
			{"mute", Owner::Machine, Gate::Input, -1, {t, on}, ""},
			{"followHost", Owner::Machine, Gate::Input, -1, {{"project", ArgType::Bool, 0, 0, true}, {"start", ArgType::Bool, 0, 0, true}, {"sync", ArgType::Integer, 0, 3, true}},
				"in a DAW, or with Ableton Link on: the active GLOBAL follows the host's clock and transport, until the person sets the machine's own clock there (review 1, I-026); project: the plug-in's state came from a DAW project, whose global is kept as it is; start (Link): from now on, whatever it said before; sync (Link off): its clock settings back, +1 tempo external, +2 transport taken"},
			// ---- the editor's setup ----
			{"modSet", Owner::Setup, Gate::None, -1, {{"doc", ArgType::Object}}, "the app modulators (md-desk/modulators)"},
			{"knobs", Owner::Setup, Gate::None, -1, {{"ccs", ArgType::Array}}, "the eight knob rows' CCs"},
			{"soloSet", Owner::Setup, Gate::None, -1, {{"tracks", ArgType::Array}, {"mutes", ArgType::Array, 0, 0, true}, {"elsewhere", ArgType::Bool, 0, 0, true}},
				"the page's solo (the tracks soloed) and the mutes the person had before it, kept with the project; the plug-in says them again as {\"type\":\"solo\"}"},
			{"followSet", Owner::Setup, Gate::None, -1, {{"on", ArgType::Bool}},
				"I-003: the selected track follows the last track played from a MIDI controller (kept with the project; the plug-in says it again in the setup document as followPlayed)"},
			// ---- P9: the samples the desk read (the emulated machine's memory), the desk's own ----
			{"sampleName", Owner::Setup, Gate::None, -1, {{"slot", ArgType::Integer, 0, 47}, {"name", ArgType::Text}},
				"Rename a ROM slot (B-128): the name (0x73), then the slot's own sample again as SDS into the same slot, so the audio stays as it was; refused when the slot's audio cannot be read (a real machine)"},
			{"sampleWave", Owner::Setup, Gate::None, -1, {{"bank", ArgType::Text, 0, 0, false, {"rom", "ram"}}, {"slot", ArgType::Integer, 0, 47},
				{"bins", ArgType::Integer, 1, static_cast<double>(ed::g_mdSampleWaveMaxBins)}},
				"a slot's waveform at the width it is drawn at: {\"type\":\"sampleWave\"} with up to bins min, max pairs (16-bit)"},
			{"audition", Owner::Setup, Gate::None, -1, {{"bank", ArgType::Text, 0, 0, false, {"rom", "ram"}}, {"slot", ArgType::Integer, 0, 47}, opt({"values", ArgType::Array})},
				"play a slot's sample once from the start on the plug-in's own output (the emulator); another audition stops; values: as a track with these eight (PTCH DEC HOLD BRR STRT END RTRG RTIM) plays it, where the host can; {\"type\":\"audition\"} says when it plays and stops"},
			{"auditionStop", Owner::Setup, Gate::None, -1, {}, "stop the audition"},
			// ---- 0.9: the sample manager (doc/release/0.9/md-sample-manager.md) ----
			{"sampleCopy", Owner::Setup, Gate::None, -1, {{"bank", ArgType::Text, 0, 0, false, {"rom", "ram"}}, {"slot", ArgType::Integer, 0, 47}},
				"copy a slot's samples into the sample clipboard (the desk's own; a RAM take is copied as it is now); {\"type\":\"sampleHistory\"} says what it holds"},
			{"samplePaste", Owner::Setup, Gate::None, -1, {{"slot", ArgType::Integer, 0, 47}},
				"paste the sample clipboard into ROM slot slot: its samples and name sent as SDS (sampleLoad follows); a step to undo it when the slot held a sample"},
			{"ramToRom", Owner::Setup, Gate::None, -1, {{"ram", ArgType::Integer, 0, 3}, {"slot", ArgType::Integer, 0, 47}},
				"RAM to ROM copy: RAM slot ram as it is now, sent to ROM slot slot as SDS (the manual's FUNCTION + REC, FUNCTION + STOP; the other RAM slots stay)"},
			{"sampleUndo", Owner::Setup, Gate::None, -1, {}, "send back the sample the last paste, RAM to ROM copy, rename or load replaced (16 steps, no redo)"},
			{"sampleErase", Owner::Setup, Gate::None, -1, {{"slot", ArgType::Integer, 0, 47}}, "erase ROM slot slot from the machine's panel (SAMPLE MGR > ERASE, the screen checked at every key, the bank read back); {\"type\":\"sampleErase\"} says how it goes; a step to undo it"},
			{"sampleEraseAll", Owner::Setup, Gate::None, -1, {}, "erase every ROM slot from the machine's panel (SAMPLE MGR > ERASE > ALL); {\"type\":\"sampleErase\"} says how it goes; no undo"},
		});
		return table;
	}

	int MdModel::syncIn(const ed::MdGlobal& _global)
	{
		return (_global.syncFlags & ed::mdGlobalBits::g_tempoInExternal ? 1 : 0) | (_global.syncFlags & ed::mdGlobalBits::g_ctrlInOff ? 0 : 2);
	}

	ed::MdGlobal MdModel::withSyncIn(ed::MdGlobal _global, const int _sync)
	{
		using namespace ed::mdGlobalBits;
		_global.syncFlags = static_cast<uint8_t>((_global.syncFlags & ~(g_tempoInExternal | g_ctrlInOff))
			| (_sync & 1 ? g_tempoInExternal : 0) | (_sync & 2 ? 0 : g_ctrlInOff));
		return _global;
	}

	std::optional<ed::MdGlobal> MdModel::hostFollowing(const ed::MdGlobal& _global)
	{
		const auto g = withSyncIn(_global, 3);
		if(g.syncFlags == _global.syncFlags)
			return std::nullopt;
		return g;
	}
}
