// MmMachine: the profiles, the facts and capabilities, the step (tick) and the machine document. The rest of the
// adapter is split along the MD's seams (review finding 9): mmDeskDelivery.cpp (documents to the machine),
// mmDeskLoad.cpp (the machine to documents), mmDeskCommands.cpp (machine commands and their questions),
// mmDeskChain.cpp, mmDeskNotes.cpp, mmDeskRecord.cpp; the small state values with pure steps in mmDeskWatch.h.
#include "mmDeskMachineParts.h"

#include "elektronData/mmMachines.h"
#include "elektronData/mmCommands.h"
#include "elektronData/mmLayers.h"
#include "elektronData/mmVoices.h"
#include "elektronData/syxImport.h"

#include "deskCore/deskPacer.h"
#include "deskCore/deskSolo.h"

#include <algorithm>
#include <cstdlib>

namespace mmDesk
{
	using namespace parts;

	const Profile& emulatorProfile()
	{
		static const Profile p = []
		{
			Profile e{"emu", "EMU OS 1.32B", "Engine: the real Monomachine OS 1.32B runs inside the app. Choose HW MIDI to "
				"edit a real Monomachine instead.", false, true, true, true};
			// B-014, as the Machinedrum's: values and dumps at MIDI cable speed (GEARMULATOR_MDMM_EDIT_RATE raises it, 0: off)
			double rate = deskCore::DinPacer::g_bytesPerSecond;
			if(const char* r = std::getenv("GEARMULATOR_MDMM_EDIT_RATE"); r && *r)
				rate = std::max(0.0, std::atof(r));
			e.stream.bytesPerSecond = rate;
			e.stream.ingestBytesPerSecond = 125000;
			e.stream.settleMs = 250;
			e.stream.valueBytesPerSecond = rate;
			e.stream.valueBurstBytes = 192;
			e.stream.latestIntervalMs = rate > 0 ? 100 : 0;
			return e;
		}();
		return p;
	}

	const Profile& nativeProfile()
	{
		static const Profile p = []
		{
			Profile e{"own", "NATIVE ENGINE", "Engine: Native Groovebox, this project's own sound engine, plays the "
				"Monomachine's machines and needs no ROM. With a ROM loaded, this menu also runs the real Monomachine OS 1.32B instead.", false, true, true, true};
			e.noUndoKit = "The native engine keeps no UNDO KIT.";
			e.tracks = static_cast<int>(ed::g_mmAllTracks);
			e.freeDumps = true;
			e.solos = true;
			return e;
		}();
		return p;
	}

	const Profile& wireProfile()
	{
		static const Profile p{"hw", "HW MIDI", "Engine: a real Monomachine on the plug-in's MIDI in and out, at MIDI speed. "
			"Pattern, song, global and stored-kit dumps need it on GLOBAL › FILE › SYSEX RECV: they wait (SEND n in the pattern field) "
			"until you put it there. PLAY/STOP are MIDI Start/Stop.", true, false, false, false};
		return p;
	}

	bool reflects(const ed::MmKit& _image, const ed::MmKit& _before, const ed::MmKit& _after)
	{
		const auto image = ed::mmKitRawAll(_image), from = ed::mmKitRawAll(_before), to = ed::mmKitRawAll(_after);
		if(image.size() != to.size() || from.size() != to.size())
			return true;
		for(size_t i = 0; i < to.size(); ++i)
			if(from[i] != to[i] && image[i] != to[i])
				return false;
		return true;
	}

