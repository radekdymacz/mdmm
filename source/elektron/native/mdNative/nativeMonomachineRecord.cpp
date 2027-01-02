// The native Monomachine's recording modes, as measured on OS 1.32B (mmEditorProbeFirmwareTest recording, mmDeskFirmwareTest
// reclock, steprec). Not measured, so this engine's own: a key let go while recording LIVE writes a NOTE OFF, so a note
// played long is not cut to the next trig's length or held until it.

#include "nativeMonomachine.h"

#include "fnaSession.h"

#include <algorithm>
#include <cmath>

namespace mdNative
{
	namespace ed = elektronData;

	namespace
	{
		using Pattern = ed::MmPattern;

		size_t lengthOf(const Pattern& _p) { return std::clamp<size_t>(_p.length, 1, Pattern::g_steps); }

		bool hasTrig(const Pattern& _p, const size_t _track, const size_t _step)
		{
			return ed::mmStepSet(_p.amp[_track] | _p.filter[_track] | _p.lfo[_track] | _p.pitch[_track], _step);
		}

		void clearChord(Pattern& _p, const size_t _track, const size_t _step)
		{
			const auto end = _p.chordNotes.begin() + std::min<size_t>(_p.chordNoteCount, _p.chordNotes.size());
			const auto kept = std::remove_if(_p.chordNotes.begin(), end, [&](const uint16_t _w)
			{
				const auto e = ed::mmNoteEntry(_w);
				return e.track == _track && e.step == _step;
			});
			std::fill(kept, end, uint16_t{0xffff});
			_p.chordNoteCount = static_cast<uint8_t>(kept - _p.chordNotes.begin());
			_p.chord[_track] &= ~ed::mmStepBit(_step);
		}

		void clearNotes(Pattern& _p, const size_t _track, const size_t _step)
		{
			for(auto* const mask : {&_p.amp, &_p.filter, &_p.lfo, &_p.pitch, &_p.noteOff})
				(*mask)[_track] &= ~ed::mmStepBit(_step);
			_p.notes[_track][_step] = Pattern::g_noNote;
			clearChord(_p, _track, _step);
		}

		// The row of a lock, in the order of the masks; a new one when it has none. -1: every row is in use.
		int lockRow(Pattern& _p, const size_t _track, const uint8_t _page, const uint8_t _param)
		{
			size_t row = 0;
			for(size_t i = 0; i < _track * 64 + _page * 8u + _param; ++i)
				row += (_p.lockMasks[i / 64][(i / 8) % 8] >> (i % 8)) & 1;
			auto& mask = _p.lockMasks[_track][_page];
			if((mask >> _param) & 1)
				return row < Pattern::g_lockRows ? static_cast<int>(row) : -1;
			ed::mmCountLockRows(_p);
			if(_p.lockRowCount >= Pattern::g_lockRows)
				return -1;
			const auto at = _p.lockRows.begin() + static_cast<std::ptrdiff_t>(row);
			std::move_backward(at, _p.lockRows.begin() + _p.lockRowCount, _p.lockRows.begin() + _p.lockRowCount + 1);
			at->fill(Pattern::g_noLock);
			++_p.lockRowCount;
			mask |= static_cast<uint8_t>(1u << _param);
			return static_cast<int>(row);
		}
	}

	// ---- the keys ----

	void Monomachine::pressRecord()
	{
		m_recording = m_recording == Recording::Off || m_recording == Recording::Live ? Recording::Grid : Recording::Off;
	}

	void Monomachine::recordLive()
	{
		for(auto& n : m_lastNote)
			n.step = Pattern::g_noNote;
		if(!m_playing)
			start();
		m_recording = m_playing || m_armed ? Recording::Live : Recording::Off;
	}

	void Monomachine::recordSteps()
	{
		if(m_playing)
			stop();
		for(auto& n : m_lastNote)
			n.step = Pattern::g_noNote;
		m_stepCursor = 0;
		m_recording = Recording::Step;
	}

	void Monomachine::moveStep(const int _by)
	{
		if(m_recording != Recording::Step)
			return;
		const auto length = static_cast<int>(lengthOf(m_patterns[m_pattern]));
		m_stepCursor = static_cast<uint8_t>(((m_stepCursor + _by) % length + length) % length);
	}

	void Monomachine::clearStep()
	{
		if(m_recording != Recording::Step)
			return;
		clearNotes(part(m_patterns[m_pattern], m_track), m_track % 6, m_stepCursor);
		writeRecorded(m_track);
		moveStep(1);
	}

	// ---- where ----

