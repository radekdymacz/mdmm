#pragma once

#include "nativeArp.h"
#include "nativeClock.h"
#include "nativeUnread.h"

#include "elektronData/mmGlobal.h"
#include "elektronData/mmKit.h"
#include "elektronData/mmLayers.h"
#include "elektronData/mmPattern.h"
#include "elektronData/mmSong.h"

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace fna
{
	class Session;
	struct TrackParameters;
}

namespace mdNative
{
	// A Monomachine in software without its firmware, as nativeMachinedrum.h's Machinedrum: it answers the machine's own
	// MIDI, keeps its kits, patterns, songs and globals, and plays them on the Native Groovebox engine. What it does with a
	// message follows what the editor's probes measured on OS 1.32B (doc/modern-ux/MM-P0-RESULT.md, PROBES-manual-gaps.md).
	// Dumps are taken at any time: there is no SYSEX RECV screen here.
	//
	// Not played: the locks of LFO values that a MIDI track hears. An arpeggiator plays a track's held notes
	// but not in POLY, where every note has its voice. Recording writes the synth tracks, not the MIDI tracks.
	//
	// Every synth track can have a second sound, B, which plays the same notes; BLEND mixes the two (elektronData/mmLayers.h,
	// sounds B). In the engine it is a track of its own, 16 behind the track's. Step locks move the track's own sound.
	//
	// Six tracks are the machine's; ten more, T7-T16, are this engine's own (elektronData/mmLayers.h): synth tracks without
	// a MIDI channel, which the messages of MmOwn reach, and the AUTO channel when one is in focus.
	//
	// One thread at a time. Rendering allocates nothing; a SysEx dump received or answered allocates its value.
	class Monomachine
	{
	public:
		using Bytes = std::vector<uint8_t>;

		static constexpr uint32_t g_sampleRate = 44100;
		static constexpr size_t g_tracks = elektronData::g_mmAllTracks;	// the synth tracks
		// What plays them in the engine: a place for each track, and more for the tracks that play several notes at once
		// (VOICES). The sounds B have as many behind them.
		static constexpr size_t g_places = g_tracks + elektronData::g_mmExtraVoices;
		static constexpr size_t g_midiTracks = 6;
		// Inside, sound B of synth track t is track g_second + t of the kit: part and % 6 find it as they do T7-T16.
		static constexpr uint8_t g_nrpnMidi = 0x38;	// the first of a track's 8 MIDI page values: a sound B's settings
		static constexpr size_t g_second = static_cast<size_t>(elektronData::mmPlaceOf(elektronData::g_mmSecondFirst));
		static constexpr size_t g_patterns = 128;
		static constexpr size_t g_outputs = 6;	// A-F: AB, CD, EF

		enum class Recording : uint8_t { Off, Grid, Live, Step };

		Monomachine();
		~Monomachine();
		Monomachine(const Monomachine&) = delete;
		Monomachine& operator=(const Monomachine&) = delete;

		// One complete MIDI message, _offset frames into the next render.
		void receive(const uint8_t* _data, size_t _size, uint32_t _offset);

		// The panel's keys the editor uses.
		void play();		// again: pause

		// The guard for a host whose processor may be too slow for every voice (the browser): how much of the time the sound took
		// lately, 1 is all of it, told every 50 ms or so between two blocks. Near all of it fewer voices play: the ones let go
		// longest ago fade out first, then the oldest keys of the largest chord. They come back one by one. Never told: all play.
		// Below 0: nobody waits for the sound (a render to a file), all play at once.
		void setLoad(double _load);