	MmMachine::MmMachine(Profile _profile, Port _port)
		: m_profile(std::move(_profile))
		, m_port(std::move(_port))
		, m_wire(m_port.nowMs ? m_port.nowMs() : 0)
		, m_stream(m_port.sendSysex, m_profile.stream)
	{
		// B-014: everything to the machine through the one stream, in order: SysEx (a machine change, then its values),
		// values on the budget (the newest of a parameter wins), notes first. Panel keys stay the RECV session's.
		// B-031: a request already waiting is not queued twice (the status polls behind a long backlog).
		const auto own = m_port.sendSysex;	// T7-T16 have no channel: their messages are SysEx of our own (elektronData/mmLayers.h)
		if(own)
			m_port.sendSysex = [this](const Bytes& _b)
			{
				if(ed::mmIsRequest(_b))
				{
					m_statusAsked += _b.size() > 6 && _b[6] == 0x70;
					m_stream.ask(_b, false, clock());
				}
				else
					m_stream.send(_b, false, clock());
			};
		if(m_port.sendParam)
			m_port.sendParam = [this, own, send = std::move(m_port.sendParam)](const uint8_t _t, const uint8_t _p, const uint8_t _i, const uint8_t _v)
			{
				m_stream.value((_t << 12) | (_p << 8) | _i, 3, [own, send, _t, _p, _i, _v]
				{
					if(ed::mmIsMore(_t) || ed::mmIsSecond(_t))
						own(ed::mmOwn(ed::MmOwn::Param, {_t, _p, _i, _v}));
					else
						send(_t, _p, _i, _v);
				}, clock());
			};
		if(m_port.sendNrpn)
			m_port.sendNrpn = [this, own, send = std::move(m_port.sendNrpn)](const uint8_t _t, const uint8_t _p, const uint8_t _v)
			{
				m_stream.value(0x100000 | (_t << 8) | _p, 12, [own, send, _t, _p, _v]
				{
					if(ed::mmIsMore(_t) || ed::mmIsSecond(_t))
						own(ed::mmOwn(ed::MmOwn::Nrpn, {_t, _p, _v}));
					else
						send(_t, _p, _v);
				}, clock());
			};
		if(m_port.sendNote)
			m_port.sendNote = [this, own, send = std::move(m_port.sendNote)](const uint8_t _c, const uint8_t _n, const uint8_t _v)
			{
				m_stream.priority([own, send, _c, _n, _v]
				{
					if(_c & g_ownChannel)
						own(ed::mmOwn(ed::MmOwn::Channel, {static_cast<uint8_t>(_c & 0x7f), static_cast<uint8_t>(_v ? 1 : 0), _n, _v}));
					else
						send(_c, _n, _v);
				}, clock());
			};
	}

	// ---- facts ----

	deskCore::LifeFacts MmMachine::facts() const
	{
		using P = deskCore::LifeFacts::Probe;
		using A = deskCore::LifeFacts::Animation;
		if(m_profile.wire)
			return m_wire.facts(now());
		deskCore::LifeFacts f;
		f.probe = m_probe;
		// The Monomachine takes input once its start screen is gone (MM-P0 §6); no status reply is
		// needed for that.
		f.replied = true;
		const bool animating = m_tel.valid ? m_tel.screen == Screen::Unknown || m_tel.screen == Screen::Boot : true;
		f.animation = animating ? A::Running : A::Over;
		return f;
	}

	void MmMachine::setProbe(const Probe _probe)
	{
		if(_probe == m_probe)
			return;
		const bool wasReady = ready();
		const bool restarted = _probe == Probe::Running && m_probe != Probe::Running && knowsAnything();
		m_probe = _probe;
		if(restarted)
			startOver();
		if(!wasReady && ready())
			m_lastStatusMs = -1e9;	// status now
	}

	// The machine booted again (a restored project, a new device): read everything again.
	void MmMachine::startOver()
	{
		m_working = {};
		m_pushes.clear();
		m_mirror.clear();
		m_readBackTrace.clear();
		m_live.startOver();
		m_stream.clear();
		m_reloadsPending = 0;
		m_restoreKit = -1;
		m_loads = {};
		m_backgroundQueued = false;
		m_recv = {};
		m_tracks.startOver();
		m_manual.clear();
		if(!m_waveRecv.quiet() || !m_manualWaves.empty())
			++m_wavesGaveUp;
		m_waveRecv = {};
		m_manualWaves.clear();
		m_reactivateGlobal = m_clockGlobal = false;
		m_started = false;
		m_poly = -1;
		m_recordReads = {};
		m_recLock.reset();
		m_expectMute = {};
		m_expectPoly = {};
		m_expectFocus = {};
		m_expectTempo = {};
		m_curPattern = m_curKit = m_curSong = m_curGlobal = m_songMode = m_queuedPattern = m_kitAsked = m_relinked = -1;
		m_chosenGlobal = -1;
		m_chosenSentMs = -1;
		m_sequence.clear();
		m_takenAt.reset();
		m_statusAsked = m_wire.statusReplies;
		m_songModeAskedMs = -1;
		m_chain.drop();
		m_keysUntilMs = -1e9;
		m_trnWanted = m_trnDue = 0;
		m_focus = -1;
		m_focusAskedMs = -1;
		m_focusSeenMs = -1e9;
		m_notes = {};
		startedOver();
	}

