// MmMachine: reading the machine: requests and the load queue, what the device says (SysEx, status,
// telemetry, the working kit's memory image) into observed documents. Split from mmDeskMachine.cpp (review finding 9).
#include "mmDeskMachineParts.h"

#include "elektronData/mmCommands.h"
#include "elektronData/mmDump.h"
#include "elektronData/mmLayers.h"
#include "elektronData/mmMachines.h"
#include "elektronData/syxImport.h"

#include "deskCore/deskPacer.h"

#include <algorithm>
#include <cstdio>

namespace mmDesk
{
	using namespace parts;
	using deskCore::Source;

	// ---- loading ----

	void MmMachine::request(const Ref& _r, const bool _urgent)
	{
		if(has(_r))
			m_loads.want(_r, _urgent);
	}

	void MmMachine::requestStatus()
	{
		for(const auto p : {ed::MmStatus::Pattern, ed::MmStatus::Kit, ed::MmStatus::Song, ed::MmStatus::Global, ed::MmStatus::SongMode,
			ed::MmStatus::Poly, ed::MmStatus::AudioTrack})
			m_port.sendSysex(ed::mmStatusRequest(p));
	}

	void MmMachine::pumpLoads(const double _now)
	{
		const auto& inFlight = m_loads.loading();
		const double timeout = g_loadTimeoutMs + (m_profile.wire && inFlight ? 1.5 * deskCore::DinPacer::wireMs(replyBytes(inFlight->kind)) : 0);
		m_loadsPumpedMs = _now;
		const auto& policy = m_profile.freeDumps ? g_fastLoadPolicy : g_loadPolicy;
		const auto step = m_loads.next(_now, timeout, true, policy);
		if(step.gaveUp)
			gaveUpLoad(*step.gaveUp);
		if(!step.send)
		{
			const auto held = m_loads.held(_now, policy);
			noteReadsHeld(_now, held && !m_loads.idle() ? held->why : "", held ? held->ms : 0);
		}
		else
		{
			noteReadsHeld(_now, "", 0);
			sendRequest(*step.send);
		}
		for(const auto& r : m_loads.ahead(_now, true, policy))
			sendRequest(r);
	}

	void MmMachine::sendRequest(const Ref& _r)
	{
		if(const auto t = m_readBackTrace.find(_r); t != m_readBackTrace.end())
			++t->second.requests;
		if(_r.kind == Kind::Pattern)
			m_live.asked(_r.slot);
		auto ask = _r.kind == Kind::Pattern ? ed::mmPatternRequest(_r.slot) : _r.kind == Kind::Kit ? ed::mmKitRequest(_r.slot)
			: _r.kind == Kind::Song ? ed::mmSongRequest(_r.slot) : ed::mmGlobalRequest(_r.slot);
		if(m_profile.tracks > 6 && _r.kind != Kind::Global)
			ask = ed::mmOwn(ed::MmOwn::Request, {ask[6], _r.slot});	// with T7-T16
		m_port.sendSysex(ask);
	}

	void MmMachine::noteReadsHeld(const double _now, const std::string& _why, const double _moreMs)
	{
		if(_why != m_readsHeldWhy)
			m_readsHeldSinceMs = _now;
		m_readsHeldWhy = _why;
		m_readsHeldMoreMs = _moreMs;
	}

	// A read with no reply after every resend and round (a slow wire, a cable pulled): the queue gave
	// it up. It counts as done but failed in the machine document's loading (so the progress ends); a
	// document the machine plays now is reported once (one given up in the background is reported when
	// it plays and is given up again), and a status reply asks for it again once its backoff is over
	// (onStatus). Another one stays unknown until it is wanted again.
	void MmMachine::gaveUpLoad(const Ref& _r)
	{
		gaveUpReading(_r, now());
		if(!current(_r) || !tellUnread(_r))
			return;
		fail(_r, std::string("The machine did not answer the request for ") + kindName(_r.kind) + " " + std::to_string(_r.slot + 1)
			+ ": it cannot be edited until it is read. The editor asks again.");
	}

