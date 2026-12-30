// MmMachine: the machine commands (handlers()), the questions before them (askers()), the panel keys and the
// STOP/LOAD/PLAY sequence. Split from mmDeskMachine.cpp along the MD's seams (review finding 9).
#include "mmDeskMachineParts.h"

#include "elektronData/mmCommands.h"
#include "elektronData/mmVoices.h"

#include <cmath>

namespace mmDesk
{
	using namespace parts;

	// What a kit command would lose asks first (the core sends it again with force): one question
	// function per command that has one.
	const std::map<std::string, MmMachine::Handler>& MmMachine::askers()
	{
		static const std::map<std::string, Handler> map{{"loadKit", &MmMachine::askLoadKit}, {"saveKit", &MmMachine::askSaveKit}, {"loadUndoKit", &MmMachine::askLoadUndoKit},
			{"select", &MmMachine::askSelect}, {"chain", &MmMachine::askChain}, {"play", &MmMachine::askPlay}, {"saveSong", &MmMachine::askSaveSong},
			{"pause", &MmMachine::askPause}, {"resume", &MmMachine::askPause}, {"playFrom", &MmMachine::askPlayFrom}, {"seqMode", &MmMachine::askSong}};
		return map;
	}

	std::vector<std::string> MmMachine::commandsAsking()
	{
		std::vector<std::string> ops;
		for(const auto& [op, h] : askers())
			ops.push_back(op);
		return ops;
	}

	Outcome MmMachine::askFor(const Value& _command, const Documents& _view)
	{
		const auto it = askers().find(deskCore::opOf(_command));
		return it == askers().end() ? ok() : (this->*(it->second))(_command, _view);
	}


	// LOAD KIT (the playing kit's: a reload) drops the unsaved edits of the kit that plays.
	Outcome MmMachine::askLoadKit(const Value& _command, const Documents& _view)
	{
		const auto k = num(_command, "k", m_curKit);
		if(kitState(_view) != deskCore::KitState::Edited)
			return ok();
		if(k == m_curKit)
			return ask("reloadKit", "Reload <b>" + kitLabel(_view, k) + "</b> from the machine? Your edits go to its UNDO KIT." + kitChanges(_view),
				"Reload (discard edits)");
		auto o = ask("loadKit", "Load <b>" + kitLabel(_view, k) + "</b>? Your edits to <b>" + kitLabel(_view, m_curKit)
			+ "</b> are not saved on the machine. Without saving, they go to its UNDO KIT." + kitChanges(_view), "Load without saving");
		// Save and load (MM-PORT-PLAN f, as the Machinedrum's): SAVE KIT to the current slot, then LOAD KIT
		// with force (the wire keeps their order).
		Value save = Value::object();
		save.set("op", "saveKit");
		o.ask->alternatives.push_back({"Save and load", {std::move(save)}});
		return o;
	}

	// MM-102: the UNDO KIT drops the unsaved edits of the kit that plays (the machine keeps them nowhere; measured,
	// gapProbesFirmwareTest w12undo)
	Outcome MmMachine::askLoadUndoKit(const Value&, const Documents& _view)
	{
		if(kitState(_view) != deskCore::KitState::Edited)
			return ok();
		return ask("loadUndoKit", "<b>" + kitLabel(_view, m_curKit) + "</b> has unsaved changes. Load the UNDO KIT? The machine does not keep"
			" these edits: they are lost." + kitChanges(_view), "Load the UNDO KIT");
	}

	// A pattern that links another kit loads it: the unsaved edits of the kit that plays are lost.
	Outcome MmMachine::askSelect(const Value& _command, const Documents& _view)
	{
		const auto p = num(_command, "p");
		Outcome chain;
		// MM-P8: a pick ends the machine's chain (manual 1-46), so it asks first
		if(chained())
		{
			std::string list;
			for(const auto c : m_tel.chain.patterns)
				list += (list.empty() ? "" : " » ") + ed::mmPatternName(c);
			chain = ask("breakChain", "Picking <b>" + ed::mmPatternName(static_cast<uint8_t>(p)) + "</b> ends the chain <b>" + list + "</b>, as on the machine.",
				"Pick it, end the chain");
			chain.ask->details.set("p", p);
		}
		const auto it = _view.patterns.find(static_cast<uint8_t>(p));
		// B-053: only a pick in banks A-D loads the kit it links (pickLoadsKit)
		if(!pickLoadsKit(p) || kitState(_view) != deskCore::KitState::Edited)
			return chain;
		// not read yet: the kit it links, and so whether the edits are lost, is not known
		if(it == _view.patterns.end())
		{
			request({Kind::Pattern, static_cast<uint8_t>(p)}, true);
			return refuse(ed::mmPatternName(static_cast<uint8_t>(p)) + " is still being read from the machine, and the kit has unsaved changes it may drop."
				" Try again in a moment.");
		}
		if(static_cast<int>(it->second.kit) == m_curKit)
			return chain;
		Outcome o = ask("discardKit", "<b>" + ed::mmPatternName(static_cast<uint8_t>(p)) + "</b> uses kit <b>" + kitLabel(_view, it->second.kit)
			+ "</b>. Your edits to <b>" + kitLabel(_view, m_curKit) + "</b> are not saved on the machine and will be lost." + kitChanges(_view), "Switch and lose edits");
		o.ask->details.set("p", p);
		o.ask->details.set("kit", m_curKit);
		o.ask->details.set("target", static_cast<int>(it->second.kit));
		// SAVE KIT to its own slot, then the pattern (the wire keeps their order)
		Value save = Value::object();
		save.set("op", "saveKit");
		o.ask->alternatives.push_back({"Save it, then change", {std::move(save)}});
		return deskCore::withAsk(std::move(chain), o);
	}