	deskCore::Capabilities MmMachine::capabilities() const
	{
		deskCore::Capabilities c;
		c.engine = m_profile.id;
		c.label = m_profile.label;
		c.about = m_profile.about;
		const bool panel = m_port.pressKeys && m_profile.panel;
		c.set("transport", static_cast<bool>(m_port.pressKeys), "This engine has no transport.");
		// wave 2: panic and play from a song row are MIDI into the machine (P1, P5 MM)
		c.set("panic", static_cast<bool>(m_port.sendMidi), g_noPanic);
		c.set("playFrom", static_cast<bool>(m_port.sendMidi), g_noPlayFrom);
		c.set("panelKeys", panel, "The editor cannot press this machine's keys.");
		c.set("recvSession", panel, "The Monomachine takes dumps only on GLOBAL › FILE › SYSEX RECV, and the editor cannot put it there:"
			" put it there to send patterns, songs and globals.");
		c.set("lcd", m_profile.memory, "The machine's own LCD is on the machine.");
		c.set("workingKitMemory", m_profile.memory, "The working kit is the stored slot plus the edits the editor saw.");
		c.set("telemetry", m_profile.telemetry, "This engine reports no playhead to follow.");
		// MM-P4: what only the machine's panel and RAM reach (the MUTE window, RECORD). Over MIDI the
		// Monomachine has no message for them (Appendix B and C).
		c.set("midiMutes", machineState(), "Over MIDI the MIDI track mutes cannot be set: the Monomachine has no MIDI message for them"
			" (Appendix B: CC 3 mutes the six synth tracks only; Appendix C has no mute SysEx). Use FUNCTION + BANK GROUP on the machine.");
		c.set("gridRecord", canRecord(), !m_profile.noRecording.empty() ? m_profile.noRecording : "Over MIDI the recording modes cannot be switched: RECORD has no MIDI message (Appendix C)."
			" Press RECORD on the Monomachine.");
		// MM-P8: pattern chaining is the machine's keys, and the chain is read from its RAM.
		c.set("chains", canChain(), g_noChains);
		// SysEx and kit or global data on every engine.
		c.set("poly", true);
		c.set("multiTrig", true);
		c.set("multiMap", true);
		c.set("portamento", true);
		c.values.emplace_back("dumps", manualDumps() ? "manual" : "recv");
		c.values.emplace_back("tracks", std::to_string(extras() ? m_profile.tracks : 6));
		return c;
	}

	bool MmMachine::busy() const
	{
		if(m_pushes.anyBusy())
			return true;
		// A live edit the machine's memory does not show yet is on the wire too.
		return m_working.expect.expecting(now());
	}

	// B-019: an imported file's message as it is. A dump goes as the editor's own do: on SYSEX RECV, which the
	// adapter opens on the emulator and the person opens over HW MIDI (it waits for SEND meanwhile), in order after
	// what waits there; anything else (a read-back's request) into the stream.
	void MmMachine::solo(const bool _on, const std::vector<int>& _tracks, const std::vector<int>& _mutes)
	{
		if(m_port.sendSysex)
			m_port.sendSysex(ed::mmOwnSolo(_on, deskCore::solo::maskOf(_tracks), deskCore::solo::maskOf(_mutes)));
	}

	std::string MmMachine::sendAsIs(const Bytes& _message, const bool _dump)
	{
		if(!m_stream.open())
			return "This engine cannot send SysEx to the machine.";
		if(ed::mmOwnKind(_message))
		{
			afterDumps(_message);
			return {};
		}
		if(_message.size() > 9 && _message[0] == 0xf0 && _message[6] == 0x67)
			m_mirror.forget(_message[9]);
		if(importTracks(_message))
			return {};
		if(_dump)
			afterDumps(_message);
		else
			m_port.sendSysex(_message);
		// B-195: a waveform request (0x5E): its dump may be on its way back for as long as a whole one takes on a cable
		if(_message.size() > 7 && _message[0] == 0xf0 && _message[6] == ed::g_mmWaveRequest)
			m_waveDumpUntilMs = now() + deskCore::DinPacer::wireMs(g_waveDumpBytes) + g_waveDumpMarginMs;
		// B-026: a dump of the active global is stored, not applied, until its slot is made active (0x56): without it
		// the machine keeps its old channels while every document says the new ones. As after the editor's own global
		// writes, once SYSEX RECV is left.
		if(_message.size() > 9 && _message[0] == 0xf0 && _message[6] == 0x50 && activeSlot() >= 0 && _message[9] == activeSlot())
			m_activateGlobal = activeSlot();
		return {};
	}

	MmMachine::AsIs MmMachine::asIs() const
	{
		AsIs a;
		a.queued = m_stream.waiting() + m_recv.queued() + m_manual.size();
		a.busy = a.queued > 0 || m_stream.sending(clock()) || m_recv.taking() || !m_tracks.wanted.empty();
		// B-202 (full CI run 41613472074: readsHeld "wave dump coming ... for 16357 ms"): each waveform request holds the desk's
		// reads for as long as its dump may take on a cable (B-195); the DigiPRO card's read of the 64 positions asked one after
		// another, so a push's read-back waited for all of them and timed out. A waveform request waits for the desk's reads.
		a.reads = !m_loads.idle();
		if(!m_manual.empty())
			a.waitsFor = "The Monomachine takes dumps only on GLOBAL > FILE > SYSEX RECV: open it on the machine, then press SEND "
				"in the editor.";
		return a;
	}

