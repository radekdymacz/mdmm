#pragma once

#include "deskCore/deskCommands.h"
#include "deskCore/deskEdits.h"
#include "deskCore/deskCore.h"

namespace deskCore
{
	template<typename Model> struct KindSpec;
}
#include "deskCore/deskHistory.h"
#include "deskCore/deskRef.h"

#include "elektronData/json.h"
#include "elektronData/mmGlobal.h"
#include "elektronData/mmKit.h"
#include "elektronData/mmPattern.h"
#include "elektronData/mmSong.h"

#include <array>
#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace mmDesk
{
	// The Monomachine model for deskCore::Core (P6): the same pipeline as the Machinedrum's.
	// Its page sends edit intents (DESIGN-UNIFY.md: every gesture, mmDeskEdit.cpp); a whole document
	// ({"op":"set","kind","doc","g"}; setDocument is the pure transform "replace it with this validated value") is
	// the intent of an import or a restore only; undo is the core's, one step per gesture (g).
	enum class Kind : uint8_t
	{
		Pattern,
		Kit,
		Song,
		Global,
		WorkingKit
	};

	using Ref = deskCore::Ref<Kind>;

	// The kit that plays, as its own document (P6): the machine's working copy of the kit it
	// loaded from slot kit.position. One identity (slot 0 of its kind); Kind::Kit documents are the
	// stored slots only.
	struct WorkingKit
	{
		elektronData::MmKit kit;

		bool operator==(const WorkingKit& _o) const { return kit == _o.kit; }
	};

	using Document = std::variant<elektronData::MmPattern, elektronData::MmKit, elektronData::MmSong, elektronData::MmGlobal,
		WorkingKit>;

	Ref refOf(const Document& _doc);
	const char* kindName(Kind _k);
	std::optional<Kind> kindFromName(const std::string& _name);
	elektronData::json::Value documentToJson(const Document& _doc);

	// Every document the desk shows: the stored kit slots, and the kit that plays as the working kit.
	struct Documents
	{
		std::map<uint8_t, elektronData::MmPattern> patterns;
		std::map<uint8_t, elektronData::MmKit> kits;		// stored slots
		std::map<uint8_t, elektronData::MmSong> songs;
		std::map<uint8_t, elektronData::MmGlobal> globals;
		std::optional<WorkingKit> working;

		// The working kit when it is the one loaded from slot _kit.
		const elektronData::MmKit* workingKitOf(const int _kit) const
		{
			return working && working->kit.position == _kit ? &working->kit : nullptr;
		}

		std::optional<Document> get(const Ref& _ref) const;
		void set(const Document& _doc);
		void erase(const Ref& _ref);
	};

	struct Change
	{
		// A kit change is a stored-slot dump; a working-kit change a live edit of the kit that plays.
		Document before;
		Document after;

		Ref ref() const { return refOf(after); }
	};

	// What a step of a track holds, as the page shows it (DESIGN-UNIFY.md 4.1, the step intent's value): empty, a
	// NOTE OFF, or a trig with its envelope trigs (a, f, l), its pitch or chord (notes, the base note first; none:
	// pitchless) and whether it carries the trig bit (an envelope-only step, TRIG SELECT, has none).
	struct StepValue
	{
		enum class Kind : uint8_t { Empty, Off, On };
		Kind kind = Kind::Empty;
		bool trig = true;
		bool a = false, f = false, l = false;
		std::vector<uint8_t> notes;

		bool operator==(const StepValue& _o) const
		{
			return kind == _o.kind && (kind != Kind::On || (trig == _o.trig && a == _o.a && f == _o.f && l == _o.l && notes == _o.notes));
		}
	};

	// What copy puts aside for paste: a block of steps (copySteps, pasteSteps), a track's sound (copySound, pasteSound), a
	// song row (copyRow, pasteRow), a stored kit or pattern (the library's kitCopy, patCopy). Values only; nothing
	// refers back.
	struct Clipboard
	{
		// A synth track's machine and its seven DATA pages (SYN AMP FLT EFX LF1-3).
		// A track's sound B with its level and BLEND's values (elektronData/mmLayers.h).
		struct Second
		{
			uint8_t machine = 0;
			uint8_t level = 0;
			std::array<std::array<uint8_t, 8>, 7> pages{};
			std::array<uint8_t, 8> values{};
			std::array<uint8_t, 6> texture{};

			bool operator==(const Second& _o) const
			{
				return machine == _o.machine && level == _o.level && pages == _o.pages && values == _o.values && texture == _o.texture;
			}
		};
		struct Sound
		{
			uint8_t machine = 0;
			std::array<std::array<uint8_t, 8>, 7> pages{};
			std::optional<Second> second;	// our own engine: the track's sound B

			bool operator==(const Sound& _o) const { return machine == _o.machine && pages == _o.pages && second == _o.second; }
		};
		// A block of steps (DESIGN-step-selection.md §7): `length` steps of one or more neighbouring tracks (a
		// selection, steps x tracks; a track page is a block of one row). Steps, slide bits and lock steps are
		// relative to the block's first step.
		struct Steps
		{
			struct Row
			{
				bool midi = false;								// a MIDI sequencer track's row (pastes onto MIDI tracks only)
				std::vector<StepValue> steps;					// the row's steps, from the block's first
				uint64_t slide = 0;								// bit = step from the first
				std::map<std::pair<uint8_t, uint8_t>, std::map<uint8_t, uint8_t>> locks;	// (page, param) -> step -> value

				bool operator==(const Row& _o) const { return midi == _o.midi && steps == _o.steps && slide == _o.slide && locks == _o.locks; }
			};
			size_t length = 0;
			std::vector<Row> rows;	// the block's tracks, top to bottom

			bool operator==(const Steps& _o) const { return length == _o.length && rows == _o.rows; }
		};
		// A track's parts (trackCopy: COPY what, the machine's SUPER COPY): its values over the whole track, of the
		// parts it copied (trackParts below).
		struct Track
		{
			bool midi = false;					// a MIDI sequencer track's (its parts paste onto MIDI tracks only)
			std::vector<StepValue> steps;		// the 64 steps
			uint64_t slide = 0, swing = 0;
			std::map<std::pair<uint8_t, uint8_t>, std::map<uint8_t, uint8_t>> locks;	// (page, param) -> step -> value
			uint8_t arpPlayOjmp = 0, arpMode = 0, arpRange = 0, arpSpeed = 0, arpTrigs = 0, arpLength = 0;
			std::array<uint8_t, 16> arpSteps{};
			int8_t transpose = 0;
			uint8_t scale = 0, key = 0;
			Sound sound;

			bool operator==(const Track& _o) const
			{
				return midi == _o.midi && steps == _o.steps && slide == _o.slide && swing == _o.swing && locks == _o.locks
					&& arpPlayOjmp == _o.arpPlayOjmp && arpMode == _o.arpMode && arpRange == _o.arpRange && arpSpeed == _o.arpSpeed
					&& arpTrigs == _o.arpTrigs && arpLength == _o.arpLength && arpSteps == _o.arpSteps && transpose == _o.transpose
					&& scale == _o.scale && key == _o.key && sound == _o.sound;
			}
		};
		std::optional<Steps> steps;
		std::optional<Sound> sound;
		std::optional<deskCore::trackParts::Clip<Track>> track;
		std::optional<elektronData::json::Value> songRow;	// a contract row
		std::optional<elektronData::MmKit> kit;				// the kit library
		std::optional<elektronData::MmPattern> pattern;		// the pattern library
		std::optional<elektronData::MmSong> song;			// the song slots (0.6)
		std::optional<elektronData::MmGlobal> global;		// the GLOBAL page's Copy (0.6)

		bool operator==(const Clipboard& _o) const
		{
			return steps == _o.steps && sound == _o.sound && track == _o.track && songRow == _o.songRow && kit == _o.kit
				&& pattern == _o.pattern && song == _o.song && global == _o.global;
		}
	};

	// The parts of a track COPY / PASTE / CLEAR what names (trackCopy, trackPaste, trackClear; deskCore/deskEdits.h
	// trackParts), in the order the page shows them: the pattern's notes (trigs, envelope trigs, NOTE OFFs, pitches),
	// melody (the pitches alone, onto the trigs that are there), slide, swing, locks, arp and transpose, and the kit's
	// machine and sound (a synth track's).
	const std::vector<deskCore::trackParts::Part>& trackParts();

	struct EditContext
	{
		int currentKit = -1;		// the kit that plays: the live kit edits change only its working kit
		int currentGlobal = -1;		// the active global: the global edits change it
	};

	struct EditResult
	{
		std::vector<Change> changes;
		std::vector<std::string> errors;
		std::string note;
		std::optional<Clipboard> clipboard;
	};

	// {"op":"set","kind","doc"}: the document, validated (elektronData::validate), replaces the one
	// the desk shows (the working kit is the kit that plays). Pure.
	EditResult setDocument(const Documents& _docs, const elektronData::json::Value& _command, const EditContext& _context);

	// One edit intent (DESIGN-UNIFY.md 4.1, mmDeskEdit.cpp), pure: the documents and the clipboard in, the changes
	// (and a new clipboard after a copy) out. The command's row in the table says which document it edits (its
	// kind column) and checks its arguments; pattern edits carry p, the live kit edits k (the kit that plays: they
	// change its working kit), the global edits change the active global. Every changed document is validated
	// (elektronData::validate) before it is returned; an edit that would make an invalid one is refused.
	EditResult apply(const Documents& _docs, const elektronData::json::Value& _command, const Clipboard& _clipboard,
		const EditContext& _context);
	// The ops the edits have a function for: the contract test checks them against the table's Core/Edit rows.
	std::vector<std::string> editOps();

	// The library's cleared slots (kitClear, patClear): a kit of six GND-SIN tracks at their start values, no name (the
	// rest of the slot stays); a pattern without notes, slides or locks (its length, speed, swing, arpeggiator,
	// transposes and kit link stay). What the machine's own CLEAR leaves is not known.
	elektronData::MmKit emptyKit(const elektronData::MmKit& _like, uint8_t _slot);
	// The seven DATA pages (SYN AMP FLT EFX LF1-3, raw bytes) the editor starts a track with when it assigns this machine
	// without keeping the FX pages (the page's DEFV / synDefaults twin); mmDeskFirmwareTest 'newkit' compares them with the firmware's.
	std::array<std::array<uint8_t, 8>, 7> machineStartPages(uint8_t _machine);
	elektronData::MmPattern emptyPattern(const elektronData::MmPattern& _like);
	// The song slots (songClear): the END row alone and no name. A slot the library shows as empty: no name (or the
	// firmware's unused mark) and no row but END. A song's name as text.
	elektronData::MmSong emptySong(const elektronData::MmSong& _like, uint8_t _slot);
	bool songIsEmpty(const elektronData::MmSong& _song);
	// A kit's name as text: up to its NUL. A stored name keeps other bytes behind it (B-190), which are no text.
	std::string kitNameText(const elektronData::MmKit& _kit);
	std::string songNameText(const elektronData::MmSong& _song);
	// A slot the library shows as empty: a kit without a name (or the firmware's unused mark), a pattern without a trig.
	bool kitIsEmpty(const elektronData::MmKit& _kit);
	bool patternHasTrigs(const elektronData::MmPattern& _pattern);

	// The Monomachine's command vocabulary (P6): data only; the adapter maps its ops to its own functions.
	using CommandTable = deskCore::CommandTable<>;
	// The command table's group of the library's slot ops (kitCopy ... patClear): the machine asks before they lose
	// something (MmMachine::review).
	constexpr int g_library = 1;
	// The group of a track's parts (trackCopy, trackPaste, trackClear: COPY / PASTE / CLEAR what): one command may
	// change the pattern and the kit that plays (deskCore/deskEdits.h trackParts).
	constexpr int g_track = 2;

	// What happens to a pattern's data beside its dump (em's OS, elektronData/mmTracks.h) with a library command
	struct TracksIntent
	{
		enum class What : uint8_t { Edit, Paste, CopyFrom, Clear };
		What what = What::Edit;
		uint8_t from = 0;	// CopyFrom
	};

	struct MmModel
	{
		using Intent = TracksIntent;	// review() hands it to submit() (deskCore::IntentOf)
		using Kind = mmDesk::Kind;
		using Ref = mmDesk::Ref;
		using Document = mmDesk::Document;
		using Documents = mmDesk::Documents;
		using Change = mmDesk::Change;
		using Clipboard = mmDesk::Clipboard;
		using Context = EditContext;
		using EditResult = mmDesk::EditResult;
		using Table = CommandTable;

		static Ref refOf(const Document& _d) { return mmDesk::refOf(_d); }
		static std::optional<Document> get(const Documents& _docs, const Ref& _ref) { return _docs.get(_ref); }
		static void set(Documents& _docs, const Document& _d) { _docs.set(_d); }
		static void erase(Documents& _docs, const Ref& _ref) { _docs.erase(_ref); }
		// The edit intents (DESIGN-UNIFY.md 4.1), mmDeskEdit.cpp.
		static EditResult apply(const Documents& _docs, const elektronData::json::Value& _command, const Clipboard& _clip, const Context& _c)
		{
			return mmDesk::apply(_docs, _command, _clip, _c);
		}
		static EditResult setDocument(const Documents& _docs, const elektronData::json::Value& _command, const Context& _c)
		{
			return mmDesk::setDocument(_docs, _command, _c);
		}
		// {"type":"doc","kind","slot","pending","source","doc"}; the working kit's slot is the kit it came from.
		static elektronData::json::Value docMessage(const Ref& _ref, const Document& _doc, bool _pending, deskCore::Source _source);
		// The document kinds (deskCore::KindSpec): names, counts, dump sizes, JSON.
		static const std::vector<deskCore::KindSpec<MmModel>>& kinds();
		// What the editor does not do yet on any engine (merged into the capabilities): nothing since MM-P4
		// (what one engine cannot do is that engine's capability, with the reason).
		static const std::vector<deskCore::Unsupported>& unsupported();
		// The page protocol's version (mm-data-contract.md 2, machine.contract): bumped when a member is renamed,
		// removed or re-meant; adding one keeps it.
		static constexpr int contractVersion = 2;
		// The Monomachine's page keeps no clipboard in the core.
		// 0.6: what the page reads of the clipboard: the GLOBAL page's Paste is on while a global is copied
		static std::optional<elektronData::json::Value> clipboardDocument(const Clipboard& _clip)
		{
			auto c = elektronData::json::Value::object();
			c.set("global", _clip.global ? elektronData::json::Value(static_cast<int>(_clip.global->position)) : elektronData::json::Value());
			return c;
		}
		// The Monomachine Editor's command vocabulary.
		static const Table& commands();
		// P7: the active global as it must be for the machine to follow a DAW's tempo and transport (MIDI
		// clock, Start, Stop): GLOBAL › MIDI SYNC CLOCK IN and TRANSPORT IN on (raw 0x05 and 0x06, tempoSync and transportIn;
		// as booted both are off). Nothing when it already does. Pure (measured: mmDeskFirmwareTest hostclock).
		static std::optional<elektronData::MmGlobal> hostFollowing(const elektronData::MmGlobal& _global);
		// Its clock settings as one number: +1 CLOCK IN, +2 TRANSPORT IN (3: it follows), and the global with them
		static int syncIn(const elektronData::MmGlobal& _global);
		static elektronData::MmGlobal withSyncIn(elektronData::MmGlobal _global, int _sync);
		// The OS 1.32B machine table and enumerations as "mm-desk/catalogue".
		static elektronData::json::Value catalogue();
		// What a lifecycle state means for the user (machine.lifecycleText; also why a gated command waits).
		static std::string lifecycleText(deskCore::Lifecycle _l);
		// The questions the MM adapter may ask (deskCore::Ask::what): the contract's ask enum.
		static const std::vector<std::string>& asks()
		{
			static const std::vector<std::string> a{"loadKit", "reloadKit", "overwriteSlot", "clearSlot", "discardKit", "transportIgnore", "breakChain", "loadUndoKit"};
			return a;
		}
	};

	inline const CommandTable& commandTable() { return MmModel::commands(); }
}