		// Off: only what the original has. Six synth tracks of one sound, chords in POLY alone, no effects beyond the original's.
		// The kits, patterns and songs keep everything, and on brings it back. The person's choice, not a part of state().
		void setExtras(bool _on);
		size_t soundingVoices() const { return sounding(); }
		// how many notes a track plays at once by its VOICES, 1 when they are off or none is left
		size_t trackVoices(const size_t _track) const { return hasVoices(_track) ? m_voices[_track].size() : 1; }
		void stopKey();		// [STOP]: pressed while nothing plays it also ends what still sounds, as an echo that feeds itself
		void stop();		// and every held note is let go; stopped already: the chain ends too
		void toggleBankGroup() { m_bankGroup ^= 1; }
		void toggleMidiMute(size_t _track) { m_mutes ^= _track < g_midiTracks ? 1u << (6 + _track) : 0u; }
		void selectTrack(size_t _track);	// the synth track (0-15) the AUTO channel and POLY play
		// RECORD: GRID RECORDING, or out of STEP RECORDING; LIVE goes to GRID. RECORD + PLAY: LIVE. STOP + RECORD: STEP.
		void pressRecord();
		void recordLive();
		void recordSteps();
		void holdExit(bool _down) { m_exitHeld = _down; }	// LIVE RECORDING: the notes of the track in focus go as they pass
		void moveStep(int _by);		// STEP RECORDING: LEFT, RIGHT
		void clearStep();			// and ENTER: the step is emptied, the next one comes
		// BANK _bank (0-3) of the bank group held, the TRIG keys (0-15) pressed in order: one picks a pattern, more are a chain.
		void pickPatterns(uint8_t _bank, const uint8_t* _trigs, size_t _count);

		// _in: left and right (null: silence). _out: g_outputs channels, each may be null. Replaces them.
		void render(const float* const* _in, float* const* _out, size_t _frames);

		// What the machine sent since the last call, in order; _offset counts from the start of the last render.
		struct Message
		{
			uint32_t offset = 0;
			Bytes data;
		};
		std::vector<Message> takeOutput();
		bool hasOutput() const { return !m_out.empty(); }

		struct Status
		{
			int step = 0;			// the step that plays, 0-based
			int pattern = 0;
			int kit = 0;
			int songRow = 0;
			int songSteps = 0;		// played since PLAY
			uint32_t mutes = 0;		// bits 0-5 the synth tracks, 6-11 the MIDI tracks, 12-21 T7-T16
			uint16_t tempo = 0;		// BPM x 24
			uint8_t bankGroup = 0;	// 0 A-D, 1 E-H
			bool playing = false;
			bool songMode = false;
			uint8_t recording = 0;	// Recording
			uint8_t stepCursor = 0;	// STEP RECORDING: the step a note is written to next
			uint32_t dumps = 0;		// dumps taken so far
			uint32_t badDumps = 0;	// and refused
		};
		Status status() const;
		uint32_t latency() const;	// frames from an event to its sound
		// Frames from a step that begins _ahead frames from now (below 0: ago) to the sound of its trig: the machine's own control cycle and the output,
		// as on the original. What must meet the beat (a click) counts from here, not from the step.
		uint32_t trigDelay(int _ahead = 0) const;
		// Frames since the step that plays began, by the clock without swing; a few below 0 when it is just ahead of the audio.
		int stepAge() const;

		struct Chain
		{
			std::array<uint8_t, 16> patterns{};
			size_t length = 0;		// 0: none
			size_t next = 0;		// the entry that comes next
		};
		const Chain& chain() const { return m_chain; }
		// Each track's largest sample since the last call, after its level, before the volume (1 = 0 dBFS). The
		// voices of a chord count for the track whose sound they play. The thread that renders.
		std::array<float, g_tracks> takeTrackPeaks();

		// The kit that plays, unsaved edits included; its version counts the changes.
		const elektronData::MmKit& workingKit() const { return m_kit; }
		uint32_t workingKitVersion() const { return m_kitVersion; }
		uint8_t kitSlot() const { return m_kitSlot; }
		const elektronData::MmPattern& pattern(const uint8_t _slot) const { return m_patterns[_slot & 127]; }
		const elektronData::MmGlobal& global() const { return m_globals[m_global]; }
		// What a file made of it needs to know (mdJucePlugin/mdWavRender.h): the song that plays, its slot, BPM x 24.
		const elektronData::MmSong& song() const { return m_song; }
		uint8_t songSlot() const { return m_songSlot; }
		uint16_t tempo() const { return m_tempo; }

		// The user waveforms (0-63) come as dumps (0x5d) and are asked for with 0x5e; erased (-1: all), the engine's own plays.
		void eraseWave(int _wave);
		bool hasWave(size_t _wave) const { return _wave < m_waves.size() && !m_waves[_wave].empty(); }

		// Everything the machine keeps, as one block (documents as their own SysEx dumps). setState changes nothing when
		// the block is not one.
		void getState(Bytes& _state) const;
		// the same in parts, one document each: a beat that plays has no time for all of them at once
		size_t stateParts() const;
		void getStatePart(size_t _part, Bytes& _state) const;
		bool setState(const uint8_t* _data, size_t _size);
		// Whether setState would take all of it: the block and every document in it came through unchanged.
		static bool stateWhole(const uint8_t* _data, size_t _size);