	deskCore::KitState MmMachine::kitState(const Documents& _view) const
	{
		const auto stored = m_curKit >= 0 ? _view.kits.find(static_cast<uint8_t>(m_curKit)) : _view.kits.end();
		// the stored slot as LOAD KIT plays it (a never-written slot plays as NEW KIT): loaded and untouched is clean
		return deskCore::kitStateOf(_view.workingKitOf(m_curKit), stored == _view.kits.end() ? nullptr : &stored->second,
			[](const ed::MmKit& _working, const ed::MmKit& _stored) { return ed::mmKitRawAll(_working) == ed::mmKitRawAll(ed::mmKitAsLoaded(_stored)); });
	}

	std::string MmMachine::kitChanges(const Documents& _view) const
	{
		const auto it = m_curKit >= 0 ? _view.kits.find(static_cast<uint8_t>(m_curKit)) : _view.kits.end();
		const auto* working = _view.workingKitOf(m_curKit);
		if(!working || it == _view.kits.end())
			return {};
		const auto stored = ed::mmKitAsLoaded(it->second);
		deskCore::KitChanges c;
		// as the page writes them: SW-ENS, DP-BBOX
		const auto machine = [](const uint8_t _id)
		{
			const auto* m = ed::mmMachine(_id);
			std::string n = m ? m->name : "machine " + std::to_string(_id);
			if(n.rfind("SWAVE-", 0) == 0)
				return "SW-" + n.substr(6);
			return n.rfind("DPRO-", 0) == 0 ? "DP-" + n.substr(5) : n;
		};
		auto rest = stored;
		const auto tracks = [&](const ed::MmKit& _now, const ed::MmKit& _was, ed::MmKit& _rest, const size_t _first)
		{
			for(size_t t = 0; t < ed::MmKit::g_tracks; ++t)
			{
				const bool second = _first >= 6 * (1 + ed::g_mmLayers);
				c.named((second ? "sound B of track " : "track ") + std::to_string(second ? _first + t - 17 : _first + t + 1), machine(_now.machines[t]),
					machine(_was.machines[t]), !(_now.tracks[t] == _was.tracks[t]), _now.levels[t] != _was.levels[t]);
				_rest.machines[t] = _now.machines[t];
				_rest.tracks[t] = _now.tracks[t];
				_rest.levels[t] = _now.levels[t];
			}
		};
		tracks(*working, stored, rest, 0);
		for(size_t l = 0; l < std::min(working->more.size(), stored.more.size()); ++l)
			tracks(working->more[l], stored.more[l], rest.more[l], 6 * (l + 1));
		if(kitNameText(*working) != kitNameText(stored))
			c.add("the name");
		rest.name = working->name;
		ed::mmSyncLayers(rest);
		if(ed::mmKitRawAll(rest) != ed::mmKitRawAll(*working))
			c.add("the routing, trig or assign settings");
		return c.sentence();
	}


	// SET ACTIVE GLOBAL (0x56); the editor's choice is timed from here (m_chosenSentMs)
	void MmMachine::sendActiveGlobal(const int _slot)
	{
		m_port.sendSysex(ed::mmSetActiveGlobal(static_cast<uint8_t>(_slot & 7)));
		if(_slot == m_chosenGlobal)
			m_chosenSentMs = clock();
	}

	void MmMachine::tick(const double _now, const Documents& _view)
	{
		// 0.3.4: cable speed only while the sequencer plays
		m_stream.setPlaying(m_playing, _now);
		m_stream.pump(_now);
		// liveErase: no word from the page that Delete is still held: EXIT up
		if(m_exitHeld && _now - m_exitSeenMs > g_eraseQuietMs)
			releaseExit();
		pumpSequence(_now);
		// The emulator takes requests once its start screen is gone; over HW MIDI the status polls
		// are what finds the machine.
		if(!m_profile.wire && !ready())
		{
			noteReadsHeld(_now, m_loads.idle() ? "" : "machine not ready", 0);
			return;
		}
		// Status: once a second, four times while a pattern is queued, ten while our own engine plays a song (its rows
		// change the pattern); not while a waveform's dump may be coming (B-195).
		const bool ownSong = m_profile.freeDumps && m_playing && m_songMode == 1;
		if(_now - m_lastStatusMs > (ownSong ? 100 : m_queuedPattern >= 0 ? 250 : 1000) && !waveDumpComing(_now))
		{
			m_lastStatusMs = _now;
			requestStatus();
		}
		// B-071: two 0x56 that go at different times. A slot the person chose goes before the SYSEX RECV macro may
		// start (its cursor goes to that slot, B-067); the active global made active again to apply a dump of it goes
		// after the macro, once RECV is left: sent before, while that dump still waits for the macro, the machine
		// applies the old contents and then only stores the new ones (mmDeskFirmwareTest span, base 13 span 6).
		const bool recvIdle = m_profile.wire || m_recv.state() == RecvSession::State::Idle;
		if(m_chooseGlobal >= 0 && recvIdle)
		{
			sendActiveGlobal(m_chooseGlobal);
			m_chooseGlobal = -1;
		}
		pumpWaves(_now);
		pumpRecv(_now);
		// and not while a dump still waits for the macro (telemetry not valid yet: the session stays Idle with it)
		if(m_activateGlobal >= 0 && (m_profile.wire || (m_recv.state() == RecvSession::State::Idle && m_recv.queued() == 0)))
		{
			sendActiveGlobal(m_activateGlobal);
			m_activateGlobal = -1;
			m_clockGlobal = false;
		}
		pumpTranspose(_view);
		pumpTransport();
		pumpMidiMutes();
		pumpRecord(_now, _view);
		pumpAfterAccept(_now, _view);
		pumpChain();
		pumpTracks(_view);
		pumpSongReload(_now);
		if(!waveDumpComing(_now))
			pumpLoads(_now);
		else
			noteReadsHeld(_now, m_loads.idle() ? "" : "wave dump coming", m_waveDumpUntilMs - _now);
		if(m_restoreKit >= 0)
			restoreWorkingKit(_view);
		applyWorkingKit(_now, _view);
		pumpPushes(_now);
		publishTransport(_now, readWhileRecording(_now, _view));
		if(m_live.in(_now))
			takeIsIn();
	}