	bool MmMachine::current(const Ref& _r) const
	{
		const auto is = [&](const int _cur) { return _cur >= 0 && deskCore::slotIn<MmModel>(_r.kind, _cur) == _r.slot; };
		switch(_r.kind)
		{
		case Kind::Pattern: return is(m_curPattern);
		case Kind::Kit: return is(m_curKit);
		case Kind::Song: return is(m_curSong);
		case Kind::Global: return is(m_curGlobal);
		case Kind::WorkingKit: return false;
		}
		return false;
	}

	// ---- device -> machine ----

	void MmMachine::onSysex(const Bytes& _m)
	{
		if(ed::mmOwnKind(_m) == ed::MmOwn::Document)
		{
			const auto first = ed::mmFirstDump(_m);
			m_wire.heard(now());
			if(first.size() < 15)
				return;
			const auto kind = first[6] == ed::g_mmPatternDump ? Kind::Pattern : first[6] == ed::g_mmKitDump ? Kind::Kit : Kind::Song;
			onDump({kind, deskCore::slotIn<MmModel>(kind, first[9])}, _m);
			return;
		}
		if(_m.size() < 8 || _m[0] != 0xf0 || _m[4] != ed::g_mmProductId)
			return;
		m_wire.heard(now());
		const auto cmd = _m[6];
		if(cmd == ed::g_mmWaveDump)	// B-195: the waveform's dump is in, the desk may ask the machine again
			m_waveDumpUntilMs = -1e9;
		if(cmd == 0x72)
		{
			if(const auto s = ed::parseMmStatusResponse(_m))
			{
				m_wire.statusReply(now());
				onStatus(static_cast<uint8_t>(s->param), s->value);
			}
			return;
		}
		if(cmd == ed::g_mmTracksDump)
		{
			onTracks(_m);
			return;
		}
		if(_m.size() < 15)
			return;
		// Our own engine answers the desk with whole documents (above). A dump as the machine has them went to somebody
		// else who asked (an import that reads back what it sent, the plug-in's parameters): it says nothing of T7-T16, so
		// the desk asks for the whole document.
		if(m_profile.tracks > 6 && cmd != ed::g_mmGlobalDump)
		{
			if(cmd == ed::g_mmPatternDump || cmd == ed::g_mmKitDump || cmd == ed::g_mmSongDump)
			{
				if(cmd == ed::g_mmPatternDump)
					m_live.asked(_m[9]);
				m_port.sendSysex(ed::mmOwn(ed::MmOwn::Request, {static_cast<uint8_t>(cmd + 1), _m[9]}));	// a dump's request is its number + 1
			}
			return;
		}
		const auto slot = _m[9];
		switch(cmd)
		{
		case ed::g_mmPatternDump: onDump({Kind::Pattern, static_cast<uint8_t>(slot & 127)}, _m); break;
		case ed::g_mmKitDump: onDump({Kind::Kit, static_cast<uint8_t>(slot & 127)}, _m); break;
		case ed::g_mmSongDump: onDump({Kind::Song, deskCore::slotIn<MmModel>(Kind::Song, slot)}, _m); break;
		case ed::g_mmGlobalDump: onDump({Kind::Global, deskCore::slotIn<MmModel>(Kind::Global, slot)}, _m); break;
		default: break;
		}
	}

	void MmMachine::onDump(const Ref& _r, const Bytes& _sysex)
	{
		std::optional<Document> doc;
		switch(_r.kind)
		{
		case Kind::Pattern: if(auto v = patternOf(_sysex)) doc = *v; break;
		case Kind::Kit: if(auto v = fitted(ed::decodeMmKitAll(_sysex))) doc = *v; break;
		case Kind::Song: if(auto v = fitted(ed::decodeMmSongAll(_sysex))) doc = *v; break;
		case Kind::Global: if(auto v = ed::decodeMmGlobal(_sysex)) doc = *v; break;
		case Kind::WorkingKit: break;
		}
		// Cut short by the machine's own MIDI out: no answer. The request stays open and goes again after its timeout.
		if(!doc && ed::isDumpCutShort(_sysex))
		{
			noteReply(_r, "cut short", _sysex.size());
			return;
		}
		m_loads.arrived(_r);
		if(const auto t = m_readBackTrace.find(_r); t != m_readBackTrace.end())
			++t->second.replies;
		auto* found = m_pushes.find(_r);
		// B-202: what became of a reply while its document's push waits (the status line's lastReply)
		if(found && found->slot.busy() && (!doc || found->parked))
			noteReply(_r, !doc ? "undecodable" : "while its dump waits for SYSEX RECV", _sysex.size());
		if(!doc)
			return;
		if(_r.kind == Kind::Pattern)
		{
			// what is recorded meanwhile: the pattern from before the last dump is no news
			const bool fresh = m_live.answered(_r.slot, now());
			const bool in = m_live.in(now());
			if(fresh || !livePattern(_r))
				takeDump(_r, _sysex, std::move(*doc));
			if(in)
				takeIsIn();
			return;
		}
		takeDump(_r, _sysex, std::move(*doc));
	}