	// A chain loads the kit of each of its patterns, as a pick does.
	Outcome MmMachine::askChain(const Value& _command, const Documents& _view)
	{
		return askKitsOf(deskCore::chainPatterns(_command), _view, "chain", "Chain and lose edits", "Save it, then chain");
	}

	// So does a song that starts: with the first row or with one after it.
	Outcome MmMachine::askSong(const Value& _command, const Documents& _view)
	{
		const auto op = deskCore::opOf(_command);
		if(op == "play" ? m_songMode != 1 : op == "seqMode" && (!flag(_command, "song") || !m_playing))
			return ok();
		const auto song = m_curSong < 0 ? _view.songs.end() : _view.songs.find(static_cast<uint8_t>(m_curSong));
		if(song == _view.songs.end())
			return ok();
		std::vector<int> patterns;
		for(const auto& row : song->second.rows)
		{
			if(row.pattern() == ed::MmSong::g_end)
				break;
			if(row.pattern() < 128)
				patterns.push_back(row.pattern());
		}
		return askKitsOf(patterns, _view, "song", "Play and lose edits", "Save it, then play");
	}

	Outcome MmMachine::askKitsOf(const std::vector<int>& _patterns, const Documents& _view, const std::string& _what, const std::string& _confirm, const std::string& _save)
	{
		if(kitState(_view) != deskCore::KitState::Edited)
			return ok();
		for(const auto p : _patterns)
		{
			if(p < 0 || p > 127)
				return ok();	// the command says what is wrong
			if(!pickLoadsKit(p))
				continue;
			const auto slot = static_cast<uint8_t>(p);
			const auto it = _view.patterns.find(slot);
			if(it == _view.patterns.end())
			{
				request({Kind::Pattern, slot}, true);
				return refuse(ed::mmPatternName(slot) + " is still being read from the machine, and the kit has unsaved changes it may drop."
					" Try again in a moment.");
			}
			if(static_cast<int>(it->second.kit) == m_curKit)
				continue;
			Outcome o = ask("discardKit", "<b>" + ed::mmPatternName(slot) + "</b> in the " + _what + " uses kit <b>" + kitLabel(_view, it->second.kit) + "</b>. Your edits to <b>"
				+ kitLabel(_view, m_curKit) + "</b> are not saved on the machine and will be lost." + kitChanges(_view), _confirm.c_str());
			o.ask->details.set("kit", m_curKit);
			Value save = Value::object();
			save.set("op", "saveKit");
			o.ask->alternatives.push_back({_save, {std::move(save)}});
			return o;
		}
		return ok();
	}

	// SAVE KIT n over another slot that holds a kit.
	Outcome MmMachine::askSaveKit(const Value& _command, const Documents& _view)
	{
		const auto k = num(_command, "k", m_curKit);
		if(k == m_curKit || k < 0)
			return ok();
		const auto it = _view.kits.find(static_cast<uint8_t>(k));
		if(it == _view.kits.end())
		{
			request({Kind::Kit, static_cast<uint8_t>(k)}, true);
			return refuse("Kit " + std::to_string(k + 1) + " is still being read from the machine: it may hold a kit. Try again in a moment.");
		}
		if(kitIsEmpty(it->second))
			return ok();
		return ask("overwriteSlot", "Overwrite <b>" + kitLabel(_view, k) + "</b> with the kit that plays, <b>" + kitLabel(_view, m_curKit)
			+ "</b>? The machine keeps the overwritten kit in its UNDO KIT.", "Overwrite");
	}

	// SAVE SONG stores the song the machine holds. The desk's edits are dumps into the slot and the machine loads them
	// only when it is stopped in SONG mode (pumpSongReload), so until then it would store its older song over them:
	// asked first, with the way that loses nothing (load the edits, then save) when the machine is stopped (B-210: paused
	// is not stopped, LOAD SONG is refused then).
	Outcome MmMachine::askSaveSong(const Value& _command, const Documents&)
	{
		const auto s = num(_command, "s", m_curSong);
		if(!m_songReloadNeeded || s != m_curSong || s < 0)
			return ok();
		auto o = ask("overwriteSlot", "<b>S" + std::string(s < 9 ? "0" : "") + std::to_string(s + 1) + "</b> was edited here and the machine has not loaded the edits yet:"
			" saving now stores the song the machine holds, without them.", "Save the machine's song");
		if(!m_playing && !m_paused && !waitsForClock())	// started: that load waits for its STOP, the save would go before it
		{
			Value load = Value::object();
			load.set("op", "loadSong");
			load.set("s", s);
			o.ask->alternatives.push_back({"Load the edits, then save", {std::move(load)}});
		}
		return o;
	}