	bool MmMachine::songDelivered() const
	{
		return m_profile.wire || m_curSong < 0 || (!m_pushes.busy({Kind::Song, static_cast<uint8_t>(m_curSong)})
			&& m_recv.state() == RecvSession::State::Idle && m_recv.queued() == 0 && m_stream.waiting() == 0);
	}

	// 0.3.5: the firmware plays the song it loaded; a dump into the current song's slot is heard after LOAD SONG,
	// which it takes only while stopped. Once the dumps have landed (SYSEX RECV done, nothing pending) and the machine
	// is stopped in SONG mode, the desk loads the song again by itself; a playing or
	// paused machine (B-210), or one that waits for a standing DAW's clock, gets it at its next stop.
	void MmMachine::pumpSongReload(const double _now)
	{
		if(m_recv.state() != RecvSession::State::Idle || m_recv.queued() > 0)
			m_recvHeldMs = _now;
		if(!m_songReloadNeeded || m_curSong < 0)
			return;
		if(m_playing || m_paused || waitsForClock() || m_songMode != 1 || _now - m_songEditedMs < g_songReloadQuietMs || busy() || !m_stream.open()
			|| m_recv.state() != RecvSession::State::Idle || m_stream.waiting() > 0 || m_recv.queued() > 0)
			return;
		// B-202: not between two edits: the next one comes soon after SYSEX RECV left (a row's + pressed again)
		if(_now - m_recvHeldMs < g_songReloadRecvIdleMs)
			return;
		loadEditedSong(_now);
	}

	void MmMachine::loadEditedSong(const double _now)
	{
		m_port.sendSysex(ed::mmLoadSong(static_cast<uint8_t>(m_curSong)));
		m_songLoadSentMs = _now;
		m_songReloadNeeded = false;
		askTaken(_now);
		m_lastStatusMs = _now;
	}

	bool MmMachine::songWaitsForLoad() const
	{
		return m_songReloadNeeded && m_curSong >= 0 && !m_profile.wire && !m_playing && !m_paused && !waitsForClock()
			&& (m_songMode == 1 || (m_songModeAskedMs >= 0 && now() - m_songModeAskedMs < 1000));
	}

	// PLAY starts the song the page shows: an edit of it not loaded yet is loaded first (pumpSongReload would do it only
	// seconds later), once it has landed. True when PLAY may go: nothing to load, or the machine answered after LOAD SONG.
	bool MmMachine::songIsIn()
	{
		if(!taken() || (m_songMode == 1 && kitBeingSaved()))
			return false;
		if(!songWaitsForLoad())
			return true;
		if(songDelivered() && m_stream.open() && now() >= m_keysUntilMs)
			loadEditedSong(now());
		return false;
	}

	// Keys and messages reach the machine on two ways, so a key can pass a message sent before it: what a key must not pass
	// is followed by status requests, and the key waits until those are answered (taken), a second at most.
	void MmMachine::askTaken(const double _now)
	{
		requestStatus();
		m_takenAt = m_statusAsked;
		m_takenAskedMs = _now;
	}

	bool MmMachine::taken()
	{
		if(!m_takenAt)
			return true;
		if(now() - m_takenAskedMs >= 1000)
			m_statusAsked = m_wire.statusReplies;	// an answer was lost: count from here
		else if(static_cast<int32_t>(m_wire.statusReplies - *m_takenAt) < 0)
			return false;
		m_takenAt.reset();
		return true;
	}

