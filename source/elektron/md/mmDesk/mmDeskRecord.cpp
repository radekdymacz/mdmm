// MmMachine: GRID and LIVE RECORDING (MM-P4): the keys from the mode the machine is in, and the current
// pattern read back while it records (watchRecord, mmDeskWatch.h).
#include "mmDeskMachineParts.h"

namespace mmDesk
{
	using namespace parts;

	// MM-P4: GRID RECORDING (RECORD) and LIVE RECORDING (RECORD + PLAY), as the machine's keys from the
	// mode it is in (RAM). RECORD from LIVE goes to GRID (measured), so off from live is RECORD twice.
	// 0.6 wave 7: STEP RECORDING (STOP held + RECORD); RECORD leaves it (measured). It writes the track in focus
	// only (a note on another track's channel writes nothing, measured): t presses TRACK t first, also while in it.
	// Review 1 (Radek, 2026-10-12, B-092): RECORD waits like PLAY. Refused while the panel takes a dump or leaves SYSEX
	// RECV, it is pressed as soon as the panel is free (pumpRecord), given up after g_transportWaitMs; RECORD again while
	// it waits cancels it.
	Outcome MmMachine::cmdRecord(const Value& _m, const Documents& _view)
	{
		if(m_pendingRecord)
		{
			m_pendingRecord.reset();
			return ok("RECORD cancelled: it was waiting for the panel.");
		}
		return record(_m, true, _view);
	}

	void MmMachine::pumpRecord(const double _now, const Documents& _view)
	{
		if(!m_pendingRecord)
			return;
		if(_now - m_pendingRecordMs > g_transportWaitMs)
		{
			m_pendingRecord.reset();
			return;
		}
		const auto m = *m_pendingRecord;
		if(record(m, false, _view).errors.empty() && !m_recordWaiting)
			m_pendingRecord.reset();
	}

	Outcome MmMachine::record(const Value& _m, const bool _first, const Documents& _view)
	{
		m_recordWaiting = false;
		if(!canRecord())
			return refuse(capabilities().reason("gridRecord"));
		if(m_tel.recording < 0)
			return refuse("The machine's recording mode is not known yet.");
		const auto* m = _m.find("mode");
		const auto mode = m && m->isString() ? m->asString() : std::string();
		const int want = mode == "step" ? 3 : mode == "live" ? 2 : mode == "grid" ? 1 : 0;
		const int cur = m_tel.recording;
		std::vector<Key> keys;
		if(const auto t = num(_m, "t"); t >= 0 && (want == 3 || cur == 3))
		{
			if(!isTrack(t))
				return refuse(g_noSuchTrack);
			if(ed::mmIsMore(t))
				selectTrack(t);
			else
				keys.push_back(static_cast<Key>(static_cast<int>(Key::Track1) + t));
		}
		if(want != cur)
		{
			// from -> to (0 off, 1 grid, 2 live, 3 step): the keys
			static const std::vector<Key> R{Key::Record}, LR{Key::LiveRecord}, R_LR{Key::Record, Key::LiveRecord}, RR{Key::Record, Key::Record},
				SR{Key::StepRecord}, R_SR{Key::Record, Key::StepRecord}, RR_SR{Key::Record, Key::Record, Key::StepRecord}, R_R{Key::Record, Key::Record};
			const auto& k = want == 3 ? (cur == 0 ? SR : cur == 1 ? R_SR : RR_SR)
				: cur == 3 ? (want == 0 ? R : want == 1 ? R_R : R_LR)
				: cur == 0 ? (want == 1 ? R : LR) : cur == 1 ? (want == 0 ? R : R_LR) : (want == 0 ? RR : R);
			if(cur == 2)
				releaseExit();
			keys.insert(keys.end(), k.begin(), k.end());
		}
		if(keys.empty())
			return ok();
		if(!pressTransportKeys(keys))
		{
			// the panel is busy taking an edit (SYSEX RECV): RECORD goes once it is free, as PLAY does
			m_recordWaiting = true;
			if(_first)
			{
				m_pendingRecord = _m;
				m_pendingRecordMs = now();
			}
			return ok(g_transportWaits);
		}
		// "First hit starts": the note the hand played while RECORD waited for it, right behind the keys
		if(want == 2 && cur == 0 && _m.find("pitch") && _m.find("vel"))
			return cmdNoteOn(_m, _view);
		if(want == 3 && cur != 3)
			return ok("STEP RECORDING: play a note to write it to the step, then the next. → a rest, ← back, Delete clears the step, Esc: done.");
		return ok();
	}

