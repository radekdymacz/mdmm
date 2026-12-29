#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace elektronData
{
	// em's Monomachine OS (github.com/emuyia/ems-monomachine-firmware) plays each track at a length and a speed of its own
	// and keeps them, with the trig conditions, beside the pattern. The pattern's dump carries only OS 1.32B's one length
	// and speed, which this OS stores and does not play. Measured on 26910:
	//   request   F0 00 20 3C 03 00 6E 01 <pattern> F7
	//   replies   three of ... 6F <pattern> 04 <part 0-2> 03 <offset, low 7 bits> <offset, high> <count> data, sum, length
	//   set       ... 6F <pattern> 04 <167 data bytes>, sum, length (on SYSEX RECV; 03 is the form without sum and length)
	// The sum is over everything from the pattern's number to the last data byte; it and the length (the message's less
	// 10) are 14 bits, high part first.
	struct MmTracks
	{
		static constexpr size_t g_size = 167;
		static constexpr size_t g_tracks = 12;		// T1-T6, then M1-M6
		static constexpr size_t g_length = 140;		// steps, a byte per track
		static constexpr size_t g_speed = 152;		// 0 1X, 2 2X, 3 3/4X, 4 3/2X, 5 1/2X, 6 1/4X, 7 1/8X

		uint8_t position = 0;
		std::array<uint8_t, g_size> data{};			// 7-bit bytes; what is not named here is kept as it came

		// OS 1.32B's speed (MmPattern::multiplier) as this OS numbers it, and back (nullopt: OS 1.32B has no such speed)
		static uint8_t speedOf(uint8_t _multiplier);
		static std::optional<uint8_t> multiplierOf(uint8_t _speed);
		static const char* speedName(uint8_t _speed);
		// A pattern as OS 1.32B plays it: its length and speed on every track, no trig conditions
		static MmTracks plain(uint8_t _length, uint8_t _multiplier);
		void setLength(uint8_t _steps);				// every track
		void setSpeed(uint8_t _multiplier);
		bool operator==(const MmTracks& _o) const { return position == _o.position && data == _o.data; }
	};

	constexpr uint8_t g_mmTracksRequest = 0x6e;
	constexpr uint8_t g_mmTracksDump = 0x6f;

	std::vector<uint8_t> mmTracksRequest(uint8_t _pattern);
	std::vector<uint8_t> encodeMmTracks(const MmTracks& _tracks);
	std::optional<MmTracks> decodeMmTracks(const std::vector<uint8_t>& _set);	// the set message, with or without the sum

	// Puts a reply together from its parts, in order. A part that does not fit starts it over.
	class MmTracksReader
	{
	public:
		std::optional<MmTracks> take(const std::vector<uint8_t>& _sysex);
		void clear() { m_have = 0; }

	private:
		MmTracks m_tracks;
		size_t m_have = 0;
	};
}