	// The playhead, at most every g_telemetryMinMs, and the recording mode when it changes (the transport).
	void MmMachine::publishTransport(const double _now, const bool _recordChanged)
	{
		if(!m_tel.valid)
			return;
		// STEP RECORDING: the cursor (RAM) moves without the playhead; a move is news too
		// every look, not only when the page is told: a stop shorter than g_telemetryMinMs starts a new pass too (B-213)
		const int row = m_songRow.update(m_tel.songRow, m_tel.step, m_playing);
		const int cursor = m_tel.recording == 3 ? m_tel.stepCursor : -1;
		const auto due = telemetryDue(m_telemetryOut, m_tel.step, m_playing, _recordChanged || cursor != m_stepCursorSent, _now, g_telemetryMinMs);
		if(!due)
			return;
		m_telemetryOut = *due;
		m_stepCursorSent = cursor;
		static const char* modes[] = {"off", "grid", "live", "step"};
		Value t = Value::object();
		t.set("step", m_tel.step);
		t.set("pattern", m_tel.pattern >= 0 ? Value(m_tel.pattern) : Value());
		t.set("playing", m_playing);
		t.set("record", m_tel.recording < 0 || m_tel.recording > 3 ? Value() : Value(modes[m_tel.recording]));
		t.set("stepAt", cursor >= 0 ? Value(cursor) : Value());
		t.set("songRow", row >= 0 ? Value(row) : Value());
		// MM-271: the song's played steps, the EDIT SONG header's bars and beats (while a song plays)
		t.set("songSteps", row >= 0 && m_tel.songSteps >= 0 ? Value(m_tel.songSteps) : Value());
		publishTelemetry(std::move(t));
	}

	// ---- the machine document ----

	// How many notes a chord of track _t can have: the machine's six, on our own engine as many as tracks are free.
	int MmMachine::polyVoices(const Documents& _view, const int _t) const
	{
		constexpr auto six = static_cast<int>(ed::g_mmChordVoices);
		if(m_profile.tracks <= 6 || !extras())
			return six;
		const auto playing = _view.patterns.find(static_cast<uint8_t>(m_curPattern));
		const auto* const kit = _view.workingKitOf(m_curKit);
		if(m_curPattern < 0 || playing == _view.patterns.end() || !kit || !ed::mmIsSynth(_t))
			return six;
		// VOICES: the track has places of its own
		if(kit->more.size() == ed::g_mmKitLayers)
		{
			const auto b = ed::mmSecondOf(_t);
			if(const int more = kit->more[static_cast<size_t>(ed::mmLayerOf(b))].tracks[static_cast<size_t>(ed::mmLayerTrack(b))].midi[ed::MmSecondVoices])
				return std::min(more + 1, six);
		}
		const auto next = m_queuedPattern < 0 ? _view.patterns.end() : _view.patterns.find(static_cast<uint8_t>(m_queuedPattern));
		return static_cast<int>(ed::mmChordVoices(*kit, playing->second, next == _view.patterns.end() ? nullptr : &next->second,
			static_cast<size_t>(ed::mmPlaceOf(_t))).size());
	}

	// "sound B or effects on T1, T3; notes on T8"
	std::string MmMachine::extrasUsed(const Documents& _view) const
	{
		const auto list = [](const char* _what, const auto& _has, const int _from, const int _to)
		{
			std::string s;
			for(int place = _from; place < _to; ++place)
				if(_has(ed::mmTrackAt(place)))
					s += (s.empty() ? std::string(_what) : std::string(", ")) + "T" + std::to_string(place + 1);
			return s;
		};
		std::string used;
		if(const auto* const kit = _view.workingKitOf(m_curKit); kit && kit->more.size() == ed::g_mmKitLayers)
			used = list("sound B or effects on ", [&](const int _t)
			{
				const auto b = ed::mmSecondOf(_t);
				const auto& track = kit->more[ed::mmLayerOf(b)].tracks[ed::mmLayerTrack(b)];
				return track.midi[ed::MmSecondOn] || track.midi[ed::MmSecondDrive] || track.midi[ed::MmSecondWide] || track.midi[ed::MmSecondSpace]
					|| track.midi[ed::MmSecondVoices] || track.multiEnv[ed::MmTextureNoise] || track.multiEnv[ed::MmTextureBreathe]
					|| track.multiEnv[ed::MmTextureVary] || track.multiEnv[ed::MmTextureWear];
			}, 0, 6);
		if(const auto p = _view.patterns.find(static_cast<uint8_t>(m_curPattern)); m_curPattern >= 0 && p != _view.patterns.end() && !p->second.more.empty())
			if(const auto notes = list("notes on ", [&](const int _t)
			{
				const auto& l = p->second.more[ed::mmLayerOf(_t)];
				const auto n = ed::mmLayerTrack(_t);
				return (l.amp[n] | l.filter[n] | l.lfo[n] | l.pitch[n]) != 0;
			}, 6, 16);
				!notes.empty())
				used += (used.empty() ? "" : "; ") + notes;
		return used;
	}