	// LIVE RECORDING erase (manual 1-49): EXIT held while the notes to go play. The machine erases the notes of the
	// track in focus as they pass (measured, OS 1.32B: amp and pitch trigs; TRACK t moves the focus first).
	Outcome MmMachine::cmdLiveErase(const Value& _m, const Documents&)
	{
		if(!canRecord())
			return refuse(capabilities().reason("gridRecord"));
		const bool on = flag(_m, "on");
		if(!on)
		{
			releaseExit();
			return ok();
		}
		if(m_tel.recording != 2)
			return refuse("Not live recording: erase works while LIVE RECORDING plays.");
		const auto t = num(_m, "t", 0);
		m_exitSeenMs = clock();
		if(m_exitHeld && m_eraseTrack == t)
			return ok();
		if(!isTrack(t))
			return refuse(g_noSuchTrack);
		if(!m_exitHeld)
			liveErase(true);
		if(!selectTrack(t) || (!m_exitHeld && !pressKeys({Key::ExitDown})))
			return refuse(g_panelBusy);
		m_exitHeld = true;
		m_eraseTrack = t;
		return ok("Erasing T" + std::to_string(ed::mmPlaceOf(t) + 1) + "'s notes as they play, while the key is held.");
	}

	// EXIT let go (liveErase off, recording left or changed). True when it was down.
	bool MmMachine::releaseExit()
	{
		if(!m_exitHeld)
			return false;
		m_exitHeld = false;
		const bool up = pressKeys({Key::ExitUp});
		liveErase(false);
		return up;
	}

	// STEP RECORDING's keys (manual 1-50): LEFT and RIGHT move the cursor (RIGHT leaves a rest), ENTER clears the step
	// and moves on (measured).
	Outcome MmMachine::cmdStepKey(const Value& _m, const Documents&)
	{
		if(!canRecord())
			return refuse(capabilities().reason("gridRecord"));
		if(m_tel.recording != 3)
			return refuse("Not step recording: Shift-click REC first.");
		const auto* k = _m.find("key");
		const auto key = k && k->isString() ? k->asString() : std::string();
		const auto press = key == "left" ? Key::Left : key == "right" ? Key::Right : Key::Enter;
		return pressKeys({press}) ? ok() : refuse(g_panelBusy);
	}

	// The machine writes the current pattern while it records: read it back while it records and once when it
	// stops. True when the recording mode changed since the last step (the transport message says it).
	bool MmMachine::readWhileRecording(const double _now, const Documents& _view)
	{
		const auto it = recording() && m_curPattern >= 0 ? _view.patterns.find(static_cast<uint8_t>(m_curPattern)) : _view.patterns.end();
		const auto* live = it != _view.patterns.end() ? &it->second : nullptr;
		const bool may = !live || (!m_live.holds() && !m_live.closing(live->length));
		const auto r = watchRecord(m_recordReads, m_tel.recording, m_curPattern >= 0 && (may || m_tel.recording != 2), _now, live ? m_live.readMs(live->length) : g_recordReadMs);
		m_recordReads = r.next;
		if(m_tel.recording > 0)
		{
			if(r.changed)
			{
				m_take = m_live.next();
				m_liveTake = m_profile.solos && m_tel.recording == 2;
				m_live.begin();
			}
			m_takeMs = now();
			if(m_liveTake)
				m_live.playhead(m_curPattern, m_tel.step, now());
		}
		if(r.changed && m_tel.recording != 2)
			releaseExit();
		if(m_recLock && (r.changed || clock() - m_recLock->atMs > g_recLockMs))
			m_recLock.reset();
		if(r.read)
			request({Kind::Pattern, static_cast<uint8_t>(m_curPattern)}, true);
		return r.changed;
	}