	// Over MIDI PLAY is MIDI Start, which the machine ignores with CONTROL IN TRANSPORT IGNORE (the
	// factory global): offer to set it (MM-P4). Confirmed, cmdPlay writes it to the active global.
	Outcome MmMachine::askPlay(const Value& _m, const Documents& _view)
	{
		const auto* g = m_profile.wire ? activeGlobal(_view, m_curGlobal) : nullptr;
		if(!g || g->transportIn != 0 || m_pushes.busy({Kind::Global, g->position}))
			return askSong(_m, _view);
		return ask("transportIgnore", "PLAY is <b>MIDI Start</b> over MIDI. This Monomachine ignores it: <b>GLOBAL › CONTROL IN › "
			"TRANSPORT</b> is <b>IGNORE</b> in GLOBAL " + std::to_string(g->position + 1) + ". Set it to ACCEPT? It goes out as a global dump,"
			" so it waits for SYSEX RECV (SEND in the pattern field).", "Set TRANSPORT to ACCEPT");
	}

	// PLAY or STOP that waited for the panel: pressed once it is free, given up after g_transportWaitMs.
	void MmMachine::pumpTransport()
	{
		if(!m_pendingTransport)
			return;
		if(waitClock() - m_pendingTransportMs > g_transportWaitMs)
		{
			m_pendingTransport.reset();
			return;
		}
		if(pressWaiting(*m_pendingTransport))
			m_pendingTransport.reset();
	}

	void MmMachine::waitTransport(const TransportWait _w)
	{
		m_hostStopWaits = false;	// the caller says when it is the host's
		m_pendingTransport = _w;
		m_pendingTransportMs = waitClock();
	}

	// The panel keys of a transport command; false while the panel is busy (nothing pressed). PLAY, STOP: also not while
	// an edit's dump waits for its read-back (B-099). Pause and resume press PLAY at once when the panel is free, as
	// before; the step watch follows what was pressed.
	bool MmMachine::pressWaiting(const TransportWait _w)
	{
		bool pressed = false;
		switch(_w)
		{
		case TransportWait::Play: pressed = songIsIn() && pressTransportKeys({Key::Play}); break;
		case TransportWait::Stop: pressed = pressTransportKeys({Key::Stop}); break;
		case TransportWait::Panic: pressed = pressKeys({Key::Stop, Key::Stop}); break;
		case TransportWait::Pause:
			if(!pressKeys({Key::Play}))
				return false;
			m_steps = pausedByEditor(m_steps);
			m_paused = true;
			return true;
		case TransportWait::Resume:
			pressed = pressKeys({Key::Play});
			if(pressed)
				m_steps = resumedByEditor(m_steps, now());
			break;
		}
		if(pressed)
			m_paused = false;
		return pressed;
	}


	bool MmMachine::pressKeys(const std::vector<Key>& _keys)
	{
		const auto s = m_recv.state();
		if(s == RecvSession::State::Entering || s == RecvSession::State::ToMain || s == RecvSession::State::Leaving)
			return false;
		// Parked on SYSEX RECV the keys work, but not while the machine is still taking a dump: a key pressed then is
		// lost (RECORD, PLAY, STOP, the MUTE window, BANK GROUP; measured: mmDeskFirmwareTest parked). Busy, as above.
		if(m_recv.taking())
			return false;
		// 0.9 wave 2: the panel is on its way to, on or back from DIGIPRO MGR: keys wait as for SYSEX RECV
		if(!m_waveRecv.quiet())
			return false;
		if(!m_port.pressKeys || !m_port.pressKeys(_keys))
			return false;
		size_t states = 0;
		for(const auto k : _keys)
		{
			states += static_cast<size_t>(keyStates(k));
			if(k == Key::Play || k == Key::Stop)
				m_started = k == Key::Play;
		}
		m_keysUntilMs = std::max(m_keysUntilMs, now()) + static_cast<double>(states) * g_keyStateMs + g_keysMarginMs;
		return true;
	}

	// B-099 (the 0.6 e2e run, mm-real-sequence-plays on the firmware): PLAY right after an edit was pressed while the
	// machine still took the edit's dump on SYSEX RECV and was lost (the page said the notes were there, the machine stood
	// still or played on without them until PLAY again). The RECV count says when the dump arrived, not when the machine
	// is done with it, and the editor's clock is not the machine's; the read-back is the machine's own answer that it
	// holds the dump (it answers the request after it). So the waiting transport keys go once no dump waits for its
	// read-back (a few hundred ms), or its read-back is late (g_transportSettleMs after it went: a read-back that does not
	// match keeps a push busy until it times out, which a key need not wait for).
	bool MmMachine::pressTransportKeys(const std::vector<Key>& _keys)
	{
		if(m_profile.freeDumps)
		{
			if(m_recv.queued() > 0 || m_pushes.anyUnsent() || !taken())
				return false;
		}
		else if(!m_profile.wire && m_pushes.anyBusyWithin(now(), g_transportSettleMs))
			return false;
		if(!pressKeys(_keys))
			return false;
		m_paused = false;	// B-210: PLAY goes on, STOP stops
		return true;
	}

