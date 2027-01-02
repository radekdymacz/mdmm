#pragma once

#include "nativeClock.h"
#include "nativeUnread.h"

#include "elektronData/mdCommands.h"
#include "elektronData/mdGlobal.h"
#include "elektronData/mdKit.h"
#include "elektronData/mdPattern.h"
#include "elektronData/mdSamples.h"
#include "elektronData/mdSong.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace fna
{
	class Session;
	struct TrackParameters;
}

namespace mdNative
{
	// A Machinedrum in software without its firmware: it answers the machine's own MIDI (SysEx, CCs, notes, realtime), keeps
	// its kits, patterns, songs and globals, and plays them on the Native Groovebox engine (fna::Session). What it does with a
	// message follows what the editor's probes measured on OS 1.63 (doc/modern-ux/P1-RESULT.md, PROBES-manual-gaps.md).
	//
	// One thread at a time (the audio thread, or whoever holds the device lock). Rendering allocates nothing; a SysEx dump
	// received or answered allocates its value.
	class Machinedrum
	{
	public:
		using Bytes = std::vector<uint8_t>;

		static constexpr uint32_t g_sampleRate = 44100;
		static constexpr size_t g_tracks = 16;
		static constexpr size_t g_patterns = 128;
		static constexpr size_t g_outputs = 6;	// A-F: A and B carry the main mix

		Machinedrum();
		~Machinedrum();
		Machinedrum(const Machinedrum&) = delete;
		Machinedrum& operator=(const Machinedrum&) = delete;

		// One complete MIDI message, _offset frames into the next render.
		void receive(const uint8_t* _data, size_t _size, uint32_t _offset);

		// The keys an editor presses, by the names of md::panelKeySequence. False: this machine has no such key.
		// "play" (again: pause; while recording: recording off, the pattern plays on), "stop" (twice: every voice off),
		// "trig1".."trig16", "recordPlay" (live recording), "record" (ends it), "page" (the knobs' next page),
		// "chain:<bank>:<trig>,<trig>..." (0-based; "bankGroup" just before it: banks E-H), and "hold:<key>" / "release:<key>"
		// for "exit", "trig<n>" and "knobA".."knobH": EXIT and a TRIG key held while recording take that track's trigs away
		// as they play, EXIT and a knob that parameter's locks of the selected track.
		bool pressKey(std::string_view _key);
		// DATA ENTRY _encoder (0-7) of the knob page, on the selected track. While recording the value is also a lock on the
		// track's next trig (P3: CCs are not recorded).
		void turnKnob(uint8_t _encoder, int _steps);
		// BANK _bank (0-7) held and TRIG keys _trigs pressed: two or more make a chain, which loops; one is a pattern.
		void pickPatterns(uint8_t _bank, const uint8_t* _trigs, size_t _count);
		void record();
		void play();
		void stop();
		void trig(size_t _track, uint8_t _velocity = 127);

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
			int pattern = 0;		// as the machine reports it: the next pattern about two steps before it starts
			int kit = 0;
			int songRow = 0;
			int songRepeats = 0;	// passes of the row still to come
			uint16_t mutes = 0;
			bool playing = false;
			bool songMode = false;
			bool recording = false;
			int knobPage = 0;		// 0 SYNTHESIS, 1 EFFECTS, 2 ROUTING
		};
		Status status() const;

		struct Chain
		{
			std::array<uint8_t, 16> patterns{};
			size_t length = 0;		// 0: none
			size_t next = 0;		// the entry that comes next
		};
		const Chain& chain() const { return m_chain; }
		// Each track's largest sample since the last call, after its level, before the master effects and the volume (1 = 0 dBFS).
		// The thread that renders.
		std::array<float, g_tracks> takeTrackPeaks();
		uint32_t latency() const;	// frames from an event to its sound
		// Frames from a step that begins _ahead frames from now (below 0: ago) to the sound of its trig: the machine's own control cycle and the output,
		// as on the original. What must meet the beat (a click) counts from here, not from the step.
		uint32_t trigDelay(int _ahead = 0) const;
		// Frames since the step that plays began, by the clock without swing; a few below 0 when it is just ahead of the audio.
		int stepAge() const;

		// The kit that plays, unsaved edits included; its version counts the changes.
		const elektronData::MdKit& workingKit() const { return m_kit; }
		uint32_t workingKitVersion() const { return m_kitVersion; }
		const elektronData::MdPattern& pattern(const uint8_t _slot) const { return m_patterns[_slot & 127]; }
		const elektronData::MdGlobal& global() const { return m_globals[m_global]; }
		// What a file made of it needs to know (mdJucePlugin/mdWavRender.h): the song that plays, its slot, BPM x 24.
		const elektronData::MdSong& song() const { return m_song; }
		uint8_t songSlot() const { return m_songSlot; }
		uint16_t tempo() const { return m_tempo; }