	void MmMachine::takeDump(const Ref& _r, const Bytes& _sysex, Document _doc)
	{
		auto* const doc = &_doc;
		auto* found = m_pushes.find(_r);
		// The editor's copy is ahead of the machine's until the edit is there: this reply is the pattern without it
		if(_r.kind == Kind::Pattern && static_cast<int>(_r.slot) == m_relinked)
		{
			if(found && found->slot.busy() && found->parked)
				return;
			m_relinked = -1;
		}
		if(_r.kind == Kind::Global && static_cast<int>(_r.slot) == (m_curGlobal & 7))
			setBaseChannel(std::get<ed::MmGlobal>(*doc));
		auto action = deskCore::ReadBackAction::Observe;
		if(found && found->slot.busy() && !found->parked)
		{
			auto& push = *found;
			const auto askedMs = push.slot.asked() ? push.slot.askedMs() : push.slot.sentMs();
			// B-202: the document, not its encoding: the firmware's run-length encoding of the same bytes may differ from
			// the editor's (CI run 41362123236: a song reply of 1771 bytes for a dump of 1772)
			const auto& sent = push.slot.inFlight();
			// Edits made in the machine's memory leave the lock rows not in use as the firmware does, a dump as the editor does.
			const auto* pattern = std::get_if<ed::MmPattern>(&*doc);
			const bool direct = sent && pattern && m_mirror.sentDirect(_r.slot);
			const auto sentPattern = direct ? patternOf(*sent) : std::nullopt;
			const bool same = sent && (ed::mmSameDocument(*sent, _sysex) || (sentPattern && ed::samePattern(*sentPattern, *pattern)));
			action = deskCore::readBack(push.slot, same ? *sent : _sysex);
			noteReply(_r, action == deskCore::ReadBackAction::Wait ? "older" : "confirmed", _sysex.size());
			if(action == deskCore::ReadBackAction::Wait)
			{
				// An older reply: the read-back at quiet confirms, or its timeout fails the push. B-202 (again in CI
				// run 41336239454): the reply to the read-back itself can hold the document as it was before the dump
				// (the machine answered before it stored it); nothing else would ask, so the push timed out with the
				// machine holding the edit and the page went back to the older document (the next + then built on
				// that). Asked again, a bounded number of times, while nothing newer waits.
				if(livePattern(_r))
				{
					// recorded since: the machine's pattern is the truth, unless a newer one waits to go
					if(push.slot.next())
						return;
					push.slot.abandon();
					m_mirror.hold(std::get<ed::MmPattern>(*doc));
					settle(asPlayed(std::get<ed::MmPattern>(*doc)), Source::Dump);
					return;
				}
				noteOlderReply(_r, *push.slot.inFlight(), _sysex);
				// The machine's memory was not what the editor took it for (or did not take the edits): the whole pattern
				if(direct && push.slot.asked() && !push.slot.next())
				{
					const auto whole = *sent;
					push.slot.abandon();
					m_mirror.forget(_r.slot);
					push.slot.want(whole, now(), pushPolicy(_r));
					sendDump(_r, whole);
					return;
				}
				if(push.slot.asked() && !push.slot.next() && m_readBackAgain[_r]++ < g_readBackAgain)
					m_loads.wantFresh(_r);
				return;
			}
			m_lastRoundTripMs = now() - askedMs;
		}
		if(auto* pattern = std::get_if<ed::MmPattern>(&*doc))
		{
			m_mirror.hold(*pattern);
			*pattern = asPlayed(*pattern);
		}
		if(action == deskCore::ReadBackAction::Settle)
		{
			settle(*doc, Source::Dump);
			// A global is stored at once but applied only when its slot is made active, and not while the
			// machine is on SYSEX RECV (P7, measured with MIDI SYNC's CLOCK IN, mmDeskFirmwareTest
			// hostclock): the active slot's push ends with 0x56 once the panel is back on its main screen.
			if(_r.kind == Kind::Global && activeSlot() >= 0 && static_cast<int>(_r.slot) == (activeSlot() & 7))
			{
				m_activateGlobal = static_cast<int>(_r.slot);
				m_reactivateGlobal = manualDumps();	// the person may still be on SYSEX RECV: again before PLAY
			}
		}
		else
			observe(*doc, Source::Dump);
		// Until memory shows it (or on a device without memory), the kit that plays starts as its slot.
		if(_r.kind == Kind::Kit && static_cast<int>(_r.slot) == m_curKit)
		{
			auto [next, seed] = deskCore::fromDump(std::move(m_working), ed::mmKitAsLoaded(std::get<ed::MmKit>(*doc)));
			m_working = std::move(next);
			if(seed)
				observe(WorkingKit{*seed}, Source::Dump);
		}
	}