	// ---- machine commands ----

	const std::map<std::string, MmMachine::Handler>& MmMachine::handlers()
	{
		static const std::map<std::string, Handler> map{
			{"load", &MmMachine::cmdLoad}, {"select", &MmMachine::cmdSelect}, {"loadKit", &MmMachine::cmdLoadKit}, {"loadUndoKit", &MmMachine::cmdLoadUndoKit},
			{"saveKit", &MmMachine::cmdSaveKit}, {"loadSong", &MmMachine::cmdLoadSong}, {"saveSong", &MmMachine::cmdSaveSong},
			{"tempo", &MmMachine::cmdTempo}, {"play", &MmMachine::cmdPlay}, {"stop", &MmMachine::cmdStop},
			{"mute", &MmMachine::cmdMute}, {"seqMode", &MmMachine::cmdSeqMode}, {"followHost", &MmMachine::cmdFollowHost}, {"muteMidi", &MmMachine::cmdMuteMidi},
			{"poly", &MmMachine::cmdPoly}, {"record", &MmMachine::cmdRecord}, {"liveErase", &MmMachine::cmdLiveErase}, {"stepKey", &MmMachine::cmdStepKey}, {"hwSend", &MmMachine::cmdHwSend},
			{"chain", &MmMachine::cmdChain}, {"chainClear", &MmMachine::cmdChainClear},
			{"noteOn", &MmMachine::cmdNoteOn}, {"noteOff", &MmMachine::cmdNoteOff}, {"globalSlot", &MmMachine::cmdGlobalSlot},
			{"pause", &MmMachine::cmdPause}, {"resume", &MmMachine::cmdResume}, {"playFrom", &MmMachine::cmdPlayFrom},
			{"panic", &MmMachine::cmdPanic}, {"nudge", &MmMachine::cmdNudge}};
		return map;
	}

	std::vector<std::string> MmMachine::commandsHandled()
	{
		std::vector<std::string> ops;
		for(const auto& [op, h] : handlers())
			ops.push_back(op);
		return ops;
	}

	Outcome MmMachine::command(const Value& _command, const Documents& _view)
	{
		const auto it = handlers().find(deskCore::opOf(_command));
		if(it == handlers().end())
			return refuse("unknown command " + deskCore::opOf(_command));
		return (this->*(it->second))(_command, _view);
	}

	std::string MmMachine::noSong(const int _s) const
	{
		return _s < 0 || _s > 23 ? "song 0-23" : "This firmware has " + std::to_string(songs()) + " songs: there is no song " + std::to_string(_s + 1) + ".";
	}

	Outcome MmMachine::cmdLoad(const Value& _m, const Documents&)
	{
		const auto* k = _m.find("kind");
		const auto kind = k && k->isString() ? kindFromName(k->asString()) : std::nullopt;
		if(!kind || *kind == Kind::WorkingKit)
			return refuse("kind: expected pattern, kit, song or global");
		const Ref ref{*kind, static_cast<uint8_t>(num(_m, "slot", 0))};
		if(!has(ref))
			return refuse(noSong(ref.slot));
		request(ref, true);
		return ok();
	}

	Outcome MmMachine::cmdSelect(const Value& _m, const Documents&)
	{
		const auto p = num(_m, "p");
		const bool playing = m_playing;
		// MM-P8: a pick ends a chain; one still waiting for its keys is not made. A SysEx LOAD PATTERN
		// leaves the machine's chain (the pattern plays once, then the chain goes on, measured): the pick
		// is the machine's own, BANK + its TRIG key, which ends it (the LOAD PATTERN below picks the same).
		m_chain.drop();
		if(chained() && canChain() && !pressBankTrigs({p}))
			return refuse("The panel did not take the keys that end the chain; try again.");
		if(flag(_m, "now") && playing)
		{
			// The machine only switches at the pattern end: STOP, LOAD PATTERN, PLAY, each when the
			// machine shows the one before (P6: in the adapter, not the page).
			m_sequence.start({{Act::Stop, 0, deskCore::Wait::Stopped, 0, 1000},
				{Act::SelectPattern, p, deskCore::Wait::PatternIs, p, 1000},
				{Act::Play}});
			pumpSequence(now());
			return ok();
		}
		m_port.sendSysex(ed::mmLoadPattern(static_cast<uint8_t>(p)));
		// The current pattern is what the machine reports; while it plays the switch waits for the
		// pattern end (the queue is the editor's request until status says so).
		m_queuedPattern = playing ? p : -1;
		requestStatus();
		m_lastStatusMs = now();
		if(!known({Kind::Pattern, static_cast<uint8_t>(p)}))
			request({Kind::Pattern, static_cast<uint8_t>(p)}, true);
		return ok(m_queuedPattern >= 0 ? "queued: starts at the pattern end" : "");
	}