		// Back to the start content: the original's (nativeOriginalContent.h) when the build has it, or monomachineStarter.
		void reset();

	private:
		using Kit = elektronData::MmKit;
		using Pattern = elektronData::MmPattern;
		using Song = elektronData::MmSong;
		using Global = elektronData::MmGlobal;

		struct Timed
		{
			uint32_t offset = 0;
			uint8_t size = 0;			// 1-3: a short message; 0: m_sysexIn[index]
			std::array<uint8_t, 3> data{};
			size_t index = 0;
		};
		// What of a pattern plays: a song row takes a part of it, transposed.
		struct Part
		{
			size_t start = 0;
			size_t length = 0;		// 0: to the pattern's end
			int transpose = 0;
			std::array<int8_t, g_tracks> tracks{};
			std::array<int8_t, g_midiTracks> midiTracks{};
		};

		void factoryContent();
		// The document that holds synth track _track (0-15), where it is track _track % 6.
		template<typename Doc> static Doc& part(Doc& _doc, const size_t _track) { return _track < 6 ? _doc : _doc.more[_track / 6 - 1]; }
		static uint32_t muteBit(const size_t _track) { return 1u << elektronData::mmTrackAt(static_cast<int>(_track)); }
		bool untouched(size_t _track) const;
		static bool isSecond(const size_t _track) { return _track >= g_second && _track < g_second + g_tracks; }
		// Each place that plays track _track of the kit (or its sound B)
		template<typename Call> void eachVoice(const size_t _track, const Call& _call) const
		{
			const auto from = isSecond(_track) ? _track - g_second : _track;
			for(size_t t = 0; t < g_places; ++t)
				if(m_source[t] == from)
					_call(isSecond(_track) ? g_places + t : t);
		}
		const std::array<uint8_t, 8>& secondOf(const size_t _track) const
		{
			return m_extras ? part(m_kit, g_second + _track).tracks[_track % 6].midi : elektronData::g_mmSecondStart;
		}
		// Does the machine have synth track _track: all sixteen, or the original's six (setExtras)?
		bool has(const size_t _track) const { return _track < (m_extras ? g_tracks : 6); }
		bool hasSecond(const size_t _track) const { return secondOf(_track)[elektronData::MmSecondOn] != 0; }
		// Has the sound B of a track something to play: its own, or notes for another track's (TRIG POS)? The engine's random
		// generators move with every trig, so a kit without sounds B sounds as it did before there were any.
		bool secondPlays(const Kit& _kit, size_t _track) const;
		void play(uint64_t _at, size_t _track, int _note, float _velocity, bool _on);
		void ownValues(uint64_t _at, size_t _place);
		void handle(const Timed& _message);
		void onShort(uint8_t _status, uint8_t _a, uint8_t _b);
		void onTrackMessage(size_t _track, uint8_t _status, uint8_t _a, uint8_t _b);
		void onNrpn(uint8_t _track, uint8_t _param, uint8_t _value);
		void onMultiTrig(uint8_t _note, uint8_t _velocity);
		void onMultiMap(uint8_t _note, uint8_t _velocity);
		void onSysex(const Bytes& _m);
		void onCommand(const Bytes& _m);
		void onOwn(elektronData::MmOwn _kind, const Bytes& _m);
		void assignMachine(size_t _track, uint8_t _machine, uint8_t _init);
		void setRouting(size_t _track, uint8_t _outputs, uint8_t _input);
		void onDump(const Bytes& _m);
		void onWave(const Bytes& _m);
		void send(Bytes _m);
		void sendStatus(uint8_t _param);

		void note(size_t _track, uint8_t _note, uint8_t _velocity);
		Arp::Settings arpOf(size_t _track) const;
		Arp::Settings midiArpOf(size_t _track) const;
		void arpNote(size_t _track, uint8_t _note, uint8_t _velocity, const Arp::Settings& _arp);
		void arpAdvance(size_t _frames);
		double tickFrames() const { return static_cast<double>(ClockFollower::g_tickNumerator) / m_tempo; }
		void release(size_t _track);
		void releaseAll();