	namespace
	{
		// The kit field at a raw offset (mmKit.cpp's layout), for the log
		std::string kitField(const size_t _at)
		{
			struct Field
			{
				size_t size;
				const char* name;
			};
			static constexpr Field g_fields[] = {{11, "name"}, {6, "levels"}, {72 * 6, "tracks"}, {6, "machines"}, {6, "routing"},
				{3, "x1cd"}, {1, "mirrorMask"}, {1, "x1d1"}, {72, "assignPage"}, {72, "assignDest"}, {72, "assignAdd"}, {1, "lpfMask"},
				{1, "hpfMask"}, {1, "portamentoMask"}, {6, "trigPos"}, {1, "legatoAmp"}, {1, "legatoFilter"}, {1, "legatoLfo"},
				{1, "multiTrigMode"}, {1, "multiTrigTiming"}, {1, "splitKey"}, {1, "splitTrack"}};
			size_t at = 0;
			for(const auto& f : g_fields)
			{
				if(_at >= at + f.size)
				{
					at += f.size;
					continue;
				}
				const auto i = _at - at;
				if(std::string(f.name) != "tracks")
					return std::string(f.name) + (f.size > 1 ? " " + std::to_string(i) : std::string());
				const auto t = i / 72, k = i % 72;
				const auto where = k < 56 ? "page " + std::to_string(k / 8) + " value " + std::to_string(k % 8)
					: k < 64 ? "midi " + std::to_string(k - 56) : k < 70 ? "multiEnv " + std::to_string(k - 64) : "extra " + std::to_string(k - 70);
				return "T" + std::to_string(t + 1) + " " + where;
			}
			return "past the end";
		}
	}

	// B-202: what an older reply to a push's read-back held, against the dump sent, compared after the decode: for the
	// desk's status line (the log), so a failed read-back tells a whole older document (many bytes) from one byte the
	// firmware keeps its own way (and, for a kit, names its field).
	void MmMachine::noteOlderReply(const Ref& _r, const Bytes& _sent, const Bytes& _got)
	{
		const auto sent = ed::unpackMmDump(ed::mmFirstDump(_sent));
		const auto got = ed::unpackMmDump(ed::mmFirstDump(_got));
		std::string what;
		if(!sent || !got)
			what = !got ? "the reply does not decode" : "the dump sent does not decode";
		else
		{
			size_t differ = 0, first = 0;
			const auto n = std::min(sent->raw.size(), got->raw.size());
			for(size_t i = 0; i < n; ++i)
				if(sent->raw[i] != got->raw[i] && differ++ == 0)
					first = i;
			char at[96];
			std::snprintf(at, sizeof(at), " at raw 0x%zx (sent %02x, got %02x)", first, differ ? sent->raw[first] : 0, differ ? got->raw[first] : 0);
			what = std::to_string(differ) + " of " + std::to_string(sent->raw.size()) + " bytes differ" + (differ ? at : "")
				+ (differ && _r.kind == Kind::Kit ? " " + kitField(first) : std::string())
				+ (sent->raw.size() != got->raw.size() ? ", " + std::to_string(got->raw.size()) + " came" : std::string())
				+ (sent->version != got->version || sent->revision != got->revision ? ", another version" : "");
		}
		m_olderReply = std::string(kindName(_r.kind)) + " " + std::to_string(_r.slot + 1) + ": " + what;
		m_olderReplyMs = now();
		++m_olderReplies;
	}