	Outcome MmMachine::cmdLoadKit(const Value& _m, const Documents& _view)
	{
		const auto k = num(_m, "k", m_curKit);
		if(k == m_curKit && kitState(_view) == deskCore::KitState::Clean)
			return refuse("The kit that plays matches its saved slot. Nothing to reload.");
		return kitAction(k, false, _view);
	}
	Outcome MmMachine::cmdSaveKit(const Value& _m, const Documents& _view) { return kitAction(num(_m, "k", m_curKit), true, _view); }

	// MM-102: the UNDO KIT, the first entry of the machine's kit list, through the panel's keys (no SysEx reaches it;
	// LOAD KIT 64-127 loads those slots). Measured (gapProbesFirmwareTest w12undo): the kit last lost to a LOAD KIT or an
	// overwrite plays again, unsaved, its own slot current. The list opens on the current kit: k + 1 times UP. Memory
	// then shows the kit number and the kit.
	Outcome MmMachine::cmdLoadUndoKit(const Value&, const Documents&)
	{
		if(!m_profile.noUndoKit.empty())
			return refuse(m_profile.noUndoKit);
		if(!m_port.pressKeys)
			return refuse("The UNDO KIT has no MIDI message: on the machine, KIT > LOAD KIT, the first entry (00 UNDO KIT).");
		if(m_curKit < 0)
			return refuse("The kit that plays is not known yet");
		// the route starts on the main screen (or parked on SYSEX RECV, which the keys leave): not while recording,
		// not while a menu of the machine is open
		if(m_tel.recording > 0)
			return refuse("Not while recording: stop recording first, then load the UNDO KIT");
		if(m_tel.valid && m_tel.screen != Screen::Main && m_recv.state() != RecvSession::State::Parked)
			return refuse("A menu is open on the machine: close it (EXIT), then load the UNDO KIT");
		std::vector<Key> keys{Key::Kit, Key::Enter};
		keys.insert(keys.end(), static_cast<size_t>(m_curKit + 1), Key::Up);
		keys.push_back(Key::Enter);
		if(!pressKeys(keys))
			return refuse("The machine is busy (SYSEX RECV): try again in a moment");
		return ok("UNDO KIT loaded: the kit it came from is current again, unsaved. Save it to keep it");
	}

	// The kit that plays, also between LOAD KIT and the machine's word on it
	int MmMachine::kitThatPlays() const
	{
		return m_kitAsked >= 0 && now() - m_kitAskedMs < 1000 ? m_kitAsked : m_curKit;
	}

	// The editor's copy of the pattern that plays follows the machine's new link at once: an edit is a dump of the
	// whole pattern, and one with the link from before would bring the old kit back. An edit still on its way has that
	// link too: it goes again.
	void MmMachine::relinkPattern(const uint8_t _kit, const Documents& _view)
	{
		if(m_curPattern < 0 || m_songMode == 1 || m_queuedPattern >= 0 || m_tel.recording > 0)
			return;
		const auto it = _view.patterns.find(static_cast<uint8_t>(m_curPattern));
		if(it == _view.patterns.end() || it->second.kit == _kit)
			return;
		auto p = it->second;
		p.kit = _kit;
		ed::mmSyncLayers(p);
		const Ref ref{Kind::Pattern, static_cast<uint8_t>(m_curPattern)};
		auto* push = m_pushes.find(ref);
		if(!push || !push->slot.busy())
		{
			observe(p, deskCore::Source::Tracked);
			return;
		}
		if(push->parked)
			m_relinked = m_curPattern;
		else
			push->slot.abandon();
		pushDump(ref, ed::encodeMmPatternAll(p));
		settle(p, deskCore::Source::Tracked);
	}

	Outcome MmMachine::kitAction(const int _k, const bool _save, const Documents& _view)
	{
		if(_k < 0 || _k > 127)
			return refuse("kit 0-127");
		if(_save)
		{
			m_port.sendSysex(ed::mmSaveKit(static_cast<uint8_t>(_k)));
			m_kitSavedMs = now();
			request({Kind::Kit, static_cast<uint8_t>(_k)}, true);	// the stored slot now
		}
		else
		{
			m_port.sendSysex(ed::mmLoadKit(static_cast<uint8_t>(_k)));
			// Without memory (HW MIDI) a reload is known only from its slot: the kit that plays starts
			// over as the slot's next dump
			if(!m_profile.memory && _k == m_curKit)
			{
				m_working = deskCore::switched(m_working);
				request({Kind::Kit, static_cast<uint8_t>(_k)}, true);
			}
		}
		// The current kit is what the machine reports (status, memory). LOAD KIT and SAVE KIT relink the
		// current pattern to the kit (as on the MD): read it back; the firmware takes MIDI in order, so
		// the answer already shows the relink.
		requestStatus();
		m_lastStatusMs = now();
		m_kitAsked = _k;
		m_kitAskedMs = now();
		relinkPattern(static_cast<uint8_t>(_k), _view);
		if(m_curPattern >= 0)
			request({Kind::Pattern, static_cast<uint8_t>(m_curPattern)}, true);
		return ok();
	}