	// Step _at of the sequencer's count: one that began, or one to come (the pattern that waits has it past the end).
	Monomachine::Place Monomachine::placeOf(const uint64_t _at) const
	{
		const auto& q = m_session->sequencer();
		const auto count = q.stepCounter();
		const auto next = q.playheadStep(0);
		const auto length = m_part.length ? m_part.length : lengthOf(m_patterns[m_pattern]);
		Place p;
		p.at = _at;
		p.pattern = m_pattern;
		if(_at < count)
		{
			p.step = static_cast<uint8_t>(m_part.start + (next + length - static_cast<size_t>((count - _at) % length)) % length);
			return p;
		}
		const auto step = (next == 0 && count ? length : next) + static_cast<size_t>(_at - count);
		if(step >= length && q.switchesAtEnd() && (m_songMode ? m_cued : m_queued) >= 0)
		{
			const auto part = m_songMode ? partOf(m_cued) : Part{};
			p.pattern = m_songMode ? m_song.rows[static_cast<size_t>(m_cued)].bytes[ed::mmSongRow::g_pattern] & 0x7f : static_cast<uint8_t>(m_queued);
			p.step = static_cast<uint8_t>(part.start + (step - length) % (part.length ? part.length : lengthOf(m_patterns[p.pattern])));
		}
		else
			p.step = static_cast<uint8_t>(m_part.start + step % length);
		return p;
	}

	Monomachine::Place Monomachine::nearestPlace() const
	{
		const auto count = m_session->sequencer().stepCounter();
		const auto nearest = static_cast<uint64_t>(std::floor(m_session->songPosition().quarters * 4.0 + 0.5));
		return placeOf(std::clamp<uint64_t>(nearest, count ? count - 1 : 0, count));
	}

	// ---- what is recorded ----

	void Monomachine::writeNote(Pattern& _p, const size_t _track, const size_t _step, const uint8_t _note, const bool _chord)
	{
		if(!_chord || _p.notes[_track][_step] > 127)
		{
			clearNotes(_p, _track, _step);
			for(auto* const mask : {&_p.amp, &_p.filter, &_p.lfo, &_p.pitch})
				(*mask)[_track] |= ed::mmStepBit(_step);
			_p.notes[_track][_step] = _note;
			return;
		}
		const auto word = ed::mmNoteEntryWord({static_cast<uint8_t>(_track), static_cast<uint8_t>(_step), _note});
		const auto end = _p.chordNotes.begin() + std::min<size_t>(_p.chordNoteCount, _p.chordNotes.size());
		if(_p.notes[_track][_step] == _note || end == _p.chordNotes.end() || std::find(_p.chordNotes.begin(), end, word) != end)
			return;
		// by step, then track
		const auto order = [](const uint16_t _w) { const auto e = ed::mmNoteEntry(_w); return e.step * 8 + e.track; };
		const auto at = std::find_if(_p.chordNotes.begin(), end, [&](const uint16_t _w) { return order(_w) > order(word); });
		std::move_backward(at, end, end + 1);
		*at = word;
		++_p.chordNoteCount;
		_p.chord[_track] |= ed::mmStepBit(_step);
	}

	// Before the key is counted as held (or let go).
	// A chord that only the keys had voices for was recorded: the kit gets the VOICES, so the pattern plays it as it was played.
	void Monomachine::keepChords(const size_t _track)
	{
		if(!m_poly && _track == m_keys && playsChords(_track) && !hasVoices(_track))
			onNrpn(static_cast<uint8_t>(g_second + _track), static_cast<uint8_t>(g_nrpnMidi + ed::MmSecondVoices), static_cast<uint8_t>(m_voices[_track].size() - 1));
	}

	void Monomachine::recordNote(const size_t _track, const uint8_t _note, const bool _down)
	{
		auto held = m_held[_track];
		held.reset(_note);
		auto& last = m_lastNote[_track];
		if(m_recording == Recording::Step)
		{
			if(!_down || _track != m_track)
				return;
			auto& p = part(m_patterns[m_pattern], _track);
			const bool chord = held.any() && last.step < Pattern::g_steps && last.pattern == m_pattern;
			if(!chord)
			{
				last.pattern = m_pattern;
				last.step = static_cast<uint8_t>(m_stepCursor % lengthOf(p));
				moveStep(1);
			}
			if(chord)
				keepChords(_track);
			writeNote(p, _track % 6, last.step, _note, chord);
			writeRecorded(_track);
			return;
		}
		auto place = nearestPlace();
		if(_down)
		{
			const bool chord = held.any() && last.step < Pattern::g_steps && last.at == place.at;
			if(chord)
				keepChords(_track);
			writeNote(part(m_patterns[place.pattern], _track), _track % 6, place.step, _note, chord);
			last = place;
			recorded(_track, place);
			return;
		}
		if(held.any() || last.step >= Pattern::g_steps)
			return;
		if(place.at <= last.at)
			place = placeOf(last.at + 1);
		auto& p = part(m_patterns[place.pattern], _track);
		if(place.at - last.at < lengthOf(p) && !hasTrig(p, _track % 6, place.step))
		{
			p.noteOff[_track % 6] |= ed::mmStepBit(place.step);
			recorded(_track, place);
		}
		last.step = Pattern::g_noNote;
	}