		// the working kit into the engine
		void loadKit(uint8_t _slot);
		void linkKit();		// the pattern plays the kit that plays
		void restage();
		void kitChanged() { ++m_kitVersion; }
		void applyKit();
		void applyTrack(size_t _track);
		void applyPage(size_t _track, size_t _page);
		void applyLevels(size_t _track);
		void applyEffects(size_t _track);
		void blendMoves(size_t _frames);
		void applyRouting();
		void applyTracks();
		// Chords (elektronData/mmVoices.h): free tracks play the notes of the track in focus with its sound.
		bool chooseVoices();
		void chordNote(size_t _track, uint8_t _note, uint8_t _velocity);
		// A track without VOICES whose keys are held together plays them as a chord too, on the places no track's VOICES took.
		// Glide (PORT), LEGATO AMP off, the arpeggiator and a track that plays another one (TRIG POS) keep it at one note
		bool keysCanChord(size_t _track) const;
		void chordFromKeys(size_t _track);
		// The places that sound; those being given up count no more. giveUp: one of the voices of chords less, false: there is none.
		bool sounds(size_t _place) const;
		size_t sounding() const;
		bool giveUp();
		void keepChords(size_t _track);
		// VOICES: the track plays several notes at once, on places of its own
		bool hasVoices(const size_t _track) const { return m_ownVoices[_track]; }
		bool playsChords(const size_t _track) const { return hasVoices(_track) || (chordTrack() == _track && !m_voices[_track].empty()); }
		size_t chordTrack() const { return m_poly ? m_track : m_keys; }	// the one that plays chords without VOICES, or none (g_nobody)
		double panOffset(size_t _place) const;
		void chordLevel();
		double levelOf(size_t _voice) const;
		bool silent(const size_t _track, const uint32_t _mutes) const { return (heardMutes(_mutes) & muteBit(m_source[_track])) != 0; }
		// The tracks not heard with _mutes: while a solo holds, every other one
		uint32_t heardMutes(const uint32_t _mutes) const
		{
			if(m_extras)
				return m_soloing ? ~m_solo : _mutes;
			// a solo of tracks that are not there is none
			return (m_soloing && (!m_solo || (m_solo & ~g_moreMutes)) ? ~m_solo : _mutes) | g_moreMutes;
		}
		void setSolo(bool _on, uint32_t _tracks, uint32_t _mutes);
		void stageRowMutes(int _row);
		void applyMutes();
		void applyTune();
		void setParam(size_t _track, uint8_t _page, uint8_t _index, uint8_t _value);

		// patterns into the sequencer
		void writePattern(const Pattern& _pattern, const Part& _part, bool _blank, size_t _only = g_nobody);	// _only: one track's places
		void writeTrack(const Pattern& _pattern, size_t _track, size_t _start, size_t _length);
		void writeVoice(const Pattern& _pattern, size_t _track, size_t _t, size_t _voice, size_t _start, size_t _length);
		void writeLocks(const Pattern& _pattern, size_t _track, size_t _start, size_t _length);
		void selectPattern(uint8_t _slot);
		void stage(uint8_t _slot, const Part& _part);
		void playingPatternChanged();
		void playingVoicesChanged();
		void joystickMoved(size_t _track);
		Part partOf(int _row) const;
		Part playingPart() const;
		void cueRow(int _row);
		void cueNext();
		void uncue();
		void songModeWhilePlaying();
		void takeSong(const Song& _song);
		int nextRow();
		void startRow(int _row);
		uint32_t rowMutes(int _row) const;
		void rowBegins();
		void clearLoops() { m_loops.fill(-1); }
		void afterBlock();
		void switched();

		// recording (nativeMonomachineRecord.cpp)
		struct Place
		{
			uint64_t at = 0;		// the sequencer's step count
			uint8_t pattern = 0;
			uint8_t step = 0;
		};
		bool recordsLive() const { return m_recording == Recording::Live && m_playing; }
		void recordNote(size_t _track, uint8_t _note, bool _down);
		void recordValue(size_t _track, uint8_t _page, uint8_t _index, uint8_t _value);
		void recordStep(uint64_t _at);
		void recordPassed();
		void writeNote(Pattern& _pattern, size_t _track, size_t _step, uint8_t _note, bool _chord);
		void recorded(size_t _track, const Place& _place);
		void writeRecorded(size_t _track);
		Place placeOf(uint64_t _at) const;
		Place nearestPlace() const;

