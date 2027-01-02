#pragma once

#include "mmDeskAdapter.h"
#include "deskCore/deskSongRow.h"
#include "elektronData/mmTracks.h"
#include "mmDeskModel.h"
#include "mmRecv.h"
#include "mmWaveRecv.h"
#include "mmDeskWatch.h"

#include "elektronData/mmLayers.h"

#include "deskCore/deskAdapter.h"
#include "deskCore/deskChain.h"
#include "deskCore/deskHostClock.h"
#include "deskCore/deskWorkingCopy.h"
#include "deskCore/deskCore.h"
#include "deskCore/deskLoadQueue.h"
#include "deskCore/deskPush.h"
#include "deskCore/deskSequence.h"
#include "deskCore/deskTake.h"

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace mmDesk
{
	// Every byte that differs between _before and _after has _after's value in _image (raw kits).
	bool reflects(const elektronData::MmKit& _image, const elektronData::MmKit& _before, const elektronData::MmKit& _after);

	// B-051: which of the editor's channel messages the machine takes now. A track's CCs (its sound values, level,
	// mute) and notes need its own channel (elektronData::mmTrackChannel); NRPN needs the base channel. Without the
	// active global (not read yet) everything goes, as it always did.
	struct ChannelReach
	{
		std::array<bool, 6> track{true, true, true, true, true, true};
		bool nrpn = true;
		static ChannelReach none() { ChannelReach r; r.track.fill(false); r.nrpn = false; return r; }
		static ChannelReach of(const elektronData::MmGlobal* _global);
	};

	// The Monomachine adapter (P6) behind deskCore's Machine protocol. Its sources are split along the MD's seams:
	// mmDeskMachine.cpp (facts, capabilities, tick, the machine document), mmDeskDelivery.cpp, mmDeskLoad.cpp,
	// mmDeskCommands.cpp, mmDeskChain.cpp, mmDeskNotes.cpp, mmDeskRecord.cpp; small state values with pure steps
	// in mmDeskWatch.h. Delivery:
	//   pattern, song, global, a stored kit: a dump on SYSEX RECV (RecvSession drives the panel
	//     there on the emulator; over HW MIDI the user parks the machine on it), then a dump
	//     request to confirm what the firmware holds;
	//   the working kit: CC per changed parameter and level, NRPN for the MIDI page, 0x5B machine,
	//     0x5C routing, 0x55 name; what has no live path is a kit dump to the current slot plus
	//     LOAD KIT (which also saves it there). It is pending until memory shows it. A track the
	//     active global gives no MIDI channel (ChannelReach, B-051) has no live path for its values.
	// Without the panel (HW MIDI) only the person can open SYSEX RECV: the dumps wait (the machine
	// document's recv.waiting, "SEND n") until the page says the machine is on it ("hwSend").
	class MmMachine final : public deskCore::AdapterBase<MmModel, MmAdapter>
	{
	public:
		using Value = elektronData::json::Value;
		using Profile = mmDesk::Profile;
		using Port = DevicePort;

		MmMachine(Profile _profile, Port _port);

		// ---- deskCore::Machine ----
		Review review(const Value& _command, const std::vector<Change>& _changes, const Documents& _view) override;
		deskCore::Outcome submit(const Change& _change, const Intent& _intent, const Documents& _view) override;
		deskCore::Outcome command(const Value& _command, const Documents& _view) override;
		deskCore::Outcome askFor(const Value& _command, const Documents& _view) override;
		void onSysex(const Bytes& _message) override;
		void tick(double _nowMs, const Documents& _view) override;
		// a page that came back does not hold Delete: EXIT up
		void pageReady() override { releaseExit(); }
		void memoryReplaced() override { startOver(); }
		Value state(const Documents& _view) const override;
		Value status() const override;
		deskCore::Capabilities capabilities() const override;
		deskCore::Lifecycle lifecycle() const override { return deskCore::lifecycleOf(facts()); }
		Context context() const override { return {m_curKit, m_curGlobal}; }
		bool busy() const override;
		std::string sendAsIs(const Bytes& _message, bool _dump) override;
		bool solos() const override { return m_profile.solos; }
		void solo(bool _on, const std::vector<int>& _tracks, const std::vector<int>& _mutes) override;
		AsIs asIs() const override;
		uint64_t takeOf(const Ref& _ref) const override;
		std::vector<std::pair<uint64_t, Document>> takes(const Ref& _ref, const Document& _before, const Document& _after) override;
		uint64_t recording() const override { return m_liveTake && m_tel.recording == 2 ? m_take : 0; }
		std::string elsewhere(const std::vector<Change>& _changes) const override
		{
			return deskCore::otherPattern(_changes, Kind::Pattern, Kind::WorkingKit, m_curPattern);
		}
		uint64_t turnedTake(const std::vector<Change>& _changes, const Documents& _view) override;
		bool readTake() override;
		void takingBack(const bool _on) override { m_takingBack = _on; }
		void reread(const Ref& _ref) override { request(_ref, false); }

		// ---- MmAdapter: Monomachine facts from the device ----
		void setProbe(Probe _probe) override;
		bool onTelemetry(const Telemetry& _telemetry) override;
		void onWorkingKit(const Bytes& _region) override;
		void sendModulation(uint8_t _track, uint8_t _param, uint8_t _value, const Documents& _view) override;
		void onMachineParam(uint8_t _track, uint8_t _page, uint8_t _index, uint8_t _value, const Documents& _view) override;
		void onHostStop(const Documents& _view) override;
		void onHostPlay() override;
		const Telemetry& telemetry() const override { return m_tel; }
		bool playing() const override { return m_playing; }
		std::string sendWaves(const std::vector<Bytes>& _dumps) override;
		std::string eraseWave(int _wave) override;
		std::string wavesSendNow() override;
		WaveWork waveWork() const override;
		int currentPattern() const { return m_curPattern; }
		int currentKit() const { return m_curKit; }
		int currentSong() const { return m_curSong; }
		// The song slots of the firmware that runs (12 in em's OS)
		int songs() const override { return m_tel.songs; }
		bool has(const Ref& _r) const { return _r.kind != Kind::Song || _r.slot < songs(); }
		int currentGlobal() const { return m_curGlobal; }

		const Profile& profile() const { return m_profile; }
		bool ready() const { return deskCore::takesInput(lifecycle()); }
		// The model's machine commands this adapter runs (tests check them against the table).
		static std::vector<std::string> commandsHandled();
		static std::vector<std::string> commandsAsking();

	private:
		using Handler = deskCore::Outcome (MmMachine::*)(const Value&, const Documents&);
		static const std::map<std::string, Handler>& handlers();
		static const std::map<std::string, Handler>& askers();
		deskCore::Outcome askLoadKit(const Value&, const Documents&);
		deskCore::Outcome askLoadUndoKit(const Value&, const Documents&);
		deskCore::Outcome cmdLoadUndoKit(const Value&, const Documents&);
		deskCore::Outcome askSaveKit(const Value&, const Documents&);
		deskCore::Outcome askSelect(const Value&, const Documents&);
		deskCore::Outcome askChain(const Value&, const Documents&);
		deskCore::Outcome askSong(const Value&, const Documents&);
		deskCore::Outcome askKitsOf(const std::vector<int>& _patterns, const Documents& _view, const std::string& _what, const std::string& _confirm, const std::string& _save);
		deskCore::Outcome askPlay(const Value&, const Documents&);

		enum class Act : uint8_t { Stop, Play, SelectPattern, MidiStop, Wait, StopKey, SongMode, LoadSong, FromPosition };
		// A push is parked while its dump is queued on the RECV session (or waits for the person's SYSEX
		// RECV, HW MIDI), not on the wire yet: a newer dump waits for it (PushPolicy::Mode::Held).
		using Pushes = deskCore::Pushes<Ref, Bytes>;

		deskCore::LifeFacts facts() const;
		void startOver();
		double now() const { return m_port.nowMs(); }
		// the session's clock where an engine may have none (a test's port)
		double clock() const { return m_port.nowMs ? m_port.nowMs() : 0; }
		// a transport key or MIDI mute that waits for the panel: given up on the machine's time, as the session that
		// keeps the panel busy runs on it (a slow runner takes many seconds of wall time for one edit's dump)
		double waitClock() const { return m_profile.wire ? now() : m_recv.machineClock(); }
		// The global slot that is (or is about to be) active: the editor's choice (globalSlot) until the machine's
		// status shows it, else the machine's. A dump of this slot is what is made active again after RECV.
		int activeSlot() const { return m_chosenGlobal >= 0 ? m_chosenGlobal : m_curGlobal; }
		void sendActiveGlobal(int _slot);
		// Is t a synth track of this engine?
		bool isTrack(const int _t) const { return elektronData::mmIsSynth(_t) && elektronData::mmPlaceOf(_t) < m_profile.tracks; }
		// TRACK t: the track in focus. False: the panel is busy.
		bool selectTrack(int _t);
		// A document as this engine has it: T7-T16 with our own engine only
		template<typename Doc> std::optional<Doc> fitted(std::optional<Doc> _d) const
		{
			if(_d && m_profile.tracks <= 6)
				_d->more.clear();
			return _d;
		}
		std::optional<elektronData::MmPattern> patternOf(const Bytes& _dump) const { return fitted(elektronData::decodeMmPatternAll(_dump)); }
		// memory's mute of track t (0-5 synth, 6-11 MIDI, 12-21 T7-T16), POLY and tempo (BPM x 24); nullopt: not known
		std::optional<bool> muteInMemory(const int _t) const { if(m_tel.mutes < 0) return std::nullopt; return ((m_tel.mutes >> _t) & 1) != 0; }
		std::optional<bool> polyInMemory() const { if(m_poly < 0) return std::nullopt; return m_poly == 1; }
		// the track in focus (status 0x22, its TRACK keys: the track POLY plays); nullopt: not known
		std::optional<int> focusInMemory() const { if(!elektronData::mmIsSynth(m_focus)) return std::nullopt; return m_focus; }
		std::optional<int> tempoInMemory() const { if(m_tel.tempo < 720 || m_tel.tempo > 7200) return std::nullopt; return m_tel.tempo; }
		void request(const Ref& _ref, bool _urgent);
		void requestStatus();
		// True when the dump went on its way now; false when it waits its turn behind one still on its way.
		bool pushDump(const Ref& _ref, Bytes _dump);
		// LOAD KIT after the dump of a kit slot (a write into the kit that plays): at once when the dump went now,
		// else right after it when it goes (pumpPushes), so the machine never loads the dump before it.
		void loadKitAfter(const Ref& _ref, bool _sent);
		// The dump the slot lets go now: onto SYSEX RECV (or the person's, HW MIDI).
		void sendDump(const Ref& _ref, Bytes _dump);
		deskCore::PushPolicy pushPolicy(const Ref& _ref) const;
		// Whether edits can go straight into the machine's memory now (as MdMachine's): no dump on its way in the
		// stream, and the machine's own pattern known.
		bool directOpen(const Ref& _ref) const;
		bool sendDirect(const Ref& _ref, const Bytes& _dump);
		void pumpPushes(double _now);
		// A message that must follow the dumps queued before it on SYSEX RECV (LOAD KIT after a kit dump).
		void afterDumps(Bytes _message);
		// The dumps wait for the person to open SYSEX RECV (no panel keys: HW MIDI).
		bool manualDumps() const { return !m_profile.panel; }
		void leaveUnrecorded(const elektronData::MmKit& _from, const elektronData::MmKit& _to);
		void deliverKitLive(const elektronData::MmKit& _from, const elektronData::MmKit& _to, const ChannelReach& _reach,
			std::vector<std::string>& _notes);
		// The live messages (0x55, 0x5B, 0x5C, CC, NRPN) that turn the working kit _from into _to; nothing else. CC and
		// NRPN only where _reach says the machine takes them.
		void sendKitLive(const elektronData::MmKit& _from, const elektronData::MmKit& _to, const ChannelReach& _reach);
		// B-051: what the machine takes over MIDI channels now: the active global's, none for a while after its base
		// channel changed (the machine applies it once SYSEX RECV is left; the emulator's parameter layer learns it by its
		// own poll, every 5 s).
		ChannelReach reach(const Documents& _view) const;
		// Why track _t takes no CC, mute or note now; empty when it does.
		std::string noChannelReason(const Documents& _view, int _t) const;
		// B-027: a dump of the pattern that plays went into the stream; the kit reload it makes is
		// followed by the edits.
		void reloadFollows(const Bytes& _patternDump);
		void restoreWorkingKit(const Documents& _view);
		// B-060: a dump of the pattern that plays went on the wire; the transposes it moves are applied once the
		// machine took it (pumpTranspose: the TRANSPOSE knob, applyTransposeKeys), while it plays, where the editor has
		// the panel.
		void transposeFollows();
		void pumpTranspose(const Documents& _view);
		void onDump(const Ref& _ref, const Bytes& _sysex);
		void takeDump(const Ref& _r, const Bytes& _sysex, Document _doc);
		void onStatus(uint8_t _param, uint8_t _value);
		void kitSwitched(int _from, int _to);
		void pumpLoads(double _now);
		void gaveUpLoad(const Ref& _r);
		bool current(const Ref& _r) const;
		void pumpRecv(double _now);
		// 0.9 wave 2: the DIGIPRO MGR session, never at the same time as SYSEX RECV's
		void pumpWaves(double _now);
		void pumpTransport();
		void pumpMidiMutes();
		void pumpRecord(double _now, const Documents& _view);
		deskCore::Outcome record(const Value& _m, bool _first, const Documents& _view);
		void pumpSequence(double _now);
		// RECORD: the current pattern read back while the machine records (true: the mode changed).
		bool readWhileRecording(double _now, const Documents& _view);
		// a pattern LIVE RECORDING writes on our own engine, and until its last read-back is in
		bool livePattern(const Ref& _ref) const { return m_liveTake && takeOf(_ref); }
		// liveErase: EXIT let go if it is down (true then).
		bool releaseExit();
		void liveErase(bool _on);
		// LIVE RECORDING: a kit value the editor sends (a CC) is recorded by the firmware as a lock on the step that plays
		// when it arrives (measured, mmDeskFirmwareTest reclock); the desk names that step for about 3 s (machine.desk.recLock).
		void noteRecLock(const elektronData::MmKit& _before, const elektronData::MmKit& _after, const ChannelReach& _reach);
		// The transport's telemetry message (the playhead, playing, the recording mode).
		void publishTransport(double _now, bool _recordChanged);
		void applyWorkingKit(double _now, const Documents& _view);
		bool pressKeys(const std::vector<Key>& _keys);
		// PLAY, STOP and RECORD, which wait for the panel (pumpTransport, pumpRecord): also not while an edit's dump waits
		// for its read-back (B-099)
		bool pressTransportKeys(const std::vector<Key>& _keys);
		deskCore::KitState kitState(const Documents& _view) const;
		// what the kit that plays has that its stored slot has not, for a question about losing it (a sentence, or empty)
		std::string kitChanges(const Documents& _view) const;
		void setBaseChannel(const elektronData::MmGlobal& _g);

		deskCore::Outcome cmdLoad(const Value&, const Documents&);
		deskCore::Outcome cmdSelect(const Value&, const Documents&);
		deskCore::Outcome cmdLoadKit(const Value&, const Documents&);
		deskCore::Outcome cmdSaveKit(const Value&, const Documents&);
		deskCore::Outcome kitAction(int _kit, bool _save, const Documents&);
		void relinkPattern(uint8_t _kit, const Documents&);
		int kitThatPlays() const;
		std::string noSong(int _s) const;
		// em's OS: the length and the speed its tracks play (mmDeskTracks.cpp)
		using Tracks = elektronData::MmTracks;
		static TracksIntent tracksIntent(const std::string& _op, const Value& _command);
		// true: a new speed that the pattern that plays takes at its next start
		bool wantTracks(const elektronData::MmPattern& _before, const elektronData::MmPattern& _after, const TracksIntent& _intent);
		bool importTracks(const Bytes& _message);	// true: the message was taken
		void pumpTracks(const Documents& _view);
		bool askTracks(uint8_t _slot);
		void onTracks(const Bytes& _m);
		void tracksRead(const Tracks& _have);
		void tracksFailed(uint8_t _slot);
		elektronData::MmPattern asPlayed(elektronData::MmPattern _p) const;
		Value tracksDocument(const Documents& _view) const;
		void copied(const Value& _command) override;
		void unchanged(const Value& _command, const Documents& _view) override;
		deskCore::Outcome cmdLoadSong(const Value&, const Documents&);
		deskCore::Outcome cmdSaveSong(const Value&, const Documents&);
		deskCore::Outcome askSaveSong(const Value&, const Documents&);
		deskCore::Outcome cmdTempo(const Value&, const Documents&);
		deskCore::Outcome cmdPlay(const Value&, const Documents&);
		deskCore::Outcome cmdStop(const Value&, const Documents&);
		deskCore::Outcome cmdMute(const Value&, const Documents&);
		deskCore::Outcome cmdSeqMode(const Value&, const Documents&);
		deskCore::Outcome cmdFollowHost(const Value&, const Documents&);
		deskCore::HostClock m_hostClock;	// review 1 (I-026): the global's clock in is the host-clock switch
		deskCore::Outcome cmdGlobalSlot(const Value&, const Documents&);
		deskCore::Outcome cmdMuteMidi(const Value&, const Documents&);
		deskCore::Outcome cmdPoly(const Value&, const Documents&);
		deskCore::Outcome cmdRecord(const Value&, const Documents&);
		deskCore::Outcome cmdLiveErase(const Value&, const Documents&);
		deskCore::Outcome cmdStepKey(const Value&, const Documents&);
		deskCore::Outcome cmdHwSend(const Value&, const Documents&);
		// Wave 2 (mmDeskTransport.cpp): pause, resume, play from a song row, panic, the tempo nudge.
		deskCore::Outcome cmdPause(const Value&, const Documents&);
		deskCore::Outcome cmdResume(const Value&, const Documents&);
		deskCore::Outcome cmdPlayFrom(const Value&, const Documents&);
		deskCore::Outcome cmdPanic(const Value&, const Documents&);
		deskCore::Outcome cmdNudge(const Value&, const Documents&);
		deskCore::Outcome askPause(const Value&, const Documents&);
		deskCore::Outcome askPlayFrom(const Value&, const Documents&);
		deskCore::Outcome askTransport(const Documents& _view, const std::string& _what);
		bool acceptTransport(const Value& _m, const Documents& _view, deskCore::Outcome& _out);
		bool panelTransport() const;
		void runTransportAct(Act _act, int _arg);
		// The tempo a nudge started from (BPM x 24), until it is let go.
		std::optional<int> m_nudgeFrom;
		void pumpAfterAccept(double _now, const Documents& _view);
		std::optional<Value> m_afterAccept;	// the command TRANSPORT ACCEPT was asked for, until the machine takes it
		double m_afterAcceptMs = 0;
		static constexpr double g_afterAcceptMs = 30000;
		// MM-P8: pattern chaining as on the machine (hold BANK, press the TRIG keys; manual 1-46)
		deskCore::Outcome cmdChain(const Value&, const Documents&);
		deskCore::Outcome cmdChainClear(const Value&, const Documents&);
		// The page's keyboard: the note intent (deskCore/deskNotes.h), a MIDI note on the track's channel.
		deskCore::Outcome cmdNoteOn(const Value&, const Documents&);
		deskCore::Outcome cmdNoteOff(const Value&, const Documents&);
		deskCore::Outcome sendChain(const std::vector<int>& _patterns);
		// CLEAR: BANK + the TRIG key of the pattern that plays (false: the panel did not take them).
		bool clearChain();
		void pumpChain();
		// 0.3.5: an edited current song is heard without LOAD SONG by hand (pumpSongReload)
		void pumpSongReload(double _now);
		void loadEditedSong(double _now);
		int polyVoices(const Documents& _view, int _track) const;
		std::string extrasUsed(const Documents& _view) const override;
		bool songWaitsForLoad() const;		// the machine stands in SONG mode with an edit of its song not loaded
		bool songIsIn();
		void askTaken(double _now);
		bool taken();
		uint32_t m_statusAsked = 0;			// status requests sent, against m_wire.statusReplies
		std::optional<uint32_t> m_takenAt;	// answered up to this one, the machine has taken what was sent before
		double m_takenAskedMs = 0;
		double m_songModeAskedMs = -1;		// SONG mode was set by the page, the machine's answer may still be on its way
		bool songDelivered() const;		// no edit of the current song waits for SYSEX RECV or its read-back
		bool m_songReloadNeeded = false;
		double m_songEditedMs = -1;
		static constexpr double g_songReloadQuietMs = 300;
		// B-202 (CI run 41475648487): LOAD SONG only once SYSEX RECV has left the panel alone this long. Sent the moment
		// the session left, it came between two edits of a row (the next one 600 ms later), and the machine answered no
		// request of the song for the next one's whole read-back (8 s): the push failed with the edit on the machine.
		static constexpr double g_songReloadRecvIdleMs = 3000;
		double m_recvHeldMs = 0;		// the last time SYSEX RECV held the panel (or had a dump queued)
		// The data of one pattern an edit takes over: read from slot `slot`, or known from the start. What was still on its
		// way to that slot (base, lengths, speeds) is part of it.
		struct TracksSource
		{
			uint8_t slot = 0;
			std::optional<Tracks> data;
		};
		using PerTrack = std::array<uint8_t, Tracks::g_tracks>;
		struct TracksWanted
		{
			std::shared_ptr<TracksSource> all;		// everything from here; then the lengths and speeds
			std::optional<PerTrack> lengths, speeds;	// the speeds as em's OS numbers them
			bool any() const { return all || lengths || speeds; }
			Tracks onto(Tracks _t) const;
		};
		struct TracksEdit
		{
			TracksWanted want;
			enum class Phase : uint8_t { Read, Send, Check } phase = Phase::Read;
			std::optional<elektronData::MmPattern> before, after;	// the edit's undo step
			bool recorded = false;
			bool imported = false;
			bool first = false;		// the pattern's first trig: what the machine has of its own stays
			std::optional<Tracks> result;
			int sends = 0;
		};
		// What an edit replaced, so that its undo and redo bring it back
		struct TracksStep
		{
			elektronData::MmPattern before, after;
			Tracks from, to;
			bool all = false;
		};
		struct TracksState
		{
			std::map<uint8_t, TracksEdit> wanted;
			std::map<uint8_t, Tracks> known;		// as last read
			std::map<uint8_t, int> asks;			// without an answer
			std::set<uint8_t> moved;				// known changed: the pattern's document follows
			std::shared_ptr<TracksSource> clip;		// the copied pattern's
			std::vector<std::pair<std::shared_ptr<TracksSource>, TracksWanted>> reads;	// a source to read, and what goes on top
			std::vector<TracksStep> steps;
			elektronData::MmTracksReader reader;
			int asked = -1;							// the pattern asked for
			double askedMs = 0;
			int shown = -1;							// the pattern last read to show it, and when
			double shownMs = 0;
			void startOver();
		} m_tracks;
		std::shared_ptr<TracksSource> tracksOf(uint8_t _slot);
		double m_songLoadSentMs = -1;	// the desk's own LOAD SONG (pumpSongReload), for the status line
		// BANK (+ BANK GROUP from the half the machine is in) and the TRIG keys of _patterns (one bank).
		bool pressBankTrigs(const std::vector<int>& _patterns);
		// Panel keys the desk pressed are still on their way (their own hold times), or the panel is
		// on SYSEX RECV's way: a chain waits (the latest wins).
		bool keysOnTheirWay() const;
		// The panel's keys can pass a SAVE KIT (a MIDI message) that went out just before: the chain's first pattern would
		// load its kit, and the machine save that one into the slot. So a chain, and a song that starts, waits for a save.
		bool chainWaits() const { return keysOnTheirWay() || kitBeingSaved(); }
		bool kitBeingSaved() const { return now() - m_kitSavedMs < 700.0; }
		double m_kitSavedMs = -1e9;
		bool canChain() const { return machineState() && static_cast<bool>(m_port.pressBankTrigs); }
		bool chained() const { return m_tel.chainKnown && m_tel.chain.active && !m_tel.chain.patterns.empty(); }
		// The machine's own state is known: its RAM (mutes, recording) and its keys.
		bool machineState() const { return m_profile.telemetry && m_profile.panel && m_port.pressKeys; }
		bool canRecord() const { return machineState() && m_profile.noRecording.empty(); }

		const Profile m_profile;
		Port m_port;
		deskCore::Stream m_stream;		// B-014: the one way to the machine (after m_port: it holds its SysEx)
		RecvSession m_recv;
		WaveRecv m_waveRecv;					// 0.9 wave 2: DIGIPRO MGR (the emulator)
		std::vector<Bytes> m_manualWaves;		// HW MIDI: waveform dumps waiting for the person's RECEIVE
		uint32_t m_wavesFinished = 0, m_wavesGaveUp = 0;
		deskCore::WorkingCopy<elektronData::MmKit> m_working;	// where the kit that plays comes from
		// B-027: pattern dumps whose kit reload the working kit's edits must follow (reloadFollows), from when the dump
		// went into the stream until the machine applied it; then the kit whose edits go again (-1: none). Meanwhile
		// memory shows the kit before the reload, then the stored slot: no image is taken (the restore sets what
		// memory must show).
		int m_reloadsPending = 0;
		double m_reloadQueuedMs = 0;
		int m_restoreKit = -1;
		static constexpr double g_reloadHoldMs = 10000;	// a reload not restored by then holds nothing any more
		bool reloadHolds() const { return m_restoreKit >= 0
			|| (m_reloadsPending > 0 && clock() - m_reloadQueuedMs < g_reloadHoldMs); }
		uint32_t m_nextRecvTag = 1;
		std::map<uint32_t, Ref> m_recvRefs;		// a dump on the RECV session -> the push it is
		Pushes m_pushes;
		elektronData::PatternMirror<elektronData::MmPattern> m_mirror;
		void noteOlderReply(const Ref& _r, const Bytes& _sent, const Bytes& _got);
		void noteReply(const Ref& _r, const char* _outcome, size_t _bytes);
		std::string m_lastReply;				// B-202: what became of the last reply while its push waited
		double m_lastReplyMs = -1;
		std::string m_olderReply;				// B-202: the last older reply to a read-back, for the status line
		double m_olderReplyMs = -1;
		int m_olderReplies = 0;
		std::map<Ref, int> m_readBackAgain;		// B-202: a push's read-back asked again after an older reply (onDump)
		// B-202: what a push's read-back got since it was asked: the requests sent for it and the replies of its document
		struct ReadBackTrace
		{
			double askedMs = 0;
			int requests = 0;
			int replies = 0;
			int lost = 0;	// times its read was found neither in flight nor queued, and asked again (pumpPushes)
		};
		std::map<Ref, ReadBackTrace> m_readBackTrace;
		std::set<Ref> m_loadAfter;				// kit slots to LOAD KIT once their waiting dump goes
		bool m_kitDumpHold = false;				// kit delivery (a dump or live edits) held the last memory image
		double m_portHeldSinceMs = -1;			// B-027: since when the port's parameter layer holds its values (-1: it does not)
		// Without the panel: what waits for the person's SYSEX RECV, in order (a dump names its push).
		struct Waiting
		{
			Bytes bytes;
			std::optional<Ref> ref;
		};
		std::vector<Waiting> m_manual;
		bool m_reactivateGlobal = false;	// HW MIDI: the active global was written; SET ACTIVE GLOBAL before PLAY

		deskCore::LoadQueue<Ref> m_loads;
		bool m_backgroundQueued = false;

		Telemetry m_tel;
		deskCore::SongRowHeard m_songRow;	// 0.3.5: the row heard (the RAM byte runs ahead of the pass)
		// "playing" is the RAM flag or the step byte advancing (watchStep, onTelemetry)
		bool m_playing = false;
		StepWatch m_steps;
		Probe m_probe = Probe::Missing;
		deskCore::WireFacts m_wire;
		int m_curPattern = -1, m_curKit = -1, m_curSong = -1, m_curGlobal = -1, m_songMode = -1;
		int m_activateGlobal = -1;	// the active global's slot to make active again (0x56) once RECV is left
		bool m_clockGlobal = false;	// that global was written for Ableton Link (cmdFollowHost): a PLAY may wait for it, RECV is left soon
		int m_chooseGlobal = -1;	// the slot chosen while RECV was busy: 0x56 before the next macro (B-067, B-071)
		// The slot the editor made active (globalSlot) until the status shows it: a dump of the old active global read
		// back meanwhile must not make that one active again over the choice (the 0.5.0 gate's mm-global-slot).
		// Given up once the 0x56 for it went g_chosenGlobalMs ago and the status still says another.
		int m_chosenGlobal = -1;
		double m_chosenSentMs = -1;	// when the 0x56 for it went (-1: still waits for RECV to be left)
		static constexpr double g_chosenGlobalMs = 3000;
		int m_baseChannel = -1;		// the active global's base channel as last read (-1: not yet)
		double m_channelsSettleUntilMs = -1e9;	// B-051: after a base channel change, no channel messages until then
		static constexpr double g_channelsSettleMs = 6000;
		int m_poly = -1;			// the audio mode (SET STATUS 0x20): 0 mono, 1 POLY; -1 unknown
		// DESIGN-UNIFY.md 4.4: what the editor set and memory has not shown yet: the twelve mutes (bit t of
		// Telemetry::mutes), POLY and the tempo (BPM x 24). The machine document says these until then.
		std::array<deskCore::FieldExpectation<bool>, elektronData::g_mmTrackEnd> m_expectMute{};
		deskCore::FieldExpectation<bool> m_expectPoly;
		deskCore::FieldExpectation<int> m_expectFocus;	// 0.6 wave 9: the TRACK the editor pressed for POLY
		deskCore::FieldExpectation<int> m_expectTempo;
		RecordReads m_recordReads;		// RECORD's read-backs (watchRecord)
		bool m_exitHeld = false;		// liveErase: EXIT is down on the panel
		double m_exitSeenMs = 0;
		int m_eraseTrack = -1;			// liveErase: the track in focus while EXIT is held		// liveErase: the page's last word that the key is still held
		// liveErase: the page says the key is still held every 250 ms; without word for this long EXIT is let go (a page that
		// went away, reloaded or died while Delete was held)
		static constexpr double g_eraseQuietMs = 1000;
		int m_stepCursorSent = -1;		// STEP RECORDING: the cursor the last transport message said
		struct RecLock { int track = 0, param = 0, step = 0; double atMs = 0; };
		uint64_t m_take = 0;			// the recording that runs or ran last, a change of the mode is a new one (takeOf)
		bool m_liveTake = false;		// it is LIVE RECORDING on our own engine: m_live has its rounds
		deskCore::LiveTake m_live;
		bool m_takingBack = false;		// submit(): an Undo or a Redo
		double m_takeMs = -1e18;		// the machine last recorded
		std::optional<RecLock> m_recLock;	// the step the last value sent while LIVE RECORDING locks (noteRecLock)
		int m_queuedPattern = -1;
		int m_relinked = -1;			// the pattern whose edit waits for SYSEX RECV with a new kit link (relinkPattern)
		int m_kitAsked = -1;			// LOAD KIT or SAVE KIT sent, and the machine has not said yet that this kit plays
		double m_kitAskedMs = -1e9;
		TelemetryOut m_telemetryOut;	// the transport message last published (telemetryDue)
		double m_lastStatusMs = -1e9;
		int m_patternHeard = -1;	// the telemetry's pattern, as last seen
		// B-195: the machine may be sending a waveform's dump (0x5D, about 7 KB, 2.3 s on a cable), the answer to a 0x5E the
		// editor sent. Until it is in, or the time a whole dump takes is over, the desk asks the machine nothing (its status
		// polls and its reads): the Monomachine that makes a status reply while it sends the dump can hang for good
		// (interrupts off, waiting for its MIDI out; mmDigiproManagerFirmwareTest).
		double m_waveDumpUntilMs = -1e9;
		// B-202: what held the load queue while reads waited (LoadQueue::held, the wave dump gate, not ready), since when,
		// how much longer it said; and when pumpLoads last ran (the status line's readsHeld)
		std::string m_readsHeldWhy;
		double m_readsHeldSinceMs = -1;
		double m_readsHeldMoreMs = 0;
		double m_loadsPumpedMs = -1;
		void sendRequest(const Ref& _r);
		void noteReadsHeld(double _now, const std::string& _why, double _moreMs);
		static constexpr size_t g_waveDumpBytes = 7100;			// a 0x5D dump, as SyxWaves's read waits for one
		static constexpr double g_waveDumpMarginMs = 500;
		bool waveDumpComing(const double _now) const { return _now < m_waveDumpUntilMs; }
		double m_lastRoundTripMs = -1;
		deskCore::Sequencer<Act> m_sequence;
		// MM-P8: the chain (or CLEAR) the page asked for while keys were on their way, sent after them
		deskCore::Latest<deskCore::ChainRequest> m_chain;
		double m_keysUntilMs = -1e9;	// the desk's last panel keys are through by then
		// 0.3.4: PLAY or STOP asked while the panel was busy (a dump on its way to SYSEX RECV, which the stream paces
		// at cable speed while playing): pressed once it is free (pumpTransport), the newest wins, given up after a while.
		// B-135: pause, resume and the panic's STOP wait the same way (they were refused or lost)
		enum class TransportWait : uint8_t { Play, Stop, Pause, Resume, Panic };
		std::optional<TransportWait> m_pendingTransport;
		bool m_hostStopWaits = false;	// B-210: the pending STOP is the host's (dropped when the host plays again)
		// B-210: the editor paused the emulated machine (its panel's PLAY), until it plays again or a STOP, PLAY or panic is
		// pressed: the firmware keeps its song while paused, so LOAD SONG is refused (the RAM flag reads 0 paused or stopped)
		bool m_paused = false;
		// PLAY or MIDI Continue went out and no STOP since: a machine that follows a standing DAW waits for its clock then and,
		// as when paused, keeps its song, while the playhead says stopped. LOAD SONG presses STOP first (cmdLoadSong)
		bool m_started = false;
		bool waitsForClock() const { return m_started && !m_playing && panelTransport(); }
		void waitTransport(TransportWait _w);
		bool pressWaiting(TransportWait _w);
		std::optional<Value> m_pendingRecord;	// review 1 (B-092): RECORD waiting for the panel (pumpRecord)
		double m_pendingRecordMs = 0;
		bool m_recordWaiting = false;
		double m_pendingTransportMs = 0;
		// B-129: a MIDI track's mute (the MUTE window's keys) asked while the panel was busy waits as PLAY and STOP do
		// (pumpMidiMutes): per track the newest, given up after g_transportWaitMs
		std::array<std::optional<bool>, 6> m_pendingMidiMute{};
		double m_pendingMidiMuteMs = 0;
		// B-060: track numbers (transposesMoved) whose transposes the next dump of the pattern that plays moves, and
		// those of dumps on the wire, applied once the machine took them; the track in focus (status 0x22) to go back to
		uint8_t m_trnWanted = 0;
		uint8_t m_trnDue = 0;
		int m_focus = -1;
		double m_focusAskedMs = -1;
		double m_focusSeenMs = -1e9;
		static constexpr double g_focusWaitMs = 300;
		// The keyboard's sounding notes (pressNote / releaseNotes)
		SoundingNotes m_notes;
	};
}
