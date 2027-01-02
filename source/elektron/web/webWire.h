#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace mdmmWeb
{
	using Bytes = std::vector<uint8_t>;

	// What the two halves say to each other: one packet a message, its first byte the kind. The desk runs in the page, the
	// machine in the audio worklet, each in its own instance of the module; the page's script carries the packets.
	namespace toMachine
	{
		constexpr uint8_t Midi = 'M';		// one MIDI message
		constexpr uint8_t Key = 'K';		// a key's name (mdNative::Machinedrum::pressKey)
		constexpr uint8_t Knob = 'N';		// u8 encoder, i8 steps
		constexpr uint8_t MonoKeys = 'C';	// MonoKey, one byte each
		constexpr uint8_t BankTrigs = 'B';	// u8 bank, the TRIG keys
		constexpr uint8_t EraseWave = 'E';	// u8 the waveform + 1, 0 all
		constexpr uint8_t Audition = 'A';	// u32 rate, i16 samples; none: stop
		constexpr uint8_t SetState = 'S';	// what State gave; empty: as a new machine starts
		constexpr uint8_t GetState = 'G';
		constexpr uint8_t Click = 'H';		// u8 on, u8 ticks a step (elektronData::Click)
		constexpr uint8_t CountIn = 'J';	// u8 beats, u8 heard, u32 frames a beat; 0 beats: over now
		constexpr uint8_t Later = 'L';		// a packet for when the count-in is over (at once without one)
		constexpr uint8_t Extras = 'X';		// u8: EXTRA EFFECTS on (Monomachine::setExtras)
		constexpr uint8_t Mark = 'Q';		// u32: follows the desk's edits; Facts::mark gives it back
	}
	namespace toDesk
	{
		constexpr uint8_t Midi = 'M';
		constexpr uint8_t Facts = 'T';		// struct Facts
		constexpr uint8_t WorkingKit = 'W';	// the region the desk reads from an emulated machine's memory
		constexpr uint8_t Samples = 'P';	// the sample list
		constexpr uint8_t State = 'S';
		constexpr uint8_t Started = 'R';	// the machine holds another content now (SetState)
	}

	// The Monomachine's keys as our own machine has them (MmStudioLink::pressNativeKeys makes the same of the desk's)
	enum class MonoKey : uint8_t
	{
		Play, Stop, BankGroup, Record, RecordLive, RecordSteps, ExitDown, ExitUp, StepLeft, StepRight, StepClear,
		OpenRecv, OpenWaves, CloseRecv, Track1 = 0x20, MidiMute1 = 0x30
	};

	// What the machine publishes for its desk, about 60 times a second. Both halves are the same module: a plain copy.
	struct Facts
	{
		double frames = 0;		// rendered so far
		int32_t step = 0, pattern = 0, kit = 0, songRow = 0, songRepeats = 0, songSteps = 0;
		int32_t mutes = 0, tempo = 0, bankGroup = 0, knobPage = 0;
		int32_t playing = 0, songMode = 0, recording = 0, stepCursor = 0;
		int32_t recvActive = 0, menuOpen = 0;
		uint32_t dumps = 0, badDumps = 0;
		int32_t chainLength = 0, chainNext = 0;
		uint8_t chain[16]{};
		uint32_t auditionId = 0, auditionPosition = 0;
		int32_t auditionPlaying = 0;
		// the outputs since the last facts, after the volume
		float peak[6]{};
		float energy[6]{};		// the sum of the squares
		uint32_t meterFrames = 0;
		float trackPeak[16]{};	// each track's, T1-T16, before the volume
		uint32_t mark = 0;		// the last Mark that arrived: a working kit sent with it shows every edit up to there
	};

	class Writer
	{
	public:
		explicit Writer(const uint8_t _kind) { m_out.push_back(_kind); }
		template<typename T> Writer& put(const T& _value)
		{
			const auto* p = reinterpret_cast<const uint8_t*>(&_value);
			m_out.insert(m_out.end(), p, p + sizeof(T));
			return *this;
		}
		Writer& bytes(const void* _data, const size_t _size)
		{
			const auto* p = static_cast<const uint8_t*>(_data);
			m_out.insert(m_out.end(), p, p + _size);
			return *this;
		}
		Writer& text(const std::string& _s)
		{
			put(static_cast<uint32_t>(_s.size()));
			return bytes(_s.data(), _s.size());
		}
		Bytes take() { return std::move(m_out); }

	private:
		Bytes m_out;
	};

	// Reading past the end gives zeros and ok() is false.
	class Reader
	{
	public:
		Reader(const uint8_t* _data, const size_t _size) : m_at(_data), m_left(_size) {}
		template<typename T> T get()
		{
			T value{};
			if(const auto* p = bytes(sizeof(T)))
				std::memcpy(&value, p, sizeof(T));
			return value;
		}
		const uint8_t* bytes(const size_t _size)
		{
			if(_size > m_left)
			{
				m_ok = false;
				m_left = 0;
				return nullptr;
			}
			const auto* p = m_at;
			m_at += _size;
			m_left -= _size;
			return p;
		}
		std::string text()
		{
			const auto size = get<uint32_t>();
			const auto* p = bytes(size);
			return p ? std::string(reinterpret_cast<const char*>(p), size) : std::string();
		}
		size_t left() const { return m_left; }
		bool ok() const { return m_ok; }

	private:
		const uint8_t* m_at;
		size_t m_left;
		bool m_ok = true;
	};
}