	Outcome MmMachine::cmdLoadSong(const Value& _m, const Documents&)
	{
		const auto s = num(_m, "s", m_curSong);
		if(s < 0 || s >= songs())
			return refuse(noSong(s));
		if(m_playing)
			return refuse("The machine loads a song only while stopped.");
		// B-210: paused (the editor's pause) is not stopped: the firmware keeps its song
		if(m_paused)
			return refuse("The machine is paused, and it loads a song only while stopped: press STOP, then load the song.");
		// B-214: an edit of this song still on its way: the machine would load the song before it, and "Load the edits, then
		// save" would store that one. The mark stays, so the desk loads the edited song itself (pumpSongReload).
		if(s == m_curSong && m_songReloadNeeded && (m_pushes.busy({Kind::Song, static_cast<uint8_t>(s)}) || !songDelivered()))
			return refuse("The machine is still taking your edit of this song. Try again in a moment.");
		if(waitsForClock())
		{
			if(!pressTransportKeys({Key::Stop}))
				return refuse(g_panelBusy);
			m_sequence.start({{Act::Wait, 0, deskCore::Wait::KeysThrough, 0, 1000}, {Act::LoadSong, s}});
			pumpSequence(now());
			return ok();
		}
		m_port.sendSysex(ed::mmLoadSong(static_cast<uint8_t>(s)));
		if(s == m_curSong)
			m_songReloadNeeded = false;
		requestStatus();	// the current song is what the machine reports
		m_lastStatusMs = now();
		return ok();
	}

	Outcome MmMachine::cmdSaveSong(const Value& _m, const Documents&)
	{
		const auto s = num(_m, "s", m_curSong);
		if(s < 0 || s >= songs())
			return refuse(noSong(s));
		m_port.sendSysex(ed::mmSaveSong(static_cast<uint8_t>(s)));
		request({Kind::Song, static_cast<uint8_t>(s)}, true);
		requestStatus();
		m_lastStatusMs = now();
		return ok();
	}

	Outcome MmMachine::cmdTempo(const Value& _m, const Documents&)
	{
		const auto bpm = _m.find("bpm")->asNumber();
		m_stream.sendLatest(0x7e000000, ed::mmSetTempo(bpm), false, clock());
		m_expectTempo = deskCore::FieldExpectation<int>::sent(static_cast<int>(std::lround(bpm * 24.0)), clock());
		return ok();
	}

	Outcome MmMachine::cmdPlay(const Value& _m, const Documents& _view)
	{
		const auto* g = activeGlobal(_view, m_curGlobal);
		// Over MIDI with TRANSPORT IGNORE, confirmed (askPlay): TRANSPORT ACCEPT in the active global, the
		// machine's own setting (as followHost: no undo step)
		const auto ref = g ? Ref{Kind::Global, g->position} : Ref{Kind::Global, 0};
		if(m_profile.wire && g && g->transportIn == 0 && flag(_m, "force") && !m_pushes.busy(ref))
		{
			auto accept = *g;
			accept.transportIn = 1;
			pushDump(ref, ed::encodeMmGlobal(accept));
			return ok("TRANSPORT ACCEPT waits for SYSEX RECV (SEND in the pattern field). Press PLAY again once it is in.");
		}
		if(m_reactivateGlobal && activeSlot() >= 0)
		{
			// HW MIDI: the active global was written while the machine was on SYSEX RECV, which applies
			// it only when made active again (P7): now, before MIDI Start
			sendActiveGlobal(activeSlot() & 7);
			m_reactivateGlobal = false;
		}
		if(!songIsIn() || !pressTransportKeys({Key::Play}))
		{
			// 0.3.4: the panel is busy taking an edit (SYSEX RECV): PLAY goes once it is free
			waitTransport(TransportWait::Play);
			return ok(g_transportWaits);
		}
		m_pendingTransport.reset();
		// P7: a machine that follows the host's clock (in a DAW) plays with the host's transport
		const bool follows = g && g->tempoSync == 1;
		return ok(follows ? "The machine follows the host: it plays when the host's transport runs." : "");
	}

	Outcome MmMachine::cmdStop(const Value&, const Documents&)
	{
		if(pressTransportKeys({Key::Stop}))
		{
			m_pendingTransport.reset();
			return ok();
		}
		// 0.3.4: the panel is busy taking an edit (SYSEX RECV): STOP goes once it is free
		waitTransport(TransportWait::Stop);
		return ok(g_transportWaits);
	}

