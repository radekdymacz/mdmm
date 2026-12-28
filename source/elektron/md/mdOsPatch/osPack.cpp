#include "osPack.h"

#include <algorithm>
#include <array>
#include <limits>

namespace mdOsPatch
{
	namespace
	{
		// offsets above it make a match one byte longer than its code says
		constexpr uint32_t g_farOffset = 3328;
		constexpr uint32_t g_repeatOffset = 2;			// the offset code of "the last one again"
		constexpr uint32_t g_firstOffset = 3;			// the code of offsets 1 to 256
		constexpr uint32_t g_endCode = 0x1000002;		// shifted up 8 in 32 bits, with 0xff: the end mark
		constexpr uint32_t g_endMark = 0x2ff;
		constexpr uint32_t g_shortLength = 5;			// lengths below it (one more when far) take two bits

		constexpr uint32_t g_longMatch = 512;			// of a match this long only the whole length is tried

		class BitReader
		{
		public:
			BitReader(const uint8_t* _data, const size_t _size) : m_data(_data), m_size(_size) {}

			uint32_t byte()
			{
				if(m_pos >= m_size)
				{
					m_ok = false;
					return 0;
				}
				return m_data[m_pos++];
			}
			uint32_t bit()
			{
				if(!m_left)
				{
					m_bits = byte();
					m_left = 8;
				}
				return (m_bits >> --m_left) & 1;
			}
			// at least 2: the bits below the top one, each with a mark whether it is the last
			uint32_t number()
			{
				uint32_t v = 1;
				for(int i = 0; i < 32 && m_ok; ++i)
				{
					v = (v << 1) | bit();
					if(bit())
						return v;
				}
				m_ok = false;
				return 0;
			}
			bool ok() const { return m_ok; }
			size_t pos() const { return m_pos; }

		private:
			const uint8_t* m_data;
			size_t m_size;
			size_t m_pos = 0;
			uint32_t m_bits = 0;
			int m_left = 0;
			bool m_ok = true;
		};

		class BitWriter
		{
		public:
			void byte(const uint32_t _b) { m_out.push_back(static_cast<uint8_t>(_b)); }
			void bit(const uint32_t _b)
			{
				if(!m_left)
				{
					m_at = m_out.size();
					m_out.push_back(0);
					m_left = 8;
				}
				m_out[m_at] = static_cast<uint8_t>(m_out[m_at] | (_b << --m_left));
			}
			void number(const uint32_t _v)
			{
				int top = 31;
				while(!(_v >> top))
					--top;
				for(int i = top - 1; i >= 0; --i)
				{
					bit((_v >> i) & 1);
					bit(i == 0 ? 1 : 0);
				}
			}
			std::vector<uint8_t> take() { return std::move(m_out); }

		private:
			std::vector<uint8_t> m_out;
			size_t m_at = 0;
			int m_left = 0;
		};

		uint32_t numberBits(const uint32_t _v)
		{
			uint32_t bits = 0;
			for(uint32_t v = _v; v > 1; v >>= 1)
				bits += 2;
			return bits;
		}

		uint32_t minLength(const uint32_t _offset) { return _offset > g_farOffset ? 3 : 2; }

		uint32_t offsetBits(const uint32_t _offset, const uint32_t _last)
		{
			return 1 + (_offset == _last ? numberBits(g_repeatOffset) : numberBits((_offset - 1) / 256 + g_firstOffset) + 8);
		}

		uint32_t lengthBits(const uint32_t _length, const uint32_t _offset)
		{
			const auto n = _length - minLength(_offset);	// 0 to 2 in two bits
			return n < g_shortLength - 2 ? 2 : 2 + numberBits(n - 1);
		}

		struct Match
		{
			uint32_t length;
			uint32_t offset;
		};

		// For one position after the other: the nearest match of every length there is one of
		class Matches
		{
		public:
			explicit Matches(const std::vector<uint8_t>& _data) : m_data(_data), m_previous(_data.size(), g_none), m_head(g_hashes, g_none),
				m_pair(65536, g_none) {}

			// _search false: the position is only remembered
			void find(std::vector<Match>& _out, const uint32_t _pos, const bool _search)
			{
				_out.clear();
				const auto size = static_cast<uint32_t>(m_data.size());
				if(_pos + 2 > size)
					return;
				uint32_t best = 1;
				const uint32_t pair = m_data[_pos] | (m_data[_pos + 1] << 8);
				if(const auto at = m_pair[pair]; at != g_none && _search)
				{
					best = length(at, _pos);
					_out.push_back({best, _pos - at});
				}
				m_pair[pair] = _pos;
				if(_pos + 3 > size)
					return;
				const auto h = hash(_pos);
				uint32_t tries = _search ? g_tries : 0;
				for(auto at = m_head[h]; at != g_none && tries && best < g_longMatch && _pos + best < size; at = m_previous[at], --tries)
				{
					if(m_data[at + best] != m_data[_pos + best])
						continue;
					if(const auto n = length(at, _pos); n > best)
					{
						best = n;
						_out.push_back({n, _pos - at});
					}
				}
				m_previous[_pos] = m_head[h];
				m_head[h] = _pos;
			}
			uint32_t length(const uint32_t _at, const uint32_t _pos) const
			{
				const auto size = static_cast<uint32_t>(m_data.size());
				uint32_t n = 0;
				while(_pos + n < size && m_data[_at + n] == m_data[_pos + n])
					++n;
				return n;
			}

		private:
			static constexpr uint32_t g_none = std::numeric_limits<uint32_t>::max();
			static constexpr uint32_t g_hashes = 1u << 16;
			static constexpr uint32_t g_tries = 2048;

