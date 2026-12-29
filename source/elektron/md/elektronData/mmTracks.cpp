#include "mmTracks.h"

#include <algorithm>
#include <iterator>

namespace elektronData
{
	namespace
	{
		constexpr size_t g_numberAt = 7;	// the pattern's number, where the sum starts
		constexpr size_t g_trailer = 5;		// sum, length, F7

		std::vector<uint8_t> header(const uint8_t _command) { return {0xf0, 0x00, 0x20, 0x3c, 0x03, 0x00, _command}; }

		uint32_t sumOf(const std::vector<uint8_t>& _message, const size_t _end)
		{
			uint32_t sum = 0;
			for(size_t i = g_numberAt; i < _end; ++i)
				sum += _message[i];
			return sum & 0x3fff;
		}

		uint32_t word(const std::vector<uint8_t>& _message, const size_t _at) { return static_cast<uint32_t>(_message[_at] << 7) | _message[_at + 1]; }
	}

	uint8_t MmTracks::speedOf(const uint8_t _multiplier)
	{
		return _multiplier == 0 || _multiplier > 3 ? uint8_t{0} : static_cast<uint8_t>(_multiplier + 1);
	}

	std::optional<uint8_t> MmTracks::multiplierOf(const uint8_t _speed)
	{
		if(_speed == 0)
			return uint8_t{0};
		if(_speed < 2 || _speed > 4)
			return std::nullopt;
		return static_cast<uint8_t>(_speed - 1);
	}

	const char* MmTracks::speedName(const uint8_t _speed)
	{
		static constexpr const char* names[] = {"1X", "?", "2X", "3/4X", "3/2X", "1/2X", "1/4X", "1/8X"};
		return _speed < std::size(names) ? names[_speed] : "?";
	}

	MmTracks MmTracks::plain(const uint8_t _length, const uint8_t _multiplier)
	{
		// the rest as 26910 has it in the patterns nobody edited (A01)
		MmTracks t;
		std::fill(t.data.begin() + 12, t.data.begin() + g_length, uint8_t{0x7f});
		t.setLength(_length);
		t.setSpeed(_multiplier);
		t.data[164] = 1;
		return t;
	}

	void MmTracks::setLength(const uint8_t _steps) { std::fill_n(data.begin() + g_length, g_tracks, _steps); }
	void MmTracks::setSpeed(const uint8_t _multiplier) { std::fill_n(data.begin() + g_speed, g_tracks, speedOf(_multiplier)); }

	std::vector<uint8_t> mmTracksRequest(const uint8_t _pattern)
	{
		auto m = header(g_mmTracksRequest);
		m.insert(m.end(), {0x01, static_cast<uint8_t>(_pattern & 0x7f), 0xf7});
		return m;
	}

	std::vector<uint8_t> encodeMmTracks(const MmTracks& _tracks)
	{
		auto m = header(g_mmTracksDump);
		m.push_back(static_cast<uint8_t>(_tracks.position & 0x7f));
		m.push_back(0x04);
		for(const auto b : _tracks.data)
			m.push_back(static_cast<uint8_t>(b & 0x7f));
		const auto sum = sumOf(m, m.size());
		const auto length = m.size() + g_trailer - 10;
		m.insert(m.end(), {static_cast<uint8_t>(sum >> 7), static_cast<uint8_t>(sum & 0x7f), static_cast<uint8_t>(length >> 7),
			static_cast<uint8_t>(length & 0x7f), 0xf7});
		return m;
	}

	std::optional<MmTracks> decodeMmTracks(const std::vector<uint8_t>& _m)
	{
		constexpr size_t dataAt = 9, end = dataAt + MmTracks::g_size;
		if(_m.size() < end + 1 || _m[0] != 0xf0 || _m[4] != 0x03 || _m[6] != g_mmTracksDump || _m.back() != 0xf7)
			return std::nullopt;
		const bool sum = _m[8] == 0x04 && _m.size() == end + g_trailer;
		if(!sum && !(_m[8] == 0x03 && _m.size() == end + 1))
			return std::nullopt;
		if(sum && (word(_m, end) != sumOf(_m, end) || word(_m, end + 2) != _m.size() - 10))
			return std::nullopt;
		MmTracks t;
		t.position = _m[g_numberAt];
		std::copy_n(_m.begin() + dataAt, MmTracks::g_size, t.data.begin());
		return t;
	}

	std::optional<MmTracks> MmTracksReader::take(const std::vector<uint8_t>& _m)
	{
		constexpr size_t dataAt = 14;
		const auto have = m_have;
		m_have = 0;
		if(_m.size() < dataAt + g_trailer || _m[6] != g_mmTracksDump || _m[8] != 0x04 || _m[10] != 0x03 || _m.back() != 0xf7)
			return std::nullopt;
		const size_t offset = static_cast<size_t>(_m[11]) | static_cast<size_t>(_m[12]) << 7, count = _m[13], end = _m.size() - g_trailer;
		if(dataAt + count != end || offset + count > MmTracks::g_size || word(_m, end) != sumOf(_m, end) || word(_m, end + 2) != _m.size() - 10)
			return std::nullopt;
		if(offset == 0)
			m_tracks.position = _m[g_numberAt];
		else if(offset != have || m_tracks.position != _m[g_numberAt])
			return std::nullopt;
		std::copy_n(_m.begin() + dataAt, count, m_tracks.data.begin() + static_cast<std::ptrdiff_t>(offset));
		if(offset + count < MmTracks::g_size)
		{
			m_have = offset + count;
			return std::nullopt;
		}
		return m_tracks;
	}
}