	// A value of the track on its own channel: a lock on the step that plays, which gets a trigless trig when it has none.
	void Monomachine::recordValue(const size_t _track, const uint8_t _page, const uint8_t _index, const uint8_t _value)
	{
		m_unrecorded.erase(std::remove_if(m_unrecorded.begin(), m_unrecorded.end(), [&](const Unrecorded& _u) { return _u.until < m_frame; }), m_unrecorded.end());
		const std::array<uint8_t, 4> is{static_cast<uint8_t>(_track), _page, _index, _value};
		if(const auto u = std::find_if(m_unrecorded.begin(), m_unrecorded.end(), [&](const Unrecorded& _u) { return _u.value == is; }); u != m_unrecorded.end())
		{
			m_unrecorded.erase(u);
			return;
		}
		const auto count = m_session->sequencer().stepCounter();
		const auto place = placeOf(count ? count - 1 : 0);
		auto& p = part(m_patterns[place.pattern], _track);
		const auto t = _track % 6;
		const int row = lockRow(p, t, _page, _index);
		if(row < 0)
			return;
		p.lockRows[static_cast<size_t>(row)][place.step] = _value & 127;
		if(!hasTrig(p, t, place.step))
			p.pitch[t] |= ed::mmStepBit(place.step);
		recorded(_track, place);
	}

	// A step began.
	void Monomachine::recordStep(const uint64_t _at)
	{
		if(!recordsLive() || !m_exitHeld)
			return;
		const auto place = placeOf(_at);
		auto& p = part(m_patterns[place.pattern], m_track);
		const auto t = m_track % 6u;
		if(!hasTrig(p, t, place.step) && !ed::mmStepSet(p.noteOff[t], place.step))
			return;
		clearNotes(p, t, place.step);
		recorded(m_track, place);
	}

	// ---- into the pattern that plays ----

	void Monomachine::recorded(const size_t _track, const Place& _place)
	{
		m_unread.recorded(_place.pattern, _track, _place.step, m_frame);
		if(_place.at >= m_session->sequencer().stepCounter() && m_recorded.size() < m_recorded.capacity())
			m_recorded.push_back({_place, static_cast<uint8_t>(_track)});
		if(_place.pattern == m_pattern)
			writeRecorded(_track);
	}

	void Monomachine::recordPassed()
	{
		if(m_recorded.empty())
			return;
		const auto count = m_session->sequencer().stepCounter();
		uint32_t tracks = 0;
		const auto passed = std::remove_if(m_recorded.begin(), m_recorded.end(), [&](const Recorded& _r)
		{
			if(_r.place.at >= count)
				return false;
			tracks |= 1u << _r.track;
			return true;
		});
		m_recorded.erase(passed, m_recorded.end());
		for(size_t t = 0; t < g_tracks; ++t)
			if((tracks >> t) & 1)
				writeRecorded(t);
	}

	// A track of the pattern that plays, as recorded: a trig's note, its length and its chord depend on its neighbours. A
	// trig played ahead of its step sounded already: that step stays silent this time.
	void Monomachine::writeRecorded(const size_t _track)
	{
		if(!has(_track))
			return;
		const auto& p = m_patterns[m_pattern];
		const auto start = std::min(m_part.start, Pattern::g_steps - 1);
		const auto length = std::clamp<size_t>(m_part.length ? m_part.length : p.length, 1, Pattern::g_steps - start);
		for(size_t t = 0; t < g_places; ++t)
		{
			if(m_source[t] != _track)
				continue;
			for(const auto to : {t, g_places + t})
			{
				if(to != t && !secondPlays(m_kit, _track))
					break;
				m_session->clearStepTrigs(to);
				m_session->clearStepLocks(to);
				writeTrack(p, to, start, length);
				if(to == t)
					writeLocks(p, t, start, length);
				for(const auto& r : m_recorded)
					if(r.track == _track && r.place.pattern == m_pattern && r.place.step >= start && r.place.step < start + length)
						m_session->setPatternStep(to, r.place.step - start, false);
			}
		}
	}
}