	void MmMachine::noteReply(const Ref& _r, const char* _outcome, const size_t _bytes)
	{
		m_lastReply = std::string(kindName(_r.kind)) + " " + std::to_string(_r.slot + 1) + ": " + _outcome + ", " + std::to_string(_bytes) + " bytes";
		m_lastReplyMs = now();
	}

	void MmMachine::kitSwitched(const int _from, const int _to)
	{
		if(_from == _to)
			return;
		m_loadAfter.clear();	// a LOAD KIT still waiting was for the kit that played
		// The kit that played is gone; the new one comes from memory, or from its slot's dump.
		if(_from >= 0)
			forget({Kind::WorkingKit, 0});
		m_working = deskCore::switched(m_working);
		if(_to >= 0)
			request({Kind::Kit, static_cast<uint8_t>(_to)}, true);
	}

	void MmMachine::setBaseChannel(const ed::MmGlobal& _g)
	{
		// B-051: a new base channel is the machine's once the global is made active (after SYSEX RECV), and the
		// emulator's parameter layer learns it by its own poll: no channel messages until both have it
		if(m_baseChannel >= 0 && m_baseChannel != _g.baseChannel)
			m_channelsSettleUntilMs = clock() + g_channelsSettleMs;
		m_baseChannel = _g.baseChannel;
		if(m_port.baseChannel)
			m_port.baseChannel(static_cast<uint8_t>(_g.baseChannel & 0x0f));
	}

	void MmMachine::onStatus(const uint8_t _param, const uint8_t _value)
	{
		switch(static_cast<ed::MmStatus>(_param))
		{
		case ed::MmStatus::Pattern:
			if(m_curPattern != _value)
			{
				m_curPattern = _value;
				if(!known({Kind::Pattern, _value}))
					request({Kind::Pattern, _value}, true);
			}
			else if(mayAskAgain({Kind::Pattern, _value}, now()) && !m_loads.contains({Kind::Pattern, _value}))
				request({Kind::Pattern, _value}, true);	// its read was given up (no reply): ask again
			if(m_queuedPattern == _value)
				m_queuedPattern = -1;
			break;
		case ed::MmStatus::Kit:
			if(m_curKit != _value)
			{
				const auto from = m_curKit;
				m_curKit = _value;
				if(_value == m_kitAsked)
					m_kitAsked = -1;
				kitSwitched(from, _value);
			}
			else if(mayAskAgain({Kind::Kit, _value}, now()) && !m_loads.contains({Kind::Kit, _value}))
				request({Kind::Kit, _value}, true);	// its read was given up (no reply): ask again
			break;
		case ed::MmStatus::Song:
			if(m_curSong != _value)
			{
				m_curSong = _value;
				m_songReloadNeeded = false;	// another song: what was edited is not what plays
				if(!known({Kind::Song, deskCore::slotIn<MmModel>(Kind::Song, _value)}))
					request({Kind::Song, deskCore::slotIn<MmModel>(Kind::Song, _value)}, true);
			}
			break;
		case ed::MmStatus::Global:
			if(m_chosenGlobal >= 0 && (_value == m_chosenGlobal || (m_chosenSentMs >= 0 && clock() - m_chosenSentMs > g_chosenGlobalMs)))
				m_chosenGlobal = -1;	// the machine shows the choice (or never took it)
			if(m_curGlobal != _value)
			{
				m_curGlobal = _value;
				if(!known({Kind::Global, deskCore::slotIn<MmModel>(Kind::Global, _value)}))
					request({Kind::Global, deskCore::slotIn<MmModel>(Kind::Global, _value)}, true);
			}
			break;
		case ed::MmStatus::SongMode:
			m_songMode = _value;
			break;
		case ed::MmStatus::AudioTrack:
			m_focus = _value;
			m_focusSeenMs = clock();
			m_expectFocus = m_expectFocus.observed(focusInMemory(), clock(), m_profile.settleMs);
			return;
		case ed::MmStatus::Poly:
			m_poly = _value;
			m_expectPoly = m_expectPoly.observed(polyInMemory(), clock(), m_profile.settleMs);
			return;
		default:
			return;
		}
		if(!m_backgroundQueued && m_curPattern >= 0 && m_curKit >= 0)
		{
			m_backgroundQueued = true;
			// Every slot of every kind the page may load (the kinds' records), the kits first.
			for(const auto kind : {Kind::Kit, Kind::Pattern, Kind::Song, Kind::Global})
				for(int i = 0; i < deskCore::kindSpec<MmModel>(kind)->slots; ++i)
					request({kind, static_cast<uint8_t>(i)}, false);
		}
	}