		// The sample slots; the pointer changes with the content.
		std::shared_ptr<const elektronData::MdSampleBank> samples() const { return m_samples; }
		// Brings the RAM recordings into samples(), for a host that shows them: to call some 20 to 60 times a second, where render() is
		// called. It is read while it grows, and comes
		// when nothing was added for g_ramRest calls or the next one starts. Without peaks.
		static constexpr uint8_t g_ramRest = 6;
		void readRam();
		// A sample (16-bit, _rate Hz) as a track with these eight values (PTCH DEC HOLD BRR STRT END RTRG RTIM) plays it: 44.1 kHz,
		// without effects, ten seconds at most. _slot: 0 to 47, -1 a RAM take (ROM-01 to 24 count their values another way).
		static std::vector<int16_t> samplePlayed(const std::vector<int16_t>& _pcm, uint32_t _rate, int _slot, const std::array<uint8_t, 8>& _values,
			const std::optional<std::pair<uint32_t, uint32_t>>& _loop = std::nullopt);

		// Everything the machine keeps, as one block (documents as their own SysEx dumps). setState changes nothing when
		// the block is not one.
		void getState(Bytes& _state) const;
		// the same in parts, one document each: a beat that plays has no time for all of them at once
		size_t stateParts() const;
		void getStatePart(size_t _part, Bytes& _state) const;
		bool setState(const uint8_t* _data, size_t _size);
		// Whether setState would take all of it: the block and every document in it came through unchanged.
		static bool stateWhole(const uint8_t* _data, size_t _size);

		// Back to the start content: the original's (nativeOriginalContent.h) when the build has it, or starterContent.
		void reset();

	private:
		using Kit = elektronData::MdKit;
		using Pattern = elektronData::MdPattern;
		using Song = elektronData::MdSong;
		using Global = elektronData::MdGlobal;

		struct Timed
		{
			uint32_t offset = 0;
			uint8_t size = 0;			// 1-3: a short message; 0: m_sysexIn[index]
			std::array<uint8_t, 3> data{};
			size_t index = 0;
		};

		void factoryContent();
		void handle(const Timed& _message);
		void onShort(uint8_t _status, uint8_t _a, uint8_t _b);
		void onControl(uint8_t _channel, uint8_t _cc, uint8_t _value);
		void onNote(uint8_t _note, uint8_t _velocity);
		void onSysex(const Bytes& _m);
		void onCommand(const Bytes& _m);
		void onDump(const Bytes& _m);
		void onSampleDump(const Bytes& _m);
		void send(Bytes _m);
		void sendStatus(uint8_t _param);

		// the working kit into the engine
		void loadKit(uint8_t _slot);
		void linkKit();
		void restage();
		void kitChanged() { ++m_kitVersion; }
		void applyKit();
		void applyTrack(size_t _track);
		void applyParam(size_t _track, uint8_t _param);
		void applyMasterFx();
		void applyRouting();
		void applyMutes();
		uint16_t silent(uint16_t _mutes) const;
		void setSolo(const elektronData::MdOwnSolo& _solo);
		void setParam(size_t _track, uint8_t _param, uint8_t _value);
		void applySamples();

		// patterns into the sequencer
		void writePattern(const Pattern& _pattern, size_t _start, size_t _end, bool _blank);
		void writeStep(size_t _track, size_t _step);
		void selectPattern(uint8_t _slot);
		void carryKit(uint8_t _slot);
		void returnKits();
		bool untouched(uint8_t _kit) const;
		void cuePattern(uint8_t _slot);
		void stage(uint8_t _slot, size_t _start, size_t _end);
		void playingPatternChanged();
		void cueRow(int _row);
		void cueNext();
		void uncue();
		void songModeWhilePlaying();
		void takeSong(const Song& _song);
		int nextRow();
		void startRow(int _row);
		void rowBegins();
		void clearLoops() { m_loops.fill(-1); }
		void afterBlock();
		void switched();

		// live recording (nativeMachinedrumRecord.cpp)
		struct Place
		{
			uint64_t at = 0;		// the sequencer's step count
			uint8_t pattern = 0;
			uint8_t step = 0;
		};
		bool holdKey(std::string_view _key, bool _down);
		bool pressChain(std::string_view _keys);
		size_t playedSteps() const;
		Place placeOf(uint64_t _at) const;
		void recordTrig(size_t _track);
		void recordLocks(size_t _track, const Place& _place);
		void recordBlock();
		void stepBegan(const Place& _place);

		// transport
		float bpm() const { return static_cast<float>(m_tempo) / 24.0f; }
		bool follows() const;
		bool controlIn() const;
		void start();
		void begin(size_t _step);
		void pause();
		void resume();
		void songPosition(uint16_t _sixteenths);
		void clockTick();
		void setTempo(uint16_t _tempo);
		void settle();
		void renderBlock(const float* const* _in, float* const* _out, size_t _frames);

		std::unique_ptr<fna::Session> m_session;
		std::unique_ptr<fna::TrackParameters> m_blank;	// a track as the engine makes it
		std::unique_ptr<fna::TrackParameters> m_build;

