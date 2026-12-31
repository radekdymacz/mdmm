#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <vector>

#include "mdPattern.h"
#include "mmPattern.h"

namespace elektronData
{
	// One change of a pattern as the emulated machine can take it straight into the memory it plays from
	// (md::RamBridge), without a pattern dump: the machine follows at the next audio block instead of after a dump's
	// time on a MIDI cable, and the kit that plays is not loaded again.
	struct PatternEdit
	{
		enum class Kind : uint8_t
		{
			Trig,			// on: MD the step's trig; MM the amp, filter, LFO and pitch trigs with the note in value.
							// off: those trigs, and every lock of the track on the step
			Lock,			// param, value
			Unlock,			// param
			Accent,			// MD: one step; track g_allTracks: the pattern-wide mask. Slide and Swing likewise
			Slide,
			Swing,
			AccentAll,		// MD: whether the pattern-wide mask plays. SlideAll and SwingAll likewise
			SlideAll,
			SwingAll,
			AccentAmount,	// MD: value
			SwingAmount,	// value: percent, 50-80
			MmTrig,			// MM: one trig block (param: MmTrigBlock)
			MmNote			// MM: the note (value) of a step that has one
		};
		// The order of the blocks in the machine's pattern (md::RamMmTrig)
		enum MmTrigBlock : uint8_t { Amp, Filter, Lfo, NoteOff, Pitch = 6, Slides = 9, Swings = 10 };

		static constexpr uint8_t g_allTracks = 0xff;

		Kind kind = Kind::Trig;
		uint8_t track = 0;
		uint8_t step = 0;
		uint8_t param = 0;
		uint8_t value = 0;
		bool on = true;

		bool operator==(const PatternEdit& _o) const
		{
			return kind == _o.kind && track == _o.track && step == _o.step && param == _o.param && value == _o.value && on == _o.on;
		}
	};

	// More than this at once goes as a dump (a pattern pasted, cleared or generated).
	constexpr size_t g_maxPatternEdits = 256;

	// What makes _after of _before, in an order that never plays a new trig without its locks. Nothing when the
	// difference holds something no edit covers (length, scale, tempo, kit, arpeggiator, MIDI notes, ...): it goes
	// as a dump. An empty list: no difference.
	std::optional<std::vector<PatternEdit>> patternEdits(const MdPattern& _before, const MdPattern& _after);
	std::optional<std::vector<PatternEdit>> patternEdits(const MmPattern& _before, const MmPattern& _after);

	// The same pattern, whatever the lock rows not in use hold: a dump of the editor's has zeros there, the
	// machine's own editing (and the edits above, which follow it) leaves 0xff.
	bool samePattern(const MdPattern& _a, const MdPattern& _b);
	bool samePattern(const MmPattern& _a, const MmPattern& _b);

	// The steps (bit n: step n) that differ on any track: trigs, notes, locks, accents, slides, swings.
	uint64_t changedSteps(const MdPattern& _a, const MdPattern& _b);
	uint64_t changedSteps(const MmPattern& _a, const MmPattern& _b);

	// Of those, the steps where nothing but a NOTE OFF came in. crossing: the note it ends is from before step 1 of the pattern.
	struct NoteOffs
	{
		uint64_t steps = 0, crossing = 0;
	};
	inline NoteOffs newNoteOffs(const MdPattern&, const MdPattern&) { return {}; }
	NoteOffs newNoteOffs(const MmPattern& _a, const MmPattern& _b);

	// _pattern with these steps as _from has them, on every track or only on _track (T7-T16 count on: 6-15). No heap but
	// what the pattern has. A lock that finds no free row stays out.
	constexpr size_t g_everyTrack = ~size_t{0};
	void takeSteps(MdPattern& _pattern, const MdPattern& _from, uint64_t _steps, size_t _track = g_everyTrack);
	void takeSteps(MmPattern& _pattern, const MmPattern& _from, uint64_t _steps, size_t _track = g_everyTrack);

	// What a desk knows of the machine's own patterns (each holds what it was sent or answered last), so a push
	// can go as the edits that lead there from it.
	template<typename Pattern>
	class PatternMirror
	{
	public:
		void hold(const Pattern& _pattern) { m_held[_pattern.position] = _pattern; }
		bool holds(const uint8_t _slot) const { return m_held.count(_slot) != 0; }
		// Something else wrote the slot: the next push is a dump.
		void forget(const uint8_t _slot)
		{
			m_held.erase(_slot);
			m_direct.erase(_slot);
		}
		void clear()
		{
			m_held.clear();
			m_direct.clear();
		}

		// The edits from what the machine holds to _pattern; nothing when it has to be a dump.
		std::optional<std::vector<PatternEdit>> editsTo(const Pattern& _pattern) const
		{
			const auto it = m_held.find(_pattern.position);
			return it == m_held.end() ? std::nullopt : patternEdits(it->second, _pattern);
		}

		// _pattern is on its way, as edits or as a dump.
		void sent(const Pattern& _pattern, const bool _direct)
		{
			hold(_pattern);
			if(_direct)
				m_direct.insert(_pattern.position);
			else
				m_direct.erase(_pattern.position);
		}
		// What was sent last to the slot went as edits: its read-back confirms the machine took them, or the
		// pattern goes again as a dump.
		bool sentDirect(const uint8_t _slot) const { return m_direct.count(_slot) != 0; }

	private:
		std::map<uint8_t, Pattern> m_held;
		std::set<uint8_t> m_direct;
	};
}