	Value MmMachine::state(const Documents& _view) const
	{
		Value d = Value::object();
		d.set("schema", "mm-desk/machine");
		d.set("version", 1);
		Value p = Value::object();
		p.set("current", m_curPattern < 0 ? Value() : Value(m_curPattern));
		p.set("queued", m_queuedPattern < 0 ? Value() : Value(m_queuedPattern));
		p.set("tracks", tracksDocument(_view));
		d.set("pattern", std::move(p));
		Value k = Value::object();
		k.set("current", m_curKit < 0 ? Value() : Value(m_curKit));
		k.set("working", deskCore::kitStateName(kitState(_view)));
		d.set("kit", std::move(k));
		Value s = Value::object();
		s.set("current", m_curSong < 0 ? Value() : Value(m_curSong));
		s.set("songMode", m_songMode < 0 ? Value() : Value(m_songMode == 1));
		s.set("reloadNeeded", m_songReloadNeeded);
		s.set("slots", songs());
		d.set("song", std::move(s));
		Value g = Value::object();
		g.set("current", m_curGlobal < 0 ? Value() : Value(m_curGlobal));
		d.set("global", std::move(g));
		// DESIGN-UNIFY.md 4.4: the tempo, the mutes and POLY are memory's, but a value the editor set is
		// said from the moment its command is taken until memory shows it (or settleMs passed: memory wins)
		const double t = clock();
		// 30-300 BPM in firmware units (x 24); anything else is not a tempo yet (boot).
		const auto tempo = m_expectTempo.shown(tempoInMemory(), t, m_profile.settleMs);
		d.set("tempo", tempo ? Value(*tempo / 24.0) : Value());
		// MM-P4: the machine's own mutes (RAM; made on its panel too) and its audio mode
		Value mutes = Value::object();
		int bits = 0;
		for(size_t i = 0; i < m_expectMute.size(); ++i)
			bits |= m_expectMute[i].shown(muteInMemory(static_cast<int>(i)), t, m_profile.settleMs).value_or(false) ? 1 << i : 0;
		mutes.set("synth", m_tel.mutes < 0 ? Value() : Value(bits & 0x3f));
		mutes.set("midi", m_tel.mutes < 0 ? Value() : Value((bits >> 6) & 0x3f));
		if(m_profile.tracks > 6)
			mutes.set("more", m_tel.mutes < 0 ? Value() : Value(bits >> ed::g_mmMoreFirst));	// bit n: track 12 + n (T7-T16)
		d.set("mutes", std::move(mutes));
		const auto poly = m_expectPoly.shown(polyInMemory(), t, m_profile.settleMs);
		d.set("poly", poly ? Value(*poly) : Value());
		// 0.6 wave 9: the track in focus, the one POLY plays (status 0x22); the TRACK the editor pressed until it shows
		const auto focus = m_expectFocus.shown(focusInMemory(), t, m_profile.settleMs);
		d.set("focus", focus ? Value(*focus) : Value());
		d.set("polyVoices", polyVoices(_view, focus.value_or(-1)));
		// MM-P8: the machine's own chain and BANK GROUP (RAM), as the Machinedrum's machine.desk
		Value desk = Value::object();
		if(m_tel.chainKnown)
		{
			Value chain = Value::object();
			chain.set("active", m_tel.chain.active);
			chain.set("next", m_tel.chain.next);
			Value list = Value::array();
			for(const auto p : m_tel.chain.patterns)
				list.push(static_cast<int>(p));
			chain.set("patterns", std::move(list));
			desk.set("chain", std::move(chain));
		}
		else
			desk.set("chain", Value());
		desk.set("bankGroup", m_tel.bankGroup);
		if(m_recLock)
		{
			Value l = Value::object();
			l.set("track", m_recLock->track);
			l.set("param", m_recLock->param);
			l.set("step", m_recLock->step);
			desk.set("recLock", std::move(l));
		}
		else
			desk.set("recLock", Value());
		d.set("desk", std::move(desk));
		Value r = Value::object();
		r.set("state", manualDumps() ? (m_manual.empty() ? "idle" : "waitingUser") : m_recv.stateName());
		r.set("waiting", static_cast<unsigned long>(m_manual.size()));
		size_t inFlight = 0;
		for(const auto& [ref, push] : m_pushes)
			inFlight += push.slot.busy();
		r.set("sending", static_cast<unsigned long>(inFlight));
		r.set("received", static_cast<unsigned long>(m_tel.recvCount));
		r.set("errors", static_cast<unsigned long>(m_tel.recvErrors));
		d.set("recv", std::move(r));
		// done: the slots read, plus those whose read was given up (failed), so the progress ends; the working
		// kit is no slot.
		Value l = Value::object();
		const size_t read = knownCount() - (known({Kind::WorkingKit, 0}) ? 1 : 0);
		l.set("done", static_cast<unsigned long>(read + unreadCount()));
		l.set("failed", static_cast<unsigned long>(unreadCount()));
		int total = 0;
		for(const auto& k : MmModel::kinds())
			if(k.loadable)
				total += k.kind == Kind::Song ? songs() : k.slots;
		l.set("total", total);
		d.set("loading", std::move(l));
		d.set("roundTripMs", m_lastRoundTripMs);
		return d;
	}