	bool MmMachine::onTelemetry(const Telemetry& _t)
	{
		// MM-P8: a chain the firmware now holds (made here or on the panel) is what plays next: a queued
		// pick gives way to it, and the machine's pattern and mode are asked again.
		const bool newChain = _t.chainKnown && _t.chain.active && !_t.chain.patterns.empty()
			&& (!m_tel.chainKnown || !m_tel.chain.active || m_tel.chain.patterns != _t.chain.patterns);
		m_tel = _t;
		// what memory now shows settles the fields the editor set (or gives them up: memory wins)
		for(size_t i = 0; i < m_expectMute.size(); ++i)
			m_expectMute[i] = m_expectMute[i].observed(muteInMemory(static_cast<int>(i)), clock(), m_profile.settleMs);
		m_expectTempo = m_expectTempo.observed(tempoInMemory(), clock(), m_profile.settleMs);
		if(newChain)
		{
			m_queuedPattern = -1;
			if(ready())
			{
				requestStatus();
				m_lastStatusMs = now();
			}
		}
		// The sequencer went on to another pattern by itself (a chain, a song, a pick at the end): ask at once, not at the next look.
		if(_t.valid && _t.pattern != m_patternHeard)
		{
			m_patternHeard = _t.pattern;
			if(_t.pattern >= 0 && _t.pattern != m_curPattern && ready())
			{
				requestStatus();
				m_lastStatusMs = now();
			}
		}
		// Playing = the RAM flag, or the step byte advancing (watchStep). Derived; m_tel stays as read.
		const double t = now();
		const auto seen = watchStep(m_steps, _t, t);
		m_steps = seen.next;
		const bool stepped = seen.stepped;
		// it played and stands now, by the DAW's or the panel's STOP: no longer started (not the tail of a STOP before a
		// PLAY still on its way, whose keys are not through)
		if(m_playing && !seen.playing && t >= m_keysUntilMs)
			m_started = false;
		m_playing = seen.playing;
		if(m_playing)
			m_paused = false;	// B-210: it plays on (the host's Continue, a key)
		if(!m_playing && m_queuedPattern >= 0)
			m_lastStatusMs = -1e9;	// stopped: LOAD PATTERN switches at once; status will say
		pumpSequence(t);
		return stepped;
	}

	void MmMachine::onWorkingKit(const Bytes& _region)
	{
		m_working.region = _region;
	}

	void MmMachine::sendModulation(const uint8_t _track, const uint8_t _param, const uint8_t _value, const Documents& _view)
	{
		const auto page = static_cast<uint8_t>(_param / 8), index = static_cast<uint8_t>(_param % 8);
		const bool more = ed::mmIsMore(_track) && m_profile.tracks > 6;
		if(m_curKit < 0 || (_track > 5 && !more) || page > 7 || (page == 7 && index != 0) || !m_port.sendParam)
			return;
		if(!more && !reach(_view).track[_track])
			return;	// B-051: no channel of its own; an app modulator is too fast for kit dumps
		m_port.sendParam(_track, page, index, _value);
		const auto* w = _view.workingKitOf(m_curKit);
		if(!w)
			return;
		auto k = *w;
		if(more && k.more.empty())
			return;
		auto& at = more ? k.more[ed::mmLayerOf(_track)] : k;
		const auto t = more ? ed::mmLayerTrack(_track) : _track;
		(page == 7 ? at.levels[t] : at.tracks[t].pages[page][index]) = _value;
		if(!(k == *w))
			observe(WorkingKit{k}, Source::Tracked);
	}

