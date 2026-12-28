#pragma once

#include "nativeClock.h"

#include "elektronData/mdGlobal.h"
#include "elektronData/mdKit.h"
#include "elektronData/mdPattern.h"
#include "elektronData/mdSamples.h"
#include "elektronData/mdSong.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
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

		// The keys an editor presses: "play" (again: pause), "stop" (twice: every voice off), "trig1".."trig16". False: none.
		bool pressKey(const std::string& _key);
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
		};
		Status status() const;
		uint32_t latency() const;	// frames from an event to its sound

		// The kit that plays, unsaved edits included; its version counts the changes.
		const elektronData::MdKit& workingKit() const { return m_kit; }
		uint32_t workingKitVersion() const { return m_kitVersion; }
		const elektronData::MdPattern& pattern(const uint8_t _slot) const { return m_patterns[_slot & 127]; }
		const elektronData::MdGlobal& global() const { return m_globals[m_global]; }

		// The sample slots; the pointer changes with the content.
		std::shared_ptr<const elektronData::MdSampleBank> samples() const { return m_samples; }

		// Everything the machine keeps, as one block (documents as their own SysEx dumps). setState changes nothing when
		// the block is not one.
		void getState(Bytes& _state) const;
		bool setState(const uint8_t* _data, size_t _size);

		// Back to the start content (starterContent).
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
		void kitChanged() { ++m_kitVersion; }
		void applyKit();
		void applyTrack(size_t _track);
		void applyParam(size_t _track, uint8_t _param);
		void applyMasterFx();
		void applyRouting();
		void applyMutes();
		void setParam(size_t _track, uint8_t _param, uint8_t _value);
		void applySamples();

		// patterns into the sequencer
		void writePattern(const Pattern& _pattern, size_t _start, size_t _end, bool _blank);
		void selectPattern(uint8_t _slot);
		void stage(uint8_t _slot, size_t _start, size_t _end);
		void playingPatternChanged();
		void cueRow(int _row);
		int nextRow();
		void startRow(int _row);
		void rowBegins();
		void clearLoops() { m_loops.fill(-1); }
		void afterBlock();
		void switched();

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
		void renderBlock(const float* const* _in, float* const* _out, size_t _frames);

		std::unique_ptr<fna::Session> m_session;
		std::unique_ptr<fna::TrackParameters> m_blank;	// a track as the engine makes it
		std::unique_ptr<fna::TrackParameters> m_build;

		std::vector<Kit> m_kits;
		std::vector<Pattern> m_patterns;
		std::vector<Song> m_songs;
		std::vector<Global> m_globals;
		struct Sample
		{
			std::shared_ptr<const std::vector<int16_t>> pcm;
			uint32_t rate = 0;
			std::string name;

			bool operator==(const Sample& _o) const { return pcm == _o.pcm && rate == _o.rate && name == _o.name; }
		};
		using Samples = std::array<Sample, elektronData::g_mdRomSlots>;
		static const Samples& factorySamples();		// what the ROM slots hold at the start; empty without the original samples
		Samples m_pcm;
		std::shared_ptr<const elektronData::MdSampleBank> m_samples;

		Kit m_kit;				// the working kit
		Song m_song;			// the working song
		uint32_t m_kitVersion = 1;
		uint8_t m_kitSlot = 0;
		uint8_t m_pattern = 0;
		int m_queued = -1;		// pattern mode: the pattern that comes next
		uint8_t m_songSlot = 0;
		uint8_t m_global = 0;
		uint8_t m_track = 0;
		uint16_t m_mutes = 0;
		uint16_t m_tempo = 120 * 24;
		bool m_songMode = false;

		bool m_playing = false;
		bool m_paused = false;
		int m_position = -1;	// a song position received while stopped
		int m_row = 0;
		int m_cued = -1;		// the row that comes next, -1 none yet
		uint32_t m_rowPasses = 0;	// the sequencer's passes when the row began
		int m_rowRepeats = 0;
		bool m_staged = false;		// a pattern waits in the sequencer
		bool m_ending = false;		// the song ends with this pass
		uint32_t m_kitLoads = 0;
		std::array<int16_t, 256> m_loops{};
		size_t m_shownStart = 0;	// the first step of the pattern that the row plays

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
			std::vector<int16_t> samples;
		} m_transfer;

		std::array<std::vector<float>, 12> m_tap;
	};

	// This project's own kits and patterns a new machine starts with (nativeStarter.cpp).
	void starterContent(std::vector<elektronData::MdKit>& _kits, std::vector<elektronData::MdPattern>& _patterns);
	elektronData::MdKit blankKit(uint8_t _slot);
	elektronData::MdPattern blankPattern(uint8_t _slot);
}