	// P7, in a DAW: the machine follows the host's MIDI clock and Start/Stop (MmModel::hostFollowing). The
	// global goes out as a dump on SYSEX RECV (made active with 0x56 once it is read back, onDump): the
	// machine's own setting, not an edit, so no undo step.
	Outcome MmMachine::cmdFollowHost(const Value& _m, const Documents& _view)
	{
		if(m_curGlobal < 0)
			return ok();
		const auto ref = Ref{Kind::Global, static_cast<uint8_t>(m_curGlobal & 7)};
		const auto it = _view.globals.find(ref.slot);
		if(it == _view.globals.end() || m_pushes.busy(ref))
			return ok();
		if(const auto* s = _m.find("sync"); s && s->isNumber())
		{
			// Ableton Link went off: the clock settings the person had (mdLinkSession.h)
			m_hostClock = {};
			const int sync = static_cast<int>(s->asNumber());
			if(MmModel::syncIn(it->second) != sync)
			{
				m_clockGlobal = true;
				pushDump(ref, ed::encodeMmGlobal(MmModel::withSyncIn(it->second, sync)));
			}
			return ok();
		}
		if(flag(_m, "start"))
			m_hostClock = {};
		const auto g = MmModel::hostFollowing(it->second);
		// review 1 (I-026): MIDI SYNC CLOCK IN (with TRANSPORT IN) is the switch; the machine's own clock the person chose stays
		if(!m_hostClock.wants(!g, flag(_m, "project")))
			return ok(m_hostClock.on ? "" : "The machine runs on its own clock (GLOBAL " + std::to_string(ref.slot + 1) + ": CLOCK IN off)");
		m_clockGlobal = flag(_m, "start");	// Ableton Link goes on
		pushDump(ref, ed::encodeMmGlobal(*g));
		return ok("The machine follows the host's tempo and transport (GLOBAL " + std::to_string(ref.slot + 1) + ": MIDI SYNC CLOCK IN, TRANSPORT IN)");
	}

	// 0.3.5: the Song page's PATTERN | SONG switch: SET STATUS 0x10 (in the MM's Appendix C: over HW MIDI too), then
	// the status asked for; the page shows the machine's answer
	Outcome MmMachine::cmdSeqMode(const Value& _m, const Documents&)
	{
		const bool song = flag(_m, "song");
		m_songModeAskedMs = song ? now() : -1;
		m_port.sendSysex(ed::mmSetStatus(ed::MmStatus::SongMode, song ? 1 : 0));
		m_port.sendSysex(ed::mmStatusRequest(ed::MmStatus::SongMode));
		return ok(song ? "SONG mode: the machine plays the song." : "PATTERN mode: the machine plays the pattern.");
	}

	// B-051, F3: the GLOBAL page's slot keys: SET ACTIVE GLOBAL (0x56, not while the machine is on SYSEX RECV), then the
	// machine says which is active (status) and the editor reads that slot when it does not know it
	Outcome MmMachine::cmdGlobalSlot(const Value& _m, const Documents&)
	{
		const auto slot = static_cast<uint8_t>(num(_m, "slot") & 7);
		m_chosenGlobal = slot;
		m_chosenSentMs = -1;
		m_activateGlobal = -1;	// a re-activation of the old active global still waiting never goes over the choice (B-071)
		if(m_profile.wire || m_recv.state() == RecvSession::State::Idle)
			sendActiveGlobal(slot);
		else
			m_chooseGlobal = slot;
		m_port.sendSysex(ed::mmStatusRequest(ed::MmStatus::Global));
		if(!known({Kind::Global, slot}))
			request({Kind::Global, slot}, true);
		return ok("GLOBAL " + std::to_string(slot + 1) + " is active");
	}

	Outcome MmMachine::cmdMute(const Value& _m, const Documents& _view)
	{
		const auto t = num(_m, "t");
		if(!isTrack(t))
			return refuse(g_noSuchTrack);
		// B-026: a mute is the track's CC on the machine's channels: none when the base channel is OFF, and then the
		// page must not show a mute the machine never took
		// measured with a 2008 backup's global (CHANNEL SPAN 0): T3's mute CC muted T1 (elektronData::mmTrackChannel)
		if(const auto why = noChannelReason(_view, t); !why.empty())
			return refuse(why);
		const bool mute = flag(_m, "on");
		m_port.sendParam(static_cast<uint8_t>(t), 8, 0, mute ? 1 : 0);
		m_expectMute[static_cast<size_t>(t)] = deskCore::FieldExpectation<bool>::sent(mute, clock());
		return ok();
	}

	// MM-P4: a MIDI sequencer track's mute. The MUTE window (FUNCTION + BANK GROUP) and its TRIG 9-14
	// keys (each press toggles), pressed only when the mute the machine will have differs: memory's, or what
	// the keys still on their way make it (the expectation). Measured: a mute taken back at once was lost while
	// this compared with memory alone (the first keys not through yet, so "no change", then they muted it).
	// EXIT closes the window.
	Outcome MmMachine::cmdMuteMidi(const Value& _m, const Documents&)
	{
		if(!machineState())
			return refuse(capabilities().reason("midiMutes"));
		if(m_tel.mutes < 0)
			return refuse("The machine's mutes are not known yet.");
		const auto t = num(_m, "t");
		const bool mute = flag(_m, "on");
		const auto i = static_cast<size_t>(6 + t);
		m_pendingMidiMute[static_cast<size_t>(t)].reset();
		if(m_expectMute[i].shown(muteInMemory(6 + t), clock(), m_profile.settleMs) == std::optional<bool>(mute))
			return ok();
		if(!pressKeys({Key::MuteWindow, static_cast<Key>(static_cast<int>(Key::Trig9) + t), Key::Exit}))
		{
			// B-129: the panel is taking an edit (SYSEX RECV): the mute follows once it is free (pumpMidiMutes)
			m_pendingMidiMute[static_cast<size_t>(t)] = mute;
			m_pendingMidiMuteMs = waitClock();
			return ok(g_transportWaits);
		}
		m_expectMute[i] = deskCore::FieldExpectation<bool>::sent(mute, clock());
		return ok();
	}