	// The current pattern while the machine records into it, and until its last read-back is in.
	uint64_t MmMachine::takeOf(const Ref& _ref) const
	{
		const bool writes = m_tel.recording > 0 || now() - m_takeMs < g_lastTakeReadMs;
		return m_take && writes && _ref.kind == Kind::Pattern && m_curPattern == _ref.slot ? g_takes + m_take : 0;
	}

	std::vector<std::pair<uint64_t, Document>> MmMachine::takes(const Ref& _ref, const Document& _before, const Document& _after)
	{
		const auto* before = std::get_if<ed::MmPattern>(&_before);
		const auto* after = std::get_if<ed::MmPattern>(&_after);
		if(!m_liveTake || !before || !after)
			return Machine::takes(_ref, _before, _after);
		std::vector<std::pair<uint64_t, Document>> takes;
		for(auto& [take, p] : deskCore::byRound(m_live, *before, *after, after->length, now()))
			takes.push_back({take, std::move(p)});
		return takes;
	}

	uint64_t MmMachine::turnedTake(const std::vector<Change>& _changes, const Documents& _view)
	{
		const auto p = m_curPattern >= 0 ? _view.patterns.find(static_cast<uint8_t>(m_curPattern)) : _view.patterns.end();
		if(p == _view.patterns.end() || !deskCore::allOf(_changes, Kind::WorkingKit))
			return 0;
		return g_takes + m_live.now(p->second.length, now());
	}

	bool MmMachine::readTake()
	{
		if(m_curPattern < 0 || !livePattern({Kind::Pattern, static_cast<uint8_t>(m_curPattern)}))
			return false;
		sendRequest({Kind::Pattern, static_cast<uint8_t>(m_curPattern)});
		m_live.hold(static_cast<uint8_t>(m_curPattern), now());
		return true;
	}

	// What Erase takes away is an undo step of its own: the pattern is read before it begins and after it ended.
	void MmMachine::liveErase(const bool _on)
	{
		if(!recording() || m_curPattern < 0)
			return;
		sendRequest({Kind::Pattern, static_cast<uint8_t>(m_curPattern)});
		m_live.erase(static_cast<uint8_t>(m_curPattern), _on);
	}

	// Measured (mmDeskFirmwareTest reclock, OS 1.32B): while LIVE RECORDING plays, a synth track's value on its own MIDI
	// channel (a CC, pages SYN to LF3) becomes a lock of that value on the step that plays when it arrives, a step
	// without a trig included (it gets a trigless lock). The MIDI page's values go by NRPN, not measured: not named.
	void MmMachine::noteRecLock(const ed::MmKit& _before, const ed::MmKit& _after, const ChannelReach& _reach)
	{
		if(m_takingBack || m_tel.recording != 2 || !m_playing || m_tel.step < 0 || m_tel.step > 63)
			return;
		const auto look = [this](const ed::MmKit& _was, const ed::MmKit& _is, const int _first, const ChannelReach& _r)
		{
			for(uint8_t t = 0; t < 6; ++t)
			{
				if(!_r.track[t] || _was.machines[t] != _is.machines[t])
					continue;
				for(uint8_t pg = 0; pg < 7; ++pg)
					for(uint8_t i = 0; i < 8; ++i)
						if(_was.tracks[t].pages[pg][i] != _is.tracks[t].pages[pg][i])
							m_recLock = RecLock{static_cast<uint8_t>(_first + t), pg * 8 + i, m_tel.step, clock()};
			}
		};
		look(_before, _after, 0, _reach);
		for(size_t l = 0; l < std::min({_before.more.size(), _after.more.size(), ed::g_mmLayers}); ++l)	// a sound B takes no locks
			look(_before.more[l], _after.more[l], ed::g_mmMoreFirst + 6 * static_cast<int>(l), {});
	}
}