		// the MIDI tracks
		void midiStep(size_t _step);
		void midiAdvance(size_t _frames);
		void midiRelease(size_t _track);
		void midiStop(size_t _track);
		void midiArp(size_t _track, double _frames);
		std::array<uint8_t, 8> moved(size_t _track, std::array<uint8_t, 8> _page);
		void midiValues(size_t _track);
		void midiLfos();
		int midiNote(size_t _track, int _note) const;

		// transport
		float bpm() const { return static_cast<float>(m_tempo) / 24.0f; }
		bool follows() const { return global().tempoSync != 0; }
		bool transportIn() const { return global().transportIn != 0; }
		void start();
		void begin(size_t _step);
		void pause();
		void resume();
		void clockTick();
		void setTempo(uint16_t _tempo);
		void settle();
		void renderBlock(const float* const* _in, float* const* _out, size_t _frames);
		size_t playingStep() const;

		std::unique_ptr<fna::Session> m_session;
		std::unique_ptr<fna::TrackParameters> m_blank;	// a track as the engine makes it
		std::unique_ptr<fna::TrackParameters> m_build;

		std::vector<Kit> m_kits;
		std::vector<Pattern> m_patterns;
		std::vector<Song> m_songs;
		std::vector<Global> m_globals;

		std::array<Bytes, 64> m_waves;	// the user waveforms' dumps; empty: none

		Kit m_kit;				// the working kit
		Song m_song;			// the working song
		uint32_t m_kitVersion = 1;
		uint8_t m_kitSlot = 0;
		uint8_t m_pattern = 0;
		int m_queued = -1;		// pattern mode: the pattern that comes next
		uint8_t m_songSlot = 0;
		uint8_t m_global = 0;
		uint8_t m_track = 0;
		uint8_t m_midiSeq = 0;		// SET STATUS 0x21, kept
		uint8_t m_midiTrack = 0;
		uint8_t m_bankGroup = 0;
		uint32_t m_mutes = 0;		// the person's or the song row's, also while a solo holds
		bool m_extras = true;	// setExtras
		static constexpr uint32_t g_moreMutes = ((1u << elektronData::g_mmMoreTracks) - 1) << elektronData::g_mmMoreFirst;
		bool m_soloing = false;
		uint32_t m_solo = 0;		// heard alone; none while m_soloing: the solo is on the other machine
		uint16_t m_tempo = 125 * 24;
		int m_multiTranspose = 0;	// what a MULTI TRIG or MULTI MAP key added
		bool m_songMode = false;
		bool m_poly = false;
		Chain m_chain;
		uint32_t m_dumps = 0, m_badDumps = 0;

		Recording m_recording = Recording::Off;
		bool m_exitHeld = false;
		uint8_t m_stepCursor = 0;
		std::array<Place, g_tracks> m_lastNote{};	// where the track's note was recorded last: a key pressed with it is its chord
		struct Recorded
		{
			Place place;
			uint8_t track = 0;
		};
		Unread m_unread;
		struct Unrecorded
		{
			uint64_t until = 0;		// frame
			std::array<uint8_t, 4> value{};	// as MmOwn::Unrecorded has them
		};
		std::vector<Unrecorded> m_unrecorded;
		std::vector<Recorded> m_recorded;	// notes played ahead of their step: the engine gets them once it has passed