	// B-129: the MIDI tracks' mutes that waited for the panel, pressed once it is free, one track a pump
	void MmMachine::pumpMidiMutes()
	{
		for(size_t t = 0; t < m_pendingMidiMute.size(); ++t)
		{
			auto& want = m_pendingMidiMute[t];
			if(!want)
				continue;
			if(waitClock() - m_pendingMidiMuteMs > g_transportWaitMs)
			{
				want.reset();
				continue;
			}
			const auto i = 6 + t;
			if(m_expectMute[i].shown(muteInMemory(static_cast<int>(i)), clock(), m_profile.settleMs) == want)
			{
				want.reset();
				continue;
			}
			if(!pressKeys({Key::MuteWindow, static_cast<Key>(static_cast<int>(Key::Trig9) + static_cast<int>(t)), Key::Exit}))
				return;
			m_expectMute[i] = deskCore::FieldExpectation<bool>::sent(*want, clock());
			want.reset();
			return;
		}
	}

	bool MmMachine::selectTrack(const int _t)
	{
		if(!ed::mmIsMore(_t))
			return pressKeys({static_cast<Key>(static_cast<int>(Key::Track1) + _t)});
		m_port.sendSysex(ed::mmOwn(ed::MmOwn::Select, {static_cast<uint8_t>(_t)}));	// T7-T16 have no TRACK key
		return true;
	}

	// MM-P4: POLY is the machine's audio mode, SET STATUS 0x20 (0 mono, 1 POLY), read back by status.
	// 0.6 wave 9 (B-064): POLY plays the track in focus (the TRACK keys) with six voices and silences the other five,
	// notes on their channels too (measured, gapProbesFirmwareTest p10). t: TRACK t first, so the track the page shows is
	// the one that plays; sent again while POLY is on, the TRACK key moves POLY there (measured; the first chord on the
	// new track can come out as one note, the next ones are chords: the firmware's, CC 123 or POLY off and on first do
	// not change it).
	Outcome MmMachine::cmdPoly(const Value& _m, const Documents& _view)
	{
		const bool poly = flag(_m, "on");
		std::string note;
		if(const auto t = num(_m, "t"); poly && t >= 0)
		{
			if(!isTrack(t))
				return refuse(g_noSuchTrack);
			if(!m_port.pressKeys)
				note = "POLY plays the track selected on the machine: press TRACK " + std::to_string(t + 1) + " there.";
			else if(!selectTrack(t))
				return refuse(g_panelBusy);
			else
				m_expectFocus = deskCore::FieldExpectation<int>::sent(t, clock());
		}
		m_port.sendSysex(ed::mmSetStatus(ed::MmStatus::Poly, poly ? 1 : 0));
		m_port.sendSysex(ed::mmStatusRequest(ed::MmStatus::Poly));
		m_expectPoly = deskCore::FieldExpectation<bool>::sent(poly, clock());
		if(poly && note.empty() && m_profile.tracks > 6)
			if(const auto voices = polyVoices(_view, num(_m, "t", focusInMemory().value_or(-1))); voices < static_cast<int>(ed::g_mmChordVoices))
				note = voices > 1 ? std::to_string(voices) + " notes at once: the other tracks are in use." : "One note at a time: every other track is in use.";
		return note.empty() ? ok() : ok(note);
	}

	void MmMachine::pumpSequence(const double _now)
	{
		if(!m_sequence.running())
			return;
		deskCore::SeqFacts f;
		f.playing = m_playing;
		f.statusReplies = m_wire.statusReplies;
		f.pattern = m_curPattern;
		f.songMode = m_songMode;
		f.delivered = songDelivered() && !kitBeingSaved();
		f.keysThrough = _now >= m_keysUntilMs;
		for(const auto& d : m_sequence.due(_now, f))
		{
			switch(d.action)
			{
			case Act::Stop: pressKeys({Key::Stop}); break;
			case Act::Play: pressKeys({Key::Play}); break;
			case Act::SelectPattern:
				m_port.sendSysex(ed::mmLoadPattern(static_cast<uint8_t>(d.arg)));
				m_queuedPattern = -1;
				requestStatus();
				m_lastStatusMs = _now;
				break;
			case Act::MidiStop:
			case Act::Wait:
			case Act::StopKey:
			case Act::SongMode:
			case Act::LoadSong:
			case Act::FromPosition:
				runTransportAct(d.action, d.arg);
				break;
			}
		}
	}
}