			uint32_t hash(const uint32_t _pos) const
			{
				const uint32_t v = m_data[_pos] | (m_data[_pos + 1] << 8) | (m_data[_pos + 2] << 16);
				return (v * 2654435761u) >> 16;
			}

			const std::vector<uint8_t>& m_data;
			std::vector<uint32_t> m_previous, m_head, m_pair;
		};

		// A way to a position: its last step and the offset a repeat would use after it. The cheapest few with different
		// offsets are kept: a repeat later can make up for a dearer way.
		struct Way
		{
			uint32_t bits = std::numeric_limits<uint32_t>::max();
			uint32_t length = 0;	// 1 with no offset: a literal
			uint32_t offset = 0;	// of the step
			uint32_t last = 0;		// 0: no way
			uint32_t from = 0;		// which way of the position before
		};
		constexpr size_t g_kept = 4;
		using Ways = std::array<Way, g_kept>;

		void keep(Ways& _ways, const Way& _way)
		{
			auto at = g_kept;	// the way with the same offset, else the dearest
			for(size_t i = 0; i < g_kept; ++i)
				if(_ways[i].last == _way.last)
					at = i;
			if(at == g_kept)
				at = g_kept - 1;
			if(_way.bits >= _ways[at].bits)
				return;
			_ways[at] = _way;
			for(; at && _ways[at].bits < _ways[at - 1].bits; --at)
				std::swap(_ways[at], _ways[at - 1]);
		}
	}

	std::optional<std::vector<uint8_t>> unpack(const uint8_t* _data, const size_t _size, const size_t _maxSize, size_t* _used)
	{
		BitReader in(_data, _size);
		std::vector<uint8_t> out;
		uint32_t last = 1;
		while(in.ok())
		{
			if(in.bit())
			{
				if(out.size() >= _maxSize)
					return std::nullopt;
				out.push_back(static_cast<uint8_t>(in.byte()));
				continue;
			}
			auto offset = last;
			if(const auto code = in.number(); code != g_repeatOffset)
			{
				const uint32_t raw = (code << 8) + in.byte();
				if(raw == g_endMark)
				{
					if(!in.ok())
						return std::nullopt;
					if(_used)
						*_used = in.pos();
					return out;
				}
				offset = raw - g_endMark;
				last = offset;
			}
			uint32_t length = in.bit() << 1;
			length |= in.bit();
			if(!length)
				length = in.number() + 2;
			length += minLength(offset) - 1;
			if(!in.ok() || offset > out.size() || length > _maxSize - out.size())
				return std::nullopt;
			for(uint32_t i = 0; i < length; ++i)
				out.push_back(out[out.size() - offset]);
		}
		return std::nullopt;
	}

	std::vector<uint8_t> pack(const std::vector<uint8_t>& _data)
	{
		const auto size = static_cast<uint32_t>(_data.size());
		std::vector<Ways> ways(size_t{size} + 1);
		ways[0][0] = {0, 0, 0, 1, 0};
		Matches matches(_data);
		std::vector<Match> found;
		uint32_t skipTo = 0;	// inside a long match

		const auto tryMatch = [&](const uint32_t _pos, const uint32_t _way, const uint32_t _from, const uint32_t _length, const uint32_t _offset)
		{
			const auto bits = ways[_pos][_way].bits + offsetBits(_offset, ways[_pos][_way].last);
			const bool whole = _length >= g_longMatch;
			if(whole && !_way)
				skipTo = std::max(skipTo, _pos + _length);
			for(auto n = whole ? _length : std::max(_from, minLength(_offset)); n <= _length; ++n)
				keep(ways[_pos + n], {bits + lengthBits(n, _offset), n, _offset, _offset, _way});
		};

		for(uint32_t pos = 0; pos < size; ++pos)
		{
			matches.find(found, pos, pos >= skipTo);
			const bool search = pos >= skipTo;
			for(uint32_t way = 0; way < g_kept; ++way)
			{
				const auto w = ways[pos][way];
				if(!w.last)
					break;
				keep(ways[pos + 1], {w.bits + 9, 1, 0, w.last, way});
				if(!search)
					continue;
				if(w.last <= pos)
					tryMatch(pos, way, 2, matches.length(pos - w.last, pos), w.last);
				if(way)
					continue;	// a new offset does not care about the last one
				uint32_t from = 2;
				for(const auto& m : found)
				{
					tryMatch(pos, way, from, m.length, m.offset);
					from = m.length + 1;
				}
			}
		}

		struct Step
		{
			uint32_t end, length, offset;
		};
		std::vector<Step> steps;
		for(uint32_t pos = size, way = 0; pos;)
		{
			const auto& w = ways[pos][way];
			steps.push_back({pos, w.length, w.offset});
			pos -= w.length;
			way = w.from;
		}
		std::reverse(steps.begin(), steps.end());

		BitWriter out;
		uint32_t last = 1;
		for(const auto& w : steps)
		{
			if(!w.offset)
			{
				out.bit(1);
				out.byte(_data[w.end - 1]);
				continue;
			}
			out.bit(0);
			if(w.offset == last)
				out.number(g_repeatOffset);
			else
			{
				out.number((w.offset - 1) / 256 + g_firstOffset);
				out.byte((w.offset - 1) % 256);
				last = w.offset;
			}
			const auto n = w.length - minLength(w.offset);
			const auto code = n < g_shortLength - 2 ? n + 1 : 0;
			out.bit(code >> 1);
			out.bit(code & 1);
			if(!code)
				out.number(n - 1);
		}
		out.bit(0);
		out.number(g_endCode);
		out.byte(0xff);
		return out.take();
	}
}