		std::array<std::bitset<128>, g_tracks> m_held;	// the notes MIDI holds
		static constexpr uint8_t g_nobody = 0xff;
		std::array<uint8_t, g_places> m_source{};	// whose sound and notes a place plays: its track's own, or as a voice of a chord
		using Voices = std::array<std::vector<uint8_t>, g_tracks>;
		Voices m_voices;							// the places that play a track's chords, its own first; empty: one note at a time
		std::array<bool, g_tracks> m_ownVoices{};	// by VOICES, not POLY
		struct Voice
		{
			int note = -1;			// that a key holds
			uint32_t used = 0;		// the higher, the later
		};
		std::array<Voice, g_places> m_voice{};		// by place
		uint32_t m_voiceUses = 0;
		size_t m_mostVoices = g_places;				// what setLoad leaves
		double m_load = 0;							// as told last
		uint64_t m_gaveUp = 0;						// the frame it gave voices up last
		uint8_t m_keys = g_nobody;	// the last track whose keys were held together: it gets its voices first
		size_t m_chord = 0;			// the most keys held since the last pause, for the level
		// The notes a track's arpeggiator turns into a run.
		struct Held
		{
			Arp arp;
			std::array<uint8_t, Arp::g_notes> notes{};	// in the order they came
			uint8_t count = 0;
			uint8_t velocity = 0;
			bool running = false, first = false;
			double left = 0;		// frames to the next note
		};
		std::array<Held, g_tracks> m_arps;
		std::array<double, g_tracks> m_blendPhase{};	// of BLEND's own movement
		// each engine track's DRIVE, WIDE and SPACE, and its texture (elektronData::MmTexture) behind them, as the engine has them
		static constexpr size_t g_texture = 3;
		using Effects = std::array<uint8_t, g_texture + elektronData::MmTextureEnd>;
		std::array<Effects, 2 * g_places> m_effects{};
		std::array<std::array<bool, 2>, 2 * g_places> m_inserts{};	// and which of its two inserts it has
		std::array<std::array<uint8_t, 4>, g_tracks> m_joystick{};	// right, left, up, down
		std::array<uint8_t, 2> m_nrpn{0x7f, 0x7f};

		bool m_playing = false;
		std::array<std::vector<std::array<uint8_t, 3>>, g_tracks> m_hitValues;	// MmOwn::Hit: for the next note by hand
		std::bitset<g_places> m_stepValues;	// places that may still have the values of the last step that played
		bool m_paused = false;
		int m_position = -1;	// a song position received while stopped
		int m_row = 0;				// -1: the song begins when the pattern that plays ends
		int m_cued = -1;		// the row that comes next, -1 none yet
		uint32_t m_rowPasses = 0;	// the sequencer's passes when the row began
		int m_rowRepeats = 0;
		bool m_staged = false;		// a pattern waits in the sequencer
		bool m_ending = false;		// the song ends with this pass
		uint32_t m_kitLoads = 0;
		std::array<int16_t, Song::g_rows> m_loops{};
		std::array<int16_t, Song::g_rows> m_loopsBefore{};	// before the row that waits was chosen
		Part m_part;				// what plays
		uint64_t m_steps = 0;		// the sequencer's steps handled
		int m_songSteps = 0;

		struct MidiVoice
		{
			std::array<uint8_t, 8> notes{};
			uint8_t count = 0;
			uint8_t channel = 0;
			double left = 0;		// frames to the note offs; negative: until a NOTE OFF
			std::array<uint8_t, 6> sent{};	// PB, PCHG, CC1-4 as they were sent last; 0xff none
			std::array<uint8_t, 8> page{};	// the MIDI page of its last trig, its locks in it
			uint8_t velocity = 0;
			Arp arp;
			std::array<uint8_t, Arp::g_notes> arpNotes{};
			uint8_t arpCount = 0;			// 0: no arpeggiator runs
			double arpLeft = 0;				// frames to its next note
		};
		std::array<MidiVoice, g_midiTracks> m_midi;
		// The LFOs of the synth tracks as the MIDI tracks beside them hear them (PAGE MIDI).
		struct MidiLfos;
		std::unique_ptr<MidiLfos> m_midiLfos;
		uint64_t m_midiPasses = 0;	// of 32 frames

		bool m_armed = false;
		uint64_t m_frame = 0;
		ClockFollower m_clock;

		std::vector<Timed> m_in;
		std::vector<Bytes> m_sysexIn;
		std::vector<Message> m_out;
		uint32_t m_now = 0;			// the frame of the render that is being made
		double m_clockOut = 0;		// frames to the next MIDI clock sent

		std::array<std::vector<float>, 6> m_tap;
	};

	// The engine's machine for a Monomachine machine number (SysEx 0x5b), as fna::MachineType; an unknown one is GND-GND.
	uint8_t monomachineType(uint8_t _machine);

	// This project's own start values and content (nativeMonoStarter.cpp): the seven DATA pages a machine starts at when it
	// is assigned, and the kits and patterns of a new machine.
	std::array<std::array<uint8_t, 8>, 7> monomachineStart(uint8_t _machine);
	void monomachineStarter(std::vector<elektronData::MmKit>& _kits, std::vector<elektronData::MmPattern>& _patterns);
	elektronData::MmKit blankMonoKit(uint8_t _slot);
	elektronData::MmPattern blankMonoPattern(uint8_t _slot);
}