	// The machine holds the value already. It goes into every copy that describes the kit (the edits expected as well), so
	// the next kit dump carries it instead of putting the old value back.
	void MmMachine::onMachineParam(const uint8_t _track, const uint8_t _page, const uint8_t _index, const uint8_t _value, const Documents& _view)
	{
		if(m_curKit < 0 || _track > 5 || _page > 7 || _index > 7 || (_page == 7 && _index != 0) || _value > 127)
			return;
		const auto set = [&](ed::MmKit& _k) { (_page == 7 ? _k.levels[_track] : _k.tracks[_track].pages[_page][_index]) = _value; };
		if(m_working.expect.to && m_working.expect.to->position == m_curKit)
			set(*m_working.expect.to);
		const auto* w = _view.workingKitOf(m_curKit);
		if(!w)
			return;
		auto k = *w;
		set(k);
		if(!(k == *w))
			observe(WorkingKit{k}, Source::Tracked);
	}

	// The working kit from memory, through the one working-copy policy (deskCore::fromImage): status
	// says which kit plays; an image of another kit waits and asks for status.
	void MmMachine::applyWorkingKit(const double _now, const Documents& _view)
	{
		if(reloadHolds())	// B-027: the region waits for the restore after a pattern dump's kit reload
			return;
		const auto& region = m_working.region;
		if(!region || region->size() < 5 + ed::MmKit::g_rawSize)
			return;
		const auto kitNumber = static_cast<int>((*region)[0] & 127);
		const std::vector<uint8_t> raw(region->begin() + 5, m_profile.tracks > 6 ? region->end() : region->begin() + 5 + ed::MmKit::g_rawSize);
		const auto k = ed::mmKitFromRawAll(raw, static_cast<uint8_t>(kitNumber));
		if(!k)
		{
			m_working.region.reset();
			return;
		}
		const auto current = m_curKit >= 0 ? std::optional<int>(m_curKit) : std::nullopt;
		// B-136: an edit with no live message (the multi trig's mode, timing, split) goes as a dump of the kit's slot and
		// LOAD KIT; on SYSEX RECV behind other dumps that takes seconds, and memory showed the kit before it for longer
		// than an expectation waits (1 s): the page put the old value back, and the next edit was reckoned from it. While
		// that dump is on its way the edits stay pending over memory; when it is through memory gets the usual time again.
		const Ref slot{Kind::Kit, static_cast<uint8_t>(std::max(0, m_curKit))};
		// Live CC/NRPN edits can also wait behind a dump or their value budget. Their one-second
		// expectation starts after delivery, not while the stream still holds those messages (B-027).
		// The emulator's kit values go through the plug-in's parameter layer, which holds them while it reads the
		// machine's kit and global again (after a kit change or a SET STATUS): memory cannot show them yet, and an edit
		// on Kit went back to the old value when the expectation ran out first (B-027, 2026-10-21). Bounded: a layer
		// that never gets its snapshot does not keep edits pending over memory for good.
		const bool portHolds = m_port.paramsHeld && m_port.paramsHeld();
		if(!portHolds)
			m_portHeldSinceMs = -1;
		else if(m_portHeldSinceMs < 0)
			m_portHeldSinceMs = _now;
		const bool hold = m_stream.sending(_now) || (portHolds && _now - m_portHeldSinceMs < g_portHoldMs)
			|| (m_curKit >= 0 && (m_pushes.busy(slot) || m_loadAfter.count(slot)));
		if(m_kitDumpHold && !hold && m_working.expect.any())
			m_working.expect.atMs = _now;
		m_kitDumpHold = hold;
		auto r = deskCore::fromImage(std::move(m_working), *k, kitNumber, current, _view.workingKitOf(m_curKit), _now, hold, reflects);
		m_working = std::move(r.next);
		if(r.askStatus && _now - m_lastStatusMs > 200)
		{
			m_lastStatusMs = _now;
			requestStatus();
		}
		if(!r.take)
			return;
		if(r.settles)
			settle(WorkingKit{*r.take}, Source::Memory);
		else
			observe(WorkingKit{*r.take}, Source::Memory);
		if(!known({Kind::Kit, static_cast<uint8_t>(kitNumber)}))
			request({Kind::Kit, static_cast<uint8_t>(kitNumber)}, true);
	}
}