	Value MmMachine::status() const
	{
		Value v = Value::object();
		v.set("pattern", m_curPattern);
		v.set("kit", m_curKit);
		v.set("song", m_curSong);
		v.set("global", m_curGlobal);
		v.set("loaded", static_cast<int>(knownCount()));
		v.set("recv", m_recv.stateName());
		v.set("parked", m_recv.parked());
		// B-195: what holds the panel sessions (the DigiPRO manager's and SYSEX RECV's), in the log's status lines
		v.set("recvQueued", static_cast<int>(m_recv.queued()));
		v.set("waves", m_waveRecv.stateName());
		v.set("wavesQueued", static_cast<int>(m_waveRecv.queued()));
		v.set("screen", static_cast<int>(m_tel.screen));
		v.set("keysWaitMs", std::max(0.0, m_keysUntilMs - now()));
		v.set("streamSending", m_stream.sending(now()));
		v.set("roundTripMs", m_lastRoundTripMs);
		v.set("hostClock", m_hostClock.on);
		// The active global as the documents say it is what the machine runs on: false from its dump until it was made active
		// again (0x56), which waits until SYSEX RECV is left (RecvSession). Till then the machine plays by the
		// old settings: with CLOCK IN and TRANSPORT IN new in it, a Start is lost.
		v.set("globalApplied", m_activateGlobal < 0 && m_chooseGlobal < 0 && !(m_curGlobal >= 0 && m_pushes.busy({Kind::Global, static_cast<uint8_t>(m_curGlobal & 7)})));
		// B-202: SYSEX RECV's counts (a dump the firmware refused is an error) and the last read-back answered with an
		// older document, with how long ago
		v.set("recvTaken", static_cast<int>(m_tel.recvCount));
		v.set("recvErrors", static_cast<int>(m_tel.recvErrors));
		v.set("olderReplies", m_olderReplies);
		if(!m_olderReply.empty())
			v.set("olderReply", m_olderReply + ", " + std::to_string(static_cast<int>(now() - m_olderReplyMs)) + " ms ago");
		if(!m_lastReply.empty())
			v.set("lastReply", m_lastReply + ", " + std::to_string(static_cast<int>(now() - m_lastReplyMs)) + " ms ago");
		// B-202 (CI run 41475648487: a read-back with no reply at all): each read-back still waiting, with the requests
		// sent for it and the replies of its document since it was asked; the read in flight; the desk's last LOAD SONG
		std::string waiting;
		for(const auto& [ref, t] : m_readBackTrace)
		{
			const auto* push = m_pushes.find(ref);
			if(!push || !push->slot.busy() || !push->slot.asked())
				continue;
			waiting += (waiting.empty() ? "" : "; ") + std::string(kindName(ref.kind)) + " " + std::to_string(ref.slot + 1) + ": "
				+ std::to_string(t.requests) + " requests, " + std::to_string(t.replies) + " replies in "
				+ std::to_string(static_cast<int>(now() - t.askedMs)) + " ms" + (t.lost ? ", asked again " + std::to_string(t.lost) + "x" : "");
		}
		if(!waiting.empty())
			v.set("readBack", waiting);
		if(const auto& l = m_loads.loading())
			v.set("reading", std::string(kindName(l->kind)) + " " + std::to_string(l->slot + 1));
		// B-202: the reads waiting their turn (a read-back's among them, or not)
		if(const auto queued = m_loads.pending() - (m_loads.loading() ? 1 : 0))
			v.set("readsQueued", static_cast<int>(queued));
		if(m_songLoadSentMs >= 0)
			v.set("songLoadMsAgo", static_cast<int>(now() - m_songLoadSentMs));
		// B-202 (full CI run 41593074249: readsQueued 1, nothing in flight, no request for 13 s): why the queue sends nothing
		if(!m_readsHeldWhy.empty() && !m_loads.idle())
			v.set("readsHeld", m_readsHeldWhy + " (" + std::to_string(static_cast<int>(m_readsHeldMoreMs)) + " ms more) for "
				+ std::to_string(static_cast<int>(now() - m_readsHeldSinceMs)) + " ms, loads pumped "
				+ std::to_string(static_cast<int>(now() - m_loadsPumpedMs)) + " ms ago");
		return v;
	}
}