		std::vector<Kit> m_kits;
		// Kits a new pattern got from the one that played (carryKit): what the slot held, and the copy. Looking at a pattern
		// changes nothing: until a step or a value is set the slot is given back when the pattern is left (returnKits).
		struct Lent
		{
			Kit before, copy;
		};
		std::map<uint8_t, Lent> m_lent;
		std::vector<Pattern> m_patterns;
		std::vector<Song> m_songs;
		std::vector<Global> m_globals;
		struct Sample
		{
			std::shared_ptr<const std::vector<int16_t>> pcm;
			uint32_t rate = 0;
			std::string name;
			int32_t loop = -1, loopEnd = 0;	// from where to where it goes on sounding (nothing after that plays); negative: it ends

			bool operator==(const Sample& _o) const { return pcm == _o.pcm && rate == _o.rate && name == _o.name && loop == _o.loop && loopEnd == _o.loopEnd; }
		};
		using Samples = std::array<Sample, elektronData::g_mdRomSlots>;
		static const Samples& factorySamples();		// what the ROM slots hold at the start; empty without the original samples
		Samples m_pcm;
		std::shared_ptr<const elektronData::MdSampleBank> m_samples;
		struct RamTake
		{
			uint32_t take = 0;		// how many were started
			int64_t length = 0;		// of it, when last looked at
			int32_t rate = 0;
			uint8_t rest = 0;		// how often it was not longer than the time before
			bool shown = true;
			std::vector<int16_t> pcm;
		};
		std::array<RamTake, 4> m_takes;
		bool m_showsRam = false;

		Kit m_kit;				// the working kit
		Song m_song;			// the working song
		uint32_t m_kitVersion = 1;
		uint8_t m_kitSlot = 0;
		uint8_t m_pattern = 0;
		int m_queued = -1;		// pattern mode: the pattern that comes next
		Chain m_chain;
		bool m_otherBanks = false;	// "bankGroup" was pressed: the next chain is in E-H
		uint8_t m_songSlot = 0;
		uint8_t m_global = 0;
		uint8_t m_track = 0;
		uint16_t m_mutes = 0;		// the person's or the song row's, also while a solo holds
		bool m_soloing = false;
		uint16_t m_solo = 0;		// heard alone; none while m_soloing: the solo is on the other machine
		uint16_t m_tempo = 125 * 24;
		bool m_songMode = false;

		bool m_playing = false;
		std::array<std::vector<std::pair<uint8_t, uint8_t>>, g_tracks> m_hitValues;	// MdOwnHit: for the next hit by hand
		uint32_t m_stepValues = 0;	// tracks that may still have the values of the last step that played
		bool m_paused = false;
		int m_position = -1;	// a song position received while stopped
		int m_row = 0;				// -1: the song begins when the pattern that plays ends
		int m_cued = -1;		// the row that comes next, -1 none yet
		uint32_t m_rowPasses = 0;	// the sequencer's passes when the row began
		int m_rowRepeats = 0;
		bool m_staged = false;		// a pattern waits in the sequencer
		bool m_ending = false;		// the song ends with this pass
		uint32_t m_kitLoads = 0;
		std::array<int16_t, 256> m_loops{};
		std::array<int16_t, 256> m_loopsBefore{};	// before the row that waits was chosen
		size_t m_shownStart = 0;	// the first step of the pattern that the row plays
		size_t m_shownLength = 0;	// and how many, 0 outside a song

		bool m_recording = false;
		uint8_t m_knobPage = 0;
		uint64_t m_steps = 0;		// the steps that began, as the sequencer counts them
		bool m_exitHeld = false;
		uint16_t m_trigsHeld = 0;
		uint8_t m_knobsHeld = 0;
		std::array<uint32_t, g_tracks> m_turned{};	// parameters turned while recording: locks on the track's next trig
		struct Recorded
		{
			Place place;
			uint8_t track = 0;
		};
		Unread m_unread;
		std::vector<Recorded> m_recorded;	// trigs played ahead of their step: the engine gets them once it has passed

		// the MIDI clock followed
		bool m_armed = false;
		uint64_t m_frame = 0;
		ClockFollower m_clock;

		std::vector<Timed> m_in;
		std::vector<Bytes> m_sysexIn;
		std::vector<Message> m_out;
		uint32_t m_now = 0;			// the frame of the render that is being made
		double m_clockOut = 0;		// frames to the next MIDI clock sent

		struct Transfer
		{
			bool active = false;
			uint8_t slot = 0;
			uint32_t rate = 0;
			uint8_t bits = 16;
			uint32_t length = 0;
			int32_t loop = -1, loopEnd = 0;
			uint8_t packet = 0;		// the number of the one to come
			std::vector<int16_t> samples;
		} m_transfer;

		std::array<std::vector<float>, 12> m_tap;
	};

	// This project's own kits and patterns a new machine starts with (nativeStarter.cpp).
	void starterContent(std::vector<elektronData::MdKit>& _kits, std::vector<elektronData::MdPattern>& _patterns);
	elektronData::MdKit blankKit(uint8_t _slot);
	elektronData::MdPattern blankPattern(uint8_t _slot);
}
